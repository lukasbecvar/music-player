#!/bin/sh
# Starts Music Player (native Linux build)
# Extra arguments go to the app, e.g.  ./start.sh --data-dir ~/music-player-test
set -eu
cd "$(dirname "$0")"
. ./scripts/lib.sh
if [ ! -x dist/music-player ]; then
    mp_warn "dist/music-player is missing; building it first"
    ./build.sh
fi
mp_step "starting Music Player${*:+ ($*)}"
exec ./dist/music-player "$@"
