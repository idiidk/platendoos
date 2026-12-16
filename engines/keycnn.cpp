#include "keycnn.h"
#include "dsp.h"
#include "../core/plat.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>

namespace keycnn {

const char* const kKeyNames[24] = {"A", "Bb", "B", "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab",
                                   "Am", "Bbm", "Bm", "Cm", "C#m", "Dm", "D#m", "Em", "Fm", "F#m", "Gm", "G#m"};

static const int kRate = 44100, kFrame = 8192, kLog2Frame = 13, kHop = kRate / 5;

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
    if (!rd(magic, 4)) return fail("bad model header");
    if (!memcmp(magic, "RBKC", 4)) {  // madmom's
        int hdr[3];
        if (!ints(hdr, 3)) return fail("bad model header");
        cqt_ = false, bands_ = hdr[0], binLo_ = hdr[1], binHi_ = hdr[2];
        if (!floats(filterbank_, (size_t)(binHi_ - binLo_) * bands_)) return fail("truncated filterbank");
        for (int k = 0; k < 24; k++) classes_[k] = k;
    } else if (!memcmp(magic, "RBKQ", 4)) {  // OpenKeyScan's
        int hdr[5];
        if (!ints(hdr, 5) || hdr[0] != kRate || hdr[1] <= 0 || hdr[2] <= 0 || hdr[2] > 1000 || hdr[3] < 0 || hdr[4] <= 0 || hdr[4] > 1000)
            return fail("bad model header");
        cqt_ = true, hop_ = hdr[1], drop_ = hdr[3];
        if (!floats(halfband_, hdr[4])) return fail("truncated model");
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
    } else {
        return fail("bad model header");
    }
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

// Linear-interpolation resampling: only content below ~2.1 kHz matters for the model.
static std::vector<float> resample(const float* x, size_t n, double rate) {
    if (fabs(rate - kRate) < 0.5) return std::vector<float>(x, x + n);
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

// madmom: frames centred on i*hop (zero padded), np.hanning window, |rfft| without Nyquist,
// log filterbank (bins binLo..binHi), log10(1 + x). [T][F]
std::vector<float> Model::madmomInput(const std::vector<float>& x, int* T_, int* F_) const {
    int T = (int)((x.size() + kHop - 1) / kHop), F = bands_, nb = binHi_ - binLo_;
    *T_ = T, *F_ = F;
    if (T < 16) return {};
    std::vector<float> win(kFrame), frame(kFrame), re(kFrame / 2), im(kFrame / 2), mag((size_t)T * nb);
    for (int i = 0; i < kFrame; i++) win[i] = 0.5f - 0.5f * cosf(2 * (float)M_PI * i / (kFrame - 1));
    dsp::RealFFT fft(kLog2Frame);
    for (int t = 0; t < T; t++) {
        long start = (long)t * kHop - kFrame / 2;
        for (int i = 0; i < kFrame; i++) {
            long s = start + i;
            frame[i] = s >= 0 && s < (long)x.size() ? x[s] * win[i] : 0;
        }
        fft.forward(frame.data(), re.data(), im.data());
        for (int b = 0; b < nb; b++) {  // vDSP's real FFT is scaled by 2
            int k = binLo_ + b;
            mag[(size_t)t * nb + b] = 0.5f * hypotf(re[k], im[k]);
        }
    }
    std::vector<float> a((size_t)T * F);
    dsp::sgemm(T, F, nb, mag.data(), filterbank_.data(), a.data());
    for (float& v : a) v = log10f(v + 1);
    return a;
}

// OpenKeyScan: log1p(|librosa.cqt|) without its last frames, [T][bins]. librosa works down the octaves: each octave's
// filters on an STFT (rectangular window, frames centred on t * hop, zero padded) of the signal, which is halved in
// rate (and the hop with it) while the hop stays even; the halving is soxr's in librosa, a linear-phase lowpass
// here, with librosa's scale (the signal times sqrt 2). The frames: the fewest any octave's STFT has.
std::vector<float> Model::cqtInput(const std::vector<float>& x0, int* T_, int* F_) const {
    int F = (int)bins_.size(), most = 0;
    for (const CqtBin& b : bins_) most = std::max(most, b.halvings);
    std::vector<std::vector<float>> y(most + 1);
    y[0] = x0;
    const int taps = (int)halfband_.size(), half = (taps - 1) / 2;
    for (int h = 1; h <= most; h++) {
        const std::vector<float>& in = y[h - 1];
        size_t n = (in.size() + 1) / 2;
        std::vector<float> padded(half + in.size() + taps + 1, 0.f);
        std::copy(in.begin(), in.end(), padded.begin() + half);
        y[h].resize(n);
        if (n) dsp::decimate(padded.data(), 2, halfband_.data(), y[h].data(), n, taps);
        for (float& v : y[h]) v *= (float)M_SQRT2;
    }
    long frames = -1;
    for (const CqtBin& b : bins_) {
        long f = 1 + (long)(y[b.halvings].size() / (hop_ >> b.halvings));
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
    std::vector<float> a((size_t)T * F, 0.f);
    for (const Group& g : groups) {
        int log2n = 0;
        while ((1 << log2n) < g.nfft) log2n++;
        dsp::RealFFT fft(log2n);
        const std::vector<float>& s = y[g.halvings];
        const long hop = hop_ >> g.halvings, n = g.nfft;
        const int blocks = std::min(T, 64);
        rbm::plat::parallelFor((size_t)blocks, [&](size_t blk) {
            std::vector<float> frame(n), re(n / 2), im(n / 2);
            for (int t = (int)(blk * T / blocks); t < (int)((blk + 1) * T / blocks); t++) {
                long start = (long)t * hop - n / 2;
                for (long i = 0; i < n; i++) {
                    long j = start + i;
                    frame[i] = j >= 0 && j < (long)s.size() ? s[j] : 0.f;
                }
                fft.forward(frame.data(), re.data(), im.data());  // (scaled by 2; DC in re[0], Nyquist in im[0])
                for (int b : g.bins) {
                    const CqtBin& c = bins_[b];
                    double sr = 0, si = 0;
                    for (size_t q = 0; q < c.k.size(); q++) {
                        int k = c.k[q];
                        double dr = k == 0 ? re[0] : k == n / 2 ? im[0] : re[k], di = k == 0 || k == n / 2 ? 0 : im[k];
                        sr += c.re[q] * dr - c.im[q] * di, si += c.re[q] * di + c.im[q] * dr;
                    }
                    a[(size_t)t * F + b] = (float)log1p(0.5 * sqrt(sr * sr + si * si));
                }
            }
        });
    }
    return a;
}

std::vector<float> Model::predict(const float* mono, size_t n, double sampleRate) const {
    if (!loaded() || !mono || sampleRate <= 0) return {};
    std::vector<float> x = resample(mono, n, sampleRate);
    int T = 0, F = 0;
    std::vector<float> a = cqt_ ? cqtInput(x, &T, &F) : madmomInput(x, &T, &F);
    if (a.empty()) return {};

    // Network on a [T][F][C] tensor.
    int C = 1;
    std::vector<float> b;
    for (const Layer& l : layers_) {
        if (l.type == 1) {
            int p = l.pad, T2 = T + 2 * p, F2 = F + 2 * p;
            b.assign((size_t)T2 * F2 * C, 0.f);
            for (int t = 0; t < T; t++) memcpy(&b[((size_t)(t + p) * F2 + p) * C], &a[(size_t)t * F * C], sizeof(float) * F * C);
            a.swap(b), T = T2, F = F2;
        } else if (l.type == 2) {
            // im2col over blocks of output rows, one GEMM per block, the blocks on several threads (OpenKeyScan's
            // wider network is ~10x the work of madmom's: on Windows, whose GEMM is plain C++, that is seconds).
            int To = T - l.kh + 1, Fo = F - l.kw + 1, K = l.kh * l.kw * l.ci;
            if (To <= 0 || Fo <= 0) return {};
            b.assign((size_t)To * Fo * l.co, 0.f);
            const int rows = 32, blocks = (To + rows - 1) / rows;
            auto block = [&](size_t i) {
                int t0 = (int)i * rows, nt = std::min(rows, To - t0);
                std::vector<float> col((size_t)nt * Fo * K);
                for (int t = 0; t < nt; t++)
                    for (int f = 0; f < Fo; f++) {
                        float* c = &col[((size_t)t * Fo + f) * K];
                        for (int ka = 0; ka < l.kh; ka++)
                            memcpy(c + (size_t)ka * l.kw * l.ci, &a[((size_t)(t0 + t + ka) * F + f) * C], sizeof(float) * l.kw * l.ci);
                    }
                dsp::sgemm(nt * Fo, l.co, K, col.data(), l.w.data(), &b[(size_t)t0 * Fo * l.co]);
            };
            if (parallel_ && blocks > 1) rbm::plat::parallelFor((size_t)blocks, block);
            else for (int i = 0; i < blocks; i++) block(i);
            a.swap(b), T = To, F = Fo, C = l.co;
        } else if (l.type == 3) {
            size_t n = (size_t)T * F;
            for (size_t i = 0; i < n; i++)
                for (int c = 0; c < C; c++) {
                    float& v = a[i * C + c];
                    v = v * l.scale[c] + l.shift[c];
                    if (l.elu && v < 0) v = expm1f(v);
                }
        } else if (l.type == 4) {
            int T2 = T / 2, F2 = F / 2;
            b.resize((size_t)T2 * F2 * C);
            for (int t = 0; t < T2; t++)
                for (int f = 0; f < F2; f++)
                    for (int c = 0; c < C; c++) {
                        auto v = [&](int dt, int df) { return a[((size_t)(2 * t + dt) * F + 2 * f + df) * C + c]; };
                        b[((size_t)t * F2 + f) * C + c] = std::max(std::max(v(0, 0), v(0, 1)), std::max(v(1, 0), v(1, 1)));
                    }
            a.swap(b), T = T2, F = F2;
        } else if (l.type == 5) {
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
