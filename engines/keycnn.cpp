#include "keycnn.h"
#include "dsp.h"
#include "../core/plat.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <memory>
#include <mutex>

namespace keycnn {

const char* const kKeyNames[24] = {"A", "Bb", "B", "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab",
                                   "Am", "Bbm", "Bm", "Cm", "C#m", "Dm", "D#m", "Em", "Fm", "F#m", "Gm", "G#m"};

static const int kRate = 44100;

bool Model::load(const std::string& path, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; layers_.clear(); return false; };
    FILE* f = rbm::plat::openFile(path, "rb");
    if (!f) return fail("cannot open model file");
    std::vector<char> d;
    char buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) d.insert(d.end(), buf, buf + n);
    fclose(f);
    size_t o = 0;
    auto rd = [&](void* p, size_t n) { if (o + n > d.size()) return false; memcpy(p, d.data() + o, n); o += n; return true; };
    auto ints = [&](int* p, int n) { return rd(p, sizeof(int) * n); };
    auto floats = [&](std::vector<float>& v, size_t n) { v.resize(n); return rd(v.data(), sizeof(float) * n); };

    char magic[4];
    int count;
    if (!rd(magic, 4) || memcmp(magic, "RBKQ", 4)) return fail("bad model header");
    int hdr[5];
    if (!ints(hdr, 5) || hdr[0] != kRate || hdr[1] <= 0 || hdr[2] <= 0 || hdr[2] > 1000 || hdr[3] < 0 || hdr[4] <= 0 || hdr[4] > 1000)
        return fail("bad model header");
    hop_ = hdr[1], drop_ = hdr[3];
    if (!floats(halfband_, hdr[4])) return fail("truncated model");
    halfbandScaled_.resize(halfband_.size());
    for (size_t i = 0; i < halfband_.size(); i++) halfbandScaled_[i] = halfband_[i] * (float)M_SQRT2;
    bins_.assign(hdr[2], CqtBin());
    for (CqtBin& b : bins_) {
        int h[3];
        if (!ints(h, 3) || h[0] < 0 || h[0] > 8 || (hop_ >> h[0]) <= 0 || h[1] < 4 || h[1] > (1 << 20) || (h[1] & (h[1] - 1)) || h[2] < 0 || h[2] > h[1] / 2 + 1)
            return fail("bad constant-Q filter");
        b.halvings = h[0], b.nfft = h[1];
        for (int i = 0; i < h[2]; i++) {
            int k;
            float c[2];
            if (!ints(&k, 1) || !rd(c, sizeof c) || k < 0 || k > b.nfft / 2) return fail("bad constant-Q filter");
            b.k.push_back(k), b.re.push_back(c[0]), b.im.push_back(c[1]);
        }
    }
    if (!ints(classes_, 24)) return fail("truncated model");
    for (int k = 0; k < 24; k++)
        if (classes_[k] < 0 || classes_[k] >= 24) return fail("bad class table");
    if (!ints(&count, 1)) return fail("truncated model");
    layers_.clear();
    for (int i = 0; i < count; i++) {
        Layer l;
        if (!ints(&l.type, 1)) return fail("truncated layers");
        if (l.type == 1) {
            if (!ints(&l.pad, 1)) return fail("truncated pad");
        } else if (l.type == 2) {
            int s[4];
            std::vector<float> w;
            if (!ints(s, 4) || !floats(w, (size_t)s[0] * s[1] * s[2] * s[3])) return fail("truncated conv");
            l.ci = s[0], l.co = s[1], l.kh = s[2], l.kw = s[3];
            // [ci][co][a][b] (already flipped for correlation) -> [(a*kw+b)*ci + c][co] for one GEMM
            l.w.resize(w.size());
            for (int c = 0; c < l.ci; c++)
                for (int k = 0; k < l.co; k++)
                    for (int a = 0; a < l.kh; a++)
                        for (int b = 0; b < l.kw; b++)
                            l.w[((size_t)(a * l.kw + b) * l.ci + c) * l.co + k] = w[(((size_t)c * l.co + k) * l.kh + a) * l.kw + b];
        } else if (l.type == 3) {
            int s[2];
            if (!ints(s, 2) || !floats(l.scale, s[0]) || !floats(l.shift, s[0])) return fail("truncated batchnorm");
            l.co = s[0], l.elu = s[1] != 0;
        } else if (l.type != 4 && l.type != 5) {
            return fail("unknown layer type");
        }
        layers_.push_back(std::move(l));
    }
    return true;
}

