// cleanload: resets muted stems and key shift when loading a fresh track onto a deck, so you never
// accidentally drop the next track with Vocals muted or Key Shift stuck at +2 st from the last mix.
// Instant Doubles still preserve the source deck's stem mutes (rekordbox copies them right after).
//   config: cleanload=0 to disable
//           cleanload_stems=1     unmute all stems on load
//           cleanload_key=1       reset Key Shift semitones to 0 on load
//           cleanload_keysync=0   turn off Key Sync on load
#include "../core/rbmod.h"

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting stems{"cleanload_stems", true, {.label = "Unmute all stems when loading a track"}};
const Setting key{"cleanload_key", true, {.label = "Reset Key Shift to 0 when loading a track"}};
const Setting keySync{"cleanload_keysync", false, {.label = "Turn off Key Sync when loading a track"}};
}  // namespace opt

static volatile bool g_on = true;

#ifndef _WIN32
static const Addr A_getDjSystem{"__ZNK8djengine10DjEngineIF11getDjSystemEv"};
static const Addr A_getPlayerControl{"__ZNK8DjSystem16getPlayerControlEi"};
static const Addr A_partModel{"__ZN6rbxfrm9audiopart9AudioPart17getAudioPartModelEv"};
static const Addr A_partNum{"__ZN6rbxfrm9audiopart9AudioPart15getAudioPartNumENS0_5MODELE"};
static const Addr A_resetPlayKey{"__ZN8djengine10DjEngineIF12resetPlayKeyENS_15EnPlayerChannelE"};
static const Addr A_setKeySync{"__ZN8djengine10DjEngineIF10setKeySyncENS_15EnPlayerChannelEb"};

// PlayerControl::setPartMuteState(part, bool mute) vtable slot (+0x298), verified in UiPlayer::eventLoadFile.
static const size_t V_setPartMute = 0x298;
#endif

// windows-optional: cleanload_clear
// Hook on UiPlayer::eventLoadFile -> DjEngineIF::clearActiveLoops(EnPlayerChannel ch).
extern "C" void rbm_hook_cleanload_clear(void* eng, int ch) {
    RBM_ORIG(cleanload_clear, void (*)(void*, int))(eng, ch);
#ifndef _WIN32
    if (!g_on || !eng || ch < 0 || ch >= 4) return;
    if (opt::stems.integer()) {
        void* sys = at<void* (*)(void*)>(A_getDjSystem)(eng);
        void* pc = sys ? at<void* (*)(void*, int)>(A_getPlayerControl)(sys, ch) : nullptr;
        if (pc) {
            int model = at<int (*)()>(A_partModel)();
            int n = at<int (*)(int)>(A_partNum)(model);
            if (n > 0 && n <= 8) {
                void** vt = *(void***)pc;
                auto setMute = (void (*)(void*, int, bool))vt[V_setPartMute / 8];
                for (int p = 0; p < n; p++) setMute(pc, p, false);
            }
        }
    }
    if (opt::key.integer())
        at<void (*)(void*, int)>(A_resetPlayKey)(eng, ch);
    if (opt::keySync.integer())
        at<void (*)(void*, int, bool)>(A_setKeySync)(eng, ch, false);
#endif
}

RBM_MOD({.name = "cleanload", .enabled = &g_on,
         .title = "Clean deck on load",
         .about = "Unmutes stems and resets Key Shift when a new track loads onto a deck (Instant Doubles keep their state).",
         .area = "decks", .order = 55, .untested = "win", .live = true});
