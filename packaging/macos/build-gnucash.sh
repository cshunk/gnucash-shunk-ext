#!/bin/bash
# Written 2026-12-24 for gnucash-shunk-ext. Builds GnuCash and installs it in $GCDEV/inst.
set -euo pipefail
. "$(dirname "$0")/env.sh"
cmake -S "$SRC" -B "$BUILD" -GNinja -DPKG_CONFIG_EXECUTABLE="$PREFIX/bin/pkgconf" \
    -DCMAKE_INSTALL_PREFIX="$INST" -DCMAKE_PREFIX_PATH="$PREFIX" -DWITH_PYTHON=ON \
    -DGTEST_ROOT="$GCDEV/source/googletest-1.17.0"
ninja -C "$BUILD" install

# The programs that draw reports, where the prebuilt WebKit looks for them.
webkit="$PREFIX/libexec/webkit2gtk-4.0"
mkdir -p "$webkit"
for name in Web Network; do
    clang++ -O2 "-DPROCESS_MAIN=${name}ProcessMain" "$SRC/packaging/macos/webkit-process.cpp" \
        "$PREFIX/lib/libwebkit2gtk-4.0.37.dylib" -o "$webkit/WebKit${name}Process"
done

# GnuCash's own "environment" file is made for an app bundle that holds the libraries, and it puts
# GTK's settings in the official GnuCash's data folder. This file overrides it.
cat > "$INST/etc/gnucash/environment.local" <<END
[Variables]
XDG_CONFIG_HOME=$XDG_CONFIG_HOME
GTK_EXE_PREFIX=$PREFIX
GIO_MODULE_DIR=$PREFIX/lib/gio/modules
GDK_PIXBUF_MODULE_FILE=$GDK_PIXBUF_MODULE_FILE
GTK_IM_MODULE_FILE=$PREFIX/lib/gtk-3.0/3.0.0/immodules.cache
OFX_DTD_PATH=$PREFIX/share/libofx/dtd
GNC_DBD_DIR=$PREFIX/lib/dbd
END
