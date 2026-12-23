// syncrate: a synced deck left at half (or double) tempo goes back to the rate that fits the two tracks by itself.
// With BEAT SYNC rekordbox lets a deck run at half or double the master's BPM (the "x1/2" / "x2" sync rate), so a
// 172 BPM track can follow a 87 BPM master. It picks that rate only at a few moments: BEAT SYNC pressed, the master
// deck changed, a track loaded, or the deck can't follow any more (needed ratio master BPM x rate / track BPM past
// 2). Never when the master's tempo changes. So push the master past twice the deck's BPM and the deck drops to x1/2
// (the only rate that is in range then); pull the master back and the deck stays at half speed for good: it is in
// range at x1/2 for any master up to four times its BPM, so nothing asks again. (A 172 BPM track playing at 87
// beside a 174 master.)
// rekordbox's own rule (SlaveDjPlayerStateReqirements::getSyncRate, M = master BPM, T = the deck's track BPM at the
// current beat): half/double sync off -> 1; M x 2/3 > T -> 0.5; M x 1.5 < T -> 2; else 1. It is read-only.
// With this: every 50 ms, for each deck with BEAT SYNC on in a synced behaviour, half/double sync on in rekordbox
// and its rate not set by hand, the pick is asked for. The mod only ever brings a deck back to the rate that fits
// the two tracks, it never moves one away from it: it acts when the pick differs from the deck's rate AND the pick is the rate that
// fits the two tracks at their own tempos (the same rule with the master's track BPM for M: the "natural" rate), so a
// master swept far away takes the deck along exactly as in rekordbox, and only the way back is new. It acts once the
// pick has been that for 0.25 s, also while the master's tempo is still moving (the user's choice: back quickly; the
// correction is a jump of an octave in tempo, as the drop was), and the ratio M / T is more than 3 % away from both
// thresholds (a tempo resting at one never flaps). Then rekordbox is asked to pick again: the deck's "rate set by
// hand" flag is set and DjSyncSlaveBehaveDispatcher::reqResetToggleSyncRate called, which is what a controller's
// rate toggle does at the end: on the audio thread it clears the flag, re-picks the rate (updateSyncRate) and tells
// the UI, so the x1/2 / x2 label follows. A rate set by hand (the toggle) that has equalled the pick for that long
// is automatic again by the same call (nothing changes but the flag); one that differs from the pick is left alone,
// it is what you asked for.
//   config: syncrate=0 for rekordbox's own behaviour (after a restart)
//   test: command-syncrate in the config folder: "state" logs every deck's BEAT SYNC, behaviour, rate, hand flag, pick
// Windows (MSVC): the same objects; the fields are in the table (tools/win/verify/syncrate.out.json), the dispatcher's
// refBehavior() is inlined there (its field is read instead), classes are told by MSVC's RTTI (rtti.h). Not yet run on
// Windows: off there until syncrate=1 (.untested).
#include "../core/rbmod.h"
#include "../core/plat.h"
#include "rtti.h"
#include <cmath>
#include <cstring>
#include <string>

using namespace rbm;

static volatile bool g_on = true;

static const Addr A_djSystem{"__ZNK8djengine10DjEngineIF11getDjSystemEv"};
static const Addr A_playerControl{"__ZNK8DjSystem16getPlayerControlEi"};
static const Addr A_isSync{"__ZNK8djengine10DjEngineIF6isSyncENS_15EnPlayerChannelE"};
#ifndef _WIN32
static const Addr A_refBehavior{"__ZNK6rbxfrm16BehaveDispatcherINS_12DjPlayerCoreENS_19DjSyncSlaveBehaviorENS_20DummyDjSlaveBehaviorEE11refBehaviorEv"};
#endif
static const Addr A_pickRate{"__ZNK6rbxfrm29SlaveDjPlayerStateReqirements11getSyncRateERKNS_13DjPlayerStateEPKNS_12PlayHeadInfoE"};
static const Addr A_resetRate{"__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher22reqResetToggleSyncRateEv"};
static const Addr A_existMaster{"__ZNK8djengine10DjEngineIF11existMasterEv"};
static const Addr A_getMaster{"__ZNK8djengine10DjEngineIF9getMasterEv"};  // channel or -1

