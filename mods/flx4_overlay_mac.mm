// flx4's toasts and mixer marks as AppKit views over rekordbox's window (see flx4_overlay.h).
#import <AppKit/AppKit.h>
#include <vector>
#include "flx4_overlay.h"
#include "../core/rbmod.h"

namespace {

NSWindow* mainWindow() {
    NSWindow* best = nil;
    for (NSWindow* w in NSApp.windows) {
        if (!w.visible || ![w.title isEqualToString:@"rekordbox"]) continue;
        if (!best || w.frame.size.width * w.frame.size.height > best.frame.size.width * best.frame.size.height) best = w;
    }
    return best;
}

// A juce screen rectangle in the window content's coordinates.
NSRect onWindowRect(NSView* host, flx4ui::Rect r) {
    double top = NSMaxY(NSScreen.screens[0].frame);  // juce's screen coordinates start at the main screen's top left
    NSRect s = NSMakeRect(r.x, top - r.y - r.h, r.w, r.h);
    return [host convertRect:[host.window convertRectFromScreen:s] fromView:nil];
}

// The middle of a side's half of rekordbox's decks, for a view of `size`: between the window's top and rekordbox's
// browser (a view of its own, found as the wide one; `self` is skipped).
NSPoint sideHalfOrigin(NSView* host, int side, NSSize size, NSView* self) {
    NSRect hb = host.bounds;
    double decksEnd = hb.size.height * 0.6;  // from the top
    for (NSView* v in host.subviews)
        if (v != self && !v.hidden && v.frame.size.width > hb.size.width * 0.8)
            decksEnd = host.isFlipped ? NSMinY(v.frame) : hb.size.height - NSMaxY(v.frame);
    double x = hb.size.width * (side & 1 ? 0.75 : 0.25) - size.width / 2;
    double y = decksEnd * 0.6 - size.height / 2;
    if (!host.isFlipped) y = hb.size.height - y - size.height;
    return NSMakePoint(x, y);
}

}  // namespace

@interface RBMFlx4Toast : NSView
@property(copy) NSString* title;
@property(copy) NSString* detail;
@end

@implementation RBMFlx4Toast
- (void)drawRect:(NSRect)dirty {
    [[NSColor colorWithWhite:0.08 alpha:0.92] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:8 yRadius:8] fill];
    [[NSColor colorWithSRGBRed:0.16 green:0.47 blue:0.92 alpha:1] setStroke];
    NSBezierPath* edge = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 1, 1) xRadius:7 yRadius:7];
    edge.lineWidth = 2;
    [edge stroke];
    NSMutableParagraphStyle* center = [NSMutableParagraphStyle new];
    center.alignment = NSTextAlignmentCenter;
    NSDictionary* big = @{NSFontAttributeName: [NSFont boldSystemFontOfSize:24], NSForegroundColorAttributeName: NSColor.whiteColor,
                          NSParagraphStyleAttributeName: center, NSKernAttributeName: @1.0};
    NSDictionary* small = @{NSFontAttributeName: [NSFont systemFontOfSize:12], NSForegroundColorAttributeName: [NSColor colorWithWhite:0.75 alpha:1],
                            NSParagraphStyleAttributeName: center};
    NSRect b = self.bounds;
    [self.title drawInRect:NSMakeRect(8, b.size.height - 44, b.size.width - 16, 32) withAttributes:big];
    [self.detail drawInRect:NSMakeRect(8, 10, b.size.width - 16, b.size.height - 58) withAttributes:small];
}
@end

static RBMFlx4Toast* g_toast[4];
static NSView* g_overlay;  // the mixer marks' view (RBMFlx4Mixer)
static NSView* g_gauge[4];  // the tempo gauges (RBMFlx4Gauge)
static NSView* g_loop[4];   // the decks' loop labels (RBMFlx4Loop)
static flx4ui::Rect g_decks[4];  // where the decks are (setMixerMarks), for the toasts
// Whether v is one of these views: they stay above rekordbox's own, in any order among themselves.
static bool isOverlay(NSView* v) {
    if (!v) return false;
    for (NSView* o : {(NSView*)g_toast[0], (NSView*)g_toast[1], (NSView*)g_toast[2], (NSView*)g_toast[3], g_overlay,
                      g_gauge[0], g_gauge[1], g_gauge[2], g_gauge[3], g_loop[0], g_loop[1], g_loop[2], g_loop[3]})
        if (v == o) return true;
    return false;
}
static int g_toastShown[4];  // counts showings, so a toast shown again isn't faded out by the one before

