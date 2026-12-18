// fastwave_dsp.h: 8-way NEON double-precision replacement for analyzer::WaveCreator::readWaveData on macOS arm64.
//
// rekordbox's WaveCreator::readWaveData runs 18 scalar double-precision Direct-Form I biquad filters
// (BandPassFilter::Operate) sequentially on every block (9 for RGB color wave, 4 for 3-Band part 1, 5 for 3-Band
// part 2). Because each scalar biquad is bottlenecked by a 2-FMA serial feedback chain, Apple Silicon only uses
// ~1/8th of one core's FP throughput (~450 ms per 4-min track). Packing 2 independent biquads per float64x2_t and
// running all independent stages simultaneously in 3 fused NEON passes cuts filter time ~4x (~110 ms) on 1 core
// with bit-identical double-precision arithmetic (0.00e+00 max diff).
#pragma once

#if defined(__aarch64__) && defined(__APPLE__)
#include <arm_neon.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <algorithm>
#include <vector>

namespace fastwave_dsp {

struct Bpf {
    void* pad0;
    double b0, b1, b2, pad20, a1, a2, x2, x1, y2, y1;
};
static_assert(sizeof(Bpf) == 0x58, "BandPassFilter size mismatch");

static inline int16_t clamp16(double v) {
    if (v >= 1.0) return 32767;
    if (v < -1.0) return -32768;
    return (int16_t)(int)(v * 32768.0);
}
static inline int16_t clamp16pos(double v) {
    if (v >= 1.0) return 32767;
    return (int16_t)(int)(v * 32768.0);
}

// Run 2 independent biquads in parallel (float64x2_t) with separate inputs or shared input.
static inline void runPairSharedIn(Bpf* f0, Bpf* f1, const double* __restrict__ in,
                                   double* __restrict__ o0, double* __restrict__ o1, size_t n) {
    const float64x2_t b0 = {f0->b0, f1->b0};
    const float64x2_t b1 = {f0->b1, f1->b1};
    const float64x2_t b2 = {f0->b2, f1->b2};
    const float64x2_t a1 = {f0->a1, f1->a1};
    const float64x2_t a2 = {f0->a2, f1->a2};
    float64x2_t x1 = {f0->x1, f1->x1};
    float64x2_t x2 = {f0->x2, f1->x2};
    float64x2_t y1 = {f0->y1, f1->y1};
    float64x2_t y2 = {f0->y2, f1->y2};
    for (size_t i = 0; i < n; i++) {
        float64x2_t x0 = vdupq_n_f64(in[i]);
        float64x2_t y0 = vmlsq_f64(vmlsq_f64(vmlaq_f64(vmlaq_f64(vmulq_f64(b0, x0), b1, x1), b2, x2), a1, y1), a2, y2);
        o0[i] = vgetq_lane_f64(y0, 0);
        o1[i] = vgetq_lane_f64(y0, 1);
        x2 = x1; x1 = x0;
        y2 = y1; y1 = y0;
    }
    f0->x1 = vgetq_lane_f64(x1, 0); f0->x2 = vgetq_lane_f64(x2, 0);
    f0->y1 = vgetq_lane_f64(y1, 0); f0->y2 = vgetq_lane_f64(y2, 0);
    f1->x1 = vgetq_lane_f64(x1, 1); f1->x2 = vgetq_lane_f64(x2, 1);
    f1->y1 = vgetq_lane_f64(y1, 1); f1->y2 = vgetq_lane_f64(y2, 1);
}

// Run 8 independent biquads simultaneously on the same input (4x float64x2_t, fills all 4 M-series FMA pipes).
static inline void run8SharedIn(Bpf* f[8], const double* __restrict__ in, double* o[8], size_t n) {
    float64x2_t b0[4], b1[4], b2[4], a1[4], a2[4], x1[4], x2[4], y1[4], y2[4];
    for (int k = 0; k < 4; k++) {
        b0[k] = {f[2 * k]->b0, f[2 * k + 1]->b0};
        b1[k] = {f[2 * k]->b1, f[2 * k + 1]->b1};
        b2[k] = {f[2 * k]->b2, f[2 * k + 1]->b2};
        a1[k] = {f[2 * k]->a1, f[2 * k + 1]->a1};
        a2[k] = {f[2 * k]->a2, f[2 * k + 1]->a2};
        x1[k] = {f[2 * k]->x1, f[2 * k + 1]->x1};
        x2[k] = {f[2 * k]->x2, f[2 * k + 1]->x2};
        y1[k] = {f[2 * k]->y1, f[2 * k + 1]->y1};
        y2[k] = {f[2 * k]->y2, f[2 * k + 1]->y2};
    }
    double *o0 = o[0], *o1 = o[1], *o2 = o[2], *o3 = o[3], *o4 = o[4], *o5 = o[5], *o6 = o[6], *o7 = o[7];
    for (size_t i = 0; i < n; i++) {
        float64x2_t vx = vdupq_n_f64(in[i]);
        float64x2_t r0 = vmlsq_f64(vmlsq_f64(vmlaq_f64(vmlaq_f64(vmulq_f64(b0[0], vx), b1[0], x1[0]), b2[0], x2[0]), a1[0], y1[0]), a2[0], y2[0]);
        float64x2_t r1 = vmlsq_f64(vmlsq_f64(vmlaq_f64(vmlaq_f64(vmulq_f64(b0[1], vx), b1[1], x1[1]), b2[1], x2[1]), a1[1], y1[1]), a2[1], y2[1]);
        float64x2_t r2 = vmlsq_f64(vmlsq_f64(vmlaq_f64(vmlaq_f64(vmulq_f64(b0[2], vx), b1[2], x1[2]), b2[2], x2[2]), a1[2], y1[2]), a2[2], y2[2]);
        float64x2_t r3 = vmlsq_f64(vmlsq_f64(vmlaq_f64(vmlaq_f64(vmulq_f64(b0[3], vx), b1[3], x1[3]), b2[3], x2[3]), a1[3], y1[3]), a2[3], y2[3]);
        o0[i] = vgetq_lane_f64(r0, 0); o1[i] = vgetq_lane_f64(r0, 1);
        o2[i] = vgetq_lane_f64(r1, 0); o3[i] = vgetq_lane_f64(r1, 1);
        o4[i] = vgetq_lane_f64(r2, 0); o5[i] = vgetq_lane_f64(r2, 1);
        o6[i] = vgetq_lane_f64(r3, 0); o7[i] = vgetq_lane_f64(r3, 1);
        x2[0] = x1[0]; x1[0] = vx; y2[0] = y1[0]; y1[0] = r0;
        x2[1] = x1[1]; x1[1] = vx; y2[1] = y1[1]; y1[1] = r1;
        x2[2] = x1[2]; x1[2] = vx; y2[2] = y1[2]; y1[2] = r2;
        x2[3] = x1[3]; x1[3] = vx; y2[3] = y1[3]; y1[3] = r3;
    }
    for (int k = 0; k < 4; k++) {
        f[2 * k]->x1 = vgetq_lane_f64(x1[k], 0); f[2 * k]->x2 = vgetq_lane_f64(x2[k], 0);
        f[2 * k]->y1 = vgetq_lane_f64(y1[k], 0); f[2 * k]->y2 = vgetq_lane_f64(y2[k], 0);
        f[2 * k + 1]->x1 = vgetq_lane_f64(x1[k], 1); f[2 * k + 1]->x2 = vgetq_lane_f64(x2[k], 1);
        f[2 * k + 1]->y1 = vgetq_lane_f64(y1[k], 1); f[2 * k + 1]->y2 = vgetq_lane_f64(y2[k], 1);
    }
}

// Run 6 independent biquads with 6 separate inputs (3x float64x2_t).
static inline void run6Separate(Bpf* f[6], double* in[6], double* o[6], size_t n) {
    float64x2_t b0[3], b1[3], b2[3], a1[3], a2[3], x1[3], x2[3], y1[3], y2[3];
    for (int k = 0; k < 3; k++) {
        b0[k] = {f[2 * k]->b0, f[2 * k + 1]->b0};
        b1[k] = {f[2 * k]->b1, f[2 * k + 1]->b1};
        b2[k] = {f[2 * k]->b2, f[2 * k + 1]->b2};
        a1[k] = {f[2 * k]->a1, f[2 * k + 1]->a1};
        a2[k] = {f[2 * k]->a2, f[2 * k + 1]->a2};
        x1[k] = {f[2 * k]->x1, f[2 * k + 1]->x1};
        x2[k] = {f[2 * k]->x2, f[2 * k + 1]->x2};
        y1[k] = {f[2 * k]->y1, f[2 * k + 1]->y1};
        y2[k] = {f[2 * k]->y2, f[2 * k + 1]->y2};
    }
    const double *i0 = in[0], *i1 = in[1], *i2 = in[2], *i3 = in[3], *i4 = in[4], *i5 = in[5];
    double *o0 = o[0], *o1 = o[1], *o2 = o[2], *o3 = o[3], *o4 = o[4], *o5 = o[5];
    for (size_t i = 0; i < n; i++) {
        float64x2_t vx0 = {i0[i], i1[i]};
        float64x2_t vx1 = {i2[i], i3[i]};
        float64x2_t vx2 = {i4[i], i5[i]};
        float64x2_t r0 = vmlsq_f64(vmlsq_f64(vmlaq_f64(vmlaq_f64(vmulq_f64(b0[0], vx0), b1[0], x1[0]), b2[0], x2[0]), a1[0], y1[0]), a2[0], y2[0]);
        float64x2_t r1 = vmlsq_f64(vmlsq_f64(vmlaq_f64(vmlaq_f64(vmulq_f64(b0[1], vx1), b1[1], x1[1]), b2[1], x2[1]), a1[1], y1[1]), a2[1], y2[1]);
        float64x2_t r2 = vmlsq_f64(vmlsq_f64(vmlaq_f64(vmlaq_f64(vmulq_f64(b0[2], vx2), b1[2], x1[2]), b2[2], x2[2]), a1[2], y1[2]), a2[2], y2[2]);
        o0[i] = vgetq_lane_f64(r0, 0); o1[i] = vgetq_lane_f64(r0, 1);
        o2[i] = vgetq_lane_f64(r1, 0); o3[i] = vgetq_lane_f64(r1, 1);
        o4[i] = vgetq_lane_f64(r2, 0); o5[i] = vgetq_lane_f64(r2, 1);
        x2[0] = x1[0]; x1[0] = vx0; y2[0] = y1[0]; y1[0] = r0;
        x2[1] = x1[1]; x1[1] = vx1; y2[1] = y1[1]; y1[1] = r1;
        x2[2] = x1[2]; x1[2] = vx2; y2[2] = y1[2]; y1[2] = r2;
    }
    for (int k = 0; k < 3; k++) {
        f[2 * k]->x1 = vgetq_lane_f64(x1[k], 0); f[2 * k]->x2 = vgetq_lane_f64(x2[k], 0);
        f[2 * k]->y1 = vgetq_lane_f64(y1[k], 0); f[2 * k]->y2 = vgetq_lane_f64(y2[k], 0);
        f[2 * k + 1]->x1 = vgetq_lane_f64(x1[k], 1); f[2 * k + 1]->x2 = vgetq_lane_f64(x2[k], 1);
        f[2 * k + 1]->y1 = vgetq_lane_f64(y1[k], 1); f[2 * k + 1]->y2 = vgetq_lane_f64(y2[k], 1);
    }
}

// Run 2 cascaded biquads (f0 -> f1) in one pass (keeps intermediate sample in registers!).
static inline void runCascade2(Bpf* __restrict__ f0, Bpf* __restrict__ f1,
                               const double* __restrict__ in, double* __restrict__ out, size_t n) {
    const double a_b0 = f0->b0, a_b1 = f0->b1, a_b2 = f0->b2, a_a1 = f0->a1, a_a2 = f0->a2;
    double ax1 = f0->x1, ax2 = f0->x2, ay1 = f0->y1, ay2 = f0->y2;
    const double b_b0 = f1->b0, b_b1 = f1->b1, b_b2 = f1->b2, b_a1 = f1->a1, b_a2 = f1->a2;
    double bx1 = f1->x1, bx2 = f1->x2, by1 = f1->y1, by2 = f1->y2;
    for (size_t i = 0; i < n; i++) {
        double x0 = in[i];
        double mid = a_b0 * x0 + a_b1 * ax1 + a_b2 * ax2 - a_a1 * ay1 - a_a2 * ay2;
        ax2 = ax1; ax1 = x0; ay2 = ay1; ay1 = mid;
        double y0 = b_b0 * mid + b_b1 * bx1 + b_b2 * bx2 - b_a1 * by1 - b_a2 * by2;
        bx2 = bx1; bx1 = mid; by2 = by1; by1 = y0;
        out[i] = y0;
    }
    f0->x1 = ax1; f0->x2 = ax2; f0->y1 = ay1; f0->y2 = ay2;
    f1->x1 = bx1; f1->x2 = bx2; f1->y1 = by1; f1->y2 = by2;
}

static inline void runScalar(Bpf* __restrict__ f, const double* __restrict__ in, double* __restrict__ out, size_t n) {
    const double b0 = f->b0, b1 = f->b1, b2 = f->b2, a1 = f->a1, a2 = f->a2;
    double x1 = f->x1, x2 = f->x2, y1 = f->y1, y2 = f->y2;
    for (size_t i = 0; i < n; i++) {
        double x0 = in[i];
        double y0 = b0 * x0 + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        out[i] = y0;
        x2 = x1; x1 = x0; y2 = y1; y1 = y0;
    }
    f->x1 = x1; f->x2 = x2; f->y1 = y1; f->y2 = y2;
}

struct Scratch {
    std::vector<double> b[10];
    void ensure(size_t n) {
        if (b[0].size() < n)
            for (auto& v : b) v.resize(n);
    }
};

// Bit-exact replacement for analyzer::WaveCreator::readWaveData(float* l, float* r, unsigned long n).
// Returns true if handled, false if caller should fall back to rekordbox's original implementation.
static inline bool readWaveDataFast(void* creator, const float* l, const float* r, unsigned long n, Scratch& sc) {
    if (!creator || !l || !r) return false;
    char* wc = (char*)creator;
    uint64_t cap = *(const uint64_t*)(wc + 0x698);
    if (n > cap) return false;
    int64_t totalPts = *(const int64_t*)(wc + 0x688);
    int64_t writtenPts = *(const int64_t*)(wc + 0x668);
    if (totalPts <= writtenPts) return true;  // already full (matches orig returning 0)
    int64_t remainPts = totalPts - writtenPts;
    int64_t denom = *(const int32_t*)(wc + 0x660);
    int64_t step = *(const int32_t*)(wc + 0x664);
    if (denom <= 0 || step <= 0) return false;

    double* bufIn = *(double**)(wc + 0x08);
    if (!bufIn) return false;

    // 1. Stereo float -> mono double downmix (exact match with WaveCreator::readWaveData +136..+412).
    const double kInv32767 = 1.0 / 32767.0;  // 0x3f00002000400080
    size_t i = 0;
    const float64x2_t vInv = vdupq_n_f64(kInv32767);
    const float64x2_t vThr = vdupq_n_f64(0.001);
    const float64x2_t vHalf = vdupq_n_f64(0.5);
    for (; i + 2 <= n; i += 2) {
        float64x2_t vl = vmulq_f64(vcvt_f64_f32(vld1_f32(l + i)), vInv);
        float64x2_t vr = vmulq_f64(vcvt_f64_f32(vld1_f32(r + i)), vInv);
        float64x2_t al = vabsq_f64(vl), ar = vabsq_f64(vr);
        uint64x2_t close = vcgtq_f64(vThr, vabdq_f64(al, ar));
        float64x2_t avg = vmulq_f64(vaddq_f64(vr, vl), vHalf);
        uint64x2_t lgt = vcgtq_f64(al, ar);
        float64x2_t dom = vbslq_f64(lgt, vl, vr);
        vst1q_f64(bufIn + i, vbslq_f64(close, dom, avg));
    }
    for (; i < n; i++) {
        double lv = (double)l[i] * kInv32767;
        double rv = (double)r[i] * kInv32767;
        double al = fabs(lv), ar = fabs(rv);
        double dom = al > ar ? lv : rv;
        bufIn[i] = fabs(al - ar) < 0.001 ? dom : (lv + rv) * 0.5;
    }
    if (n < cap) memset(bufIn + n, 0, (size_t)(cap - n) * sizeof(double));

    char* outA = *(char**)(wc + 0x6a0);
    char* outB = *(char**)(wc + 0x6a8);
    char* outC = *(char**)(wc + 0x6b0);
    int64_t nPts = ((int64_t)denom * (int64_t)n) / step;
    int64_t maxPts = std::min(nPts, remainPts);

    auto bpf = [&](size_t off) -> Bpf* { return (Bpf*)(wc + off); };

    // 2. Run all active filters via fused 8-way / 6-way NEON double-precision passes!
    if (n > 0 && (outA || outB || outC)) {
        sc.ensure((size_t)n);
        if (outA && outB && outC) {
            // Common fast path: all 3 waveform arrays enabled (18 filters total -> 3 fused passes!).
            // Pass 1a: 8 stage-1 filters reading bufIn simultaneously (4x float64x2_t)
            Bpf* p1a[8] = {bpf(0x30), bpf(0x88), bpf(0x138), bpf(0x298), bpf(0x348), bpf(0x3a0), bpf(0x450), bpf(0x4a8)};
            double* o1a[8] = {sc.b[0].data(), sc.b[1].data(), sc.b[2].data(), sc.b[3].data(),
                              sc.b[4].data(), sc.b[5].data(), sc.b[6].data(), sc.b[7].data()};
            run8SharedIn(p1a, bufIn, o1a, (size_t)n);
            // Pass 1b: remaining 2 stage-1 filters reading bufIn (1x float64x2_t)
            runPairSharedIn(bpf(0x500), bpf(0x5b0), bufIn, sc.b[8].data(), sc.b[9].data(), (size_t)n);
            // Pass 2: 6 stage-2 filters reading Pass 1 outputs in-place (3x float64x2_t)
            Bpf* p2[6] = {bpf(0xe0), bpf(0x190), bpf(0x2f0), bpf(0x3f8), bpf(0x558), bpf(0x608)};
            double* i2[6] = {sc.b[1].data(), sc.b[2].data(), sc.b[3].data(), sc.b[5].data(), sc.b[8].data(), sc.b[9].data()};
            run6Separate(p2, i2, i2, (size_t)n);
            // Pass 3: MidA stages 3 & 4 cascaded in registers
            runCascade2(bpf(0x1e8), bpf(0x240), sc.b[2].data(), sc.b[2].data(), (size_t)n);
        } else {
            // Partial waveform subset fallback (still NEON-paired!)
            if (outA) {
                runPairSharedIn(bpf(0x30), bpf(0x88), bufIn, sc.b[0].data(), sc.b[1].data(), (size_t)n);
                runPairSharedIn(bpf(0x138), bpf(0x298), bufIn, sc.b[2].data(), sc.b[3].data(), (size_t)n);
                runScalar(bpf(0xe0), sc.b[1].data(), sc.b[1].data(), (size_t)n);
                runScalar(bpf(0x190), sc.b[2].data(), sc.b[2].data(), (size_t)n);
                runCascade2(bpf(0x1e8), bpf(0x240), sc.b[2].data(), sc.b[2].data(), (size_t)n);
                runScalar(bpf(0x2f0), sc.b[3].data(), sc.b[3].data(), (size_t)n);
            }
            if (outB) {
                runPairSharedIn(bpf(0x348), bpf(0x3a0), bufIn, sc.b[4].data(), sc.b[5].data(), (size_t)n);
                runScalar(bpf(0x3f8), sc.b[5].data(), sc.b[5].data(), (size_t)n);
                runScalar(bpf(0x450), bufIn, sc.b[6].data(), (size_t)n);
            }
            if (outC) {
                runPairSharedIn(bpf(0x4a8), bpf(0x500), bufIn, sc.b[7].data(), sc.b[8].data(), (size_t)n);
                runScalar(bpf(0x5b0), bufIn, sc.b[9].data(), (size_t)n);
                runScalar(bpf(0x558), sc.b[8].data(), sc.b[8].data(), (size_t)n);
                runScalar(bpf(0x608), sc.b[9].data(), sc.b[9].data(), (size_t)n);
            }
        }

        // 3. Window reductions (exact match with Sections A, B, C of WaveCreator::readWaveData).
        if (maxPts > 0) {
            if (outA) {
                const double* aFull = sc.b[0].data();
                const double* aLow = sc.b[1].data();
                const double* aMid = sc.b[2].data();
                const double* aHi = sc.b[3].data();
                int16_t* dst = (int16_t*)(outA + writtenPts * 12);
                for (int64_t p = 0; p < maxPts; p++, dst += 6) {
                    int64_t s0 = (denom - 1 + p * step) / denom;
                    int64_t s1 = (denom - 1 + (p + 1) * step) / denom;
                    int64_t cnt = s1 - s0;
                    if (cnt <= 0) {
                        dst[0] = -32768; dst[1] = 32767; dst[2] = 0; dst[3] = 0; dst[4] = 0; dst[5] = 0;
                        continue;
                    }
                    double mxIn = -DBL_MAX, mnIn = DBL_MAX, mxFull = 0, mxL = 0, mxM = 0, mxH = 0;
                    int cL = 0, cM = 0, cH = 0;
                    for (int64_t k = s0; k < s1; k++) {
                        double x = bufIn[k];
                        if (x > mxIn) mxIn = x;
                        if (x < mnIn) mnIn = x;
                        double fv = fabs(aFull[k]); if (fv > mxFull) mxFull = fv;
                        double lv = aLow[k], mv = aMid[k], hv = aHi[k];
                        double alv = fabs(lv); if (alv > mxL) mxL = alv;
                        double amv = fabs(mv); if (amv > mxM) mxM = amv;
                        double ahv = fabs(hv); if (ahv > mxH) mxH = ahv;
                        double mx = (lv < mv) ? (mv > hv ? mv : hv) : (lv > hv ? lv : hv);
                        if (mx == lv) cL++;
                        else if (mx == hv) cH++;
                        else cM++;
                    }
                    dst[0] = clamp16(mxIn);
                    dst[1] = clamp16(mnIn);
                    dst[2] = clamp16pos(mxFull);
                    dst[3] = mxL >= 1.0 ? 32767 : (int16_t)(int)((mxL * 32768.0 * cL) / (double)cnt);
                    dst[4] = mxM >= 1.0 ? 32767 : (int16_t)(int)((mxM * 32768.0 * cM) / (double)cnt);
                    dst[5] = mxH >= 1.0 ? 32767 : (int16_t)(int)((mxH * 32768.0 * cH) / (double)cnt);
                }
            }
            if (outB) {
                const double* bLow = sc.b[4].data();
                const double* bMid = sc.b[5].data();
                const double* bHi = sc.b[6].data();
                int16_t* dst = (int16_t*)(outB + writtenPts * 10);
                for (int64_t p = 0; p < maxPts; p++, dst += 5) {
                    int64_t s0 = (denom - 1 + p * step) / denom;
                    int64_t s1 = (denom - 1 + (p + 1) * step) / denom;
                    if (s1 <= s0) {
                        dst[0] = -32768; dst[1] = 32767; dst[2] = 0; dst[3] = 0; dst[4] = 0;
                        continue;
                    }
                    double mxIn = -DBL_MAX, mnIn = DBL_MAX, mxL = 0, mxM = 0, mxH = 0;
                    for (int64_t k = s0; k < s1; k++) {
                        double x = bufIn[k];
                        if (x > mxIn) mxIn = x;
                        if (x < mnIn) mnIn = x;
                        double alv = fabs(bLow[k]); if (alv > mxL) mxL = alv;
                        double amv = fabs(bMid[k]); if (amv > mxM) mxM = amv;
                        double ahv = fabs(bHi[k]); if (ahv > mxH) mxH = ahv;
                    }
                    dst[0] = clamp16(mxIn);
                    dst[1] = clamp16(mnIn);
                    dst[2] = clamp16pos(mxL);
                    dst[3] = clamp16pos(mxM);
                    dst[4] = clamp16pos(mxH);
                }
            }
            if (outC) {
                const double* cLow = sc.b[7].data();
                const double* cMid = sc.b[8].data();
                const double* cHi = sc.b[9].data();
                int16_t* dst = (int16_t*)(outC + writtenPts * 6);
                for (int64_t p = 0; p < maxPts; p++, dst += 3) {
                    int64_t s0 = (denom - 1 + p * step) / denom;
                    int64_t s1 = (denom - 1 + (p + 1) * step) / denom;
                    if (s1 <= s0) {
                        dst[0] = 0; dst[1] = 0; dst[2] = 0;
                        continue;
                    }
                    double mxL = 0, mxM = 0, mxH = 0;
                    for (int64_t k = s0; k < s1; k++) {
                        double alv = fabs(cLow[k]); if (alv > mxL) mxL = alv;
                        double amv = fabs(cMid[k]); if (amv > mxM) mxM = amv;
                        double ahv = fabs(cHi[k]); if (ahv > mxH) mxH = ahv;
                    }
                    dst[0] = clamp16pos(mxL);
                    dst[1] = clamp16pos(mxM);
                    dst[2] = clamp16pos(mxH);
                }
            }
        }
    }
    *(int64_t*)(wc + 0x668) = writtenPts + nPts;
    return true;
}

}  // namespace fastwave_dsp
#endif
