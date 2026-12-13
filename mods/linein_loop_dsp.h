// linein's input loops: a deck's input, recorded all the time, and a part of it played over and over in place of the
// live input. No rekordbox in here: linein.cpp gives it each audio block and the tempo.
//
// What the deck plays of its input (after the resampler, at the engine's rate) goes into a ring of kLoopRing frames.
// LOOP IN marks the frame being recorded; LOOP OUT makes [in, in + length) the loop. The recording goes on while the
// loop plays, so a loop can be doubled past where LOOP OUT was pressed (the recording stays ahead of what plays), and
// stops half a ring after the loop's start, so that the loop itself is never overwritten, also not for a while after
// it is left (RELOOP). The input itself is read on all the time: leaving the loop is back at the live input, where the
// record is by then.
//
// Every jump (the loop's end to its start, into the loop, out of it) is a crossfade of kLoopFade frames: what played
// before the jump plays on under it, fading out. The two sides of a loop point are the same moment of two bars, so
// the fade is an equal-gain one.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>
#include "linein_loop.h"

namespace linein {

const uint64_t kLoopRing = 1u << 22;           // frames: 95 s at 44.1 kHz, 32 MB in stereo
const uint64_t kLoopMaxBlock = 4096;           // frames in one block
const uint64_t kLoopMax = kLoopRing / 2 - 2 * kLoopMaxBlock;  // the longest loop: 47 s at 44.1 kHz
const uint64_t kLoopMin = 1024;                // the shortest: 23 ms
const int kLoopFade = 256;                     // 6 ms

class Looper {
public:
    // ---- any thread
    void press(LoopAction a) { queue_[queued_.fetch_add(1, std::memory_order_relaxed) & 15].store(a, std::memory_order_release); }
    LoopState state() const {
        LoopState s;
        s.phase = phase_.load(std::memory_order_relaxed), s.seconds = seconds_.load(std::memory_order_relaxed);
        s.beats = beats_.load(std::memory_order_relaxed), s.tempo = beat.load(std::memory_order_relaxed) > 0;
        return s;
    }
    std::atomic<double> beat{0};         // the input's beat in s, 0: not known
    std::atomic<bool> quantize{true};    // LOOP OUT makes the loop a whole number of beats

    // ---- the main thread, with the deck's lock held: the ring (kLoopRing stereo frames) in, or out (an empty one).
    // Everything starts over; the ring it had is left in `ring`, to be freed outside the lock.
    void swapRing(std::vector<float>& ring) {
        ring_.swap(ring);
        clear();
        for (auto& q : queue_) q.store(0, std::memory_order_relaxed);
        queued_.store(0, std::memory_order_relaxed), taken_ = 0;
        beat.store(0, std::memory_order_relaxed);
    }
    bool hasRing() const { return !ring_.empty(); }  // (the main thread: the only one that changes it)

    // ---- the audio thread, with the deck's lock held: the live input's block, recorded; replaced by the loop while one
    // plays. True: it wrote something other than the live input.
    bool process(float* l, float* r, int n, double rate) {
        if (ring_.empty() || n < 1 || (uint64_t)n > kLoopMaxBlock || !(rate > 0)) return false;
        if (rate != rate_.load(std::memory_order_relaxed)) clear(), rate_.store(rate, std::memory_order_relaxed);
        presses();
        uint64_t w = written_.load(std::memory_order_relaxed);
        if (looping_ && w + (uint64_t)n > in_ + kLoopRing / 2) stopped_ = true;
        else {
            if (stopped_) stopped_ = false, from_.store(w, std::memory_order_relaxed);  // (the input in between is missing)
            for (int i = 0; i < n; i++) {
                float* f = frame(w + (uint64_t)i);
                f[0] = l[i], f[1] = r[i];
            }
            written_.store(w + (uint64_t)n, std::memory_order_release);
        }
        bool wrote = looping_ || fade_ > 0;
        if (wrote) play(l, r, n);
        publish();
        return wrote;
    }

