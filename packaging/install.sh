#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds vTOKEN and installs it into ~/.local, for the current user only. Run it
# again to update. It does not touch the settings of any browser.
#
# Environment:
#   VTOKEN_BUILD_DIR   where to build; build-install in the source tree if not set
#   VTOKEN_COMPONENTS  what to build, such as "src/setup;data"; everything if not set
set -euo pipefail

source_dir=$(dirname "$(dirname "$(realpath "$0")")")
build_dir=${VTOKEN_BUILD_DIR:-$source_dir/build-install}
source "$source_dir/packaging/common.sh"

((EUID != 0)) || fail 'Run this as yourself, not as root. It installs into your home directory.'

# The PKGBUILD knows what is needed, except for what every PKGBUILD assumes.
mapfile -t packages < <(
    source "$source_dir/packaging/arch/PKGBUILD"
    printf '%s\n' gcc make pkgconf "${makedepends[@]}" "${depends[@]}"
)
if command -v pacman >/dev/null; then
    mapfile -t missing < <(pacman -T "${packages[@]}")
    ((${#missing[@]} == 0)) || fail "Some packages are missing or too old. Install them, then run this again:
    sudo pacman -Syu --needed ${missing[*]%%>=*}"
fi

# --fresh, because the clone can have been moved since the last time. -s leaves the
# symbols out while linking: strip would write into the installed files, and browsers
# that have the module loaded would crash.
LDFLAGS="${LDFLAGS-} -s" cmake --fresh --log-level=NOTICE -S "$source_dir" -B "$build_dir" \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_MESSAGE=NEVER \
    -DBUILD_TESTING=OFF -DVTOKEN_COMPONENTS="${VTOKEN_COMPONENTS-}" ||
    fail "vTOKEN cannot be built here; the reason is above. On Arch Linux it needs these packages:
    ${packages[*]}
Other distributions have them under similar names, usually with -dev or -devel at the end."
# --clean-first, because make does not notice that a library was replaced by one
# that is older than the last build.
cmake --build "$build_dir" --clean-first --parallel "$(nproc)" ||
    fail 'vTOKEN could not be built; the reason is above. Nothing was installed.'
cmake --install "$build_dir" >/dev/null ||
    fail "Not everything could be installed into $prefix; the reason is above. Solve that and run this again."

mapfile -t files <"$build_dir/install_manifest.txt"
files=("${files[@]#"$prefix"/}" "${manifest#"$prefix"/}")
updated=false
if [[ -e $manifest ]]; then
    updated=true
    # What the previous version had and this one does not. grep returns 1 if that is nothing.
    { grep -vxFf <(printf '%s\n' "${files[@]}") "$manifest" || (($? == 1)); } | remove_files
fi
mkdir -p "${manifest%/*}"
printf '%s\n' "${files[@]}" >"$manifest"
refresh_caches

if $updated; then
    cat <<END

vTOKEN is updated. If it is running, that is still the previous version: choose Exit
in the menu of its tray icon, start it again, and restart your browsers.
END
else
    cat <<END

vTOKEN is installed in $prefix. Next:

 1. Start vTOKEN from the application menu and sign in.
 2. Choose "Connect browsers…" in the menu of its tray icon, or run
        $prefix/bin/vtoken-setup connect --all
    and restart your browsers.
 3. For the button that signs PDFs in Brave or Chromium, open chrome://extensions
    there, turn on "Developer mode" and leave it on, click "Load unpacked" and choose
        $prefix/share/vtoken/extension

To remove vTOKEN, run $source_dir/packaging/uninstall.sh
END
fi
