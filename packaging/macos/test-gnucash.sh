#!/bin/bash
# Written 2026-12-24 for gnucash-shunk-ext. Builds the tests and runs them, several at a time.
# Arguments go to ctest, for example: test-gnucash.sh -R cloud
set -euo pipefail
. "$(dirname "$0")/env.sh"
export TZ=America/Los_Angeles
ninja -C "$BUILD" all testbuild sqlite3test
cd "$BUILD"
ctest -j"$(sysctl -n hw.ncpu)" --timeout 300 --output-on-failure "$@"
