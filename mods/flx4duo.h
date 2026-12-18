// Two DDJ-FLX4s (flx4duo): the parts that know nothing of rekordbox, so tools/dev/flx4duo_test.cpp can test them.
// mods/flx4.cpp drives both controllers with them. Sides: 0 and 1 the first FLX4's left and right, 2 and 3 the second's.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

namespace flx4duo {

// The deck (0-3) a side has: the first FLX4 decks 1/2, the second 3/4; the other way round when swapped.
inline int pairDeck(int side, bool swapped) { return (side & 1) + 2 * ((side >> 1) ^ (swapped ? 1 : 0)); }

// rekordbox's name for a controller: `want`, or for a second one with the same name `want` + "-2" (macOS/juce)
// or "2- " + `want` (Windows WinMM).
inline bool sameModel(const std::string& name, const std::string& want) {
    if (name == want) return true;
    if (name.size() >= want.size() + 2 && name.compare(0, want.size(), want) == 0 && name[want.size()] == '-'
        && name.find_first_not_of("0123456789", want.size() + 1) == std::string::npos)
        return true;
    size_t dash = name.find("- ");
    if (dash > 0 && dash != std::string::npos && name.find_first_not_of("0123456789") == dash
        && name.compare(dash + 2, std::string::npos, want) == 0)
        return true;
    return false;
}

// Which connected controller is which unit. One that is already a unit stays it; new ones fill the free places. A single
// one is always the first unit: *moved says the second unit became it (its sides' decks go along).
struct Units { void* dev[2] = {nullptr, nullptr}; bool moved = false; };
inline Units assign(void* const (&now)[2], const std::vector<void*>& present) {
    Units out;
    auto has = [&](void* d) { for (void* p : present) if (p == d) return d != nullptr; return false; };
    for (int u = 0; u < 2; u++) if (has(now[u])) out.dev[u] = now[u];
    if (!out.dev[0] && out.dev[1]) out.dev[0] = out.dev[1], out.dev[1] = nullptr, out.moved = true;
    for (void* p : present) {
        if (p == out.dev[0] || p == out.dev[1]) continue;
        if (!out.dev[0]) out.dev[0] = p;
        else if (!out.dev[1]) out.dev[1] = p;
    }
    return out;
}

// The one crossfader both FLX4s have: the one that moved it last has it; the other takes it over once it is where the
// crossfader is, or moves across that. Called from both controllers' MIDI threads.
class Crossfader {
public:
    bool msb(int unit, int v) {  // a new position (0-127): true if it goes to rekordbox
        std::lock_guard<std::mutex> l(lock_);
        int prev = phys_[unit];
        phys_[unit] = v;
        if (!has_[unit]) {
            bool at = last_ < 0 || std::abs(v - last_) <= 2 || (prev >= 0 && (std::abs(prev - last_) <= 2 || (prev - last_) * (v - last_) < 0));
            if (!at) return false;
            has_[unit] = true;
        }
        has_[unit ^ 1] = false;
        last_ = v;
        return true;
    }
    bool lsb(int unit) {  // the fine part of the position sent just before
        std::lock_guard<std::mutex> l(lock_);
        return has_[unit];
    }
    void forget(int unit) {  // unplugged: where its fader is isn't known any more
        std::lock_guard<std::mutex> l(lock_);
        phys_[unit] = -1, has_[unit] = false;
    }
    void moved() {  // the second unit became the first (assign)
        std::lock_guard<std::mutex> l(lock_);
        phys_[0] = phys_[1], has_[0] = has_[1], phys_[1] = -1, has_[1] = false;
    }
private:
    std::mutex lock_;
    int phys_[2] = {-1, -1}, last_ = -1;
    bool has_[2] = {false, false};
};

// The beat FX controls come on channel 5 or 6 (FX1 / FX2), as CH SELECT is set. With two FLX4s each has one FX unit
// whatever its lever says, so should an FLX4 send a press on both channels (CH SELECT at 1&2; not checked with one),
// it would count twice and FX ON would go on and off: the second is dropped. One per controller (its MIDI thread).
class FxEcho {
public:
    bool echo(uint8_t status, uint8_t n, uint8_t v, double now) {
        bool same = (status ^ status_) == 1 && n == n_ && v == v_ && now - at_ < 0.01;
        if (same) { status_ = 0; return true; }
        status_ = status, n_ = n, v_ = v, at_ = now;
        return false;
    }
private:
    uint8_t status_ = 0, n_ = 0, v_ = 0;
    double at_ = -1;
};

}  // namespace flx4duo