namespace flx4ui {

bool windowAvailable() { return mainWindow().contentView != nil; }

void toast(int side, const std::string& titleText, const std::string& detailText, int deck) {
    NSView* host = mainWindow().contentView;
    if (!host) return;
    NSString* title = [NSString stringWithUTF8String:titleText.c_str()];
    NSString* detail = [NSString stringWithUTF8String:detailText.c_str()];
    RBMFlx4Toast* t = g_toast[side];
    if (!t) t = g_toast[side] = [[RBMFlx4Toast alloc] initWithFrame:NSZeroRect];
    t.title = title;
    t.detail = detail;
    NSSize size = NSMakeSize(300, !detail.length ? 56 : [detail containsString:@"\n"] ? 100 : 84);
    // Over the side's half of the decks
    NSPoint o = sideHalfOrigin(host, side, size, t);
    double x = o.x, y = o.y;
    if (deck >= 0 && deck < 4 && g_decks[deck].w > 0) {  // over that deck
        NSRect d = onWindowRect(host, g_decks[deck]);
        x = NSMidX(d) - size.width / 2, y = NSMidY(d) - size.height / 2;
    }
    t.frame = NSMakeRect(round(x), round(y), size.width, size.height);
    [t removeFromSuperview];  // (re)added last: on top of rekordbox's own views, e.g. its browser
    [host addSubview:t positioned:NSWindowAbove relativeTo:nil];
    t.alphaValue = 1;
    t.needsDisplay = YES;
    int shown = ++g_toastShown[side];
    rbm::plat::onMainAfter(1.4, [side, shown, t] {
        if (g_toastShown[side] != shown) return;
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext* c) {
            c.duration = 0.35;
            t.animator.alphaValue = 0;
        }];
    });
}

}  // namespace flx4ui

// ---- the tempo gauge --------------------------------------------------------------------------

namespace {
const double kGaugeW = 150, kGaugeH = 220;
const double kTrackX = 44, kTrackTop = 56, kTrackLen = 100;  // the track (view coordinates, y down)

NSColor* orangeColor() { return [NSColor colorWithSRGBRed:1 green:0.55 blue:0.1 alpha:1]; }
NSColor* blueColor() { return [NSColor colorWithSRGBRed:0.16 green:0.47 blue:0.92 alpha:1]; }
}  // namespace

@interface RBMFlx4Gauge : NSView
@property flx4ui::TempoGauge gauge;
@end