    // ---- the main thread: the input's beat, measured on the recording near `beat` (s; rekordbox's tempo for an input
    // is a whole number of BPM, up to 0.4 % off: a loop of 4 beats would slip 7 ms against the other deck each time
    // round). How much louder the input gets every 2 ms, compared with itself 16 beats earlier (8 while there isn't
    // enough yet): the distance within 1 % of those beats at which the two are most alike. `beat` itself when nothing
    // stands out or too little is recorded.
    double measureBeat(double beat) const {
        double rate = rate_.load(std::memory_order_relaxed);
        if (ring_.empty() || !(beat > 0) || !(rate > 0)) return beat;
        uint64_t w = written_.load(std::memory_order_acquire), from = from_.load(std::memory_order_relaxed);
        uint64_t have = std::min(w - from, kLoopRing / 2);
        const int hop = std::max(1, (int)std::lround(rate / 500));
        const double hops = beat * rate / hop;  // per beat
        int lagBeats = 16;
        auto needed = [&] { return (uint64_t)((lagBeats * 1.5 * hops * 1.02 + 16) * hop); };
        if (have < needed()) lagBeats = 8;
        if (have < needed()) return beat;
        const int count = (int)(needed() / (uint64_t)hop), lo = (int)std::floor(lagBeats * hops * 0.99), hi = (int)std::ceil(lagBeats * hops * 1.01);
        const int window = count - hi - 1;
        if (window < 100 || hi - lo < 2) return beat;
        std::vector<float> rise((size_t)count);
        uint64_t start = w - (uint64_t)count * (uint64_t)hop;
        double smooth = 0, before = 0, mean = 0;
        for (int k = 0; k < count; k++) {
            double sum = 0;
            for (int i = 0; i < hop; i++) {
                const float* f = frame(start + (uint64_t)k * (uint64_t)hop + (uint64_t)i);
                sum += std::fabs(f[0] + f[1]);
            }
            smooth += 0.2 * (sum / hop - smooth);  // (about 10 ms: a bass note's own waves don't count)
            double level = std::log(1e-3 + smooth);
            rise[(size_t)k] = k ? (float)std::max(0.0, level - before) : 0;
            before = level, mean += rise[(size_t)k];
        }
        for (float& v : rise) v -= (float)(mean / count);
        const float* late = rise.data() + (count - window);
        std::vector<double> alike((size_t)(hi - lo + 1));
        double lateSq = 0;
        for (int i = 0; i < window; i++) lateSq += (double)late[i] * late[i];
        for (int lag = lo; lag <= hi; lag++) {
            double xy = 0, yy = 0;
            for (int i = 0; i < window; i++) xy += (double)late[i] * late[i - lag], yy += (double)late[i - lag] * late[i - lag];
            alike[(size_t)(lag - lo)] = lateSq > 0 && yy > 0 ? xy / std::sqrt(lateSq * yy) : 0;
        }
        size_t best = (size_t)(std::max_element(alike.begin(), alike.end()) - alike.begin());
        if (alike[best] < 0.3 || best == 0 || best + 1 == alike.size()) return beat;
        double a = alike[best - 1], b = alike[best], c = alike[best + 1], bend = a - 2 * b + c;
        double lag = lo + (double)best + (bend < 0 ? 0.5 * (a - c) / bend : 0);
        return lag * hop / rate / lagBeats;
    }

private:
    float* frame(uint64_t at) { return ring_.data() + 2 * (size_t)(at & (kLoopRing - 1)); }
    const float* frame(uint64_t at) const { return ring_.data() + 2 * (size_t)(at & (kLoopRing - 1)); }

