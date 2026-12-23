// pcmastervol: keep rekordbox's software master volume active when PC Master OUT is enabled.
// rekordbox disables software master volume for controllers with their own analog master output (e.g. DDJ-FLX4,
// DDJ-400) via DeviceDefs::isMasterVolumeEnabled(), even when PC Master OUT routes master audio through the computer's
// speakers ("rekordbox Aggregate Device" / Windows combiner). When disabled, MasterVolume::processBlock forces unity
// gain, the on-screen Master Level knob is greyed out, and MainComponent::eventAbsoluteValueChanged ignores the
// controller's physical MASTER LEVEL MIDI knob (B6 08 / B6 28 on DDJ-FLX4).
// Returning true from DeviceDefs::isMasterVolumeEnabled while SettingIF::isPCSpeakerSelected(dev) is true restores
// both the controller's physical MASTER LEVEL knob and the on-screen Master Level knob for PC Master OUT, and falls
// back to rekordbox's normal bypass as soon as PC Master OUT is turned off.
//   config: pcmastervol=0 to disable (takes effect live)
#include "../core/rbmod.h"

using namespace rbm;

#ifdef _WIN32
#define PART_OPT_ADDR , intptr_t(0), ""
#else
#define PART_OPT_ADDR
#endif

static volatile bool g_on = true;

static const Addr A_settingInstance{"__ZN6djplay9SettingIF11getInstanceEv" PART_OPT_ADDR};
static const Addr A_isPcSpeakerSelected{"__ZNK6djplay9SettingIF19isPCSpeakerSelectedERKN4juce6StringE" PART_OPT_ADDR};
static const Addr A_updateMixerVol{"__ZN6djplay9SettingIF24updateMixerVolumeSettingEv" PART_OPT_ADDR};

// windows-optional: pc_master_vol_setting pc_master_vol_action

static bool masterVolEnabled(const void* dev, bool orig) {
    if (orig || !g_on || !dev) return orig;
    if (!A_settingInstance || !A_isPcSpeakerSelected) return orig;
    void* setting = at<void* (*)()>(A_settingInstance)();
    if (setting && at<bool (*)(void*, const void*)>(A_isPcSpeakerSelected)(setting, dev)) {
        static bool logged;
        if (!logged) {
            logged = true;
            logf("pcmastervol: software master volume enabled while PC Master OUT is on");
        }
        return true;
    }
    return false;
}

extern "C" bool rbm_hook_pc_master_vol_setting(const void* dev) {
    bool orig = RBM_ORIG(pc_master_vol_setting, bool (*)(const void*))(dev);
    return masterVolEnabled(dev, orig);
}

extern "C" bool rbm_hook_pc_master_vol_action(const void* dev) {
    bool orig = RBM_ORIG(pc_master_vol_action, bool (*)(const void*))(dev);
    return masterVolEnabled(dev, orig);
}

static void tick() {
    static int lastOn = -1;
    int cur = g_on ? 1 : 0;
    if (lastOn == -1) { lastOn = cur; return; }
    if (cur == lastOn) return;
    lastOn = cur;
    if (A_settingInstance && A_updateMixerVol) {
        if (void* setting = at<void* (*)()>(A_settingInstance)())
            at<void (*)(void*)>(A_updateMixerVol)(setting);
    }
}

RBM_MOD({.name = "pcmastervol", .tick = tick, .enabled = &g_on,
         .title = "Master volume with PC Master OUT",
         .about = "Lets the controller's MASTER LEVEL knob (and the on-screen master knob) control volume while PC Master OUT is on.",
         .area = "controller", .order = 15, .untested = "win", .live = true});
