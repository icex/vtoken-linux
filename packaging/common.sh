# SPDX-License-Identifier: GPL-3.0-or-later
#
# What install.sh and uninstall.sh share. They source this file.

# HOME may end in a slash, but CMake's list of files has no double slashes.
prefix=${HOME%/}/.local
# The files of the installation, this one included, relative to the prefix.
manifest=$prefix/share/vtoken/installed-files.txt

fail() {
    printf '%s: %s\n' "${0##*/}" "$1" >&2
    exit 1
}

# Removes the files that standard input names relative to the prefix, and then
# the directories of vTOKEN's own that are empty.
remove_files() {
    local file directory
    while IFS= read -r file; do
        rm -f -- "$prefix/$file"
    done
    for directory in "$prefix/lib/vtoken" "$prefix/share/vtoken"; do
        if [[ -d $directory ]]; then
            find "$directory" -depth -type d -empty -delete
        fi
    done
}

# Runs a program that updates a cache, if it is installed.
refresh() {
    local output
    command -v "$1" >/dev/null || return 0
    output=$("$@" 2>&1) ||
        printf 'Note: %s failed, so the menu or icons may be out of date until the next login. It said:\n%s\n' \
            "$1" "$output" >&2
}

refresh_caches() {
    refresh update-desktop-database -q "$prefix/share/applications"
    # Without this cache, programs look into the directories. Creating it here
    # would hide the icons of others that do not update it.
    if [[ -e $prefix/share/icons/hicolor/icon-theme.cache ]]; then
        refresh gtk-update-icon-cache --quiet --force --ignore-theme-index "$prefix/share/icons/hicolor"
    fi
    refresh kbuildsycoca6
    # Programs of KDE that are running, such as the panel, know only the icons from
    # when they started and can show a wrong one. The number is a group of icons.
    if [[ -n ${DBUS_SESSION_BUS_ADDRESS-} ]]; then
        local group
        for group in 0 1 2 3 4 5; do
            refresh dbus-send --session --type=signal /KIconLoader org.kde.KIconLoader.iconChanged "int32:$group"
        done
    fi
}
