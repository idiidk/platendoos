// Runs mods/flx4.cpp's message handling against a stand-in rekordbox with one or two fake FLX4s: what reaches rekordbox
// from each, and what each gets back. Nothing of rekordbox runs, so it says nothing about how rekordbox itself behaves.
//   clang++ -std=c++20 -Wall -Wno-return-type-c-linkage -Wno-unused-function -o $TMPDIR/flx4_route_test tools/dev/flx4_route_test.cpp && $TMPDIR/flx4_route_test
#include "../../mods/flx4.cpp"
#include <cstdio>

// ---- the stand-ins ----------------------------------------------------------------------------
static bool t_two = true, t_verbose = false;
static std::vector<std::function<void()>> t_main;
static std::vector<std::string> t_rb, t_out[2];  // what reached rekordbox; what each controller got
alignas(16) static char t_dm[0x400];
struct Fake { alignas(16) char dev[0x800] = {}; alignas(16) char helper[0x400] = {}; alignas(16) char out[0x400] = {}; };
static Fake t_fake[2];
static std::string hex(const uint8_t* b) { char s[16]; snprintf(s, sizeof s, "%02X %02X %02X", b[0], b[1], b[2]); return s; }

namespace rbm {
intptr_t g_slide = 0;
Addr::Addr(const char* n, intptr_t p, const char* f) : name(n), plus(p), find(nullptr), file(f) {}
Addr::Addr(const char* n, uintptr_t (*fn)(), const char* f) : name(n), plus(0), find(fn), file(f) {}
Offset::Offset(size_t e, const char* fn, const char* k, int n, const char* f) : expected(e), fn(fn), kind(k), nth(n), x86Delta(0), file(f), value(e) {}
Offset::Offset(size_t e, const char* fn, const char* k, int n, X86, const char* f) : Offset(e, fn, k, n, f) {}
intptr_t thisDelta(const Addr&) { return 0; }
uintptr_t callSite(const char*, const char*, int) { return 0; }
uintptr_t adrpAddBefore(uintptr_t, int) { return 0; }
uintptr_t adrpAdd(const char*, int) { return 0; }
uintptr_t leaBefore(uintptr_t, int) { return 0; }
uintptr_t singleton(const char*, const char*) { return 0; }
const Addr kHookOrig[HK_COUNT] = {
#define HOOK(name, caller, nth, count, target, kind) {#name, intptr_t(0), ""},
#include "../../hooks.def"
#undef HOOK
};
JStr::JStr(const char* s) : text(strdup(s)) {}
JStr::~JStr() { free((void*)text); }
std::string cfgStr(const char*, const char* d) { return d; }
double cfgNum(const char*, double d) { return d; }
void setCfg(const char*, const std::string&) {}
std::string devCommand(const char*) { return ""; }
void logf(const char* f, ...) { if (!t_verbose) return; va_list a; va_start(a, f); vprintf(f, a), puts(""); va_end(a); }
static double t_now = 100;
double now() { return t_now; }
std::vector<Mod>& mods() { static std::vector<Mod> m; return m; }
void* provided(const char* n) { return t_two && !strcmp(n, "flx4duo.pairs") ? (void*)1 : nullptr; }
Setting::Setting(const char* k, Kind kind, std::string d, SettingAbout a, const char*) : key(k), kind(kind), def(std::move(d)), about(std::move(a)), mod("flx4") {}
Setting::Setting(const char* k, bool d, SettingAbout a, const char* f) : Setting(k, Kind{}, d ? "1" : "0", std::move(a), f) {}
Setting::Setting(const char* k, const char* d, SettingAbout a, const char* f) : Setting(k, Kind{}, d, std::move(a), f) {}
std::string Setting::text() const { return def; }
double Setting::number() const { return atof(def.c_str()); }
settings::Area::Area(const char* i, const char* t, const char* b, const char* c, int o) : id(i), title(t), blurb(b), icon(c), order(o) {}
void* findComponent(void*, ComponentPath&, const std::function<bool(void*)>&) { return nullptr; }
void* engine() { return nullptr; }
int deckCount() { return 4; }
bool deckLoaded(int) { return false; }
bool deckLoading(int) { return false; }
bool deckPlaying(int) { return false; }
double deckBpm(int, bool) { return 0; }
void deckUnload(int) {}
namespace plat {
void onMain(std::function<void()> f) { t_main.push_back(f); }
void onMainAfter(double, std::function<void()> f) { t_main.push_back(f); }
void everyOnMain(double, std::function<void()>) {}
bool isMainThread() { return true; }
}  // namespace plat
}  // namespace rbm
namespace flx4ui {
bool windowAvailable() { return false; }
void toast(int, const std::string&, const std::string&, int) {}
void setMixerMarks(const MixerMarks&) {}
void setTempoGauge(int, const TempoGauge&) {}
void setLoopLabel(int, const std::string&) {}
}  // namespace flx4ui
static std::function<void(bool, const std::string&)> t_moveDone;
namespace flx4move {
bool available() { return false; }
bool running() { return (bool)t_moveDone; }
void start(int, int, std::function<void(bool, const std::string&)> cb) { t_moveDone = std::move(cb); }
bool channel(int, float*) { return false; }
bool canSetTempoRange() { return false; }
void setTempoRange(int, int) {}
}  // namespace flx4move

