#!/bin/sh
# music-player unit tests: builds only what mp_tests needs and runs it offline in the compiler image
#
#   ./test.sh                      all tests
#   ./test.sh -tc="*gapless*"        doctest options, e.g. a test case filter
#   ./test.sh -ltc                 list the test cases
#
# Environment:
#   JOBS=2 CPUS=1.5 MEM=4g   resource limits (defaults keep the machine usable)
set -eu
cd "$(dirname "$0")"
. ./scripts/lib.sh
IMAGE=${IMAGE:-music-player-compiler}
JOBS=${JOBS:-2}
VERSION=${VERSION:-$(sed -n 's/^project(MusicPlayer VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)}

# inside the container
if [ "${1:-}" = "--inside" ]; then
    shift
    mp_mark step "build mp_tests"
    cmake -S . -B build/linux -G Ninja -Wno-dev -DCMAKE_BUILD_TYPE=Release -DMP_VERSION="$VERSION" >/dev/null
    nice -n 19 cmake --build build/linux --parallel "$JOBS" --target mp_tests
    mp_mark step "run mp_tests${*:+ $*}"
    nice -n 19 build/linux/mp_tests "$@"
    exit 0
fi

# on the host
if ! docker image inspect "$IMAGE:linux" >/dev/null 2>&1; then
    mp_warn "compiler image $IMAGE:linux is missing; building it first (takes a few minutes)"
    ./build.sh image linux
fi
# docker refuses --cpus above the machine's CPU count
cpus=$(awk -v want="${CPUS:-1.5}" -v have="$(nproc)" 'BEGIN { print (want + 0 > have + 0) ? have : want }')
mp_step "unit tests (offline)"
mp_info "${MP_DIM}limits: JOBS=$JOBS CPUS=$cpus MEM=${MEM:-4g} · no network · image $IMAGE:linux${MP_RESET}"
# no network: the player has no business there
if mp_stream "tests" docker run --rm --init --cpu-shares=128 --network none --cpus="$cpus" --memory="${MEM:-4g}" -u "$(id -u):$(id -g)" \
    -e HOME=/tmp -e JOBS="$JOBS" -e VERSION="$VERSION" -e MP_MARKERS=1 \
    -v "$PWD":/src -w /src "$IMAGE:linux" ./test.sh --inside "$@"; then
    mp_ok "${MP_BOLD}tests passed${MP_RESET} in $(mp_elapsed)"
else
    rc=$?
    mp_error "tests failed (exit $rc) after $(mp_elapsed)"
    exit "$rc"
fi
