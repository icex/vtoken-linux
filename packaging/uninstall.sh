#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Disconnects vTOKEN from the browsers and removes the files that install.sh
# installed. Settings stay.
set -euo pipefail

source "$(dirname "$(realpath "$0")")/common.sh"

[[ -e $manifest ]] || fail "vTOKEN is not installed in $prefix: $manifest does not exist."

setup=$prefix/bin/vtoken-setup
"$setup" disconnect --all && "$setup" autostart off ||
    fail "vTOKEN was not removed, because it is still connected somewhere; the reason is above.
Solve that and run this again. If $setup is broken, run install.sh first."

remove_files <"$manifest"
refresh_caches

cat <<END

vTOKEN is removed. If it is still running, choose Exit in the menu of its tray icon.
If you added its button to a browser, remove it there on the page chrome://extensions.
Copies of the browsers' module lists from before vTOKEN are still next to the lists,
as pkcs11.txt.before-vtoken.
END

kept=()
for path in "${XDG_CONFIG_HOME:-$HOME/.config}"/{vtokenrc,vtoken,vtoken.notifyrc} \
    "${XDG_DATA_HOME:-$HOME/.local/share}/vtoken" \
    "${XDG_STATE_HOME:-$HOME/.local/state}/vtoken" \
    "${XDG_CACHE_HOME:-$HOME/.cache}/vtoken"; do
    [[ ! -e $path ]] || kept+=("$path")
done
if ((${#kept[@]})); then
    printf '\nYour settings, certificates and logs are still there. To delete them:\n    rm -r'
    printf ' %q' "${kept[@]}"
    printf '\n'
fi
