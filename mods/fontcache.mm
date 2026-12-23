// mac-only: caches CoreText CTFonts for HarfBuzz; no Windows equivalent, leave it out of a Windows build.
// fontcache: makes text drawing (most of the track list's paint time) cheaper.
//
// JUCE's text shaping builds a fresh HarfBuzz font for every run of text it draws, and HarfBuzz's
// CoreText backend then creates a CTFont for it (create_ct_font: CTFontCreateWithGraphicsFont plus
// font-descriptor work). Profiling showed that at ~17% of the main thread while lists repaint.
// CTFonts are immutable, so this hands out a shared one per (CGFont, size) instead.
//   config: fontcache=0 to disable
#include "../core/rbmod.h"
#include <CoreText/CoreText.h>
#include <list>
#include <mutex>
#include <stdint.h>
#include <string.h>
#include <unordered_map>

using namespace rbm;

static volatile bool g_on = true;
static std::mutex g_lock;

namespace {
struct FontKey {
    CGFontRef cg;
    uint64_t sizeBits;
    bool operator==(const FontKey& o) const { return cg == o.cg && sizeBits == o.sizeBits; }
};
struct FontKeyHash {
    size_t operator()(const FontKey& k) const {
        return std::hash<uintptr_t>{}((uintptr_t)k.cg) ^ (std::hash<uint64_t>{}(k.sizeBits) * 0x9e3779b97f4a7c15ULL);
    }
};
struct FontEntry {
    FontKey key;
    CTFontRef ct;
};
// Tiny lock-free per-thread MRU cache in front of g_lock; holds its own CFRetain on both CGFontRef
// and CTFontRef so cached entries remain valid even if g_lru later evicts them.
struct TlsFontCache {
    static constexpr size_t kCap = 8;
    FontEntry entries[kCap] = {};
    size_t count = 0;

    ~TlsFontCache() {
        if (quitting()) return;
        for (size_t i = 0; i < count; i++) {
            CFRelease(entries[i].ct);
            CFRelease(entries[i].key.cg);
        }
    }

    CTFontRef find(const FontKey& key) {
        for (size_t i = 0; i < count; i++) {
            if (entries[i].key == key) {
                FontEntry hit = entries[i];
                if (i > 0) {
                    for (size_t j = i; j > 0; j--) entries[j] = entries[j - 1];
                    entries[0] = hit;
                }
                return (CTFontRef)CFRetain(hit.ct);
            }
        }
        return nullptr;
    }

    void put(const FontKey& key, CTFontRef ct) {
        for (size_t i = 0; i < count; i++) {
            if (entries[i].key == key) return;
        }
        if (count == kCap) {
            CFRelease(entries[kCap - 1].ct);
            CFRelease(entries[kCap - 1].key.cg);
            count--;
        }
        for (size_t j = count; j > 0; j--) entries[j] = entries[j - 1];
        CFRetain(key.cg);
        entries[0] = {key, (CTFontRef)CFRetain(ct)};
        count++;
    }
};
}  // namespace

static const size_t kFontCap = 1024;
static std::list<FontEntry> g_lru;  // front = most recently used
static std::unordered_map<FontKey, std::list<FontEntry>::iterator, FontKeyHash> g_fonts;

// Returns a +1 reference, like the original (the caller releases it when its font data dies).
extern "C" CTFontRef rbm_hook_font_createCT(CGFontRef cgFont, double size) {
    auto orig = RBM_ORIG(font_createCT, CTFontRef (*)(CGFontRef, double));
    if (!g_on || !cgFont) return orig(cgFont, size);
    uint64_t bits = 0;
    memcpy(&bits, &size, sizeof bits);
    FontKey key{cgFont, bits};
    thread_local TlsFontCache tls;
    if (CTFontRef hit = tls.find(key)) return hit;
    {
        CTFontRef hit = nullptr;
        {
            std::lock_guard<std::mutex> l(g_lock);
            auto it = g_fonts.find(key);
            if (it != g_fonts.end()) {
                if (g_lru.size() >= kFontCap && it->second != g_lru.begin())
                    g_lru.splice(g_lru.begin(), g_lru, it->second);
                hit = (CTFontRef)CFRetain(it->second->ct);
            }
        }
        if (hit) {
            tls.put(key, hit);
            return hit;
        }
    }
    // Create outside the lock so CoreText work never blocks other threads.
    CTFontRef f = orig(cgFont, size);
    if (!f) return nullptr;
    CGFontRef evictCg = nullptr;
    CTFontRef evictCt = nullptr;
    CTFontRef cachedCt = nullptr;
    {
        std::lock_guard<std::mutex> l(g_lock);
        auto it = g_fonts.find(key);
        if (it != g_fonts.end()) {
            if (g_lru.size() >= kFontCap && it->second != g_lru.begin())
                g_lru.splice(g_lru.begin(), g_lru, it->second);
            cachedCt = (CTFontRef)CFRetain(it->second->ct);
        } else {
            if (g_lru.size() >= kFontCap) {
                FontEntry& old = g_lru.back();
                evictCg = old.key.cg;
                evictCt = old.ct;
                g_fonts.erase(old.key);
                g_lru.pop_back();
            }
            CFRetain(cgFont);  // so the pointer can't be reused by another font while it's a key
            g_lru.push_front({key, (CTFontRef)CFRetain(f)});
            g_fonts[key] = g_lru.begin();
        }
    }
    if (cachedCt) {
        tls.put(key, cachedCt);
        CFRelease(cachedCt);
        return f;  // another thread populated it meanwhile; caller keeps our +1 f
    }
    tls.put(key, f);
    if (evictCt) CFRelease(evictCt);
    if (evictCg) CFRelease(evictCg);
    return f;
}

RBM_MOD({.name = "fontcache", .enabled = &g_on,
         .title = "Text drawing",
         .about = "Makes drawing text a lot cheaper, so scrolling the track list feels lighter.",
         .area = "speed", .order = 40, .live = true});
