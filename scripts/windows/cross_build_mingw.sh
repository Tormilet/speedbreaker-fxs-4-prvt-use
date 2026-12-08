#!/usr/bin/env bash
# SpeedBreaker. GPL-3.0-or-later (see COPYING).
#
#   scripts/windows/cross_build_mingw.sh <deps prefix> <build dir> [cmake options...]
#
# The Windows exe cross-built on Linux (Ubuntu 24.04) with Clang against
# MinGW-w64 (docs/BUILD_MINGW.md): the dependencies (SDL3, glslang, the
# Vulkan loader's import library, FFmpeg's XMA decoder) into <deps prefix>
# once, then the game into <build dir>. ppc/ must hold XenonRecomp's output
# from your own default.xex, and tools/XenonRecomp the patched XenonRecomp
# (scripts/setup_tools.sh), as for any build.
set -euo pipefail
[ $# -ge 2 ] || { echo "usage: $0 <deps prefix> <build dir> [cmake options...]" >&2; exit 2; }
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$1" "$2"
DEPS="$(cd "$1" && pwd)"
BUILD="$(cd "$2" && pwd)"
shift 2
TC="$ROOT/cmake/mingw-clang.cmake"
export SB_DEPS="$DEPS"
SRC="$DEPS/src"
mkdir -p "$SRC"

# The versions scripts/macos/build_deps.sh pins, from the projects' tags.
fetch() {  # <dir> <tag> <url>
    [ -d "$SRC/$1" ] || git -c advice.detachedHead=false clone -q --depth 1 -b "$2" "$3" "$SRC/$1"
}
fetch SDL3 release-3.4.16 https://github.com/libsdl-org/SDL.git
fetch Vulkan-Headers vulkan-sdk-1.4.357.0 https://github.com/KhronosGroup/Vulkan-Headers.git
fetch Vulkan-Loader vulkan-sdk-1.4.357.0 https://github.com/KhronosGroup/Vulkan-Loader.git
fetch glslang 16.6.0 https://github.com/KhronosGroup/glslang.git
fetch ffmpeg-7.1.1 n7.1.1 https://github.com/FFmpeg/FFmpeg.git

C=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$TC" "-DCMAKE_INSTALL_PREFIX=$DEPS"
   "-DCMAKE_PREFIX_PATH=$DEPS" -DBUILD_TESTING=OFF -Wno-dev)
dep() {  # <name> <marker file> [cmake options...]
    local name="$1" marker="$2"; shift 2
    [ -e "$DEPS/$marker" ] && return
    cmake -S "$SRC/$name" -B "$SRC/build-$name" "${C[@]}" "$@" > /dev/null
    ninja -C "$SRC/build-$name" install > /dev/null
}
dep Vulkan-Headers include/vulkan/vulkan_core.h
# The loader for its import library only: the game uses the system's vulkan-1.dll.
dep Vulkan-Loader lib/libvulkan-1.dll.a "-DVULKAN_HEADERS_INSTALL_DIR=$DEPS" -DUSE_MASM=OFF -DUSE_GAS=ON
dep SDL3 lib/libSDL3.a -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
# glslang_program_SPIRV_generate runs no optimizer, so none is built.
dep glslang lib/libglslang.a -DBUILD_SHARED_LIBS=OFF -DENABLE_OPT=OFF -DBUILD_EXTERNAL=OFF -DENABLE_CTEST=OFF \
    -DENABLE_GLSLANG_BINARIES=OFF -DGLSLANG_TESTS=OFF -DENABLE_HLSL=OFF
if [ ! -e "$DEPS/ffmpeg-xma/lib/libavcodec.a" ]; then
    (cd "$SRC/ffmpeg-7.1.1" && git archive --prefix=ffmpeg-7.1.1/ -o "$SRC/ffmpeg-7.1.1.tar" HEAD)
    xz -f -0 "$SRC/ffmpeg-7.1.1.tar"
    "$ROOT/scripts/build_ffmpeg_xma.sh" "$SRC/ffmpeg-7.1.1.tar.xz" "$DEPS/ffmpeg-xma" --enable-cross-compile \
        --target-os=mingw32 --arch=x86_64 "--cc=clang --target=x86_64-w64-mingw32" --ar=llvm-ar-18 \
        --ranlib=llvm-ranlib-18 --nm=llvm-nm-18 --strip=llvm-strip-18
fi

cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$TC" \
    "-DCMAKE_PREFIX_PATH=$DEPS" "-DFFMPEG_XMA=$DEPS/ffmpeg-xma" -DSB_WINDOWS_GUI=ON "$@"
ninja -C "$BUILD" SpeedBreaker
