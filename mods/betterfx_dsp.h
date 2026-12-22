// betterfx DSP: the signal processing of the betterfx mod, plain C++ without rekordbox, so that
// tools/dev/betterfx_test.cpp can run it offline. See mods/betterfx.mm and docs/dsp/*.md.
#pragma once
#include <math.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <atomic>
#include <algorithm>

namespace bfx {

static inline double clampd(double x, double lo, double hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline double onePole(double fs, double ms) { return 1.0 - exp(-1.0 / (fs * ms * 0.001)); }

// ---- Color FX "Filter" ---------------------------------------------------------------------------------------
// Replaces ColorFxFilterDjm900NXS2's DSP. Four selectable filter styles (live-switchable, default Smooth 24 dB):
//  - Smooth (0): 24 dB/oct dual-stage ZDF SVF (Xone / studio style), true log cutoff (LPF 50 Hz..21 kHz, HPF
//    20 Hz..12 kHz), gentle musical resonance (~+1.3 dB at default PARAMETER, zero volume spike on LPF or HPF),
//    soft bandpass saturation at high resonance, and phase-transparent center crossfade.
//  - Warm   (1): 24 dB/oct warm analog-modeled OTA dual-SVF (Xone:96 / Model 1 style) with interstage &
//    bandpass tanh warmth, rounder resonance, and controlled peaks (zero volume spike).
//  - Clean  (2): 12 dB/oct ZDF SVF with log cutoff and flat/gentle resonance (~+0.4 dB at default PARAMETER).
//  - Djm    (3): classic DJM-900NXS2 12 dB/oct resonant curve (pre-warped, Q=2 / +6.3 dB at default PARAMETER).
enum class FilterStyle : int { Smooth = 0, Warm = 1, Clean = 2, Djm = 3 };

// Fast C2-continuous Padé approximation of tanh(x), exact near 0 and smooth saturation toward +/-1.
static inline double fastTanh(double x) {
    if (x < -3.0) return -1.0;
    if (x > 3.0) return 1.0;
    double x2 = x * x;
    return x * (27.0 + x2) / (27.0 + 9.0 * x2);
}

struct Svf {  // Simper's trapezoidal ZDF SVF, double state
    double ic1 = 0, ic2 = 0;
    inline void run(double x, double a1, double a2, double a3, double k, double* lp, double* hp) {
        double v3 = x - ic2;
        double v1 = a1 * ic1 + a2 * v3;
        double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        *lp = v2;
        *hp = x - k * v1 - v2;
    }
    // Softly saturating variant: gently limits resonant bandpass state (ic1) so loud hits warm up instead of spiking.
    inline void runSat(double x, double a1, double a2, double a3, double k, double satInv, double* lp, double* hp) {
        double v3 = x - ic2;
        double v1 = a1 * ic1 + a2 * v3;
        double v2 = ic2 + a2 * ic1 + a3 * v3;
        double nextIc1 = 2 * v1 - ic1;
        if (satInv > 0.0) nextIc1 = fastTanh(nextIc1 * satInv) / satInv;
        ic1 = nextIc1;
        ic2 = 2 * v2 - ic2;
        *lp = v2;
        *hp = x - k * v1 - v2;
    }
    bool ok() const { return isfinite(ic1) && isfinite(ic2) && fabs(ic1) < 1e6 && fabs(ic2) < 1e6; }
};

struct CfxFilter {
    void reclaim() { *this = CfxFilter(); }
    double fs = 0;
    double p = -1, r = -1;              // smoothed knob and PARAMETER, 0..255
    double gD = 1, gL = 0, gH = 0;      // dry / LPF / HPF gains (ramped)
    double cp = -1e9, cr = -1e9;        // what the coefficients below were made for
    int cStyle = -1;
    // Stage 1 SVF coefficients (used by all styles)
    double la1 = 0, la2 = 0, la3 = 0, lk = 1.414, lc = 1;
    double ha1 = 0, ha2 = 0, ha3 = 0, hk = 1.414, hc = 1;
    // Stage 2 SVF coefficients (used by Smooth & Warm 24 dB/oct)
    double l2a1 = 0, l2a2 = 0, l2a3 = 0, l2k = 1.848;
    double h2a1 = 0, h2a2 = 0, h2a3 = 0, h2k = 1.848;
    double lSat = 0, hSat = 0, lDrive = 0, hDrive = 0;
    double aSmooth = 0, ramp = 0;
    Svf lp[2], hp[2], lp2[2], hp2[2];

    void clearStates() {
        for (int c = 0; c < 2; c++) {
            lp[c] = Svf(); hp[c] = Svf();
            lp2[c] = Svf(); hp2[c] = Svf();
        }
    }

    void reset(double newFs) {
        fs = newFs;
        p = r = -1;
        gD = 1, gL = gH = 0;
        cp = cr = -1e9;
        cStyle = -1;
        clearStates();
        aSmooth = onePole(fs, 5.0);  // knob smoothing: ~5 ms (silky, zero zipper)
        ramp = 100.0 / fs;           // gain ramps: 0 -> 1 in 10 ms
    }

    // DJM-900NXS2 1/Q law (only used in FilterStyle::Djm).
    static double djmInvQ(double r) {
        return r <= 128 ? 0.5 + 3.5 * (1 - r / 128) * (1 - r / 128) : std::max(0.03, 0.5 - (r - 128) * (15.0 / 4096));
    }

    void designSvf(double fc, double k, double* a1, double* a2, double* a3) const {
        double g = tan(M_PI * std::min(fc, 0.45 * fs) / fs);
        *a1 = 1.0 / (1.0 + g * (g + k));
        *a2 = g * *a1;
        *a3 = g * *a2;
    }

    // Exact linear peak magnitude of a 2-pole SVF with damping k = 1/Q.
    static double svfPeak(double k) {
        if (k >= M_SQRT2) return 1.0;
        return 1.0 / (k * sqrt(std::max(1e-6, 1.0 - 0.25 * k * k)));
    }

    // Peak magnitude of two cascaded 2-pole SVFs (same cutoff, dampings k1 and k2).
    static double svf4Peak(double k1, double k2) {
        double best = 1.0;
        for (int i = 0; i <= 24; i++) {
            double u = 0.60 + 0.035 * i;
            double d = 1.0 - u * u;
            double m1 = 1.0 / sqrt(d * d + (k1 * u) * (k1 * u));
            double m2 = 1.0 / sqrt(d * d + (k2 * u) * (k2 * u));
            double m = m1 * m2;
            if (m > best) best = m;
        }
        return best;
    }

    void coefficients(FilterStyle style) {
        cp = p, cr = r, cStyle = (int)style;

        if (style == FilterStyle::Djm) {
            double pl = std::min(p, 126.0) / 126.0, ph = std::max(p - 130.0, 0.0) / 126.0;
            double fcL = 100.0 + 25000.0 * pl * pl * pl;
            double fcH = 20.0 + 8200.0 * ph * ph * ph;
            double k = djmInvQ(r), kh = k;
            if (fcH < 249.9) {
                double y = (fcH - 20.0) / 230.0;
                kh = std::max(k, std::min(2.0, 4.0 * (1 - y) * (1 - y) * (1 - y) + 0.03));
            }
            lk = k, hk = kh;
            lc = std::min(1.0, 2.8 * k);
            hc = std::min(1.0, 2.8 * kh);
            lSat = hSat = lDrive = hDrive = 0.0;
            designSvf(fcL, lk, &la1, &la2, &la3);
            designSvf(fcH, hk, &ha1, &ha2, &ha3);
            return;
        }

        // Musical true-logarithmic cutoff mapping: equal knob degrees = equal octaves.
        // LPF: 50 Hz (full left) .. 21,000 Hz (centre); HPF: 20 Hz (centre) .. 12,000 Hz (full right).
        double pl = clampd(p / 126.0, 0.0, 1.0);
        double ph = clampd((p - 130.0) / 125.0, 0.0, 1.0);
        double fcL = 50.0 * pow(21000.0 / 50.0, pl);
        double fcH = 20.0 * pow(12000.0 / 20.0, ph);

        double res = clampd(r / 255.0, 0.0, 1.0);
        // Smoothly taper resonance down to flat Butterworth near the centre edge on both sides:
        // - LPF above 10 kHz: prevents a sudden hi-hat sizzle spike on first touch
        // - HPF below 180 Hz: prevents a sub-bass thump/spike when first engaging HPF
        double lEdge = clampd((1.0 - (fcL - 9000.0) / 9000.0), 0.0, 1.0);
        double hEdge = clampd((fcH - 25.0) / 155.0, 0.0, 1.0);
        double resL = res * (lEdge * lEdge * (3.0 - 2.0 * lEdge));
        double resH = res * (hEdge * hEdge * (3.0 - 2.0 * hEdge));

        // Maximum allowed linear peak: 0 dB at res=0, ~+1.5 dB at default res=0.5, smoothly up to +4.2 dB at res=1.0.
        // Guarantees filtering NEVER causes a sudden volume jump on mastered club tracks.
        auto maxPeakFor = [](double x) {
            return 1.0 + 0.14 * x + 0.48 * x * x;  // 1.00 (0 dB) @0, 1.19 (+1.5 dB) @0.5, 1.62 (+4.2 dB) @1.0
        };

        if (style == FilterStyle::Smooth) {
            // 4th-order Butterworth baseline: k1 = 0.76537, k2 = 1.84776 -> 0.00 dB flat passband, -24 dB/oct.
            // Turning PARAMETER up smoothly lowers k1 (and gently k2) for velvety Xone-style resonance.
            auto make24 = [&](double x, double& k1, double& k2, double& comp, double& sat) {
                double s = x * x;
                k1 = 0.76536686 - 0.30 * x - 0.28 * s;  // 0.765 @0, 0.545 @0.5, 0.185 @1.0
                k2 = 1.84775907 - 0.30 * x - 0.35 * s;  // 1.848 @0, 1.610 @0.5, 1.198 @1.0
                double pk = svf4Peak(k1, k2);
                double cap = maxPeakFor(x);
                comp = (pk > cap) ? (cap / pk) : 1.0;
                // Gentle headroom saturation on the bandpass resonator (only engages above ~0.85 peak).
                sat = x > 0.35 ? 0.18 * (x - 0.35) / 0.65 : 0.0;
            };
            make24(resL, lk, l2k, lc, lSat);
            make24(resH, hk, h2k, hc, hSat);
            lDrive = hDrive = 0.0;
            designSvf(fcL, lk, &la1, &la2, &la3);
            designSvf(fcL, l2k, &l2a1, &l2a2, &l2a3);
            designSvf(fcH, hk, &ha1, &ha2, &ha3);
            designSvf(fcH, h2k, &h2a1, &h2a2, &h2a3);
        } else if (style == FilterStyle::Warm) {
            // 24 dB/oct warm analog-modeled OTA dual-SVF (Xone:96 / Model 1 character):
            // Slightly rounder resonance and gentle interstage tanh warmth, unconditionally click-free under fast sweeps.
            auto makeWarm = [&](double x, double& k1, double& k2, double& comp, double& sat, double& drv) {
                double s = x * x;
                k1 = 0.76536686 - 0.34 * x - 0.25 * s;  // 0.765 @0, 0.533 @0.5, 0.175 @1.0
                k2 = 1.78 - 0.32 * x - 0.32 * s;
                double pk = svf4Peak(k1, k2);
                double cap = maxPeakFor(x) * 1.03;      // tiny +0.25 dB analog presence, still <= +1.8 dB @default
                comp = (pk > cap) ? (cap / pk) : 1.0;
                sat = 0.12 + 0.14 * x;                  // warm OTA resonator saturation
                drv = 0.35 + 0.20 * x;                  // subtle interstage analog warmth (tanh(v*drv)/drv)
            };
            makeWarm(resL, lk, l2k, lc, lSat, lDrive);
            makeWarm(resH, hk, h2k, hc, hSat, hDrive);
            designSvf(fcL, lk, &la1, &la2, &la3);
            designSvf(fcL, l2k, &l2a1, &l2a2, &l2a3);
            designSvf(fcH, hk, &ha1, &ha2, &ha3);
            designSvf(fcH, h2k, &h2a1, &h2a2, &h2a3);
        } else {
            // FilterStyle::Clean: 12 dB/oct ZDF SVF, Butterworth flat at min, ultra-clean ~+0.8 dB at default.
            auto make12 = [&](double x, double& k, double& comp, double& sat) {
                k = M_SQRT2 - 0.60 * x - 0.52 * x * x;  // 1.414 (Q=0.71) @0, 0.984 (Q=1.02) @0.5, 0.294 (Q=3.4) @1.0
                double pk = svfPeak(k);
                double cap = maxPeakFor(x);
                comp = (pk > cap) ? (cap / pk) : 1.0;
                sat = x > 0.45 ? 0.15 * (x - 0.45) / 0.55 : 0.0;
            };
            make12(resL, lk, lc, lSat);
            make12(resH, hk, hc, hSat);
            lDrive = hDrive = 0.0;
            designSvf(fcL, lk, &la1, &la2, &la3);
            designSvf(fcH, hk, &ha1, &ha2, &ha3);
        }
    }

    // In place, like rekordbox's processEffectConcrete: out = dry*in + lpf*gL + hpf*gH.
    void process(float* L, float* R, int n, double knob, double param, bool on, double newFs,
                 FilterStyle style = FilterStyle::Smooth) {
        if (newFs != fs) reset(newFs);
        if ((int)style != cStyle) {
            if (cStyle >= 0) clearStates();
            cp = -1e9;
        }
        double tp = clampd(knob, 0, 1) * 255.0, tr = clampd(param, 0, 1) * 255.0;
        if (p < 0) p = tp, r = tr;
        float* ch[2] = {L, R};
        const bool djmXfade = (style == FilterStyle::Djm);
        for (int i = 0; i < n; i++) {
            p += (tp - p) * aSmooth;
            r += (tr - r) * aSmooth;
            if (fabs(p - cp) > 1e-3 || fabs(r - cr) > 1e-3 || cStyle != (int)style) coefficients(style);
            double tD = 1, tL = 0, tH = 0;
            if (on) {
                if (djmXfade) {
                    if (p < 128) tD = clampd((p - 110.0) / 16.0, 0.0, 1.0), tL = 1.0 - tD;
                    else tH = clampd((p - 130.0) / 16.0, 0.0, 1.0), tD = 1.0 - tH;
                } else {
                    // Tight, phase-transparent crossfade right next to the 126..130 dead zone where fc is ~20 kHz / ~20 Hz.
                    if (p < 128) tD = clampd((p - 120.0) / 6.0, 0.0, 1.0), tL = 1.0 - tD;
                    else tH = clampd((p - 130.0) / 6.0, 0.0, 1.0), tD = 1.0 - tH;
                }
            }
            gD += clampd(tD - gD, -ramp, ramp);
            gL += clampd(tL - gL, -ramp, ramp);
            gH += clampd(tH - gH, -ramp, ramp);
            double wl = gL * lc, wh = gH * hc;
            for (int c = 0; c < 2; c++) {
                if (!ch[c]) continue;
                double x = ch[c][i], l = 0, h = 0, dummy = 0;
                if (style == FilterStyle::Smooth) {
                    double l1, h1;
                    lp[c].runSat(x, la1, la2, la3, lk, lSat, &l1, &dummy);
                    lp2[c].run(l1, l2a1, l2a2, l2a3, l2k, &l, &dummy);
                    hp[c].runSat(x, ha1, ha2, ha3, hk, hSat, &dummy, &h1);
                    hp2[c].run(h1, h2a1, h2a2, h2a3, h2k, &dummy, &h);
                } else if (style == FilterStyle::Warm) {
                    double l1, h1;
                    lp[c].runSat(x, la1, la2, la3, lk, lSat, &l1, &dummy);
                    l1 = fastTanh(l1 * lDrive) / lDrive;
                    lp2[c].run(l1, l2a1, l2a2, l2a3, l2k, &l, &dummy);
                    hp[c].runSat(x, ha1, ha2, ha3, hk, hSat, &dummy, &h1);
                    h1 = fastTanh(h1 * hDrive) / hDrive;
                    hp2[c].run(h1, h2a1, h2a2, h2a3, h2k, &dummy, &h);
                } else if (style == FilterStyle::Clean) {
                    lp[c].runSat(x, la1, la2, la3, lk, lSat, &l, &dummy);
                    hp[c].runSat(x, ha1, ha2, ha3, hk, hSat, &dummy, &h);
                } else {
                    lp[c].run(x, la1, la2, la3, lk, &l, &dummy);
                    hp[c].run(x, ha1, ha2, ha3, hk, &dummy, &h);
                }
                ch[c][i] = (float)(gD * x + wl * l + wh * h);
            }
        }
        for (int c = 0; c < 2; c++) {
            if (!lp[c].ok() || !hp[c].ok() || !lp2[c].ok() || !hp2[c].ok())
                clearStates();
        }
    }
};

// ---- biquads for the EQs -------------------------------------------------------------------------------------
// Digital biquad from an analog prototype (b2 s^2 + b1 s + b0) / (a2 s^2 + a1 s + a0) by the bilinear transform
// with K = 2 fs (the prototypes use rekordbox's pre-warped w0 = 2 fs tan(pi f0 / fs)).
struct Coefs { double b0, b1, b2, a1, a2; };
static inline Coefs bilinear(double fs, double b2, double b1, double b0, double a2, double a1, double a0) {
    double K = 2 * fs, K2 = K * K;
    double d0 = a2 * K2 + a1 * K + a0;
    Coefs c;
    c.b0 = (b2 * K2 + b1 * K + b0) / d0;
    c.b1 = (2 * b0 - 2 * b2 * K2) / d0;
    c.b2 = (b2 * K2 - b1 * K + b0) / d0;
    c.a1 = (2 * a0 - 2 * a2 * K2) / d0;
    c.a2 = (a2 * K2 - a1 * K + a0) / d0;
    return c;
}
static inline double prewarp(double fs, double f0) { return 2 * fs * tan(M_PI * f0 / fs); }

// rekordbox's Filter::make_eq_high_shelving / make_eq_low_shelving / make_eq_peaking (see docs/dsp/eq.md).
static inline Coefs highShelf(double fs, double f0, double d, double dB) {
    double A = pow(10, dB / 20), w = prewarp(fs, f0), sA = sqrt(A);
    if (A >= 1) return bilinear(fs, A, A * d * w, A * w * w, 1, d * sA * w, A * w * w);
    return bilinear(fs, A, d * sA * w, w * w, 1, d * w, w * w);
}
static inline Coefs lowShelf(double fs, double f0, double d, double dB) {
    double A = pow(10, dB / 20), w = prewarp(fs, f0), sA = sqrt(A);
    if (A >= 1) return bilinear(fs, 1, d * w, w * w, 1, d * w / sA, w * w / A);
    return bilinear(fs, 1, d * sA * w, A * w * w, 1, d * w, w * w);
}
static inline Coefs peaking(double fs, double f0, double q, double dB) {
    double A = pow(10, dB / 20), w = prewarp(fs, f0);
    if (A >= 1) return bilinear(fs, 1, A * w / q, w * w, 1, w / q, w * w);
    return bilinear(fs, 1, w / q, w * w, 1, w / (q * A), w * w);
}
static inline Coefs butterLP(double fs, double f0) {
    double w = prewarp(fs, f0);
    return bilinear(fs, 0, 0, w * w, 1, M_SQRT2 * w, w * w);
}
static inline Coefs butterHP(double fs, double f0) {
    double w = prewarp(fs, f0);
    return bilinear(fs, 1, 0, 0, 1, M_SQRT2 * w, w * w);
}

// Direct form I in double: changing coefficients mid-stream is benign (rekordbox's TDF-II rebuilds its state to
// get the same behaviour).
struct Biquad {
    Coefs c{1, 0, 0, 0, 0};
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    inline double run(double x) {
        double y = c.b0 * x + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
        x2 = x1, x1 = x, y2 = y1, y1 = y;
        return y;
    }
    void clear() { x1 = x2 = y1 = y2 = 0; }
    bool ok() const { return isfinite(y1) && isfinite(y2) && fabs(y1) < 1e6; }
};

// ---- DJM-900NXS2 EQ (rekordbox's default EQ type) ------------------------------------------------------------
// The same three filters and gain laws as EqualizerNXS2 (high shelf 2.2 kHz, bell 1 kHz from rekordbox's own
// tables, low shelf 250 Hz; +6 .. -26 dB), with a fixed smoothing time instead of "spread over one audio buffer"
// (a fast cut with small buffers changed by up to 26 dB in 1.5 ms, a thump on bass) and the knob read every
// buffer (rekordbox's dirty flag could drop a change).
struct Nxs2Eq {
    void reclaim() { *this = Nxs2Eq(); }
    static constexpr int kMaxCh = 8;  // constexpr: std::min binds it by reference (an -O0 link needs a definition otherwise)
    double fs = 0;
    double k[3] = {-1, -1, -1};      // smoothed knobs (HI, MID, LOW), 0..255
    double made[3] = {-1e9, -1e9, -1e9};
    Biquad f[3][kMaxCh];
    double a = 0;
    const int16_t* knobTable = nullptr;  // rekordbox's MID tables: knob -> index -> Q, dB
    const float* qTable = nullptr;
    const float* gainTable = nullptr;

    void reset(double newFs) {
        fs = newFs;
        for (int b = 0; b < 3; b++) {
            k[b] = -1, made[b] = -1e9;
            for (auto& q : f[b]) q = Biquad();
        }
        a = onePole(fs, 5.0) ;
    }
    // HI and LOW: rekordbox's closed form (0x102ab6750..).
    static double shelfDb(double k) {
        k = clampd(k, 0, 255);
        if (k < 126) return -20 * (1.15 - k / 126) * (1.15 - k / 126) + 0.45;
        if (k <= 129) return 0;
        return (k - 129) / 21;
    }
    void midLaw(double k, double* q, double* dB) const {
        k = clampd(k, 0, 255);
        int k0 = (int)floor(k), k1 = std::min(k0 + 1, 255);
        double t = k - k0;
        int i0 = knobTable[k0], i1 = knobTable[k1];
        *q = qTable[i0] + (qTable[i1] - qTable[i0]) * t;
        *dB = gainTable[i0] + (gainTable[i1] - gainTable[i0]) * t;
    }
    Coefs design(int b, double kb) const {
        if (b == 0) return highShelf(fs, 2200, 2.0, shelfDb(kb));
        if (b == 2) return lowShelf(fs, 250, 1.5, shelfDb(kb));
        double q, dB;
        midLaw(kb, &q, &dB);
        return peaking(fs, 1000, q, dB);
    }
    // ch[c] + start .. + n, in place; target knobs 0..255.
    void process(float* const* ch, int nch, int start, int n, const float target[3], double newFs) {
        if (newFs != fs) reset(newFs);
        nch = std::min(nch, kMaxCh);
        for (int b = 0; b < 3; b++)
            if (k[b] < 0) k[b] = target[b];
        const int step = 16;  // coefficients follow the smoothed knobs every 16 samples
        for (int i0 = 0; i0 < n; i0 += step) {
            int m = std::min(step, n - i0);
            double am = 1 - pow(1 - a, m);
            for (int b = 0; b < 3; b++) {
                k[b] += (target[b] - k[b]) * am;
                if (fabs(k[b] - target[b]) < 1e-3) k[b] = target[b];
                if (fabs(k[b] - made[b]) > 1e-3) {
                    made[b] = k[b];
                    Coefs c = design(b, k[b]);
                    for (int c2 = 0; c2 < nch; c2++) f[b][c2].c = c;
                }
            }
            for (int c = 0; c < nch; c++) {
                float* s = ch[c] + start + i0;
                for (int i = 0; i < m; i++) s[i] = (float)f[2][c].run(f[1][c].run(f[0][c].run(s[i])));
            }
        }
        for (int b = 0; b < 3; b++)
            for (int c = 0; c < nch; c++)
                if (!f[b][c].ok()) f[b][c].clear();
    }
};

// ---- Isolator ------------------------------------------------------------------------------------------------
// rekordbox's 3-band Linkwitz-Riley 4th-order split at 284 / 4752 Hz with its gain table (true kill at 0); the
// band gains move with a ~8 ms smoothing curve instead of a 3.3 ms straight ramp (a full bass kill in 3.3 ms is
// close to gating 50 Hz content: a click).
struct Isolator {
    void reclaim() { *this = Isolator(); }
    static constexpr int kMaxCh = 8;  // constexpr: std::min binds it by reference (an -O0 link needs a definition otherwise)
    double fs = 0;
    double g[3] = {-1, -1, -1};  // smoothed gains HI, MID, LOW
    double a = 0;
    Biquad lo1[kMaxCh], lo2[kMaxCh], mh1[kMaxCh], mh2[kMaxCh], ml1[kMaxCh], ml2[kMaxCh], hi1[kMaxCh], hi2[kMaxCh];

    void reset(double newFs) {
        fs = newFs;
        g[0] = g[1] = g[2] = -1;
        a = onePole(fs, 8.0 / 3);  // time constant 2.7 ms: 95% of the way in 8 ms
        Coefs lpLo = butterLP(fs, 284), hpLo = butterHP(fs, 284), lpHi = butterLP(fs, 4752), hpHi = butterHP(fs, 4752);
        for (int c = 0; c < kMaxCh; c++) {
            lo1[c] = lo2[c] = Biquad(), lo1[c].c = lo2[c].c = lpLo;
            mh1[c] = mh2[c] = Biquad(), mh1[c].c = mh2[c].c = hpLo;
            ml1[c] = ml2[c] = Biquad(), ml1[c].c = ml2[c].c = lpHi;
            hi1[c] = hi2[c] = Biquad(), hi1[c].c = hi2[c].c = hpHi;
        }
    }
    void process(float* const* ch, int nch, int start, int n, const double target[3], double newFs) {
        if (newFs != fs) reset(newFs);
        nch = std::min(nch, kMaxCh);
        for (int b = 0; b < 3; b++)
            if (g[b] < 0) g[b] = target[b];
        double g0[3] = {g[0], g[1], g[2]};
        for (int c = 0; c < nch; c++) {
            float* s = ch[c] + start;
            double gh = g0[0], gm = g0[1], gl = g0[2];
            for (int i = 0; i < n; i++) {
                gh += (target[0] - gh) * a, gm += (target[1] - gm) * a, gl += (target[2] - gl) * a;
                double x = s[i];
                double lo = lo2[c].run(lo1[c].run(x));
                double mid = ml2[c].run(ml1[c].run(mh2[c].run(mh1[c].run(x))));
                double hi = hi2[c].run(hi1[c].run(x));
                s[i] = (float)(gl * lo + gm * mid + gh * hi);
            }
            if (c == nch - 1) g[0] = gh, g[1] = gm, g[2] = gl;
            if (!lo2[c].ok() || !hi2[c].ok() || !ml2[c].ok()) reset(fs);
        }
    }
};

// ---- Reverb --------------------------------------------------------------------------------------------------
// Replaces ReverbCore's 5 parallel combs + 2 allpasses per channel (a 1979-style Schroeder/Moorer reverb: metallic
// ring, grainy tail) with an 8-line feedback delay network: input diffusion (4 allpasses per channel), a
// Householder feedback matrix (every line feeds every other: dense, smooth tail), slowly modulated delays (no
// fixed resonances) and per-line damping so highs die out faster than lows. Its decay time and room size are
// rekordbox's own (read from its combs every block); the caller matches its level to rekordbox's network.
// Fixed pool of FDN buffers, made off the audio thread (Fdn::prepare() on the main thread; lazily on first use in
// the offline test). The audio thread only takes and gives buffers (atomics: no malloc, no lock, no log). A
// buffer that is given back is dirty; scrubPool() (main thread, every tick) zeroes it. If the audio thread needs
// one before that happened it zeroes a dirty one itself (a ~1.2 MB memset, still no allocation).
static const int kFdnN = 8, kFdnLen = 1 << 15, kFdnAp = 4096;
struct FdnPool {
    static const int K = 8;  // reverbs running at once (rekordbox has a handful of FX units); more keep rekordbox's own
    static size_t floats() { return (size_t)kFdnN * kFdnLen + 8 * kFdnAp; }
    std::atomic<float*> buf[K] = {};
    std::atomic<int> st[K] = {};  // 0 free and clean, 1 in use, 2 dirty, 3 being scrubbed
    std::atomic<bool> ready{false};
    void init() {
        if (ready.load(std::memory_order_acquire)) return;
        for (int i = 0; i < K; i++) {
            float* p = (float*)calloc(floats(), sizeof(float));
            if (p) memset(p, 0, floats() * sizeof(float));  // touch every page now, not in the audio thread
            buf[i].store(p), st[i].store(p ? 0 : 1);
        }
        ready.store(true, std::memory_order_release);
    }
    float* take() {
        if (!ready.load(std::memory_order_acquire)) return nullptr;
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < K; i++) {
                int want = pass == 0 ? 0 : 2, e = want;
                if (st[i].compare_exchange_strong(e, 1)) {
                    float* p = buf[i].load();
                    if (want == 2) memset(p, 0, floats() * sizeof(float));
                    return p;
                }
            }
        return nullptr;
    }
    void give(float* p) {
        for (int i = 0; i < K; i++)
            if (buf[i].load() == p) return st[i].store(2);
    }
    void scrub() {  // main thread
        for (int i = 0; i < K; i++) {
            int e = 2;
            if (st[i].compare_exchange_strong(e, 3)) {
                memset(buf[i].load(), 0, floats() * sizeof(float));
                st[i].store(0);
            }
        }
    }
};

struct Fdn {
    static const int N = 8, kLen = 1 << 15;  // per line: up to 0.34 s at 96 kHz
    float* buf = nullptr;                    // N lines of kLen, then the diffusers
    static const int kApLen = 4096;
    int w = 0;                               // write index (shared by the lines)
    double fs = 0;
    double delay[N] = {};                    // smoothed line lengths, samples
    double lp[N] = {};                       // damping filter states
    double phase[N] = {};
    int apW[2][4] = {};
    double t60 = -1, scale = -1;

