#!/bin/bash
# bundle.sh: makes a folder that runs GnuCash on Windows without MSYS2, then the setup program.
#
# Written 2026-12-24 for gnucash-shunk-ext, after the approach of the official GnuCash Windows
# build (github.com/Gnucash/gnucash-on-windows, bundle-mingw64.ps1 and inno_setup), but for an
# MSYS2 UCRT64 build, with the libraries found by reading the programs rather than listed by hand.
#
# This program is free software; you can redistribute it and/or modify it under the terms of the
# GNU General Public License as published by the Free Software Foundation; either version 2 of
# the License, or (at your option) any later version.
#
# This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
# without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See
# the GNU General Public License for more details.
#
# Run it in the MSYS2 UCRT64 shell after "ninja install":
#   bundle.sh <install prefix> <build folder> <output folder>
# It copies the install prefix to <output folder>/stage, adds what GnuCash needs from MSYS2, and
# runs Inno Setup's compiler (ISCC, found on PATH, in INNO_SETUP or in the usual folders) on
# gnucash.iss, leaving the setup program in <output folder>.

set -euo pipefail

prefix=${1:?install prefix}
build=${2:?build folder}
out=${3:?output folder}
here=$(cd "$(dirname "$0")" && pwd)
mingw=${MINGW_PREFIX:-/ucrt64}
stage=$out/stage

test -x "$prefix/bin/gnucash.exe" || { echo "No gnucash.exe in $prefix/bin: run ninja install first"; exit 1; }
test -d "$mingw/bin" || { echo "No MSYS2 UCRT64 at $mingw"; exit 1; }

echo "Copying the installed GnuCash"
rm -rf "$stage"
mkdir -p "$stage"
cp -a "$prefix"/. "$stage"/
# Only for building against GnuCash or for Linux.
rm -rf "$stage/include" "$stage/share/man" "$stage/bin/gnucash-valgrind"
find "$stage" -name '*.dll.a' -delete

copy_dir() {  # copy_dir <path under the MSYS2 prefix>: copies it to the same place in the stage
    mkdir -p "$stage/$1"
    cp -a "$mingw/$1"/. "$stage/$1"/
}

echo "Copying Guile, GTK and the libraries' data"
copy_dir share/guile/3.0
copy_dir lib/guile/3.0/ccache
test -d "$mingw/lib/guile/3.0/extensions" && copy_dir lib/guile/3.0/extensions
copy_dir lib/gdk-pixbuf-2.0
copy_dir lib/dbd
copy_dir lib/aqbanking
copy_dir lib/gwenhywfar
copy_dir share/aqbanking
copy_dir share/gwenhywfar
copy_dir share/libofx
test -d "$mingw/share/OpenSP" && copy_dir share/OpenSP
copy_dir share/icons/Adwaita
copy_dir share/icons/hicolor
test -d "$mingw/share/icons/AdwaitaLegacy" && copy_dir share/icons/AdwaitaLegacy
test -d "$mingw/share/themes" && copy_dir share/themes
test -d "$mingw/share/xml/iso-codes" && copy_dir share/xml/iso-codes
copy_dir etc/gtk-3.0
copy_dir etc/fonts
find "$stage" -name '*.dll.a' -delete
cp "$mingw"/bin/gspawn-win64-helper*.exe "$stage/bin/"
cp "$here/../../doc/cloud-saving.md" "$stage/share/doc/gnucash/"

echo "Indexing the icons"
# MSYS2's index of hicolor doesn't know GnuCash's own icons, so GTK wouldn't find them.
for theme in "$stage"/share/icons/*/; do
    if [ -f "$theme/index.theme" ]; then "$mingw/bin/gtk-update-icon-cache" -q -f -t "$theme"; fi
done

echo "Copying GTK's settings schemas"
cp "$mingw"/share/glib-2.0/schemas/org.gtk.Settings.*.gschema.xml "$stage/share/glib-2.0/schemas/"
"$mingw/bin/glib-compile-schemas" "$stage/share/glib-2.0/schemas"

echo "Copying the translations of GTK, GLib and the currency names"
for dir in "$stage"/share/locale/*/LC_MESSAGES; do
    lang=$(basename "$(dirname "$dir")")
    for mo in gtk30 gtk30-properties glib20 iso_4217 gwenhywfar aqbanking; do
        src=$mingw/share/locale/$lang/LC_MESSAGES/$mo.mo
        if [ -f "$src" ]; then cp "$src" "$dir/"; fi
    done
done

echo "Copying the libraries the programs use"
# Repeat until nothing more is needed: each library can need others.
while :; do
    added=0
    while IFS= read -r dll; do
        if [ ! -e "$stage/bin/$dll" ] && [ -f "$mingw/bin/$dll" ]; then
            cp "$mingw/bin/$dll" "$stage/bin/"
            added=$((added + 1))
        fi
    done < <(find "$stage" -iname '*.exe' -o -iname '*.dll' | while read -r f; do
                 objdump -p "$f" | sed -n 's/^\s*DLL Name: //p'
             done | sort -u)
    [ $added -eq 0 ] && break
    echo "  added $added"
done

echo "Pointing GnuCash at the bundled database drivers and OFX definitions"
cat >> "$stage/etc/gnucash/environment" <<'EOF'

# Added by packaging/windows/bundle.sh (gnucash-shunk-ext) for the Windows installer.
GNC_DBD_DIR={GNC_HOME}/lib/dbd
OFX_DTD_PATH={GNC_HOME}/share/libofx/dtd
# Clear SCHEME_LIBRARY_PATH to prevent interference from other Guile installations.
SCHEME_LIBRARY_PATH=
EOF

version=$(sed -n 's/^#define PROJECT_VERSION "\(.*\)"/\1/p' "$build/common/config.h")
rev=$(sed -n 's/^#define GNC_VCS_REV "\(.*\)"/\1/p' "$build/libgnucash/core-utils/gnc-vcs-info.h")
date=$(sed -n 's/^#define GNC_VCS_REV_DATE "\(.*\)"/\1/p' "$build/libgnucash/core-utils/gnc-vcs-info.h")
test -n "$version" || { echo "No PROJECT_VERSION in $build/common/config.h"; exit 1; }
# Windows' version is numbers up to 65535: 5.90 built on 2026-12-24 is 5.90.2026.1224.
numeric=$version.${date:0:4}.$((10#${date:5:2}${date:8:2}))
name=gnucash-shunk-ext-$version-$date-${rev//+/-modified}.setup

iscc=$(command -v ISCC.exe || true)
for f in "${INNO_SETUP:-}" "$(cygpath -u "${LOCALAPPDATA:-}")/Programs/Inno Setup 6/ISCC.exe" \
         "/c/Program Files (x86)/Inno Setup 6/ISCC.exe" "/c/Program Files/Inno Setup 6/ISCC.exe"; do
    if [ -z "$iscc" ] && [ -n "$f" ] && [ -x "$f" ]; then iscc=$f; fi
done
test -n "$iscc" || { echo "Inno Setup 6 not found: install it, or set INNO_SETUP to ISCC.exe"; exit 1; }

echo "Making $name.exe"
# MSYS2 would take ISCC's /switches for paths and rewrite them.
MSYS2_ARG_CONV_EXCL='*' "$iscc" /Q "/DStage=$(cygpath -w "$stage")" "/DOutputDir=$(cygpath -w "$out")" \
    "/DOutputName=$name" "/DAppVersion=$version ($rev)" "/DNumericVersion=$numeric" \
    "$(cygpath -w "$here/gnucash.iss")"
echo "Made $(cygpath -w "$out/$name.exe")"
