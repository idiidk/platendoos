// macOS AppKit overlay for phrasebar.cpp (see phrasebar_overlay.h).
#include "phrasebar_overlay.h"
#import <AppKit/AppKit.h>
#include <algorithm>
#include <cmath>

namespace {

NSWindow* mainWindow() {
    NSWindow* best = nil;
    for (NSWindow* w in NSApp.windows) {
        if (!w.visible || ![w.title isEqualToString:@"rekordbox"]) continue;
        if (!best || w.frame.size.width * w.frame.size.height > best.frame.size.width * best.frame.size.height) best = w;
    }
    return best;
}

NSRect onWindowRect(NSView* host, phraseui::Rect r) {
    double top = NSMaxY(NSScreen.screens[0].frame);
    NSRect s = NSMakeRect(r.x, top - r.y - r.h, r.w, r.h);
    return [host convertRect:[host.window convertRectFromScreen:s] fromView:nil];
}

}  // namespace

@interface RBMPhraseBadge : NSView
@property phraseui::DeckPhrase state;
@property int sizeMode;  // 0 compact, 1 normal, 2 large
@property BOOL clickAlign;
@end

@implementation RBMPhraseBadge
- (BOOL)isFlipped { return YES; }

- (NSView*)hitTest:(NSPoint)p {
    if (!self.clickAlign) return nil;
    return NSPointInRect(p, self.frame) ? self : nil;
}

- (void)mouseDown:(NSEvent*)event {
    if (!self.clickAlign) return;
    phraseui::onClick(self.state.deck, (event.modifierFlags & NSEventModifierFlagShift) != 0);
}

- (void)rightMouseDown:(NSEvent*)event {
    (void)event;
    if (!self.clickAlign) return;
    phraseui::onClick(self.state.deck, true);
}

- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    const phraseui::DeckPhrase s = self.state;
    if (!s.active) return;
    NSRect b = self.bounds;
    double r = 7.0;

    // Color palette: crisp cyan-blue normal, warm amber warning, pulsing coral-red final bar
    double pulse = (s.warnLevel == 2 && s.playing) ? (1.0 - 0.35 * s.beatFrac) : 1.0;
    NSColor* accent = s.warnLevel == 2
        ? [NSColor colorWithSRGBRed:1.0 green:0.26 blue:0.26 alpha:pulse]
        : s.warnLevel == 1
        ? [NSColor colorWithSRGBRed:1.0 green:0.68 blue:0.12 alpha:1.0]
        : [NSColor colorWithSRGBRed:0.18 green:0.62 blue:1.0 alpha:1.0];

    NSColor* bg = s.warnLevel == 2
        ? [NSColor colorWithSRGBRed:0.18 green:0.05 blue:0.06 alpha:0.92]
        : s.warnLevel == 1
        ? [NSColor colorWithSRGBRed:0.16 green:0.11 blue:0.04 alpha:0.92]
        : [NSColor colorWithSRGBRed:0.06 green:0.08 blue:0.11 alpha:0.90];

    [[NSBezierPath bezierPathWithRoundedRect:b xRadius:r yRadius:r] setClip];
    [bg setFill];
    NSRectFill(b);

    // Subtle phrase-progress bar along the bottom edge
    double barH = self.sizeMode == 0 ? 4.0 : 5.0;
    NSRect track = NSMakeRect(6, b.size.height - barH - 4, b.size.width - 12, barH);
    [[NSColor colorWithWhite:1.0 alpha:0.12] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:track xRadius:barH / 2 yRadius:barH / 2] fill];

    NSRect fill = NSMakeRect(track.origin.x, track.origin.y, std::max(barH, track.size.width * s.progress), barH);
    [accent setFill];
    [[NSBezierPath bezierPathWithRoundedRect:fill xRadius:barH / 2 yRadius:barH / 2] fill];

    // Border
    [[accent colorWithAlphaComponent:s.warnLevel > 0 ? 0.90 : 0.45] setStroke];
    NSBezierPath* border = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(b, 0.75, 0.75) xRadius:r - 0.5 yRadius:r - 0.5];
    border.lineWidth = s.warnLevel == 2 ? 1.8 : 1.2;
    [border stroke];

    // Main counter text: e.g. "13/16"
    double mainPt = self.sizeMode == 0 ? 14.0 : self.sizeMode == 2 ? 22.0 : 18.0;
    double subPt = self.sizeMode == 0 ? 10.0 : self.sizeMode == 2 ? 13.0 : 11.5;
    NSFont* mainFont = [NSFont monospacedDigitSystemFontOfSize:mainPt weight:NSFontWeightBold];
    NSFont* subFont = [NSFont monospacedDigitSystemFontOfSize:subPt weight:NSFontWeightSemibold];

    NSString* barStr = [NSString stringWithFormat:@"%d", s.barInPhrase];
    NSString* totStr = [NSString stringWithFormat:@"/%d", s.phraseBars];

    NSMutableAttributedString* label = [NSMutableAttributedString new];
    [label appendAttributedString:[[NSAttributedString alloc] initWithString:barStr
        attributes:@{NSFontAttributeName: mainFont,
                     NSForegroundColorAttributeName: s.warnLevel > 0 ? accent : NSColor.whiteColor}]];
    [label appendAttributedString:[[NSAttributedString alloc] initWithString:totStr
        attributes:@{NSFontAttributeName: subFont,
                     NSForegroundColorAttributeName: [NSColor colorWithWhite:0.65 alpha:1.0]}]];
    if (s.hasOffset) {
        [label appendAttributedString:[[NSAttributedString alloc] initWithString:@"•"
            attributes:@{NSFontAttributeName: subFont, NSForegroundColorAttributeName: accent}]];
    }
    NSSize lsz = label.size;
    double topPad = (b.size.height - barH - 6 - lsz.height) * 0.5;
    [label drawAtPoint:NSMakePoint(8, std::max(2.0, topPad))];

    // 4-beat indicator dots on the right side
    double dotD = self.sizeMode == 0 ? 5.0 : self.sizeMode == 2 ? 7.5 : 6.0;
    double dotGap = self.sizeMode == 0 ? 3.5 : 4.5;
    double dotsW = 4 * dotD + 3 * dotGap;
    double dotsX = b.size.width - dotsW - 8;
    double dotsY = (b.size.height - barH - 6 - dotD) * 0.5 + 1;
    for (int i = 0; i < 4; i++) {
        NSRect dr = NSMakeRect(dotsX + i * (dotD + dotGap), dotsY, dotD, dotD);
        bool lit = (i + 1) == s.beatInBar;
        bool past = (i + 1) < s.beatInBar;
        NSColor* c = lit ? accent : past ? [accent colorWithAlphaComponent:0.35] : [NSColor colorWithWhite:1.0 alpha:0.16];
        [c setFill];
        [[NSBezierPath bezierPathWithOvalInRect:dr] fill];
    }
}
@end

