// Platform-specific UI refresh helpers for skins.cpp (MetalLayer + NSWindow on macOS, HWND repaint on Windows).
#pragma once

namespace skinsui {

// Refresh GPU-backed components (e.g. MetalLayer on macOS) after LookAndFeel colour changes.
void refreshPlatform(void* mainComponent);

// Per-component GPU texture invalidation (e.g. Windows OpenGLRenderComponentImpl).
void refreshComponentPlatform(void* component);

// Mark all visible native rekordbox windows for repaint.
void repaintPlatformWindows();

}  // namespace skinsui