@implementation RBMFlx4Gauge
- (BOOL)isFlipped {
    return YES;  // y down, as the layout is written
}
- (NSView*)hitTest:(NSPoint)p {
    return nil;  // only shows; the mouse goes to rekordbox
}
// Up to two lines: the first bold.
- (void)text:(NSString*)text at:(NSRect)r color:(NSColor*)color {
    NSArray* lines = [text componentsSeparatedByString:@"\n"];
    for (NSUInteger i = 0; i < lines.count; i++) {
        NSFont* font = i == 0 ? [NSFont boldSystemFontOfSize:11] : [NSFont systemFontOfSize:11];
        [lines[i] drawAtPoint:NSMakePoint(r.origin.x, r.origin.y + 13.5 * i) withAttributes:@{NSFontAttributeName: font, NSForegroundColorAttributeName: color}];
    }
}
- (void)drawRect:(NSRect)dirty {
    const flx4ui::TempoGauge g = self.gauge;
    NSColor* edge = g.caught ? blueColor() : orangeColor();
    NSColor* grey = [NSColor colorWithWhite:0.6 alpha:1];
    [[NSColor colorWithWhite:0.08 alpha:0.92] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:8 yRadius:8] fill];
    [edge setStroke];
    NSBezierPath* frame = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 1, 1) xRadius:7 yRadius:7];
    frame.lineWidth = 2;
    [frame stroke];
    NSMutableParagraphStyle* center = [NSMutableParagraphStyle new];
    center.alignment = NSTextAlignmentCenter;
    [[NSString stringWithUTF8String:g.title.c_str()] drawInRect:NSMakeRect(6, 9, kGaugeW - 12, 16)
        withAttributes:@{NSFontAttributeName: [NSFont boldSystemFontOfSize:12], NSForegroundColorAttributeName: NSColor.whiteColor,
                         NSParagraphStyleAttributeName: center, NSKernAttributeName: @0.5}];
    // the track, "−" (slower) at its top end, "+" at its bottom end, a tick at its middle (0 %)
    [[NSColor colorWithWhite:0.3 alpha:1] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(kTrackX - 2, kTrackTop, 4, kTrackLen) xRadius:2 yRadius:2] fill];
    [[NSColor colorWithWhite:0.5 alpha:1] setFill];
    NSRectFill(NSMakeRect(kTrackX - 7, kTrackTop + kTrackLen / 2 - 0.5, 14, 1));
    NSDictionary* mark = @{NSFontAttributeName: [NSFont systemFontOfSize:12], NSForegroundColorAttributeName: grey, NSParagraphStyleAttributeName: center};
    [@"−" drawInRect:NSMakeRect(kTrackX - 10, kTrackTop - 18, 20, 16) withAttributes:mark];
    [@"+" drawInRect:NSMakeRect(kTrackX - 10, kTrackTop + kTrackLen + 3, 20, 16) withAttributes:mark];
    double yDeck = kTrackTop + kTrackLen * g.target, yFader = kTrackTop + kTrackLen * g.fader;
    NSString* deckText = [NSString stringWithUTF8String:g.deckText.c_str()];
    NSString* faderText = [NSString stringWithUTF8String:g.faderText.c_str()];
    const double textX = 66, textH = 28, lo = 28, hi = kGaugeH - 36 - textH;
    if (g.caught) {
        [blueColor() setFill];
        NSRectFill(NSMakeRect(kTrackX - 15, yDeck - 1.5, 30, 3));
        [self text:deckText at:NSMakeRect(textX, std::clamp(yDeck - textH / 2, lo, hi), 80, textH) color:blueColor()];
    } else {
        // Where the two sit close, the upper one's text goes above its bar and the lower one's below its own.
        bool close = fabs(yDeck - yFader) < textH + 4, deckUpper = yDeck < yFader;
        double deckTop = yDeck - textH / 2, faderTop = yFader - textH / 2;
        if (close) {
            double upperY = std::min(yDeck, yFader), lowerY = std::max(yDeck, yFader);
            double upperTop = upperY - 3 - textH, lowerTop = lowerY + 3;
            deckTop = deckUpper ? upperTop : lowerTop;
            faderTop = deckUpper ? lowerTop : upperTop;
        }
        // the line from the fader to the deck's tempo, an arrowhead at the deck's
        double dist = yDeck - yFader;
        if (fabs(dist) > 9) {
            double dir = dist > 0 ? 1 : -1, tip = yDeck - dir * 3;
            [orangeColor() setStroke];
            NSBezierPath* line = [NSBezierPath bezierPath];
            [line moveToPoint:NSMakePoint(kTrackX, yFader + dir * 2)];
            [line lineToPoint:NSMakePoint(kTrackX, tip - dir * 5)];
            line.lineWidth = 1.5;
            [line stroke];
            NSBezierPath* head = [NSBezierPath bezierPath];
            [head moveToPoint:NSMakePoint(kTrackX, tip)];
            [head lineToPoint:NSMakePoint(kTrackX - 4, tip - dir * 7)];
            [head lineToPoint:NSMakePoint(kTrackX + 4, tip - dir * 7)];
            [head closePath];
            [orangeColor() setFill];
            [head fill];
        }
        [NSColor.whiteColor setFill];
        NSRectFill(NSMakeRect(kTrackX - 11, yDeck - 1.5, 22, 3));
        [orangeColor() setFill];
        NSRectFill(NSMakeRect(kTrackX - 15, yFader - 1.5, 30, 3));
        [self text:deckText at:NSMakeRect(textX, std::clamp(deckTop, lo, hi), 80, textH) color:NSColor.whiteColor];
        [self text:faderText at:NSMakeRect(textX, std::clamp(faderTop, lo, hi), 80, textH) color:orangeColor()];
    }
    NSMutableParagraphStyle* hintStyle = [center mutableCopy];
    hintStyle.lineBreakMode = NSLineBreakByWordWrapping;
    [[NSString stringWithUTF8String:g.hint.c_str()] drawInRect:NSMakeRect(8, kGaugeH - 34, kGaugeW - 16, 28)
        withAttributes:@{NSFontAttributeName: [NSFont systemFontOfSize:10.5], NSForegroundColorAttributeName: grey, NSParagraphStyleAttributeName: hintStyle}];
}
@end

static flx4ui::TempoGauge g_gaugeDrawn[4];  // as drawn (main thread)
static int g_gaugeState[4];                  // 0 hidden, 1 shown, 2 fading out
static int g_gaugeShown[4];                  // counts showings and hidings, so a fade doesn't remove a gauge shown again

