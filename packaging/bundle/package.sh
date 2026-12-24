#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds vTOKEN on Ubuntu 24.04 and packs it, together with the libraries from
# build-libraries.sh, as a .deb for Ubuntu 24.04 and later and as an AppImage for
# other distributions.
#
#   package.sh LIBRARIES OUTPUT
#
# LIBRARIES is the prefix that build-libraries.sh has filled. OUTPUT is a directory
# for the packages.
#
# Environment:
#   VTOKEN_WORK_DIR         for building; .work next to this script if not set
#   VTOKEN_PACKAGE_VERSION  the version of the packages, if not the program's
set -euo pipefail

here=$(dirname "$(realpath "$0")")
source_dir=$(dirname "$(dirname "$here")")
libraries=$(realpath "${1:?Usage: $0 LIBRARIES OUTPUT}")
output=$(realpath -m "${2:?Usage: $0 LIBRARIES OUTPUT}")
work=${VTOKEN_WORK_DIR:-$here/.work}
version=${VTOKEN_PACKAGE_VERSION:-$(sed -n 's/^project(vtoken VERSION \([0-9.]*\).*/\1/p' "$source_dir/CMakeLists.txt")}
# The same source gives the same packages. In a container it can belong to another
# user, which git does not like.
SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(git -c safe.directory="$source_dir" -C "$source_dir" log -1 --format=%ct)}
export SOURCE_DATE_EPOCH

# Of what we do not link to, only this gets into the packages.
plugins=(
    platforms/libqwayland.so
    platforms/libqxcb.so
    wayland-shell-integration/libxdg-shell.so
    wayland-decoration-client/libadwaita.so
    platforminputcontexts/libcomposeplatforminputcontextplugin.so
    platforminputcontexts/libibusplatforminputcontextplugin.so
    iconengines/libqsvgicon.so
    kiconthemes6/iconengines/KIconEnginePlugin.so
    imageformats/libqsvg.so
    tls/libqopensslbackend.so
    kf6/kwindowsystem/KF6WindowSystemKWaylandPlugin.so
    kf6/kwindowsystem/KF6WindowSystemX11Plugin.so
)

needed() { objdump -p "$1" | awk '$1 == "NEEDED" { print $2 }'; }

# Copies the libraries that a file needs, and those that they need, to a directory.
# The second argument says where a library is, or prints nothing if it stays out.
collect() {
    local file=$1 find=$2 directory=$3 library path
    for library in $(needed "$file"); do
        [[ ! -e $directory/$library ]] || continue
        path=$("$find" "$library")
        [[ -n $path ]] || continue
        install -D -m 644 "$path" "$directory/$library"
        collect "$directory/$library" "$find" "$directory"
    done
}

own_library() { [[ ! -e $libraries/lib/$1 ]] || printf '%s\n' "$libraries/lib/$1"; }

# --- The files that both packages have

export PATH="$libraries/bin:$PATH"
rm -rf "$work/app" "$work/tree"
cmake -G Ninja -S "$source_dir" -B "$work/app" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$libraries" \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_MESSAGE=NEVER \
    -DCMAKE_INSTALL_RPATH="\$ORIGIN/../lib/vtoken/lib" -DOpenGL_GL_PREFERENCE=LEGACY \
    -DBUILD_TESTING=OFF -DVTOKEN_WERROR=ON
cmake --build "$work/app"
DESTDIR="$work/tree" cmake --install "$work/app" --strip

# Qt looks for plugins next to the directory with its libraries, wherever that is.
private=$work/tree/usr/lib/vtoken
for plugin in "${plugins[@]}"; do
    install -D -m 644 "$libraries/plugins/$plugin" "$private/plugins/$plugin"
done
mapfile -t programs < <(find "$work/tree/usr/bin" "$private/plugins" -type f)
for program in "${programs[@]}"; do
    collect "$program" own_library "$private/lib"
done
find "$private/lib" "$private/plugins" -name '*.so*' -exec strip --strip-unneeded {} + \
    -exec patchelf --set-rpath "\$ORIGIN" {} +
for plugin in "${plugins[@]}"; do
    directory=$private/plugins/$(dirname "$plugin")
    patchelf --set-rpath "\$ORIGIN/$(realpath -m --relative-to="$directory" "$private/lib")" "$private/plugins/$plugin"
done

# Browsers load this one, and it needs only what they have.
patchelf --remove-rpath "$private/libvtoken-pkcs11.so"

# Poppler's tables for Chinese, Japanese and Korean, see initialisePoppler().
mkdir -p "$work/tree/usr/share/vtoken"
cp -r "$libraries/share/poppler" "$work/tree/usr/share/vtoken/"

package=vtoken-linux
doc=usr/share/doc/$package
install -D -m 644 -t "$work/tree/$doc" "$here/copyright" "$here/sources.txt"
cp -r "$libraries/licenses" "$work/tree/$doc/"
install -D -m 644 -t "$work/tree/$doc/licenses/vtoken" "$source_dir/LICENSE"
# These were only needed for building.
rm -rf "$work/tree/$doc/licenses"/{cmake,extra-cmake-modules,plasma-wayland-protocols,wayland-protocols}

# --- The package for Ubuntu, which has all other libraries

deb=$work/deb
rm -rf "$deb" "$work/control"
cp -a "$work/tree" "$deb"
rm -r "$deb/$doc/licenses/appimage-runtime-license"
# GNOME's file manager has no menu like Dolphin's; there the program is under "Open
# With". Ubuntu has a program that opens PDFs by default, and this does not change it.
sed -i '/^# No MimeType/,$d; /^Exec=/a MimeType=application/pdf;' "$deb/usr/share/applications/vtoken-sign.desktop"

