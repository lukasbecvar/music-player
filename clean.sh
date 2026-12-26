#!/bin/sh
set -eu
cd "$(dirname "$0")"
. ./scripts/lib.sh
mp_step "cleaning"
rm -rf build dist
mp_ok "removed build/ and dist/"
if [ "${1:-}" = "--image" ]; then
    docker image rm -f "${IMAGE:-music-player-compiler}:linux" "${IMAGE:-music-player-compiler}:windows" "${IMAGE:-music-player-compiler}:android" 2>/dev/null || true
    mp_ok "removed the compiler images"
fi
mp_ok "clean finished in $(mp_elapsed)"
