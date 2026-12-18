// A Mac app cut down to one CPU type, for the patcher's portable copy "for Apple Silicon Macs only" (or Intel
// Macs only, when made on one). rekordbox ships every program and library for both (universal), and the second
// half is about 1.1 GB of its 2.2 GB (TensorFlow's alone 630 MB): a copy that only has to run on Macs like this one
// leaves it out. What `lipo -thin` does, here so the patcher needs no Xcode (/usr/bin/lipo is only a stub without
// it): each universal Mach-O is replaced by the slice for this CPU type, which is a complete Mach-O of its own with
// its own code signature (Pioneer's stays valid: signatures are per slice). Not a file that a bundle inside the app
// seals as data (Electron Framework's Libraries/*.dylib): that bundle's seal would no longer hold, and it isn't
// signed again (the patcher only signs the app itself, which seals its own files anew).
#pragma once
#import <Foundation/Foundation.h>
#include <fcntl.h>
#include <fts.h>
#include <libkern/OSByteOrder.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <mach/machine.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace thin {

// This Mac's CPU type (arm64 also when the patcher itself runs under Rosetta).
inline cpu_type_t hostCpu() {
    int arm = 0;
    size_t n = sizeof arm;
    return sysctlbyname("hw.optional.arm64", &arm, &n, nullptr, 0) == 0 && arm ? CPU_TYPE_ARM64 : CPU_TYPE_X86_64;
}
inline const char* cpuName(cpu_type_t cpu) { return cpu == CPU_TYPE_ARM64 ? "Apple Silicon" : "Intel"; }

struct Slice {
    uint64_t offset = 0, size = 0;
};

// fd's slice for cpu, when it is a universal Mach-O that holds other CPU types too (else false: left as it is).
// The plain slice (arm64, x86_64) is what macOS runs for an app like this one; arm64e or x86_64h only if it is the
// only one of that type.
inline bool sliceFor(int fd, uint64_t fileSize, cpu_type_t cpu, Slice* out) {
    uint32_t hdr[2];
    if (fileSize < 4096 || pread(fd, hdr, sizeof hdr, 0) != sizeof hdr) return false;
    uint32_t magic = OSSwapBigToHostInt32(hdr[0]), n = OSSwapBigToHostInt32(hdr[1]);
    bool wide = magic == FAT_MAGIC_64;
    if (magic != FAT_MAGIC && !wide) return false;
    if (n < 2 || n > 8) return false;  // (Java class files share the magic: there the count is a version, 45 and up)
    int best = -1;
    for (uint32_t i = 0; i < n; i++) {
        cpu_type_t type;
        cpu_subtype_t sub;
        uint64_t off, size;
        if (wide) {
            fat_arch_64 a;
            if (pread(fd, &a, sizeof a, 8 + i * sizeof a) != sizeof a) return false;
            type = (cpu_type_t)OSSwapBigToHostInt32((uint32_t)a.cputype), sub = (cpu_subtype_t)OSSwapBigToHostInt32((uint32_t)a.cpusubtype);
            off = OSSwapBigToHostInt64(a.offset), size = OSSwapBigToHostInt64(a.size);
        } else {
            fat_arch a;
            if (pread(fd, &a, sizeof a, 8 + i * sizeof a) != sizeof a) return false;
            type = (cpu_type_t)OSSwapBigToHostInt32((uint32_t)a.cputype), sub = (cpu_subtype_t)OSSwapBigToHostInt32((uint32_t)a.cpusubtype);
            off = OSSwapBigToHostInt32(a.offset), size = OSSwapBigToHostInt32(a.size);
        }
        if (off + size > fileSize || size == 0) return false;
        if (type != cpu) continue;
        sub &= ~CPU_SUBTYPE_MASK;
        int rank = sub == (cpu == CPU_TYPE_ARM64 ? CPU_SUBTYPE_ARM64_ALL : CPU_SUBTYPE_X86_64_ALL) ? 2 : 1;
        if (rank > best) best = rank, out->offset = off, out->size = size;
    }
    uint32_t m = 0;
    return best > 0 && pread(fd, &m, 4, (off_t)out->offset) == 4 && (m == MH_MAGIC_64 || m == MH_MAGIC);
}

// Each regular file under dir (links not followed: a framework's are links to its one copy).
inline void eachFile(const std::string& dir, const std::function<void(const char* path, const struct stat&)>& fn) {
    char* roots[] = {const_cast<char*>(dir.c_str()), nullptr};
    FTS* fts = fts_open(roots, FTS_PHYSICAL | FTS_NOCHDIR, nullptr);
    if (!fts) return;
    while (FTSENT* e = fts_read(fts))
        if (e->fts_info == FTS_F) fn(e->fts_path, *e->fts_statp);
    fts_close(fts);
}

