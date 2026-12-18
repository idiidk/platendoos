// See beatthis.h. Pipeline (mirrors beat_this 1.1.0):
//   preprocessing.LogMelSpect  -> logMel()      (torchaudio MelSpectrogram, power=1, normalized="frame_length")
//   soxr.resample(HQ)          -> resampleTo22k()
//   inference.split_predict_aggregate -> Model::analyzeMel()
//   postprocessor "minimal"    -> postprocess()
#include "beatthis.h"

#include "beatthis_backend.h"
#include "dsp.h"
#include "../core/plat.h"

#include <string.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>
#include <numeric>

namespace beatthis {

namespace {
constexpr int kSr = 22050, kFft = 1024, kHop = 441, kBins = kFft / 2 + 1;
constexpr double kFMin = 30, kFMax = 11000;
constexpr int kBorder = 6;   // beat_this Spect2Frames defaults

double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double bessel0(double x) {
    double s = 1, t = 1;
    for (int k = 1; k < 60; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; if (t < 1e-18 * s) break; }
    return s;
}

// ---- resampler -------------------------------------------------------------------------------
// Kaiser-windowed sinc, linear phase, designed to follow soxr "HQ" (what beat_this uses): flat to
// ~10.3 kHz, -6 dB at ~10.6 kHz, > 80 dB down from 11.0 kHz (for 22.05 kHz output).
constexpr double kCutoff = 0.957;   // fraction of output Nyquist (tuned against soxr HQ on the demo tracks)
constexpr double kHalfWidth = 96;               // zero crossings per side, in output periods
constexpr double kBeta = 12.0;

void parallelFor(size_t count, size_t block, const std::function<void(size_t b0, size_t b1)>& body) {
    size_t nb = (count + block - 1) / block;
    rbm::plat::parallelFor(nb, [&](size_t i) { body(i * block, std::min(count, (i + 1) * block)); });
}
struct ResampleTable {
    long P = 1, L = 1;
    int H = 0, taps = 0;
    long nph = 1;
    std::vector<float> table;
};

std::shared_ptr<const ResampleTable> getResampleTable(long inR, long outR) {
    static std::mutex lock;
    static std::map<std::pair<long, long>, std::shared_ptr<const ResampleTable>> cache;
    std::pair<long, long> key{inR, outR};
    {
        std::lock_guard<std::mutex> l(lock);
        auto it = cache.find(key);
        if (it != cache.end()) return it->second;
    }
    auto t = std::make_shared<ResampleTable>();
    long g = std::gcd(inR, outR);
    t->P = inR / g;
    t->L = outR / g;
    double r = (double)inR / outR, s = std::max(r, 1.0);
    t->H = (int)std::ceil(kHalfWidth * s);
    t->taps = 2 * t->H + 1;
    t->nph = t->L <= 1024 ? t->L : 1024;
    t->table.resize((size_t)(t->nph + 1) * t->taps);
    double i0b = bessel0(kBeta);
    std::vector<double> h(t->taps);
    for (long p = 0; p <= t->nph; p++) {
        double frac = (double)p / t->nph, sum = 0;
        for (int j = -t->H; j <= t->H; j++) {
            double d = j - frac, u = d / (kHalfWidth * s);
            double w = std::fabs(u) < 1 ? bessel0(kBeta * std::sqrt(1 - u * u)) / i0b : 0;
            double a = M_PI * kCutoff * d / s;
            double sinc = std::fabs(a) < 1e-12 ? 1 : std::sin(a) / a;
            h[j + t->H] = kCutoff / s * sinc * w;
            sum += h[j + t->H];
        }
        for (int j = 0; j < t->taps; j++) t->table[(size_t)p * t->taps + j] = (float)(h[j] / sum);
    }
    std::lock_guard<std::mutex> l(lock);
    auto& slot = cache[key];
    if (!slot) slot = std::move(t);
    return slot;
}

float resampleBoundary(const float* x, size_t n, int64_t xStart, const float* filt, int taps) {
    float buf[128];
    std::vector<float> dyn;
    float* p = taps <= 128 ? buf : (dyn.resize(taps), dyn.data());
    for (int j = 0; j < taps; j++) {
        int64_t xi = xStart + j;
        p[j] = (xi >= 0 && (size_t)xi < n) ? x[xi] : 0.f;
    }
    return dsp::dot(p, filt, taps);
}
}  // namespace

std::vector<float> resampleTo22k(const float* x, size_t n, double sampleRate) { return resample(x, n, sampleRate, kSr); }

std::vector<float> resampleRange(const float* x, size_t n, double sampleRate, long outR, size_t outStart, size_t outCount) {
    long inR = std::lround(sampleRate);
    if (inR <= 0 || outR <= 0 || n == 0 || outCount == 0) return {};
    if (inR == outR) {
        if (outStart >= n) return {};
        size_t len = std::min(outCount, n - outStart);
        return std::vector<float>(x + outStart, x + outStart + len);
    }
    auto rt = getResampleTable(inR, outR);
    const long P = rt->P, L = rt->L, nph = rt->nph;
    const int H = rt->H, taps = rt->taps;
    const float* tab = rt->table.data();
    size_t nOut = (size_t)((double)n * L / P);
    if (outStart >= nOut) return {};
    size_t len = std::min(outCount, nOut - outStart);
    std::vector<float> out(len);
    float* o = out.data();
    parallelFor(len, 16384, [&](size_t j0, size_t j1) {
        if (L == 1) {
            size_t k = outStart + j0, kEnd = outStart + j1;
            // Leading boundary samples needing left zero-padding
            while (k < kEnd && (int64_t)(k * P) < H) {
                o[k - outStart] = resampleBoundary(x, n, (int64_t)(k * P) - H, tab, taps);
                k++;
            }
            // Fast interior decimation directly from x with zero copy
            size_t kIntEnd = k;
            if (n >= (size_t)taps) {
                // Need k * P - H + taps <= n  <=>  k * P <= n + H - taps
                size_t maxStart = n + (size_t)H - (size_t)taps;
                size_t limit = maxStart / (size_t)P + 1;
                kIntEnd = std::min(kEnd, limit);
            }
            if (kIntEnd > k) {
                dsp::decimate(x + (k * P - (size_t)H), (size_t)P, tab, o + (k - outStart), kIntEnd - k, taps);
                k = kIntEnd;
            }
            // Trailing boundary samples needing right zero-padding
            while (k < kEnd) {
                o[k - outStart] = resampleBoundary(x, n, (int64_t)(k * P) - H, tab, taps);
                k++;
            }
        } else {
            for (size_t j = j0; j < j1; j++) {
                size_t k = outStart + j;
                size_t kp = k * (size_t)P;
                size_t i0 = kp / (size_t)L;
                long ph = nph == L ? (long)(kp % (size_t)L) : std::lround((double)(kp % (size_t)L) / L * nph);
                const float* filt = tab + (size_t)ph * taps;
                int64_t xStart = (int64_t)i0 - H;
                if (xStart >= 0 && (size_t)xStart + (size_t)taps <= n)
                    o[j] = dsp::dot(x + xStart, filt, taps);
                else
                    o[j] = resampleBoundary(x, n, xStart, filt, taps);
            }
        }
    });
    return out;
}

std::vector<float> resample(const float* x, size_t n, double sampleRate, long outR) {
    long inR = std::lround(sampleRate);
    if (inR <= 0 || outR <= 0 || n == 0) return {};
    if (inR == outR) return std::vector<float>(x, x + n);
    long g = std::gcd(inR, outR);
    size_t nOut = (size_t)((double)n * (outR / g) / (inR / g));
    return resampleRange(x, n, sampleRate, outR, 0, nOut);
}

// ---- log-mel ---------------------------------------------------------------------------------
namespace {
double hzToMel(double f) {   // slaney
    const double fsp = 200.0 / 3, minLogHz = 1000, minLogMel = minLogHz / fsp, logstep = std::log(6.4) / 27;
    return f >= minLogHz ? minLogMel + std::log(f / minLogHz) / logstep : f / fsp;
}
double melToHz(double m) {
    const double fsp = 200.0 / 3, minLogHz = 1000, minLogMel = minLogHz / fsp, logstep = std::log(6.4) / 27;
    return m >= minLogMel ? minLogHz * std::exp(logstep * (m - minLogMel)) : m * fsp;
}
// torchaudio.functional.melscale_fbanks(513, 30, 11000, 128, 22050, norm=None, "slaney"): [bin][mel]
const std::vector<float>& melBank() {
    static std::vector<float> fb = [] {
        std::vector<float> v(kBins * kMels, 0.f);
        double mlo = hzToMel(kFMin), mhi = hzToMel(kFMax);
        std::vector<double> fp(kMels + 2);
        for (int i = 0; i < kMels + 2; i++) fp[i] = melToHz(mlo + (mhi - mlo) * i / (kMels + 1));
        for (int b = 0; b < kBins; b++) {
            double f = (double)b * (kSr / 2) / (kBins - 1);
            for (int m = 0; m < kMels; m++) {
                double down = -(fp[m] - f) / (fp[m + 1] - fp[m]);
                double up = (fp[m + 2] - f) / (fp[m + 2] - fp[m + 1]);
                v[b * kMels + m] = (float)std::max(0.0, std::min(down, up));
            }
        }
        return v;
    }();
    return fb;
}
const std::vector<float>& hann() {   // torch.hann_window(1024), periodic
    static std::vector<float> w = [] {
        std::vector<float> v(kFft);
        for (int i = 0; i < kFft; i++) v[i] = (float)(0.5 - 0.5 * std::cos(2 * M_PI * i / kFft));
        return v;
    }();
    return w;
}
const dsp::RealFFT& fft10() {
    static const dsp::RealFFT* f = new dsp::RealFFT(10);  // never destroyed: detached workers may still run at exit
    return *f;
}
}  // namespace

std::vector<float> logMel(const float* x, size_t n, int* framesOut) {
    if (n <= kFft / 2) { if (framesOut) *framesOut = 0; return {}; }
    int frames = 1 + (int)(n / kHop);
    if (framesOut) *framesOut = frames;
    // reflect padding of kFft/2 on both sides (torch pad_mode="reflect")
    const int pad = kFft / 2;
    std::vector<float> xp(n + 2 * pad);
    std::copy(x, x + n, xp.begin() + pad);
    for (int i = 0; i < pad; i++) {
        xp[pad - 1 - i] = x[i + 1];
        xp[pad + n + i] = x[n - 2 - i];
    }
    std::vector<float> mel((size_t)frames * kMels);
    const float* fb = melBank().data();
    const float* win = hann().data();
    const dsp::RealFFT& fft = fft10();
    const float* xpp = xp.data();
    float* mo = mel.data();
    const float scale = 0.5f / 32.f;   // vDSP real FFT is 2x the DFT; torch normalized="frame_length" divides by sqrt(1024)
    constexpr int kBlock = 128;
    parallelFor(frames, kBlock, [&](size_t f0, size_t f1) {
        int nf = (int)(f1 - f0);
        thread_local std::vector<float> mag, fr, re, im;
        size_t magNeed = (size_t)nf * kBins;
        if (mag.size() < magNeed) mag.resize(magNeed);
        if (fr.size() < (size_t)kFft) fr.resize(kFft);
        if (re.size() < (size_t)(kFft / 2)) re.resize(kFft / 2);
        if (im.size() < (size_t)(kFft / 2)) im.resize(kFft / 2);
        for (int i = 0; i < nf; i++) {
            for (int k = 0; k < kFft; k++) fr[k] = xpp[(f0 + i) * kHop + k] * win[k];
            fft.forward(fr.data(), re.data(), im.data());
            float* m = mag.data() + (size_t)i * kBins;
            m[0] = std::fabs(re[0]) * scale;
            m[kBins - 1] = std::fabs(im[0]) * scale;
            for (int k = 1; k < kFft / 2; k++) m[k] = std::sqrt(re[k] * re[k] + im[k] * im[k]) * scale;
        }
        float* out = mo + f0 * kMels;
        dsp::sgemm(nf, kMels, kBins, mag.data(), fb, out);
        int cnt = nf * kMels;
        for (int k = 0; k < cnt; k++) out[k] *= 1000.f;
        dsp::log1p(out, cnt);
    });
    return mel;
}

// ---- postprocess (Postprocessor.postp_minimal) ------------------------------------------------
namespace {
std::vector<double> peakFrames(const float* x, int n) {
    // max_pool1d(k=7, stride 1, pad 3) equality, > 0, then deduplicate_peaks(width=1)
    std::vector<int> pk;
    for (int i = 0; i < n; i++) {
        if (!(x[i] > 0)) continue;
        float m = -1e30f;
        for (int j = std::max(0, i - 3); j <= std::min(n - 1, i + 3); j++) m = std::max(m, x[j]);
        if (x[i] == m) pk.push_back(i);
    }
    std::vector<double> out;
    if (pk.empty()) return out;
    double p = pk[0];
    int c = 1;
    for (size_t i = 1; i < pk.size(); i++) {
        if (pk[i] - p <= 1) { c++; p += (pk[i] - p) / c; }
        else { out.push_back(p); p = pk[i]; c = 1; }
    }
    out.push_back(p);
    return out;
}
}  // namespace

Result postprocess(const float* beat, const float* down, int frames) {
    Result r;
    for (double f : peakFrames(beat, frames)) r.beats.push_back(f / 50.0);
    std::vector<double> db;
    for (double f : peakFrames(down, frames)) db.push_back(f / 50.0);
    if (!r.beats.empty()) {
        for (double& d : db) {
            size_t bi = 0;
            for (size_t i = 1; i < r.beats.size(); i++)
                if (std::fabs(r.beats[i] - d) < std::fabs(r.beats[bi] - d)) bi = i;
            d = r.beats[bi];
        }
    }
    std::sort(db.begin(), db.end());
    db.erase(std::unique(db.begin(), db.end()), db.end());
    r.downbeats = db;
    return r;
}

// ---- the network (beatthis_backend.h) ---------------------------------------------------------

double firstChunkTime(Model::Impl& I) {
    const int cs = chunkFrames(I);
    std::vector<float> mel((size_t)cs * kMels, 0.f), beat(cs), down(cs);
    double took = 0;
    for (int i = 0; i < 2 && (i == 0 || took > kSlowChunk); i++) {
        double t0 = nowMs();
        if (!predictChunk(I, mel.data(), cs, beat.data(), down.data())) break;
        double t = (nowMs() - t0) / 1000;
        took = i ? std::min(took, t) : t;
    }
    return took;
}

Result Model::analyzeMel(const float* mel, int T, Debug* dbg) const {
    Result res;
    if (!impl_ || T <= 0) return res;
    Impl& I = *impl_;
    const int cs = chunkFrames(I), bs = kBorder;
    // split_piece(avoid_short_end=True)
    std::vector<long> starts;
    for (long s = -bs; s < T - bs; s += cs - 2 * bs) starts.push_back(s);
    if (T > cs - 2 * bs) starts.back() = T - (cs - bs);
    std::vector<float> beat(T, -1000.f), down(T, -1000.f);
    int nChunks = (int)starts.size();
    std::vector<std::vector<float>> chunks(nChunks), pbs(nChunks), pds(nChunks);
    std::vector<const float*> melPtrs(nChunks);
    std::vector<int> lens(nChunks);
    std::vector<float*> pbPtrs(nChunks), pdPtrs(nChunks);
    for (int ci = 0; ci < nChunks; ci++) {
        long start = starts[ci];
        long a = std::max(start, 0L), b = std::min(start + cs, (long)T);
        long left = std::max(0L, -start), right = std::max(0L, std::min((long)bs, start + cs - T));
        chunks[ci].assign((size_t)cs * kMels, 0.f);
        memcpy(chunks[ci].data() + left * kMels, mel + a * kMels, (b - a) * kMels * sizeof(float));
        lens[ci] = (int)std::min<long>(cs, left + (b - a) + right);
        pbs[ci].resize(cs);
        pds[ci].resize(cs);
        melPtrs[ci] = chunks[ci].data();
        pbPtrs[ci] = pbs[ci].data();
        pdPtrs[ci] = pds[ci].data();
    }
    double t0 = nowMs();
    if (!predictBatch(I, nChunks, melPtrs.data(), lens.data(), pbPtrs.data(), pdPtrs.data()))
        return Result{};
    double t1 = nowMs();
    // keep_first: earlier chunks win, so write in reverse order and let them overwrite.
    for (int ci = nChunks - 1; ci >= 0; ci--) {
        long start = starts[ci];
        int len = lens[ci];
        // discard border, write to piece[start+bs, start+cs-bs) clipped to [0,T)
        for (long j = bs; j < len - bs; j++) {
            long dst = start + j;
            if (dst < 0 || dst >= T || dst >= start + cs - bs) continue;
            beat[dst] = pbs[ci][j];
            down[dst] = pds[ci][j];
        }
    }
    res = postprocess(beat.data(), down.data(), T);
    if (dbg) {
        dbg->frames = T; dbg->chunks = (int)starts.size();
        dbg->inferMs = t1 - t0; dbg->postMs = nowMs() - t1;
        dbg->beatLogits = beat; dbg->downLogits = down;
    }
    res.beatLogits = std::move(beat);
    res.downLogits = std::move(down);
    return res;
}

Result Model::analyze(const float* mono, size_t n, double sampleRate, Debug* dbg) const {
    if (!impl_ || n < sampleRate) return {};
    double t0 = nowMs();
    std::vector<float> r = resampleTo22k(mono, n, sampleRate);
    double t1 = nowMs();
    int frames = 0;
    std::vector<float> mel = logMel(r.data(), r.size(), &frames);
    double t2 = nowMs();
    Result res = analyzeMel(mel.data(), frames, dbg);
    if (dbg) {
        dbg->resampleMs = t1 - t0; dbg->melMs = t2 - t1;
        dbg->mel = std::move(mel);
    }
    return res;
}

// ---- incremental chunk-streaming session ------------------------------------------------------

StreamSession::StreamSession(const Model& model, double sampleRate)
    : impl_(model.impl()), sampleRate_(sampleRate) {
    inR_ = std::lround(sampleRate);
    if (inR_ > 0) {
        long g = std::gcd(inR_, (long)kSr);
        P_ = inR_ / g;
        L_ = kSr / g;
        double s = std::max((double)inR_ / kSr, 1.0);
        halfW_ = (int)std::ceil(kHalfWidth * s);
    }
    if (impl_) cs_ = chunkFrames(*impl_);
    nextStart_ = -kBorder;
}

StreamSession::~StreamSession() = default;

bool StreamSession::predictWindow(long start, int totalFrames, bool isTail, ChunkOut* out) const {
    if (!impl_ || inR_ <= 0 || audio_.empty()) return false;
    const int bs = kBorder;
    const bool bounded = (totalFrames > 0);
    long a = std::max(start, 0L);
    long b = bounded ? std::min(start + cs_, (long)totalFrames) : (start + cs_);
    if (b <= a) return false;
    long left = std::max(0L, -start);
    long right = bounded ? std::max(0L, std::min((long)bs, start + cs_ - totalFrames)) : 0L;
    int len = (int)std::min<long>(cs_, left + (b - a) + right);

    // Choose exact P/L-aligned input window [in0, in1) so output 22.05 kHz indices match full-track resampleTo22k.
    const int pad = kFft / 2;
    const long kMargin22k = 256;
    long need22k0 = std::max(0L, a * kHop - pad);
    long in0 = 0, out0 = 0;
    if (a > 0) {
        long targetOut0 = std::max(0L, need22k0 - kMargin22k);
        long q0 = targetOut0 / L_;
        out0 = q0 * L_;
        in0 = q0 * P_;
    }
    size_t in1 = audio_.size();
    if (!isTail) {
        long need22k1 = (b - 1) * kHop + pad + kMargin22k;
        size_t reqIn = (size_t)std::ceil((double)need22k1 * P_ / L_) + (size_t)halfW_ + 32;
        if (bounded) {
            in1 = std::min(reqIn, audio_.size());
        } else {
            if (reqIn > audio_.size()) return false;
            in1 = reqIn;
        }
    }
    if (in1 <= (size_t)in0) return false;

    std::vector<float> r22k = resampleTo22k(audio_.data() + in0, in1 - (size_t)in0, (double)inR_);
    if (r22k.size() <= (size_t)pad) return false;

    const size_t rN = r22k.size();
    const size_t leftPad = (in0 == 0) ? (size_t)pad : 0;
    const size_t rightPad = (isTail || (bounded && in1 >= audio_.size())) ? (size_t)pad : 0;
    std::vector<float> xp(leftPad + rN + rightPad, 0.f);
    std::copy(r22k.begin(), r22k.end(), xp.begin() + leftPad);
    if (leftPad) {
        for (int i = 0; i < pad; i++) xp[pad - 1 - i] = r22k[std::min((size_t)(i + 1), rN - 1)];
    }
    if (rightPad) {
        for (int i = 0; i < pad; i++) xp[leftPad + rN + i] = r22k[rN >= (size_t)(i + 2) ? rN - 2 - i : 0];
    }

    int nf = (int)(b - a);
    std::vector<float> chunkMel((size_t)cs_ * kMels, 0.f);
    const float* fb = melBank().data();
    const float* win = hann().data();
    const dsp::RealFFT& fft = fft10();
    const float scale = 0.5f / 32.f;
    float* melDst = chunkMel.data() + (size_t)left * kMels;
    parallelFor((size_t)nf, 128, [&](size_t f0, size_t f1) {
        int bn = (int)(f1 - f0);
        thread_local std::vector<float> mag, fr, re, im;
        size_t magNeed = (size_t)bn * kBins;
        if (mag.size() < magNeed) mag.resize(magNeed);
        if (fr.size() < (size_t)kFft) fr.resize(kFft);
        if (re.size() < (size_t)(kFft / 2)) re.resize(kFft / 2);
        if (im.size() < (size_t)(kFft / 2)) im.resize(kFft / 2);
        for (int i = 0; i < bn; i++) {
            long center22k = (a + (long)(f0 + i)) * kHop;
            long idx = center22k - pad - out0 + (long)leftPad;
            for (int k = 0; k < kFft; k++) {
                long s = idx + k;
                float v = (s >= 0 && (size_t)s < xp.size()) ? xp[(size_t)s] : 0.f;
                fr[k] = v * win[k];
            }
            fft.forward(fr.data(), re.data(), im.data());
            float* m = mag.data() + (size_t)i * kBins;
            m[0] = std::fabs(re[0]) * scale;
            m[kBins - 1] = std::fabs(im[0]) * scale;
            for (int k = 1; k < kFft / 2; k++) m[k] = std::sqrt(re[k] * re[k] + im[k] * im[k]) * scale;
        }
        float* outM = melDst + f0 * kMels;
        dsp::sgemm(bn, kMels, kBins, mag.data(), fb, outM);
        int cnt = bn * kMels;
        for (int k = 0; k < cnt; k++) outM[k] *= 1000.f;
        dsp::log1p(outM, cnt);
    });

    out->start = start;
    out->len = len;
    out->beat.assign(cs_, -1000.f);
    out->down.assign(cs_, -1000.f);
    return predictChunk(*impl_, chunkMel.data(), len, out->beat.data(), out->down.data());
}

int StreamSession::pushAudio(const float* mono, size_t n) {
    if (!impl_ || failed_ || inR_ <= 0) return (int)chunks_.size();
    if (mono && n > 0) audio_.insert(audio_.end(), mono, mono + n);
    const int bs = kBorder;
    const int step = cs_ - 2 * bs;
    const int pad = kFft / 2;
    const long kMargin22k = 256;
    // Collect all newly complete chunks so fast decodes submit them in one Core ML batch!
    std::vector<long> readyStarts;
    long s = nextStart_;
    while (true) {
        long b = s + cs_;
        long need22k1 = (b - 1) * kHop + pad + kMargin22k;
        size_t reqIn = (size_t)std::ceil((double)need22k1 * P_ / L_) + (size_t)halfW_ + 32;
        if (audio_.size() < reqIn) break;
        readyStarts.push_back(s);
        s += step;
    }
    if (readyStarts.empty()) return (int)chunks_.size();
    if (readyStarts.size() == 1) {
        ChunkOut c;
        if (!predictWindow(readyStarts[0], 0, false, &c)) { failed_ = true; return (int)chunks_.size(); }
        chunks_.push_back(std::move(c));
        nextStart_ = s;
        return (int)chunks_.size();
    }
    // Batch-compute resampled 22k + mel once across all ready chunks, then one predictBatch() call!
    long a0 = std::max(readyStarts.front(), 0L);
    long b1 = readyStarts.back() + cs_;
    long in0 = 0, out0 = 0;
    if (a0 > 0) {
        long q0 = std::max(0L, a0 * kHop - pad - kMargin22k) / L_;
        out0 = q0 * L_;
        in0 = q0 * P_;
    }
    long need22k1 = (b1 - 1) * kHop + pad + kMargin22k;
    size_t in1 = std::min(audio_.size(), (size_t)std::ceil((double)need22k1 * P_ / L_) + (size_t)halfW_ + 32);
    std::vector<float> r22k = resampleTo22k(audio_.data() + in0, in1 - (size_t)in0, (double)inR_);
    const size_t rN = r22k.size();
    const size_t leftPad = (in0 == 0) ? (size_t)pad : 0;
    std::vector<float> xp(leftPad + rN, 0.f);
    std::copy(r22k.begin(), r22k.end(), xp.begin() + leftPad);
    if (leftPad) {
        for (int i = 0; i < pad; i++) xp[pad - 1 - i] = r22k[std::min((size_t)(i + 1), rN - 1)];
    }
    int totalNf = (int)(b1 - a0);
    std::vector<float> spanMel((size_t)totalNf * kMels);
    const float* fb = melBank().data();
    const float* win = hann().data();
    const dsp::RealFFT& fft = fft10();
    const float scale = 0.5f / 32.f;
    parallelFor((size_t)totalNf, 128, [&](size_t f0, size_t f1) {
        int nf = (int)(f1 - f0);
        thread_local std::vector<float> mag, fr, re, im;
        size_t magNeed = (size_t)nf * kBins;
        if (mag.size() < magNeed) mag.resize(magNeed);
        if (fr.size() < (size_t)kFft) fr.resize(kFft);
        if (re.size() < (size_t)(kFft / 2)) re.resize(kFft / 2);
        if (im.size() < (size_t)(kFft / 2)) im.resize(kFft / 2);
        for (int i = 0; i < nf; i++) {
            long center22k = (a0 + (long)(f0 + i)) * kHop;
            long idx = center22k - pad - out0 + (long)leftPad;
            for (int k = 0; k < kFft; k++) {
                long ix = idx + k;
                fr[k] = (ix >= 0 && (size_t)ix < xp.size() ? xp[(size_t)ix] : 0.f) * win[k];
            }
            fft.forward(fr.data(), re.data(), im.data());
            float* m = mag.data() + (size_t)i * kBins;
            m[0] = std::fabs(re[0]) * scale;
            m[kBins - 1] = std::fabs(im[0]) * scale;
            for (int k = 1; k < kFft / 2; k++) m[k] = std::sqrt(re[k] * re[k] + im[k] * im[k]) * scale;
        }
        float* outM = spanMel.data() + f0 * kMels;
        dsp::sgemm(nf, kMels, kBins, mag.data(), fb, outM);
        int cnt = nf * kMels;
        for (int k = 0; k < cnt; k++) outM[k] *= 1000.f;
        dsp::log1p(outM, cnt);
    });
    int nc = (int)readyStarts.size();
    std::vector<std::vector<float>> chunkMels(nc);
    std::vector<ChunkOut> outs(nc);
    std::vector<const float*> melPtrs(nc);
    std::vector<int> lens(nc);
    std::vector<float*> pbPtrs(nc), pdPtrs(nc);
    for (int i = 0; i < nc; i++) {
        long st = readyStarts[i];
        long a = std::max(st, 0L), b = st + cs_;
        long left = std::max(0L, -st);
        chunkMels[i].assign((size_t)cs_ * kMels, 0.f);
        memcpy(chunkMels[i].data() + (size_t)left * kMels,
               spanMel.data() + (size_t)(a - a0) * kMels,
               (size_t)(b - a) * kMels * sizeof(float));
        outs[i].start = st;
        outs[i].len = (int)std::min<long>(cs_, left + (b - a));
        outs[i].beat.assign(cs_, -1000.f);
        outs[i].down.assign(cs_, -1000.f);
        melPtrs[i] = chunkMels[i].data();
        lens[i] = outs[i].len;
        pbPtrs[i] = outs[i].beat.data();
        pdPtrs[i] = outs[i].down.data();
    }
    if (!predictBatch(*impl_, nc, melPtrs.data(), lens.data(), pbPtrs.data(), pdPtrs.data())) {
        failed_ = true;
        return (int)chunks_.size();
    }
    for (int i = 0; i < nc; i++) chunks_.push_back(std::move(outs[i]));
    nextStart_ = s;
    return (int)chunks_.size();
}

Result StreamSession::partialResult() const {
    if (chunks_.empty()) return {};
    const int bs = kBorder;
    long T = 0;
    for (const auto& c : chunks_) T = std::max(T, c.start + c.len - bs);
    if (T <= 0) return {};
    std::vector<float> beat((size_t)T, -1000.f), down((size_t)T, -1000.f);
    for (int ci = (int)chunks_.size() - 1; ci >= 0; ci--) {
        const auto& c = chunks_[ci];
        for (long j = bs; j < c.len - bs; j++) {
            long dst = c.start + j;
            if (dst < 0 || dst >= T || dst >= c.start + cs_ - bs) continue;
            beat[(size_t)dst] = c.beat[(size_t)j];
            down[(size_t)dst] = c.down[(size_t)j];
        }
    }
    Result res = postprocess(beat.data(), down.data(), (int)T);
    res.beatLogits = std::move(beat);
    res.downLogits = std::move(down);
    return res;
}

Result StreamSession::finish() {
    if (!impl_ || failed_ || inR_ <= 0 || audio_.size() < (size_t)inR_) return {};
    const int bs = kBorder;
    const int step = cs_ - 2 * bs;
    size_t total22k = (size_t)((double)audio_.size() * L_ / P_);
    if (total22k <= (size_t)(kFft / 2)) return {};
    int T = 1 + (int)(total22k / kHop);

    // Match Model::analyzeMel's exact split_piece(avoid_short_end=True) chunk start list.
    std::vector<long> starts;
    for (long s = -bs; s < T - bs; s += step) starts.push_back(s);
    if (T > step) starts.back() = T - (cs_ - bs);

    // Keep already-predicted interior chunks whose start matches starts[i] (all except possibly the last).
    std::vector<ChunkOut> finalChunks;
    finalChunks.reserve(starts.size());
    size_t reused = 0;
    while (reused + 1 < starts.size() && reused < chunks_.size() && chunks_[reused].start == starts[reused]) {
        finalChunks.push_back(std::move(chunks_[reused]));
        reused++;
    }
    // Predict any remaining chunks (normally just the final tail chunk!).
    for (size_t i = reused; i < starts.size(); i++) {
        bool tail = (i + 1 == starts.size());
        ChunkOut c;
        if (!predictWindow(starts[i], T, tail, &c)) return {};
        finalChunks.push_back(std::move(c));
    }

    std::vector<float> beat((size_t)T, -1000.f), down((size_t)T, -1000.f);
    for (int ci = (int)finalChunks.size() - 1; ci >= 0; ci--) {
        const auto& c = finalChunks[ci];
        for (long j = bs; j < c.len - bs; j++) {
            long dst = c.start + j;
            if (dst < 0 || dst >= T || dst >= c.start + cs_ - bs) continue;
            beat[(size_t)dst] = c.beat[(size_t)j];
            down[(size_t)dst] = c.down[(size_t)j];
        }
    }
    Result res = postprocess(beat.data(), down.data(), T);
    res.beatLogits = std::move(beat);
    res.downLogits = std::move(down);
    return res;
}

// ---- constant-tempo grid ----------------------------------------------------------------------
// How the beats are counted (each beat's index on the grid, from the gaps between them):
//   Steps:    gap by gap, a gap of k periods counted as k (the original way).
//   Anchored: from the last beat that sat on the grid; a beat between (an off-beat Beat This! marked too) is
//             counted but doesn't move the anchor.
//   Halves:   as Anchored, in half periods: off-beats get half indices and sit on the line with the beats.
// In sections where Beat This! marks the off-beats too, Steps rounds those half-period gaps up to whole beats
// (round(0.5) = 1: Beat This!'s 20 ms frames make them exact), the count runs ahead and the tempo comes out
// wrong (117.38 BPM for a 125 BPM track). Neither of the others is better on every track (tested on 257), so
// fitGrid fits all three and keeps the one most beats sit on.
enum class Count { Steps, Anchored, Halves };
static Grid fitCounted(const Result& r, double minBpm, double maxBpm, Count how);

static double sigmoid(float x) {
    if (x >= 15.f) return 1.0;
    if (x <= -15.f) return 0.0;
    return 1.0 / (1.0 + std::exp(-(double)x));
}

// Autocorrelation tempo comb on Beat This!'s continuous 50 fps beat probabilities: recovers true tempo on tracks
// with mixed half-time and full-time sections where gap-by-gap peak unwrapping drifts into a 3:2 harmonic.
static std::vector<double> combCandidates(const std::vector<double>& pBeat) {
    int n = (int)pBeat.size();
    if (n < 200) return {};
    int log2n = 1;
    while ((1 << log2n) < 2 * n) log2n++;
    int L = 1 << log2n, half = L / 2;
    std::vector<float> buf(L, 0.f), re(half), im(half);
    for (int i = 0; i < n; i++) buf[i] = (float)pBeat[i];
    dsp::RealFFT fft(log2n);
    fft.forward(buf.data(), re.data(), im.data());
    re[0] = re[0] * re[0];
    im[0] = im[0] * im[0];
    for (int k = 1; k < half; k++) {
        float mag2 = re[k] * re[k] + im[k] * im[k];
        re[k] = mag2;
        im[k] = 0.f;
    }
    fft.inverse(re.data(), im.data(), buf.data());
    // vDSP forward scales by 2, inverse returns L * x; relative scaling cancels across lags.
    std::vector<double> ac(n, 0.0);
    for (int i = 0; i < n; i++) ac[i] = (double)buf[i] / std::max(1, n - i);

    const int nBpm = (int)((205.0 - 60.0) / 0.25);
    std::vector<double> scores(nBpm, 0.0);
    const int harms[6] = {1, 2, 3, 4, 6, 8};
    for (int i = 0; i < nBpm; i++) {
        double bpm = 60.0 + i * 0.25;
        double per50 = 3000.0 / bpm;
        double s = 0, wsum = 0;
        for (int h : harms) {
            int lag = (int)std::lround(h * per50);
            if (lag < n / 2) {
                double w = 1.0 / std::sqrt((double)h);
                double mx = ac[lag];
                if (lag > 1 && ac[lag - 1] > mx) mx = ac[lag - 1];
                if (lag + 1 < n && ac[lag + 1] > mx) mx = ac[lag + 1];
                s += w * mx;
                wsum += w;
            }
        }
        scores[i] = wsum > 0 ? s / wsum : 0.0;
    }
    std::vector<std::pair<double, double>> peaks;
    for (int i = 1; i + 1 < nBpm; i++)
        if (scores[i] >= scores[i - 1] && scores[i] >= scores[i + 1])
            peaks.push_back({scores[i], 60.0 + i * 0.25});
    std::sort(peaks.begin(), peaks.end(), [](auto& a, auto& b) { return a.first > b.first; });
    std::vector<double> out;
    for (auto& [sc, b] : peaks) {
        bool distinct = true;
        for (double prev : out) if (std::fabs(b - prev) <= 3.0) { distinct = false; break; }
        if (distinct) out.push_back(b);
        if (out.size() >= 4) break;
    }
    return out;
}

static void scoreContinuousBpm(double bpm, const std::vector<double>& pBeat, double* phaseOut, double* precOut, double* recOut) {
    int n = (int)pBeat.size();
    double per = 60.0 / bpm;
    double cx = 0, cy = 0;
    for (int i = 0; i < n; i++) {
        double ang = 2 * M_PI * (i / 50.0) / per;
        cx += pBeat[i] * std::cos(ang);
        cy += pBeat[i] * std::sin(ang);
    }
    double ph = std::fmod(std::atan2(cy, cx) / (2 * M_PI) * per, per);
    if (ph < 0) ph += per;
    *phaseOut = ph;
    double dur = n / 50.0;
    long k0 = (long)std::ceil(-ph / per), k1 = (long)std::floor((dur - ph) / per);
    double onSum = 0;
    long onCnt = 0;
    for (long k = k0; k <= k1; k++) {
        int f = (int)std::lround((ph + k * per) * 50.0);
        if (f < 1 || f + 1 >= n) continue;
        onSum += std::max({pBeat[f - 1], pBeat[f], pBeat[f + 1]});
        onCnt++;
    }
    double actSum = 0, hitSum = 0;
    for (int i = 0; i < n; i++) {
        if (pBeat[i] <= 0.3) continue;
        actSum += pBeat[i];
        double d = std::fmod((i / 50.0) - ph, per);
        if (d < 0) d += per;
        if (std::min(d, per - d) <= 0.05) hitSum += pBeat[i];
    }
    *precOut = onCnt >= 8 ? onSum / onCnt : 0.0;
    *recOut = actSum > 0 ? hitSum / actSum : 0.0;
}

static double fineTuneBpm(double bpm0, const std::vector<double>& pBeat) {
    int n = (int)pBeat.size();
    auto magAt = [&](double bpm) {
        double per = 60.0 / bpm, w = 2 * M_PI / (50.0 * per);
        double cx = 0, cy = 0;
        for (int i = 0; i < n; i++) {
            double p = pBeat[i];
            if (p <= 0.05) continue;
            double ang = i * w;
            cx += p * std::cos(ang);
            cy += p * std::sin(ang);
        }
        return cx * cx + cy * cy;
    };
    double best = bpm0, bestM = magAt(bpm0);
    for (double step : {0.05, 0.005}) {
        double span = step * 10;
        double c = best;
        for (double b = c - span; b <= c + span + 1e-9; b += step) {
            if (b < 55 || b > 220) continue;
            double m = magAt(b);
            if (m > bestM) bestM = m, best = b;
        }
    }
    return best;
}

Grid fitGrid(const Result& r, double minBpm, double maxBpm) {
    Grid best;
    for (Count how : {Count::Steps, Count::Anchored, Count::Halves}) {
        Grid g = fitCounted(r, minBpm, maxBpm, how);
        if (g.ok && (!best.ok || g.confidence > best.confidence)) best = g;
    }
    // When peak-based unwrapping has low confidence (< 0.80, e.g. mixed half-time / full-time sections),
    // fine-tune autocorrelation comb candidates directly on the continuous beat probability curve.
    if ((!best.ok || best.confidence < 0.80) && r.beatLogits.size() >= 200) {
        std::vector<double> pBeat(r.beatLogits.size());
        for (size_t i = 0; i < r.beatLogits.size(); i++) pBeat[i] = sigmoid(r.beatLogits[i]);
        std::vector<double> cands;
        if (best.ok && best.bpmExact > 0) {
            cands.push_back(best.bpmExact);
            for (double m : {2.0, 0.5, 1.5, 2.0 / 3.0}) {
                double c = best.bpmExact * m;
                if (c >= 60 && c <= 210) cands.push_back(c);
            }
        }
        for (double cb : combCandidates(pBeat)) {
            cands.push_back(cb);
            if (cb * 2 <= 210) cands.push_back(cb * 2);
        }
        std::vector<double> uniq;
        for (double c : cands) {
            if (c < 60 || c > 210) continue;
            bool dup = false;
            for (double u : uniq) if (std::fabs(c / u - 1.0) <= 0.005) { dup = true; break; }
            if (!dup) uniq.push_back(c);
        }
        double bestSc = -1, bestBpm = 0, bestRec = 0;
        for (double c : uniq) {
            double tuned = fineTuneBpm(c, pBeat);
            double ph = 0, prec = 0, rec = 0;
            scoreContinuousBpm(tuned, pBeat, &ph, &prec, &rec);
            double sc = 0.65 * rec + 0.35 * prec;
            if (sc > bestSc) bestSc = sc, bestBpm = tuned, bestRec = rec;
        }
        if (bestBpm > 0 && bestRec > best.confidence + 0.05) {
            while (bestBpm < minBpm && bestBpm * 2 <= maxBpm * 1.0001) bestBpm *= 2;
            while (bestBpm > maxBpm && bestBpm / 2 >= minBpm * 0.9999) bestBpm /= 2;
            bestBpm = fineTuneBpm(bestBpm, pBeat);
            double ph = 0, prec = 0, rec = 0;
            scoreContinuousBpm(bestBpm, pBeat, &ph, &prec, &rec);
            double per = 60.0 / bestBpm;
            int votes[4] = {0, 0, 0, 0};
            for (double d : r.downbeats) {
                long k = std::lround((d - ph) / per);
                votes[((k % 4) + 4) % 4]++;
            }
            int di = 0;
            for (int i = 1; i < 4; i++) if (votes[i] > votes[di]) di = i;
            best.bpmExact = bestBpm;
            best.bpm = std::round(bestBpm * 100) / 100;
            best.firstBeat = ph;
            best.downbeatIndex = di;
            best.confidence = std::max(best.confidence, rec);
            best.ok = true;
        }
    }
    return best;
}

static Grid fitCounted(const Result& r, double minBpm, double maxBpm, Count how) {
    Grid g;
    const std::vector<double>& t = r.beats;
    if (t.size() < 8) return g;
    auto median = [](std::vector<double> v) {
        std::sort(v.begin(), v.end());
        return v.empty() ? 0.0 : (v.size() & 1 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]));
    };
    std::vector<double> ibi;
    for (size_t i = 1; i < t.size(); i++) ibi.push_back(t[i] - t[i - 1]);
    double m = median(ibi);
    if (m <= 0) return g;
    // Beat index of each detected beat by unwrapping (tolerates missing beats and small tempo errors in m;
    // see Count).
    std::vector<double> idx(t.size(), 0.0);
    auto unwrap = [&](double period) {
        if (how == Count::Steps) {
            for (size_t i = 1; i < t.size(); i++)
                idx[i] = idx[i - 1] + std::floor((t[i] - t[i - 1]) / period + 0.5);   // 0 for a spurious extra beat
            return;
        }
        double step = how == Count::Halves ? 0.5 : 1.0, lastT = t[0], lastI = 0;
        for (size_t i = 1; i < t.size(); i++) {
            double q = (t[i] - lastT) / (period * step), k = std::floor(q + 0.5);
            idx[i] = lastI + k * step;
            if (k >= 1 && std::fabs(q - k) < 0.25) lastT = t[i], lastI = idx[i];
        }
    };
    // Robust start: slope from the median of 16-beat spans (Theil-Sen style), intercept from the
    // median, inliers = within 50 ms of that line. Then least squares over inliers with iterated
    // outlier rejection.
    std::vector<char> in(t.size(), 1);
    double a = t[0], b = m;
    unwrap(m);
    {
        std::vector<double> sl;
        for (size_t i = 0; i + 16 < t.size(); i++)
            if (idx[i + 16] > idx[i]) sl.push_back((t[i + 16] - t[i]) / (idx[i + 16] - idx[i]));
        if (!sl.empty()) b = median(sl);
        unwrap(b);
        std::vector<double> ic;
        for (size_t i = 0; i < t.size(); i++) ic.push_back(t[i] - b * idx[i]);
        a = median(ic);
        for (size_t i = 0; i < t.size(); i++) in[i] = std::fabs(t[i] - (a + b * idx[i])) <= 0.05;
    }
    for (int it = 0; it < 8; it++) {
        unwrap(b);
        double sx = 0, sy = 0, sxx = 0, sxy = 0, cnt = 0;
        for (size_t i = 0; i < t.size(); i++) if (in[i]) {
            sx += idx[i]; sy += t[i]; sxx += idx[i] * idx[i]; sxy += idx[i] * t[i]; cnt++;
        }
        double den = cnt * sxx - sx * sx;
        if (cnt < 4 || den <= 0) return g;
        b = (cnt * sxy - sx * sy) / den;
        a = (sy - b * sx) / cnt;
        std::vector<double> res;
        for (size_t i = 0; i < t.size(); i++) res.push_back(std::fabs(t[i] - (a + b * idx[i])));
        std::vector<double> inRes;
        for (size_t i = 0; i < t.size(); i++) if (in[i]) inRes.push_back(res[i]);
        double thr = std::max(0.03, 4.0 * 1.4826 * median(inRes));   // >= 30 ms
        thr = std::min(thr, 0.07);
        int changed = 0;
        for (size_t i = 0; i < t.size(); i++) {
            char n = res[i] <= thr;
            if (n != in[i]) changed++;
            in[i] = n;
        }
        if (!changed && it > 0) break;
    }
    // The beats are at the indices most detected beats sit on: whole, or half when the count started on an off-beat.
    {
        int whole = 0, half = 0;
        for (size_t i = 0; i < t.size(); i++) if (in[i]) {
            double f = idx[i] - std::floor(idx[i]);
            (std::fabs(f - 0.5) < 0.25 ? half : whole)++;
        }
        if (half > whole) a += b / 2;
    }
    double bpm = 60.0 / b;
    // Fold into the allowed range (octave choice: keep the tracker's tempo when it is in range).
    while (bpm < minBpm && bpm * 2 <= maxBpm * 1.0001) bpm *= 2;
    while (bpm > maxBpm && bpm / 2 >= minBpm * 0.9999) bpm /= 2;
    double bpmExact = bpm;
    bpm = std::round(bpm * 100) / 100;
    double per = 60.0 / bpm;
    // Phase: the fitted line's intercept (anchored at the start of the track, where DJs care), taken
    // modulo the rounded period.
    double fb = std::fmod(a, per);
    if (fb < 0) fb += per;
    int near = 0;
    for (double x : t) {
        double d = std::fmod(x - fb, per);
        if (d < 0) d += per;
        if (std::min(d, per - d) <= 0.07) near++;
    }
    int votes[4] = {0, 0, 0, 0};
    for (double d : r.downbeats) {
        long k = std::lround((d - fb) / per);
        votes[((k % 4) + 4) % 4]++;
    }
    int best = 0;
    for (int i = 1; i < 4; i++) if (votes[i] > votes[best]) best = i;
    g.bpm = bpm; g.bpmExact = bpmExact; g.firstBeat = fb; g.downbeatIndex = best;
    g.confidence = (double)near / t.size();
    g.ok = true;
    return g;
}

