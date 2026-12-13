// flx4's deck move, the engine (flx4_move.h; macOS and Windows): a track that plays on one deck goes to another deck and
// the listener hears nothing. Everything it does is rekordbox's own:
//  1. the target's channel is made silent (fader down, headphone CUE off, crossfader side as the source's) and the
//     deck settings the Instant Double doesn't carry (tempo range, key shift, key sync, quantize, slip) are set;
//  2. rekordbox's Instant Double (BrowseBasicView::loadTrackDouble) loads the track onto the target and seeks it to the
//     source's position, with the source's tempo and key lock. It is sample-exact without key lock (measured: the
//     copy's audio nulls against the source's at -115 dB); with key lock its stretcher needs about a second to settle;
//  3. a 15 ms timer on the main thread waits until the copy plays the same track at the source's position (and, for a
//     deck with stems in use, until its stems have arrived: the copy can play the full mix for up to 1 s first), then
//     copies the rest while it is still silent: TRIM, EQ, CFX, stem mutes / isolator knobs / FX parts, BEAT SYNC, sync rate;
//  4. the swap: both channel faders change inside ONE audio block (a vtable-slot hook on DjMixerUnit::processBlock
//     writes the two ChannelFaders' parameter before the mixer runs). Two engine calls from the main thread can
//     straddle a block (measured: a dip of 14-20 dB for 3 ms in 2 of 30 swaps); this was 30 of 30 clean. The engine's
//     setters follow on the main thread with the same values, so rekordbox's own record and the screen agree;
//  5. the master role and the headphone CUE move over, 50 ms later the source is paused and unloaded, and its channel
//     fader goes back to where it was (the controller's fader is still there).
// Anything going wrong before step 4 leaves the source exactly as it was: the target is unloaded again (if the move
// loaded it) and its channel put back. Every step is logged with its time since the start.
// Recorded on rekordbox 7.3.0: without key lock, or with it at 0 %, no 2.9 ms of the output differs by more than 0.001 dB at the
// swap and the stop; with key lock at +3 % one window at the swap can be up to 2.7 dB off (the two stretchers aren't in phase).
// Windows (MSVC): the same calls, from the table (tools/win/verify/flx4move.out.json); what differs is marked _WIN32: the
// mixer unit is found from its IDjMixerState by RTTI (no thunk to read), processBlock's slot by its address
// (rbm::msvcVtableSlot), the player state's vptr and slots count from the vtable itself, a juce::Rectangle comes back
// through a hidden pointer. Built and checked offline (tools/win/emu/test_flx4move.py), not yet run with an FLX4 there:
// flx4_move is off by default on Windows.
#include "flx4_move.h"
#include "../core/rbmod.h"
#include "../core/plat.h"
#include "rtti.h"
#include <stdarg.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace rbm;

