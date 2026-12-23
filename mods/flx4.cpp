// flx4: a Pioneer DDJ-FLX4 for four decks and stems, on SHIFT combinations the FLX4 leaves unused:
//   SHIFT + PLAY          that side switches deck: left 1 <-> 3, right 2 <-> 4 (its mixer channel and beat FX too)
//   SHIFT + LOOP IN       the pads become STEMS pads: 1-4 vocal, inst, bass, drums on/off (lit: playing),
//                         5-8 which stems the beat FX applies to; any pad mode button goes back
//   SHIFT + LOOP OUT      the EQ knobs control the stems instead (HI vocal, MID inst, LOW drums); per mixer channel,
//                         as rekordbox's PART ISOLATOR: a side switching deck takes the new channel's
//   SHIFT + SMART FADER   rekordbox's 2 or 4 deck layout (to 2: a side on deck 3 or 4 goes back to 1 or 2)
//   SHIFT + the other side's LOAD   the track playing on the SHIFT side moves to a free deck of the LOAD side
//                         without a break in the sound: flx4_move.cpp does it with rekordbox's Instant Double (the copy
//                         is made silent, takes the mixer settings, stems and BEAT SYNC, then the faders swap inside one
//                         audio block); the LOAD side then controls the copy, and the SHIFT side goes to its other deck
//                         if that plays. The target: the LOAD side's selected deck if empty, its other deck if empty,
//                         then one that is loaded but not playing; a playing deck is never replaced. (Windows: off
//                         by default until it has run there with an FLX4: flx4_move=1.)
//   LOOP IN, LOOP OUT, 4 BEAT, CUE/LOOP CALL < / > and SHIFT + 4 BEAT on a deck that plays a turntable or other input
//                         (linein) loop that input, as they loop a track: linein does it (linein_loop.h), here are the
//                         buttons, their lights and the label on the deck
// Two FLX4s (the flx4duo mod): each has a fixed pair of decks (the first 1/2, the second 3/4), and SHIFT +
// PLAY on either swaps the pairs. g_side has four sides then, 2 and 3 the second controller's.
// The beat FX CH SELECT lever (1, 2, 1&2) picks sides, not channels: 1 is the deck the left side controls, 2 the
// right side's, so the beat FX follows a side to deck 3 or 4 (the FLX4 drives FX1 at 1, FX2 at 2).
// Each switch shows briefly over rekordbox's window. A side's mixer strip (TRIM, EQ, CFX filter, fader) controls its
// deck's channel; with four decks rekordbox's on-screen mixer opens, showing every channel's settings, and the two
// channels the strips control are outlined there. Absolute controls (tempo, faders, knobs) only take over a deck once
// moved to where that deck has them (as on screen), so nothing jumps; until then the on-screen mixer marks where the
// FLX4's knob or fader is (orange). The tempo fader has no knob on that mixer: a gauge over the deck shows its travel
// with the fader and the deck's tempo on it, live, until the fader has picked the tempo up.
// How: the FLX4 talks on channels 1/2 for its decks; its four-deck sibling, the DDJ-FLX6, uses 3/4 for decks 3/4. The
// mod rewrites a switched side's messages to those channels (and back for its LEDs), and build.sh gives
// rekordbox an FLX4 mapping with the FLX6's deck 3/4 columns plus rows for stems (tools/flx4_mapping.py).
//   config: flx4=0 to disable; flx4_mixer=fixed keeps the mixer channels on decks 1/2;
//           flx4_device=<MIDI device> (default DDJ-FLX4; for testing with another device using the same mapping);
//           flx4_log=1 to log every MIDI message in and out (level meters: counted per channel instead)
//           flx4_keep_tempo=1   0: a deck a side switches to takes the tempo rekordbox remembers its fader at
//           flx4_move=1         0: SHIFT + the other side's LOAD is rekordbox's (Windows: 0 by default, not yet run there)
//   development: flx4_inject=93 1E 7F,93 1E 00 sends messages to rekordbox as if from the controller (then cleared);
//           flx4_dump=1 logs the on-screen mixer's components (then cleared)
//           command-flx4 (config folder): "move 3 2" moves deck 3's track to deck 2 as the gesture would; "move" logs whether it is available
#include "../core/rbmod.h"
#include "flx4_overlay.h"
#include "flx4_move.h"
#include "flx4duo.h"
#include "linein_loop.h"
#include <stdarg.h>
#include <string.h>
#ifndef _WIN32
#include <pthread.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <deque>
#include <cmath>
#include <map>
#include <mutex>
#include <new>
#include <thread>
#include <vector>

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting keepTempo{"flx4_keep_tempo", true, {.label = "A deck you switch to keeps its tempo", .help = "Off: it takes the tempo rekordbox remembers its fader at."}};
const Setting mixer{"flx4_mixer", "", {.label = "Mixer channels", .choices = {{"", "Follow the decks"}, {"fixed", "Stay on decks 1 and 2"}}}};
const Setting shiftLoad{"flx4_shift_load", "", {.label = "SHIFT + LOAD",
    .help = "Unloading a deck from the controller (rekordbox has no unload in its MIDI mapping): a deck that plays a turntable or other input (linein) then plays it again.",
    .choices = {{"", "Unloads a deck set to play an input, else rekordbox's own"}, {"unload", "Unloads the deck"}, {"rekordbox", "rekordbox's own (Related tracks / Browse view)"}}}};
// (Windows: off until it has run there with an FLX4; the engine's parts are checked offline only, tools/win/emu/test_flx4move.py)
#ifdef _WIN32
const Setting move{"flx4_move", false, {.label = "SHIFT + the other side's LOAD moves a playing track there",
    .help = "The track playing on the SHIFT side continues on a free deck of the other side without a break; the first deck is unloaded."}};
#else
const Setting move{"flx4_move", true, {.label = "SHIFT + the other side's LOAD moves a playing track there",
    .help = "The track playing on the SHIFT side continues on a free deck of the other side without a break; the first deck is unloaded."}};
#endif
const Setting device{"flx4_device", "DDJ-FLX4", {.label = "MIDI device", .help = "For another device that uses the same mapping.", .advanced = true}};
const Setting log{"flx4_log", false, {.label = "Log every MIDI message", .debug = true}};
const Setting meterlog{"flx4_meterlog", false, {.label = "Log the level meters", .debug = true}};
}  // namespace opt

namespace {

// A juce::String passed BY VALUE to a rekordbox function. Itanium (mac): the caller destroys it. MSVC (Windows): the
// callee does (verified in DeviceComponent's constructor: it destroys its parameter), so ours must not be destroyed again.
struct StrArg {
    explicit StrArg(const char* s) : p(new (buf) JStr(s)) {}
    ~StrArg() {
#ifndef _WIN32
        p->~JStr();
#endif
    }
    StrArg(const StrArg&) = delete;
    JStr* get() { return p; }
    alignas(JStr) char buf[sizeof(JStr)];
    JStr* p;
};

// juce::MidiMessage: its bytes inline (up to 8) or behind a pointer, then the timestamp and the size.
struct MidiMessage {
    union {
        uint8_t* data;
        uint8_t inl[8];
    };
    double timestamp;
    int size;
    uint8_t* bytes() { return size > 8 ? data : inl; }
};

// A side of the controller (0 left, 1 right).
struct Side {
    std::atomic<int> deck;               // 0-3
    std::atomic<bool> stems{false};      // pads are STEMS pads
    std::atomic<bool> shift{false};
    std::atomic<bool> switching{false};  // going to another deck on the main thread: its knobs and faders are held back until that is done
    std::atomic<int> padMode{0};         // the FLX4's pad mode (the high nibble of its pad notes)
    std::atomic<double> tempoMovedAt{0};   // when the tempo fader last moved while held back, or the side switched to a deck its fader is away from (the gauge)
    std::atomic<double> tempoCaughtAt{0};  // when it picked up while the gauge was up
    std::atomic<int> tempoCC{0};           // the tempo CC last moved: 0x00, or 0x05 with SHIFT
    std::atomic<int> phys[128];          // last physical value of each CC (MSB), -1 unknown (set on the MIDI thread)
    std::atomic<bool> engaged[128];      // that control has picked its deck up and passes through
    std::atomic<bool> dropLsb[128];      // the MSB was held back by pickup (or side just switched), so its LSB is dropped too
    // A held note's release goes where its press went, also after a deck switch (MIDI thread). [deck channel, pads,
    // shifted pads][note]: 0 not held, else 1 + the deck, + 4 if it was a STEMS pad.
    std::atomic<int8_t> held[3][128];
    // An input's loop buttons (MIDI thread): the press went to linein, so its release does too; the last < / > press.
    bool loopHeld[128] = {};
    uint8_t loopCallNote = 0;
    double loopCallAt = 0;
};

// The mixer controls of a channel, as rekordbox's on-screen mixer shows them.
enum Control { C_TRIM, C_HI, C_MID, C_LOW, C_FADER, C_CFX, C_COUNT };

}  // namespace

// The mapping's rows for the mod's own messages (tools/flx4_mapping.py).
enum : uint8_t {
    N_STEM = 0x30,        // + 0-3: ActivePart Vocal/Inst/Bass/Drums
    N_ISOLATOR = 0x34,    // PartIsolator on/off
    N_STEMS_MODE = 0x35,  // STEMS pad mode on/off
    N_FX_PART = 0x38,     // + 0-3: FXPartSelect Vocal/Inst/Bass/Drums
    N_DECK_SELECT = 0x72,
    N_FX_ASSIGN = 0x1C,   // + channel 0-3, on channel 5/6 (beat FX unit 1/2): FX<unit>Assign.CH<n> (toggles; unused)
    N_FX_CHANNEL = 0x10,  // + channel 0-3, on channel 5/6: the FLX4's own "beat FX unit on channel" (CH SELECT lever)
};
// The FLX4's messages (status nibble + note/CC).
enum : uint8_t {
    N_SHIFT = 0x3F,
    N_SHIFT_PLAY = 0x0E,
    N_TEMPO_RANGE = 0x60,  // SHIFT + BEAT SYNC
    N_SHIFT_IN = 0x4C,
    N_SHIFT_OUT = 0x4E,
    N_SHIFT_SMART_FADER = 0x09,  // channel 7
    N_LOOP_IN = 0x10,
    N_LOOP_OUT = 0x11,
    N_4BEAT = 0x4D,
    N_RELOOP = 0x50,             // SHIFT + 4 BEAT
    N_CALL_L = 0x51,             // CUE/LOOP CALL < and >; rekordbox's mapping has a second note for each, LoopHalf and LoopDouble
    N_CALL_R = 0x53,
    N_LOOP_HALF = 0x12,
    N_LOOP_DOUBLE = 0x13,
    N_LOAD = 0x46,               // channel 7, + side
    N_SHIFT_LOAD_L = 0x68,       // channel 7: SHIFT + LOAD left (rekordbox: Related tracks)
    N_SHIFT_LOAD_R = 0x7A,       // channel 7: SHIFT + LOAD right (rekordbox: Browse view)
    CC_CROSSFADER = 0x1F,        // channel 7 (+0x20: its fine part)
    CC_CFX = 0x17,               // channel 7, + side (decks 3/4: 0x19/0x1A)
};
static bool isPadModeButton(uint8_t n) {
    switch (n) {
        case 0x1B: case 0x1E: case 0x20: case 0x22: case 0x69: case 0x6B: case 0x6D: case 0x6F: return true;
    }
    return false;
}
static int padModeOf(uint8_t n) {  // pad mode button -> the high nibble its pads then send
    switch (n) {
        case 0x1B: return 0; case 0x1E: return 1; case 0x20: return 2; case 0x22: return 3;
        case 0x69: return 4; case 0x6B: return 5; case 0x6D: return 6; case 0x6F: return 7;
    }
    return -1;
}
static bool isMixerCC(uint8_t cc) {  // channel strip: gain, EQ, channel fader (MSB or LSB)
    uint8_t m = cc & 0x1F;
    return cc < 0x40 && (m == 0x04 || m == 0x07 || m == 0x0B || m == 0x0F || m == 0x13);
}
static bool isAbsoluteCC(uint8_t cc) { return isMixerCC(cc & 0x1F) || (cc & 0x1F) == 0x00 || (cc & 0x1F) == 0x05; }  // + tempo (0x05: with SHIFT)
static int controlOf(uint8_t msb) {  // a deck channel's CC (MSB) -> its Control, -1 if not on the mixer
    switch (msb) {
        case 0x04: return C_TRIM; case 0x07: return C_HI; case 0x0B: return C_MID; case 0x0F: return C_LOW; case 0x13: return C_FADER;
    }
    return -1;
}
static uint8_t isolatorCC(uint8_t cc) {  // EQ -> part isolator knob (MSB or LSB), 0 if not an EQ
    switch (cc & 0x1F) {
        case 0x07: return (cc & 0x20) | 0x08;
        case 0x0B: return (cc & 0x20) | 0x0C;
        case 0x0F: return (cc & 0x20) | 0x10;
    }
    return 0;
}

