// tidyui: a calmer rekordbox window — hides the "Free Plus" / plan upsell button in the top-right header,
// suppresses the floating advertisement banner, and silences trial/plan-upgrade nag dialogs. Purely visual
// decluttering (no licensing or feature gates are touched; My Page remains accessible from the menu bar).
//   config: tidyui=0 to disable
//           tidyui_plan=1   hide the plan / Free Plus button in the header (toggles live)
//           tidyui_ads=1    suppress the floating advertisement banner
//           tidyui_nags=1   suppress trial expiration / upgrade nag dialogs
#include "../core/rbmod.h"

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting plan{"tidyui_plan", true, {.label = "Hide the plan / Free Plus button in the header"}};
const Setting ads{"tidyui_ads", true, {.label = "Hide the floating ad banner", .restart = true}};
const Setting nags{"tidyui_nags", true, {.label = "Suppress trial and upgrade pop-up dialogs"}};
}  // namespace opt

static volatile bool g_on = true;

#ifndef _WIN32
static const Addr A_mainComponent{"__ZN13MainComponent11getInstanceEv"};
static const Addr A_setVisible{"__ZN4juce9Component10setVisibleEb"};
static const Addr A_isShowing{"__ZNK4juce9Component9isShowingEv"};
static const Offset O_planButton{0x630, "__ZN13MainComponent30updatePlanNameButtonAppearanceEv", "ldr x19", 0};

static bool g_hidPlan = false;

static void syncPlanButton() {
    if (!A_mainComponent || !A_setVisible || !A_isShowing) return;
    if (!g_on && !g_hidPlan) return;
    void* mc = at<void* (*)()>(A_mainComponent)();
    if (!mc) return;
    void* btn = *(void**)((char*)mc + O_planButton);
    if (!btn) return;
    bool wantHide = g_on && opt::plan.integer() != 0;
    bool vis = at<bool (*)(void*)>(A_isShowing)(btn);
    if (wantHide && vis) {
        at<void (*)(void*, bool)>(A_setVisible)(btn, false);
        if (!g_hidPlan) {
            g_hidPlan = true;
            logf("tidyui: hid the header plan button");
        }
    } else if (!wantHide && g_hidPlan && !vis) {
        at<void (*)(void*, bool)>(A_setVisible)(btn, true);
        g_hidPlan = false;
    }
}

static void tick() { syncPlanButton(); }
static void onDisable() { syncPlanButton(); }
#else
static void tick() {}
static void onDisable() {}
#endif

// windows-optional: tidyui_planUpdate tidyui_adInit tidyui_trialExp
extern "C" void rbm_hook_tidyui_planUpdate(void* mc) {
    RBM_ORIG(tidyui_planUpdate, void (*)(void*))(mc);
#ifndef _WIN32
    if (g_on || g_hidPlan) syncPlanButton();
#endif
}

extern "C" void rbm_hook_tidyui_adInit(void* mc) {
    if (g_on && opt::ads.integer()) {
        logf("tidyui: suppressed floating advertisement banner");
        return;
    }
    RBM_ORIG(tidyui_adInit, void (*)(void*))(mc);
}

extern "C" void rbm_hook_tidyui_trialExp(void* mc) {
    if (g_on && opt::nags.integer()) {
        logf("tidyui: suppressed trial expiration dialog");
        return;
    }
    RBM_ORIG(tidyui_trialExp, void (*)(void*))(mc);
}

RBM_MOD({.name = "tidyui", .tick = tick, .onDisable = onDisable, .enabled = &g_on,
         .title = "Calm header",
         .about = "Hides the Free Plus button, floating ad banner and trial upgrade pop-ups.",
         .area = "about", .order = 30, .untested = "win"});