static const dsp::RealFFT& cachedFFT(int log2n) {
    static std::mutex lock;
    static std::unique_ptr<dsp::RealFFT> plans[24];
    std::lock_guard<std::mutex> l(lock);
    if (!plans[log2n]) plans[log2n] = std::make_unique<dsp::RealFFT>(log2n);
    return *plans[log2n];
}

// Linear-interpolation resampling: only content below ~2.1 kHz matters for the model.
static std::vector<float> resample(const float* x, size_t n, double rate) {
    size_t m = (size_t)floor(n * (double)kRate / rate);
    std::vector<float> y(m);
    double step = rate / kRate;
    for (size_t i = 0; i < m; i++) {
        double p = i * step;
        size_t j = (size_t)p;
        double fr = p - j;
        y[i] = j + 1 < n ? (float)(x[j] * (1 - fr) + x[j + 1] * fr) : x[n - 1];
    }
    return y;
}

static float decimateBoundary(const float* in, size_t inLen, int64_t start, const float* filt, int taps) {
    float buf[128];
    std::vector<float> dyn;
    float* p = taps <= 128 ? buf : (dyn.resize(taps), dyn.data());
    for (int j = 0; j < taps; j++) {
        int64_t idx = start + j;
        p[j] = (idx >= 0 && (size_t)idx < inLen) ? in[idx] : 0.f;
    }
    return dsp::dot(p, filt, taps);
}

