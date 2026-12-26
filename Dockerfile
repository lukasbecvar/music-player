# syntax=docker/dockerfile:1
# music-player compiler image
#
#   target "linux"    native Linux builds + AppImage/.deb/.rpm, x86_64 or aarch64 like the machine (local builds: ./build.sh)
#   target "windows"  linux + MinGW-w64 cross compiler            (GitHub release)
#   target "android"  linux + JDK, Android SDK and NDK            (GitHub release)
#
# Each prefix /opt/deps/<target> holds static SDL3 and an audio-only FFmpeg; SQLite is compiled with the app from /opt/deps/src/sqlite.
#
# Ubuntu 22.04 on purpose: binaries need only glibc 2.35, so they run on Debian 12+,
# Fedora 36+, Ubuntu 22.04+ and similar.
FROM ubuntu:22.04 AS linux
ARG JOBS=2
ENV DEBIAN_FRONTEND=noninteractive LANG=C.UTF-8

RUN apt-get update && nice -n 19 apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build pkg-config ca-certificates nasm \
        libasound2-dev libpulse-dev libpipewire-0.3-dev \
        wget xz-utils bzip2 unzip file squashfs-tools rpm \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev \
        libxkbcommon-dev libwayland-dev libwayland-bin wayland-protocols \
        libegl-dev libgl-dev libgles-dev libdbus-1-dev \
    && rm -rf /var/lib/apt/lists/*

# Third-party sources, pinned + sha256
WORKDIR /opt/deps/src
RUN <<EOF
set -e
get() { wget -q -O "$2" "$1"; echo "$3  $2" | sha256sum -c -; }
get https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz sdl.tgz \
    60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
get https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip sqlite.zip \
    c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782
get https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz ffmpeg.txz \
    8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
tar xzf sdl.tgz && mv SDL3-3.4.22 sdl
unzip -q sqlite.zip && mv sqlite-amalgamation-3550000 sqlite
tar xJf ffmpeg.txz && mv ffmpeg-8.1.4 ffmpeg
rm -f *.tgz *.txz *.zip
EOF

# mp-build-deps <target> [cmake args…]: static SDL3 + FFmpeg (audio only) into /opt/deps/<target>
RUN cat > /usr/local/bin/mp-build-deps <<'EOF' && chmod 755 /usr/local/bin/mp-build-deps
#!/bin/sh
set -e
t=$1; shift; p=/opt/deps/$t
cd /opt/deps/src
cmake -S sdl -B /tmp/b-sdl-$t -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$p \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON "$@" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF \
    -DSDL_EXAMPLES=OFF -DSDL_TESTS=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF \
    -DSDL_CAMERA=OFF -DSDL_SENSOR=OFF -DSDL_HIDAPI=OFF -DSDL_WAYLAND_LIBDECOR=OFF
nice -n 19 cmake --build /tmp/b-sdl-$t --parallel "$JOBS" && cmake --install /tmp/b-sdl-$t

case $t in
windows)
    ffcross="--enable-cross-compile --target-os=mingw32 --arch=x86_64 \
        --cc=x86_64-w64-mingw32-gcc-posix --cxx=x86_64-w64-mingw32-g++-posix \
        --ar=x86_64-w64-mingw32-ar --ranlib=x86_64-w64-mingw32-ranlib \
        --strip=x86_64-w64-mingw32-strip --windres=x86_64-w64-mingw32-windres"
    ;;
android-*)
    ndk=$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64; cpu=${t#android-}
    # position independent assembly is only guaranteed on ARM, on x86-64 (the emulator) it is left out
    ffcross="--enable-cross-compile --target-os=android --arch=$cpu \
        --cc=$ndk/bin/$cpu-linux-android29-clang --cxx=$ndk/bin/$cpu-linux-android29-clang++ \
        --ar=$ndk/bin/llvm-ar --ranlib=$ndk/bin/llvm-ranlib --strip=$ndk/bin/llvm-strip --nm=$ndk/bin/llvm-nm"
    [ "$cpu" = aarch64 ] || ffcross="$ffcross --disable-asm"
    ;;
*)
    ffcross=""
    ;;
esac
pcm=pcm_u8,pcm_s8,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s24be,pcm_s32le,pcm_s32be,pcm_f32le,pcm_f32be,pcm_f64le,pcm_f64be,pcm_alaw,pcm_mulaw,adpcm_ms,adpcm_ima_wav
mkdir -p /tmp/b-ffmpeg-$t
cd /tmp/b-ffmpeg-$t
nice -n 19 /opt/deps/src/ffmpeg/configure $ffcross --prefix=$p \
    --enable-static --disable-shared --enable-pic --disable-programs --disable-doc \
    --disable-avdevice --disable-avfilter --disable-swscale --disable-network --disable-autodetect --disable-everything \
    --enable-swresample --enable-protocol=file \
    --enable-demuxer=mp3,flac,mov,aac,ogg,wav,w64,aiff,asf,ape,wv \
    --enable-decoder=mp3float,aac,alac,flac,vorbis,opus,wmav1,wmav2,wmapro,wmalossless,ape,wavpack,$pcm \
    --enable-parser=mpegaudio,aac,flac,vorbis,opus
nice -n 19 make -j"$JOBS" && make install
cd /opt/deps/src
rm -rf /tmp/b-*-$t
chmod -R a+rX $p
EOF

ENV JOBS=${JOBS}
RUN mp-build-deps linux

# AppImage runtime: only concatenated in front of the squashfs image, never executed.
ARG APPIMAGE_RUNTIME=https://github.com/AppImage/type2-runtime/releases/download/continuous
RUN mkdir -p /opt/appimage && wget -q -O /opt/appimage/runtime "${APPIMAGE_RUNTIME}/runtime-$(uname -m)" \
    && chmod -R a+rX /opt/appimage /opt/deps/src

WORKDIR /src

# windows builder
FROM linux AS windows

RUN apt-get update && nice -n 19 apt-get install -y --no-install-recommends g++-mingw-w64-x86-64-posix gcc-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64 \
    && rm -rf /var/lib/apt/lists/*
COPY cmake/toolchain-mingw64.cmake /opt/toolchain-mingw64.cmake
RUN mp-build-deps windows -DCMAKE_TOOLCHAIN_FILE=/opt/toolchain-mingw64.cmake
WORKDIR /src

# android builder: an APK is put together from the command line tools alone, no Gradle
FROM linux AS android

RUN apt-get update && nice -n 19 apt-get install -y --no-install-recommends openjdk-17-jdk-headless zip && rm -rf /var/lib/apt/lists/*
ARG CMDLINE_TOOLS=17093898
ARG NDK_VERSION=27.2.12479018
ENV ANDROID_SDK_ROOT=/opt/android-sdk ANDROID_NDK_ROOT=/opt/android-sdk/ndk/${NDK_VERSION}
RUN mkdir -p ${ANDROID_SDK_ROOT}/cmdline-tools \
    && wget -q https://dl.google.com/android/repository/commandlinetools-linux-${CMDLINE_TOOLS}_latest.zip -O /tmp/clt.zip \
    && unzip -q /tmp/clt.zip -d ${ANDROID_SDK_ROOT}/cmdline-tools \
    && mv ${ANDROID_SDK_ROOT}/cmdline-tools/cmdline-tools ${ANDROID_SDK_ROOT}/cmdline-tools/latest && rm /tmp/clt.zip \
    && yes | ${ANDROID_SDK_ROOT}/cmdline-tools/latest/bin/sdkmanager --licenses >/dev/null \
    && ${ANDROID_SDK_ROOT}/cmdline-tools/latest/bin/sdkmanager --install "platforms;android-35" "build-tools;35.0.1" "ndk;${NDK_VERSION}" >/dev/null \
    && chmod -R a+rX ${ANDROID_SDK_ROOT}
# phones, and x86-64 for the emulator
RUN for abi in arm64-v8a:aarch64 x86_64:x86_64; do \
        mp-build-deps android-${abi#*:} -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake \
            -DANDROID_ABI=${abi%:*} -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static || exit 1; \
    done
WORKDIR /src