static const Offset O_devName{0x10, "__ZN6djplay10DeviceUnitC2EiN4juce6StringEb", "add x19", 0};  // DeviceObject: name (juce::String)
static const Offset O_outHelper{0x460, "__ZN6djplay10DeviceMidi23handleOutputMidiMessageERKN4juce11MidiMessageERKNS1_6StringEi", "ldr x20", 2};  // DeviceMidi: MidiOutputHelper*
static const Offset O_output{0x1d8, "__ZN6djplay16MidiOutputHelper3runEv", "ldr x20", 8};  // MidiOutputHelper: juce::MidiOutput*
// juce::MidiOutput: its identifier (juce::String), CoreMIDI's number for the controller itself: unlike rekordbox's name for it the same after
// the other of two was unplugged. (Optional: without it the one left over may come back on the other pair of decks.)
static const Offset O_outputId{0x1e0, "__ZN4juce10MidiOutputC2ERKNS_6StringES3_", "add x19", 1, ""};
static const Offset O_units{0x140, "__ZN6djplay13DeviceManager17connectMidiDeviceEN4juce6StringE", "add x20", 2};  // DeviceManager: std::map<std::string, DeviceUnit*>
static const Offset O_unitsLock{0x100, "__ZN6djplay13DeviceManager17connectMidiDeviceEN4juce6StringE", "add x20", 1};  // DeviceManager: its CriticalSection
static const Addr A_enter{"__ZNK4juce15CriticalSection5enterEv"};
static const Addr A_exit{"__ZNK4juce15CriticalSection4exitEv"};
static const char* kDeviceManagerGet = "__ZN4juce15SingletonHolderIN6djplay13DeviceManagerENS_15CriticalSectionELb1EE3getEv";
static const Addr A_deviceManagerGet{kDeviceManagerGet};
static const Addr A_deviceManager{"SingletonHolder<DeviceManager>", [] { return singleton("__ZN6djplay10DeviceUnitC2EiN4juce6StringEb", kDeviceManagerGet); }};
static const Addr A_midiInData{"__ZN6djplay10DeviceMidi10midiInDataERN4juce11MidiMessageE"};  // DeviceMidi::midiInData (main thread)
static const char* kPlayerLayoutGet = "__ZN4juce15SingletonHolderIN6djplay12PlayerLayoutENS_15CriticalSectionELb0EE3getEv";
static const Addr A_playerLayoutGet{kPlayerLayoutGet};
static const Addr A_playerLayout{"SingletonHolder<PlayerLayout>", [] { return singleton("__ZN13MainComponent12changeLayoutE10CommandIDs", kPlayerLayoutGet); }};
static const Addr A_getLayout{"__ZNK6djplay12PlayerLayout9getLayoutEv"};
static const Addr A_isDj4DeckLayout{"__ZN6djplay12PlayerLayout15isDj4DeckLayoutENS0_10LayoutModeE"};
static const Addr A_mainComponent{"__ZN13MainComponent11getInstanceEv"};
static const Addr A_browseResize{"__ZN13MainComponent12browseResizeEv"};  // fits the browser (a view of its own) to the layout
static const Offset O_layoutChanger{0xb88, "__ZN13MainComponent7performERKN4juce24ApplicationCommandTarget14InvocationInfoE", "ldr x19", 5};  // MainComponent: LayoutChanger*
static const Addr A_performThunk{"__ZThn656_N13MainComponent7performERKN4juce24ApplicationCommandTarget14InvocationInfoE"};  // its ApplicationCommandTarget's
static const Addr A_invokeDirectly{"__ZN4juce24ApplicationCommandTarget14invokeDirectlyEib"};
static const Addr A_changeLayout{"__ZN13LayoutChanger12changeLayoutE10CommandIDs"};  // as MainComponent::perform (the menus) does
enum { CMD_2DECK = 0xB044, CMD_4DECK = 0xB045 };  // layout commands (2 / 4 decks, horizontal)
static const Addr A_showMixerPanel{"__ZN13MainComponent14showMixerPanelEb"};  // rekordbox's on-screen mixer
static const Addr A_stemsEnabled{"__ZNK6djplay9SettingIF23isTrackSeparationEnableEv"};  // STEMS on (reads only its setting file)
// juce, for reading rekordbox's on-screen mixer
static const Addr A_numChildren{"__ZNK4juce9Component21getNumChildComponentsEv"};
static const Addr A_child{"__ZNK4juce9Component17getChildComponentEi"};
static const Addr A_screenBounds{"__ZNK4juce9Component15getScreenBoundsEv"};
static const Addr A_isShowing{"__ZNK4juce9Component9isShowingEv"};
static const Addr A_sliderValue{"__ZNK4juce6Slider8getValueEv"};
static const Addr A_sliderMin{"__ZNK4juce6Slider10getMinimumEv"};
static const Addr A_sliderMax{"__ZNK4juce6Slider10getMaximumEv"};
static const Addr A_sliderProportion{"__ZN4juce6Slider25valueToProportionOfLengthEd"};  // with the slider's skew (EQ: centre at 0 dB)
static const Addr A_labelText{"__ZNK4juce5Label7getTextEb"};
static const Addr A_setBounds{"__ZN4juce9Component9setBoundsEiiii"};
// The jog wheels: rekordbox's FLX4 support (MidiMapDDJFLX4's constructor) makes the jog processors of decks 1/2
// only; the mapping's jog rows find a deck's processor when the mapping loads, so decks 3/4 got none and ignored
// their jog wheels. The mod makes theirs as the constructor does its own, right after it (before the mapping loads).
static const char* kFlx4Ctor = "__ZN6djplay14MidiMapDDJFLX4C2EiN4juce6StringE";
static const Offset O_jogScratch{0x80200, "__ZN6djplay14MidiMapDDJFLX4C2EiN4juce6StringE", "mov", 8};   // MidiMap: JogProcessor* per deck (4), scratch / pitch bend
static const Offset O_jogSearch{0x80220, "__ZN6djplay14MidiMapDDJFLX4C2EiN4juce6StringE", "mov", 13};   // MidiMap: JogProcessor* per deck (4), search
static const Offset O_jogPerf{0xb8, "__ZN6djplay14MidiMapDDJFLX4C2EiN4juce6StringE", "ldr x8", 2};      // JogProcessor: IControllerPerformanceProcessor*
static const Addr A_timeStampProcessor{"__ZN12DjController31IControllerPerformanceProcessor24createTimeStampProcessorEiddi"};
static const Addr A_scanProcessor{"__ZN12DjController31IControllerPerformanceProcessor19createScanProcessorEiiii"};
static const Addr A_jogProcessor{"__ZN6djplay12JogProcessorC2EiN4juce6StringEPN12DjController31IControllerPerformanceProcessorE"};
static const char* kGetProperty = "__ZN6djplay15DeviceComponent18operateGetPropertyEiRN4juce6StringERKNS1_10IdentifierERNS_13DeviceVariantE";
static const Addr A_getProperty{kGetProperty};
#if defined(__x86_64__) && !defined(_WIN32)
// Intel Macs: the one operateGetProperty call there, the Identifier in rcx (`lea rcx, [rip + x]`; 7.2.19 and 7.2.20)
static const Addr A_vinylId{"Identifier \"Vinyl\"", [] { return leaBefore(callSite(kFlx4Ctor, kGetProperty, 0), 1); }};
#else
static const Addr A_vinylId{"Identifier \"Vinyl\"", [] { return adrpAddBefore(callSite(kFlx4Ctor, kGetProperty, 0), 3); }};
#endif
static const Addr A_deviceComponent{"__ZN6djplay15DeviceComponentC1EiN4juce6StringEb"};
static const Addr A_deviceComponentDtor{"__ZN6djplay15DeviceComponentD1Ev"};
static const Addr A_variantVtable{"__ZTVN6djplay13DeviceVariantE", 0x10};
static const Addr A_memoryBlock{"__ZN4juce11MemoryBlockC1Ev"};
static const Addr A_memoryBlockDtor{"__ZN4juce11MemoryBlockD1Ev"};
enum { kJogResolution = 720 };
// LOOP IN/OUT's LEDs and the jog's pause state reach the FLX4 through units its constructor makes for decks 1/2
// only (found by name; MidiMapDDJFLX4::operateOnChange): the mod adds those of decks 3/4 as the constructor does.
static const Addr A_deviceUnit{"__ZN6djplay10DeviceUnitC1EiN4juce6StringEb"};
static const Offset O_mapChildStart{0x48, "__ZN6djplay14MidiMapDDJFLX418operateValueChangeEiRN4juce6StringEh", "ldr x22", 0};  // MidiMap: its children's std::deque<DeviceObject*>'s start (0x20 in)
static const Offset O_mapLock{0x58, "__ZN6djplay14MidiMapDDJFLX418operateValueChangeEiRN4juce6StringEh", "add x0", 1};  // MidiMap: CriticalSection
static const Offset V_setParent{0x10, "__ZTVN6djplay10DeviceUnitE", "vt:__ZN6djplay12DeviceObject9setParentEPS0_", 0};  // DeviceObject::setParent's slot, from the object's vptr
#ifdef _LIBCPP_VERSION
static_assert(sizeof(std::deque<void*>) == 0x30, "libc++ deque: map (split buffer, 0x20), start, size");
#endif
// A deck's state to the controller as when it connects (all its LEDs; rekordbox sends them only on changes)
static const Addr A_getUiPlayer{"__ZN6browse14PlayerAccessor11getUiPlayerEN6djplay9ePlayerIDE"};
static const Addr A_initializeDevice{"__ZN6djplay8UiPlayer16initializeDeviceERN4juce6StringE"};  // pulses per turn, as the constructor sets for the FLX4
// A deck's tempo where the tempo fader would have it, for pickup: rekordbox sets tempo % = (value - 8192) * range / 8191
// from the fader's 14-bit value (UiPlayer::eventAbsoluteValueChanged, getCurrentHwTempoValue).
static const Addr A_getTempo{"__ZNK8djengine10DjEngineIF8getTempoENS_15EnPlayerChannelE"};  // tempo %, float
// (optional: in a rekordbox build whose table lacks it the gauge also shows on a synced deck, as before 0.9.1, and the mod stays on)
static const Addr A_isSync{"__ZNK8djengine10DjEngineIF6isSyncENS_15EnPlayerChannelE", intptr_t(0), ""};
static const Addr A_existMaster{"__ZNK8djengine10DjEngineIF11existMasterEv"};
static const Addr A_getMaster{"__ZNK8djengine10DjEngineIF9getMasterEv"};  // channel or -1
// UiPlayer::getTempoSelectStatus's field (inlined on Windows): the ± range %: 6, 10, 16, 50, 100
static const Offset O_tempoRange{0x51c, "__ZNK6djplay8UiPlayer20getTempoSelectStatusEv", "ldr x0", 0};
// The tempo fader position rekordbox remembers for a deck (the fader's 14-bit value - 8192, an atomic int), stored by
// UiPlayer::eventAbsoluteValueChanged.
static const Offset O_tempoFader{0x604, "__ZN6djplay8UiPlayer25eventAbsoluteValueChangedEPNS_12DeviceObjectEi", "add x19", 0};

// After UiPlayer::initializeDevice (switchDeck). To rekordbox the deck is then a track just loaded on a controller that
// has just connected, and a message later (UiPlayer::AsyncTempoUpdater) it sets a deck that isn't following BEAT SYNC
// to the tempo fader position it remembers for it: where the fader last moved that deck, or 0 %. A deck whose tempo
// had changed since (it followed the sync master for a while and is the master now; the screen) jumped to that old
// tempo the moment its side switched to it, and every synced deck with it. The remembered position is made the
// deck's tempo here, so that update sets what the deck already has.
static void keepTempo(void* player, int deck) {
    void* e = engine();
    int range = *(const int*)((const char*)player + O_tempoRange);
    if (!e || range <= 0 || !deckLoaded(deck)) return;
    float tempo = at<float (*)(void*, int)>(A_getTempo)(e, deck);
    // (rekordbox's own scale: % = value * range / 8191 above the middle, / 8192 below)
    int value = (int)std::lround(tempo * (tempo > 0 ? 8191.0 : 8192.0) / range);
    auto& remembered = *(std::atomic<int>*)((char*)player + O_tempoFader);
    int was = remembered.exchange(value);
    if (abs(was - value) > 8)  // (more than 0.1 % of the range: it would have been heard)
        logf("flx4: deck %d keeps its tempo (%+.2f %%): rekordbox remembered its tempo fader at %+.2f %% and would have set that",
             deck + 1, tempo, was * (double)range / (was > 0 ? 8191.0 : 8192.0));
}

// rekordbox's channel level meters (peak, dB; what its level meter on the controller shows)
static const char* kEngineGet = "__ZN4juce15SingletonHolderIN8djengine10DjEngineIFENS_15CriticalSectionELb0EE3getEv";
static const Addr A_engineGet{kEngineGet};
#if defined(__x86_64__) && !defined(_WIN32)
static const Addr A_engine{"__ZN8djengine10DjEngineIF15singletonHolderE"};  // Intel Macs: the holder's own symbol
#else
static const Addr A_engine{"SingletonHolder<DjEngineIF>", [] { return adrpAdd("__ZN22ChannelLevelDeviceUnit13timerCallbackEi", 0); }};  // (via x21)
#endif
static const Addr A_djSystem{"__ZNK8djengine10DjEngineIF11getDjSystemEv"};
static const Addr A_mixerState{"__ZNK8DjSystem13getMixerStateEi"};
static const Addr A_channelLevel{"__ZThn392_NK11DjMixerUnit25getChannelLevelMeterValueEib"};  // on its IDjMixerState: (channel 0-3, left)
// rekordbox's CFX settings, each channel's knob (CFXPanel keeps them; also when its panel isn't shown)
static const Offset O_cfxBehavior{0x168, "__ZN9effectGui8CFXPanelC2EP8DjSystemPNS_14RbxEffectPanelE", "str x19", 1};  // CFXPanel: RbxCfxControlBehavior*
static const Addr A_cfxKnobValue{"__ZNK9effectGui21RbxCfxControlBehavior15getCfxKnobValueEi"};  // (channel 0-3) -> 0-1, centre 0.5

static volatile bool g_on = true;
static volatile bool g_log = false;
static std::atomic<bool> g_mixerFollows{true};
static std::atomic<bool> g_duoOn{false};  // cached provided("flx4duo.pairs") so the MIDI thread never locks core's service map
static volatile bool g_stemsOn = true;  // rekordbox's STEMS (Preferences > Extensions) is on (tick)
// The controllers: their djplay::DeviceMidi and juce::MidiOutput (found in tick). The second is only there with flx4duo;
// a single one is always the first, so g_dev is null only when none is connected.
static std::atomic<void*> g_devs[2]{};
static std::atomic<void*> g_outputs[2]{};
static std::atomic<void*>& g_dev = g_devs[0];
static std::string g_devName[2];        // rekordbox's names for them (main thread)
static Side g_side[4];                  // 0/1 the first controller's left and right, 2/3 the second's
static flx4duo::Crossfader g_crossfader;
static flx4duo::FxEcho g_fxEcho[2];
static bool duo() { return g_devs[1].load(std::memory_order_acquire) != nullptr; }
static int sides() { return duo() ? 4 : 2; }                      // how many are in use
static void* devOf(int side) { return g_devs[side >> 1].load(std::memory_order_acquire); }
static int unitOf(void* dev) {
    if (!dev) return -1;
    if (dev == g_devs[0].load(std::memory_order_acquire)) return 0;
    if (dev == g_devs[1].load(std::memory_order_acquire)) return 1;
    return -1;
}
static int sideOfDeck(int deck) {  // the side that controls it, else the one that would
    for (int side = 0; side < sides(); side++) if (g_side[side].deck == deck) return side;
    return deck & 1;
}
static std::atomic<bool> g_deckStems[4];  // each deck's pads are STEMS pads (a side takes its deck's on a switch)
// Each mixer channel's PART ISOLATOR is on: the EQ knobs of the strip on that channel control the stems. Per channel,
// as rekordbox's mapping row and its on-screen mixer strips have it; kept as rekordbox last sent its LED (also when
// changed on screen), so a strip that switches channel takes that channel's.
static std::atomic<bool> g_isolator[4];
static std::mutex g_ledLock;
static std::map<uint16_t, uint8_t> g_led;          // rekordbox's last output per (status, data1), all decks
static std::mutex g_lastLock;  // (two controllers: two MIDI threads)
static std::map<uint16_t, uint8_t> g_lastValue;    // last value sent to rekordbox per (status, CC MSB), for pickup
static std::atomic<uint8_t> g_padModeButton[4] = {0x1B, 0x1B, 0x1B, 0x1B};  // each deck's last pad mode button (HOT CUE)
static std::atomic<int> g_meters[4];
static std::atomic<int> g_meterResend[4];  // a side switched deck: its meter once, also for decks 1/2 (rekordbox sends on change)
static std::atomic<double> g_meterLogUntil;  // development: meter messages logged until then (shortly after a switch)
static double nowSeconds() { return rbm::now(); }
static std::atomic<int> g_rbMeter[4] = {-1, -1, -1, -1};  // rekordbox's last level meter value per channel              // level meter messages per channel since last logged
static std::atomic<int> g_onScreen[4][C_COUNT];    // each channel's mixer controls on screen, 0-127; -1 unknown (tick)
// The tempo fader (CC 0x00; 0x05 with SHIFT). With BEAT SYNC a deck's tempo moves without its fader (it follows the
// master; a new master keeps its own), so pickup compares the fader with the deck's real tempo, not with the value
// last sent: else a fader left far from it set the deck there at the first touch, and on a sync master every synced
// deck went along (190 BPM).
static bool isTempoCC(uint8_t msb) { return msb == 0x00 || msb == 0x05; }
static std::atomic<bool> g_tempoFollows[4];                 // BEAT SYNC on and not the master: its tempo fader does nothing (tick)
static std::atomic<bool> g_tempoBeyond[4];                  // that tempo is outside the fader's range: no position picks it up (tick)
static std::atomic<int> g_tempoAt[4] = {-1, -1, -1, -1};    // each deck's tempo as a fader MSB, -1 unknown (tick)
static std::atomic<int> g_tempoSent[4] = {-1, -1, -1, -1};  // the last tempo MSB passed to each deck
static std::atomic<double> g_tempoSentAt[4];
static std::atomic<float> g_tempoPct[4];   // each deck's tempo % and its fader's ± range %, 0 unknown (tick): for the toast
static std::atomic<int> g_tempoRange[4];
static std::atomic<int> g_tempoLastSent[4][2] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};  // the last tempo MSB sent per deck and CC (0x00, 0x05), -1 none: g_lastValue's, for the gauge (main thread)
static const double kTempoHold = 2.5;    // the tempo gauge stays this long after the fader's last held-back move
static const double kTempoCaught = 0.9;  // and this long, in blue, after the fader picked up
static double tempoPct(int msb, int range) {  // a tempo fader MSB as rekordbox's tempo %
    int v = msb * 128 - 8192;
    return v * (double)range / (v > 0 ? 8191.0 : 8192.0);
}

static const char* deviceName(void* dev) { return *(const char**)((char*)dev + O_devName); }

static void logMessage(const char* what, const uint8_t* b, int n, const char* extra = "") {
    if (!g_log) return;
    char hex[64] = "";
    for (int i = 0; i < n && i < 16; i++) snprintf(hex + 3 * i, 4, "%02X ", b[i]);
    logf("flx4: %s %s%s", what, hex, extra);
}

static MidiMessage message(uint8_t a, uint8_t b, uint8_t c, double timestamp = 0) {
    MidiMessage m{};
    m.inl[0] = a, m.inl[1] = b, m.inl[2] = c;
    m.timestamp = timestamp;
    m.size = 3;
    return m;
}