static const char kToggle[] = "__ZN6rbxfrm12DjPlayerUnit14toggleSyncRateEv";
static const char kChange[] = "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher22changeBehaviorIfNeededEPKNS_12PlayHeadInfoE";
static const char kPick[] = "__ZNK6rbxfrm29SlaveDjPlayerStateReqirements11getSyncRateERKNS_13DjPlayerStateEPKNS_12PlayHeadInfoE";
static const char kBehUpdate[] = "__ZN6rbxfrm19DjSyncSlaveBehavior14updateSyncRateEPKNS_12PlayHeadInfoE";
// DjPlayerStreamingEventSender: the player control behind the wrapper that DjSystem::getPlayerControl hands out
static const Offset O_senderControl{0x40, "__ZN6rbxfrm28DjPlayerStreamingEventSender16setPartMuteStateENS_9audiopart4PARTEb", "ldr x0", 0};
// DjPlayerUnit: its DjSyncSlaveBehaveDispatcher
static const Offset O_unitDispatcher{0x2d0, kToggle, "ldr x0", 0};
// The dispatcher: the master's PlayHeadInfo, the thresholds object, the shared status (embedded), the rate in it
static const Offset O_master{0x228, "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher14updateSyncRateEv", "ldr x0", 0};
static const Offset O_reqs{0x240, "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher15setMultiBpmSyncEb", "add x0", 0};
static const Offset O_status{0x250, kChange, "add x19", 1};
static const Offset O_rate{0x260, "__ZNK6rbxfrm27DjSyncSlaveBehaveDispatcher11getSyncRateEv", "ldr x0", 0};  // double: 0.5 / 1 / 2
// The status: "rate set by hand" (byte; onResetToggleSyncRate acts only while it is set, and clears it)
static const Offset O_hand{0xf, "__ZN6rbxfrm19DjSyncSlaveBehavior21onResetToggleSyncRateEPKNS_12PlayHeadInfoE", "ldr x8", 0};
// The thresholds object: the two pick thresholds (doubles, 2/3 and 1.5) and "half/double BPM sync" (byte)
static const Offset O_lo{0x30, kPick, "ldr x19", 0};
static const Offset O_hi{0x38, kPick, "ldr x19", 1};
static const Offset O_multi{0x44, kPick, "ldr x0", 0};
// The master's PlayHeadInfo: its BPM (double)
static const Offset O_playBpm{0x8, kPick, "ldr x21", 1};
// The active behaviour: a pointer to a pointer to the deck's DjPlayerState
static const Offset O_behState{0x40, kBehUpdate, "ldr x19", 0};
#ifdef _WIN32
// MSVC inlined refBehavior(): the dispatcher's active behaviour is this pointer (null: none, its dummy one stands in)
static const char* kResetRate = "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher22reqResetToggleSyncRateEv";
static const Offset O_behavior{0xc8, kResetRate, "win:behaviour", 0};
#endif

static const char* className(void* o) { return o ? rtti::name(o) : "null"; }  // RTTI (macOS mangled, Windows decorated)

static const double kSteady = 0.25, kMargin = 0.03;
namespace {
struct Deck { double since = 0, want = 0, asked = 0; };  // asked: when the mod set the "by hand" flag for a re-pick
}  // namespace
static Deck g_deck[4];
static bool g_broken;  // what the offsets read made no sense: left alone for good

