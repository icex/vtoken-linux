# SPDX-License-Identifier: GPL-3.0-or-later
#
# The part of in-container.sh that runs in the container, as root.
#   in-container-inside.sh PACKAGE
set -eu

package=/$1
case $package in
*.deb) deb=$package app_image='' ;;
*) deb='' app_image=$package && chmod 755 "$package" ;;
esac

# What try_package.py needs. An AppImage also needs what every desktop has.
. /etc/os-release
case "$ID ${ID_LIKE-}" in
*debian*)
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    # shellcheck disable=SC2086 # several words, or none
    apt-get install -y -qq --no-install-recommends at-spi2-core dbus gnome-keyring imagemagick libnss3-tools \
        openssl python3-aiohttp python3-cryptography python3-gi sudo xvfb \
        ${app_image:+ca-certificates fonts-dejavu-core fuse3} \
        ${app_image:+libegl1 libfontconfig1 libgl1 libwayland-client0 libx11-xcb1} \
        $deb >/tmp/install.log 2>&1 || { cat /tmp/install.log; exit 1; }
    ;;
*fedora*)
    dnf install -y -q at-spi2-core dbus-daemon gnome-keyring ImageMagick nss-tools openssl python3-aiohttp \
        python3-cryptography python3-gobject-base sudo xorg-x11-server-Xvfb \
        dejavu-sans-fonts fontconfig fuse3 libglvnd-egl libglvnd-glx libsecret libwayland-client libX11-xcb \
        >/tmp/install.log 2>&1 || { cat /tmp/install.log; exit 1; }
    ;;
*arch*)
    pacman -Syu --noconfirm --needed at-spi2-core dbus gnome-keyring imagemagick nss openssl python-aiohttp \
        python-cryptography python-gobject sudo xorg-server-xvfb \
        fuse3 fontconfig libglvnd libx11 ttf-dejavu wayland >/tmp/install.log 2>&1 ||
        { cat /tmp/install.log; exit 1; }
    ;;
*)
    echo "in-container-inside.sh does not know $ID" >&2
    exit 2
    ;;
esac

# What try_package.py calls to have the system trust the stand-in for webSIGN.
cat >/usr/local/bin/trust-authority <<'END'
#!/bin/sh
if command -v update-ca-certificates >/dev/null; then
    cp "$1" /usr/local/share/ca-certificates/test.crt && update-ca-certificates
else
    trust anchor "$1"
fi
END
chmod 755 /usr/local/bin/trust-authority

useradd --create-home tester
echo 'tester ALL=(root) NOPASSWD: /usr/local/bin/trust-authority' >/etc/sudoers.d/tester
mkdir /out
chown tester /out
echo "== ${PRETTY_NAME}: ${package#/}"
cd /
try="python3 -B /source/tests/package/try_package.py --trust 'sudo /usr/local/bin/trust-authority'"
su tester -c "$try --out /out $app_image"

# Not from the start, because KWin brings hundreds of packages: nobody would notice any
# more if the .deb needed one that it does not ask for.
if [ -n "$deb" ]; then
    apt-get install -y -qq --no-install-recommends kdialog kwin-x11 xdotool >/tmp/install.log 2>&1 ||
        { cat /tmp/install.log; exit 1; }
    echo "== The same with KWin $(dpkg-query -W -f '${Version}' kwin-x11)"
    su tester -c "$try --out /out/kwin --kwin"
fi