// rekordbox frees the controller's device and its MIDI output when it is unplugged, and tick notices up to 0.1 s later:
// a level meter sent in between crashed rekordbox (12-04, the FLX4 unplugged after a set, its sides on decks 3/4).
// rekordbox takes the device off its list and frees it inside one hold of the list's lock
// (DeviceManager::disconnectMidiDevice), so with that lock held a device on the list is alive. Only tried, not waited
// for: rekordbox waits for its MIDI threads inside it, and one of those may be what is sending here.
static char* volatile g_deviceManager;  // djplay::DeviceManager (a singleton, found in tick)
#ifdef _WIN32
extern "C" __declspec(dllimport) int __stdcall TryEnterCriticalSection(struct _RTL_CRITICAL_SECTION*);
static bool tryUnitsLock(char* dm) { return TryEnterCriticalSection((struct _RTL_CRITICAL_SECTION*)(dm + O_unitsLock)); }
#else
static bool tryUnitsLock(char* dm) { return pthread_mutex_trylock((pthread_mutex_t*)(dm + O_unitsLock)) == 0; }  // (as juce's tryEnter)
#endif
namespace {
struct DeviceHold {  // a controller's device, alive while this is
    char* dm = g_deviceManager;
    void* dev = nullptr;
    DeviceHold(void* want, int triesMs) {
        if (!dm || !want) { dm = nullptr; return; }
        for (int i = 0; !tryUnitsLock(dm); i++) {
            if (i >= triesMs * 5) { dm = nullptr; return; }
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        for (auto& [name, unit] : *(std::map<std::string, void*>*)(dm + O_units))
            if (unit == want) dev = unit;
    }
    ~DeviceHold() { if (dm) at<void (*)(void*)>(A_exit)(dm + O_unitsLock); }
    DeviceHold(const DeviceHold&) = delete;
};
}  // namespace

// ---- to rekordbox ---------------------------------------------------------------------------

using MidiInFn = bool (*)(void*, MidiMessage&);

// A message as if from the controller (MIDI thread): handled there if rekordbox handles it on that thread, else on the main thread.
static void inject(void* dev, uint8_t a, uint8_t b, uint8_t c) {
    MidiMessage m = message(a, b, c);
    // (from the main thread, where rekordbox also frees an unplugged controller, dev may be gone since tick last looked;
    // on the MIDI thread the message being handled keeps it)
    if (plat::isMainThread() && DeviceHold(dev, 20).dev != dev) return;
    logMessage("in+", m.inl, 3);
    if (RBM_ORIG(midi_in, MidiInFn)(dev, m)) return;
    plat::onMain([=] {
        MidiMessage copy = m;
        bool alive = [&] { return DeviceHold(dev, 3).dev == dev; }();  // (unplugged since?)
        if (unitOf(dev) >= 0 && alive) at<void (*)(void*, MidiMessage&)>(A_midiInData)(dev, copy);
    });
}
static void press(void* dev, int ch, uint8_t note) {
    inject(dev, 0x90 | ch, note, 0x7F);
    inject(dev, 0x90 | ch, note, 0x00);
}

// ---- to the controller ----------------------------------------------------------------------

using SendFn = void (*)(void*, const MidiMessage&);  // juce::MidiOutput::sendMessageNow

// Straight to a side's controller, not routed (any thread). The channel is the controller's own (left 1, right 2, ...).
static void sendOut(int side, uint8_t a, uint8_t b, uint8_t c) {
    const int unit = side >> 1;
    DeviceHold hold(g_devs[unit].load(std::memory_order_acquire), (a & 0xF0) == 0xB0 ? 0 : 3);  // (a level meter isn't worth waiting for: the next comes in 30 ms)
    void* helper = hold.dev ? *(void**)((char*)hold.dev + O_outHelper) : nullptr;
    void* out = helper ? *(void**)((char*)helper + O_output) : nullptr;
    if (!out || out != g_outputs[unit].load(std::memory_order_acquire)) return;
    MidiMessage m = message(a, b, c);
    if (!((a & 0xF0) == 0xB0 && b == 0x02)) logMessage("out+", m.inl, 3);  // (not the level meters)
    else if (g_log && nowSeconds() < g_meterLogUntil) logf("flx4: meter mod %02X %02X", a, c);
#ifdef _WIN32
    RBM_ORIG(midi_send2, SendFn)(out, m);  // (MidiOutput::sendMessageNow; send1's site is another call to it)
#else
    RBM_ORIG(midi_send1, SendFn)(out, m);
#endif
}

// A mixer channel's level (0-3), in dB (peak, held and falling as rekordbox's meters); -inf if silent or unknown.
static float channelDb(int ch) {
    void* engine = at<void* (*)(uintptr_t)>(A_engineGet)(A_engine + g_slide);
    void* sys = engine ? at<void* (*)(void*)>(A_djSystem)(engine) : nullptr;
    void* mixer = sys ? at<void* (*)(void*, int)>(A_mixerState)(sys, 0) : nullptr;
    if (!mixer) return -INFINITY;
    // (no thisDelta: getMixerState already returns the IDjMixerState subobject this function takes, on Windows too)
    float l = at<float (*)(void*, int, bool)>(A_channelLevel)(mixer, ch, true), r = at<float (*)(void*, int, bool)>(A_channelLevel)(mixer, ch, false);
    return std::max(l, r);
}

static uint8_t ledValue(uint16_t key, int def = 0) {
    std::lock_guard<std::mutex> l(g_ledLock);
    auto it = g_led.find(key);
    return it == g_led.end() ? def : it->second;
}

// Where rekordbox's output for (status, data1) goes on the controller now: false if nowhere (another deck's, or a
// STEMS pad's while that side shows stems); else its status and data1 there.
static int mixerDeck(int side);
static bool route(int unit, uint8_t& st, uint8_t& n) {
    int kind = st & 0xF0, ch = st & 0x0F;
    if (st == 0x9F && n <= 7) {  // decks' loaded (0-3) and loop-active (4-7) indicators
        int base = n & ~3, deck = n & 3, side = 2 * unit + (deck & 1);
        if (g_side[side].deck != deck) return false;
        n = (uint8_t)(base | (side & 1));
        return true;
    }
    if ((kind == 0x90 || kind == 0xB0) && ch <= 3) {  // a deck's controls
        int side = 2 * unit + (ch & 1);
        Side& s = g_side[side];
        // headphone CUE: the strip's channel's (flx4_mixer=fixed). The level meter is always the side's deck's: it
        // shows what the deck selected there plays (the user's choice, 11-18).
        bool mixer = kind == 0x90 && (n == 0x54 || n == 0x68);
        if ((mixer ? mixerDeck(side) : (int)s.deck) != ch) return false;
        if (kind == 0x90 && n >= N_STEM && n <= N_FX_PART + 3) {
            int pad = n < N_ISOLATOR ? n - N_STEM : n >= N_FX_PART ? 4 + n - N_FX_PART : -1;
            if (pad < 0 || !s.stems) return false;
            st = 0x97 + 2 * (side & 1);
            n = (uint8_t)(s.padMode << 4 | pad);
            return true;
        }
        st = kind | (side & 1);
        return true;
    }
    if (kind == 0x90 && (ch == 4 || ch == 5) && n >= N_FX_CHANNEL && n < N_FX_CHANNEL + 4) {  // beat FX unit on channel
        int deck = n - N_FX_CHANNEL, side = 2 * unit + (deck & 1);
        if (duo() && ch - 4 != unit) return false;  // (each of two FLX4s has its own FX unit)
        if (mixerDeck(side) != deck) return false;
        n = (uint8_t)(N_FX_CHANNEL + (side & 1));
        return true;
    }
    if (kind == 0x90 && ch >= 7 && ch <= 14) {  // pads (decks 1-4, unshifted and shifted)
        int deck = (ch - 7) >> 1, shifted = (ch - 7) & 1, side = 2 * unit + (deck & 1);
        if (g_side[side].deck != deck || g_side[side].stems) return false;
        st = kind | (7 + 2 * (side & 1) + shifted);
        return true;
    }
    return true;
}

// Repaints the controller's LEDs for a side from what rekordbox last sent (after the side switched deck or pad mode):
// each LED the side's new deck has an output for gets it, the rest of that side's go dark.
static void repaint(int side) {
    const int p = side & 1;  // the side on its controller
    // the pads go to the deck's pad mode button (sent below), so the STEMS pads are sent as that mode's notes
    if (int m = padModeOf(g_padModeButton[g_side[side].deck]); m >= 0) g_side[side].padMode = m;
    std::map<uint16_t, uint8_t> leds;
    {
        std::lock_guard<std::mutex> l(g_ledLock);
        leds = g_led;
    }
    std::map<uint16_t, uint8_t> shown;  // controller LED -> value
    for (auto& [key, v] : leds) {
        uint8_t st = key >> 8, n = key & 0xFF;
        int ch = st & 0x0F, kind = st & 0xF0;
        bool deckLed = (st == 0x9F && n <= 7 && (n & 1) == p) ||
                       ((kind == 0x90 || kind == 0xB0) && ch <= 3 && (ch & 1) == p) ||
                       (kind == 0x90 && ch >= 7 && ch <= 14 && (((ch - 7) >> 1) & 1) == p);
        if (!deckLed || kind == 0xB0) continue;  // (level meters are refreshed constantly anyway)
        uint8_t rst = st, rn = n;
        bool visible = route(side >> 1, rst, rn);
        // the physical LED of this output if its deck were shown
        uint8_t pst = st, pn = n;
        if (st == 0x9F) pn = (uint8_t)((n & ~3) | (n & 1));
        else if (ch <= 3) pst = kind | (ch & 1);
        else pst = kind | (7 + 2 * p + ((ch - 7) & 1));
        uint16_t phys = pst << 8 | pn;
        bool stemRow = kind == 0x90 && ch <= 3 && n >= N_STEM && n <= N_FX_PART + 3;  // the mapping's own rows: no LEDs there
        if (visible) shown[rst << 8 | rn] = v;
        else if (!stemRow && !shown.count(phys)) shown[phys] = 0;
    }
    if (g_side[side].stems) {  // the STEMS pads: stems lit while playing (unknown: playing), FX parts as rekordbox says
        int d = g_side[side].deck, mode = g_side[side].padMode;
        for (int pad = 0; pad < 8; pad++) {
            uint16_t key = (0x90 | d) << 8 | (pad < 4 ? N_STEM + pad : N_FX_PART + pad - 4);
            shown[(0x97 + 2 * p) << 8 | (mode << 4 | pad)] = ledValue(key, pad < 4 ? 0x7F : 0);
        }
    } else {  // the pads of the controller's pad mode: dark where rekordbox never said otherwise (else a STEMS pad's
              // light stayed on after leaving STEMS: g_led only has what rekordbox ever sent)
        int mode = g_side[side].padMode;
        for (int pad = 0; pad < 8; pad++) shown.emplace((0x97 + 2 * p) << 8 | (mode << 4 | pad), 0);
    }
    // A pad mode button's note at 7F switches the controller's pads to that mode, so of the pad mode buttons only the
    // deck's own is sent (lit): replaying every button rekordbox ever lit left the controller in the last one sent (a
    // STEMS side went to PAD FX, its pads dark). rekordbox lights them for decks 1/2 only (MidiMapDDJFLX4), so for
    // decks 3/4 this is also what keeps the button lit at all.
    for (auto it = shown.begin(); it != shown.end();)
        it = (it->first >> 8) == (0x90 | p) && isPadModeButton(it->first & 0xFF) ? shown.erase(it) : std::next(it);
    shown[(0x90 | p) << 8 | g_padModeButton[g_side[side].deck]] = 0x7F;  // (before the pads: the map sends in order)
    if (g_log) {  // what rekordbox last sent for the side's two decks, and what the controller gets
        std::string known, sent;
        char one[16];
        for (auto& [key, v] : leds)
            if ((key >> 8) == (0x90 | p) || (key >> 8) == (0x92 | p)) snprintf(one, sizeof one, " %04X=%02X", key, v), known += one;
        for (auto& [key, v] : shown)
            if ((key >> 8) < 0x97) snprintf(one, sizeof one, " %04X=%02X", key, v), sent += one;
        logf("flx4: repaint %s side: known%s", p ? "right" : "left", known.c_str());
        logf("flx4: repaint %s side: sent%s", p ? "right" : "left", sent.c_str());
    }
    for (auto& [key, v] : shown) sendOut(side, key >> 8, key & 0xFF, v);
}

// ---- on screen ------------------------------------------------------------------------------

static const char* sideName(int side) { return side & 1 ? "right" : "left"; }

static std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
static std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}

// ---- rekordbox's on-screen mixer --------------------------------------------------------------
// With four decks the FLX4's two mixer strips each control one of two channels. rekordbox's on-screen mixer shows
// every channel's settings; the mod outlines the channels the strips control there, and marks each control that
// hasn't picked its channel up yet (pickup) where the FLX4's knob or fader is.

namespace {
using JRect = flx4ui::Rect;  // juce::Rectangle<int>
// The on-screen mixer (juce screen coordinates), as last read (main thread).
struct MixerView {
    bool shown = false;
    JRect column[4] = {};            // a channel's strip and fader
    JRect control[4][C_COUNT] = {};  // zero if not found
    JRect cfxLabel[4] = {};          // under the CFX knob the mod draws
    JRect deck[4] = {};              // the decks on screen (four-deck layout)
    void* numberLabel[4] = {};       // the juce::Label that writes it (a child of the player panel)
    int value[4][C_COUNT];           // 0-127, -1 unknown
};
static_assert(C_FADER == flx4ui::kFader && C_COUNT == flx4ui::kControls, "flx4_overlay.h's control indices");
}  // namespace

#ifdef _WIN32
// MSVC RTTI: vptr[-1] is the complete object locator; its type descriptor (an image-relative offset) names the class
// ".?AVSlider@juce@@". The classes below are named by their Itanium names (as on the mac): translated, a nested name
// N4juce6SliderE is "Slider@juce@@" and must match whole, a plain 12CustomSlider matches "CustomSlider@...".
static const char* className(void* c) {
    const char* col = *(const char**)((*(void***)c) - 1);
    const char* base = col - *(const uint32_t*)(col + 20);  // pSelf: the locator's own offset
    return base + *(const uint32_t*)(col + 12) + 16;        // pTypeDescriptor: after its vptr and spare pointer
}
static bool isA(void* c, const char* mangled) {
    char want[96];
    std::vector<std::string> names;
    const char* p = mangled + (*mangled == 'N');
    while (*p >= '0' && *p <= '9') {
        int n = atoi(p);
        while (*p >= '0' && *p <= '9') p++;
        names.emplace_back(p, n);
        p += n;
    }
    std::string w;
    for (size_t i = names.size(); i-- > 0;) w += names[i] + "@";
    if (*mangled == 'N') w += "@";
    snprintf(want, sizeof want, "%s", w.c_str());
    const char* name = className(c);  // ".?AV" + the class
    if (strncmp(name, ".?A", 3) || !name[3]) return false;
    return *mangled == 'N' ? strcmp(name + 4, want) == 0 : strncmp(name + 4, want, strlen(want)) == 0;
}
#else
static const char* className(void* c) { return *(const char**)((char*)(*(void***)c)[-1] + 8); }  // RTTI, mangled
static bool isA(void* c, const char* mangled) { return strstr(className(c), mangled) != nullptr; }
#endif
static int numChildren(void* c) { return at<int (*)(void*)>(A_numChildren)(c); }
static void* child(void* c, int i) { return at<void* (*)(void*, int)>(A_child)(c, i); }
static bool showing(void* c) { return at<bool (*)(void*)>(A_isShowing)(c); }
static bool isSlider(void* c) { return isA(c, "12CustomSlider") || isA(c, "N4juce6SliderE") || isA(c, "14CenterThruKnob"); }

// (looked up several times every tick: core keeps the way to each, a whole-tree walk took 0.4 ms apiece)
static void* findComponent(void* main, const char* mangled) {
    static std::map<std::string, ComponentPath> paths;
    return rbm::findComponent(main, paths[mangled], [mangled](void* c) { return isA(c, mangled); });
}
static void showingSliders(void* c, std::vector<void*>& out, int depth = 0) {
    if (!showing(c)) return;
    if (isSlider(c)) return out.push_back(c);
    if (depth < 8)
        for (int i = 0, n = numChildren(c); i < n; i++) showingSliders(child(c, i), out, depth + 1);
}
static JRect screenBounds(void* c) {
#ifdef _WIN32
    JRect r{};  // (16 bytes: MSVC returns it through a hidden pointer after `this`)
    at<void* (*)(void*, JRect*)>(A_screenBounds)(c, &r);
    return r;
#else
    return at<JRect (*)(void*)>(A_screenBounds)(c);
#endif
}
static JRect unionOf(JRect a, JRect b) {  // (an empty one is ignored)
    if (a.w <= 0 || a.h <= 0) return b;
    if (b.w <= 0 || b.h <= 0) return a;
    int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.w, b.x + b.w) - x, std::max(a.y + a.h, b.y + b.h) - y};
}
static void setBounds(void* c, int x, int y, int w, int h) { at<void (*)(void*, int, int, int, int)>(A_setBounds)(c, x, y, w, h); }

// A channel strip of rekordbox's on-screen mixer laid out as the FLX4's: a TRIM knob 3/4 of an EQ knob (as on the controller)
// and the EQ knobs closer together, which leaves room under LOW for the CFX knob the mod draws (rekordbox's strip
// has none). rekordbox lays a strip out again when it resizes it; then the next tick does this again.
// The knobs shrink with the strip (a smaller window, four decks); in a strip too short even for the smallest, rekordbox's
// layout stays and there's no CFX knob (it was drawn over LOW and CUE).
enum { H_LABEL = 10, H_CUE = 20 };  // a label under a knob; rekordbox's CUE button at the strip's bottom
struct StripLayout {
    int trim = 0, eq = 0, step = 0, yEq = 0, yCfx = 0;  // knob sizes, EQ knob spacing, offsets from the strip's top
    bool ok = false;
};
static StripLayout stripLayout(JRect sr) {
    StripLayout l;
    if (sr.w < 30) return l;
    for (int eq = 20; eq >= 14; eq--) {
        l.eq = eq, l.trim = std::max(10, eq * 3 / 4), l.step = eq + 11, l.yEq = l.trim + 12, l.yCfx = l.yEq + 3 * l.step + 2;
        if (l.yCfx + eq + H_LABEL + H_CUE <= sr.h) return l.ok = true, l;
    }
    return StripLayout{};
}
static void compactStrip(void* strip) {
    JRect sr = screenBounds(strip);
    StripLayout L = stripLayout(sr);
    if (!L.ok) return;  // not the strip this is made for, or too short
    std::vector<void*> kids;
    for (int i = 0, n = numChildren(strip); i < n; i++) kids.push_back(child(strip, i));
    for (void* c : kids) {  // done already (and not laid out again since)?
        JRect r = screenBounds(c);
        if (isSlider(c) && r.y - sr.y < 10 && r.h == L.trim) return;
    }
    for (void* c : kids) {
        JRect r = screenBounds(c);
        int x = r.x - sr.x, y = r.y - sr.y;
        if (isSlider(c) && y < 10) setBounds(c, (sr.w - L.trim) / 2, 0, L.trim, L.trim);  // TRIM
        else if (isA(c, "16CustomTextButton") && y >= 10 && y < 35) setBounds(c, x, L.trim, r.w, r.h);  // its label
        else if (isA(c, "13EqControlComp") || isA(c, "18PartIsoControlComp")) {
            setBounds(c, x, L.yEq, r.w, 3 * L.step);
            JRect cr = screenBounds(c);
            std::vector<std::pair<int, void*>> knobs, labels;
            for (int i = 0, n = numChildren(c); i < n; i++) {
                void* k = child(c, i);
                (isSlider(k) ? knobs : labels).push_back({screenBounds(k).y, k});
            }
            std::sort(knobs.begin(), knobs.end()), std::sort(labels.begin(), labels.end());
            for (size_t i = 0; i < knobs.size(); i++) setBounds(knobs[i].second, (cr.w - L.eq) / 2, (int)i * L.step, L.eq, L.eq);
            for (size_t i = 0; i < labels.size(); i++) {
                JRect lr = screenBounds(labels[i].second);
                setBounds(labels[i].second, lr.x - cr.x, (int)i * L.step + L.eq, lr.w, lr.h);
            }
        }
    }
}

// Where the knob or fader is turned, 0-127 (as the FLX4's would be): its proportion, not its value, which for the
// EQs is in dB and not centred (0 dB, the knobs' centre, is well past halfway between their minimum and maximum).
static int sliderValue(void* s) {
    double lo = at<double (*)(void*)>(A_sliderMin)(s), hi = at<double (*)(void*)>(A_sliderMax)(s);
    if (!(hi > lo)) return -1;
    double p = at<double (*)(void*, double)>(A_sliderProportion)(s, at<double (*)(void*)>(A_sliderValue)(s));
    return (int)lround(std::clamp(p, 0.0, 1.0) * 127);
}

