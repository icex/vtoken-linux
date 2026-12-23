#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Collects the texts of the app in vtoken.pot and brings every translation up to
# date with them. Afterwards look for "fuzzy" and empty entries in *.po.
#
# With --check it changes nothing, and fails if a translation is incomplete.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."

extract() {
    find src/app src/core -name '*.cpp' -o -name '*.h' | LC_ALL=C sort |
        xgettext --files-from=- --from-code=UTF-8 --language=C++ --kde --no-wrap \
            -ci18n -ki18n:1 -ki18nc:1c,2 -ki18np:1,2 -ki18ncp:1c,2,3 \
            -kki18n:1 -kki18nc:1c,2 -kki18np:1,2 -kki18ncp:1c,2,3 \
            --package-name=vtoken --copyright-holder='The vtoken-linux authors' \
            --msgid-bugs-address=https://github.com/icex/certsign-linux/issues -o "$1"
}

if [[ ${1-} == --check ]]; then
    template=$(mktemp)
    trap 'rm -f "$template"' EXIT
    extract "$template"
    for catalogue in po/*.po; do
        msgcmp "$catalogue" "$template"
        if msgattrib --only-obsolete "$catalogue" | grep -q '^#~'; then
            echo "$catalogue contains texts that the app does not use any more" >&2
            exit 1
        fi
    done
else
    extract po/vtoken.pot
    for catalogue in po/*.po; do
        msgmerge --quiet --update --backup=none --no-wrap "$catalogue" po/vtoken.pot
    done
fi