    void clear() {
        inSet_ = looping_ = saved_ = stopped_ = false, fade_ = 0;
        from_.store(written_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        publish();
    }
    void publish() {
        double rate = rate_.load(std::memory_order_relaxed);
        if (inSet_ && written_.load(std::memory_order_relaxed) - in_ > kLoopMax) inSet_ = false;  // (too long ago to loop from)
        phase_.store(looping_ ? kLooping : inSet_ ? kLoopInSet : kNoLoop, std::memory_order_relaxed);
        seconds_.store(looping_ && rate > 0 ? exact_ / rate : 0, std::memory_order_relaxed);
        beats_.store(looping_ && beatFrames_ > 0 ? exact_ / beatFrames_ : 0, std::memory_order_relaxed);
    }

    // The buttons pressed since the last block, at its first frame.
    void presses() {
        for (int a; (a = queue_[taken_ & 15].exchange(0, std::memory_order_acquire)); taken_++) press_(a);
    }
    void press_(int action) {
        uint64_t w = written_.load(std::memory_order_relaxed);
        double beatNow = beat.load(std::memory_order_relaxed) * rate_.load(std::memory_order_relaxed);
        switch (action) {
            case kLoopIn:
                if (!looping_) in_ = w, inSet_ = true, saved_ = false;
                break;
            case kLoopOut: {
                if (looping_ || !inSet_) break;
                double since = (double)(w - in_), len = since;
                if (beatNow > 0 && quantize.load(std::memory_order_relaxed)) {
                    double beats = since / beatNow;
                    len = beatNow * (beats >= 0.75 ? std::max(1.0, std::round(beats)) : beats >= 0.375 ? 0.5 : 0.25);
                }
                if (len >= (double)kLoopMin && len <= (double)kLoopMax) start(len, beatNow);
                break;
            }
            case kLoop4Beats:
                if (looping_) leave();
                else if (beatNow > 0 && 4 * beatNow <= (double)kLoopMax) in_ = w, start(4 * beatNow, beatNow);
                break;
            case kLoopHalf:
                if (looping_ && exact_ / 2 >= (double)kLoopMin) resize(exact_ / 2);
                break;
            case kLoopDouble:
                if (looping_ && exact_ * 2 <= (double)kLoopMax) resize(exact_ * 2);
                break;
            case kLoopReloop:
                if (looping_) leave();
                else if (saved_ && w + kLoopMaxBlock <= in_ + kLoopRing) {
                    looping_ = true, inSet_ = false;
                    jump(in_, true, 0);
                }
                break;
        }
    }
    // The loop [in_, in_ + len) from now on, in step with the beat: LOOP OUT pressed a little late goes to the same
    // distance past the loop's start; a little early, the input plays on up to the loop's end.
    void start(double len, double beatNow) {
        uint64_t w = written_.load(std::memory_order_relaxed), since = w - in_;
        exact_ = len, len_ = (uint64_t)std::llround(len), beatFrames_ = beatNow;
        inSet_ = false, looping_ = saved_ = true;
        if (since < len_) pos_ = w, fade_ = 0;  // (what is being recorded: the live input itself)
        else jump(in_ + since % len_, true, 0);
    }
    void resize(double len) {
        exact_ = len, len_ = (uint64_t)std::llround(len);
        if (pos_ - in_ >= len_) jump(in_ + (pos_ - in_) % len_, false, pos_);
    }
    void leave() {
        looping_ = false;
        jump(0, false, pos_);
    }
    // Plays on at `to`, with what played until now (the live input, or the recording at `ghost`) fading out under it.
    void jump(uint64_t to, bool fromLive, uint64_t ghost) { pos_ = to, ghostLive_ = fromLive, ghost_ = ghost, fade_ = kLoopFade; }

    void play(float* l, float* r, int n) {
        for (int i = 0; i < n; i++) {
            float a = l[i], b = r[i];
            if (looping_) {
                if (pos_ >= in_ + len_) jump(in_, false, pos_);
                const float* f = frame(pos_++);
                a = f[0], b = f[1];
            }
            if (fade_ > 0) {
                const float* g = ghostLive_ ? nullptr : frame(ghost_++);
                float x = (float)fade_-- / (kLoopFade + 1);
                x = x * x * (3 - 2 * x);
                a += ((g ? g[0] : l[i]) - a) * x, b += ((g ? g[1] : r[i]) - b) * x;
            }
            l[i] = a, r[i] = b;
        }
    }

    std::vector<float> ring_;             // stereo, interleaved
    std::atomic<uint64_t> written_{0};    // frames recorded; the next goes to this one
    std::atomic<uint64_t> from_{0};       // the recording is without gaps from this frame on
    std::atomic<double> rate_{0};         // the engine's, which it is recorded at
    std::atomic<int> queue_[16] = {};     // the buttons pressed (LoopAction), 0: none
    std::atomic<unsigned> queued_{0};
    unsigned taken_ = 0;
    // the audio thread's
    bool inSet_ = false, looping_ = false, saved_ = false;  // LOOP IN pressed; a loop plays; there is one to go back to
    bool stopped_ = false;                // not recording: the loop would be overwritten
    uint64_t in_ = 0, len_ = 0, pos_ = 0; // the loop, and the frame that plays next
    double exact_ = 0, beatFrames_ = 0;   // its length before rounding (halved and doubled it stays exact); a beat's when it was made
    int fade_ = 0;                        // frames left of a jump's crossfade
    bool ghostLive_ = false;
    uint64_t ghost_ = 0;
    // for the display
    std::atomic<int> phase_{kNoLoop};
    std::atomic<double> seconds_{0}, beats_{0};
};

}  // namespace linein
