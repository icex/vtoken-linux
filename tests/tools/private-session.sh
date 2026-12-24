#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Run a command in a desktop of its own: private D-Bus, private home and XDG
# directories, and a KWin that renders into memory. Nothing appears on the real
# screen and nothing of the real session is reachable.
#
#   private-session.sh STATE_DIR COMMAND [ARG...]
#
# STATE_DIR is created if needed and is not cleaned up, so files can be planted
# in STATE_DIR/home beforehand and logs read afterwards. Keep its path short:
# Unix socket paths are limited to 107 bytes. The exit status is COMMAND's.
#
# Inside, tests/tools/kwinshot saves screenshots, and Qt programs offer their
# widgets on the accessibility bus.
set -euo pipefail

if [ $# -lt 2 ]; then
    sed -n '4,18s/^# \{0,1\}//p' "$0" >&2
    exit 2
fi
state=$(mkdir -p "$1" && cd "$1" && pwd)
shift

home=$state/home
mkdir -p "$home"/.config "$home"/.local/share "$home"/.local/state "$home"/.cache "$state/run"
chmod 700 "$state/run"

# Third-party effects may not work with software rendering: the popular
# rounded-corners effect makes every window except maximised ones invisible.
[ -e "$home/.config/kwinrc" ] || cat > "$home/.config/kwinrc" <<'EOF'
[Plugins]
kwin4_effect_shapecornersEnabled=false
blurEnabled=false

[org.kde.kdecoration2]
library=org.kde.breeze
theme=Breeze
EOF
[ -e "$home/.config/kdeglobals" ] || cat > "$home/.config/kdeglobals" <<'EOF'
[KDE]
AnimationDurationFactor=0
widgetStyle=Breeze

[General]
ColorScheme=BreezeLight
EOF

# KWin does not pass on the exit status of the session command.
status=$state/run/exit-status
rm -f "$status"
runner=$state/run/session.sh
{
    echo '#!/usr/bin/env bash'
    echo 'dbus-update-activation-environment --all >/dev/null 2>&1 || true'
    printf '%q ' "$@"
    printf '\necho $? > %q\n' "$status"
} > "$runner"
chmod +x "$runner"

env -i \
    PATH="$PATH" LANG="${LANG:-C.UTF-8}" USER="${USER:-$(id -un)}" TERM=dumb \
    HOME="$home" \
    XDG_CONFIG_HOME="$home/.config" XDG_DATA_HOME="$home/.local/share" \
    XDG_STATE_HOME="$home/.local/state" XDG_CACHE_HOME="$home/.cache" \
    XDG_RUNTIME_DIR="$state/run" \
    XDG_DATA_DIRS="${VTOKEN_TEST_DATA_DIRS:+$VTOKEN_TEST_DATA_DIRS:}/usr/local/share:/usr/share" \
    XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland KDE_SESSION_VERSION=6 KDE_FULL_SESSION=true \
    QT_QPA_PLATFORM=wayland QT_FORCE_STDERR_LOGGING=1 QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1 \
    KWIN_SCREENSHOT_NO_PERMISSION_CHECKS=1 KWIN_WAYLAND_NO_PERMISSION_CHECKS=1 \
    ${VTOKEN_TEST_ENV:-} \
    timeout --kill-after=10 "${VTOKEN_TEST_TIMEOUT:-300}" \
    dbus-run-session -- kwin_wayland --virtual --width 1280 --height 900 --no-lockscreen \
        --exit-with-session "$runner" 2> "$state/run/kwin.log" || true

if [ ! -e "$status" ]; then
    echo "private-session.sh: the session ended before the command did. The end of $state/run/kwin.log:" >&2
    tail -n 20 "$state/run/kwin.log" >&2
    exit 125
fi
exit "$(cat "$status")"
