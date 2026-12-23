// outputsync: rekordbox plays to two devices at once, e.g. with PC MASTER OUT the master to Bluetooth speakers and the
// headphone cue to a controller. The two devices don't sound at the same moment: the Bluetooth speakers a tenth of a
// second or more after the controller, so the headphones run ahead of the speakers. This delays the quicker device's
// audio, so speakers and headphones line up, and offers a metronome on every output to tune that by ear.
// Bluetooth devices report their latency; the real delay is often longer, so it can be set by ear.
//   config: outputsync=0 to disable (Windows: off until outputsync=1, not yet run on a PC)
//           outputsync_lineup=1  the switch ("Line up speakers and headphones")
//           outputsync_offset=0  fine-tune in ms on top (+ = headphones later), the slider under that switch; there
//                                too a metronome switch: clicks on every output, to hear whether they line up
//           outputsync_ms=auto   auto: as the devices report; a number: delay the quicker device by that many ms
//                                (tune while listening to the speakers and headphones together; re-read live)
// This file: the settings, the delays worked out from the devices' latencies, the metronome's click, the status line.
// The devices themselves are the platform's:
//  - macOS (outputsync_mac.mm): Core Audio. rekordbox plays through its own aggregate device (or, for some older
//    controllers, its own combination of two Core Audio devices); the delay is applied in each device's IO callback.
//    Also there: the mod's row on rekordbox's own Preferences > Audio page, drift compensation, the clocks log and the
//    Refresh audio devices button.
//  - Windows (outputsync_win.cpp): rekordbox's own two-device combiner (rb::AudioIODeviceCombiner), which PC MASTER
//    OUT uses with a controller such as the DDJ-FLX4 (WASAPI) and the PC's speakers (Windows Audio); the delay is
//    applied in the callback of each device in it. The settings are on rekordbox's Audio page in the platendoos
//    Preferences window.
#include "outputsync.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace rbm;

namespace outputsync {

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting lineup{"outputsync_lineup", true, {.label = "Line up speakers and headphones", .help = "Delays the quicker device so both sound at the same moment."}};
const Setting offset{"outputsync_offset", 0, {.label = "Fine-tune", .help = "To the right the headphones play later, to the left earlier.", .unit = "ms", .min = -300, .max = 300, .step = 1, .slider = true, .needs = "outputsync_lineup"}};
const Setting ms{"outputsync_ms", "auto", {.label = "Delay to use", .help = "auto: what the devices report. A number: delay the quicker devices by that many milliseconds.", .advanced = true, .needs = "outputsync_lineup"}};
}  // namespace opt

volatile bool g_on = true;
volatile bool g_broken = false;
volatile bool g_lineUp = true;
volatile int g_offsetMs = 0;
volatile bool g_metronome = false;
bool g_metroWindow = false;
std::string g_planDesc;
bool g_canLineUp;

std::vector<double> delays(const std::vector<Part>& parts, bool lineUp, const std::string& setting, int offsetMs) {
    std::vector<double> d(parts.size(), 0.0);
    if (!lineUp || parts.empty()) return d;
    double ms = setting == "auto" || setting.empty() ? -1 : atof(setting.c_str());
    bool roles = std::any_of(parts.begin(), parts.end(), [](const Part& p) { return p.headphones; });
    if (roles) {
        // The headphones wait for the speakers (the slowest of the others).
        double speakers = 0;
        for (auto& p : parts)
            if (!p.headphones) speakers = std::max(speakers, p.latency);
        for (size_t i = 0; i < parts.size(); i++)
            if (parts[i].headphones) d[i] = (ms >= 0 ? ms / 1000 : speakers - parts[i].latency) + offsetMs / 1000.0;
    } else {
        // The faster ones wait for the slowest, plus the fine-tune offset.
        double slowest = 0;
        for (auto& p : parts) slowest = std::max(slowest, p.latency);
        for (size_t i = 0; i < parts.size(); i++)
            if (parts[i].latency != slowest) d[i] = (ms >= 0 ? ms / 1000 : slowest - parts[i].latency) + offsetMs / 1000.0;
    }
    // A negative result (the offset wants the headphones earlier than that) delays the others instead.
    double least = 0;
    for (double x : d) least = std::min(least, x);
    for (double& x : d) x -= least;
    return d;
}

float clickAt(double t) {
    double ph = fmod(t, 0.5);
    if (ph >= 0.04) return 0;
    bool one = fmod(t, 2.0) < 0.5;
    return (float)((one ? 0.6 : 0.4) * sin(2 * M_PI * (one ? 2400 : 1200) * ph) * exp(-ph / (one ? 0.009 : 0.006)));
}

// What runs now, in the settings window under the mod's settings: the devices, their latencies and the delay worked
// out from them (the automatic part, which the Fine-tune slider adds to).
static std::string statusLine() {
    if (g_broken) return "Not working with this rekordbox build: nothing is delayed.";
    if (g_planDesc.empty()) return "";
    if (!g_canLineUp) return "Now: rekordbox plays to one device, nothing to line up. Choose a second output (such as PC MASTER OUT on Bluetooth speakers) in rekordbox's Audio settings.";
    if (!g_lineUp) return "Now: two devices, nothing delayed (Line up is off).";
    std::string ms = opt::ms.text();
    return "Now: " + g_planDesc + ".\n" + (ms == "auto" || ms.empty() ? "The delay is worked out from the latencies the devices report; Fine-tune adds to it."
                                                                         : "The delay is the one set under More options (Delay to use), plus Fine-tune.");
}
static int g_statusLine = (settings::status("outputsync", &statusLine), 0);

}  // namespace outputsync

// macOS only: the hooks into rekordbox's Core Audio callback and its Preferences page (outputsync_mac.mm).
// windows-optional: output_sync prefs_audio_row

RBM_MOD({.name = "outputsync", .init = outputsync::platformInit, .tick = outputsync::platformTick, .enabled = &outputsync::g_on,
         .title = "Speakers and headphones",
         .about = "Lines up speakers and headphones when rekordbox plays to two devices, such as Bluetooth speakers and a controller.",
         .area = "decks", .order = 20, .untested = "win", .rekordboxPage = "Audio/Configuration", .live = true});
// The metronome in the platendoos Preferences window too (settings::liveSwitch): the same clicks as the Preferences
// row's switch (macOS), off again when that window closes or rekordbox goes back to one device.
static int g_live = (rbm::settings::liveSwitch({.mod = "outputsync", .id = "outputsync.metronome",
                                                .label = "Metronome on both, to tune by ear",
                                                .help = "Clicks on every output, every fourth higher: move Fine-tune until they sound as one.",
                                                .on = [] { return (bool)outputsync::g_metronome; },
                                                .set = [](bool on) {
                                                    using namespace outputsync;
                                                    g_metronome = on && g_canLineUp;
                                                    g_metroWindow = g_metronome;
                                                    metronomeShown(g_metronome);
                                                    rbm::logf("outputsync: metronome %s (the Preferences window)", g_metronome ? "on" : "off");
                                                },
                                                .why = [] { return outputsync::g_canLineUp ? "" : "rekordbox plays to one device now: nothing to line up."; }}),
                     0);