static std::function<void()> t_during;  // something a controller does while rekordbox handles a message of the mod's
static bool rbIn(void*, MidiMessage& m) {
    t_rb.push_back(hex(m.bytes()));
    if (auto f = std::exchange(t_during, nullptr)) f();
    return true;
}
static void rbOut(void* out, const MidiMessage& m) { for (int u = 0; u < 2; u++) if (out == &t_fake[u].out) t_out[u].push_back(hex(m.inl)); }
static void* getDm(uintptr_t) { return t_dm; }
static void lockIt(void* l) { pthread_mutex_lock((pthread_mutex_t*)l); }
static void unlockIt(void* l) { pthread_mutex_unlock((pthread_mutex_t*)l); }
static void* none1(uintptr_t) { return nullptr; }
static void* none2(int) { return nullptr; }
static int four(void*) { return 1; }
static bool yes(int) { return true; }
static bool yesP(void*) { return true; }
template <class F> static void set(const Addr& a, F f) { a.value = (uintptr_t)f; }

// ---- helpers ----------------------------------------------------------------------------------
static int checks, failed;
static std::string list(const std::vector<std::string>& v) { std::string s; for (auto& x : v) s += (s.empty() ? "" : ", ") + x; return s; }
static void eq(int line, const char* what, const std::string& got, const std::string& want) {
    checks++;
    if (got != want) failed++, printf("FAILED line %d, %s: got [%s], want [%s]\n", line, what, got.c_str(), want.c_str());
}
static void pump() { for (int i = 0; i < 10 && !t_main.empty(); i++) { auto q = std::move(t_main); t_main.clear(); for (auto& f : q) f(); } }
static void clear() { t_rb.clear(), t_out[0].clear(), t_out[1].clear(); }
static auto& units() { return *(std::map<std::string, void*>*)(t_dm + O_units); }
static void plug(int u, const char* name) {
    *(const char**)(t_fake[u].dev + O_devName) = strdup(name);
    *(void**)(t_fake[u].dev + O_outHelper) = t_fake[u].helper;
    *(void**)(t_fake[u].helper + O_output) = &t_fake[u].out;
    *(const char**)(t_fake[u].out + O_outputId) = u ? "1002" : "1001";
    units()[name] = t_fake[u].dev;
}
static std::string from(int u, uint8_t a, uint8_t b, uint8_t c) {  // the controller sends this: what reaches rekordbox
    t_rb.clear(), t_now += 0.1;
    MidiMessage m = message(a, b, c);
    if (!rbm_hook_midi_in(t_fake[u].dev, m)) t_rb.push_back("main " + hex(m.bytes()));
    return list(t_rb);
}
static std::string to(int u, uint8_t a, uint8_t b, uint8_t c) {  // rekordbox sends this to it: what it gets
    t_out[0].clear(), t_out[1].clear();
    rbm_hook_midi_send1(&t_fake[u].out, message(a, b, c));
    return list(t_out[u]);
}
#define EQ(got, want) eq(__LINE__, #got, got, want)

