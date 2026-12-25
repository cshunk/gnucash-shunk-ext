# Written 2026-12-24 for gnucash-shunk-ext. Sourced by the other scripts here.
# The prebuilt libraries only work from this exact path.
export PREFIX=/Users/runner/gnucash/inst
export GCDEV="${GCDEV:-$HOME/gcdev}"
export SRC="$(cd "$(dirname "$0")/../.." && pwd)"
export BUILD="$GCDEV/build"
export INST="$GCDEV/inst"
export PATH="$PREFIX/bin:$GCDEV/tools:/usr/bin:/bin:/usr/sbin:/sbin"

# Keep settings and data apart from an installed GnuCash. With "memory", settings last until quitting.
export GSETTINGS_BACKEND=memory
export GNC_DATA_HOME="$GCDEV/run/data" GNC_CONFIG_HOME="$GCDEV/run/config"
# GTK's own files too, such as the list of recent files.
export XDG_DATA_HOME="$GCDEV/run/share" XDG_CONFIG_HOME="$GCDEV/run/xdg-config" XDG_CACHE_HOME="$GCDEV/run/cache"
mkdir -p "$GNC_DATA_HOME" "$GNC_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME"

# GTK's settings descriptions and icons. Without them, its file chooser stops the program.
export XDG_DATA_DIRS="$INST/share:$PREFIX/share:/usr/share"

# The prebuilt list of image loaders has paths relative to the program, so make one with full paths.
# Without it, GTK's SVG icons are missing.
export GDK_PIXBUF_MODULE_FILE="$GCDEV/run/loaders.cache"
loaders="$PREFIX/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache"
if [ -f "$loaders" ] && [ ! -f "$GDK_PIXBUF_MODULE_FILE" ]; then
    sed "s|^\"lib/|\"$PREFIX/lib/|" "$loaders" > "$GDK_PIXBUF_MODULE_FILE"
fi