mkdir -p "$work/control/debian"
printf 'Source: %s\n\nPackage: %s\nArchitecture: any\n' "$package" "$package" >"$work/control/debian/control"
mapfile -t programs < <(find "$deb/usr/bin" "$deb/usr/lib" -type f \( -name '*.so*' -o -path '*/bin/*' \))
libraries_needed=$(cd "$work/control" && dpkg-shlibdeps -O --warnings=0 --ignore-missing-info \
    -l"$deb/usr/lib/vtoken/lib" "${programs[@]/#/-e}" | sed 's/^shlibs:Depends=//')
mkdir "$deb/DEBIAN"
cat >"$deb/DEBIAN/control" <<END
Package: $package
Version: $version
Architecture: amd64
Maintainer: icex <2853554+icex@users.noreply.github.com>
Installed-Size: $(du -sk --apparent-size "$deb/usr" | cut -f1)
Depends: $libraries_needed, ca-certificates, hicolor-icon-theme, libnss3-tools, libsecret-1-0, xdg-utils
Section: utils
Priority: optional
Homepage: https://github.com/icex/vtoken-linux
Description: certSIGN Paperless vToken cloud certificates on Linux (unofficial port)
 Lets browsers use a certificate whose private key stays on certSIGN's servers, for
 example to log in to ANAF, and signs PDFs. Each use takes a code from the phone.
 .
 This is not an application of certSIGN's.
END
(cd "$deb" && find usr -type f -exec md5sum {} + | LC_ALL=C sort -k 2 >DEBIAN/md5sums)
mkdir -p "$output"
dpkg-deb --root-owner-group --build "$deb" "$output/${package}_${version}_amd64.deb"

# --- The AppImage, which has to bring them along

# Only what every desktop has comes from the system: what has to fit the kernel, the
# display server or the driver, what reads the system's configuration, and glib,
# because the system's libsecret has to fit it. From the list of the AppImage project,
# https://github.com/AppImageCommunity/pkg2appimage/blob/master/excludelist
from_system=' ld-linux-x86-64.so.2 libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1 libresolv.so.2
 libstdc++.so.6 libgcc_s.so.1 libz.so.1 libcom_err.so.2 libexpat.so.1 libuuid.so.1
 libGL.so.1 libEGL.so.1 libGLX.so.0 libGLdispatch.so.0 libX11.so.6 libX11-xcb.so.1 libxcb.so.1
 libwayland-client.so.0 libfontconfig.so.1 libfreetype.so.6 libharfbuzz.so.0 libgmp.so.10
 libglib-2.0.so.0 libgthread-2.0.so.0 libgobject-2.0.so.0 libgio-2.0.so.0 libgmodule-2.0.so.0
 libdbus-1.so.3 libsystemd.so.0 libudev.so.1 libmount.so.1 libblkid.so.1 libselinux.so.1 '
from_system=" $(tr -s '\n ' ' ' <<<"$from_system") "

system_library() {
    [[ $from_system != *" $1 "* ]] || return 0
    ldconfig -p | awk -v name="$1" '$1 == name && /x86-64/ { print $NF; exit }'
}

app_dir=$work/AppDir
rm -rf "$app_dir"
cp -a "$work/tree" "$app_dir"
bundled=$app_dir/usr/lib/vtoken/lib
install -m 755 /usr/bin/modutil "$app_dir/usr/bin/"
# NSS loads these itself, and Qt the last one, which has to fit our libcrypto.
for library in libsoftokn3.so libfreebl3.so libfreeblpriv3.so libssl.so.3; do
    install -m 644 "$(find /usr/lib/x86_64-linux-gnu -name "$library" | head -n 1)" "$bundled/"
done
mapfile -t programs < <(find "$app_dir/usr/bin" "$app_dir/usr/lib" -type f \( -name '*.so*' -o -path '*/bin/*' \))
for program in "${programs[@]}"; do
    collect "$program" system_library "$bundled"
done
for library in "$bundled"/*; do
    [[ ! -e $private/lib/${library##*/} ]] || continue
    owner=$(dpkg-query --search "*/${library##*/}" | head -n 1 | cut -d: -f1)
    install -D -m 644 "/usr/share/doc/$owner/copyright" "$app_dir/$doc/licenses/$owner/copyright"
done
# These files, and our own, point to texts that other distributions do not have.
cp -rL /usr/share/common-licenses "$app_dir/$doc/licenses/"
find "$bundled" -name '*.so*' -exec patchelf --set-rpath "\$ORIGIN" {} +
patchelf --set-rpath "\$ORIGIN/../lib/vtoken/lib" "$app_dir/usr/bin/modutil"
install -m 755 "$here/AppRun" "$app_dir/AppRun"
cp "$app_dir/usr/share/applications/vtoken.desktop" "$app_dir/"
cp "$app_dir/usr/share/icons/hicolor/scalable/apps/vtoken.svg" "$app_dir/"
ln -s vtoken.svg "$app_dir/.DirIcon"
# The tray looks for icons in this directory, because the system does not have them.
mkdir -p "$app_dir/usr/share/vtoken"
ln -s ../icons "$app_dir/usr/share/vtoken/icons"

image=$output/vTOKEN-$version-x86_64.AppImage
rm -f "$work/AppDir.squashfs"
mksquashfs "$app_dir" "$work/AppDir.squashfs" -quiet -no-progress -noappend -root-owned -comp zstd
cat "$libraries/share/appimage-runtime/runtime-x86_64" "$work/AppDir.squashfs" >"$image"
chmod 755 "$image"

ls -l "$output"
