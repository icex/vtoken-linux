#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Tries a package with try_package.py on a distribution, in a fresh container that
# has little more than the package asks for.
#
#   in-container.sh IMAGE PACKAGE [OUT]
#
# IMAGE is an image of Docker for Ubuntu, Debian, Fedora or Arch Linux, PACKAGE the
# .deb or the AppImage. Logs and screenshots go to the directory OUT.
#
# Ubuntu 25.04 and later keep an AppImage in a container from mounting itself. There
# set APPIMAGE_EXTRACT_AND_RUN=1, then it unpacks itself instead.
set -euo pipefail

image=${1:?Usage: $0 IMAGE PACKAGE [OUT]}
package=$(realpath "${2:?Usage: $0 IMAGE PACKAGE [OUT]}")
out=${3-}
source_dir=$(dirname "$(dirname "$(dirname "$(realpath "$0")")")")

# The keyring wants to lock its memory, and an AppImage mounts itself.
container=$(docker create --init --cap-add IPC_LOCK --cap-add SYS_ADMIN --device /dev/fuse \
    --security-opt apparmor=unconfined --env APPIMAGE_EXTRACT_AND_RUN \
    "$image" sh /source/tests/package/in-container-inside.sh "${package##*/}")
finish() {
    [[ -z $out ]] || { mkdir -p "$out" && docker cp -q "$container:/out/." "$out"; } || true
    docker rm -f "$container" >/dev/null
}
trap finish EXIT
tar -C "$source_dir" --exclude=__pycache__ --transform 's,^,source/,' -c tests | docker cp -q - "$container:/"
docker cp -q "$package" "$container:/"
docker start -a "$container"
