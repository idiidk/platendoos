// rekordbox 7.2.20 checks its own signature and quits when the bundle no longer matches it ("closes instantly").
//
// Kenri's licence thread (Kenri::Kenri's std::thread) calls CodeSingCheck::verifyCodeSignature() right away:
// SecCodeCopySelf + SecStaticCodeCheckValidity(self, kSecCSCheckAllArchitectures, no requirement). When that fails it
// sets CodeSingCheck::tampered, waits until the main window is up (MainComponent+0xc58), sends an analytics event and
// posts MessageManager::callAsync(checkTampering's lambda) -> JUCEApplication::systemRequestedQuit: rekordbox shuts
// down cleanly some seconds after its window appears (Spotify closed, the agent told to quit, exit code 0, no crash
// report and no "rekordbox quits" line from the mods, which watch NSApplicationWillTerminate).
//
// install.sh swaps librbmods.dylib (and the files under Resources/rbmods) without signing the main executable again:
// signing it again makes macOS ask for the microphone with every build (see install.sh). Its signature's resource seal
// is then stale ("codesign --verify": nested code is modified: librbmods.dylib), which is exactly what the check sees.
//
// rekordbox's call goes through its import of SecStaticCodeCheckValidity, which this library interposes (it is loaded
// at launch, so dyld applies its __interpose entries to rekordbox and every library). Only one answer changes: a
// check of this app's own bundle that fails, but passes when the resource seal is left out (the executable itself and
// its signature are intact), is answered "valid". Every other check (other code, other failures) gets the real answer.
#include "rbmod.h"

#import <Foundation/Foundation.h>
#include <Security/Security.h>

#include <atomic>

using namespace rbm;

namespace {

bool isThisApp(SecStaticCodeRef code) {
    CFURLRef url = nullptr;
    if (SecCodeCopyPath(code, kSecCSDefaultFlags, &url) != errSecSuccess || !url) return false;
    NSString* path = [[(__bridge NSURL*)url URLByStandardizingPath] path];
    NSString* main = [[[NSBundle mainBundle] bundleURL] URLByStandardizingPath].path;
    bool same = path && main && [path isEqualToString:main];
    CFRelease(url);
    return same;
}

OSStatus checkValidity(SecStaticCodeRef code, SecCSFlags flags, SecRequirementRef requirement) {
    // (calls from this library are not interposed: this is the real function)
    OSStatus s = SecStaticCodeCheckValidity(code, flags, requirement);
    if (s == errSecSuccess || !code || (flags & kSecCSDoNotValidateResources) || !isThisApp(code)) return s;
    OSStatus inner = SecStaticCodeCheckValidity(code, flags | kSecCSDoNotValidateResources, requirement);
    if (inner != errSecSuccess) return s;
    static std::atomic<bool> said{false};
    if (!said.exchange(true))
        logf("codesign: rekordbox's own signature check (CodeSingCheck) answered valid: only the bundle's seal is stale "
             "(error %d: the mods' files changed after signing); without this rekordbox quits seconds after it starts",
             (int)s);
    return errSecSuccess;
}

struct Interpose { const void* replacement; const void* original; };
__attribute__((used, section("__DATA,__interpose"))) const Interpose g_interposeCheckValidity = {
    (const void*)&checkValidity, (const void*)&SecStaticCodeCheckValidity};

}  // namespace