namespace flx4ui {

void setTempoGauge(int side, const TempoGauge& gauge) {
    if (!gauge.shown && !g_gaugeState[side]) return;  // (the usual case: nothing to do)
    NSView* host = mainWindow().contentView;
    RBMFlx4Gauge* v = (RBMFlx4Gauge*)g_gauge[side];
    if (!gauge.shown || !host) {
        if (g_gaugeState[side] != 1) return;
        g_gaugeState[side] = 2;
        int shown = ++g_gaugeShown[side];
        if (!host) {
            [v removeFromSuperview];
            g_gaugeState[side] = 0;
            return;
        }
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext* c) {
            c.duration = 0.35;
            v.animator.alphaValue = 0;
        } completionHandler:^{
            if (g_gaugeShown[side] != shown) return;
            [v removeFromSuperview];
            g_gaugeState[side] = 0;
        }];
        return;
    }
    if (!v) v = (RBMFlx4Gauge*)(g_gauge[side] = [[RBMFlx4Gauge alloc] initWithFrame:NSZeroRect]);
    NSSize size = NSMakeSize(kGaugeW, kGaugeH);
    // (the deck isn't known, as in the two-deck layout: beside where the side's toasts go, 300 wide, not over them)
    NSPoint o = sideHalfOrigin(host, side, size, v);
    o.x += size.width / 2 + 160;
    if (gauge.deck >= 0 && gauge.deck < 4 && g_decks[gauge.deck].w > 0) {  // in the deck at its right edge, where the FLX4's fader is
        NSRect d = onWindowRect(host, g_decks[gauge.deck]);
        o = NSMakePoint(NSMaxX(d) - 10 - size.width, NSMidY(d) - size.height / 2);
    }
    NSRect frame = NSMakeRect(round(o.x), round(o.y), size.width, size.height);
    bool onTop = v.superview == host && isOverlay(host.subviews.lastObject);
    if (!onTop) {  // above rekordbox's own views, like the toast
        [v removeFromSuperview];
        [host addSubview:v positioned:NSWindowAbove relativeTo:nil];
    }
    if (!NSEqualRects(v.frame, frame)) v.frame = frame, v.needsDisplay = YES;
    if (g_gaugeState[side] != 1) {  // shown again, also during a fade: fully visible at once
        ++g_gaugeShown[side];
        g_gaugeState[side] = 1;
        [v.layer removeAllAnimations];
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext* c) {
            c.duration = 0;
            v.animator.alphaValue = 1;
        }];
        v.alphaValue = 1;
        v.needsDisplay = YES;
    }
    if (!(gauge == g_gaugeDrawn[side]) || !onTop) {
        g_gaugeDrawn[side] = gauge;
        v.gauge = gauge;
        v.needsDisplay = YES;
    }
}

}  // namespace flx4ui

static flx4ui::MixerMarks g_marks;  // as drawn (main thread)

@interface RBMFlx4Mixer : NSView
@end

