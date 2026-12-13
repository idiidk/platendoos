// A portable platendoos (the patcher's portable copy, for a USB stick) that has moved: rekordbox writes full paths
// into its settings at its first start (its library's folder, the recordings', the sampler's...), so they name the
// drive and folder the copy was in then. When it has moved since (another drive letter or volume name on another
// computer, a renamed folder), they are changed to where it is now, before rekordbox starts and reads them; else
// rekordbox would look for its library where the copy used to be (or make a new, empty one). Where that was comes
// from rekordbox's own masterDbDirectory (<data>/<app data>/Pioneer/rekordbox, as the portable copy gave it), so
// nothing of ours has to remember a path. Used by tools/win/launcher.cpp and core/plat_mac.mm (portableStart).
// Header only, plain C++ (the Windows launcher is built without the rest of core).
#pragma once
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace rbm::portable {

inline std::string u8(const std::filesystem::path& p) {
    auto s = p.u8string();
    std::string out(s.begin(), s.end());
    for (char& c : out) if (c == '\\') c = '/';
    return out;
}

inline bool sameText(const std::string& a, const std::string& b) {  // (ASCII case: drive letters)
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
}

// data: the portable copy's data folder now; appData: rekordbox's settings folder in it ("AppData/Roaming" on
// Windows, "Library" on macOS); config: the mods' config file (its paths, say stemcache_dir, move along).
inline void followMove(const std::filesystem::path& data, const char* appData, const std::filesystem::path& config) {
    namespace fs = std::filesystem;
    auto read = [](const fs::path& p, std::string* out) {
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        out->assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        return true;
    };
    fs::path pioneer = data / fs::path(appData) / "Pioneer";  // (ASCII)
    std::string text;
    if (!read(pioneer / "rekordbox6" / "rekordbox3.settings", &text)) return;
    const std::string key = "name=\"masterDbDirectory\" val=\"";
    size_t a = text.find(key);
    if (a == std::string::npos) return;
    a += key.size();
    std::string was = text.substr(a, text.find('"', a) - a);
    for (char& c : was) if (c == '\\') c = '/';
    std::string tail = "/" + std::string(appData) + "/Pioneer/rekordbox";
    if (was.size() <= tail.size() || !sameText(was.substr(was.size() - tail.size()), tail)) return;  // (moved by hand: left alone)
    was.resize(was.size() - tail.size());
    std::string now = u8(data);
    if (sameText(was, now)) return;
    // each way of writing the path: with / , with \ , and with \\ (JSON); whole folder names only
    auto with = [](const std::string& p, const char* sep) {
        std::string out;
        for (char c : p) c == '/' ? out += sep : out += c;
        return out;
    };
    std::vector<std::pair<std::string, std::string>> swaps;
    for (const char* sep : {"/", "\\", "\\\\"}) swaps.push_back({with(was, sep), with(now, sep)});
    std::error_code ec;
    std::vector<fs::path> files{config};
    for (auto it = fs::recursive_directory_iterator(pioneer, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::string ext = it->path().extension().string();
        for (char& c : ext) c = (char)tolower((unsigned char)c);
        if (it->is_regular_file(ec) && it->file_size(ec) < (8u << 20) && (ext == ".settings" || ext == ".xml" || ext == ".json" || ext == ".txt"))
            files.push_back(it->path());
    }
    for (const fs::path& f : files) {
        std::string s;
        if (!read(f, &s)) continue;
        bool changed = false;
        for (auto& [from, to] : swaps)
            for (size_t i = 0; (i = s.find(from, i)) != std::string::npos;) {
                char next = i + from.size() < s.size() ? s[i + from.size()] : '"';
                if (next != '/' && next != '\\' && next != '"' && next != '<' && next != '\r' && next != '\n') {
                    i += from.size();
                    continue;
                }
                s.replace(i, from.size(), to);
                i += to.size();
                changed = true;
            }
        if (!changed) continue;
        fs::path tmp = f;
        tmp += ".platendoos-new";
        {
            std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
            o.write(s.data(), (std::streamsize)s.size());
            if (!o) {
                o.close();
                fs::remove(tmp, ec);
                continue;
            }
        }
        fs::rename(tmp, f, ec);
        if (ec) fs::remove(tmp, ec);
    }
}

}  // namespace rbm::portable
