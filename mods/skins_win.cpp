// Windows platform refresh for skins.cpp: invalidates OpenGLRenderComponentImpl cached textures
// (VirtualDeckComp jog wheel backgrounds & rings, LevelMeter, CpuLoadMeter) and redraws all visible
// top-level rekordbox windows after a live LookAndFeel skin switch.
#include "skins_platform.h"
#include "rtti.h"
#include <windows.h>
#include <cstdint>

namespace skinsui {

void refreshPlatform(void* mainComponent) {
    (void)mainComponent;
}

void refreshComponentPlatform(void* c) {
    if (!c) return;
    // OpenGLRenderComponent subclasses pre-render LookAndFeel colours into OpenGL textures in initialize()
    // and re-run initialize() safely on the OpenGL render thread whenever impl->isInitialized (+0xe9) == 0.
    size_t delta = 0;
    if (rtti::is(c, "N6djplay15VirtualDeckCompE") || rtti::is(c, "12CpuLoadMeter")) {
        delta = 240;  // subobject offset from juce::Component* to OpenGLRenderComponentImpl*
    } else if (rtti::is(c, "N6djplay10LevelMeterE") || rtti::is(c, "13MicLevelMeter") ||
               rtti::is(c, "20MicLevelMeterOffGrey")) {
        delta = 272;
    }
    if (!delta) return;
    char* impl = (char*)c + delta;
    // Verify impl starts with a real MSVC vptr (valid Complete Object Locator) before touching +0xe9.
    if (rtti::locator(impl)) {
        auto* isInit = (uint8_t*)(impl + 0xe9);
        if (*isInit == 1) *isInit = 0;
    }
}

void repaintPlatformWindows() {
    DWORD me = GetCurrentProcessId();
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid != (DWORD)lp || !IsWindowVisible(h)) return TRUE;
            RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
            return TRUE;
        },
        (LPARAM)me);
}

}  // namespace skinsui