int main(int argc, char**) {
    t_verbose = argc > 1;
    new (t_dm + O_unitsLock) pthread_mutex_t(PTHREAD_MUTEX_INITIALIZER);
    new (t_dm + O_units) std::map<std::string, void*>;
    set(A_deviceManagerGet, getDm), set(A_enter, lockIt), set(A_exit, unlockIt), set(A_stemsEnabled, yesP);
    set(A_engineGet, none1), set(A_getUiPlayer, none2), set(A_playerLayoutGet, getDm), set(A_getLayout, four), set(A_isDj4DeckLayout, yes);
    set(kHookOrig[HK_midi_in], rbIn);
    for (HookId h : {HK_midi_send1, HK_midi_send2, HK_midi_send3, HK_midi_send4}) set(kHookOrig[h], rbOut);

    // One FLX4, flx4duo on: as ever
    plug(0, "DDJ-FLX4");
    tick(), pump();
    EQ(from(0, 0x90, 0x0B, 0x7F), "90 0B 7F"), EQ(from(0, 0x90, 0x0B, 0), "90 0B 00");
    from(0, 0x90, 0x0E, 0x7F), pump();  // SHIFT + PLAY: the left side alone to deck 3
    EQ(from(0, 0x90, 0x0B, 0x7F), "92 0B 7F"), EQ(from(0, 0x90, 0x0B, 0), "92 0B 00");
    EQ(from(0, 0x91, 0x0B, 0x7F), "91 0B 7F"), EQ(from(0, 0x91, 0x0B, 0), "91 0B 00");
    from(0, 0x90, 0x0E, 0x7F), pump();

    // A second one: nothing of it before it is known, then decks 3/4
    plug(1, "DDJ-FLX4-2");
    EQ(from(1, 0xB0, 0x13, 0x40), "");
    EQ(from(1, 0x95, 0x10, 0x7F), "");  // (its lever, remembered)
    tick(), pump();
    EQ(from(0, 0x90, 0x0B, 0x7F), "90 0B 7F"), EQ(from(0, 0x90, 0x0B, 0), "90 0B 00");
    EQ(from(1, 0x90, 0x0B, 0x7F), "92 0B 7F"), EQ(from(1, 0x90, 0x0B, 0), "92 0B 00");
    EQ(from(1, 0x91, 0x0B, 0x7F), "93 0B 7F"), EQ(from(1, 0x91, 0x0B, 0), "93 0B 00");
    EQ(from(1, 0x97, 0x02, 0x7F), "9B 02 7F"), EQ(from(1, 0x97, 0x02, 0), "9B 02 00");
    EQ(from(1, 0x99, 0x02, 0x7F), "9D 02 7F"), EQ(from(1, 0x99, 0x02, 0), "9D 02 00");
    EQ(from(1, 0x96, 0x46, 0x7F), "96 48 7F"), EQ(from(1, 0x96, 0x47, 0x7F), "96 49 7F");
    EQ(from(0, 0x96, 0x47, 0x7F), "96 47 7F");
    EQ(from(1, 0xB6, 0x17, 0x40), "B6 19 40"), EQ(from(1, 0xB6, 0x18, 0x40), "B6 1A 40"), EQ(from(0, 0xB6, 0x18, 0x40), "B6 18 40");
    EQ(from(1, 0xB0, 0x13, 0x40), "B2 13 40"), EQ(from(1, 0xB0, 0x33, 0x11), "B2 33 11"), EQ(from(0, 0xB0, 0x13, 0x20), "B0 13 20");
    EQ(from(1, 0xB0, 0x22, 0x41), "B2 22 41");  // jog
    EQ(from(1, 0xB6, 0x40, 0x01), "B6 40 01");  // browse: shared

    // Beat FX: the first has FX1, the second FX2, whatever channel they send on
    EQ(from(0, 0x94, 0x47, 0x7F), "94 47 7F"), EQ(from(0, 0x95, 0x47, 0x7F), "94 47 7F"), EQ(from(1, 0x94, 0x47, 0x7F), "95 47 7F");
    // (levers: the first's on its left side, the second's, heard early, too)
    EQ(from(0, 0x94, 0x10, 0x7F), "94 10 7F, 94 11 00, 94 12 00, 94 13 00, 95 10 00, 95 11 00, 95 12 7F, 95 13 00");
    EQ(from(1, 0x95, 0x11, 0x7F), "94 10 7F, 94 11 00, 94 12 00, 94 13 00, 95 10 00, 95 11 00, 95 12 7F, 95 13 7F");

    // The crossfader: whoever moved it last has it
    EQ(from(0, 0xB6, 0x1F, 0x40), "B6 1F 40"), EQ(from(1, 0xB6, 0x1F, 0x00), ""), EQ(from(1, 0xB6, 0x3F, 0x00), "");
    EQ(from(1, 0xB6, 0x1F, 0x50), "B6 1F 50"), EQ(from(1, 0xB6, 0x3F, 0x05), "B6 3F 05"), EQ(from(0, 0xB6, 0x1F, 0x30), "");

    // Lights: each gets its own decks', on its own channels
    EQ(to(0, 0x90, 0x0B, 0x7F), "90 0B 7F"), EQ(to(0, 0x92, 0x0B, 0x7F), ""), EQ(to(1, 0x92, 0x0B, 0x7F), "90 0B 7F"), EQ(to(1, 0x93, 0x0B, 0x7F), "91 0B 7F"), EQ(to(1, 0x90, 0x0B, 0x7F), "");
    EQ(to(1, 0x9D, 0x02, 0x7F), "99 02 7F"), EQ(to(1, 0x97, 0x02, 0x7F), ""), EQ(to(1, 0x9F, 0x02, 0x7F), "9F 00 7F"), EQ(to(1, 0x9F, 0x01, 0x7F), "");
    EQ(to(1, 0x95, 0x47, 0x7F), "94 47 7F, 95 47 7F"), EQ(to(1, 0x94, 0x47, 0x7F), ""), EQ(to(0, 0x94, 0x47, 0x7F), "94 47 7F, 95 47 7F");

    // STEMS pads on the second one: deck 3's stems; a release goes where its press went
    from(1, 0x90, 0x4C, 0x7F), pump();
    EQ(from(1, 0x97, 0x00, 0x7F), "92 30 7F"), EQ(from(1, 0x97, 0x00, 0), "92 30 00"), EQ(from(0, 0x97, 0x00, 0x7F), "97 00 7F"), EQ(from(0, 0x97, 0x00, 0), "97 00 00");
    from(1, 0x90, 0x4C, 0x7F), pump();

    // SHIFT + PLAY on either: the pairs change places; a held button is released on the deck it was pressed on
    EQ(from(0, 0x90, 0x0C, 0x7F), "90 0C 7F");
    from(1, 0x91, 0x0E, 0x7F), pump();
    EQ(from(0, 0x90, 0x0C, 0), "90 0C 00");
    EQ(from(0, 0x90, 0x0B, 0x7F), "92 0B 7F"), EQ(from(0, 0x90, 0x0B, 0), "92 0B 00"), EQ(from(1, 0x91, 0x0B, 0x7F), "91 0B 7F"), EQ(from(1, 0x91, 0x0B, 0), "91 0B 00");
    EQ(to(0, 0x92, 0x0B, 0x7F), "90 0B 7F"), EQ(to(1, 0x92, 0x0B, 0x7F), "");
    EQ(from(1, 0xB0, 0x13, 0x60), ""), EQ(from(1, 0xB0, 0x13, 0x10), "B0 13 10");  // deck 1's fader was at 20: picked up on the way

    // A fader moved in the middle of a swap doesn't reach the new deck (neither MSB nor LSB)
    from(0, 0xB0, 0x13, 0x7F);  // (the first FLX4's left fader, on deck 3, picks it up or not: make it)
    g_side[0].engaged[0x13] = true;
    g_side[0].dropLsb[0x13] = false;
    from(1, 0x91, 0x0E, 0x7F);
    std::string slipped, slippedLsb;
    t_during = [&] {
        auto keep = t_rb;
        slipped = from(0, 0xB0, 0x13, 0x31);
        slippedLsb = from(0, 0xB0, 0x33, 0x22);
        t_rb = keep;
    };
    pump(), t_during = nullptr;
    EQ(slipped, ""), EQ(slippedLsb, "");
    // After a swap, an orphan LSB sent before a matching MSB is also dropped (not leaked to the new deck)
    EQ(from(0, 0xB0, 0x33, 0x7F), "");
    EQ(from(0, 0xB6, 0x37, 0x7F), "");
    from(1, 0x91, 0x0E, 0x7F), pump();  // (and back)

    // Mid-move pair swap: beginMove's completion re-resolves sideOfDeck(dst) instead of assigning dst to the wrong FLX4
    // (unit 0 is on 3/4, unit 1 is on 1/2; swapping mid-move puts unit 0 on 1/2 and unit 1 on 3/4)
    beginMove(0, 1);  // deck 1 -> deck 2 (started on unit 1)
    from(1, 0x91, 0x0E, 0x7F), pump();  // swap pairs mid-move: unit 0 now 1/2, unit 1 now 3/4
    std::exchange(t_moveDone, nullptr)(true, ""), pump();
    EQ(from(0, 0x91, 0x0B, 0x7F), "91 0B 7F"), from(0, 0x91, 0x0B, 0);  // unit 0 right has deck 2
    EQ(from(1, 0x91, 0x0B, 0x7F), "93 0B 7F"), from(1, 0x91, 0x0B, 0);  // unit 1 right stayed deck 4 (not overwritten with deck 2!)
    from(1, 0x91, 0x0E, 0x7F), pump();  // swap back so the rest of the test continues from the original state

    // The first unplugged: the second keeps its decks (1/2 now) and switches a side at a time again
    units().erase("DDJ-FLX4");
    tick(), pump();
    EQ(from(1, 0x90, 0x0B, 0x7F), "90 0B 7F"), EQ(from(1, 0x90, 0x0B, 0), "90 0B 00");
    from(1, 0x91, 0x0E, 0x7F), pump();
    EQ(from(1, 0x91, 0x0B, 0x7F), "93 0B 7F"), EQ(from(1, 0x91, 0x0B, 0), "93 0B 00"), EQ(from(1, 0x90, 0x0B, 0x7F), "90 0B 7F"), EQ(from(1, 0x90, 0x0B, 0), "90 0B 00");
    from(1, 0x91, 0x0E, 0x7F), pump();
    // and back: it gets the other pair
    plug(0, "DDJ-FLX4");
    EQ(from(0, 0xB0, 0x13, 0x00), "");
    tick(), pump();
    EQ(from(1, 0x90, 0x0B, 0x7F), "90 0B 7F"), EQ(from(1, 0x90, 0x0B, 0), "90 0B 00"), EQ(from(0, 0x90, 0x0B, 0x7F), "92 0B 7F"), EQ(from(0, 0x90, 0x0B, 0), "92 0B 00");

    // As rekordbox really does it: one of two unplugged, both go, and the one left comes back under the plain name
    for (int left : {1, 0}) {
        std::string want = left ? "90 0B 7F" : "92 0B 7F";  // (the second has decks 1/2 now, the first 3/4)
        units().clear(), tick(), pump(), tick(), pump();
        plug(left, "DDJ-FLX4"), tick(), pump();
        EQ(from(left, 0x90, 0x0B, 0x7F), want), from(left, 0x90, 0x0B, 0);
        units().clear(), tick(), pump();  // (the other back: rekordbox's names in either order)
        plug(0, left ? "DDJ-FLX4-2" : "DDJ-FLX4"), plug(1, left ? "DDJ-FLX4" : "DDJ-FLX4-2"), tick(), pump();
        EQ(from(1, 0x90, 0x0B, 0x7F), "90 0B 7F"), EQ(from(1, 0x90, 0x0B, 0), "90 0B 00");
        EQ(from(0, 0x90, 0x0B, 0x7F), "92 0B 7F"), EQ(from(0, 0x90, 0x0B, 0), "92 0B 00");
    }

    // A second one plugged in while the first has deck 3 picked up: its fader has to pick deck 1 up
    units().clear(), tick(), pump(), g_decksOf.clear();
    plug(0, "DDJ-FLX4"), tick(), pump();
    for (int side = 0; side < 2; side++) if (g_side[side].deck != 2 * (side == 0) + side) from(0, 0x90 | side, 0x0E, 0x7F), pump();  // left 3, right 2
    EQ(from(0, 0x91, 0x0B, 0x7F), "91 0B 7F"), from(0, 0x91, 0x0B, 0);
    g_lastValue[0xB013] = 0x00, g_lastValue[0xB213] = 0x60, from(0, 0xB0, 0x13, 0x60);
    EQ(from(0, 0xB0, 0x13, 0x61), "B2 13 61");
    plug(1, "DDJ-FLX4-2"), tick();  // (not pumped: within the second before everything is selected again)
    EQ(from(0, 0xB0, 0x13, 0x62), "");
    EQ(from(0, 0x90, 0x0B, 0x7F), "90 0B 7F"), from(0, 0x90, 0x0B, 0), pump();

    // flx4duo off: the second one is left to rekordbox, untouched, as before this mod (and does not pollute g_earlyLever)
    units().clear(), tick(), pump();
    t_two = false;
    plug(0, "DDJ-FLX4"), plug(1, "DDJ-FLX4-2");
    tick(), pump();
    EQ(from(1, 0x95, 0x10, 0x7F), "95 10 7F");
    EQ(g_earlyLever.empty() ? "empty" : "leaked", "empty");
    EQ(from(1, 0x90, 0x0B, 0x7F), "90 0B 7F"), EQ(from(1, 0xB6, 0x1F, 0x22), "B6 1F 22"), EQ(to(1, 0x92, 0x0B, 0x7F), "92 0B 7F");
    EQ(from(0, 0xB6, 0x1F, 0x70), "B6 1F 70"), EQ(from(0, 0x95, 0x47, 0x7F), "95 47 7F"), EQ(to(0, 0x95, 0x47, 0x7F), "95 47 7F");
    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