@implementation RBMFlx4Mixer
- (NSView*)hitTest:(NSPoint)p {
    return nil;  // only shows; the mouse goes to rekordbox
}
- (NSRect)rect:(flx4ui::Rect)r {
    return [self convertRect:onWindowRect(self.superview, r) fromView:self.superview];
}
- (void)drawRect:(NSRect)dirty {
    using namespace flx4ui;
    NSColor* blue = [NSColor colorWithSRGBRed:0.16 green:0.47 blue:0.92 alpha:1];
    NSColor* orange = [NSColor colorWithSRGBRed:1 green:0.55 blue:0.1 alpha:1];
    for (int d = 0; d < 4; d++) {  // CFX knobs, as rekordbox draws its mixer's knobs
        NSRect r = [self rect:g_marks.cfxKnob[d]];
        int val = g_marks.cfxValue[d];
        if (r.size.width <= 0 || val < 0) continue;
        NSPoint c0 = NSMakePoint(NSMidX(r), NSMidY(r));
        double rad = std::min(r.size.width, r.size.height) / 2 - 2.5;
        // angles in AppKit's degrees (counter-clockwise from 3 o'clock): 7 o'clock is 225, 5 o'clock -45, 12 o'clock 90
        auto angle = [&](double v) { double a = 225 - 270 * v / 127.0; return self.isFlipped ? -a : a; };
        NSBezierPath* track = [NSBezierPath bezierPath];
        [track appendBezierPathWithArcWithCenter:c0 radius:rad startAngle:angle(0) endAngle:angle(127) clockwise:!self.isFlipped];
        track.lineWidth = 2;
        [[NSColor colorWithWhite:0.23 alpha:1] setStroke];
        [track stroke];
        if (abs(val - 64) > 1) {  // from the centre: the effect's amount
            NSBezierPath* arc = [NSBezierPath bezierPath];
            [arc appendBezierPathWithArcWithCenter:c0 radius:rad startAngle:angle(64) endAngle:angle(val) clockwise:(val > 64) != self.isFlipped];
            arc.lineWidth = 2;
            [[NSColor colorWithSRGBRed:0.2 green:0.45 blue:0.95 alpha:1] setStroke];
            [arc stroke];
        }
        double a = angle(val) * M_PI / 180;
        NSBezierPath* pointer = [NSBezierPath bezierPath];
        [pointer moveToPoint:NSMakePoint(c0.x + cos(a) * rad * 0.55, c0.y + sin(a) * rad * 0.55)];
        [pointer lineToPoint:NSMakePoint(c0.x + cos(a) * (rad - 0.5), c0.y + sin(a) * (rad - 0.5))];
        pointer.lineWidth = 1.8;
        pointer.lineCapStyle = NSLineCapStyleRound;
        [NSColor.whiteColor setStroke];
        [pointer stroke];
        NSRect lr = [self rect:g_marks.cfxLabel[d]];
        NSMutableParagraphStyle* center = [NSMutableParagraphStyle new];
        center.alignment = NSTextAlignmentCenter;
        [@"CFX" drawInRect:NSMakeRect(NSMinX(lr), NSMinY(lr) - 1.5, lr.size.width, lr.size.height + 3)
            withAttributes:@{NSFontAttributeName: [NSFont boldSystemFontOfSize:8.5], NSForegroundColorAttributeName: NSColor.whiteColor,
                             NSParagraphStyleAttributeName: center}];
    }
    for (int side = 0; side < 4; side++) {
        NSRect col = [self rect:g_marks.column[side]];
        if (col.size.width > 0) {
            [blue setStroke];
            NSBezierPath* p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(col, -3, -3) xRadius:5 yRadius:5];
            p.lineWidth = 1.5;
            [p stroke];
        }
        // where the FLX4's knobs and fader are, for the controls still to pick up
        for (int c = 0; c < kControls; c++) {
            int phys = g_marks.phys[side][c];
            if (phys < 0) continue;
            NSRect r = [self rect:g_marks.control[side][c]];
            [orange set];
            if (c == kFader) {
                double y = NSMinY(r) + 4 + (r.size.height - 8) * phys / 127.0;
                if (self.isFlipped) y = NSMaxY(r) - (y - NSMinY(r));
                NSRectFill(NSMakeRect(NSMinX(r) - 3, y - 1, r.size.width + 6, 2));
            } else {  // a rotary knob: 7 to 5 o'clock
                double a = (-135 + 270 * phys / 127.0) * M_PI / 180, rad = std::min(r.size.width, r.size.height) / 2;
                double dx = sin(a), dy = self.isFlipped ? -cos(a) : cos(a);
                NSPoint c0 = NSMakePoint(NSMidX(r), NSMidY(r));
                NSBezierPath* p = [NSBezierPath bezierPath];
                [p moveToPoint:NSMakePoint(c0.x + dx * rad * 0.3, c0.y + dy * rad * 0.3)];
                [p lineToPoint:NSMakePoint(c0.x + dx * rad, c0.y + dy * rad)];
                p.lineWidth = 2;
                p.lineCapStyle = NSLineCapStyleRound;
                [p stroke];
                [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(c0.x + dx * rad - 2.5, c0.y + dy * rad - 2.5, 5, 5)] fill];
            }
        }
    }
}
@end

static std::vector<int> g_drawn;  // what the overlay shows, to redraw only when it changes