// The decks on screen in the four-deck layout (rekordbox lays them out 1 2 / 3 4): each one's track info and what's
// under it in its column (jog, pads, cue list), down to the next deck's track info.
static void readDecks(void* main, MixerView& v) {
    void* panel = findComponent(main, "N6djplay15PlayerComponent12PlayerPanelLE");
    if (!panel) return;
    std::vector<JRect> info, parts;
    std::vector<void*> labels;
    for (int i = 0, n = numChildren(panel); i < n; i++) {
        void* c = child(panel, i);
        if (!showing(c)) continue;
        if (isA(c, "N4juce5LabelE")) labels.push_back(c);
        if (isA(c, "N6djplay13TrackInfoViewE")) info.push_back(screenBounds(c));
        else if (!isA(c, "17MixerControlPanel") && !isA(c, "N6djplay14PlayerWaveViewE") && !isA(c, "N6djplay12WaveViewAreaE"))
            parts.push_back(screenBounds(c));
    }
    if (info.size() != 4) return;
    std::sort(info.begin(), info.end(), [](const JRect& a, const JRect& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
    for (int d = 0; d < 4; d++) {
        JRect t = info[d], r = t;
        for (void* l : labels) {  // the deck number: a small label over the track info's top left
            JRect lr = screenBounds(l);
            if (lr.x >= t.x && lr.x < t.x + 20 && lr.y >= t.y && lr.y < t.y + 20 && lr.w <= 30) v.numberLabel[d] = l;
        }
        int below = INT_MAX;
        for (const JRect& o : info)
            if (o.y > t.y && abs(o.x - t.x) < 20) below = std::min(below, o.y);
        for (const JRect& k : parts) {
            int cx = k.x + k.w / 2, cy = k.y + k.h / 2;
            if (k.w > 0 && k.h > 0 && cx > t.x && cx < t.x + t.w && cy > t.y && cy < below) r = unionOf(r, k);
        }
        v.deck[d] = r;
    }
    static JRect logged[4];
    if (memcmp(logged, v.deck, sizeof logged)) {
        memcpy(logged, v.deck, sizeof logged);
        logf("flx4: decks on screen: 1 %d,%d %dx%d · 2 %d,%d %dx%d · 3 %d,%d %dx%d · 4 %d,%d %dx%d", v.deck[0].x, v.deck[0].y, v.deck[0].w, v.deck[0].h,
             v.deck[1].x, v.deck[1].y, v.deck[1].w, v.deck[1].h, v.deck[2].x, v.deck[2].y, v.deck[2].w, v.deck[2].h, v.deck[3].x, v.deck[3].y, v.deck[3].w, v.deck[3].h);
    }
}

static MixerView readMixer() {
    MixerView v;
    for (auto& d : v.value) for (int& x : d) x = -1;
    void* main = at<void* (*)()>(A_mainComponent)();
    void* panel = main ? findComponent(main, "17MixerControlPanel") : nullptr;
    if (!panel || !showing(panel)) return v;
    v.shown = true;
    std::vector<void*> strips, sliders;  // the channels' strips, in deck order
    for (int i = 0, n = numChildren(panel); i < n; i++)
        if (isA(child(panel, i), "16MixerControlComp")) strips.push_back(child(panel, i));
    showingSliders(panel, sliders);
    for (int d = 0; d < 4 && d < (int)strips.size(); d++) {
        if (!showing(strips[d])) continue;
        compactStrip(strips[d]);
        JRect strip = screenBounds(strips[d]);
        v.column[d] = strip;
        // the sliders in its column, top to bottom: TRIM, HI, MID, LOW (or the part isolator's), then the fader
        std::vector<std::pair<JRect, void*>> mine;
        for (void* s : sliders) {
            JRect r = screenBounds(s);
            double mid = r.x + r.w / 2.0;
            if (mid > strip.x && mid < strip.x + strip.w) mine.push_back({r, s});
        }
        std::sort(mine.begin(), mine.end(), [](auto& a, auto& b) { return a.first.y < b.first.y; });
        int knob = C_TRIM;
        for (auto& [r, s] : mine) {
            int c = r.h > r.w * 1.5 ? C_FADER : abs(r.w - r.h) < 6 && knob <= C_LOW ? knob++ : -1;
            if (c < 0 || v.value[d][c] >= 0) continue;
            v.control[d][c] = r;
            v.value[d][c] = sliderValue(s);
            v.column[d] = unionOf(v.column[d], r);
        }
    }
    readDecks(main, v);
    // The CFX knobs (the FLX4's filter, under its LOW knob): drawn by the mod where compactStrip made room.
    void* cfx = findComponent(main, "N9effectGui8CFXPanelE");
    void* behavior = cfx ? *(void**)((char*)cfx + O_cfxBehavior) : nullptr;
    for (int d = 0; d < 4 && behavior && d < (int)strips.size(); d++) {
        if (!showing(strips[d]) || v.control[d][C_LOW].w <= 0) continue;
        JRect sr = screenBounds(strips[d]);
        StripLayout L = stripLayout(sr);
        if (L.ok) {  // (else no room: no knob drawn, the FLX4's CFX still picks up by the value)
            v.control[d][C_CFX] = {sr.x + (sr.w - L.eq) / 2, sr.y + L.yCfx, L.eq, L.eq};
            v.cfxLabel[d] = {sr.x, sr.y + L.yCfx + L.eq, sr.w, H_LABEL};
        }
        double f = at<float (*)(void*, int)>(A_cfxKnobValue)(behavior, d);
        v.value[d][C_CFX] = (int)lround(std::clamp(f, 0.0, 1.0) * 127);
    }
    return v;
}

static int mixerDeck(int side) { return g_mixerFollows ? (int)g_side[side].deck : side; }  // the channel a strip controls
static bool isolatorOn(int side) { return g_isolator[mixerDeck(side)]; }  // a strip's EQ knobs control the stems
static uint8_t physicalCC(int side, int control) {  // the FLX4's CC (MSB) for a strip's control
    static const uint8_t cc[C_COUNT] = {0x04, 0x07, 0x0B, 0x0F, 0x13, CC_CFX};
    return control == C_CFX ? CC_CFX + (side & 1) : cc[control];
}


static int g_prevShown[4][C_COUNT];  // last tick's on-screen values, and the FLX4's
static int g_prevPhys[4][128];

// Reads the on-screen mixer, for pickup and the overlay (tick).
// The deck numbers rekordbox writes over each deck's track info (juce::Labels): the one of a deck a side controls
// in the platendoos blue, bold and a bit bigger, drawn by rekordbox itself. Labels are found again every tick (rekordbox
// makes new ones when it changes the layout), and anything changed is put back once the deck isn't controlled: the
// label's own Font is kept (a copy) and set back, its height read in place (Label::getFont's member; Windows
// inlines getFont).
// Optional (file ""): no mod is switched off when a build lacks them, the numbers just stay as rekordbox draws them.
static const Addr A_setColour{"__ZN4juce9Component9setColourEiNS_6ColourE", intptr_t(0), ""};
static const Addr A_findColour{"__ZNK4juce9Component10findColourEib", intptr_t(0), ""};
static const Addr A_labelSetFont{"__ZN4juce5Label7setFontERKNS_4FontE", intptr_t(0), ""};
static const Offset O_labelFont{0x1b0, "__ZNK4juce5Label7getFontEv", "add x0", 0, X86{0x1e8}, ""};  // juce::Label: its Font
static const Addr A_fontMake{"__ZN4juce4FontC1Efi", intptr_t(0), ""};
static const Addr A_fontCopy{"__ZN4juce4FontC1ERKS0_", intptr_t(0), ""};
static const Addr A_fontFree{"__ZN4juce4FontD1Ev", intptr_t(0), ""};
static const Addr A_fontHeight{"__ZNK4juce4Font9getHeightEv", intptr_t(0), ""};
static bool canStyleNumbers() {
    return O_labelFont.ok && A_setColour && A_findColour && A_labelSetFont && A_fontMake && A_fontCopy && A_fontFree && A_fontHeight;
}
enum : int { kLabelTextColour = 0x1000281 };     // juce::Label::textColourId
static const uint32_t kNumberBlue = 0xFF2978EB;  // ARGB, the overlay's blue
struct FontBuf { alignas(16) unsigned char b[128]; };  // room for a juce::Font (made and destroyed by juce)
// a label's own, to put back. font: a juce::Font copy (refcounted: freed once, when it is put back)
struct NumberStyle { uint32_t colour; float height; FontBuf font; JRect bounds; };
static std::map<void*, NumberStyle> g_numberStyled;

static uint32_t findColour(void* c, int id) {
#ifdef _WIN32  // (MSVC returns the juce::Colour of a member function through a hidden pointer after `this`)
    uint32_t argb = 0;
    at<void* (*)(void*, uint32_t*, int, bool)>(A_findColour)(c, &argb, id, false);
    return argb;
#else
    return at<uint32_t (*)(void*, int, bool)>(A_findColour)(c, id, false);
#endif
}
static float labelFont(void* label) { return at<float (*)(const void*)>(A_fontHeight)((char*)label + O_labelFont); }
static void setLabelFont(void* label, float height, int style) {
    FontBuf f;
    at<void (*)(void*, float, int)>(A_fontMake)(&f, height, style);
    at<void (*)(void*, const void*)>(A_labelSetFont)(label, &f);
    at<void (*)(void*)>(A_fontFree)(&f);
}

static void styleDeckNumbers(const MixerView& v, void* panel) {
    static const bool can = canStyleNumbers();
    if (!can) return;
    std::map<void*, NumberStyle> keep;
    JRect pr = panel ? screenBounds(panel) : JRect{};
    for (auto& [l, st] : g_numberStyled)  // not found this tick (other layout, or gone): kept, but not touched
        if (std::find(std::begin(v.numberLabel), std::end(v.numberLabel), l) == std::end(v.numberLabel)) keep[l] = st;
    for (int d = 0; d < 4; d++) {
        void* l = v.numberLabel[d];
        if (!l || !panel) continue;
        bool want = g_dev && g_side[sideOfDeck(d)].deck == d;
        auto it = g_numberStyled.find(l);
        JRect lr = screenBounds(l);
        if (want) {
            NumberStyle st;
            if (it != g_numberStyled.end()) st = it->second;
            else {
                st.colour = findColour(l, kLabelTextColour);
                st.height = labelFont(l);
                at<void (*)(void*, const void*)>(A_fontCopy)(&st.font, (char*)l + O_labelFont);
                st.bounds = {lr.x - pr.x, lr.y - pr.y, lr.w, lr.h};
            }
            if (findColour(l, kLabelTextColour) != kNumberBlue)
                at<void (*)(void*, int, uint32_t)>(A_setColour)(l, kLabelTextColour, kNumberBlue);
            float h = std::round(st.height * 1.35f);
            if (std::fabs(labelFont(l) - h) > 0.1f) setLabelFont(l, h, 1);  // bold
            int w = st.bounds.w + 6, hh = st.bounds.h + 5;
            if (lr.w != w || lr.h != hh) {  // more room for the bigger number (rekordbox lays it out again on resizes)
                if (lr.w == st.bounds.w && lr.h == st.bounds.h) st.bounds = {lr.x - pr.x, lr.y - pr.y, lr.w, lr.h};
                setBounds(l, st.bounds.x - 2, st.bounds.y - 3, w, hh);
            }
            keep[l] = st;
        } else if (it != g_numberStyled.end()) {  // put back what rekordbox had
            at<void (*)(void*, int, uint32_t)>(A_setColour)(l, kLabelTextColour, it->second.colour);
            at<void (*)(void*, const void*)>(A_labelSetFont)(l, &it->second.font);
            at<void (*)(void*)>(A_fontFree)(&it->second.font);
            setBounds(l, it->second.bounds.x, it->second.bounds.y, it->second.bounds.w, it->second.bounds.h);
        }
    }
    g_numberStyled.swap(keep);
}

static void updateMixer() {
    bool window = flx4ui::windowAvailable();
    MixerView v = window && g_dev ? readMixer() : MixerView{};
    if (!window || !g_dev) for (auto& d : v.value) for (int& x : d) x = -1;
    if (window) {  // (also without the FLX4: to put the numbers back)
        void* main = at<void* (*)()>(A_mainComponent)();
        MixerView decks;
        if (!g_dev && main && !g_numberStyled.empty()) readDecks(main, decks);
        if (g_dev || !g_numberStyled.empty())  // (nothing to style or to put back otherwise)
            styleDeckNumbers(g_dev ? v : decks, main ? findComponent(main, "N6djplay15PlayerComponent12PlayerPanelLE") : nullptr);
    }
    for (int d = 0; d < 4; d++)
        for (int c = 0; c < C_COUNT; c++) g_onScreen[d][c] = v.value[d][c];
    if (g_log && memcmp(g_prevShown, v.value, sizeof g_prevShown)) {  // trim, hi, mid, low, fader, cfx per channel
        char line[256] = "";
        for (int d = 0; d < 4; d++) {
            size_t n = strlen(line);
            snprintf(line + n, sizeof line - n, " ch%d:%d/%d/%d/%d/%d/%d", d + 1, v.value[d][0], v.value[d][1], v.value[d][2], v.value[d][3], v.value[d][4], v.value[d][5]);
        }
        logf("flx4: on screen%s", line);
    }
    // A control changed on screen (with the mouse, ...) while the FLX4's stayed put: the FLX4's picks it up again.
    for (int side = 0; side < sides(); side++) {
        Side& s = g_side[side];
        int d = mixerDeck(side);
        for (int c = 0; c < C_COUNT; c++) {
            uint8_t cc = physicalCC(side, c);
            int now = v.value[d][c], before = g_prevShown[d][c], phys = s.phys[cc];
            if (s.engaged[cc] && now >= 0 && before >= 0 && abs(now - before) > 2 && phys == g_prevPhys[side][cc] && abs(now - phys) > 2)
                s.engaged[cc] = false;
            g_prevPhys[side][cc] = phys;
        }
    }
    memcpy(g_prevShown, v.value, sizeof g_prevShown);

    flx4ui::MixerMarks marks;
    marks.shown = v.shown;
    for (int side = 0; side < sides(); side++) {
        int d = mixerDeck(side);
        marks.column[side] = v.column[d];
        for (int c = 0; c < C_COUNT; c++) {
            uint8_t cc = physicalCC(side, c);
            bool marked = !g_side[side].engaged[cc] && g_side[side].phys[cc] >= 0 && v.value[d][c] >= 0 && abs(g_side[side].phys[cc] - v.value[d][c]) > 2;
            marks.control[side][c] = v.control[d][c];
            marks.phys[side][c] = marked ? (int)g_side[side].phys[cc] : -1;
        }
    }
    for (int d = 0; d < 4; d++) {
        marks.deck[d] = v.deck[d];
        marks.cfxKnob[d] = v.control[d][C_CFX];
        marks.cfxLabel[d] = v.cfxLabel[d];
        marks.cfxValue[d] = v.value[d][C_CFX];
    }
    flx4ui::setMixerMarks(marks);
}

static bool g_mixerOpened;  // the mod opened rekordbox's on-screen mixer (main thread)

static bool fourDeckLayout() {
    void* layout = at<void* (*)(uintptr_t)>(A_playerLayoutGet)(A_playerLayout + g_slide);
    int mode = at<int (*)(void*)>(A_getLayout)(layout);
    return at<bool (*)(int)>(A_isDj4DeckLayout)(mode);
}
static void setFourDeckLayout(bool four) {
    if (fourDeckLayout() == four) return;
    char* main = at<char* (*)()>(A_mainComponent)();
    if (!main) return;
    // As the View menu: the command to MainComponent (as an ApplicationCommandTarget, at the offset its perform thunk
    // subtracts: "sub x0, x0, #imm"), which also moves the browser and updates the layout indicator.
#ifdef _WIN32
    // MSVC has no thunk: MainComponent's ApplicationCommandTarget subobject is at +568 (verified in perform, 0x141824840),
    // and perform is slot 4 of its vtable: checked before use, else the layout alone. (The prefs mod may have swapped
    // that slot for its "prefs.perform", which hands every other command to perform.)
    void** actVt = *(void***)(main + 568);
    bool viaTarget = actVt && actVt[4] && (actVt[4] == (void*)(A_performThunk + g_slide) || actVt[4] == provided("prefs.perform"));
    size_t targetOffset = 568;
#elif defined(__x86_64__)
    // Intel Macs: the thunk is "push rbp; mov rbp, rsp; add rdi, -imm" (48 81 C7 imm32, or 48 83 C7 imm8):
    // -0x290 in 7.2.19 and 7.2.20, as the 656 in its name.
    const uint8_t* p = at<const uint8_t*>(A_performThunk);
    int32_t imm = 0;
    bool frame = p[0] == 0x55 && p[1] == 0x48 && p[2] == 0x89 && p[3] == 0xE5 && p[4] == 0x48 && p[6] == 0xC7;
    if (frame && p[5] == 0x81) memcpy(&imm, p + 7, 4);
    else if (frame && p[5] == 0x83) imm = (int8_t)p[7];
    bool viaTarget = imm < 0;
    size_t targetOffset = (size_t)-(int64_t)imm;
#else
    uint32_t ins = *at<const uint32_t*>(A_performThunk);
    bool viaTarget = (ins & 0xFFC003FF) == 0xD1000000;
    size_t targetOffset = (ins >> 10) & 0xFFF;
#endif
    if (viaTarget) {
        at<bool (*)(void*, int, bool)>(A_invokeDirectly)(main + targetOffset, four ? CMD_4DECK : CMD_2DECK, false);
    } else {  // (not as expected: the layout itself only)
        void* changer = *(void**)(main + O_layoutChanger);
        if (!changer) return;
        at<void (*)(void*, int)>(A_changeLayout)(changer, four ? CMD_4DECK : CMD_2DECK);
    }
    // Four decks on two mixer strips: rekordbox's on-screen mixer shows all four channels' settings (and makes room
    // for the four decks: when shown, so if it already was, again); closed again with two decks if the mod opened it.
    void* panel = findComponent(main, "17MixerControlPanel");
    bool shown = panel && showing(panel);
    if (four) {
        if (shown) at<void (*)(void*, bool)>(A_showMixerPanel)(main, false);
        at<void (*)(void*, bool)>(A_showMixerPanel)(main, true);
        g_mixerOpened = !shown;
    }
    if (!four && g_mixerOpened) {
        if (shown) at<void (*)(void*, bool)>(A_showMixerPanel)(main, false);
        g_mixerOpened = false;
    }
    // The browser isn't moved with the decks when the layout changes from here; the layout settles asynchronously.
    for (double t : {0.1, 0.5, 1.2})
        plat::onMainAfter(t, [] {
            if (void* m = at<void* (*)()>(A_mainComponent)()) at<void (*)(void*)>(A_browseResize)(m);
        });
}

// ---- the controller's messages --------------------------------------------------------------

// Beat FX: the FLX4's CH SELECT lever tells rekordbox which channels its two FX units are on, as "unit u on channel c"
// (9<4+u> <0x10+c> on/off; it also sends CH3/4, always off). The mod keeps where the lever puts each unit per side
// (channel 1: left, 2: right) and tells rekordbox the decks those sides control instead, all four channels each time.
static std::atomic<bool> g_fxLever[2][2][2];  // [controller][FX unit][its side]
// A controller's lever as heard before tick found the controller: [FX unit * 2 + side], -1 not heard.
static std::mutex g_earlyLock;
static std::atomic<bool> g_hasEarlyLever{false};
static std::map<void*, std::array<int8_t, 4>> g_earlyLever;
static bool fxOn(int side, int fx) {  // the side has beat FX unit fx
    int unit = side >> 1, c = side & 1;
    if (!duo()) return g_fxLever[0][fx][c];
    return fx == unit && (g_fxLever[unit][0][c] || g_fxLever[unit][1][c]);  // (the first FLX4 has FX1, the second FX2)
}
static void applyFxAssign(void* dev) {
    for (int u = 0; u < 2; u++)
        for (int d = 0; d < 4; d++) {
            bool on = false;
            for (int side = 0; side < sides(); side++) on |= mixerDeck(side) == d && fxOn(side, u);
            inject(dev, 0x94 + u, N_FX_CHANNEL + d, on ? 0x7F : 0x00);
        }
}

// A side to deck `to`: its mixer channel, beat FX, pads and LEDs go along, and rekordbox sends the deck's state.
// Also with the deck it already has (after a reconnect: the controller and rekordbox's FLX4 support start on 1/2).
// toast: say so on screen (else the caller does).
static void selectDeck(void* dev, int side, int to, bool toast = true, bool applyFx = true) {
    Side& s = g_side[side];
    int from = s.deck;
    if (s.shift && from != to) inject(dev, 0x90 | from, N_SHIFT, 0x00), inject(dev, 0x90 | to, N_SHIFT, 0x7F);  // SHIFT is still held
    s.switching = true;  // (before the deck: a fader that had picked up the old one would go straight through to the new one)
    s.deck = to;
    s.tempoCaughtAt = 0;
    // The gauge shows for a moment right after a switch to a deck whose tempo is away from the fader: before it is touched.
    int pos = s.phys[0x00], want = g_tempoAt[to];
    if (pos >= 0 && want >= 0 && abs(pos - want) > 1) s.tempoCC = 0x00, s.tempoMovedAt = nowSeconds();
    else s.tempoMovedAt = 0;
    s.stems = g_deckStems[to].load();  // the new deck's pads as it left them (STEMS or its pad mode)
    g_meterResend[side] = 1, g_meterLogUntil = nowSeconds() + 2;
    press(dev, to, N_DECK_SELECT);
    if (applyFx) applyFxAssign(dev);  // the beat FX goes along
    // Absolute controls pick the new deck up where it has them; drop any in-flight LSB from the old deck until a new MSB passes.
    for (int cc = 0; cc < 128; cc++) s.dropLsb[cc].store(true, std::memory_order_relaxed), s.engaged[cc].store(false, std::memory_order_relaxed);
    s.switching = false;
    if (s.stems) press(dev, to, N_STEMS_MODE);  // STEMS pads go along on screen
    // The controller's pads go to the new deck's pad mode (below): the STEMS pad LEDs are sent as notes of that mode,
    // not of the one the deck before was in (they stayed dark until a pad was pressed).
    if (int mode = padModeOf(g_padModeButton[to]); mode >= 0) s.padMode = mode;
    repaint(side);
    sendOut(side, 0x90 | (side & 1), g_padModeButton[to], 0x7F);  // the controller's pads to the new deck's pad mode (after repaint)
    bool stems = s.stems, iso = isolatorOn(side);  // (the new channel's own isolator: nothing pressed for it)
    plat::onMain([=] {
        if (devOf(side) != dev || g_devName[side >> 1].empty()) return;  // (controller disconnected meanwhile)
        // rekordbox sends a deck's LEDs only when they change: have it send all of the new deck's now
        void* player = at<void* (*)(int)>(A_getUiPlayer)(to);
        if (g_log) logf("flx4: deck %d's state to the controller (player %p)", to + 1, player);
        if (player) {
            JStr name(g_devName[side >> 1].c_str());
            at<void (*)(void*, JStr*)>(A_initializeDevice)((char*)player + thisDelta(A_initializeDevice), &name);  // (Windows: a base's subobject)
            if (opt::keepTempo.integer()) keepTempo(player, to);
            sendOut(side, 0x90 | (side & 1), g_padModeButton[to], 0x7F);  // (the pad mode again, in case that reset it)
        }
        if (to >= 2) setFourDeckLayout(true);
        if (!toast) return;
        std::string detail = fmt("The %s side %s deck %d%s%s", sideName(side),
                                 g_mixerFollows.load() ? "and its mixer strip control" : "controls", to + 1, stems ? " · pads: STEMS" : "", iso ? " · EQ: stems" : "");
        flx4ui::toast(side, fmt("DECK %d", to + 1), detail, to);
    });
    logf("flx4: %s side -> deck %d", sideName(side), to + 1);
}
// Two FLX4s: the pairs of decks change places (main thread).
static void swapPairs() {
    if (!duo()) return;
    bool swapped = g_side[0].deck < 2;
    for (int side = 0; side < 4; side++) g_side[side].switching = true;
    for (int side = 0; side < 4; side++) selectDeck(devOf(side), side, flx4duo::pairDeck(side, swapped), false, false);
    if (void* d0 = devOf(0)) applyFxAssign(d0);  // once, with all four sides on their new decks
    for (int side = 0; side < 4; side++) {
        int d = g_side[side].deck;
        flx4ui::toast(side, fmt("DECK %d", d + 1), fmt("%s FLX4 · %s side", side < 2 ? "First" : "Second", sideName(side)), d);
    }
    logf("flx4: pairs swapped: first FLX4 decks %s, second %s", swapped ? "3/4" : "1/2", swapped ? "1/2" : "3/4");
}
static void switchDeck(void* dev, int side) {  // SHIFT + PLAY: 1 <-> 3, 2 <-> 4
    if (duo()) return plat::onMain([] { swapPairs(); });
    int from = g_side[side].deck;
    selectDeck(dev, side, from < 2 ? from + 2 : from - 2);
}

// rekordbox's pads on screen go along: its STEMS row only turns STEMS mode on (as its pad mode buttons do theirs), so
// the deck's last pad mode button leaves it again (unless that button was just pressed: rekordbox has it already).
static void setStems(void* dev, int side, bool on, bool byPadModeButton = false) {
    Side& s = g_side[side];
    if (s.stems == on) return;
    s.stems = on;
    g_deckStems[s.deck] = on;
    int d = s.deck;
    if (on) press(dev, d, N_STEMS_MODE);
    else if (!byPadModeButton) press(dev, d, g_padModeButton[d]);
    repaint(side);
    plat::onMain([=] {
        if (on) flx4ui::toast(side, "STEMS", fmt("Deck %d · pads 1-4: vocal, inst, bass, drums on/off\npads 5-8: beat FX on that stem · pad mode button: back", d + 1), d);
        else flx4ui::toast(side, "PADS", fmt("Deck %d · back to the pad mode", d + 1), d);
    });
}

static void toggleIsolator(void* dev, int side) {
    Side& s = g_side[side];
    int d = mixerDeck(side);  // the channel the EQ knobs send to (with flx4_mixer=fixed not the side's deck)
    bool on = !g_isolator[d];
    g_isolator[d] = on;
    for (int c : {C_HI, C_MID, C_LOW}) s.engaged[physicalCC(side, c)] = false;  // the knobs pick up the stems' (or EQ's) settings
    if ((ledValue((0x90 | d) << 8 | N_ISOLATOR) != 0) != on) press(dev, d, N_ISOLATOR);
    const char* what = g_mixerFollows ? "Deck" : "Channel";
    plat::onMain([=] {
        flx4ui::toast(side, on ? "EQ → STEMS" : "EQ", on ? fmt("%s %d · HI vocal · MID inst · LOW drums", what, d + 1)
                                                          : fmt("%s %d · the knobs are EQ again", what, d + 1), d);
    });
}

static void toggleLayout() {
    plat::onMain([] {
        bool four = !fourDeckLayout();
        // Back to two decks: a side on deck 3 or 4 would control a deck that isn't on screen, so it goes back to
        // deck 1 or 2 as SHIFT + PLAY would take it (LEDs, pads, mixer channel, beat FX).
        std::string detail;
        void* dev = g_dev;
        // (Two FLX4s keep their decks, also those not on screen.)
        for (int side = 0; side < 2 && !four && dev && !duo(); side++)
            if (g_side[side].deck >= 2) {
                selectDeck(dev, side, side, false);
                detail += fmt("%s%s side: deck %d", detail.empty() ? "" : " · ", side ? "Right" : "Left", side + 1);
            }
        if (!four && duo()) detail = "The FLX4s keep their decks";
        setFourDeckLayout(four);
        flx4ui::toast(0, four ? "4 DECKS" : "2 DECKS", detail);
    });
}

// The deck move and pickup. While a track moves to a deck, the strip and tempo fader on that deck do nothing: its
// channel is down, and a fader that is down as well would pick it up there and bring the copy in over the source. Kept
// until tick has seen the values the copy got (a moment after the move).
static std::atomic<int> g_moveTo{-1};
// The target channel's controls as the move set them (0-127) + 1, 0 none: pickup's value while rekordbox's on-screen mixer isn't shown
// (two decks). The last value the FLX4 sent there is its own knob's place, and the first touch jumped the channel to it.
static std::atomic<int> g_movedAt[4][C_COUNT];

// Pickup: whether an absolute control's new value may go to rekordbox (MIDI thread). It may once it is where rekordbox
// has that control (as on screen, else as last sent) or has moved across it, and from then on
// until the side switches deck or the value is changed on screen. key: (status, CC) as sent; control: on the mixer, or -1.
static void setLastValue(const uint8_t* b) {
    std::lock_guard<std::mutex> l(g_lastLock);
    g_lastValue[b[0] << 8 | b[1]] = b[2];
}
static bool pickup(Side& s, int deck, int control, uint16_t key, uint8_t physCC, uint8_t v) {
    int prev = s.phys[physCC].exchange(v);
    bool tempo = control < 0 && isTempoCC(physCC);
    // The tempo fader is one fader with two CCs (0x05 while SHIFT is held; rekordbox maps both to the tempo): one
    // position and one pickup for both, or a move with SHIFT left the plain CC's position stale and the next plain
    // move counted as crossing the deck's tempo from there (the deck jumped).
    uint8_t twin = tempo ? physCC ^ 0x05 : physCC;
    if (tempo) s.phys[twin] = v;
    if (g_moveTo == deck || s.switching) return false;
    if (s.engaged[physCC]) return true;
    // A synced deck that isn't the master follows the master's tempo, and rekordbox ignores its tempo fader: nothing to
    // pick up there, no gauge. Through as rekordbox would have it; once BEAT SYNC is off, the pickup is as usual.
    if (tempo && g_tempoFollows[deck]) return true;
    int want = control >= 0 ? g_onScreen[deck][control].load() : tempo ? g_tempoAt[deck].load() : -1;
    if (want < 0 && control >= 0) want = g_movedAt[deck][control] - 1;  // (stored + 1: 0 is none)
    if (want < 0) {
        std::lock_guard<std::mutex> l(g_lastLock);
        auto it = g_lastValue.find(key);
        if (it == g_lastValue.end()) return s.engaged[twin] = s.engaged[physCC] = true;
        want = it->second;
    }
    // A deck whose tempo is outside the fader's range (it followed a sync master there, or the range was narrowed)
    // has no fader position to pick it up at: the fader's end is not it, and letting the fader through there set the
    // deck to the end of the range (+30 % became +6 %). Held back until the range is widened; the gauge says so.
    bool beyond = tempo && g_tempoAt[deck] >= 0 && g_tempoBeyond[deck];
    // Picked up: close to it; or the knob was at it before this move or crossed it; or, if this is the first the mod
    // hears of the knob (e.g. still where it was when rekordbox started), one quick turn's step (the FLX4 skips values) away.
    int tol = tempo ? 1 : 2;  // a tempo step is up to 1.6 % (range ±100 %)
    bool near = abs(v - want) <= tol;
    bool from = prev >= 0 && (abs(prev - want) <= tol || (prev - want) * (v - want) < 0);
    bool first = prev < 0 && abs(v - want) <= 8;
    if (!beyond && (near || from || first)) {
        if (tempo) {
            logf("flx4: deck %d's tempo picked up by the tempo fader (%d)", deck + 1, v);
            if (nowSeconds() - s.tempoMovedAt < kTempoHold) s.tempoCaughtAt = nowSeconds();  // (the gauge was up: it says so)
            s.tempoMovedAt = 0;
        }
        if (control >= 0) g_movedAt[deck][control] = 0;  // (from here the last value sent is right again)
        return s.engaged[twin] = s.engaged[physCC] = true;
    }
    if (tempo && (prev < 0 || abs(prev - v) > 0)) {
        static double loggedAt[4];  // (per side)
        double& at = loggedAt[&s - g_side];
        if (nowSeconds() - at > 2)
            at = nowSeconds(), logf(beyond ? "flx4: tempo fader at %d, deck %d's tempo is outside the fader's range (nearest %d): held until the range is widened"
                                           : "flx4: tempo fader at %d, deck %d's tempo at %d: held until it gets there", v, deck + 1, want);
        // The gauge (updateTempoGauge, main thread) is on screen while the fader moves like this.
        s.tempoCC = physCC, s.tempoMovedAt = nowSeconds();
    }
    return false;
}

// SHIFT + LOAD (main thread): the side's deck unloaded, as a click on its artwork does. A playing deck isn't: pause it
// first (an accidental press mid-mix would stop the music).
static void unloadDeck(int side, int deck) {
    auto input = service<bool (*)(int)>("linein.deckInput");
    bool plays = input && input(deck);
    if (!deckLoaded(deck) && !deckLoading(deck)) {
        flx4ui::toast(side, "DECK EMPTY", plays ? fmt("Deck %d plays its input", deck + 1) : fmt("Deck %d has no track", deck + 1), deck);
        return;
    }
    if (deckPlaying(deck)) {
        flx4ui::toast(side, "DECK PLAYING", fmt("Deck %d · pause it, then SHIFT + LOAD unloads it", deck + 1), deck);
        return;
    }
    logf("flx4: SHIFT + LOAD: deck %d unloaded%s", deck + 1, plays ? " (its input plays again)" : "");
    deckUnload(deck);
    flx4ui::toast(side, "UNLOADED", plays ? fmt("Deck %d plays its input again", deck + 1) : fmt("Deck %d is empty", deck + 1), deck);
}

// ---- SHIFT + the other side's LOAD: the track that plays on this side moves to the other ------------------------------------
// flx4_move.cpp does the move itself and knows nothing of the controller; this is the controller's part: which decks, the
// mixer strip's isolator, and what the two sides control afterwards.
static std::atomic<bool> g_moveHeld[4];  // the LOAD press of this side was a move's: its release is too (MIDI thread)
static bool playsInput(int d) {  // the deck plays a turntable or other input (linein): it counts as playing
    auto input = service<bool (*)(int)>("linein.deckInput");
    return input && input(d);
}
// The deck on side `side` a track moves to, or -1: first that fits of its selected deck if empty, its other deck if
// empty, its selected deck if loaded but not playing, its other deck if so. A playing deck is never replaced.
static int moveTarget(int side) {
    int sel = g_side[side].deck, n = std::min(deckCount(), 4);
    auto empty = [&](int d) { return d < n && !deckLoaded(d) && !deckLoading(d) && !playsInput(d); };
    auto idle = [&](int d) { return d < n && deckLoaded(d) && !deckPlaying(d) && !playsInput(d); };
    if (duo()) return empty(sel) || idle(sel) ? sel : -1;  // (two FLX4s: its other deck is the other one's)
    for (int d : {sel, sel ^ 2})
        if (empty(d)) return d;
    for (int d : {sel, sel ^ 2})
        if (idle(d)) return d;
    return -1;
}
// A channel's PART ISOLATOR as the strip's SHIFT + LOOP OUT sets it (toggleIsolator's way: the mapping's button toggles it).
static void setIsolator(void* dev, int d, bool on) {
    g_isolator[d] = on;
    if ((ledValue((0x90 | d) << 8 | N_ISOLATOR) != 0) != on) press(dev, d, N_ISOLATOR);
}
// The move of deck src's track to deck dst (main thread), then the sides: dst's side controls it, and the side src was
// on goes to its other deck if that plays.
static void beginMove(int src, int dst) {
    if (flx4move::running()) return;
    int to0 = sideOfDeck(dst);  // the side dst is on now (re-resolved below: pairs may swap mid-move)
    bool wasIsolator = g_isolator[dst];
    if (void* toDev = devOf(to0); toDev && g_isolator[src] != wasIsolator) setIsolator(toDev, dst, g_isolator[src]);  // (before the copy's EQ is set)
    flx4ui::toast(to0, "MOVING", fmt("Deck %d → deck %d", src + 1, dst + 1), dst);
    g_moveTo = dst;
    flx4move::start(src, dst, [=](bool ok, const std::string& why) {
        int from = sideOfDeck(src), to = sideOfDeck(dst);
        void* dev = devOf(to);  // (null: unplugged meanwhile)
        // dst's strip and tempo fader pick the deck up again, once tick has seen its values
        for (int side = 0; side < sides(); side++)
            for (int cc = 0; cc < 128; cc++)
                if (g_side[side].deck == dst || mixerDeck(side) == dst) {
                    g_side[side].engaged[cc].store(false, std::memory_order_relaxed);
                    g_side[side].dropLsb[cc].store(true, std::memory_order_relaxed);
                }
        plat::onMainAfter(0.3, [dst] { int d = dst; g_moveTo.compare_exchange_strong(d, -1); });
        float got[C_COUNT];
        if (ok && flx4move::channel(dst, got))
            for (int c = 0; c < C_COUNT; c++) {
                bool eq = c == C_HI || c == C_MID || c == C_LOW;  // (with the isolator on those knobs are the stems')
                g_movedAt[dst][c] = eq && g_isolator[dst] ? 0 : 1 + (int)std::lround(std::clamp(got[c], 0.f, 1.f) * 127);
            }
        if (!ok) {
            if (dev && g_isolator[dst] != wasIsolator) setIsolator(dev, dst, wasIsolator);
            flx4ui::toast(from, "NOT MOVED", deckPlaying(src) ? fmt("%s · deck %d keeps playing", why.c_str(), src + 1) : why, src);
            return;
        }
        g_deckStems[dst] = g_deckStems[src].load();
        g_padModeButton[dst] = g_padModeButton[src].load();
        std::string detail = fmt("Deck %d → deck %d", src + 1, dst + 1);
        if (dev && from != to) {
            // The tempo rekordbox remembers for dst's fader is made its tempo (the copy got that from the Instant Double, not from
            // the fader), before selectDeck has rekordbox set it from there. The side takes dst, also if it has it already:
            // its LEDs, pads, beat FX and pickup start over for the copy.
            if (void* player = at<void* (*)(int)>(A_getUiPlayer)(dst)) keepTempo(player, dst);
            selectDeck(dev, to, dst, false);
            detail += fmt(" · the %s side has it", sideName(to));
            int other = src ^ 2;  // (only if the side is still on the deck it moved from: it may have been switched meanwhile)
            if (!duo() && g_side[from].deck == src && other < deckCount() && deckLoaded(other) && deckPlaying(other)) {
                selectDeck(dev, from, other, false);
                detail += fmt(" · %s side: deck %d", sideName(from), other + 1);
            }
        }
        flx4ui::toast(to, "MOVED", detail, dst);
    });
}
static void moveTrack(int from, int to) {
    if (flx4move::running()) return;
    int src = g_side[from].deck;
    if (!deckLoaded(src) || !deckPlaying(src)) {
        flx4ui::toast(from, "NOTHING TO MOVE", fmt("Deck %d isn't playing", src + 1), src);
        return;
    }
    int dst = moveTarget(to);
    if (dst < 0) {
        int a = g_side[to].deck;
        if (duo()) return flx4ui::toast(to, "NO FREE DECK", fmt("Deck %d is in use", a + 1), a);
        flx4ui::toast(to, "NO FREE DECK", fmt("Decks %d and %d are both in use", std::min(a, a ^ 2) + 1, std::max(a, a ^ 2) + 1), a);
        return;
    }
    beginMove(src, dst);
}

// ---- the loop buttons on a deck that plays a turntable or other input (linein) -------------------------------------------------
// Without a track rekordbox ignores them; linein loops the input itself (linein_loop.h).
static int loopAction(uint8_t n) {  // 0: not a loop button
    switch (n) {
        case N_LOOP_IN: return linein::kLoopIn;
        case N_LOOP_OUT: return linein::kLoopOut;
        case N_4BEAT: return linein::kLoop4Beats;
        case N_RELOOP: return linein::kLoopReloop;
        case N_CALL_L: case N_LOOP_HALF: return linein::kLoopHalf;
        case N_CALL_R: case N_LOOP_DOUBLE: return linein::kLoopDouble;
    }
    return 0;
}
static bool inputLoop(int deck, linein::LoopState* out) {  // false: the deck plays no input now
    auto state = service<bool (*)(int, linein::LoopState*)>("linein.loopState");
    return state && state(deck, out);
}
// The buttons' lights and the decks' labels (main thread: every tick, and right after a press). LOOP IN blinks once it is
// set; while a loop plays LOOP IN and OUT blink and 4 BEAT is lit. Otherwise the lights are as rekordbox last had them.
static void updateLoops() {
    linein::LoopState state[4];
    for (int d = 0; d < 4; d++) {
        if (!inputLoop(d, &state[d])) state[d] = {};
        const linein::LoopState& s = state[d];
        std::string text;
        if (s.phase == linein::kLoopInSet) text = fmt("DECK %d · LOOP IN", d + 1);
        else if (s.phase == linein::kLooping && s.beats > 0) {
            double b = s.beats, whole = std::round(b);
            std::string n = b > 0.99 ? (std::fabs(b - whole) < 0.01 ? fmt("%.0f", whole) : fmt("%.2f", b))
                          : std::fabs(1 / b - std::round(1 / b)) < 0.01 ? fmt("1/%.0f", 1 / b) : fmt("%.2f", b);
            text = fmt("DECK %d · LOOP %s %s", d + 1, n.c_str(), b > 1.01 ? "BEATS" : "BEAT");
        } else if (s.phase == linein::kLooping) text = fmt("DECK %d · LOOP %.2f S", d + 1, s.seconds);
        flx4ui::setLoopLabel(d, text);
    }
    static int shown[4];  // what a side's lights show: 0 rekordbox's own, else deck, phase and blink
    bool blink = std::fmod(nowSeconds(), 0.6) < 0.3;
    for (int side = 0; side < sides(); side++) {
        int d = g_side[side].deck, phase = devOf(side) ? state[d].phase : linein::kNoLoop;
        int want = phase ? 1 + d * 8 + phase * 2 + blink : 0;
        if (want == shown[side]) continue;
        shown[side] = want;
        if (!devOf(side)) continue;
        auto light = [&](uint8_t n, bool on) {
            sendOut(side, 0x90 | (side & 1), n, phase ? (on ? 0x7F : 0) : ledValue((0x90 | d) << 8 | n));
        };
        light(N_LOOP_IN, blink), light(N_LOOP_OUT, phase == linein::kLooping && blink), light(N_4BEAT, phase == linein::kLooping);
    }
}
// What a press came to, a moment later (main thread): said on screen when it did nothing.
static void loopPressed(int side, int deck, int action, linein::LoopState before) {
    linein::LoopState now;
    if (!inputLoop(deck, &now)) return;
    updateLoops();
    if (before.phase == linein::kLooping || now.phase != linein::kNoLoop) return;
    if (action == linein::kLoop4Beats && !now.tempo && !now.detector)
        flx4ui::toast(side, "NO TEMPO", fmt("Deck %d · this rekordbox build gives no input tempo:\nset the loop with LOOP IN and LOOP OUT", deck + 1), deck);
    else if (action == linein::kLoop4Beats && !now.tempo)
        flx4ui::toast(side, "NO TEMPO YET", fmt("Deck %d · rekordbox hasn't found the input's tempo:\nset the loop with LOOP IN and LOOP OUT", deck + 1), deck);
    else if (action == linein::kLoopOut) flx4ui::toast(side, "NO LOOP IN", fmt("Deck %d · press LOOP IN first", deck + 1), deck);
    else if (action == linein::kLoopReloop) flx4ui::toast(side, "NO LOOP", fmt("Deck %d · no loop to go back to", deck + 1), deck);
}
// A loop button pressed (MIDI thread): true if it was the input's.
static bool pressLoop(int side, uint8_t n, int action) {
    Side& s = g_side[side];
    int d = s.deck;
    auto press = service<bool (*)(int, int)>("linein.loop");
    linein::LoopState before;
    if (!press || !inputLoop(d, &before)) return false;
    if (action == linein::kLoopHalf || action == linein::kLoopDouble) {
        if (before.phase != linein::kLooping) return false;  // (CUE/LOOP CALL: rekordbox's)
        // (one press may come as both of the button's notes: it counts once)
        uint8_t was = s.loopCallNote;
        double since = nowSeconds() - s.loopCallAt;
        if (was && was != n && loopAction(was) == action && since < 0.03) return true;
        s.loopCallNote = n, s.loopCallAt = nowSeconds();
    }
    if (!press(d, action)) return false;
    plat::onMainAfter(0.08, [=] { loopPressed(side, d, action, before); });
    return true;
}

// The controller's MIDI thread.
extern "C" bool rbm_hook_midi_in(void* dev, MidiMessage& m) {
    using Orig = MidiInFn;
    const int unit = unitOf(dev);
    if (g_on && unit < 0 && m.size == 3) {
        const bool duoOn = g_duoOn.load(std::memory_order_relaxed);
        const uint8_t* b = m.bytes();
        const bool isLever = (b[0] == 0x94 || b[0] == 0x95) && (b[1] == N_FX_CHANNEL || b[1] == N_FX_CHANNEL + 1);
        if (isLever || duoOn) {
            const char* rawName = deviceName(dev);
            std::string name = rawName ? rawName : "";
            std::string want = opt::device.text();
            const bool ours = name == want || (duoOn && flx4duo::sameModel(name, want));
            if (isLever && ours) {
                // The controller sends its lever's position when rekordbox opens it, often before tick has found the device
                // (g_devs): rekordbox handles that itself, but the mod must know it too, or the first side switch put the beat
                // FX on no channel at all until the lever moved (seen in the log: "DDJ-FLX4 95 11 7F" before "connected").
                std::lock_guard<std::mutex> l(g_earlyLock);
                auto& lever = g_earlyLever.try_emplace(dev, std::array<int8_t, 4>{-1, -1, -1, -1}).first->second;
                lever[2 * (b[0] - 0x94) + b[1] - N_FX_CHANNEL] = b[2] > 0;
                g_hasEarlyLever.store(true, std::memory_order_release);
            }
            // A second FLX4 that tick has yet to find (0.1 s): what it sends is for decks 1/2 as it stands, and its knobs and
            // faders would move theirs in the middle of a set.
            if (duoOn && ours && (name != want || g_devs[0].load(std::memory_order_acquire))) return true;
        }
    }
    if (!g_on || unit < 0 || m.size != 3) {
        if (g_on && g_log) logMessage(deviceName(dev), m.bytes(), m.size);
        return RBM_ORIG(midi_in, Orig)(dev, m);
    }
    const int left = 2 * unit;  // this controller's left side; its right is the next
    uint8_t* b = m.bytes();
    logMessage(unit ? "in 2" : "in ", b, 3);
    int kind = b[0] & 0xF0, ch = b[0] & 0x0F;
    bool on = kind == 0x90 && b[2] > 0, off = kind == 0x80 || (kind == 0x90 && b[2] == 0);
    if (kind == 0x80) b[0] = 0x90 | ch, b[2] = 0;  // as the FLX4 sends releases (note on, velocity 0)

    if (kind == 0x90 && (ch == 4 || ch == 5) && b[1] >= N_FX_CHANNEL && b[1] < N_FX_CHANNEL + 4) {  // CH SELECT lever
        int c = b[1] - N_FX_CHANNEL;
        if (c < 2 && g_fxLever[unit][ch - 4][c] != (b[2] > 0)) {
            g_fxLever[unit][ch - 4][c] = b[2] > 0;
            applyFxAssign(dev);
        }
        return true;
    }
    if (duo() && (ch == 4 || ch == 5)) {  // beat FX: the first FLX4 has FX1, the second FX2
        if (g_fxEcho[unit].echo(b[0], b[1], b[2], nowSeconds())) return true;
        b[0] = (b[0] & 0xF0) | (4 + unit);
    }
    if (kind == 0xB0 && ch == 6 && (b[1] & 0x5F) == CC_CROSSFADER) {  // one crossfader for both
        bool fine = b[1] & 0x20, through = fine ? g_crossfader.lsb(unit) : g_crossfader.msb(unit, b[2]);
        if (duo() && !through) return true;
    }
    if (kind <= 0x90 && ch <= 1) {  // a deck's buttons
        const int side = left + ch;
        Side& s = g_side[side];
        uint8_t n = b[1];
        if (n == N_SHIFT) s.shift = on;
        if (n == N_SHIFT_PLAY || n == N_SHIFT_IN || n == N_SHIFT_OUT) {
            if (on && n == N_SHIFT_PLAY) switchDeck(dev, side);
            if (on && n != N_SHIFT_PLAY && !g_stemsOn && !s.stems && !isolatorOn(side))
                plat::onMain([side, d = (int)s.deck] { flx4ui::toast(side, "STEMS IS OFF", "Turn it on in Preferences > Extensions > STEMS", d); });
            else if (on && n == N_SHIFT_IN) setStems(dev, side, !s.stems);
            else if (on && n == N_SHIFT_OUT) toggleIsolator(dev, side);
            return true;
        }
        if (int action = loopAction(n)) {
            if (off && s.loopHeld[n]) return s.loopHeld[n] = false, true;
            if (on && (s.loopHeld[n] = pressLoop(side, n, action))) return true;
        }
        // SHIFT + BEAT SYNC (tempo range) on a deck whose tempo is outside the fader's range, as the gauge asks for: only the
        // range changes. rekordbox scales the tempo with it (a deck at +9 % went to +10, +16 and then +100 %).
        if (n == N_TEMPO_RANGE && on && g_tempoBeyond[s.deck] && flx4move::canSetTempoRange()) {
            plat::onMain([d = (int)s.deck] {
                float pct = std::fabs(g_tempoPct[d]);
                int range = pct <= 10 ? 10 : pct <= 16 ? 16 : 100;
                flx4move::setTempoRange(d, range);
                logf("flx4: deck %d's tempo range is ±%d %% (its tempo %+.2f %% was outside the fader's range)", d + 1, range, (float)g_tempoPct[d]);
            });
            return true;
        }
        if (isPadModeButton(n) && on) {
            // rekordbox's FLX4 support answers a pad mode button with that button's note at 7F, which switches the
            // controller's pads to that mode; only for decks 1/2 (MidiMapDDJFLX4::getMidiInputData), so the mod
            // answers for decks 3/4.
            g_padModeButton[s.deck] = n;
            if (s.deck >= 2) sendOut(side, 0x90 | ch, n, 0x7F);
            s.padMode = padModeOf(n);
            if (s.stems) setStems(dev, side, false, true);
        }
    }
    if (kind <= 0x90 && ch >= 7 && ch <= 10) {  // pads
        int side = left + ((ch - 7) >> 1);
        Side& s = g_side[side];
        s.padMode = b[1] >> 4;
        int d = s.deck;
        bool stems = s.stems;
        auto& held = s.held[1 + ((ch - 7) & 1)][b[1] & 0x7F];
        int8_t h = held.load(std::memory_order_relaxed);
        if (off && h) d = (h - 1) & 3, stems = h > 4, held.store(0, std::memory_order_relaxed);  // to the deck (and as the pad) it was pressed on
        else if (on) held.store((int8_t)(1 + d + (stems ? 4 : 0)), std::memory_order_relaxed);
        if (stems) {
            int pad = b[1] & 7;
            if (on || off) inject(dev, 0x90 | d, pad < 4 ? N_STEM + pad : N_FX_PART + pad - 4, on ? 0x7F : 0);
            return true;
        }
        if (d >= 2) b[0] = 0x90 | (ch + 4);  // decks 3/4: channels 12-15
    }
    if (kind == 0x90 && ch == 6 && b[1] == N_SHIFT_SMART_FADER) {
        if (on) toggleLayout();
        return true;
    }
    // SHIFT on one side + LOAD on the other: a move. The FLX4 may send that LOAD as the plain note or as the shifted one,
    // so both count; its release goes with it (rekordbox must not load the browser's track or open Related tracks).
    if (kind <= 0x90 && ch == 6 && (b[1] == N_LOAD || b[1] == N_LOAD + 1 || b[1] == N_SHIFT_LOAD_L || b[1] == N_SHIFT_LOAD_R)) {
        int to = left + (b[1] == N_LOAD || b[1] == N_SHIFT_LOAD_L ? 0 : 1);
        if (on && g_side[to ^ 1].shift && !g_side[to].shift && opt::move.integer() && flx4move::available()) {
            g_moveHeld[to] = true;
            plat::onMain([to] { moveTrack(to ^ 1, to); });
            return true;
        }
        if (off && g_moveHeld[to].exchange(false)) return true;
    }
    if (kind == 0x90 && ch == 6 && (b[1] == N_SHIFT_LOAD_L || b[1] == N_SHIFT_LOAD_R)) {  // SHIFT + LOAD: unload
        int side = left + (b[1] == N_SHIFT_LOAD_L ? 0 : 1), d = g_side[side].deck;
        std::string mode = opt::shiftLoad.text();
        auto input = service<bool (*)(int)>("linein.deckInput");
        if (mode == "unload" || (mode.empty() && input && input(d))) {
            if (on) plat::onMain([side, d] { unloadDeck(side, d); });
            return true;
        }
    }
    if (kind == 0x90 && ch == 6 && (b[1] == N_LOAD || b[1] == N_LOAD + 1)) {
        int side = left + b[1] - N_LOAD;
        if (g_side[side].deck >= 2) b[1] += 2;  // LOAD 3/4
    }
    if (kind == 0xB0 && ch == 6 && (b[1] & 0x1F) >= CC_CFX && (b[1] & 0x1F) <= CC_CFX + 1) {  // CFX knobs
        int side = left + (b[1] & 0x1F) - CC_CFX;
        Side& s = g_side[side];
        uint8_t phys = b[1];
        if (s.deck >= 2 && g_mixerFollows) b[1] += 2;
        if (!(phys & 0x20)) {
            bool drop = !pickup(s, mixerDeck(side), C_CFX, b[0] << 8 | b[1], phys, b[2]);
            s.dropLsb[phys].store(drop, std::memory_order_relaxed);
            if (drop) return true;
            setLastValue(b);
        } else if (s.switching.load(std::memory_order_acquire) || s.dropLsb[phys & 0x1F].load(std::memory_order_relaxed)) return true;
    }
    if (ch <= 1) {  // a deck's controls: to its deck's channel
        const int side = left + ch;
        Side& s = g_side[side];
        uint8_t cc = b[1];
        bool mixer = (kind == 0xB0 && isMixerCC(cc)) || (kind == 0x90 && (cc == 0x54 || cc == 0x68));  // + headphone CUE (/ TAP)
        int d = mixer && !g_mixerFollows.load(std::memory_order_relaxed) ? ch : (int)s.deck;
        if ((on || off) && cc != N_SHIFT) {  // (SHIFT: switchDeck hands it over)
            auto& held = s.held[0][cc & 0x7F];
            int8_t h = held.load(std::memory_order_relaxed);
            if (off && h) d = h - 1, held.store(0, std::memory_order_relaxed);  // released where it was pressed (a hot cue's preview, CUE)
            else if (on) held.store((int8_t)(1 + d), std::memory_order_relaxed);
        }
        b[0] = (b[0] & 0xF0) | d;
        if (kind == 0xB0 && isolatorOn(side) && isolatorCC(cc)) b[1] = isolatorCC(cc);
        if (kind == 0xB0 && isAbsoluteCC(cc) && cc < 0x40) {
            uint8_t msb = cc & 0x1F;
            if (!(cc & 0x20)) {
                bool drop = !pickup(s, d, controlOf(msb), b[0] << 8 | b[1], msb, b[2]);
                s.dropLsb[msb].store(drop, std::memory_order_relaxed);
                if (drop) return true;
                setLastValue(b);
                if (isTempoCC(msb)) g_tempoSent[d] = b[2], g_tempoSentAt[d] = nowSeconds(), g_tempoLastSent[d][msb == 0x05] = b[2];
            } else if (s.switching.load(std::memory_order_acquire) || s.dropLsb[msb].load(std::memory_order_relaxed)) return true;
        }
    }
    if (b[0] != (kind | ch) || g_log) logMessage(" ->", b, 3);
    return RBM_ORIG(midi_in, Orig)(dev, m);
}

// rekordbox's messages to the controller as they go out, whichever of its queues they come from (rekordbox's MIDI
// output threads): to where the deck they're for is on the controller, if it is.
static void sendRouted(SendFn orig, void* out, const MidiMessage& m) {
    const int unit = !out ? -1 : out == g_outputs[0].load(std::memory_order_acquire) ? 0 : out == g_outputs[1].load(std::memory_order_acquire) ? 1 : -1;
    if (!g_on || unit < 0 || m.size != 3) return orig(out, m);
    MidiMessage copy = m;
    uint8_t* b = copy.inl;
    bool meter = (b[0] & 0xF0) == 0xB0 && b[1] == 0x02;  // level meters: many a second, counted
    if (meter && (b[0] & 0x0F) < 4) g_meters[b[0] & 0x0F]++, g_rbMeter[b[0] & 0x0F] = b[2];
    if (!meter) {
        std::lock_guard<std::mutex> l(g_ledLock);
        g_led[b[0] << 8 | b[1]] = b[2];
    }
    if ((b[0] & 0xF0) == 0x90 && (b[0] & 0x0F) <= 3 && b[1] == N_ISOLATOR) g_isolator[b[0] & 0x0F] = b[2] != 0;
    // a deck 1/2 pad mode rekordbox switched to (its answer to the button, or a mode picked on screen)
    if ((b[0] == 0x90 || b[0] == 0x91) && isPadModeButton(b[1]) && b[2]) g_padModeButton[b[0] & 1] = b[1];
    uint8_t st = b[0], n = b[1];
    if (duo() && (st & 0xF0) == 0x90 && ((st & 0x0F) == 4 || (st & 0x0F) == 5) && (n < N_FX_CHANNEL || n >= N_FX_CHANNEL + 4)) {
        // the beat FX lights: its own FX unit's, on both channels (which one lights may depend on its CH SELECT)
        if ((st & 0x0F) - 4 != unit) return;
        logMessage("out", b, 3);
        for (uint8_t to : {0x94, 0x95}) b[0] = to, orig(out, copy);
        return;
    }
    if (!route(unit, st, n)) {
        if (!meter) logMessage("out", b, 3, " (hidden)");
        else if (g_log && nowSeconds() < g_meterLogUntil) logf("flx4: meter rb %02X %02X hidden", b[0], b[2]);
        return;
    }
    if (!meter) logMessage("out", b, 3);
    else if (g_log && nowSeconds() < g_meterLogUntil) logf("flx4: meter rb %02X %02X -> %02X", b[0], b[2], st);
    b[0] = st, b[1] = n;
    orig(out, copy);
}
extern "C" void rbm_hook_midi_send1(void* out, const MidiMessage& m) { sendRouted(RBM_ORIG(midi_send1, SendFn), out, m); }
extern "C" void rbm_hook_midi_send2(void* out, const MidiMessage& m) { sendRouted(RBM_ORIG(midi_send2, SendFn), out, m); }
#ifndef _WIN32
// (On Windows send1 and send3 are one call, in MidiOutputHelper's helper at 0x1424be460, and send1 has its site: send3
// has none there. Its name is kept out of tools/win/hookmods.py's text scan by the asm label, or flx4 would count as
// half-hooked. All four hooks' originals are sendMessageNow.)
extern "C" void flx4_send3(void* out, const MidiMessage& m) __asm__("_rbm_hook_midi_send3");
extern "C" void flx4_send3(void* out, const MidiMessage& m) { sendRouted(RBM_ORIG(midi_send1, SendFn), out, m); }
#endif
extern "C" void rbm_hook_midi_send4(void* out, const MidiMessage& m) { sendRouted(RBM_ORIG(midi_send4, SendFn), out, m); }

// Development: messages as if from the controller, and the on-screen mixer's components (see the top).
static void dumpComponent(void* c, int depth, int maxDepth) {
    JRect r = screenBounds(c);
    char text[64] = "";
    if (isA(c, "N4juce5LabelE")) {
        snprintf(text, sizeof text, " \"%s\"", memberString(A_labelText, c, false).c_str());
    } else if (isSlider(c)) snprintf(text, sizeof text, " value %d", sliderValue(c));
    logf("flx4: %*s%s %d,%d %dx%d%s%s", depth * 2, "", className(c), r.x, r.y, r.w, r.h, showing(c) ? "" : " (hidden)", text);
    if (depth < maxDepth)
        for (int i = 0, n = numChildren(c); i < n; i++) dumpComponent(child(c, i), depth + 1, maxDepth);
}
static void devTools() {
    std::string inject = cfgStr("flx4_inject");
    if (!inject.empty() && g_dev) {
        setCfg("flx4_inject", "");
        for (size_t at0 = 0; at0 < inject.size();) {
            size_t end = inject.find(',', at0);
            std::string one = inject.substr(at0, end == std::string::npos ? std::string::npos : end - at0);
            unsigned a, b, c;
            void* dev = g_dev;  // ("2:93 1E 7F": from the second FLX4)
            if (one.rfind("2:", 0) == 0) one.erase(0, 2), dev = g_devs[1];
            if (dev && sscanf(one.c_str(), "%x %x %x", &a, &b, &c) == 3) {
                MidiMessage m = message(a, b, c);
                logMessage("in (injected)", m.inl, 3);
                // as from the controller, through the mod: on the MIDI thread's path, else the main thread's (as inject)
                if (!rbm_hook_midi_in(dev, m)) at<void (*)(void*, MidiMessage&)>(A_midiInData)(dev, m);
            }
            if (end == std::string::npos) break;
            at0 = end + 1;
        }
    }
    // "move <src> <dst>" (decks 1-4): as the gesture, with the decks named; "move": what is available; "toast <side> <title>[|<detail>]".
    std::string cmd = devCommand("flx4");
    if (!cmd.empty()) {
        int a = 0, b = 0;
        if (sscanf(cmd.c_str(), "move %d %d", &a, &b) == 2) {
            if (a < 1 || a > 4 || b < 1 || b > 4 || a == b) logf("flx4: command: move takes two different decks, 1-4");
            else beginMove(a - 1, b - 1);
        } else if (cmd.rfind("toast ", 0) == 0) {  // "toast <side 0/1> <title>[|<detail>]": a toast as the moves show (its drawing)
            int side = atoi(cmd.c_str() + 6) & 1;
            size_t at0 = cmd.find(' ', 6), bar = cmd.find('|');
            std::string title = at0 == std::string::npos ? "TOAST" : cmd.substr(at0 + 1, bar == std::string::npos ? std::string::npos : bar - at0 - 1);
            flx4ui::toast(side, title, bar == std::string::npos ? "" : cmd.substr(bar + 1), side);
            logf("flx4: toast on the %s side: %s", side ? "right" : "left", title.c_str());
        } else if (cmd == "move") {
            logf("flx4: move: %s, %s", flx4move::available() ? "available" : "not available in this rekordbox", flx4move::running() ? "running" : "not running");
        } else {
            logf("flx4: unknown command '%s' (move [<src> <dst>], toast <side> <title>)", cmd.c_str());
        }
    }
    if (cfgInt("flx4_dump", 0)) {
        setCfg("flx4_dump", "0");
        void* main = at<void* (*)()>(A_mainComponent)();
        void* panel = main ? findComponent(main, "17MixerControlPanel") : nullptr;
        if (panel) dumpComponent(panel, 0, 4);
    }
}

// The FLX4's mapping is made (MidiMap::create -> its constructor): jog processors for decks 3/4 too.
namespace {
struct DeviceVariant {  // djplay::DeviceVariant, as the constructor uses it
    void* vtable;
    int type;           // +0x08, 0: none
    int pad0;
    bool b;             // +0x10, the value, for a bool
    uint8_t pad[7];
    uint8_t block[16];  // +0x18, juce::MemoryBlock
};
static_assert(offsetof(DeviceVariant, b) == 0x10 && offsetof(DeviceVariant, block) == 0x18, "DeviceVariant layout");
}  // namespace
static void addJogDecks(char* map) {
    using Perf = void**;  // IControllerPerformanceProcessor (vtable: [1] resolution(int), [3] vinyl(bool))
    for (int s = 2; s < 4; s++) {
        int deck = s + 1;
        if (*(void**)(map + O_jogScratch + 8 * s) || *(void**)(map + O_jogSearch + 8 * s)) continue;
        for (int search = 0; search < 2; search++) {
            void* proc = ::operator new(0xc0);
            StrArg name(search ? "@JogSearch" : "@JogScratch");
#ifdef _WIN32
            const double kScratchSpeed = 2.1;  // (the Windows constructor's own; the mac's is 2.4)
#else
            const double kScratchSpeed = 2.4;
#endif
            void* perf = search ? at<void* (*)(int, int, int, int)>(A_scanProcessor)(deck, 1, 10, 0)
                                : at<void* (*)(int, double, double, int)>(A_timeStampProcessor)(deck, 1.0, kScratchSpeed, 3);
            at<void (*)(void*, int, JStr*, void*)>(A_jogProcessor)(proc, deck, name.get(), perf);
            *(void**)(map + (search ? O_jogSearch : O_jogScratch) + 8 * s) = proc;
            Perf p = *(Perf*)((char*)proc + O_jogPerf);
            ((void (*)(Perf, int))(*(void***)p)[1])(p, kJogResolution);
            if (search) continue;
            // VINYL (scratch when the jog's top is touched), as set for the deck: what the constructor does for 1/2
            alignas(16) uint8_t comp[0x400] = {};
            StrArg unit("@JogScratch");
            at<void (*)(void*, int, JStr*, bool)>(A_deviceComponent)(comp, deck, unit.get(), true);
            DeviceVariant v{};
            v.vtable = (void*)(A_variantVtable + g_slide);
            at<void (*)(void*)>(A_memoryBlock)(v.block);
            at<void (*)(void*, int, void*, const void*, DeviceVariant*)>(A_getProperty)(comp, *(int*)(comp + 8), comp + 0x10, (void*)(A_vinylId + g_slide), &v);
            if (v.type) ((void (*)(Perf, bool))(*(void***)p)[3])(p, v.b);
            logf("flx4: deck %d jog processors made (vinyl %s)", deck, v.type ? (v.b ? "on" : "off") : "unset");
            v.vtable = (void*)(A_variantVtable + g_slide);
            at<void (*)(void*)>(A_memoryBlockDtor)(v.block);
            at<void (*)(void*)>(A_deviceComponentDtor)(comp);
        }
    }
}
// MidiMap's children, a std::deque<DeviceObject*>: libc++'s (map split buffer, start, size) on the mac; on Windows
// MSVC's (container proxy, map, mapsize, myoff, mysize: 0x28 bytes, as rekordbox's own inline push_back in the
// MidiMapDDJFLX4 constructor shows), which is what <deque> is when compiled here.
static void pushChild(char* map, void* unit) {
#ifdef _WIN32
    static_assert(sizeof(std::deque<void*>) == 0x28, "MSVC deque layout (proxy, map, mapsize, myoff, mysize)");
    ((std::deque<void*>*)(map + O_mapChildStart - 0x18))->push_back(unit);
#else
    ((std::deque<void*>*)(map + O_mapChildStart - 0x20))->push_back(unit);
#endif
}
static void addUnits(char* map) {
    for (int deck = 3; deck <= 4; deck++)
        for (const char* name : {"@LoopInCDJ", "@LoopOutCDJ", "@JogPause"}) {
            void* unit = ::operator new(0xb8);
            StrArg n(name);
            at<void (*)(void*, int, JStr*, bool)>(A_deviceUnit)(unit, deck, n.get(), true);
            at<void (*)(void*)>(A_enter)(map + O_mapLock);
            (*(void (**)(void*, void*))(*(char**)unit + V_setParent))(unit, map);  // DeviceObject::setParent
            *(uint8_t*)((char*)unit + 0x1c) = 1;  // (same on Windows: the constructor's own units do this after setParent)
            pushChild(map, unit);  // deleted with the map
            at<void (*)(void*)>(A_exit)(map + O_mapLock);
        }
    logf("flx4: decks 3/4 loop and jog pause units made");
}
// Returns the map: an MSVC constructor returns this, and MidiMap::create uses it (a void hook left rax clobbered there,
// so rekordbox got a bad map and dropped the controller on Windows, even with the mod off).
extern "C" void* rbm_hook_flx4_map(void* map, int id, void* name) {
    RBM_ORIG(flx4_map, void (*)(void*, int, void*))(map, id, name);
    if (g_on) {
        addJogDecks((char*)map);
        addUnits((char*)map);  // after the jog processors: @JogPause uses them
    }
    return map;
}

// The level meters of decks 3/4: rekordbox computes them (ChannelLevelDeviceUnit) but its FLX4 support sends only
// those of channels 1/2 (MidiMapDDJFLX4::eventAbsoluteValueChangedDelegate), so the mod sends a side's while it
// shows deck 3 or 4, converted as that function does: whole dB (from hundredths), then one value per lit LED.
// A side's meter is its deck's, with flx4_mixer=fixed too (the meter follows the deck select, not the strip).
static uint8_t meterValue(float db) {
    double hundredths = std::clamp((double)db * 100, (double)INT_MIN, (double)INT_MAX);  // as ChannelLevelDeviceUnit (silence: -FLT_MAX)
    int whole = (int)floorf((int)hundredths * 0.01f);
    if (whole > -7) return 127;
    if (whole < -52) return 0;
    return whole >= -7 ? 120 : whole >= -13 ? 101 : whole >= -22 ? 87 : whole >= -37 ? 65 : 43;  // rekordbox's table (-52..-7 dB)
}
static void sendMeters() {  // main thread, every 30 ms (as rekordbox's meters)
    static int last[4] = {-1, -1, -1, -1}, since[4];
    for (int side = 0; side < 4; side++) {
        int d = g_side[side].deck;
        if (g_on && g_outputs[side >> 1] && g_meterResend[side].exchange(0)) {  // just switched: the new deck's level now
            last[side] = meterValue(channelDb(d)), since[side] = 0;
            sendOut(side, 0xB0 | (side & 1), 0x02, (uint8_t)last[side]);
            continue;
        }
        if (!g_on || !g_outputs[side >> 1] || d < 2) {
            last[side] = -1;
            continue;
        }
        int v = meterValue(channelDb(d));
        if (v == last[side] && ++since[side] < 16) continue;  // on change, and twice a second anyway
        last[side] = v, since[side] = 0;
        sendOut(side, 0xB0 | (side & 1), 0x02, (uint8_t)v);
    }
}
static void updateTempoGauge(int side);
static void startMeters() {
    static bool started;
    if (started) return;
    started = true;
    plat::everyOnMain(0.03, [] {
        sendMeters();
        for (int side = 0; side < 4; side++) updateTempoGauge(side);
    });
}

// Each deck's tempo as a tempo fader MSB, for pickup (tick). A tempo fader that has picked its deck up lets go again
// when the deck's tempo moved by other means since the fader last set it (BEAT SYNC, a track loaded, the screen).
static void updateTempo() {
    void* e = engine();
    for (int d = 0; d < 4; d++) {
        int msb = -1;
        float pct = 0;
        bool beyond = false;
        // (the ± range is the deck's setting, also without a track: read for every deck, for the toast)
        void* player = e && d < deckCount() ? at<void* (*)(int)>(A_getUiPlayer)(d) : nullptr;
        int range = player ? *(const int*)((const char*)player + O_tempoRange) : 0;
        if (range > 0 && deckLoaded(d)) {
            pct = at<float (*)(void*, int)>(A_getTempo)(e, d);
            double v = 8192 + pct * 8191.0 / range;
            msb = (int)std::clamp(std::floor(v / 128), 0.0, 127.0);
            beyond = v < -64 || v > 16383 + 64;  // (more than half a fader step past an end)
        }
        g_tempoBeyond[d] = beyond;
        int master = e && at<bool (*)(void*)>(A_existMaster)(e) ? at<int (*)(void*)>(A_getMaster)(e) : -1;
        g_tempoFollows[d] = e && d < deckCount() && master != d && A_isSync && at<bool (*)(void*, int)>(A_isSync)(e, d);
        g_tempoAt[d] = msb;
        g_tempoPct[d] = pct, g_tempoRange[d] = range;
    }
    for (int side = 0; side < sides(); side++) {
        Side& s = g_side[side];
        int d = s.deck, sent = g_tempoSent[d], cur = g_tempoAt[d];
        // (a tempo past the fader's end reads as that end: let go there too, or a fader resting at its end kept the deck)
        if (sent < 0 || cur < 0 || (abs(sent - cur) <= 1 && !g_tempoBeyond[d]) || nowSeconds() - g_tempoSentAt[d] < 0.5) continue;
        for (uint8_t cc : {0x00, 0x05}) {
            if (!s.engaged[cc].exchange(false)) continue;
            logf("flx4: deck %d's tempo moved without its fader (%d -> %d): the fader picks it up again", d + 1, sent, cur);
        }
        g_tempoSent[d] = cur;  // (once)
    }
}

// The side's tempo gauge (main thread, every 30 ms): while its tempo fader is held back and moving, where the fader is
// and where the deck's tempo is on the fader's travel, so it is clear where to move it; a moment in blue once it has
// picked up. Only atomics are read until a gauge is due. (g_lastValue belongs to the MIDI thread: g_tempoLastSent is
// its copy for the main thread.)
static void updateTempoGauge(int side) {
    Side& s = g_side[side];
    double now = nowSeconds(), movedAt = s.tempoMovedAt, caughtAt = s.tempoCaughtAt;
    int cc = s.tempoCC, pos = s.phys[cc];
    bool held = devOf(side) && !s.engaged[cc] && pos >= 0 && now - movedAt < kTempoHold;
    bool caught = devOf(side) && now - caughtAt < kTempoCaught && caughtAt > movedAt;
    if ((!held && !caught) || g_tempoFollows[s.deck]) return flx4ui::setTempoGauge(side, {});
    int deck = s.deck;
    void* e = engine();
    void* player = e && deck < deckCount() ? at<void* (*)(int)>(A_getUiPlayer)(deck) : nullptr;
    int range = player ? *(const int*)((const char*)player + O_tempoRange) : 0;
    if (range <= 0 || pos < 0) return flx4ui::setTempoGauge(side, {});
    bool loaded = deckLoaded(deck);
    double pct = loaded ? at<float (*)(void*, int)>(A_getTempo)(e, deck) : 0, target;
    if (loaded) {  // where rekordbox maps it on the fader's 14 bit travel
        double v = pct * (pct > 0 ? 8191.0 : 8192.0) / range;
        target = (8192 + v) / 16383;
    } else {  // a deck without a track: what the fader last set it to stands in for its tempo (as pickup does)
        int last = g_tempoLastSent[deck][cc == 0x05];
        if (last < 0) return flx4ui::setTempoGauge(side, {});
        target = last / 127.0, pct = tempoPct(last, range);
    }
    const bool canWiden = flx4move::canSetTempoRange();
    double step = 0.5 / 127;
    flx4ui::TempoGauge g;
    g.shown = true, g.deck = deck, g.caught = caught && !held;
    g.beyond = target < -step || target > 1 + step;
    g.target = std::clamp(target, 0.0, 1.0);
    g.fader = g.caught ? g.target : pos / 127.0;
    g.title = fmt("TEMPO · DECK %d", deck + 1);
    g.deckText = loaded ? fmt("%.1f BPM\n%+.1f %%", deckBpm(deck, true), pct) : fmt("last set\n%+.1f %%", pct);
    g.faderText = fmt("fader\n%+.1f %%", tempoPct(pos, range));
    g.hint = g.caught ? "The fader has the tempo"
           : g.beyond ? fmt("Outside the fader's ±%d %% range%s", range, canWiden ? ":\nSHIFT + BEAT SYNC widens it" : "")
           : g.fader < g.target ? "Move the fader down ▼" : "Move the fader up ▲";
    flx4ui::setTempoGauge(side, g);
}

// Finds the controllers among rekordbox's devices: the one named as the setting says, and with flx4duo a second one of the
// same model (rekordbox's name for it ends in "-2").
static void forgetSide(Side& s) {  // where its knobs and faders are is not known any more
    s.shift = false;  // (g_isolator stays: rekordbox's own state)
    for (int i = 0; i < 128; i++)
        s.phys[i].store(-1, std::memory_order_relaxed), s.engaged[i].store(false, std::memory_order_relaxed), s.dropLsb[i].store(true, std::memory_order_relaxed);
    for (auto& row : s.held) for (auto& cell : row) cell.store(0, std::memory_order_relaxed);
    s.tempoMovedAt = s.tempoCaughtAt = 0;  // (the gauge goes)
}
static void copySideState(Side& dst, const Side& src) {  // unit 1 promoted to unit 0 while staying connected
    dst.deck.store(src.deck.load(std::memory_order_relaxed), std::memory_order_relaxed);
    dst.stems.store(src.stems.load(std::memory_order_relaxed), std::memory_order_relaxed);
    dst.shift.store(src.shift.load(std::memory_order_relaxed), std::memory_order_relaxed);
    dst.padMode.store(src.padMode.load(std::memory_order_relaxed), std::memory_order_relaxed);
    dst.tempoMovedAt.store(src.tempoMovedAt.load(std::memory_order_relaxed), std::memory_order_relaxed);
    dst.tempoCaughtAt.store(src.tempoCaughtAt.load(std::memory_order_relaxed), std::memory_order_relaxed);
    dst.tempoCC.store(src.tempoCC.load(std::memory_order_relaxed), std::memory_order_relaxed);
    for (int i = 0; i < 128; i++) {
        dst.phys[i].store(src.phys[i].load(std::memory_order_relaxed), std::memory_order_relaxed);
        dst.engaged[i].store(src.engaged[i].load(std::memory_order_relaxed), std::memory_order_relaxed);
        dst.dropLsb[i].store(src.dropLsb[i].load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 128; i++) dst.held[k][i].store(src.held[k][i].load(std::memory_order_relaxed), std::memory_order_relaxed);
}
// The decks each controller had (by its identifier), from when it was last one of those in use. When one of two is unplugged
// rekordbox lets go of both, and the one left comes back a moment later as a new device under the first one's name.
static std::map<std::string, std::array<int, 2>> g_decksOf;
static std::string g_devId[2];
static std::string idOf(void* output) {
    const char* id = output && O_outputId.ok ? *(const char**)((char*)output + O_outputId) : nullptr;
    return id ? id : "";
}
static void adoptLever(int u, void* dev) {  // what the controller said of its lever before it was known here
    if (!dev || !g_hasEarlyLever.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> l(g_earlyLock);
    auto it = g_earlyLever.find(dev);
    if (it == g_earlyLever.end()) return;
    for (int i = 0; i < 4; i++) if (it->second[i] >= 0) g_fxLever[u][i / 2][i % 2] = it->second[i] > 0;
    g_earlyLever.erase(it);
    if (g_earlyLever.empty()) g_hasEarlyLever.store(false, std::memory_order_release);
}
static void pruneEarlyLevers(const std::vector<void*>& present) {
    if (!g_hasEarlyLever.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> l(g_earlyLock);
    for (auto it = g_earlyLever.begin(); it != g_earlyLever.end();) {
        bool alive = std::find(present.begin(), present.end(), it->first) != present.end();
        it = alive ? std::next(it) : g_earlyLever.erase(it);
    }
    if (g_earlyLever.empty()) g_hasEarlyLever.store(false, std::memory_order_release);
}
static void* outputOf(void* dev) {
    void* helper = dev ? *(void**)((char*)dev + O_outHelper) : nullptr;
    return helper ? *(void**)((char*)helper + O_output) : nullptr;
}
static void findControllers() {
    std::string want = opt::device.text();
    const bool two = g_duoOn.load(std::memory_order_relaxed);
    std::vector<void*> present;
    std::map<void*, std::string> nameOf;
    char* dm = (char*)at<void* (*)(uintptr_t)>(A_deviceManagerGet)(A_deviceManager + g_slide);
    static bool once;
    if (!once) once = true, logf("flx4: looking for %s%s (device manager %s)", want.c_str(), two ? ", up to two" : "", dm ? "found" : "missing");
    g_deviceManager = dm;
    if (dm) {
        at<void (*)(void*)>(A_enter)(dm + O_unitsLock);
#ifdef _WIN32
        // (MSVC's std::map is {head, size}; the key a 32-byte std::string at the node + 0x20: both as connectMidiDevice's lookup reads it)
        static_assert(sizeof(std::map<std::string, void*>) == 16 && sizeof(std::string) == 32, "MSVC map / string layout");
#endif
        std::string names;
        auto& units = *(std::map<std::string, void*>*)(dm + O_units);
        for (auto& [name, unit] : units) {  // (sorted: the plain name comes before "-2")
            if (unit && (name == want || (two && flx4duo::sameModel(name, want)))) present.push_back(unit), nameOf[unit] = name;
            names += (names.empty() ? "'" : ", '") + name + "'";
        }
        size_t count = units.size();
        at<void (*)(void*)>(A_exit)(dm + O_unitsLock);
        pruneEarlyLevers(present);
        static std::string lastNames = "?";
        if (present.empty() && names != lastNames) logf("flx4: no %s among rekordbox's %zu devices: %s", want.c_str(), count, names.empty() ? "none" : names.c_str());
        lastNames = names;
    }
    void* now[2] = {g_devs[0].load(std::memory_order_acquire), g_devs[1].load(std::memory_order_acquire)};
    flx4duo::Units next = flx4duo::assign(now, present);
    if (next.dev[0] == now[0] && next.dev[1] == now[1]) return;
    const bool wasDuo = duo(), isDuo = next.dev[1] != nullptr;

    for (int u = 0; u < 2 && two; u++)
        if (now[u] && !g_devId[u].empty()) g_decksOf[g_devId[u]] = {g_side[2 * u].deck, g_side[2 * u + 1].deck};
    // Out of use first: until the new ones are set below, their messages go to rekordbox as they are.
    for (int u = 0; u < 2; u++)
        if (next.dev[u] != now[u]) {
            g_devs[u].store(nullptr, std::memory_order_release);
            g_outputs[u].store(nullptr, std::memory_order_release);
        }
    if (next.moved) {  // the first was unplugged: the second goes on alone, keeping its decks and control state
        for (int c = 0; c < 2; c++) copySideState(g_side[c], g_side[2 + c]);
        for (int fx = 0; fx < 2; fx++)
            for (int c = 0; c < 2; c++) g_fxLever[0][fx][c] = g_fxLever[1][fx][c].load();
        g_crossfader.moved();
    }
    static bool connectedBefore;
    if (!connectedBefore) g_side[0].deck = 0, g_side[1].deck = 1;
    // Each side's deck and STEMS pads (g_deckStems, g_padModeButton) are kept while the FLX4 is gone (a loose
    // cable mid-set): a reconnected side goes back to its deck.
    for (int u = 0; u < 2; u++) {
        if (next.dev[u] == now[u]) continue;
        if (!(u == 0 && next.moved)) {
            forgetSide(g_side[2 * u]), forgetSide(g_side[2 * u + 1]);
            g_crossfader.forget(u);
            for (int fx = 0; fx < 2; fx++)
                for (int c = 0; c < 2; c++) g_fxLever[u][fx][c] = false;
        }
        g_devName[u] = next.dev[u] ? nameOf[next.dev[u]] : "";
        g_devId[u] = idOf(outputOf(next.dev[u]));
        adoptLever(u, next.dev[u]);
    }
    auto known = [&](int u) { auto it = g_decksOf.find(g_devId[u]); return g_devId[u].empty() || it == g_decksOf.end() ? nullptr : &it->second; };
    if (isDuo) {  // fixed pairs: each the one it had, else the first keeps the pair it is on
        bool swapped = g_side[0].deck >= 2 && g_side[1].deck >= 2;
        if (next.dev[0] != now[0]) {
            if (auto* had = known(0); had && ((*had)[0] >= 2) == ((*had)[1] >= 2)) swapped = (*had)[0] >= 2;
            else if (auto* other = known(1); other && ((*other)[0] >= 2) == ((*other)[1] >= 2)) swapped = (*other)[0] < 2;
        }
        for (int side = 0; side < 4; side++) {
            Side& s = g_side[side];
            int to = flx4duo::pairDeck(side, swapped), from = s.deck;
            if (from != to || mixerDeck(side) != to) {  // (the first one goes on playing meanwhile: selectDeck comes in a second)
                s.switching = true;
                if (s.shift && from != to && devOf(side)) inject(devOf(side), 0x90 | from, N_SHIFT, 0x00), inject(devOf(side), 0x90 | to, N_SHIFT, 0x7F);
                s.deck = to;
                for (int cc = 0; cc < 128; cc++) s.dropLsb[cc].store(true, std::memory_order_relaxed), s.engaged[cc].store(false, std::memory_order_relaxed);
            }
            s.stems = g_deckStems[to].load();
        }
        g_mixerFollows.store(true, std::memory_order_release);
        for (Side& s : g_side) s.switching = false;
    } else if (two && next.dev[0] && next.dev[0] != now[0] && !next.moved) {  // one, back (or left over): the decks it had
        if (auto* had = known(0))
            for (int c = 0; c < 2; c++) g_side[c].deck = (*had)[c], g_side[c].stems = g_deckStems[(*had)[c]].load();
    }
    for (int u = 0; u < 2; u++) {
        if (next.dev[u] == g_devs[u].load(std::memory_order_acquire)) continue;
        g_outputs[u].store(outputOf(next.dev[u]), std::memory_order_release);
        g_devs[u].store(next.dev[u], std::memory_order_release);
        adoptLever(u, next.dev[u]);  // (once more: said since)
    }
    const bool found = g_dev.load(std::memory_order_acquire) != nullptr;
    if (isDuo) logf("flx4: two connected: %s on decks %d/%d, %s on decks %d/%d", g_devName[0].c_str(), g_side[0].deck + 1, g_side[1].deck + 1, g_devName[1].c_str(), g_side[2].deck + 1, g_side[3].deck + 1);
    else logf("flx4: %s %s%s", found ? g_devName[0].c_str() : want.c_str(), wasDuo && found ? "is the only one now" : found ? "connected" : "gone", found && connectedBefore ? fmt(" again (left side on deck %d%s, right on deck %d%s)",
         g_side[0].deck + 1, g_side[0].stems ? " STEMS" : "", g_side[1].deck + 1, g_side[1].stems ? " STEMS" : "").c_str() : "");
    if (found && (connectedBefore || isDuo))
        // The controller starts on decks 1/2 with its pads in HOT CUE, and rekordbox's FLX4 support sends decks 1/2's
        // state when it connects (and the CH SELECT lever reaches rekordbox unrouted before this): once that is
        // done, each side is selected again on its deck, as SHIFT + PLAY would (LEDs, pads, mixer channel, beat FX).
        plat::onMainAfter(1.0, [a = g_devs[0].load(std::memory_order_acquire), b = g_devs[1].load(std::memory_order_acquire), wasDuo] {
            if (g_devs[0].load(std::memory_order_acquire) != a || g_devs[1].load(std::memory_order_acquire) != b || !g_on) return;
            for (int side = 0; side < sides(); side++) selectDeck(devOf(side), side, g_side[side].deck, false);
            if (duo()) {
                setFourDeckLayout(true);
                flx4ui::toast(0, "TWO FLX4s", fmt("First: decks %d and %d · second: decks %d and %d\nSHIFT + PLAY swaps them", g_side[0].deck + 1, g_side[1].deck + 1, g_side[2].deck + 1, g_side[3].deck + 1));
            } else {
                flx4ui::toast(0, wasDuo ? "ONE FLX4" : "FLX4 RECONNECTED", fmt("Left side: deck %d%s · right side: deck %d%s", g_side[0].deck + 1, g_side[0].stems ? " (STEMS)" : "",
                                                         g_side[1].deck + 1, g_side[1].stems ? " (STEMS)" : ""));
            }
        });
    if (found) connectedBefore = true;
}

static void init() {
    g_duoOn.store(provided("flx4duo.pairs") != nullptr, std::memory_order_relaxed);
    for (Side& s : g_side)
        for (int cc = 0; cc < 128; cc++) s.dropLsb[cc].store(true, std::memory_order_relaxed);
}

static void tick() {
    g_log = opt::log.integer() != 0;
    g_duoOn.store(provided("flx4duo.pairs") != nullptr, std::memory_order_relaxed);
    g_stemsOn = at<bool (*)(void*)>(A_stemsEnabled)(nullptr);
    findControllers();
    const bool wantFollows = duo() || opt::mixer.text() != "fixed";
    if (g_mixerFollows.exchange(wantFollows, std::memory_order_acq_rel) != wantFollows) {
        // Switching between following decks and fixed 1/2: disengage mixer controls on sides that aren't on their fixed channel.
        for (int side = 0; side < sides(); side++) {
            if (g_side[side].deck == (side & 1)) continue;
            for (int c = 0; c < C_COUNT; c++) {
                uint8_t cc = physicalCC(side, c);
                g_side[side].engaged[cc].store(false, std::memory_order_relaxed);
                g_side[side].dropLsb[cc].store(true, std::memory_order_relaxed);
            }
        }
    }
    updateMixer();
    updateLoops();
    if (g_dev) updateTempo();
    if (g_dev) startMeters();
    if (g_log) {
        static int ticks;
        if (++ticks % 50 == 0 && (g_meters[0] || g_meters[1] || g_meters[2] || g_meters[3]))
            logf("flx4: level meters in 5 s: ch1 %d ch2 %d ch3 %d ch4 %d", g_meters[0].exchange(0), g_meters[1].exchange(0), g_meters[2].exchange(0), g_meters[3].exchange(0));
    }
    devTools();
    static int n;
    if (opt::meterlog.integer() && ++n % 5 == 0) {  // development: levels, rekordbox's meters and the mod's, TRIM
        char line[256] = "";
        for (int ch = 0; ch < 4; ch++) {
            size_t len = strlen(line);
            float db = channelDb(ch);
            snprintf(line + len, sizeof line - len, " ch%d %.1fdB rb %d mod %d trim %d |", ch + 1, std::max(db, -99.f), g_rbMeter[ch].load(), meterValue(db), g_onScreen[ch][C_TRIM].load());
        }
        logf("flx4: meters%s", line);
    }
}

// The window's sidebar area this mod is shown in (core/settings.h: the first declaration of an area counts).
namespace { const rbm::settings::Area kArea{"controller", "Hardware",
    "The DDJ-FLX4 and other MIDI controllers.",
    "<rect x=\"2\" y=\"3\" width=\"12\" height=\"10\" rx=\"1.5\"/><path d=\"M5.5 5.5v5M10.5 5.5v5M4.3 8.6h2.4M9.3 6.8h2.4\"/>", 60}; }

RBM_MOD({.name = "flx4", .init = init, .tick = tick, .enabled = &g_on,
         .title = "DDJ-FLX4",
         .about = "Four decks and stems on a DDJ-FLX4, on SHIFT combinations the controller doesn't use itself.",
         .area = "controller", .order = 10, .live = true});