inline std::set<std::string> sealedAsData(const std::string& app);

// How much smaller the app gets (bytes).
inline uint64_t savings(const std::string& app, cpu_type_t cpu) {
    std::set<std::string> keep = sealedAsData(app);
    uint64_t saved = 0;
    eachFile(app, [&](const char* path, const struct stat& st) {
        if (keep.count(path)) return;
        int fd = open(path, O_RDONLY);
        if (fd < 0) return;
        Slice s;
        if (sliceFor(fd, (uint64_t)st.st_size, cpu, &s)) saved += (uint64_t)st.st_size - s.size;
        close(fd);
    });
    return saved;
}

// path replaced by its slice for cpu (written next to it, then renamed over it). "" or what went wrong.
inline std::string thinFile(const char* path, const struct stat& st, cpu_type_t cpu, uint64_t* saved) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return std::string(path) + ": " + strerror(errno);
    Slice s;
    if (!sliceFor(fd, (uint64_t)st.st_size, cpu, &s)) return close(fd), "";
    std::string tmp = std::string(path) + ".thin";
    int out = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out < 0) return close(fd), tmp + ": " + strerror(errno);
    std::vector<char> buf(8 << 20);
    std::string err;
    for (uint64_t done = 0; done < s.size && err.empty();) {
        size_t want = (size_t)std::min<uint64_t>(buf.size(), s.size - done);
        ssize_t got = pread(fd, buf.data(), want, (off_t)(s.offset + done));
        if (got <= 0) err = std::string(path) + ": couldn't be read";
        else if (write(out, buf.data(), (size_t)got) != got) err = tmp + ": " + strerror(errno);
        else done += (uint64_t)got;
    }
    close(fd);
    if (err.empty() && fchmod(out, st.st_mode & 07777) != 0) err = tmp + ": " + strerror(errno);
    if (close(out) != 0 && err.empty()) err = tmp + ": " + strerror(errno);
    if (err.empty() && rename(tmp.c_str(), path) != 0) err = std::string(path) + ": " + strerror(errno);
    if (!err.empty()) return unlink(tmp.c_str()), err;
    *saved += (uint64_t)st.st_size - s.size;
    return "";
}

// The files under app that a bundle inside it seals as data (in its _CodeSignature/CodeResources: a hash, where code
// it holds is named by its own signature, a cdhash). The app's own seal (app/Contents) is left out: it is made anew.
inline std::set<std::string> sealedAsData(const std::string& app) {
    std::set<std::string> out;
    std::string top = app + "/Contents";
    eachFile(app, [&](const char* path, const struct stat&) {
        std::string p = path;
        static const std::string kTail = "/_CodeSignature/CodeResources";
        if (p.size() <= kTail.size() || p.compare(p.size() - kTail.size(), kTail.size(), kTail) != 0) return;
        std::string base = p.substr(0, p.size() - kTail.size());  // (an app's Contents, a framework's Versions/A)
        if (base == top) return;
        NSDictionary* seal = [NSDictionary dictionaryWithContentsOfFile:[NSString stringWithUTF8String:path]];
        for (NSString* key in @[ @"files", @"files2" ]) {
            NSDictionary* files = [seal[key] isKindOfClass:NSDictionary.class] ? seal[key] : nil;
            for (NSString* rel in files) {
                id v = files[rel];
                if ([v isKindOfClass:NSData.class] || ([v isKindOfClass:NSDictionary.class] && !v[@"cdhash"]))
                    out.insert(base + "/" + rel.UTF8String);
            }
        }
    });
    return out;
}

// Every universal Mach-O under app cut down to its slice for cpu. "" or what went wrong (then the app is half done:
// the caller throws it away).
inline std::string thinApp(const std::string& app, cpu_type_t cpu, uint64_t* saved, int* files) {
    std::set<std::string> keep = sealedAsData(app);
    std::vector<std::pair<std::string, struct stat>> todo;  // (collected first: the walk doesn't see the renames)
    eachFile(app, [&](const char* path, const struct stat& st) {
        if (!keep.count(path)) todo.push_back({path, st});
    });
    *saved = 0, *files = 0;
    for (auto& [path, st] : todo) {
        uint64_t before = *saved;
        if (std::string e = thinFile(path.c_str(), st, cpu, saved); !e.empty()) return e;
        if (*saved != before) ++*files;
    }
    return "";
}

}  // namespace thin
