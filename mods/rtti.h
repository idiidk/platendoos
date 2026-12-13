// A rekordbox object's class, by its RTTI, for mods that check what an object is before they read its fields
// (syncrate, flx4_move). Classes are named by their Itanium mangled names, as the macOS typeinfos have them
// ("N6rbxfrm12DjPlayerUnitE", "11DjMixerUnit"); on Windows the same name is compared with MSVC's decorated one
// (".?AVDjPlayerUnit@rbxfrm@@", ".?AVDjMixerUnit@@"). Header-only: each file gets its own copies (anonymous namespace).
#pragma once
#include <stdint.h>
#include <string.h>
#include <string>

namespace {
namespace rtti {

#ifdef _WIN32
// MSVC: vptr[-1] is the complete object locator {signature 1, subobject offset, cd offset, type descriptor, class
// hierarchy, itself} (image-relative); the type descriptor's name is at +16.
inline const uint32_t* locator(const void* o) {
    const uint32_t* col = o && *(void* const*)o ? (const uint32_t*)(*(void* const* const*)o)[-1] : nullptr;
    return col && col[0] == 1 ? col : nullptr;
}
inline const char* name(const void* o) {
    const uint32_t* col = locator(o);
    if (!col) return "";
    const char* base = (const char*)col - col[5];
    return base + col[3] + 16;
}
// "N6rbxfrm12DjPlayerUnitE" -> "DjPlayerUnit@rbxfrm@@", "11DjMixerUnit" -> "DjMixerUnit@@" (what follows ".?AV" / ".?AU")
inline std::string decorated(const char* mangled) {
    const char* p = mangled + (*mangled == 'N');
    std::string parts[8];
    int n = 0;
    while (*p >= '0' && *p <= '9' && n < 8) {
        int len = 0;
        while (*p >= '0' && *p <= '9') len = len * 10 + (*p++ - '0');
        parts[n++].assign(p, (size_t)len);
        p += len;
    }
    std::string w;
    for (int i = n; i-- > 0;) w += parts[i] + "@";
    return w + "@";
}
inline bool is(const void* o, const char* mangled) {
    const char* nm = name(o);
    return !strncmp(nm, ".?A", 3) && nm[3] && decorated(mangled) == nm + 4;
}
// The whole object a subobject pointer (a secondary base's vtable) belongs to: less the locator's subobject offset.
inline char* whole(void* o) {
    const uint32_t* col = locator(o);
    return col ? (char*)o - col[1] : nullptr;
}
#else
// Itanium: vptr[-1] is the typeinfo, its name at +8 (Apple arm64 may flag a non-unique name in the pointer's top bit);
// vptr[-2] the offset to the whole object.
inline const char* name(const void* o) {
    if (!o || !*(void* const*)o) return "";
    const uintptr_t* ti = (const uintptr_t*)(*(void* const* const*)o)[-1];
    return ti ? (const char*)(ti[1] & ~(1ULL << 63)) : "";
}
inline bool is(const void* o, const char* mangled) { return o && !strcmp(name(o), mangled); }
inline char* whole(void* o) { return o ? (char*)o + ((const intptr_t*)(*(void***)o))[-2] : nullptr; }
#endif

}  // namespace rtti
}  // namespace