// What a deck's sync looks like, or nothing (unit == nullptr) when this deck has none.
namespace {
struct Look {
    char* unit = nullptr;
    char* disp = nullptr;
    char* reqs = nullptr;
    void* beh = nullptr;
    const char* behName = "none";
    bool synced = false;  // the behaviour follows the master (beat or BPM sync)
    bool sync = false;
};
}  // namespace
static Look look(void* e, int d, bool all) {
    Look l;
    l.sync = at<bool (*)(void*, int)>(A_isSync)(e, d);
    if (!l.sync && !all) return l;  // (a deck without BEAT SYNC is only looked at by the test command)
    void* sys = at<void* (*)(void*)>(A_djSystem)(e);
    char* pc = sys ? at<char* (*)(void*, int)>(A_playerControl)(sys, d) : nullptr;
    if (pc && rtti::is(pc, "N6rbxfrm28DjPlayerStreamingEventSenderE")) pc = *(char**)(pc + O_senderControl);
    // (the control is a secondary base of the unit: the offset to the whole object is in its vtable)
    pc = rtti::whole(pc);
    if (!pc || !rtti::is(pc, "N6rbxfrm12DjPlayerUnitE")) return l;
    l.unit = pc;
    l.disp = *(char**)(pc + O_unitDispatcher);
    if (l.disp && !rtti::is(l.disp, "N6rbxfrm27DjSyncSlaveBehaveDispatcherE")) l.disp = nullptr;  // (not what the offset should hold)
    if (!l.disp) return l;
    l.reqs = *(char**)(l.disp + O_reqs);
#ifdef _WIN32
    // (as refBehavior: this pointer if set and aligned, else the dispatcher's dummy behaviour, which follows nothing)
    l.beh = *(void**)(l.disp + O_behavior);
    if ((uintptr_t)l.beh & 3) l.beh = nullptr;
#else
    l.beh = at<void* (*)(void*)>(A_refBehavior)(l.disp);
#endif
    l.behName = className(l.beh);
    l.synced = rtti::is(l.beh, "N6rbxfrm16BeatSyncBehaviorE") || rtti::is(l.beh, "N6rbxfrm15BpmSyncBehaviorE");
    return l;
}

