// Offline test of a portable copy's login and per-computer settings (core/portable_paths.h): made-up folders in a
// temporary directory, no rekordbox.
//   clang++ -std=c++20 -o build/portable_test tools/dev/portable_test.cpp && build/portable_test [a real rekordbox3.settings]
// With a real settings file its values are taken apart and put together again, to see that nothing else changes.
#include "../../core/portable_paths.h"
#include <cstdio>
#include <cstring>

namespace fs = std::filesystem;
namespace pt = rbm::portable;

static int g_failed = 0;
#define CHECK(x)                                                    \
    do {                                                            \
        if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), g_failed++; \
    } while (0)

static std::string read(const fs::path& p) {
    std::string s;
    pt::readText(p, &s);
    return s;
}
static void write(const fs::path& p, const std::string& s) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    pt::writeText(p, s);
}
static bool has(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }

static std::string settings(const std::string& device, const char* extra = "") {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n<PROPERTIES>\n"
           "  <VALUE name=\"ColorType\" val=\"3\"/>\n"
           "  <VALUE name=\"WindowPosX\" val=\"10\"/>\n"
           "  <VALUE name=\"masterDbDirectory\" val=\"/x/Library/Pioneer/rekordbox\"/>\n"
           "  <VALUE name=\"AudioBufferSize\" val=\"256\"/>\n"
           "  <VALUE name=\"audioDeviceManager\">\n"
           "    <DEVICESETUP deviceType=\"CoreAudio\" audioOutputDeviceName=\"" + device + "\"\n"
           "                 audioDeviceRate=\"44100.0\" Date=\"1.797e12\"/>\n"
           "  </VALUE>\n"
           "  <VALUE name=\"RekordboxToken\" val=\"secret\"/>\n"
           "  <VALUE name=\"GoogleDriveRefreshToken\" val=\"secret2\"/>\n"
           "  <VALUE name=\"DropboxSharingPath\" val=\"/x\"/>\n" +
           std::string(extra) +
           "  <VALUE name=\"audioDeviceManager_PerformanceMode_0\">\n"
           "    <DEVICESETUP audioOutputDeviceName=\"" + device + "\"/>\n"
           "  </VALUE>\n"
           "  <VALUE name=\"Last\" val=\"1\"/>\n"
           "</PROPERTIES>\n";
}

