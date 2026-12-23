// Windows platform refresh for skins.cpp: invalidates all visible top-level rekordbox windows so JUCE/GDI/OpenGL
// surfaces repaint cleanly after a live LookAndFeel skin switch.
#include "skins_platform.h"
#include <windows.h>

namespace skinsui {

void refreshPlatform(void* mainComponent) {
    (void)mainComponent;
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