namespace flx4ui {

void setMixerMarks(const MixerMarks& m) {
    for (int d = 0; d < 4; d++) g_decks[d] = m.deck[d];
    NSView* host = mainWindow().contentView;
    std::vector<int> drawn{host && m.shown};
    NSRect area = NSZeroRect;
    auto rect = [&](Rect r) { return onWindowRect(host, r); };
    for (int side = 0; side < 4 && host && m.shown; side++) {
        NSRect col = rect(m.column[side]);
        drawn.insert(drawn.end(), {side, (int)col.origin.x, (int)col.origin.y, (int)col.size.width, (int)col.size.height});
        area = NSUnionRect(area, col);
        for (int c = 0; c < kControls; c++) {
            drawn.push_back(m.phys[side][c]);
            NSRect cr = rect(m.control[side][c]);
            if (cr.size.width > 0) area = NSUnionRect(area, cr);
        }
    }
    for (int d = 0; d < 4 && host && m.shown; d++) {
        drawn.push_back(m.cfxValue[d]);
        NSRect knob = rect(m.cfxKnob[d]);
        if (knob.size.width > 0) area = NSUnionRect(area, NSUnionRect(knob, rect(m.cfxLabel[d])));
    }
    if (!host || !m.shown || NSIsEmptyRect(area)) {
        [g_overlay removeFromSuperview];
        g_drawn.clear();
        return;
    }
    g_marks = m;
    if (!g_overlay) g_overlay = [[RBMFlx4Mixer alloc] initWithFrame:NSZeroRect];
    NSRect frame = NSInsetRect(area, -12, -12);
    if (g_overlay.superview != host || !isOverlay(host.subviews.lastObject)) {  // above rekordbox's own views (e.g. its browser), below a toast or gauge
        [g_overlay removeFromSuperview];
        [host addSubview:g_overlay positioned:NSWindowAbove relativeTo:nil];
    }
    if (!NSEqualRects(g_overlay.frame, frame)) g_overlay.frame = frame, g_drawn.clear();
    if (drawn != g_drawn) {
        g_drawn = drawn;
        g_overlay.needsDisplay = YES;
    }
}

}  // namespace flx4ui

// ---- the loop labels ----------------------------------------------------------------------------

@interface RBMFlx4Loop : NSView
@property(copy) NSString* text;
@end

@implementation RBMFlx4Loop
- (NSView*)hitTest:(NSPoint)p {
    return nil;  // only shows; the mouse goes to rekordbox
}
- (void)drawRect:(NSRect)dirty {
    [orangeColor() setFill];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:6 yRadius:6] fill];
    NSMutableParagraphStyle* center = [NSMutableParagraphStyle new];
    center.alignment = NSTextAlignmentCenter;
    NSRect b = self.bounds;
    [self.text drawInRect:NSMakeRect(4, (b.size.height - 17) / 2, b.size.width - 8, 17)
        withAttributes:@{NSFontAttributeName: [NSFont boldSystemFontOfSize:13], NSForegroundColorAttributeName: [NSColor colorWithWhite:0.08 alpha:1],
                         NSParagraphStyleAttributeName: center, NSKernAttributeName: @0.5}];
}
@end

namespace flx4ui {

void setLoopLabel(int deck, const std::string& text) {
    if (deck < 0 || deck > 3) return;
    RBMFlx4Loop* v = (RBMFlx4Loop*)g_loop[deck];
    if (text.empty() && !v.superview) return;  // (the usual case: nothing to do)
    NSView* host = mainWindow().contentView;
    if (text.empty() || !host) return [v removeFromSuperview];
    if (!v) v = (RBMFlx4Loop*)(g_loop[deck] = [[RBMFlx4Loop alloc] initWithFrame:NSZeroRect]);
    const NSSize size = NSMakeSize(190, 26);
    const double below = 12;
    NSRect area = g_decks[deck].w > 0 ? onWindowRect(host, g_decks[deck]) : NSZeroRect;
    double x = NSMidX(area) - size.width / 2, y = host.isFlipped ? NSMinY(area) + below : NSMaxY(area) - below - size.height;
    if (g_decks[deck].w <= 0) {  // clear of the toasts, which are 100 high at most
        NSPoint o = sideHalfOrigin(host, deck & 1, size, v);
        double up = 100 - (deck < 2 ? 0 : 32);  // (two decks on screen: deck 3's under deck 1's)
        x = o.x, y = host.isFlipped ? o.y - up : o.y + up;
    }
    NSRect frame = NSMakeRect(round(x), round(y), size.width, size.height);
    if (v.superview != host || !isOverlay(host.subviews.lastObject)) {
        [v removeFromSuperview];
        [host addSubview:v positioned:NSWindowAbove relativeTo:nil];
    }
    if (!NSEqualRects(v.frame, frame)) v.frame = frame;
    NSString* t = [NSString stringWithUTF8String:text.c_str()];
    if (![v.text isEqualToString:t]) v.text = t, v.needsDisplay = YES;
}

}  // namespace flx4ui