// log1p(|librosa.cqt|) without its last frames, [T][bins]. librosa works down the octaves: each octave's
// filters on an STFT (rectangular window, frames centred on t * hop, zero padded) of the signal, which is halved in
// rate (and the hop with it) while the hop stays even; the halving is soxr's in librosa, a linear-phase lowpass
// here, with librosa's scale (the signal times sqrt 2). The frames: the fewest any octave's STFT has.
std::vector<float> Model::cqtInput(const float* x0, size_t n0, int* T_, int* F_) const {
    int F = (int)bins_.size(), most = 0;
    for (const CqtBin& b : bins_) most = std::max(most, b.halvings);
    std::vector<std::vector<float>> yBuf(most + 1);
    std::vector<const float*> yPtr(most + 1, nullptr);
    std::vector<size_t> yLen(most + 1, 0);
    yPtr[0] = x0, yLen[0] = n0;
    const int taps = (int)halfbandScaled_.size(), half = (taps - 1) / 2;
    const float* filt = halfbandScaled_.data();
    for (int h = 1; h <= most; h++) {
        const float* in = yPtr[h - 1];
        size_t inLen = yLen[h - 1];
        size_t n = (inLen + 1) / 2;
        yBuf[h].resize(n);
        float* out = yBuf[h].data();
        if (n > 0) {
            auto runRange = [&](size_t k0, size_t k1) {
                size_t k = k0;
                while (k < k1 && (int64_t)(k * 2) < half) {
                    out[k] = decimateBoundary(in, inLen, (int64_t)(k * 2) - half, filt, taps);
                    k++;
                }
                size_t kIntEnd = k;
                if (inLen >= (size_t)taps) {
                    size_t limit = (inLen + (size_t)half - (size_t)taps) / 2 + 1;
                    kIntEnd = std::min(k1, limit);
                }
                if (kIntEnd > k) {
                    dsp::decimate(in + (k * 2 - (size_t)half), 2, filt, out + k, kIntEnd - k, taps);
                    k = kIntEnd;
                }
                while (k < k1) {
                    out[k] = decimateBoundary(in, inLen, (int64_t)(k * 2) - half, filt, taps);
                    k++;
                }
            };
            if (parallel_ && n >= 65536) {
                const size_t kChunk = 32768;
                size_t nb = (n + kChunk - 1) / kChunk;
                rbm::plat::parallelFor(nb, [&](size_t bi) { runRange(bi * kChunk, std::min(n, (bi + 1) * kChunk)); });
            } else {
                runRange(0, n);
            }
        }
        yPtr[h] = yBuf[h].data();
        yLen[h] = n;
    }
    long frames = -1;
    for (const CqtBin& b : bins_) {
        long f = 1 + (long)(yLen[b.halvings] / (hop_ >> b.halvings));
        frames = frames < 0 ? f : std::min(frames, f);
    }
    int T = (int)frames - drop_;
    *T_ = T, *F_ = F;
    if (T < 16) return {};
    // One STFT per (halving, size): the bins that share it.
    struct Group { int halvings, nfft; std::vector<int> bins; };
    std::vector<Group> groups;
    for (int b = 0; b < F; b++) {
        auto g = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.halvings == bins_[b].halvings && g.nfft == bins_[b].nfft; });
        if (g == groups.end()) groups.push_back({bins_[b].halvings, bins_[b].nfft, {}}), g = groups.end() - 1;
        g->bins.push_back(b);
    }
    std::vector<float> a((size_t)T * F);
    for (const Group& g : groups) {
        int log2n = 0;
        while ((1 << log2n) < g.nfft) log2n++;
        const dsp::RealFFT& fft = cachedFFT(log2n);
        const float* s = yPtr[g.halvings];
        const long sLen = (long)yLen[g.halvings];
        const long hop = hop_ >> g.halvings, n = g.nfft;
        const int blocks = parallel_ ? std::min(T, 32) : 1;
        auto runBlk = [&](size_t blk) {
            thread_local std::vector<float> frame, re, im;
            if ((long)frame.size() < n) frame.resize(n), re.resize(n / 2), im.resize(n / 2);
            float* fp = frame.data();
            float* rep = re.data();
            float* imp = im.data();
            int t0 = (int)(blk * T / blocks), t1 = (int)((blk + 1) * T / blocks);
            for (int t = t0; t < t1; t++) {
                long start = (long)t * hop - n / 2;
                if (start >= 0 && start + n <= sLen) {
                    memcpy(fp, s + start, (size_t)n * sizeof(float));
                } else {
                    long lo = std::max(0L, -start);
                    long hi = std::min(n, sLen - start);
                    if (lo > 0) memset(fp, 0, (size_t)lo * sizeof(float));
                    if (hi > lo) memcpy(fp + lo, s + start + lo, (size_t)(hi - lo) * sizeof(float));
                    if (hi < n) memset(fp + std::max(lo, hi), 0, (size_t)(n - std::max(lo, hi)) * sizeof(float));
                }
                fft.forward(fp, rep, imp);  // (scaled by 2; DC in re[0], Nyquist in im[0])
                float* dst = a.data() + (size_t)t * F;
                for (int b : g.bins) {
                    const CqtBin& c = bins_[b];
                    const int* kp = c.k.data();
                    const float* cr = c.re.data();
                    const float* ci = c.im.data();
                    size_t nq = c.k.size();
                    float sr = 0.f, si = 0.f;
                    for (size_t q = 0; q < nq; q++) {
                        int k = kp[q];
                        float dr = k == 0 ? rep[0] : k == n / 2 ? imp[0] : rep[k];
                        float di = (k == 0 || k == n / 2) ? 0.f : imp[k];
                        sr += cr[q] * dr - ci[q] * di;
                        si += cr[q] * di + ci[q] * dr;
                    }
                    dst[b] = log1pf(0.5f * sqrtf(sr * sr + si * si));
                }
            }
        };
        if (blocks > 1) rbm::plat::parallelFor((size_t)blocks, runBlk);
        else runBlk(0);
    }
    return a;
}