static void check(void* e, int d) {
    Deck& k = g_deck[d];
    auto reset = [&] { k.since = k.want = 0; };
    Look l = look(e, d, false);
    if (!l.sync) return reset();
    if (!l.unit) {
        logf("syncrate: deck %d's player is not a DjPlayerUnit here: switched off", d + 1);
        g_broken = true;
        return;
    }
    if (!l.disp || !l.reqs || !l.synced) return reset();  // master, unsyncable, or out of range: nothing to follow
    if (!l.reqs[O_multi]) return reset();                            // half/double sync off in rekordbox: it always picks x1
    void* ph = *(void**)(l.disp + O_master);
    void* state = *(void***)((char*)l.beh + O_behState) ? **(void***)((char*)l.beh + O_behState) : nullptr;
    if (!ph || !state) return reset();
    double rate = *(volatile double*)(l.disp + O_rate);
    double lo = *(double*)(l.reqs + O_lo), hi = *(double*)(l.reqs + O_hi);
    if (!(rate == 0.5 || rate == 1 || rate == 2) || std::fabs(lo - 2.0 / 3) > 0.01 || std::fabs(hi - 1.5) > 0.01) {
        logf("syncrate: deck %d: rate %g, thresholds %g / %g are not what was expected (offsets moved?): switched off", d + 1, rate, lo, hi);
        g_broken = true;
        return;
    }
    bool hand = *(volatile char*)(l.disp + O_status + O_hand);
    // The flag the mod set itself is cleared by the re-pick a moment later. Still there: the request was lost (rekordbox's
    // queue to the audio thread was full), so it is asked again and not taken for the user's own choice.
    if (!hand) k.asked = 0;
    else if (k.asked) {
        if (now() - k.asked < 0.5) return;
        hand = false;
    }
    double pick = at<double (*)(void*, void*, void*)>(A_pickRate)(l.reqs, state, ph);
    double mb = *(double*)((char*)ph + O_playBpm), tb = deckBpm(d, false);
    if (pick <= 0 || mb <= 0 || tb <= 0) return reset();
    double r = mb / tb;
    bool clear = std::fabs(r / lo - 1) > kMargin && std::fabs(r / hi - 1) > kMargin;
    // The rate that fits the two tracks at their own tempos (rekordbox's rule with the master's track BPM): the only
    // one the mod goes back to. A master swept away from it takes the deck along as rekordbox has it.
    int m = at<bool (*)(void*)>(A_existMaster)(e) ? at<int (*)(void*)>(A_getMaster)(e) : -1;
    double mt = m >= 0 && m < deckCount() && m != d ? deckBpm(m, false) : 0;
    double natural = mt <= 0 ? 0 : mt * lo > tb ? 0.5 : mt * hi < tb ? 2 : 1;
    // (a hand-set rate is automatic again only once it is the natural one too: cleared whenever it merely equalled
    // the pick, a master passing through made a deliberate x1/2 automatic and it was undone on the way back)
    bool act = hand ? (pick == rate && rate == natural) : (pick != rate && pick == natural && clear);
    if (!act) return reset();
    double t = now();
    if (k.want != pick || !k.since) {
        k.want = pick;
        k.since = t;
        return;
    }
    if (t - k.since < kSteady) return;
    logf("syncrate: deck %d: %s rate x%g, rekordbox picks x%g (master %.2f / track %.2f BPM = %.3f, master's track %.2f BPM) for %.2f s: rekordbox re-picks it",
         d + 1, hand ? "hand-set" : "automatic", rate, pick, mb, tb, r, mt, t - k.since);
    k.asked = t;
    *(volatile char*)(l.disp + O_status + O_hand) = 1;
    at<void (*)(void*)>(A_resetRate)(l.disp);
    reset();
}

// Test command: "state".
static void testCommand(void* e) {
    if (devCommand("syncrate") != "state") return;
    for (int d = 0; d < deckCount() && d < 4; d++) {
        Look l = look(e, d, true);
        if (!l.unit || !l.disp || !l.reqs) {
            logf("syncrate: deck %d: BEAT SYNC %s, %s", d + 1, l.sync ? "on" : "off", l.unit ? "no dispatcher" : "no DjPlayerUnit");
            continue;
        }
        void* ph = *(void**)(l.disp + O_master);
        void* state = l.synced && *(void***)((char*)l.beh + O_behState) ? **(void***)((char*)l.beh + O_behState) : nullptr;
        double pick = ph && state ? at<double (*)(void*, void*, void*)>(A_pickRate)(l.reqs, state, ph) : 0;
        logf("syncrate: deck %d: BEAT SYNC %s, %s, rate x%g, hand flag %d, rekordbox picks x%g, master %.2f BPM, track %.2f BPM, half/double %d",
             d + 1, l.sync ? "on" : "off", l.behName, *(volatile double*)(l.disp + O_rate), *(volatile char*)(l.disp + O_status + O_hand), pick,
             ph ? *(double*)((char*)ph + O_playBpm) : 0.0, deckBpm(d, false), l.reqs[O_multi]);
    }
}

static void init() {
    logf("syncrate: a synced deck rekordbox dropped to half or double tempo goes back by itself once the master is back");
    plat::everyOnMain(0.05, [] {
        void* e = engine();
        if (!e) return;
        testCommand(e);
        if (!g_on || g_broken) return;
        for (int d = 0; d < deckCount() && d < 4; d++) check(e, d);
    });
}

RBM_MOD({.name = "syncrate", .init = init, .enabled = &g_on,
         .title = "Sync rate follows the master",
         .about = "A synced deck that dropped to half or double tempo goes back by itself once the master's tempo allows it.",
         .area = "decks", .order = 51, .untested = "win", .live = true});