// ---- what it needs from rekordbox -------------------------------------------------------------------------------------
// All optional (an empty file name: an Addr or Offset a build lacks never switches a mod off), so that a rekordbox that
// lacks one makes available() false and nothing else. (rekordbox 7.3.0 macOS arm64; recipes: tools/dev/recipes.py.
// Windows: the names are the table's keys, tools/win/verify/flx4move.out.json.)
#define OPTIONAL_ADDR intptr_t(0), ""  // (an Addr without a mod: a build that lacks it switches nothing off)
// The browser's "Instant Double" (a message to the target's UiPlayer: async, main thread): (unused this, source, target).
static const Addr A_loadTrackDouble{"__ZN6browse15BrowseBasicView15loadTrackDoubleEN6djplay9ePlayerIDES2_", OPTIONAL_ADDR};
static const Addr A_getUiPlayer{"__ZN6browse14PlayerAccessor11getUiPlayerEN6djplay9ePlayerIDE", OPTIONAL_ADDR};
static const Addr A_setTempoSelect{"__ZN6djplay8UiPlayer20setTempoSelectStatusEi", OPTIONAL_ADDR};  // what the controller's TEMPO RANGE button calls
// UiPlayer::getTempoSelectStatus's field: the tempo fader's ± range %
static const Offset O_tempoRange{0x51c, "__ZNK6djplay8UiPlayer20getTempoSelectStatusEv", "ldr x0", 0, X86{}, ""};
static const Addr A_djSystem{"__ZNK8djengine10DjEngineIF11getDjSystemEv", OPTIONAL_ADDR};
static const Addr A_mixerState{"__ZNK8DjSystem13getMixerStateEi", OPTIONAL_ADDR};
static const Addr A_playerControl{"__ZNK8DjSystem16getPlayerControlEi", OPTIONAL_ADDR};
// The mixer's state, read as the on-screen mixer does (the getters sit on its IDjMixerState subobject; channel 0-3)
static const Addr A_faderPos{"__ZThn392_NK11DjMixerUnit23getChannelFaderPositionE19EMixerChannelLine_t", OPTIONAL_ADDR};
static const Addr A_trimPos{"__ZThn392_NK11DjMixerUnit15getTrimPositionE19EMixerChannelLine_t", OPTIONAL_ADDR};
static const Addr A_eqPos{"__ZThn392_NK11DjMixerUnit13getEqPositionE19EMixerChannelLine_t14EEq_Iso_Band_t", OPTIONAL_ADDR};  // band 0 hi, 1 mid, 2 low
static const Addr A_cueOn{"__ZThn392_NK11DjMixerUnit14isChannelCueOnEi", OPTIONAL_ADDR};
static const Addr A_getXfa{"__ZNK8djengine10DjEngineIF19getCrossFaderAssignENS_14EnMixerChannelE", OPTIONAL_ADDR};  // 0 none, 1 A, 2 B
static const Addr A_setFader{"__ZN8djengine10DjEngineIF15setChannelFaderENS_14EnMixerChannelEd", OPTIONAL_ADDR};
static const Addr A_setTrim{"__ZN8djengine10DjEngineIF14setDigitalTrimENS_14EnMixerChannelEd", OPTIONAL_ADDR};
static const Addr A_setEq{"__ZN8djengine10DjEngineIF12setEqualizerENS_14EnMixerChannelENS_15EnEqualizerBandEd", OPTIONAL_ADDR};
static const Addr A_setXfa{"__ZN8djengine10DjEngineIF19setCrossFaderAssignENS_14EnMixerChannelENS_18EnCrossFaderAssignE", OPTIONAL_ADDR};
static const Addr A_setCue{"__ZN8djengine10DjEngineIF22setInputChHeadphoneCueENS_14EnMixerChannelEb", OPTIONAL_ADDR};
// The deck
static const Addr A_posMs{"__ZNK8djengine10DjEngineIF21getPlayingTimeFloatMsENS_15EnPlayerChannelE", OPTIONAL_ADDR};  // float; the sample position, updated once per audio block
static const Addr A_getTempo{"__ZNK8djengine10DjEngineIF8getTempoENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const Addr A_isKeyLock{"__ZNK8djengine10DjEngineIF17isMasterTempoModeENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const Addr A_setKeyLock{"__ZN8djengine10DjEngineIF18setMasterTempoModeENS_15EnPlayerChannelEb", OPTIONAL_ADDR};
static const Addr A_getKeyShift{"__ZNK8djengine10DjEngineIF25getShiftedPlayKeySemitoneENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const Addr A_shiftKey{"__ZN8djengine10DjEngineIF20shiftPlayKeySemitoneENS_15EnPlayerChannelEi", OPTIONAL_ADDR};
static const Addr A_resetKey{"__ZN8djengine10DjEngineIF12resetPlayKeyENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const Addr A_isKeySync{"__ZNK8djengine10DjEngineIF12isKeySyncingENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const Addr A_setKeySync{"__ZN8djengine10DjEngineIF10setKeySyncENS_15EnPlayerChannelEb", OPTIONAL_ADDR};
static const Addr A_isQuantize{"__ZNK8djengine10DjEngineIF12isQuantizingENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const Addr A_setQuantize{"__ZN8djengine10DjEngineIF13setQuantizingENS_15EnPlayerChannelEb", OPTIONAL_ADDR};
static const Addr A_isSlip{"__ZNK8djengine10DjEngineIF10isSlipModeENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const Addr A_setSlip{"__ZN8djengine10DjEngineIF10enableSlipENS_15EnPlayerChannelEb", OPTIONAL_ADDR};
static const Addr A_isSync{"__ZNK8djengine10DjEngineIF6isSyncENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const Addr A_setSync{"__ZN8djengine10DjEngineIF7setSyncENS_15EnPlayerChannelEb", OPTIONAL_ADDR};
static const Addr A_existMaster{"__ZNK8djengine10DjEngineIF11existMasterEv", OPTIONAL_ADDR};
static const Addr A_getMaster{"__ZNK8djengine10DjEngineIF9getMasterEv", OPTIONAL_ADDR};  // channel or -1
static const Addr A_setMaster{"__ZN8djengine10DjEngineIF9setMasterENS_15EnPlayerChannelEN6rbxfrm11EnableOrNotE", OPTIONAL_ADDR};  // 1 = make it master
static const Addr A_pause{"__ZN8djengine10DjEngineIF5pauseENS_15EnPlayerChannelE", OPTIONAL_ADDR};
// The swap in the audio thread: DjMixerUnit's processBlock slot, and where it finds the two ChannelFaders. The unit is
// the IDjMixerState's object less the thunk's adjustment (the "Thn392" above; read from the thunk's code).
static const Addr A_mixVt{"__ZTV11DjMixerUnit", OPTIONAL_ADDR};
static const Addr A_mixProcess{"__ZN11DjMixerUnit12processBlockERN4juce11AudioBufferIfEERNS0_10MidiBufferE", OPTIONAL_ADDR};
#ifndef _WIN32  // (Windows: found by the method's address, hookMixer)
static const Offset V_mixProcess{0x58, "__ZTV11DjMixerUnit", "vt:__ZN11DjMixerUnit12processBlockERN4juce11AudioBufferIfEERNS0_10MidiBufferE", 0, X86{}, ""};  // (from the address point)
#endif
static const Offset O_unitInternal{0x2d0, "__ZN11DjMixerUnit23setChannelFaderPositionE19EMixerChannelLine_tf", "ldr x0", 2, X86{}, ""};  // DjMixerUnit: byte, the channel graphs are in use
static const Offset O_unitGraphs{0x2d8, "__ZN11DjMixerUnit23setChannelFaderPositionE19EMixerChannelLine_tf", "ldr x0", 1, X86{}, ""};   // std::vector<InputChannelGraph*>: begin (end at +8)
static const Offset O_graphFader{0x480, "__ZN17InputChannelGraph23setChannelFaderPositionEf", "ldr x0", 0, X86{}, ""};                  // InputChannelGraph: ChannelFader*
static const Offset O_faderParam{0x30, "__ZN12ChannelFader12setParameterEjf", "str x0", 0, X86{}, ""};  // ChannelFader: position x 1023, read once per block
// The player control (what DjSystem::getPlayerControl hands out: a DjPlayerStreamingEventSender) and its slots, counted
// from its vptr (the symbol + 0x18); the state's slots too (its vptr is also the symbol + 0x18, which a "vt:" recipe, counting from
// + 0x10, gives 8 too high: so those are used less 8). Windows: the vptr is the vtable, the symbol + 0x10 in the table, and the
// "vt:" values count from it.
static const Offset V_ctlState{0x2b0, "__ZNK8djengine10DjEngineIF21getPlayingTimeFloatMsENS_15EnPlayerChannelE", "ldr x8", 0, X86{}, ""};   // refDjPlayerState
static const Offset V_ctlMute{0x298, "__ZN6rbxfrm28DjPlayerStreamingEventSender16setPartMuteStateENS_9audiopart4PARTEb", "ldr x8", 0, X86{}, ""};
static const Offset V_ctlIso{0x2a0, "__ZN6rbxfrm28DjPlayerStreamingEventSender15setPartIsoValueENS_9audiopart4PARTEd", "ldr x8", 0, X86{}, ""};  // a value: 0.5 is the centre
static const Offset V_ctlFx{0x2a8, "__ZN6rbxfrm28DjPlayerStreamingEventSender14setPartFxStateENS_9audiopart4PARTEb", "ldr x8", 0, X86{}, ""};
static const Addr A_stateVt{"__ZTVN6rbxfrm17DjPlayerUnitStateE", OPTIONAL_ADDR};
static const Offset V_stMuted{0x220, "__ZTVN6rbxfrm17DjPlayerUnitStateE", "vt:__ZNK6rbxfrm17DjPlayerUnitState11isPartMutedENS_9audiopart4PARTE", 0, X86{}, ""};
static const Offset V_stIso{0x228, "__ZTVN6rbxfrm17DjPlayerUnitStateE", "vt:__ZNK6rbxfrm17DjPlayerUnitState14getPartIsoGainENS_9audiopart4PARTE", 0, X86{}, ""};  // a gain: 1 is the centre
static const Offset V_stFx{0x230, "__ZTVN6rbxfrm17DjPlayerUnitStateE", "vt:__ZNK6rbxfrm17DjPlayerUnitState14isPartFxActiveENS_9audiopart4PARTE", 0, X86{}, ""};
// Optional parts of the copy: CFX (the filter knob) and the sync rate (as mods/syncrate.mm reads it).
static const Addr A_mainComponent{"__ZN13MainComponent11getInstanceEv", OPTIONAL_ADDR};
static const Addr A_cfxGet{"__ZNK9effectGui21RbxCfxControlBehavior15getCfxKnobValueEi", OPTIONAL_ADDR};              // (channel) -> 0-1, centre 0.5
static const Addr A_cfxSet{"__ZN9effectGui21RbxCfxControlBehavior15setCfxKnobValueEifPKNS_16RbxCfxControllerE", OPTIONAL_ADDR};  // (channel, value, sender)
static const Offset O_cfxBehavior{0x168, "__ZN9effectGui8CFXPanelC2EP8DjSystemPNS_14RbxEffectPanelE", "str x19", 1, X86{}, ""};  // CFXPanel: RbxCfxControlBehavior*
static const Addr A_toggleRate{"__ZNK8djengine10DjEngineIF14toggleSyncRateENS_15EnPlayerChannelE", OPTIONAL_ADDR};
static const char* kToggle = "__ZN6rbxfrm12DjPlayerUnit14toggleSyncRateEv";
static const Offset O_senderControl{0x40, "__ZN6rbxfrm28DjPlayerStreamingEventSender16setPartMuteStateENS_9audiopart4PARTEb", "ldr x0", 0, X86{}, ""};  // the sender's IDjPlayerControl
static const Offset O_unitDispatcher{0x2d0, kToggle, "ldr x0", 0, X86{}, ""};  // DjPlayerUnit: its DjSyncSlaveBehaveDispatcher
static const Offset O_rate{0x260, "__ZNK6rbxfrm27DjSyncSlaveBehaveDispatcher11getSyncRateEv", "ldr x0", 0, X86{}, ""};  // the dispatcher: the sync rate (double: 0.5 / 1 / 2)
static const Offset O_status{0x250, "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher22changeBehaviorIfNeededEPKNS_12PlayHeadInfoE", "add x19", 1, X86{}, ""};  // its shared status
static const Offset O_hand{0xf, "__ZN6rbxfrm19DjSyncSlaveBehavior21onResetToggleSyncRateEPKNS_12PlayHeadInfoE", "ldr x8", 0, X86{}, ""};  // in it: "rate set by hand" (byte)
// rekordbox's on-screen mixer doesn't follow the engine's setters (measured: TRIM, faders, EQ, the stems' knobs and the
// headphone CUE button kept their old values), and flx4's pickup takes the screen's values for where rekordbox has a
// control. So the copy's channel is set through the screen's own knobs, faders and CUE button, as a mouse would: they
// set the engine themselves (a knob's proportion is the engine's value: measured for TRIM, EQ, fader; a stems knob's is
// what setPartIsoValue takes). Optional: without them the engine's setters alone do it, and the screen stays behind.
static const Addr A_numChildren{"__ZNK4juce9Component21getNumChildComponentsEv", OPTIONAL_ADDR};
static const Addr A_child{"__ZNK4juce9Component17getChildComponentEi", OPTIONAL_ADDR};
static const Addr A_screenBounds{"__ZNK4juce9Component15getScreenBoundsEv", OPTIONAL_ADDR};
static const Addr A_isShowing{"__ZNK4juce9Component9isShowingEv", OPTIONAL_ADDR};
static const Addr A_sliderGet{"__ZNK4juce6Slider8getValueEv", OPTIONAL_ADDR};
static const Addr A_sliderSet{"__ZN4juce6Slider8setValueEdNS_16NotificationTypeE", OPTIONAL_ADDR};
static const Addr A_fromProportion{"__ZN4juce6Slider25proportionOfLengthToValueEd", OPTIONAL_ADDR};
static const Addr A_toProportion{"__ZN4juce6Slider25valueToProportionOfLengthEd", OPTIONAL_ADDR};
static const Addr A_setToggle{"__ZN4juce6Button14setToggleStateEbNS_16NotificationTypeE", OPTIONAL_ADDR};
static const char* kStripClick = "__ZN16MixerControlComp13buttonClickedEPN4juce6ButtonE";
static const Offset O_stripChannel{0x288, kStripClick, "ldr x19", 1, X86{}, ""};  // MixerControlComp: its channel (0-3)
static const Offset O_stripCue{0x260, kStripClick, "ldr x0", 0, X86{}, ""};       // MixerControlComp: the headphone CUE button
static const char* kAssignClick = "__ZN14CrossFaderComp13buttonClickedEPN4juce6ButtonE";
static const Offset O_assignA{0x240, kAssignClick, "ldr x19", 0, X86{}, ""};       // CrossFaderComp: the channels' A buttons (juce::Button**)
static const Offset O_assignACount{0x24c, kAssignClick, "ldr x0", 0, X86{}, ""};   // and how many
static const Offset O_assignB{0x250, kAssignClick, "ldr x19", 2, X86{}, ""};       // the B buttons
static const Offset O_assignBCount{0x25c, kAssignClick, "ldr x19", 1, X86{}, ""};
static const char* kFaderChanged = "__ZN16ChannelFaderComp18sliderValueChangedEPN4juce6SliderE";
static const Offset O_faderChannel{0x258, kFaderChanged, "ldr x19", 0, X86{}, ""};  // ChannelFaderComp: its channel (0-3)
static const Offset O_faderSlider{0x240, kFaderChanged, "ldr x0", 0, X86{}, ""};    // ChannelFaderComp: the fader

namespace {
const char kSender[] = "N6rbxfrm28DjPlayerStreamingEventSenderE", kState[] = "N6rbxfrm17DjPlayerUnitStateE";  // RTTI names
#ifdef _WIN32
const size_t kStatePoint = 0x10, kStateSlotLess = 0;  // the state's vptr from its __ZTV symbol, and what its "vt:" slots are used less
#else
const size_t kStatePoint = 0x18, kStateSlotLess = 8;
#endif
const double kTimeout = 10;   // s, for the whole move up to the swap
const double kSettle = 6;     // ms: the copy's position against the source's (one audio block is 2.9 ms; the reads are a block apart at worst)
// rekordbox elects its sync master again on every audio block, and a channel counts for it from fader position 23 / 1023 (its
// "on air"). Were a master's fader cut to 0, the role would go to some other deck for the moment until the copy is given it, and
// a deck synced to it would lose a sync rate set by hand (its tempo jumped by an octave in a test). So the master's fader is
// cut to this until the copy has the role: 85 dB down.
const float kStillOnAir = 0.03f;
const int kParts = 4;         // stems: vocal, inst, bass, drums

// A rekordbox object's class (RTTI: mangled on macOS, decorated on Windows): "" for none; is() takes the mangled name on both.
const char* rttiName(void* o) { return o ? rtti::name(o) : ""; }
bool is(void* o, const char* mangled) { return rtti::is(o, mangled); }
template <class F> F slot(void* o, size_t off) { return (F)(*(void***)o)[off / 8]; }

// The IDjMixerState's offset in the DjMixerUnit: the thunk's name says it ("Thn392_": this - 392), and its code subtracts it
// from `this` (`sub x20, x0, #0x188`, among the first instructions). Taken from the code, and only if it agrees with the name; 0 if not.
#ifndef _WIN32  // (Windows: no thunk; the IDjMixerState's own RTTI locator says where it is in the unit: mixerUnit)
size_t mixerStateInUnit() {
    static const size_t v = [] {
        if (!A_faderPos) return (size_t)0;
        size_t want = (size_t)atoi(A_faderPos.name + strlen("__ZThn"));
        const uint32_t* p = at<const uint32_t*>(A_faderPos);
        for (int i = 0; i < 24; i++)
            if ((p[i] & 0xFFC003E0) == 0xD1000000 && ((p[i] >> 10) & 0xFFF) == want) return want;  // sub xN, x0, #imm
        return (size_t)0;
    }();
    return v;
}
#endif

bool every(std::initializer_list<const Addr*> a, std::initializer_list<const Offset*> o) {
    for (const Addr* p : a) if (!*p) return false;
    for (const Offset* p : o) if (!p->ok) return false;
    return true;
}
bool canCfx() { return every({&A_mainComponent, &A_cfxGet, &A_cfxSet}, {&O_cfxBehavior}); }
bool canRate() { return every({&A_toggleRate}, {&O_senderControl, &O_unitDispatcher, &O_rate, &O_status, &O_hand}); }

// ---- the engine and the mixer -----------------------------------------------------------------------------------------
void* djSystem() { void* e = engine(); return e ? at<void* (*)(void*)>(A_djSystem)(e) : nullptr; }
void* mixerState() { void* s = djSystem(); return s ? at<void* (*)(void*, int)>(A_mixerState)(s, 0) : nullptr; }
float mxFader(int ch) { void* m = mixerState(); return m ? at<float (*)(void*, int)>(A_faderPos)(m, ch) : 0; }
float mxTrim(int ch) { void* m = mixerState(); return m ? at<float (*)(void*, int)>(A_trimPos)(m, ch) : 0; }
float mxEq(int ch, int band) { void* m = mixerState(); return m ? at<float (*)(void*, int, int)>(A_eqPos)(m, ch, band) : 0; }
bool mxCue(int ch) { void* m = mixerState(); return m && at<bool (*)(void*, int)>(A_cueOn)(m, ch); }
int mxXfa(int ch) { void* e = engine(); return e ? at<int (*)(void*, int)>(A_getXfa)(e, ch) : 0; }
void setFader(int ch, double v) { if (void* e = engine()) at<int (*)(void*, int, double)>(A_setFader)(e, ch, v); }
void setTrim(int ch, double v) { if (void* e = engine()) at<int (*)(void*, int, double)>(A_setTrim)(e, ch, v); }
void setEq(int ch, int band, double v) { if (void* e = engine()) at<int (*)(void*, int, int, double)>(A_setEq)(e, ch, band, v); }
void setXfa(int ch, int v) { if (void* e = engine()) at<int (*)(void*, int, int)>(A_setXfa)(e, ch, v); }
void setCue(int ch, bool on) { if (void* e = engine()) at<int (*)(void*, int, bool)>(A_setCue)(e, ch, on); }
double posMs(int d) { void* e = engine(); return e ? at<float (*)(void*, int)>(A_posMs)(e, d) : 0; }
bool boolOf(const Addr& a, int d) { void* e = engine(); return e && at<bool (*)(void*, int)>(a)(e, d); }
void setBool(const Addr& a, int d, bool on) { if (void* e = engine()) at<void (*)(void*, int, bool)>(a)(e, d, on); }
bool isSync(int d) { return boolOf(A_isSync, d); }
float tempoOf(int d) { void* e = engine(); return e ? at<float (*)(void*, int)>(A_getTempo)(e, d) : 0; }
int master() { void* e = engine(); return e && at<bool (*)(void*)>(A_existMaster)(e) ? at<int (*)(void*)>(A_getMaster)(e) : -1; }
void pauseDeck(int d) { if (void* e = engine()) at<void (*)(void*, int)>(A_pause)(e, d); }

// The deck's tempo range (UiPlayer::setTempoSelectStatus; thisDelta: 0 unless Windows has it in a base's vtable). It
// stores the range, tells the listeners and the controller's SmartFader, and leaves the tempo alone: its callers scale the
// tempo themselves (the same steps in 7.2.19 for Windows and 7.3.0 for macOS), so calling it alone keeps the deck's tempo.
void setTempoSelect(void* up, int range) { at<void (*)(void*, int)>(A_setTempoSelect)((char*)up + thisDelta(A_setTempoSelect), range); }
// A deck's settings the Instant Double doesn't carry (it carries the tempo and key lock).
struct Flags { int range = 0, key = 0; bool keySync = false, quantize = false, slip = false; };
int tempoRange(int d) { void* up = at<void* (*)(int)>(A_getUiPlayer)(d); return up ? *(const int*)((const char*)up + O_tempoRange) : 0; }
Flags readFlags(int d) {
    Flags f;
    void* e = engine();
    f.range = tempoRange(d);
    f.key = e ? at<int (*)(void*, int)>(A_getKeyShift)(e, d) : 0;
    f.keySync = boolOf(A_isKeySync, d), f.quantize = boolOf(A_isQuantize, d), f.slip = boolOf(A_isSlip, d);
    return f;
}
// Sets what differs; true if anything did. (The key: reset, then shifted: right whether the shift is absolute or relative.)
bool applyFlags(int d, const Flags& f) {
    Flags now = readFlags(d);
    void* e = engine();
    bool did = false;
    if (!e) return false;
    if (f.range > 0 && now.range != f.range) {
        if (void* up = at<void* (*)(int)>(A_getUiPlayer)(d)) setTempoSelect(up, f.range), did = true;
    }
    if (now.key != f.key) {
        at<void (*)(void*, int)>(A_resetKey)(e, d);
        if (f.key) at<void (*)(void*, int, int)>(A_shiftKey)(e, d, f.key);
        did = true;
    }
    if (now.keySync != f.keySync) setBool(A_setKeySync, d, f.keySync), did = true;
    if (now.quantize != f.quantize) setBool(A_setQuantize, d, f.quantize), did = true;
    if (now.slip != f.slip) setBool(A_setSlip, d, f.slip), did = true;
    return did;
}

// ---- stems: the deck's player control and state (IDjPlayerControl / IDjPlayerState), checked by class before each call
void* playerControl(int d) {
    void* s = djSystem();
    void* c = s ? at<void* (*)(void*, int)>(A_playerControl)(s, d) : nullptr;
    return is(c, kSender) ? c : nullptr;
}
void* playerState(int d) {
    void* c = playerControl(d);
    void* st = c ? slot<void* (*)(void*)>(c, V_ctlState)(c) : nullptr;
    // (the vptr must be the state's own vtable's address point: also what makes the slots below, less 8, the right ones)
    return st && is(st, kState) && *(void**)st == (void*)(A_stateVt + kStatePoint + g_slide) ? st : nullptr;
}
bool partMuted(int d, int p) { void* s = playerState(d); return s && slot<bool (*)(void*, int)>(s, V_stMuted - kStateSlotLess)(s, p); }
float partIso(int d, int p) { void* s = playerState(d); return s ? slot<float (*)(void*, int)>(s, V_stIso - kStateSlotLess)(s, p) : 1.f; }
bool partFx(int d, int p) { void* s = playerState(d); return !s || slot<bool (*)(void*, int)>(s, V_stFx - kStateSlotLess)(s, p); }  // (on unless said)
void setPartMute(int d, int p, bool m) { if (void* c = playerControl(d)) slot<void (*)(void*, int, bool)>(c, V_ctlMute)(c, p, m); }
void setPartIso(int d, int p, double v) { if (void* c = playerControl(d)) slot<void (*)(void*, int, double)>(c, V_ctlIso)(c, p, v); }
void setPartFx(int d, int p, bool f) { if (void* c = playerControl(d)) slot<void (*)(void*, int, bool)>(c, V_ctlFx)(c, p, f); }
int mutedMask(int d) { int m = 0; for (int p = 0; p < kParts; p++) m |= partMuted(d, p) << p; return m; }
// Whether the deck's stems are in use: a part muted, an isolator knob off its centre, or the beat FX off a part.
bool stemsInUse(int d) {
    if (mutedMask(d)) return true;
    for (int p = 0; p < kParts; p++)
        if (std::fabs(partIso(d, p) - 1.f) > 0.01f || !partFx(d, p)) return true;
    return false;
}

// ---- CFX (the filter knob): rekordbox's CFXPanel keeps each channel's, also while its panel is hidden ----------------------
void* cfxBehavior() {
    if (!canCfx()) return nullptr;
    static ComponentPath path;
    void* main = at<void* (*)()>(A_mainComponent)();
    void* panel = main ? findComponent(main, path, [](void* c) { return is(c, "N9effectGui8CFXPanelE"); }) : nullptr;
    void* b = panel ? *(void**)((char*)panel + O_cfxBehavior) : nullptr;
    return is(b, "N9effectGui21RbxCfxControlBehaviorE") ? b : nullptr;
}

// ---- rekordbox's on-screen mixer (main thread): a channel's strip, its knobs, fader and CUE button -------------------------
bool canScreen() {
    return every({&A_mainComponent, &A_numChildren, &A_child, &A_screenBounds, &A_isShowing, &A_sliderGet, &A_sliderSet, &A_fromProportion, &A_toProportion, &A_setToggle},
                 {&O_stripChannel, &O_stripCue, &O_faderChannel, &O_faderSlider});
}
bool canAssign() { return canScreen() && every({}, {&O_assignA, &O_assignACount, &O_assignB, &O_assignBCount}); }
struct Box { int x, y, w, h; };  // juce::Rectangle<int>
Box screenBounds(void* c) {
#ifdef _WIN32
    Box b{};  // (MSVC returns it through a hidden pointer after `this`)
    at<void* (*)(void*, Box*)>(A_screenBounds)(c, &b);
    return b;
#else
    return at<Box (*)(void*)>(A_screenBounds)(c);
#endif
}
int kids(void* c) { return at<int (*)(void*)>(A_numChildren)(c); }
void* kid(void* c, int i) { return at<void* (*)(void*, int)>(A_child)(c, i); }
bool isSlider(void* c) { return is(c, "12CustomSlider") || is(c, "N4juce6SliderE"); }
void* mixerPanel() {
    static ComponentPath path;
    void* main = at<void* (*)()>(A_mainComponent)();
    return main ? findComponent(main, path, [](void* c) { return is(c, "17MixerControlPanel"); }) : nullptr;
}
void* stripOf(void* panel, int ch) {  // the channel's MixerControlComp
    for (int i = 0, n = panel ? kids(panel) : 0; i < n; i++) {
        void* c = kid(panel, i);
        if (is(c, "16MixerControlComp") && *(const int*)((const char*)c + O_stripChannel) == ch) return c;
    }
    return nullptr;
}
// A channel's controls on screen, nullptr where one isn't found. knob: EQ HI, MID, LOW; iso: the stems' three knobs (top down).
struct Screen { void* trim = nullptr; void* eq[3] = {}; void* iso[3] = {}; void* fader = nullptr; void* cue = nullptr; };
Screen screenOf(int ch) {
    Screen s;
    if (!canScreen()) return s;
    void* panel = mixerPanel();
    void* strip = stripOf(panel, ch);
    if (!strip) return s;
    void* cue = *(void**)((char*)strip + O_stripCue);
    if (is(cue, "16CustomTextButton")) s.cue = cue;
    for (int i = 0, n = kids(strip); i < n; i++) {
        void* c = kid(strip, i);
        bool eq = is(c, "13EqControlComp"), iso = is(c, "18PartIsoControlComp");
        if (isSlider(c) && is(c, "12CustomSlider") && (!s.trim || at<bool (*)(void*)>(A_isShowing)(c))) s.trim = c;  // (rekordbox keeps a second, hidden one)
        if (!eq && !iso) continue;
        std::vector<std::pair<int, void*>> k;
        for (int j = 0, m = kids(c); j < m; j++)
            if (void* x = kid(c, j); isSlider(x)) k.push_back({screenBounds(x).y, x});
        if (k.size() != 3) continue;
        std::sort(k.begin(), k.end());
        for (int j = 0; j < 3; j++) (eq ? s.eq : s.iso)[j] = k[j].second;
    }
    // the fader: a ChannelFaderComp somewhere in the panel, with this channel
    std::vector<std::pair<void*, int>> todo{{panel, 0}};
    while (!todo.empty() && !s.fader) {
        auto [c, depth] = todo.back();
        todo.pop_back();
        if (is(c, "16ChannelFaderComp")) {
            void* f = *(void**)((char*)c + O_faderSlider);
            if (*(const int*)((const char*)c + O_faderChannel) == ch && isSlider(f)) s.fader = f;
            continue;
        }
        if (depth < 4)
            for (int i = 0, n = kids(c); i < n; i++) todo.push_back({kid(c, i), depth + 1});
    }
    return s;
}
double proportion(void* slider) { return at<double (*)(void*, double)>(A_toProportion)(slider, at<double (*)(void*)>(A_sliderGet)(slider)); }
// As a mouse would turn it (juce::sendNotificationSync): the knob's component sets the engine.
void turn(void* slider, double p) {
    if (slider) at<void (*)(void*, double, int)>(A_sliderSet)(slider, at<double (*)(void*, double)>(A_fromProportion)(slider, std::clamp(p, 0.0, 1.0)), 2);
}
void press(void* button, bool on) {
    if (button) at<void (*)(void*, bool, int)>(A_setToggle)(button, on, 2);  // (sends the click: MixerControlComp sets the engine's CUE)
}
// The crossfader side (engine: 0 both, 1 A, 2 B). On screen two buttons per channel (rekordbox saves
// what they show when it quits: OwnSide).
void putXfa(int ch, int v) {
    setXfa(ch, v);
    if (!canAssign()) return;
    static ComponentPath path;
    void* main = at<void* (*)()>(A_mainComponent)();
    char* x = main ? (char*)findComponent(main, path, [](void* c) { return is(c, "14CrossFaderComp"); }) : nullptr;
    if (!x) return;
    void **a = *(void***)(x + O_assignA), **b = *(void***)(x + O_assignB);
    auto show = [&](void** buttons, int count, bool on) {
        if (buttons && ch < count && strstr(rttiName(buttons[ch]), "Button")) at<void (*)(void*, bool, int)>(A_setToggle)(buttons[ch], on, 0);
    };
    show(a, *(const int*)(x + O_assignACount), v == 1);
    show(b, *(const int*)(x + O_assignBCount), v == 2);
}
bool g_running = false;  // a move is under way
// The crossfader side is a deck's own setting: it goes along with the track, and the deck gets its own back once the track has left
// it or rekordbox quits (else a move would have changed the deck's side for good).
struct OwnSide { int own = -1, set = 0; std::string path; } g_own[4];
int ownSide(int d) { return g_own[d].own >= 0 && mxXfa(d) == g_own[d].set ? g_own[d].own : mxXfa(d); }
void giveBack(int d) {
    if (g_own[d].own >= 0 && mxXfa(d) == g_own[d].set) putXfa(d, g_own[d].own);  // (changed by hand meanwhile: that stays)
    g_own[d] = {};
}
void watchSides() {
    bool any = false;
    for (int d = 0; d < 4; d++) {
        if (g_own[d].own >= 0 && !g_running && deckPath(d) != g_own[d].path) giveBack(d);
        any |= g_own[d].own >= 0;
    }
    static bool waits;  // (one timer, only while a deck has another's side)
    if (!any || waits) return;
    waits = true;
    plat::onMainAfter(0.25, [] { waits = false, watchSides(); });
}
void keepSide(int d, int own, const std::string& path) {
    static bool once = (atQuit([] { for (int i = 0; i < 4; i++) if (g_own[i].own >= 0) giveBack(i); }), true);
    (void)once;
    g_own[d] = own == mxXfa(d) ? OwnSide{} : OwnSide{own, mxXfa(d), path};
    watchSides();
}
// The engine's own setters too, after the screen's (exact: a knob's steps round the value a little).
void putFader(int ch, double v) { turn(screenOf(ch).fader, v); setFader(ch, v); }
void putCue(int ch, bool on) { press(screenOf(ch).cue, on); setCue(ch, on); }
void putTrim(int ch, double v) { turn(screenOf(ch).trim, v); setTrim(ch, v); }
void putEq(int ch, int band, double v) { turn(screenOf(ch).eq[band], v); setEq(ch, band, v); }
// The stems' three knobs on screen, as proportions (-1: not found).
void isoKnobs(int ch, double k[3]) { Screen s = screenOf(ch); for (int i = 0; i < 3; i++) k[i] = s.iso[i] ? proportion(s.iso[i]) : -1; }
void putIsoKnobs(int ch, const double k[3]) { Screen s = screenOf(ch); for (int i = 0; i < 3; i++) if (k[i] >= 0) turn(s.iso[i], k[i]); }

// ---- the sync rate (x1/2, x1, x2) a deck's BEAT SYNC runs at: its DjPlayerUnit's dispatcher (mods/syncrate.mm) --------------
// false if it can't be read. hand: the rate was set by hand (the controller's rate toggle), not picked by rekordbox.
bool syncRate(int d, double& rate, bool& hand) {
    if (!canRate()) return false;
    void* c = playerControl(d);
    char* pc = c ? *(char**)((char*)c + O_senderControl) : nullptr;
    pc = rtti::whole(pc);  // (the control is a secondary base of the unit: the way to the whole object is in its vtable)
    if (!pc || !is(pc, "N6rbxfrm12DjPlayerUnitE")) return false;
    char* disp = *(char**)(pc + O_unitDispatcher);
    if (!disp) return false;
    rate = *(volatile double*)(disp + O_rate);
    hand = *(volatile char*)(disp + O_status + O_hand) != 0;
    return rate == 0.5 || rate == 1 || rate == 2;
}

// ---- the swap, in the audio thread ------------------------------------------------------------------------------------------
// DjMixerUnit::processBlock runs once per audio block and reads each ChannelFader's parameter once, so both are
// written first, in the same call, and both channels change in the same block (each with the fader's own 0.67 ms ramp).
struct Pending { char* unit; char* fa; char* fb; float va, vb; };
Pending g_swap;                        // (written before g_pending is stored, read by the audio thread after it)
std::atomic<Pending*> g_pending{nullptr};
std::atomic<double> g_appliedAt{0};
void (*g_mixNext)(void*, void*, void*);
bool g_hooked;

void mixProcess(void* unit, void* buffer, void* midi) {  // audio thread: one atomic load unless a swap waits
    if (Pending* p = g_pending.load(std::memory_order_acquire)) {
        // (only the mixer the faders belong to: another DjMixerUnit instance leaves it for that one)
        if (p->unit == unit && g_pending.compare_exchange_strong(p, nullptr)) {
            *(float*)(p->fa + O_faderParam) = p->va * 1023.f;
            *(float*)(p->fb + O_faderParam) = p->vb * 1023.f;
            g_appliedAt.store(plat::monotonic());
        }
    }
    g_mixNext(unit, buffer, midi);
}
// Once, at the first move; the hook stays (it chains to what the slot held, and does nothing without a request).
bool hookMixer() {
    static bool tried;
    if (tried) return g_hooked;
    tried = true;
#ifdef _WIN32
    // (the one slot of DjMixerUnit's own vtable, RTTI subobject offset 0, that holds its processBlock; null if none or several)
    void** s = msvcVtableSlot(A_mixVt, A_mixProcess + g_slide, 0);
    if (!s) {
        logf("flx4: move: DjMixerUnit's processBlock is in no slot (or several) of its vtable: no swap hook");
        return false;
    }
#else
    void** s = (void**)(at<char*>(A_mixVt) + 0x10 + V_mixProcess);
#endif
    // (the slot must hold DjMixerUnit's own processBlock: else the recipe is off, and a hook of another function would crash)
    if (*s != (void*)(A_mixProcess + g_slide)) {
        logf("flx4: move: DjMixerUnit's processBlock slot holds something else (%p, expected %p): no swap hook", *s, (void*)(A_mixProcess + g_slide));
        return false;
    }
    g_mixNext = (void (*)(void*, void*, void*))*s;
    g_hooked = patchSlot(s, (void*)&mixProcess) != nullptr;
    logf("flx4: move: audio-block swap %s", g_hooked ? "hooked into DjMixerUnit::processBlock" : "could not be hooked");
    return g_hooked;
}
char* mixerUnit() {
    char* m = (char*)mixerState();
#ifdef _WIN32
    char* u = rtti::whole(m);  // (the IDjMixerState's vtable locator: its offset in the unit, 352 in 7.2.19)
#else
    size_t in = mixerStateInUnit();
    char* u = m && in ? m - in : nullptr;
#endif
    return u && is(u, "11DjMixerUnit") ? u : nullptr;
}
// The ChannelFader of channel ch (null if anything is not as expected).
char* channelFader(char* unit, int ch) {
    if (!unit || !unit[O_unitInternal]) return nullptr;
    char** b = *(char***)(unit + O_unitGraphs);
    char** e = *(char***)(unit + O_unitGraphs + 8);
    if (!b || ch < 0 || ch >= e - b || !b[ch]) return nullptr;
    char* f = *(char**)(b[ch] + O_graphFader);
    return is(f, "12ChannelFader") ? f : nullptr;
}

// ---- the move: a state machine on the main thread ---------------------------------------------------------------------------
enum Stage { ST_WAIT, ST_STEMS, ST_RATE, ST_POS, ST_SWAP, ST_END, ST_UNLOAD, ST_BACK };  // before ST_SWAP a failure undoes everything
struct Move {
    int src = -1, dst = -1, good = 0, toggles = 0, isoTries = 0, other = 0;
    unsigned gen = 0;
    Stage stage = ST_WAIT;
    double t0 = 0, stageAt = 0, playingAt = 0, lastToggle = 0;
    std::string path, dstPath, why;  // the track, what the target held before, and what went wrong (ST_BACK)
    bool arrived = false, stopped = false;  // the copy was seen on the target; paused after a failure
    float fader = 0;  // the source's channel fader (read again at the swap)
    bool srcCue = false;
    bool wasMaster = false;  // the source was the master when the swap was posted
    double isoSet[kParts] = {};  // the value last given to setPartIsoValue for each of the copy's parts (0: none yet)
    // the target's channel and deck as they were, put back on a failure
    float dstFader = 0, dstTrim = 0, dstEq[3] = {};
    float dstCfx = -1;
    bool dstCue = false, dstSync = false;
    int dstXfa = 0, dstOwnXfa = 0;
    double dstKnobs[3] = {-1, -1, -1};  // its stems knobs on screen
    Flags dstFlags;
};
Move g_mv;
unsigned g_gen = 0;
std::function<void(bool, const std::string&)> g_done;

double since() { return (plat::monotonic() - g_mv.t0) * 1000; }
void note(const char* f, ...) __attribute__((format(printf, 1, 2)));
void note(const char* f, ...) {
    char b[320];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    logf("flx4: move %d -> %d: %s after %.0f ms", g_mv.src + 1, g_mv.dst + 1, b, since());
}
std::string say(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string say(const char* f, ...) {
    char b[200];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    return b;
}

// The only way out of a move: done runs once.
void finish(bool ok, const std::string& why) {
    auto done = std::move(g_done);
    g_done = nullptr;
    g_running = false;
    if (done) done(ok, why);
}
// Whether the target holds the source's track.
bool isCopy() { return deckLoaded(g_mv.dst) && deckPath(g_mv.dst) == g_mv.path; }
// Unloading a deck with KEY SYNC on turns it off on every deck (rekordbox does): off on the paused deck first, a moment before.
void readyToUnload(int d) {
    pauseDeck(d);
    if (boolOf(A_isKeySync, d)) setBool(A_setKeySync, d, false);
}
void later(unsigned gen);
void fail(const std::string& why) {
    Move& m = g_mv;
    g_pending.exchange(nullptr);  // (a swap not yet taken is withdrawn)
    note("FAILED: %s; deck %d %s", why.c_str(), m.src + 1, deckPlaying(m.src) ? "keeps playing" : "does not play");
    m.why = why, m.stage = ST_BACK, m.stageAt = plat::monotonic();
    later(m.gen);
}
// A moment after a failure: the copy goes (its track unloaded if the move loaded it), the channel as it was.
void putBack() {
    Move& m = g_mv;
    if (isCopy()) deckUnload(m.dst);
    putFader(m.dst, 0);
    putXfa(m.dst, m.dstXfa);
    putTrim(m.dst, m.dstTrim);
    for (int b = 0; b < 3; b++) putEq(m.dst, b, m.dstEq[b]);
    putIsoKnobs(m.dst, m.dstKnobs);
    if (m.dstCfx >= 0)
        if (void* c = cfxBehavior()) at<void (*)(void*, int, float, const void*)>(A_cfxSet)(c, m.dst, m.dstCfx, nullptr);
    applyFlags(m.dst, m.dstFlags);
    if (isSync(m.dst) != m.dstSync) setBool(A_setSync, m.dst, m.dstSync);
    putCue(m.dst, m.dstCue);
    putFader(m.dst, m.dstFader);  // (last: the channel is quiet until everything else is back)
    finish(false, m.why);
}

// Step 3 of the sequence: everything the copy has to have as the source's, while it is silent.
void copyAcross() {
    Move& m = g_mv;
    int s = m.src, d = m.dst;
    putTrim(d, mxTrim(s));
    for (int b = 0; b < 3; b++) putEq(d, b, mxEq(s, b));
    if (void* c = cfxBehavior()) {
        float v = at<float (*)(void*, int)>(A_cfxGet)(c, s);
        // (a null sender: the call is made as rekordbox makes it for a knob that no controller moved; not tried live before)
        at<void (*)(void*, int, float, const void*)>(A_cfxSet)(c, d, v, nullptr);
        note("CFX %.3f copied (read back %.3f)", v, at<float (*)(void*, int)>(A_cfxGet)(c, d));
    } else {
        note("CFX not copied: the CFX settings were not found");
    }
    if (applyFlags(d, readFlags(s))) note("deck settings set again (the load had changed them)");
    // the stems: the knobs on screen as the source's (rekordbox's knobs set the parts they stand for). The state shows a new
    // gain ~25 ms late, so ST_STEMS reads them back and corrects each part that isn't the source's. setPartIsoValue takes a
    // value of which the gain is about twice (measured 0.1 -> 0.197, 0.3 -> 0.607, 0.75 -> 1.489): the gain halved to start with
    double knobs[3];
    isoKnobs(s, knobs);
    putIsoKnobs(d, knobs);
    for (int p = 0; p < kParts; p++) {
        bool mute = partMuted(s, p), fx = partFx(s, p);
        if (partMuted(d, p) != mute) setPartMute(d, p, mute);
        if (partFx(d, p) != fx) setPartFx(d, p, fx);
    }
    if (isSync(s) && !isSync(d)) {
        setBool(A_setSync, d, true);
        note("BEAT SYNC on");
    }
}
// Just before the swap: a knob turned on the source since copyAcross (the stems take a second or two) is copied again.
// True if the copy already had everything that is heard.
bool sameSound() {
    Move& m = g_mv;
    bool same = true;
    if (std::fabs(mxTrim(m.src) - mxTrim(m.dst)) > 0.01f) putTrim(m.dst, mxTrim(m.src)), same = false;
    for (int b = 0; b < 3; b++)
        if (std::fabs(mxEq(m.src, b) - mxEq(m.dst, b)) > 0.01f) putEq(m.dst, b, mxEq(m.src, b)), same = false;
    if (void* c = cfxBehavior()) {
        auto cfx = at<float (*)(void*, int)>(A_cfxGet);
        float v = cfx(c, m.src);
        if (std::fabs(v - cfx(c, m.dst)) > 0.01f) at<void (*)(void*, int, float, const void*)>(A_cfxSet)(c, m.dst, v, nullptr), same = false;
    }
    Flags s = readFlags(m.src), d = readFlags(m.dst);
    if (s.key != d.key && !s.keySync) applyFlags(m.dst, s), same = false;  // (with KEY SYNC rekordbox sets the shift)
    if (boolOf(A_isKeyLock, m.src) != boolOf(A_isKeyLock, m.dst)) setBool(A_setKeyLock, m.dst, boolOf(A_isKeyLock, m.src)), same = false;
    return same;
}
void tick(unsigned gen);
void later(unsigned gen) { plat::onMainAfter(0.015, [gen] { tick(gen); }); }

void tick(unsigned gen) {
    if (!g_running || gen != g_mv.gen) return;
    Move& m = g_mv;
    double t = plat::monotonic();
    if (isCopy()) m.arrived = true;
    if (m.stage < ST_SWAP) {
        if (!deckLoaded(m.src) || !deckPlaying(m.src)) return fail(say("deck %d stopped", m.src + 1));
        if (deckPath(m.src) != m.path) return fail(say("deck %d got another track", m.src + 1));
        if (t - m.t0 > kTimeout) return fail("it took too long");
    }
    switch (m.stage) {
    case ST_WAIT: {  // the copy plays the same track at the source's position, twice running; the stretcher and the stems have settled
        if (!deckLoaded(m.dst) || !deckPlaying(m.dst) || deckPath(m.dst) != m.path) {
            m.playingAt = 0, m.good = 0;
            // (another track playing there: the user started the deck. Not for one tick only: the path may change a moment late)
            m.other = deckLoaded(m.dst) && deckPlaying(m.dst) && !deckLoading(m.dst) ? m.other + 1 : 0;
            if (m.other > 5) return fail(say("deck %d was started", m.dst + 1));
            break;
        }
        if (!m.playingAt) m.playingAt = t, note("copy playing");
        double d = posMs(m.dst) - posMs(m.src), playing = t - m.playingAt;
        m.good = std::fabs(d) < kSettle ? m.good + 1 : 0;
        bool settled = m.good >= 2;
        if (playing > 4) return fail(say("deck %d jumped", m.src + 1));  // (a hot cue or the jog wheel since the copy was made)
        if (boolOf(A_isKeyLock, m.src) && std::fabs(tempoOf(m.src)) > 0.01f && playing < 1.0) settled = false;  // key lock off 0 %: its stretcher settles in ~1 s
        // The copy plays the full mix until its stems are read (they matched the source's at 0.7-1.0 s), and its mute flag says
        // "muted" before the audio is: its parts muted as the source's AND a fixed wait. (rekordbox's own "stems ready" call is untested.)
        if (stemsInUse(m.src) && (mutedMask(m.dst) != mutedMask(m.src) || playing < 1.5)) settled = false;
        if (!settled) break;
        note("copy in place (position %+.2f ms)", d);
        bool stems = stemsInUse(m.src) || stemsInUse(m.dst);
        copyAcross();
        m.stage = stems ? ST_STEMS : isSync(m.src) ? ST_RATE : ST_POS, m.stageAt = t, m.good = 0;
        break;
    }
    case ST_STEMS: {  // the copy's parts read back (the state follows the setters ~25 ms late) and corrected, a few times at most
        if (t - m.stageAt < 0.04) break;
        int off = 0;
        for (int p = 0; p < kParts; p++) {
            bool mute = partMuted(m.src, p), fx = partFx(m.src, p);
            float want = partIso(m.src, p), got = partIso(m.dst, p);
            if (partMuted(m.dst, p) != mute) setPartMute(m.dst, p, mute), off++;
            if (partFx(m.dst, p) != fx) setPartFx(m.dst, p, fx), off++;
            if (std::fabs(got - want) <= 0.004f) continue;
            off++;
            if (m.isoTries >= 3) note("stem %d: isolator gain %.3f, the copy has %.3f", p, want, got);
            else setPartIso(m.dst, p, m.isoSet[p] = std::clamp(m.isoSet[p] && got > 0.01f ? m.isoSet[p] * want / got : want / 2.0, 0.0, 1.0));
        }
        if (off && m.isoTries++ < 3) {
            m.stageAt = t;
            break;
        }
        if (off) return fail("the stems could not be set the same");  // (heard at the swap)
        note("stems as the source's (%d corrections)", m.isoTries);
        m.stage = isSync(m.src) ? ST_RATE : ST_POS, m.stageAt = t, m.good = 0;
        break;
    }
    case ST_RATE: {  // a sync rate set by hand on the source: the copy's toggled until it is the same (it picks its own for a new track)
        if (t - m.stageAt < 0.1) break;  // (BEAT SYNC takes a moment)
        double rs = 0, rd = 0;
        bool hs = false, hd = false;
        bool read = syncRate(m.src, rs, hs) && syncRate(m.dst, rd, hd);
        if (!read || !hs || rs == rd) {
            if (read && hs) note("sync rate x%g as the source's", rd);
            m.stage = ST_POS, m.stageAt = t, m.good = 0;
            break;
        }
        if (m.toggles < 2 && t - m.lastToggle > 0.08) {
            if (void* e = engine()) at<void (*)(void*, int)>(A_toggleRate)(e, m.dst);
            m.toggles++, m.lastToggle = t;
            note("sync rate toggled (x%g, the source has x%g)", rd, rs);
        } else if (m.toggles >= 2 && t - m.lastToggle > 0.15) {
            note("sync rate x%g, the source has x%g: left as it is", rd, rs);
            m.stage = ST_POS, m.stageAt = t, m.good = 0;
        }
        break;
    }
    case ST_POS: {  // the position once more (BEAT SYNC may have moved the copy to a beat), then the swap
        if (isSync(m.src) && !isSync(m.dst)) {
            if (t - m.stageAt > 0.5) return fail("BEAT SYNC did not turn on");
            break;
        }
        double d = posMs(m.dst) - posMs(m.src);
        // (the tempo too: a copy at another tempo passes the source's position now and then)
        m.good = std::fabs(d) < kSettle && std::fabs(tempoOf(m.dst) - tempoOf(m.src)) < 0.02f ? m.good + 1 : 0;
        if (m.good < 3) {
            if (t - m.stageAt > 2) return fail("the copy fell out of step");
            break;
        }
        if (!sameSound()) {  // (again at the next tick; the 2 s go on)
            if (t - m.stageAt > 2) return fail("the copy's settings could not be set the same");
            break;
        }
        m.fader = mxFader(m.src);  // (as it is now: the fader may have been moved during the move)
        char* unit = mixerUnit();
        char *fa = channelFader(unit, m.src), *fb = channelFader(unit, m.dst);
        if (!fa || !fb) return fail("the mixer is not as expected");
        m.wasMaster = master() == m.src;
        g_swap = {unit, fa, fb, m.wasMaster ? std::min(m.fader, kStillOnAir) : 0.f, m.fader};
        g_appliedAt.store(0);
        g_pending.store(&g_swap, std::memory_order_release);
        note("swap posted (position %+.2f ms)", d);
        m.stage = ST_SWAP, m.stageAt = t;
        break;
    }
    case ST_SWAP: {
        if (g_pending.load(std::memory_order_acquire)) {
            if (t - m.stageAt <= 0.3) break;
            // (taken in the meantime: it happened; else withdrawn, and nothing has)
            if (g_pending.exchange(nullptr)) return fail("the audio thread did not take the swap");
        }
        note("faders swapped in the audio thread (%.2f ms after posting)", (g_appliedAt.load() - m.stageAt) * 1000);
        // the same values through rekordbox: its own record, and the screen
        putFader(m.dst, m.fader);
        if (m.wasMaster) {
            if (void* e = engine()) at<int (*)(void*, int, int)>(A_setMaster)(e, m.dst, 1);
        } else {
            putFader(m.src, 0);
        }
        if (m.srcCue) putCue(m.dst, true), putCue(m.src, false);
        m.stage = ST_END, m.stageAt = t;
        break;
    }
    case ST_END:  // the source is silent: paused and unloaded
        if (t - m.stageAt < 0.05) break;
        if (m.wasMaster) {
            if (master() != m.dst && t - m.stageAt < 0.3) break;
            note("master: deck %d", master() + 1);
            putFader(m.src, 0);
        }
        readyToUnload(m.src);
        m.stage = ST_UNLOAD, m.stageAt = t;
        break;
    case ST_UNLOAD:
        if (t - m.stageAt < (deckPlaying(m.src) ? 0.5 : 0.04)) break;
        if (deckPlaying(m.src)) note("deck %d still plays: unloaded anyway", m.src + 1);
        deckUnload(m.src);
        putFader(m.src, m.fader);  // the controller's fader is still where it was: the side picks the deck up where it left it
        note("done: deck %d plays it, deck %d is empty (position %.1f ms)", m.dst + 1, m.src + 1, posMs(m.dst));
        keepSide(m.dst, m.dstOwnXfa, m.path);
        return finish(true, "");
    case ST_BACK:
        // A copy still on its way (rekordbox doesn't say "loading" for an Instant Double, and a Spotify track takes a second)
        // would play on a channel that is up again: it is waited for with the fader down, unless the deck is used for something else.
        if (!m.arrived && t - m.stageAt < 3 && !deckPlaying(m.dst) && (deckPath(m.dst) == m.dstPath || deckPath(m.dst) == m.path)) break;
        if (isCopy() && !m.stopped) {
            readyToUnload(m.dst);
            m.stopped = true, m.stageAt = t;
        }
        if (m.stopped && t - m.stageAt < 0.06) break;  // (paused, then unloaded: never heard)
        return putBack();
    }
    later(gen);
}

}  // namespace

namespace flx4move {

bool available() {
#if RBM_MAC_X86
    return false;  // (only tried on Apple Silicon)
#else
    static const bool ok = every({&A_loadTrackDouble, &A_getUiPlayer, &A_setTempoSelect, &A_djSystem, &A_mixerState, &A_playerControl, &A_faderPos, &A_trimPos,
                                  &A_eqPos, &A_cueOn, &A_getXfa, &A_setFader, &A_setTrim, &A_setEq, &A_setXfa, &A_setCue, &A_posMs, &A_getTempo, &A_isKeyLock, &A_setKeyLock,
                                  &A_getKeyShift, &A_shiftKey, &A_resetKey, &A_isKeySync, &A_setKeySync, &A_isQuantize, &A_setQuantize, &A_isSlip, &A_setSlip,
                                  &A_isSync, &A_setSync, &A_existMaster, &A_getMaster, &A_setMaster, &A_pause, &A_mixVt, &A_mixProcess, &A_stateVt},
                                 {&O_tempoRange,
#ifndef _WIN32
                                  &V_mixProcess,
#endif
                                  &O_unitInternal, &O_unitGraphs, &O_graphFader, &O_faderParam, &V_ctlState, &V_ctlMute,
                                  &V_ctlIso, &V_ctlFx, &V_stMuted, &V_stIso, &V_stFx}) && canCfx()
#ifndef _WIN32
                           && mixerStateInUnit()
#endif
        ;
    return ok;
#endif
}

bool running() { return g_running; }
bool channel(int ch, float v[6]) {
    void* c = available() ? cfxBehavior() : nullptr;
    if (!c || !mixerState()) return false;
    v[0] = mxTrim(ch), v[4] = mxFader(ch), v[5] = at<float (*)(void*, int)>(A_cfxGet)(c, ch);
    for (int b = 0; b < 3; b++) v[1 + b] = mxEq(ch, b);
    return true;
}
bool canSetTempoRange() {
#if RBM_MAC_X86
    return false;
#else
    return A_getUiPlayer && A_setTempoSelect;
#endif
}
void setTempoRange(int deck, int range) {
    if (void* up = canSetTempoRange() ? at<void* (*)(int)>(A_getUiPlayer)(deck) : nullptr) setTempoSelect(up, range);
}

void start(int src, int dst, std::function<void(bool, const std::string&)> done) {
    auto refuse = [&](const std::string& why) {
        logf("flx4: move %d -> %d refused: %s", src + 1, dst + 1, why.c_str());
        if (done) plat::onMain([done, why] { done(false, why); });
    };
    int n = std::min(deckCount(), 4);
    if (g_running) return refuse("another move is running");
    if (!available()) return refuse("not available in this rekordbox");
    if (src < 0 || dst < 0 || src >= n || dst >= n || src == dst) return refuse("not two decks");
    if (!deckLoaded(src) || !deckPlaying(src) || deckPath(src).empty()) return refuse(say("deck %d isn't playing", src + 1));
    if (deckPlaying(dst) || deckLoading(dst)) return refuse(say("deck %d is busy", dst + 1));
    char* unit = mixerUnit();
    if (!channelFader(unit, src) || !channelFader(unit, dst)) return refuse("the mixer is not as expected");
    if (!cfxBehavior()) return refuse("the CFX settings were not found");  // (a filter on the source would be missing on the copy)
    if (!hookMixer()) return refuse("the audio swap could not be set up");
    // 1. the source is looked at, the target's channel is remembered; nothing of the source is changed from here on
    g_mv = Move{};
    Move& m = g_mv;
    m.src = src, m.dst = dst, m.gen = ++g_gen, m.t0 = plat::monotonic(), m.path = deckPath(src), m.dstPath = deckPath(dst);
    m.fader = mxFader(src), m.srcCue = mxCue(src);
    m.dstFader = mxFader(dst), m.dstTrim = mxTrim(dst), m.dstCue = mxCue(dst), m.dstSync = isSync(dst), m.dstXfa = mxXfa(dst), m.dstOwnXfa = ownSide(dst), m.dstFlags = readFlags(dst);
    for (int b = 0; b < 3; b++) m.dstEq[b] = mxEq(dst, b);
    isoKnobs(dst, m.dstKnobs);
    if (void* c = cfxBehavior()) m.dstCfx = at<float (*)(void*, int)>(A_cfxGet)(c, dst);
    if (done) g_done = std::move(done);
    else g_done = [](bool, const std::string&) {};
    g_running = true;
    note("start: %s, fader %.3f, master %d, BEAT SYNC %d, key lock %d, tempo %+.2f %%, stems in use %d", m.path.c_str(), m.fader, master() == src,
         isSync(src), boolOf(A_isKeyLock, src), tempoOf(src), stemsInUse(src));
    // 2. the target silent: fader down, CUE off, crossfader side as the source's
    putFader(dst, 0);
    putCue(dst, false);
    putXfa(dst, mxXfa(src));
    // 3. what the Instant Double doesn't carry
    applyFlags(dst, readFlags(src));
    if (m.dstSync) setBool(A_setSync, dst, false);  // (left on from an earlier track: the copy would follow the master; copyAcross sets the source's)
    note("target silent, deck settings set");
    // 4. the Instant Double (a message to the target's UiPlayer)
    at<void (*)(void*, int, int)>(A_loadTrackDouble)(nullptr, src, dst);
    note("Instant Double asked");
    m.stage = ST_WAIT, m.stageAt = m.t0;
    later(m.gen);
}

}  // namespace flx4move