// ---- zero-phase multi-band spectral flux + phase-folded grid refinement -----------------------

MultiBandFlux computeFlux(const float* mono, size_t n, double rate) {
    MultiBandFlux out;
    if (!mono || rate <= 0 || n < (size_t)rate) return out;
    constexpr int kFft = 1024, kHalf = kFft / 2;
    const double kEdges[7] = {30, 110, 260, 700, 2000, 5500, 11000};
    int lo[6], hi[6];
    for (int b = 0; b < 6; b++) {
        lo[b] = std::max(1, (int)std::floor(kEdges[b] * kFft / rate));
        hi[b] = std::min(kHalf, std::max(lo[b] + 1, (int)std::ceil(kEdges[b + 1] * kFft / rate)));
    }
    int kickHi = std::min(kHalf, std::max(2, (int)std::ceil(150.0 * kFft / rate)));
    int maxBin = std::min(kHalf, std::max(hi[5] + 1, kickHi));  // +1 preserves 3-bin max-filter neighbor prv[hi[5]]
    int nFrames = (int)((double)n / rate * 500.0);
    if (nFrames <= 8) return out;

    out.frames = nFrames;
    std::vector<float> flux6((size_t)nFrames * 6, 0.f);
    out.level.assign((size_t)nFrames, 0.f);

    static const std::vector<float> win = [] {
        std::vector<float> v(kFft);
        for (int i = 0; i < kFft; i++) v[i] = (float)(0.5 - 0.5 * std::cos(2 * M_PI * i / kFft));
        return v;
    }();
    const dsp::RealFFT& fft = fft10();
    constexpr int kBlock = 256, kPad = 2;

    parallelFor((size_t)nFrames, kBlock, [&](size_t bf0, size_t bf1) {
        int f0 = (int)bf0, f1 = (int)bf1;
        int g0 = std::max(0, f0 - kPad), g1 = std::min(nFrames, f1 + kPad);
        int gn = g1 - g0;
        thread_local std::vector<float> lm, fr, re, im;
        size_t lmNeed = (size_t)gn * (size_t)maxBin;
        if (lm.size() < lmNeed) lm.resize(lmNeed);
        if (fr.size() < (size_t)kFft) fr.resize(kFft);
        if (re.size() < (size_t)kHalf) re.resize(kHalf);
        if (im.size() < (size_t)kHalf) im.resize(kHalf);
        const float sc = 0.5f / 32.f;
        const float sc200 = 200.f * sc;
        for (int i = 0; i < gn; i++) {
            int f = g0 + i;
            long center = (long)std::llround(f * rate / 500.0);
            long start = center - kFft / 2;
            for (int k = 0; k < kFft; k++) {
                long idx = start + k;
                fr[k] = (idx >= 0 && (size_t)idx < n) ? mono[idx] * win[k] : 0.f;
            }
            fft.forward(fr.data(), re.data(), im.data());
            float* dst = lm.data() + (size_t)i * (size_t)maxBin;
            dst[0] = 0.f;
            double kickPow = 0;
            for (int k = 1; k < kickHi; k++) {
                float p2 = re[k] * re[k] + im[k] * im[k];
                kickPow += (double)p2;
                dst[k] = std::sqrt(p2) * sc200;
            }
            for (int k = kickHi; k < maxBin; k++) {
                float p2 = re[k] * re[k] + im[k] * im[k];
                dst[k] = std::sqrt(p2) * sc200;
            }
            if (f >= f0 && f < f1) out.level[(size_t)f] = (float)std::sqrt(kickPow) * sc;
        }
        dsp::log1p(lm.data(), gn * maxBin);
        for (int f = f0; f < f1; f++) {
            if (f < 2 || f + 2 >= nFrames) continue;
            const float* cur = lm.data() + (size_t)(f + 1 - g0) * (size_t)maxBin;
            const float* prv = lm.data() + (size_t)(f - 1 - g0) * (size_t)maxBin;
            float* dst = flux6.data() + (size_t)f * 6;
            for (int b = 0; b < 6; b++) {
                float sum = 0;
                for (int k = lo[b]; k < hi[b]; k++) {
                    float ref = prv[k];
                    if (k > 1 && prv[k - 1] > ref) ref = prv[k - 1];
                    if (k + 1 < kHalf && prv[k + 1] > ref) ref = prv[k + 1];
                    float d = cur[k] - ref;
                    if (d > 0) sum += d;
                }
                dst[b] = sum / (float)(hi[b] - lo[b]);
            }
        }
    });

    // Normalize each band by its 90th percentile of positive frames (robust to silent intros/breakdowns).
    float scale[6] = {1, 1, 1, 1, 1, 1};
    std::vector<float> nz;
    nz.reserve((size_t)nFrames);
    for (int b = 0; b < 6; b++) {
        nz.clear();
        for (int f = 0; f < nFrames; f++) {
            float v = flux6[(size_t)f * 6 + b];
            if (v > 0) nz.push_back(v);
        }
        if (nz.size() > 50) {
            size_t p90 = (size_t)(nz.size() * 9 / 10);
            std::nth_element(nz.begin(), nz.begin() + p90, nz.end());
            scale[b] = std::max(1e-6f, nz[p90]);
        }
    }
    static constexpr float kW[6] = {0.28f, 0.22f, 0.16f, 0.16f, 0.12f, 0.06f};
    out.all.resize((size_t)nFrames);
    out.kick.resize((size_t)nFrames);
    for (int f = 0; f < nFrames; f++) {
        const float* v = flux6.data() + (size_t)f * 6;
        float s = 0;
        for (int b = 0; b < 6; b++) s += kW[b] * (v[b] / scale[b]);
        out.all[(size_t)f] = s;
        out.kick[(size_t)f] = 0.65f * (v[0] / scale[0]) + 0.35f * (v[1] / scale[1]);
    }
    return out;
}

