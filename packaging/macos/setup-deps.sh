#!/bin/bash
# Written 2026-12-24 for gnucash-shunk-ext. Gets GnuCash's prebuilt libraries, googletest and ninja.
# The versions and checksums of the first two are those in .github/workflows/mac-tests.yaml.
set -euo pipefail
. "$(dirname "$0")/env.sh"
if [ ! -w "$(dirname "$PREFIX")" ]; then
    echo "First make $(dirname "$PREFIX"), owned by you. See README.md." >&2
    exit 1
fi
if [ -e "$PREFIX" ]; then
    echo "$PREFIX is already there. Move it away to set up again." >&2
    exit 1
fi
mkdir -p "$GCDEV/downloads" "$GCDEV/source" "$GCDEV/tools"
cd "$GCDEV/downloads"
get ()
{
    [ -f "$2" ] || curl -fL -o "$2" "$1"
    echo "$3  $2" | shasum -a 256 -c -
}
get https://downloads.sourceforge.net/gnucash/Dependencies/gnucash-future-mac-dependencies.tar.xz \
    deps.tar.xz defd09caf5f5198be0892fb0709cf39dddbc407a3d5e2363c0d91cdbd6ad042f
get https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz \
    googletest-1.17.0.tar.gz 65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
get https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-mac.zip \
    ninja-mac.zip c99048673aa765960a99cf10c6ddb9f1fad506099ff0a0e137ad8960a88f321b
mkdir -p "$PREFIX"
tar -xf deps.tar.xz -C "$PREFIX"
tar -xf googletest-1.17.0.tar.gz -C "$GCDEV/source"
unzip -oq ninja-mac.zip -d "$GCDEV/tools"