    // milliseconds at room size 50 (rekordbox's combs span 21.5 .. 41.5 ms there); mutually prime-ish
    static constexpr double kMs[N] = {31.71, 37.11, 40.23, 44.14, 50.47, 56.89, 61.73, 68.71};
    static constexpr double kApMs[2][4] = {{4.77, 3.59, 12.73, 9.31}, {5.13, 3.27, 13.41, 8.89}};

    static FdnPool& pool() {
        static FdnPool p;
        return p;
    }
    static void prepare() { pool().init(); }     // main thread, before the audio thread can need a buffer
    static void scrubPool() { pool().scrub(); }  // main thread, every tick
    bool alloc() {  // audio thread: a clean buffer from the pool (never allocates); false when all are taken
        if (!buf) {
            if (!pool().ready.load()) pool().init();  // only the offline test gets here
            buf = pool().take();
        }
        return buf != nullptr;
    }
    void release() {  // give the buffer back (it is scrubbed off the audio thread)
        if (buf) pool().give(buf);
        buf = nullptr;
    }
    void reclaim() {  // forget everything, including the buffer
        release();
        *this = Fdn();
    }
    void renew() {  // silence: swap in a clean buffer rather than clearing this one
        float* old = buf;
        buf = nullptr;
        double keep = fs;
        *this = Fdn();
        fs = keep;
        buf = pool().take();
        if (old) {
            if (buf) pool().give(old);
            else buf = old, memset(buf, 0, FdnPool::floats() * sizeof(float));  // pool empty: clear it in place
        }
    }
    void clear() { renew(); }  // silence, same rate
    float* line(int j) { return buf + (size_t)j * kLen; }
    float* ap(int c, int k) { return buf + (size_t)N * kLen + (size_t)(c * 4 + k) * kApLen; }

