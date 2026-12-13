// relayout's first part (mods/relayout.cpp has the others), macOS only: rekordbox lays out its whole main window
// whenever *any* window is put on a screen. Its NSWindowListener observes NSWindowDidChangeScreenNotification for all
// windows (object: nil) and MainComponent::windowDidChangeScreen() calls resized() without looking at which window it
// was. Here the notification is passed on only when it is about the main window (moved to another screen).
#import <AppKit/AppKit.h>
#include "../core/rbmod.h"
#include <objc/runtime.h>

using namespace rbm;

static IMP g_origScreen;
static int g_skipped;
static volatile bool* g_on;
static unsigned* g_screens;  // counts changes of the displays, or of the main window's screen or scale (relayout.cpp)
static int (*g_mainWindowNumber)();

// Main thread (AppKit posts the notification where the window changed).
static void windowDidChangeScreen(id self, SEL cmd, NSNotification* note) {
    if (*g_on && [note.object isKindOfClass:[NSWindow class]]) {
        int number = g_mainWindowNumber();
        if (number >= 0 && number != (int)[(NSWindow*)note.object windowNumber]) {
            if (!g_skipped++) logf("relayout: another window's screen change no longer lays out the main window");
            return;
        }
    }
    (*g_screens)++;  // the main window on another screen: another scale, maybe
    ((void (*)(id, SEL, NSNotification*))g_origScreen)(self, cmd, note);
}

// From relayout's init (main thread). False: rekordbox's NSWindowListener isn't there, nothing changed.
bool relayoutWatchScreens(volatile bool* on, unsigned* screens, int (*mainWindowNumber)()) {
    Method m = class_getInstanceMethod(objc_getClass("NSWindowListener"), @selector(windowDidChangeScreen:));
    if (!m) return logf("relayout: rekordbox's NSWindowListener not found, left as it is"), false;
    g_on = on, g_screens = screens, g_mainWindowNumber = mainWindowNumber;
    g_origScreen = method_setImplementation(m, (IMP)windowDidChangeScreen);
    for (NSNotificationName name in @[NSApplicationDidChangeScreenParametersNotification, NSWindowDidChangeBackingPropertiesNotification])
        [[NSNotificationCenter defaultCenter] addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification*) { (*screens)++; }];
    return true;
}
