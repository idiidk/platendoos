// macOS platform refresh for skins.cpp: re-attaches MainComponent's MetalLayer so MetalRenderer textures
// (VirtualDeckComp jog wheel backgrounds & rings, LevelMeter, CpuLoadMeter, WidgetWaveView) rebuild in the
// new LookAndFeel palette, and invalidates all NSWindows.
#include "skins_platform.h"
#include "../core/rbmod.h"
#import <Cocoa/Cocoa.h>

using namespace rbm;

namespace {

const Addr A_getPeer{"__ZNK4juce9Component7getPeerEv", intptr_t(0), ""};
const Addr A_findMetalLayer{"__ZN12MetalHelpers14findMetalLayerEPN4juce13ComponentPeerE", intptr_t(0), ""};
const Addr A_metalAttachTo{"__ZN10MetalLayer8attachToEPN4juce9ComponentE", intptr_t(0), ""};
const Addr A_metalRenderStart{"__ZN10MetalLayer11renderStartEv", intptr_t(0), ""};

void markViewNeedsDisplay(NSView* v) {
    if (!v) return;
    [v setNeedsDisplay:YES];
    for (NSView* sub in v.subviews) markViewNeedsDisplay(sub);
}

}  // namespace

namespace skinsui {

void refreshPlatform(void* mainComponent) {
    if (!mainComponent) return;
    if (A_getPeer && A_findMetalLayer && A_metalAttachTo && A_metalRenderStart) {
        if (void* peer = at<void* (*)(void*)>(A_getPeer)(mainComponent)) {
            if (void* layer = at<void* (*)(void*)>(A_findMetalLayer)(peer)) {
                at<void (*)(void*, void*)>(A_metalAttachTo)(layer, mainComponent);
                at<void (*)(void*)>(A_metalRenderStart)(layer);
            }
        }
    }
}

void refreshComponentPlatform(void* component) {
    (void)component;
}

void repaintPlatformWindows() {
    @autoreleasepool {
        for (NSWindow* win in [NSApp windows]) {
            if (win.visible && win.contentView) markViewNeedsDisplay(win.contentView);
        }
    }
}

}  // namespace skinsui
