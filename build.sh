#!/bin/sh
# music-player builder, everything runs inside the compiler image (Dockerfile)
#
#   ./build.sh            native Linux build for this machine  -> dist/music-player
#   ./build.sh test       unit tests
#   ./build.sh appimage   dist/MusicPlayer-<ver>-<arch>.AppImage
#   ./build.sh deb        dist/music-player_<ver>_<arch>.deb         (Debian / Ubuntu)
#   ./build.sh rpm        dist/music-player-<ver>-1.<arch>.rpm       (Fedora / openSUSE / RHEL)
#                         <arch> is the one of this machine: x86_64/amd64 or aarch64/arm64
#   ./build.sh windows    dist/MusicPlayer-<ver>-windows-x64.exe     (static; uses the "windows" image)
#   ./build.sh android    dist/MusicPlayer-<ver>-android-arm64.apk   (uses the "android" image; ABI=x86_64 for the emulator)
#   ./build.sh release    tests + all of the above + SHA256SUMS       (what the GitHub release runs)
#   ./build.sh image      (re)build the local compiler image (Linux only; "image windows" and "image android" for the others)
#
# Environment:
#   JOBS=2 CPUS=1.5 MEM=4g   resource limits (defaults keep the machine usable)
#   ANDROID_KEYSTORE=file    signing key with ANDROID_KEYSTORE_PASSWORD and ANDROID_KEY_ALIAS; without it a local key is made
#   VERSION=1.2.0            version for the app and packages (default: CMakeLists.txt)
set -eu
cd "$(dirname "$0")"
. ./scripts/lib.sh
IMAGE=${IMAGE:-music-player-compiler}
JOBS=${JOBS:-2}
VERSION=${VERSION:-$(sed -n 's/^project(MusicPlayer VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)}

# inside the container
if [ "${1:-}" = "--inside" ]; then
    shift
    mkdir -p dist build
    arch=$(uname -m)
    build_dir() { nice -n 19 cmake --build "$1" --parallel "$JOBS" ${2:+--target "$2"}; }
    configure_linux() {
        cmake -S . -B build/linux -G Ninja -Wno-dev -DCMAKE_BUILD_TYPE=Release -DMP_VERSION="$VERSION" >/dev/null
    }
    linux_binary() {
        configure_linux
        build_dir build/linux music-player
        build_dir build/linux mp-icongen
        strip --strip-unneeded -o dist/music-player build/linux/music-player
        chmod 755 dist/music-player
    }
    icongen() { build/linux/mp-icongen assets/icons/app.svg "$@"; }
    install_tree() {
        install -Dm755 dist/music-player "$1/usr/bin/music-player"
        install -Dm644 packaging/music-player.desktop "$1/usr/share/applications/music-player.desktop"
        install -Dm644 assets/icons/app.svg "$1/usr/share/icons/hicolor/scalable/apps/music-player.svg"
        for s in 48 128 256 512; do
            mkdir -p "$1/usr/share/icons/hicolor/${s}x${s}/apps"
            icongen png "$s" "$1/usr/share/icons/hicolor/${s}x${s}/apps/music-player.png"
        done
        install -Dm644 README.MD "$1/usr/share/doc/music-player/README.MD"
        install -Dm644 LICENSE "$1/usr/share/licenses/music-player/LICENSE"
    }

    for target in "$@"; do
    mp_mark step "$target ($VERSION)"
    case "$target" in
    native)
        linux_binary
        ;;
    test)
        configure_linux
        build_dir build/linux mp_tests
        ctest --test-dir build/linux --output-on-failure
        ;;
    appimage)
        [ -x dist/music-player ] || linux_binary
        ad=build/AppDir; rm -rf "$ad"
        install_tree "$ad"
        ln -s usr/bin/music-player "$ad/AppRun"
        cp packaging/music-player.desktop "$ad/music-player.desktop"
        icongen png 256 "$ad/music-player.png"
        ln -s music-player.png "$ad/.DirIcon"
        rm -f build/app.squashfs
        mksquashfs "$ad" build/app.squashfs -root-owned -noappend -quiet -processors "$JOBS"
        out="dist/MusicPlayer-$VERSION-$arch.AppImage"
        cat /opt/appimage/runtime build/app.squashfs > "$out"
        chmod 755 "$out"
        ;;
    deb)
        [ -x dist/music-player ] || linux_binary
        root=build/deb/music-player; rm -rf build/deb
        install_tree "$root"
        mkdir -p "$root/DEBIAN"
        deb_arch=$(dpkg --print-architecture)
        size=$(du -sk "$root/usr" | cut -f1)
        sed -e "s/@VERSION@/$VERSION/" -e "s/@SIZE@/$size/" -e "s/@ARCH@/$deb_arch/" packaging/debian/control > "$root/DEBIAN/control"
        dpkg-deb --root-owner-group -Zxz --build "$root" "dist/music-player_${VERSION}_$deb_arch.deb" >/dev/null
        ;;
    rpm)
        [ -x dist/music-player ] || linux_binary
        top="$PWD/build/rpm"; rm -rf "$top"; mkdir -p "$top/SOURCES"
        install_tree "$top/SOURCES/root"
        rpmbuild -bb --quiet --define "_topdir $top" --define "mp_version $VERSION" --define "mp_root $top/SOURCES/root" packaging/fedora/music-player.spec
        cp "$top"/RPMS/"$arch"/music-player-"$VERSION"-1."$arch".rpm dist/
        ;;
    windows)
        [ -x build/linux/mp-icongen ] || { configure_linux; build_dir build/linux mp-icongen; }
        mkdir -p build/windows-res
        icongen ico build/windows-res/music-player.ico
        printf 'IDI_ICON1 ICON "music-player.ico"\n' > build/windows-res/music-player.rc
        cmake -S . -B build/windows -G Ninja -Wno-dev -DCMAKE_BUILD_TYPE=Release -DMP_VERSION="$VERSION" -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw64.cmake -DMP_BUILD_TESTS=OFF -DMP_WIN_RC="$PWD/build/windows-res/music-player.rc" >/dev/null
        build_dir build/windows music-player
        x86_64-w64-mingw32-strip --strip-unneeded -o "dist/MusicPlayer-$VERSION-windows-x64.exe" build/windows/music-player.exe
        ;;
    android)
        abi=${ABI:-arm64-v8a}
        cmake -S . -B "build/android-$abi" -G Ninja -Wno-dev -DCMAKE_BUILD_TYPE=Release -DMP_VERSION="$VERSION" -DMP_BUILD_TESTS=OFF \
            -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static >/dev/null
        build_dir "build/android-$abi" music-player
        p=build/apk; rm -rf "$p"; mkdir -p "$p/java/app/musicplayer" "$p/classes" "$p/lib/$abi"
        sdk="$ANDROID_SDK_ROOT/platforms/android-35/android.jar"
        tools="$ANDROID_SDK_ROOT/build-tools/35.0.1"
        # version 1.2.3 -> 10203, a new one has to be higher
        code=$(echo "$VERSION" | awk -F. '{ printf "%d", $1 * 10000 + $2 * 100 + $3 }')
        sed -e "s/@VERSION@/$VERSION/" -e "s/@VERSION_CODE@/$code/" packaging/android/AndroidManifest.xml > "$p/AndroidManifest.xml"
        "$tools/aapt2" compile --dir packaging/android/res -o "$p/res.zip"
        "$tools/aapt2" link -o "$p/base.apk" -I "$sdk" --manifest "$p/AndroidManifest.xml" "$p/res.zip" --min-sdk-version 29 --target-sdk-version 35
        cp -r /opt/deps/src/sdl/android-project/app/src/main/java/org "$p/java/"
        cp packaging/android/*.java "$p/java/app/musicplayer/"
        find "$p/java" -name '*.java' > "$p/sources"
        nice -n 19 javac -nowarn -Xlint:none -source 11 -target 11 -encoding UTF-8 -classpath "$sdk" -d "$p/classes" "@$p/sources" 2> "$p/javac.log" || { cat "$p/javac.log"; exit 1; }
        find "$p/classes" -name '*.class' > "$p/classlist"
        nice -n 19 "$tools/d8" --release --min-api 29 --lib "$sdk" --output "$p" "@$p/classlist"
        "$ANDROID_NDK_ROOT"/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip --strip-unneeded -o "$p/lib/$abi/libmain.so" "build/android-$abi/libmain.so"
        (cd "$p" && cp base.apk unsigned.apk && zip -q unsigned.apk classes.dex && zip -q -r unsigned.apk lib)
        "$tools/zipalign" -f 4 "$p/unsigned.apk" "$p/aligned.apk"
        key=${ANDROID_KEYSTORE:-}
        if [ -z "$key" ]; then
            # an update installs only over an app signed with the same key, so this one is kept outside of build/
            key=packaging/android/local.jks
            ANDROID_KEYSTORE_PASSWORD=music-player ANDROID_KEY_ALIAS=musicplayer
            [ -f "$key" ] || keytool -genkeypair -keystore "$key" -storepass "$ANDROID_KEYSTORE_PASSWORD" -alias "$ANDROID_KEY_ALIAS" -keyalg RSA -keysize 3072 -validity 10950 -dname "CN=Music Player local build" 2>/dev/null
            mp_warn "signed with the local key $key, not for publishing"
        fi
        export ANDROID_KEYSTORE_PASSWORD
        out="dist/MusicPlayer-$VERSION-android-$(echo "$abi" | sed 's/-v8a//').apk"
        "$tools/apksigner" sign --ks "$key" --ks-pass env:ANDROID_KEYSTORE_PASSWORD --ks-key-alias "$ANDROID_KEY_ALIAS" --v4-signing-enabled false --out "$out" "$p/aligned.apk"
        ;;
    checksums)
        (cd dist && rm -f SHA256SUMS && sha256sum -- * > SHA256SUMS)
        ;;
    *)
        mp_error "unknown target $target"
        exit 2
        ;;
    esac
    mp_mark ok "$target"
    done
    exit 0
fi

# on the host
# local targets use the "linux" image, windows and android have their own
image() {   # $1 = linux | windows | android
    mp_step "compiler image $IMAGE:$1 (JOBS=$JOBS)"
    mp_stream "docker build $IMAGE:$1" nice -n 15 docker build --target "$1" --build-arg JOBS="$JOBS" -t "$IMAGE:$1" .
    mp_ok "compiler image $IMAGE:$1"
}
run() { # $1 = image flavour, rest = targets
    flavour=$1; shift
    if ! docker image inspect "$IMAGE:$flavour" >/dev/null 2>&1; then
        mp_warn "compiler image $IMAGE:$flavour is missing; building it first (takes a few minutes)"
        image "$flavour"
    fi
    # docker refuses --cpus above the machine's CPU count (e.g. 2-CPU CI runners): cap it
    cpus=$(awk -v want="${CPUS:-1.5}" -v have="$(nproc)" 'BEGIN { print (want + 0 > have + 0) ? have : want }')
    [ "$cpus" = "${CPUS:-1.5}" ] || mp_warn "CPUS=${CPUS:-1.5} is more than this machine has; using $cpus"
    mp_info "${MP_DIM}limits: JOBS=$JOBS CPUS=$cpus MEM=${MEM:-4g} · image $IMAGE:$flavour${MP_RESET}"
    mp_stream "build $*" docker run --rm --init --cpu-shares=128 --cpus="$cpus" --memory="${MEM:-4g}" -u "$(id -u):$(id -g)" \
        -e HOME=/tmp -e JOBS="$JOBS" -e VERSION="$VERSION" -e MP_MARKERS=1 -e ABI="${ABI:-arm64-v8a}" \
        -e ANDROID_KEYSTORE -e ANDROID_KEYSTORE_PASSWORD -e ANDROID_KEY_ALIAS \
        -v "$PWD":/src -w /src "$IMAGE:$flavour" ./build.sh --inside "$@"
}
summary() { # $1 = exit status; runs on exit for build targets
    echo
    if [ "$1" -eq 0 ]; then
        mp_ok "${MP_BOLD}$target finished${MP_RESET} in $(mp_elapsed) (version $VERSION)"
        if [ -f "$stamp" ]; then
            find dist -maxdepth 1 -type f -newer "$stamp" 2>/dev/null | sort | while IFS= read -r f; do
                mp_info "$f  ($(du -h "$f" | cut -f1))"
            done
        fi
        [ "$target" != test ] || mp_info "unit tests passed"
        [ "$target" != native ] || mp_info "start it with ./start.sh"
    else
        mp_error "$target failed (exit $1) after $(mp_elapsed)"
        [ -z "$MP_GHA" ] || printf '::error::./build.sh %s failed (exit %s)\n' "$target" "$1"
    fi
    rm -f "$stamp"
}

target=${1:-native}
case "$target" in
image | native | test | appimage | deb | rpm | windows | android | release)
    stamp=$(mktemp)
    trap 'rc=$?; summary "$rc"; exit "$rc"' EXIT
    ;;
esac
case "$target" in
image) image "${2:-linux}" ;;
native) run linux native ;;
test | appimage | deb | rpm) run linux "$target" ;;
windows) run windows windows ;;
android) run android android ;;
release)
    rm -rf dist
    # one step per line: under "set -e" a failing step ends the script with its status (an && chain would not)
    run linux test native appimage deb rpm
    run windows windows
    run android android
    run linux checksums
    ls -lh dist/
    ;;
-h | --help | help) sed -n '2,21p' "$0" ;;
*) sed -n '2,21p' "$0"; mp_error "unknown target $target"; exit 2 ;;
esac