namespace phraseui {

static RBMPhraseBadge* g_badge[4];

void hideAll() {
    for (int d = 0; d < 4; d++) {
        if (g_badge[d]) g_badge[d].hidden = YES;
    }
}

void update(const DeckPhrase states[4], const Rect deckRects[4], int deckCount, int sizeMode, bool clickAlign) {
    NSView* host = mainWindow().contentView;
    if (!host || deckCount <= 0) { hideAll(); return; }

    double w = sizeMode == 0 ? 94 : sizeMode == 2 ? 142 : 116;
    double h = sizeMode == 0 ? 30 : sizeMode == 2 ? 44 : 36;

    for (int d = 0; d < 4; d++) {
        if (d >= deckCount || deckRects[d].w <= 0 || !states[d].active) {
            if (g_badge[d]) g_badge[d].hidden = YES;
            continue;
        }
        RBMPhraseBadge* v = g_badge[d];
        if (!v) {
            v = g_badge[d] = [[RBMPhraseBadge alloc] initWithFrame:NSZeroRect];
            [host addSubview:v positioned:NSWindowAbove relativeTo:nil];
        } else if (v.superview != host) {
            [v removeFromSuperview];
            [host addSubview:v positioned:NSWindowAbove relativeTo:nil];
        }
        NSRect dr = onWindowRect(host, deckRects[d]);
        double x = NSMaxX(dr) - w - 8;
        double y = host.isFlipped ? (NSMaxY(dr) - h - 4) : (NSMinY(dr) + 4);
        NSRect frame = NSMakeRect(std::round(x), std::round(y), w, h);
        if (!NSEqualRects(v.frame, frame)) v.frame = frame;
        v.sizeMode = sizeMode;
        v.clickAlign = clickAlign ? YES : NO;
        v.state = states[d];
        v.hidden = NO;
        v.needsDisplay = YES;
    }
}

}  // namespace phraseui