static void applyBatchNorm(float* p, size_t nVec, int C, const float* scale, const float* shift, bool elu) {
    if (elu) {
        for (size_t i = 0; i < nVec; i++) {
            float* row = p + i * C;
            for (int c = 0; c < C; c++) {
                float v = row[c] * scale[c] + shift[c];
                row[c] = v < 0.f ? expm1f(v) : v;
            }
        }
    } else {
        for (size_t i = 0; i < nVec; i++) {
            float* row = p + i * C;
            for (int c = 0; c < C; c++) row[c] = row[c] * scale[c] + shift[c];
        }
    }
}

std::vector<float> Model::predict(const float* mono, size_t n, double sampleRate) const {
    if (!loaded() || !mono || sampleRate <= 0) return {};
    std::vector<float> resampled;
    const float* xPtr = mono;
    size_t xLen = n;
    if (fabs(sampleRate - kRate) >= 0.5) {
        resampled = resample(mono, n, sampleRate);
        xPtr = resampled.data();
        xLen = resampled.size();
    }
    int T = 0, F = 0;
    std::vector<float> a = cqtInput(xPtr, xLen, &T, &F);
    if (a.empty()) return {};

    // Network on a [T][F][C] tensor.
    int C = 1;
    std::vector<float> b;
    for (size_t li = 0; li < layers_.size(); li++) {
        const Layer& l0 = layers_[li];
        if (l0.type == 1 && !(li + 1 < layers_.size() && layers_[li + 1].type == 2)) {
            int p = l0.pad, T2 = T + 2 * p, F2 = F + 2 * p;
            b.assign((size_t)T2 * F2 * C, 0.f);
            for (int t = 0; t < T; t++) memcpy(&b[((size_t)(t + p) * F2 + p) * C], &a[(size_t)t * F * C], sizeof(float) * F * C);
            a.swap(b), T = T2, F = F2;
        } else if (l0.type == 1 || l0.type == 2) {
            // Optional fused Pad (type 1) + Conv2D (type 2) + optional fused BatchNorm/ELU (type 3).
            int pad = 0;
            if (l0.type == 1) { pad = l0.pad; li++; }
            const Layer& l = layers_[li];
            const Layer* bn = (li + 1 < layers_.size() && layers_[li + 1].type == 3) ? &layers_[++li] : nullptr;
            int T2 = T + 2 * pad, F2 = F + 2 * pad;
            int To = T2 - l.kh + 1, Fo = F2 - l.kw + 1, K = l.kh * l.kw * l.ci;
            if (To <= 0 || Fo <= 0) return {};
            b.resize((size_t)To * Fo * l.co);  // sgemm overwrites every element (beta = 0)
            const int rows = 32, blocks = (To + rows - 1) / rows;
            const bool is1x1 = (pad == 0 && l.kh == 1 && l.kw == 1);
            auto block = [&](size_t i) {
                int t0 = (int)i * rows, nt = std::min(rows, To - t0);
                float* outPtr = &b[(size_t)t0 * Fo * l.co];
                if (is1x1) {
                    dsp::sgemm(nt * Fo, l.co, K, &a[(size_t)t0 * F * C], l.w.data(), outPtr);
                } else {
                    thread_local std::vector<float> col;
                    size_t need = (size_t)nt * Fo * K;
                    if (col.size() < need) col.resize(need);
                    float* colBase = col.data();
                    const size_t rowSpanBytes = (size_t)l.kw * l.ci * sizeof(float);
                    for (int t = 0; t < nt; t++) {
                        for (int ka = 0; ka < l.kh; ka++) {
                            int srcT = t0 + t + ka - pad;
                            size_t kaOff = (size_t)ka * l.kw * l.ci;
                            if (srcT < 0 || srcT >= T) {
                                for (int f = 0; f < Fo; f++)
                                    memset(colBase + ((size_t)t * Fo + f) * K + kaOff, 0, rowSpanBytes);
                            } else {
                                const float* aRow = &a[(size_t)srcT * F * C];
                                for (int f = 0; f < Fo; f++) {
                                    float* dst = colBase + ((size_t)t * Fo + f) * K + kaOff;
                                    int fStart = f - pad;
                                    if (fStart >= 0 && fStart + l.kw <= F) {
                                        memcpy(dst, aRow + (size_t)fStart * C, rowSpanBytes);
                                    } else {
                                        int lo = std::max(0, -fStart);
                                        int hi = std::min(l.kw, F - fStart);
                                        if (lo > 0) memset(dst, 0, (size_t)lo * C * sizeof(float));
                                        if (hi > lo) memcpy(dst + (size_t)lo * C, aRow + (size_t)(fStart + lo) * C, (size_t)(hi - lo) * C * sizeof(float));
                                        if (hi < l.kw) memset(dst + (size_t)std::max(lo, hi) * C, 0, (size_t)(l.kw - std::max(lo, hi)) * C * sizeof(float));
                                    }
                                }
                            }
                        }
                    }
                    dsp::sgemm(nt * Fo, l.co, K, colBase, l.w.data(), outPtr);
                }
                if (bn) applyBatchNorm(outPtr, (size_t)nt * Fo, l.co, bn->scale.data(), bn->shift.data(), bn->elu);
            };
            if (parallel_ && blocks > 1) rbm::plat::parallelFor((size_t)blocks, block);
            else for (int i = 0; i < blocks; i++) block(i);
            a.swap(b), T = To, F = Fo, C = l.co;
        } else if (l0.type == 3) {
            size_t total = (size_t)T * F;
            const size_t chunk = 4096;
            size_t nb = (total + chunk - 1) / chunk;
            if (parallel_ && nb > 1) {
                rbm::plat::parallelFor(nb, [&](size_t bi) {
                    size_t s0 = bi * chunk, s1 = std::min(total, s0 + chunk);
                    applyBatchNorm(a.data() + s0 * C, s1 - s0, C, l0.scale.data(), l0.shift.data(), l0.elu);
                });
            } else {
                applyBatchNorm(a.data(), total, C, l0.scale.data(), l0.shift.data(), l0.elu);
            }
        } else if (l0.type == 4) {
            int T2 = T / 2, F2 = F / 2;
            b.resize((size_t)T2 * F2 * C);
            auto runPool = [&](size_t t0, size_t t1) {
                for (size_t t = t0; t < t1; t++) {
                    const float* r0 = &a[(size_t)(2 * t) * F * C];
                    const float* r1 = &a[(size_t)(2 * t + 1) * F * C];
                    float* dst = &b[t * F2 * C];
                    for (int f = 0; f < F2; f++) {
                        const float* a00 = r0 + (size_t)(2 * f) * C;
                        const float* a01 = a00 + C;
                        const float* a10 = r1 + (size_t)(2 * f) * C;
                        const float* a11 = a10 + C;
                        float* o = dst + (size_t)f * C;
                        for (int c = 0; c < C; c++) {
                            float m0 = a00[c] > a01[c] ? a00[c] : a01[c];
                            float m1 = a10[c] > a11[c] ? a10[c] : a11[c];
                            o[c] = m0 > m1 ? m0 : m1;
                        }
                    }
                }
            };
            const int rows = 32;
            int nb = (T2 + rows - 1) / rows;
            if (parallel_ && nb > 1) {
                rbm::plat::parallelFor((size_t)nb, [&](size_t bi) {
                    runPool(bi * rows, std::min<size_t>(T2, (bi + 1) * rows));
                });
            } else {
                runPool(0, T2);
            }
            a.swap(b), T = T2, F = F2;
        } else if (l0.type == 5) {
            std::vector<double> s(C, 0.0);
            for (size_t i = 0; i < (size_t)T * F; i++)
                for (int c = 0; c < C; c++) s[c] += a[i * C + c];
            a.assign(C, 0.f);
            for (int c = 0; c < C; c++) a[c] = (float)(s[c] / ((double)T * F));
            T = F = 1;
        }
    }
    if (a.size() != 24) return {};
    float mx = *std::max_element(a.begin(), a.end()), sum = 0;
    for (float& v : a) sum += (v = expf(v - mx));
    std::vector<float> p(24);
    for (int k = 0; k < 24; k++) p[classes_[k]] = a[k] / sum;
    return p;
}

}  // namespace keycnn