    inline double diffuse(int c, double x) {
        for (int k = 0; k < 4; k++) {
            int len = std::min(kApLen - 1, (int)(kApMs[c][k] * 0.001 * fs * std::max(0.6, std::min(scale, 1.6))));
            float* a = ap(c, k);
            int r = (apW[c][k] - len) & (kApLen - 1);
            double d = a[r];
            double v = x + 0.6 * d;  // allpass: g = 0.6
            a[apW[c][k]] = (float)v;
            apW[c][k] = (apW[c][k] + 1) & (kApLen - 1);
            x = d - 0.6 * v;
        }
        return x;
    }

    // In place on L/R (n samples): replaces the input with the reverb's wet signal (like rekordbox's combs).
    // decay: T60 in seconds; room: rekordbox's room scale (1 at size 50).
    void process(float* L, float* R, int n, double decay, double room, double newFs) {
        if (!buf) return;
        if (fs == 0) fs = newFs;  // the first block: the buffer is as clean as it gets (renew took a second one from the pool)
        else if (newFs != fs) {
            renew();
            fs = newFs;
        }
        decay = clampd(decay, 0.05, 30);
        room = clampd(room, 0.2, 2.4);
        if (scale < 0) {
            scale = room;
            for (int j = 0; j < N; j++) delay[j] = kMs[j] * 0.001 * fs * room;
        }
        t60 = decay;
        const double aDelay = onePole(fs, 60);  // room size changes glide (like rekordbox's)
        const double depth = 0.00022 * fs;      // modulation: +-0.22 ms
        double gain[N], damp[N];
        for (int j = 0; j < N; j++) {
            double target = kMs[j] * 0.001 * fs * room;
            double d = delay[j] + (target - delay[j]) * (1 - pow(1 - aDelay, n));
            double g = pow(10, -3 * d / (decay * fs));                // DC: decays to -60 dB in T60
            double gHi = pow(10, -3 * d / (decay * 0.45 * fs));        // highs: in 45% of T60
            double r = gHi / g;
            gain[j] = g, damp[j] = (1 - r) / (1 + r);
        }
        scale = room;
        static const double outL[N] = {1, 0.45, -1, -0.45, 1, -0.45, -1, 0.45};
        static const double outR[N] = {0.45, 1, 0.45, -1, -0.45, 1, -0.45, -1};
        for (int i = 0; i < n; i++) {
            double xl = diffuse(0, L[i]), xr = diffuse(1, R[i]);
            double y[N], sum = 0;
            for (int j = 0; j < N; j++) {
                double target = kMs[j] * 0.001 * fs * room;
                delay[j] += (target - delay[j]) * aDelay;
                double dd = delay[j];
                if (j < 4) {  // four lines are modulated, at different slow rates
                    phase[j] += (0.31 + 0.17 * j) / fs;
                    if (phase[j] >= 1) phase[j] -= 1;
                    dd += depth * sin(2 * M_PI * phase[j]);
                }
                dd = clampd(dd, 2, kLen - 4);
                double rp = w - dd;
                int r0 = (int)floor(rp);
                double fr = rp - r0;
                float* ln = line(j);
                double a = ln[r0 & (kLen - 1)], b = ln[(r0 + 1) & (kLen - 1)];
                double v = a + (b - a) * fr;
                lp[j] = v * (1 - damp[j]) + lp[j] * damp[j];  // damping
                y[j] = lp[j] * gain[j];
                sum += y[j];
            }
            double h = sum * (2.0 / N);  // Householder reflection: x - 2/N * sum
            double ol = 0, orr = 0;
            for (int j = 0; j < N; j++) {
                ol += outL[j] * y[j], orr += outR[j] * y[j];
                double in = (j & 1) ? xr : xl;
                line(j)[w] = (float)(y[j] - h + 0.5 * in);
            }
            w = (w + 1) & (kLen - 1);
            L[i] = (float)(ol * 0.35), R[i] = (float)(orr * 0.35);
        }
        for (int j = 0; j < N; j++)
            if (!isfinite(lp[j])) { clear(); return; }
    }
};

}  // namespace bfx
