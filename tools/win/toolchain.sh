# Sourced by the Windows build scripts (bash): where the cross-compiler is.
#   $llvm/clang-cl, $llvm/llvm-rc, $llvm/llvm-dlltool, $lld/lld-link, and $xwin: the MSVC CRT and Windows SDK
# macOS: Homebrew's llvm and lld (brew install llvm lld xwin). Elsewhere (Linux): the ones on the PATH.
# XWIN=<folder> names xwin's output (xwin --accept-license splat --output <folder>); default ~/rbwin/xwin.
xwin=${XWIN:-$HOME/rbwin/xwin}
if command -v brew >/dev/null 2>&1; then
    llvm=$(brew --prefix llvm)/bin
    lld=$(brew --prefix lld)/bin
else
    for _t in clang-cl lld-link llvm-rc llvm-dlltool; do
        command -v $_t >/dev/null 2>&1 || { echo "no $_t on the PATH (the llvm and lld packages; on a Mac: brew install llvm lld xwin)"; exit 1; }
    done
    llvm=$(dirname "$(command -v clang-cl)")
    lld=$(dirname "$(command -v lld-link)")
fi
[[ -d $xwin/crt/include ]] || { echo "no MSVC CRT / Windows SDK in $xwin: xwin --accept-license splat --output $xwin (or set XWIN)"; exit 1; }
