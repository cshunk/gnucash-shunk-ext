#!/bin/bash
# Written 2026-12-24 for gnucash-shunk-ext, after the approach of the official GnuCash app
# (github.com/Gnucash/gnucash-on-osx, gnucash-bundler). Makes an app from what build-gnucash.sh
# installed, with everything it needs inside. It has its own name, identifier, preferences and data
# folder, so that it can be used beside the official GnuCash.
#
# This program is free software; you can redistribute it and/or modify it under the terms of the
# GNU General Public License as published by the Free Software Foundation; either version 2 of
# the License, or (at your option) any later version.
#
#   bundle-app.sh [output folder]      (by default $GCDEV/app)
set -euo pipefail
. "$(dirname "$0")/env.sh"
here="$SRC/packaging/macos"
out="${1:-$GCDEV/app}"
name="GnuCash Shunk Ext"
id="io.github.cshunk.gnucash-shunk-ext"
app="$out/$name.app"
res="$app/Contents/Resources"
test -x "$INST/bin/gnucash" || { echo "Run build-gnucash.sh first" >&2; exit 1; }
test -x "$PREFIX/libexec/webkit2gtk-4.0/WebKitWebProcess" || { echo "Run build-gnucash.sh first" >&2; exit 1; }

echo "Copying GnuCash"
if [ -e "$app" ]; then
    # Only ever replace an app that this script made.
    [ "$(defaults read "$app/Contents/Info" CFBundleIdentifier)" = "$id" ] || { echo "$app isn't ours" >&2; exit 1; }
    rm -rf "${out:?}/$name.app"
fi
mkdir -p "$app/Contents/MacOS" "$res/lib" "$res/share/glib-2.0" "$res/etc"
cp "$INST/bin/gnucash" "$app/Contents/MacOS/gnucash-shunk-ext"
cp "$INST/bin/gnucash-cli" "$PREFIX"/libexec/webkit2gtk-4.0/WebKit*Process "$app/Contents/MacOS/"
cp -Rp "$INST/lib/gnucash" "$INST/lib/guile" "$res/lib/"
cp -Rp "$INST/etc/gnucash" "$res/etc/"
for dir in "$INST"/share/*; do
    case "$(basename "$dir")" in glib-2.0|man) ;; *) cp -Rp "$dir" "$res/share/" ;; esac
done
# The Python console needs PyGObject, which the prebuilt libraries lack.
rm -rf "$res/lib/gnucash/libgncmod-python.dylib" "$res/share/gnucash/python"

echo "Copying Guile, GTK and the libraries' data"
copy () { mkdir -p "$res/$1"; cp -Rp "$PREFIX/$1/." "$res/$1/"; }
copy share/guile/3.0
copy lib/guile/3.0/ccache
copy lib/gdk-pixbuf-2.0
copy lib/gio/modules
copy lib/gtk-3.0
copy lib/dbd
copy lib/aqbanking
copy lib/gwenhywfar
copy lib/webkit2gtk-4.0/injected-bundle
copy share/libofx
copy share/mime
copy share/icons/Adwaita
copy share/icons/hicolor
copy share/themes
for dir in aqbanking gwenhywfar; do if [ -d "$PREFIX/share/$dir" ]; then copy "share/$dir"; fi; done
find "$res" \( -name '*.la' -o -name '*.a' -o -name 'icon-theme.cache' \) -delete
sed "s|\"$PREFIX/|\"@executable_path/../Resources/|" "$PREFIX/lib/gtk-3.0/3.0.0/immodules.cache" \
    > "$res/lib/gtk-3.0/3.0.0/immodules.cache"
# The image loaders' paths are relative to Contents.
loaders=lib/gdk-pixbuf-2.0/2.10.0/loaders.cache
sed "s|^\"lib/|\"Resources/lib/|" "$PREFIX/$loaders" > "$res/$loaders"
mkdir -p "$res/share/glib-2.0/schemas" "$res/etc/fonts"
cp "$INST"/share/glib-2.0/schemas/*.xml "$PREFIX"/share/glib-2.0/schemas/org.gtk.Settings.*.xml \
    "$res/share/glib-2.0/schemas/"
glib-compile-schemas "$res/share/glib-2.0/schemas"
cat > "$res/etc/fonts/fonts.conf" <<'END'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
	<dir>/System/Library/Fonts</dir>
	<dir>/Library/Fonts</dir>
	<dir>~/Library/Fonts</dir>
	<cachedir prefix="xdg">fontconfig</cachedir>
</fontconfig>
END

echo "Giving it its own folders"
# GnuCash reads this after "environment", which would share the official GnuCash's folders.
sed -i '' '/^PYTHONPATH=/d' "$res/etc/gnucash/environment"
cat > "$res/etc/gnucash/environment.local" <<END
# Written by packaging/macos/bundle-app.sh.
[Variables]
GNC_DATA_HOME={HOME}/Library/Application Support/$name
GNC_CONFIG_HOME={HOME}/Library/Application Support/$name
XDG_CONFIG_HOME={HOME}/Library/Application Support/$name/config
XDG_DATA_HOME={HOME}/Library/Application Support/$name/share
XDG_CACHE_HOME={HOME}/Library/Caches/$name
END

echo "Making its icon and description"
work="$(mktemp -d)"
mkdir "$work/icon.iconset"
clang -fobjc-arc -framework Cocoa "$here/make-icon.m" -o "$work/make-icon"
"$work/make-icon" "$SRC/data/pixmaps/hicolor/scalable/apps/gnucash-icon.svg" "$work/icon.iconset"
iconutil -c icns "$work/icon.iconset" -o "$res/gnucash-shunk-ext.icns"
rm -r "${work:?}"
version="$(sed -n 's/^#define PROJECT_VERSION "\(.*\)"/\1/p' "$BUILD/common/config.h")"
date="$(sed -n 's/^#define GNC_VCS_REV_DATE "\(.*\)"/\1/p' "$BUILD/libgnucash/core-utils/gnc-vcs-info.h")"
minos="$(otool -l "$INST/bin/gnucash" | awk '$1 == "minos" {print $2; exit}')"
sed -e "s|@ID@|$id|" -e "s|@NAME@|$name|" -e "s|@VERSION@|$version|" -e "s|@BUILD@|$version.${date//-/}|" \
    -e "s|@MINOS@|$minos|" "$here/Info.plist.in" > "$app/Contents/Info.plist"
plutil -lint -s "$app/Contents/Info.plist"
cp "$SRC/LICENSE" "$SRC/doc/cloud-saving.md" "$res/"

echo "Copying the libraries it uses"
/usr/bin/python3 -I "$here/bundle-libraries.py" "$app" "$INST" "$PREFIX"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
echo "Made $app"