static double refineParabolic(const std::vector<double>& prof, int idx) {
    if (idx > 0 && idx + 1 < (int)prof.size()) {
        double y0 = prof[idx - 1], y1 = prof[idx], y2 = prof[idx + 1];
        double den = y0 - 2 * y1 + y2;
        if (den < -1e-9) {
            double delta = 0.5 * (y0 - y2) / den;
            return idx + std::max(-0.5, std::min(0.5, delta));
        }
    }
    return (double)idx;
}

FluxGrid refineGridWithFlux(const Result& r, const MultiBandFlux& flux, double bpm, double duration) {
    FluxGrid g;
    if (!(bpm > 0) || !std::isfinite(bpm) || !(duration > 2.0) || flux.frames < 100) return g;
    double per = 60.0 / bpm;
    if (!(per > 0.05)) return g;

    const int nLog = (int)r.beatLogits.size();
    std::vector<double> pBeat(nLog), pDown(r.downLogits.size());
    for (int i = 0; i < nLog; i++) pBeat[i] = sigmoid(r.beatLogits[i]);
    for (size_t i = 0; i < r.downLogits.size(); i++) pDown[i] = sigmoid(r.downLogits[i]);

    // Circular-mean phase from continuous Beat This! probabilities (falls back to r.beats if logits absent).
    double cx = 0, cy = 0;
    if (nLog >= 50) {
        for (int i = 0; i < nLog; i++) {
            double ang = 2 * M_PI * (i / 50.0) / per;
            cx += pBeat[i] * std::cos(ang);
            cy += pBeat[i] * std::sin(ang);
        }
    } else {
        for (double b : r.beats) {
            double ang = 2 * M_PI * b / per;
            cx += std::cos(ang);
            cy += std::sin(ang);
        }
    }
    double btPhase = std::fmod(std::atan2(cy, cx) / (2 * M_PI) * per, per);
    if (btPhase < 0) btPhase += per;

    auto beatWeight = [&](double t) -> double {
        if (nLog < 10) return 1.0;
        int f50 = (int)std::lround(t * 50.0);
        int lo = std::max(0, f50 - 3), hi = std::min(nLog - 1, f50 + 3);
        double m = 0;
        for (int i = lo; i <= hi; i++) if (pBeat[i] > m) m = pBeat[i];
        return m;
    };

    // Collect valid beat times and weights across the track.
    std::vector<double> beatT, beatW;
    std::vector<int> beatF;
    long k0 = (long)std::ceil(-btPhase / per), k1 = (long)std::floor((duration - btPhase) / per);
    for (long k = k0; k <= k1; k++) {
        double t = btPhase + k * per;
        int f = (int)std::lround(t * 500.0);
        if (f >= 45 && f + 45 < flux.frames) {
            beatT.push_back(t);
            beatF.push_back(f);
            beatW.push_back(beatWeight(t));
        }
    }
    g.bpm = bpm;
    g.firstBeat = btPhase;
    g.ok = true;

    auto voteDownbeats = [&](double period, double first) {
        for (int i = 0; i < 4; i++) g.downVotes[i] = 0;
        if (!pDown.empty()) {
            long nB = (long)std::floor((duration - first) / period) + 1;
            for (long k = 0; k < nB; k++) {
                int f50 = (int)std::lround((first + k * period) * 50.0);
                if (f50 < 2 || f50 + 2 >= (int)pDown.size()) continue;
                double mx = pDown[f50];
                for (int o = -2; o <= 2; o++) if (pDown[f50 + o] > mx) mx = pDown[f50 + o];
                g.downVotes[k % 4] += mx;
            }
        } else {
            for (double d : r.downbeats) {
                long k = std::lround((d - first) / period);
                g.downVotes[((k % 4) + 4) % 4] += 1.0;
            }
        }
        int best = 0;
        double sum = 0;
        for (int i = 0; i < 4; i++) {
            sum += g.downVotes[i];
            if (g.downVotes[i] > g.downVotes[best]) best = i;
        }
        g.downbeatIndex = best;
        g.downbeatConf = sum > 0 ? g.downVotes[best] / sum : 0.0;
    };

    if (beatF.size() < 16) {
        voteDownbeats(per, btPhase);
        return g;
    }

    // 1. Global beat-folded profile over [-80 ms, +80 ms] (81 frames at 2 ms).
    auto smooth3 = [](const std::vector<double>& v) {
        std::vector<double> o(v.size(), 0.0);
        for (size_t i = 1; i + 1 < v.size(); i++) o[i] = 0.25 * v[i - 1] + 0.5 * v[i] + 0.25 * v[i + 1];
        return o;
    };
    std::vector<double> gp(81, 0.0);
    double wSum = 0;
    int hiW = 0;
    for (double w : beatW) if (w > 0.35) hiW++;
    bool useMask = hiW >= 16;
    for (size_t i = 0; i < beatF.size(); i++) {
        if (useMask && beatW[i] <= 0.35) continue;
        double w = useMask ? beatW[i] : 1.0;
        int bf = beatF[i];
        for (int o = -40; o <= 40; o++) gp[o + 40] += w * flux.all[(size_t)(bf + o)];
        wSum += w;
    }
    if (wSum > 0) for (double& v : gp) v /= wSum;
    std::vector<double> gpSm = smooth3(gp);
    int pkIdx = 10;
    for (int i = 11; i < 66; i++) if (gpSm[i] > gpSm[pkIdx]) pkIdx = i;
    double coarseOffMs = (refineParabolic(gpSm, pkIdx) - 40.0) * 2.0;

    // 2. Segment-wise stacked peak linear fit for exact tempo refinement.
    int cFrame = (int)std::lround(coarseOffMs / 2.0);
    size_t nB = beatF.size();
    size_t stepS = std::max<size_t>(8, nB / 16);
    size_t winS = std::max<size_t>(16, nB / 8);
    std::vector<double> segT, segD, segW;
    for (size_t s0 = 0; s0 + winS <= nB; s0 += stepS) {
        size_t s1 = s0 + winS;
        size_t cntW = 0;
        double sw = 0, tSum = 0;
        for (size_t i = s0; i < s1; i++) {
            if (beatW[i] > 0.35) cntW++;
            sw += beatW[i];
            tSum += beatT[i];
        }
        if (useMask && cntW < winS / 3) continue;
        std::vector<double> sp(81, 0.0);
        for (size_t i = s0; i < s1; i++) {
            double w = useMask ? beatW[i] : 1.0;
            int bf = beatF[i];
            for (int o = -40; o <= 40; o++) sp[o + 40] += w * flux.all[(size_t)(bf + o)];
        }
        double denom = useMask ? sw : (double)winS;
        if (denom > 0) for (double& v : sp) v /= denom;
        std::vector<double> spSm = smooth3(sp);
        std::vector<double> tmp = spSm;
        std::nth_element(tmp.begin(), tmp.begin() + tmp.size() / 2, tmp.end());
        double medSp = tmp[tmp.size() / 2];
        int loS = std::max(2, 40 + cFrame - 12), hiS = std::min(78, 40 + cFrame + 12);
        int j = loS;
        for (int i = loS + 1; i <= hiS; i++) if (spSm[i] > spSm[j]) j = i;
        if (spSm[j] > 1.8 * medSp) {
            segT.push_back(tSum / (double)winS);
            segD.push_back((refineParabolic(spSm, j) - 40.0) * 0.002);
            segW.push_back(spSm[j] / (medSp + 1e-6));
        }
    }

    double slope = 0.0, intercept = coarseOffMs * 0.001;
    g.clearSegments = (int)segT.size();
    if (segT.size() >= 4) {
        std::vector<double> tmp = segD;
        std::nth_element(tmp.begin(), tmp.begin() + tmp.size() / 2, tmp.end());
        double a0 = tmp[tmp.size() / 2], b0 = 0.0;
        for (double tol : {0.012, 0.006}) {
            double ws = 0, xm = 0, ym = 0;
            int cnt = 0;
            for (size_t i = 0; i < segT.size(); i++) {
                if (std::fabs(segD[i] - (a0 + b0 * segT[i])) < tol) {
                    ws += segW[i]; xm += segW[i] * segT[i]; ym += segW[i] * segD[i]; cnt++;
                }
            }
            if (cnt < 3 || !(ws > 0)) break;
            xm /= ws; ym /= ws;
            double sxx = 0, sxy = 0;
            for (size_t i = 0; i < segT.size(); i++) {
                if (std::fabs(segD[i] - (a0 + b0 * segT[i])) < tol) {
                    double dx = segT[i] - xm;
                    sxx += segW[i] * dx * dx;
                    sxy += segW[i] * dx * (segD[i] - ym);
                }
            }
            b0 = sxx > 1e-6 ? std::max(-0.005, std::min(0.005, sxy / sxx)) : 0.0;
            a0 = ym - b0 * xm;
        }
        slope = b0;
        intercept = a0;
        g.onsetFit = true;
    }

    double perNew = per * (1.0 + slope);
    double fittedBpm = 60.0 / perNew;
    double whole = std::round(fittedBpm);
    if (std::fabs(fittedBpm - whole) >= 0.003 && std::fabs(fittedBpm - whole) < 0.08) {
        double perW = 60.0 / whole;
        double bw = perW / per - 1.0;
        if (std::fabs(bw - slope) * duration * 0.5 <= 0.008) {
            double tm = duration * 0.5;
            if (!segT.empty()) {
                tm = 0;
                for (double x : segT) tm += x;
                tm /= (double)segT.size();
            }
            intercept = (intercept + slope * tm) - bw * tm;
            slope = bw;
            perNew = perW;
            g.wholeFrom = fittedBpm;
            fittedBpm = whole;
        }
    }

    // 3. Final re-folded phase refinement at exact perNew + +4.5 ms centered-log-flux leading-edge calibration.
    double firstEst = std::fmod(btPhase * (1.0 + slope) + intercept, perNew);
    if (firstEst < 0) firstEst += perNew;

    std::vector<int> bf2;
    std::vector<double> w2;
    long m0 = (long)std::ceil(-firstEst / perNew), m1 = (long)std::floor((duration - firstEst) / perNew);
    for (long k = m0; k <= m1; k++) {
        double t = firstEst + k * perNew;
        int f = (int)std::lround(t * 500.0);
        if (f >= 20 && f + 20 < flux.frames) {
            bf2.push_back(f);
            w2.push_back(beatWeight(t));
        }
    }
    if (bf2.size() >= 16) {
        int hi2 = 0;
        for (double w : w2) if (w > 0.35) hi2++;
        bool useM2 = hi2 >= 16;
        std::vector<double> p2(31, 0.0);
        double ws2 = 0;
        for (size_t i = 0; i < bf2.size(); i++) {
            if (useM2 && w2[i] <= 0.35) continue;
            double w = useM2 ? w2[i] : 1.0;
            int bf = bf2[i];
            for (int o = -15; o <= 15; o++) p2[o + 15] += w * flux.all[(size_t)(bf + o)];
            ws2 += w;
        }
        if (ws2 > 0) for (double& v : p2) v /= ws2;
        std::vector<double> p2Sm = smooth3(p2);
        int j2 = 5;
        for (int i = 6; i < 26; i++) if (p2Sm[i] > p2Sm[j2]) j2 = i;
        // Centered log-magnitude spectral flux peaks ~4.5 ms ahead of the acoustic transient onset (measured across 92 tracks).
        constexpr double kFluxLeadCalMs = 4.5;
        double fineMs = (refineParabolic(p2Sm, j2) - 15.0) * 2.0 + kFluxLeadCalMs;
        firstEst = std::fmod(firstEst + fineMs * 0.001, perNew);
        if (firstEst < 0) firstEst += perNew;
        g.onsetFit = true;
    }

    // Total phase shift from Beat This!'s phase (for logging).
    double dShift = std::fmod(firstEst - btPhase, perNew);
    if (dShift < 0) dShift += perNew;
    if (dShift > perNew / 2) dShift -= perNew;

    g.bpm = fittedBpm;
    g.firstBeat = firstEst;
    g.shiftMs = dShift * 1000.0;
    voteDownbeats(perNew, firstEst);
    return g;
}

}  // namespace beatthis
