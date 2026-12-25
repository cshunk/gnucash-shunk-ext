#!/bin/bash
# Written 2026-12-24 for gnucash-shunk-ext. Starts the built GnuCash with its own settings and data.
# Arguments go to GnuCash. Without any, it opens no file.
set -euo pipefail
. "$(dirname "$0")/env.sh"
[ $# -gt 0 ] || set -- --nofile
exec "$INST/bin/gnucash" "$@"