int main(int argc, char** argv) {
    std::error_code ec;
    fs::path root = fs::temp_directory_path() / ("portable_test_" + std::to_string((long long)time(nullptr)));
    fs::remove_all(root, ec);
    const pt::Layout& l = pt::kMac;
    fs::path data = root / "copy" / "data", file = data / l.settings / "rekordbox6" / "rekordbox3.settings";
    fs::path computers = data / l.mods / "computers";
    auto host = [&](const char* name) { return root / name / "Pioneer"; };  // a computer's own settings folder
    auto hostFile = [&](const char* name) { return host(name) / "rekordbox6" / "rekordbox3.settings"; };

    // ---- taking values out and putting them back
    {
        std::string text = settings("Speakers"), rest;
        auto v = pt::settingsValues(text, pt::computerValue, &rest);
        CHECK(v.size() == 4);
        CHECK(v[0].first == "WindowPosX" && v[2].first == "audioDeviceManager" && v[3].first == "audioDeviceManager_PerformanceMode_0");
        CHECK(has(v[2].second, "</VALUE>\n") && v[2].second.rfind("  <VALUE", 0) == 0);
        CHECK(!has(rest, "audioDeviceManager") && !has(rest, "AudioBufferSize") && has(rest, "ColorType") && has(rest, "Last"));
        std::string back = pt::withSettingsValues(rest, v);
        CHECK(pt::settingsValues(back, pt::computerValue).size() == 4);
        CHECK(back.size() == text.size());  // (the same elements, moved to the end)
        CHECK(pt::valuesMark(v) == pt::valuesMark(pt::settingsValues(settings("Speakers"), pt::computerValue)));
        std::string other = settings("Speakers");
        other.replace(other.find("1.797e12"), 8, "9.999e12");
        CHECK(pt::valuesMark(v) == pt::valuesMark(pt::settingsValues(other, pt::computerValue)));  // (the date alone)
        CHECK(pt::valuesMark(v) != pt::valuesMark(pt::settingsValues(settings("Headphones"), pt::computerValue)));
        auto logins = pt::settingsValues(text, pt::loginValue, &rest);
        CHECK(logins.size() == 2 && !has(rest, "secret") && has(rest, "DropboxSharingPath"));
        CHECK(has(pt::withSettingsValues("", v), "<PROPERTIES>") && has(pt::withSettingsValues("", v), "</PROPERTIES>"));
    }
    if (argc > 1) {
        std::string text = read(argv[1]), rest;
        auto v = pt::settingsValues(text, pt::computerValue, &rest);
        std::string back = pt::withSettingsValues(rest, v);
        printf("%s: %zu bytes, %zu of the computer's values (", argv[1], text.size(), v.size());
        for (auto& x : v) printf("%s ", x.first.c_str());
        printf(")\n");
        CHECK(!text.empty() && !v.empty());
        CHECK(back.size() == text.size());
        CHECK(pt::settingsValues(back, pt::computerValue).size() == v.size());
        size_t values = 0, backValues = 0;
        for (size_t a = 0; (a = text.find("<VALUE name=", a)) != std::string::npos; a++) values++;
        for (size_t a = 0; (a = back.find("<VALUE name=", a)) != std::string::npos; a++) backValues++;
        CHECK(values == backValues);
        CHECK(back.rfind("</PROPERTIES>") != std::string::npos && back.substr(back.rfind("</PROPERTIES>")) == text.substr(text.rfind("</PROPERTIES>")));
        auto logins = pt::settingsValues(text, pt::loginValue);
        printf("  login values: ");
        for (auto& x : logins) printf("%s ", x.first.c_str());
        printf("\n");
    }

    // ---- the computer's own settings
    // Made on computer O with its settings (the patcher: settingsAreOf), O has a rekordbox with the same.
    write(file, settings("O speakers"));
    write(hostFile("O"), settings("O speakers"));
    pt::settingsAreOf(data, l, "O");
    std::string before = read(file);
    pt::computerSettings(host("O"), data, l, "O");
    CHECK(read(file) == before);  // nothing to do on the computer it was made on
    CHECK(fs::exists(computers / (pt::computerId("O") + ".txt")));
    // Changed in the copy on O: stays at the next start there.
    write(file, settings("O headphones"));
    pt::computerSettings(host("O"), data, l, "O");
    CHECK(has(read(file), "O headphones"));
    // On computer B, which has no rekordbox: none of O's (rekordbox takes B's default), the rest stays.
    pt::computerSettings("", data, l, "B");
    CHECK(!has(read(file), "audioDeviceManager") && !has(read(file), "AudioBufferSize") && !has(read(file), "WindowPosX"));
    CHECK(has(read(file), "ColorType") && has(read(file), "masterDbDirectory") && has(read(file), "RekordboxToken"));
    // rekordbox sets B up; then on computer C, which has a rekordbox of its own: C's set.
    write(file, settings("B speakers"));
    pt::computerSettings("", data, l, "B");
    CHECK(has(read(file), "B speakers"));
    write(hostFile("C"), settings("C club mixer", "  <VALUE name=\"MixAsioDisable\" val=\"1\"/>\n"));
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "C club mixer") && has(read(file), "MixAsioDisable") && !has(read(file), "B speakers"));
    CHECK(pt::settingsValues(read(file), pt::computerValue).size() == 5);
    // Back on B: B's own again. Back on O: the copy's own for O (O's rekordbox didn't change).
    pt::computerSettings("", data, l, "B");
    CHECK(has(read(file), "B speakers") && !has(read(file), "MixAsioDisable"));
    pt::computerSettings(host("O"), data, l, "O");
    CHECK(has(read(file), "O headphones"));
    // The copy changes its setup on C; C's rekordbox stays as it was: the copy's own comes back there.
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "C club mixer"));
    write(file, settings("C booth"));
    pt::computerSettings("", data, l, "B");
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "C booth"));
    // C's rekordbox changes its setup: taken again, also on a start straight after one on C.
    write(hostFile("C"), settings("C new mixer"));
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "C new mixer"));
    write(hostFile("C"), settings("C newer mixer"));
    pt::computerSettings("", data, l, "B");
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "C newer mixer"));
    // Only the date in C's rekordbox changes: not a change.
    write(file, settings("C mine"));
    std::string dated = settings("C newer mixer");
    dated.replace(dated.find("1.797e12"), 8, "1.900e12");
    write(hostFile("C"), dated);
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "C mine"));
    // C's rekordbox only moves its window: the copy's own audio setup on C stays.
    std::string moved = dated;
    moved.replace(moved.find("name=\"WindowPosX\" val=\"10\""), 26, "name=\"WindowPosX\" val=\"99\"");
    write(hostFile("C"), moved);
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "C mine") && !has(read(file), "val=\"99\""));
    // A settings file cut off while it was written is left alone, on another computer too.
    std::string whole = read(file), cut = whole.substr(0, whole.find("  <VALUE name=\"Last\""));
    write(file, cut);
    pt::computerSettings("", data, l, "B");
    CHECK(read(file) == cut && has(read(computers / "last.txt"), pt::computerId("C").c_str()));
    write(file, whole);
    // C's set can't be put aside (its file can't be written): it stays in the settings file, for C.
    fs::path cFile = computers / (pt::computerId("C") + ".txt");
    std::string cKept = read(cFile);
    fs::remove(cFile, ec);
    fs::create_directories(cFile / "in the way", ec);
    pt::computerSettings("", data, l, "B");
    CHECK(read(file) == whole && has(read(computers / "last.txt"), pt::computerId("C").c_str()));
    fs::remove_all(cFile, ec);
    write(cFile, cKept);
    // A copy that never kept track (made earlier) keeps its settings on its first computer, with or without a
    // rekordbox there.
    fs::remove_all(computers, ec);
    write(file, settings("old copy's"));
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "old copy's"));
    // A fresh copy (no settings yet) on a computer with a rekordbox starts with that one's set and nothing else.
    fs::remove_all(computers, ec);
    fs::remove(file, ec);
    pt::computerSettings(host("C"), data, l, "C");
    CHECK(has(read(file), "C newer mixer") && !has(read(file), "ColorType") && !has(read(file), "RekordboxToken"));
    // ...and on one without, nothing is written.
    fs::remove_all(computers, ec);
    fs::remove(file, ec);
    pt::computerSettings("", data, l, "B");
    CHECK(!fs::exists(file));
    // No name for the computer: nothing happens.
    write(file, settings("x"));
    fs::remove_all(computers, ec);
    pt::computerSettings(host("C"), data, l, "");
    CHECK(has(read(file), "\"x\"") && !fs::exists(computers));

    // ---- the login
    const std::string mark = "<init_done feature=\"RB_ENTRY\" version=\"\"/>";
    const std::string account = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n<activation_info>\n  <version value=\"6.0\"/>\n  " + mark +
                                "\n  <rekordbox_account enc=\"1\" account=\"aa\"\n                     account_info=\"bb\"/>\n</activation_info>\n";
    fs::path own = host("O") / "rekordbox6", mac = data / pt::kMac.settings / "rekordbox6", win = data / pt::kWindows.settings / "rekordbox6";
    fs::remove_all(mac, ec);
    CHECK(!pt::hasLogin(own) && !pt::copyLogin(own, mac));
    write(own / "activations.xml", account);
    for (const char* f : {"rb_guser", "rb_rtkn", "rbtkn", "djprofile.nxs"}) write(own / f, std::string("bytes\0of ", 9) + f);
    CHECK(pt::hasLogin(own) && pt::copyLogin(own, mac) && pt::hasLogin(mac));
    CHECK(!has(read(mac / "activations.xml"), "init_done") && has(read(mac / "activations.xml"), "account_info=\"bb\""));
    CHECK(read(mac / "rbtkn") == read(own / "rbtkn") && read(mac / "rbtkn").size() == 14);
    // The Mac copy's own first-start mark (firstStart puts it in) stays when a login is put in again.
    pt::firstStart(host("O"), data, pt::kMac, "O");
    CHECK(has(read(mac / "activations.xml"), "init_done"));
    write(own / "activations.xml", account.substr(0, account.find("  " + mark)) + account.substr(account.find(mark) + mark.size() + 1));
    CHECK(pt::copyLogin(own, mac) && has(read(mac / "activations.xml"), "init_done") && has(read(mac / "activations.xml"), "account=\"aa\""));
    // The Windows copy on the same stick has no login: it takes the Mac copy's, without its mark, and gets its own.
    pt::shareLogin(data, pt::kWindows, pt::kMac);
    CHECK(pt::hasLogin(win) && !has(read(win / "activations.xml"), "init_done") && has(read(win / "activations.xml"), "account=\"aa\""));
    pt::firstStartDone(data, pt::kWindows);
    CHECK(has(read(win / "activations.xml"), "init_done") && has(read(win / "activations.xml"), "account=\"aa\""));
    // One that has a login keeps it.
    write(win / "rbtkn", "the Windows copy's own");
    pt::shareLogin(data, pt::kWindows, pt::kMac);
    CHECK(read(win / "rbtkn") == "the Windows copy's own");
    // Logged out in rekordbox on Windows (its login files gone) after both had one: the Mac copy's goes too
    // instead of coming back, and its first-start mark stays.
    pt::shareLogin(data, pt::kMac, pt::kWindows);
    CHECK(fs::exists(pt::loginNote(data, pt::kMac)) && fs::exists(pt::loginNote(data, pt::kWindows)));
    fs::remove(win / "djprofile.nxs", ec);
    fs::remove(win / "rbtkn", ec);
    pt::shareLogin(data, pt::kWindows, pt::kMac);
    CHECK(!pt::hasLogin(win) && !pt::hasLogin(mac) && !fs::exists(mac / "rbtkn"));
    CHECK(has(read(mac / "activations.xml"), "init_done") && !has(read(mac / "activations.xml"), "account"));
    pt::shareLogin(data, pt::kMac, pt::kWindows);
    pt::shareLogin(data, pt::kWindows, pt::kMac);
    CHECK(!pt::hasLogin(win) && !pt::hasLogin(mac));
    // The part of a login in rekordbox's settings file goes with it, in place of what the target had there; a
    // target without a settings file gets none.
    write(own / "rekordbox3.settings", settings("O speakers"));
    std::string theirs = settings("copy's");
    theirs.replace(theirs.find("secret"), 6, "another account's");
    write(mac / "rekordbox3.settings", theirs);
    CHECK(pt::copyLogin(own, mac) && has(read(mac / "rekordbox3.settings"), "val=\"secret\"") && !has(read(mac / "rekordbox3.settings"), "another account's"));
    CHECK(has(read(mac / "rekordbox3.settings"), "copy's") && has(read(mac / "rekordbox3.settings"), "DropboxSharingPath"));
    CHECK(pt::copyLogin(own, win) && !fs::exists(win / "rekordbox3.settings"));
    // A copy without a login (the patcher, asked for none): both halves, the settings file's part too; marks stay.
    CHECK(pt::dropLogin(data) && !pt::hasLogin(mac) && !pt::hasLogin(win) && !has(read(mac / "rekordbox3.settings"), "secret"));
    CHECK(has(read(mac / "activations.xml"), "init_done") && has(read(mac / "rekordbox3.settings"), "copy's") && !pt::dropLogin(data));
    // Neither has one: nothing happens.
    fs::remove_all(mac, ec);
    fs::remove_all(win, ec);
    pt::shareLogin(data, pt::kMac, pt::kWindows);
    CHECK(!fs::exists(mac / "activations.xml"));
    CHECK(pt::loginFile("djprofile.nxs") && pt::loginFile("activations.xml") && !pt::loginFile("rekordbox3.settings"));
    CHECK(pt::loginValue("RekordboxToken") && pt::loginValue("RekordboxTokenExpireOn") && pt::loginValue("DropboxRefreshToken") &&
          pt::loginValue("GoogleDriveEmailAddress") && !pt::loginValue("DropboxSharingPath") && pt::loginValue("RekordboxDisplayName") &&
          pt::loginValue("RekordboxID") && !pt::loginValue("RekordboxXmlChecked") && !pt::loginValue("SpotifyLogin"));

    // ---- a folder both systems' copies use (the sampler's): the second one adds its files, replaces none
    fs::path first = root / "sampler", second = root / "sampler-new";
    write(first / "kick.wav", "the first copy's kick");
    write(first / "mine" / "own.wav", "only the first has this");
    write(second / "kick.wav", "the second copy's kick");
    write(second / "clap.wav", "clap");
    write(second / "mine" / "deep" / "new.wav", "new");
    CHECK(!pt::addMissing(second, first));
    CHECK(read(first / "kick.wav") == "the first copy's kick" && read(first / "mine" / "own.wav") == "only the first has this");
    CHECK(read(first / "clap.wav") == "clap" && read(first / "mine" / "deep" / "new.wav") == "new");

    fs::remove_all(root, ec);
    printf(g_failed ? "%d checks FAILED\n" : "all checks passed\n", g_failed);
    return g_failed ? 1 : 0;
}
