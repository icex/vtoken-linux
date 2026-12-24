#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Gets the libraries that Ubuntu 24.04 does not have, or not in a version that is
# new enough: Qt, KDE Frameworks, Poppler and QtKeychain. All of them come from
# their own projects, as sources.txt says, and unchanged. Qt takes an hour to build,
# so it is what the Qt project itself has built, the same that its installer gets.
#
#   build-libraries.sh PREFIX
#
# Environment:
#   VTOKEN_WORK_DIR  for downloads and building; .work next to this script if not set
#   VTOKEN_JOBS      how many compilers may run at the same time
#
# A library that is already in PREFIX is not built again, unless something has changed
# about it or about one that comes before it in sources.txt, which it may depend on.
set -euo pipefail

here=$(dirname "$(realpath "$0")")
prefix=$(realpath -m "${1:?Usage: $0 PREFIX}")
work=${VTOKEN_WORK_DIR:-$here/.work}
jobs=${VTOKEN_JOBS:-$(nproc)}
mkdir -p "$prefix/built" "$work"/{download,source,build}

export PATH="$prefix/bin:$PATH"
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig:$prefix/share/pkgconfig"
export CFLAGS='-O2' CXXFLAGS='-O2' LDFLAGS='-Wl,-z,now -Wl,--as-needed'

download() {
    curl --fail --silent --show-error --location --retry 3 --retry-all-errors --output "$2.part" "$1" &&
        mv "$2.part" "$2"
}

# Downloads a library and unpacks it to $work/source/NAME.
unpack() {
    local name=$1 version=$2 url=$3 checksum=$4
    local file="$work/download/$name-${url##*/}"
    # Some of the mirrors that Qt's server sends us to refuse some files; its original does not.
    [[ -e $file ]] || download "$url" "$file" || download "${url/download.qt.io/master.qt.io}" "$file"
    sha256sum --check --quiet <<<"$checksum  $file"
    rm -rf "${work:?}/source/$name" "${work:?}/build/$name"
    mkdir "$work/source/$name"
    case $file in
    *.tar.*) bsdtar -xf "$file" -C "$work/source/$name" --strip-components 1 ;;
    *.7z) bsdtar -xf "$file" -C "$work/source/$name" ;; # Qt's have no directory around everything
    *) cp "$file" "$work/source/$name/${url##*/}" ;;
    esac
    # Translations into a hundred languages take long, and our windows show none of them.
    rm -rf "$work/source/$name"/{po,poqm}
}

# Configures, builds and installs $work/source/NAME with CMake. LEGACY means libGL, which
# Qt needs as well, instead of libOpenGL, which many desktops without Qt do not have.
build() {
    local name=$1
    shift
    cmake -G Ninja -S "$work/source/$name" -B "$work/build/$name" \
        -DCMAKE_BUILD_TYPE=None -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DCMAKE_INSTALL_LIBDIR=lib -DKDE_INSTALL_QTPLUGINDIR=plugins -DBUILD_TESTING=OFF \
        -DOpenGL_GL_PREFERENCE=LEGACY -DBUILD_PYTHON_BINDINGS=OFF -DBUILD_DESIGNERPLUGIN=OFF "$@"
    cmake --build "$work/build/$name" --parallel "$jobs"
    cmake --install "$work/build/$name"
}

# KDE Frameworks need a newer one than Ubuntu 24.04 has. This is the program itself.
build_cmake() { cp -a "$work/source/$1"/{bin,share} "$prefix/"; }

build_qtbase() { cp -a "$work/source/$1"/* "$prefix/"; }
build_qtsvg() { build_qtbase "$1"; }
build_qtwayland() { build_qtbase "$1"; }
build_appimage-runtime() { install -D -t "$prefix/share/$1" "$work/source/$1/runtime-x86_64"; }
build_icu() { cp -a "$work/source/$1"/*.so* "$prefix/lib/"; }
build_icu-license() { :; }
build_appimage-runtime-license() { :; }

build_wayland-protocols() {
    meson setup --prefix "$prefix" -Dtests=false "$work/build/$1" "$work/source/$1"
    meson install -C "$work/build/$1"
}

build_karchive() { build "$1" -DWITH_BZIP2=OFF -DWITH_LIBLZMA=OFF -DWITH_OPENSSL=OFF -DWITH_LIBZSTD=OFF; }
build_kconfig() { build "$1" -DKCONFIG_USE_QML=OFF; }
build_kcoreaddons() { build "$1" -DKCOREADDONS_USE_QML=OFF; }
build_ki18n() { build "$1" -DBUILD_WITH_QML=OFF; }
build_kguiaddons() { build "$1" -DBUILD_GEO_SCHEME_HANDLER=OFF; }
build_breeze-icons() { build "$1" -DSKIP_INSTALL_ICONS=ON -DWITH_ICON_GENERATION=OFF; }
build_kiconthemes() { build "$1" -DKICONTHEMES_USE_QTQUICK=OFF; }
build_kwindowsystem() { build "$1" -DKWINDOWSYSTEM_QML=OFF; }
build_qtkeychain() { build "$1" -DBUILD_TRANSLATIONS=OFF; }
build_poppler() {
    build "$1" -DCMAKE_BUILD_TYPE=Release -DENABLE_UTILS=OFF -DENABLE_CPP=ON -DENABLE_GLIB=OFF \
        -DENABLE_QT5=OFF -DENABLE_GPGME=OFF -DENABLE_LIBCURL=OFF -DENABLE_LIBTIFF=OFF -DENABLE_BROTLI=OFF \
        -DBUILD_MANUAL_TESTS=OFF -DBUILD_QT6_TESTS=OFF -DBUILD_CPP_TESTS=OFF -DBUILD_GTK_TESTS=OFF
}

recipe=
while read -r name version url checksum; do
    recipe=$({ echo "$recipe $checksum"; declare -f unpack build; declare -f "build_$name" || true; } |
        sha256sum | cut -c1-16)
    done=$prefix/built/$name-$version-$recipe
    [[ ! -e $done ]] || continue
    printf '\n==== %s %s\n' "$name" "$version"
    unpack "$name" "$version" "$url" "$checksum"
    if declare -F "build_$name" >/dev/null; then
        "build_$name" "$name"
    else
        build "$name"
    fi
    find "$work/source/$name" -maxdepth 2 -type f \
        \( -name 'COPYING*' -o -name 'LICENSE*' -o -path '*/LICENSES/*' -o -path '*/sbom/*[0-9].spdx' \) \
        -exec install -D -m 644 -t "$prefix/licenses/$name" {} +
    rm -rf "${work:?}/source/$name" "${work:?}/build/$name"
    touch "$done"
done <"$here/sources.txt"
