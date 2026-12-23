#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Run a test with the real Brave where it can do no harm: the system is
# read-only, the user's home, /tmp and /run are empty, and the only network is a
# loopback of its own. Whatever the test starts ends with it.
#
#   contained.sh BUILD_DIR COMMAND [ARG...]
#
# The exit status is COMMAND's, or 77 if something needed is not installed.
set -euo pipefail

for program in bwrap brave; do
    if ! command -v "$program" > /dev/null; then
        echo "skipped: $program is not installed" >&2
        exit 77
    fi
done

source=$(cd "$(dirname "$0")/../.." && pwd)
build=$(cd "$1" && pwd)
shift

# /dev/dri is for KWin, which does not start without.
exec bwrap --die-with-parent --new-session \
    --unshare-user --unshare-pid --unshare-net --unshare-ipc \
    --ro-bind / / --dev /dev --dev-bind-try /dev/dri /dev/dri --proc /proc \
    --tmpfs /tmp --tmpfs /run --tmpfs "$HOME" \
    --ro-bind "$source" "$source" --ro-bind "$build" "$build" \
    --clearenv --setenv PATH /usr/local/bin:/usr/bin:/bin --setenv LANG C.UTF-8 \
    --setenv HOME /tmp --setenv PYTHONDONTWRITEBYTECODE 1 \
    "$@"
