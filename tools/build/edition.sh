# Sourced by the build scripts (bash): which edition to build, see docs/editions.md.
#   RBM_EDITION=full (default) | public. A tree without private/ (an exported public tree) is always public.
# Sets $edition and exports RBM_EDITION for the Python generators; needs $root (or $here) to be the repository.
#
# The build scripts are bash and run in macOS's own bash 3.2 as well as in a newer one (Linux): no mapfile, no
# associative arrays, and an array that may be empty is expanded as ${a[@]+"${a[@]}"} (bash before 4.4 calls
# "${a[@]}" of an empty array unset under set -u).
_repo=${root:-$here}
edition=${RBM_EDITION:-full}
[[ $edition == full || $edition == public ]] || { echo "RBM_EDITION must be full or public, not '$edition'"; exit 1; }
[[ -d $_repo/private ]] || edition=public
export RBM_EDITION=$edition
# File name patterns sort by byte value, whatever the locale: the order the sources are compiled and linked in.
LC_COLLATE=C
# Copies the windows' pages (ui/, plus private/ui/ for the full edition) to <dest>/ui, replacing what was there.
edition_ui() {
    rm -rf "$1/ui"
    cp -R "$_repo/ui" "$1/"
    if [[ $edition == full ]]; then
        local f
        for f in "$_repo"/private/ui/*; do
            if [[ -e $f ]]; then cp "$f" "$1/ui/"; fi
        done
    fi
}
