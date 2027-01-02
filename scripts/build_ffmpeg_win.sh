#!/bin/sh
# FFmpeg for the Windows kit: LGPL, shared, only the decoders the game uses (as scripts/android_build_deps.sh),
# cross-built on Linux with llvm-mingw. swresample stays: the PC kit links it.
# usage: build_ffmpeg_win.sh <llvm-mingw dir (Linux host)> <install prefix> <work dir>
set -eu
[ $# -eq 3 ] || { echo "usage: $0 <llvm-mingw> <prefix> <work>" >&2; exit 2; }
# the FFmpeg commit of the Linux kit's build (FFMPEG_BUILD in release.yml); a git revision is its own checksum
rev=945159fc5ba05803b630b64bfe62ace6d50b85ad
bin=$(cd "$1/bin" && pwd)
mkdir -p "$2" "$3"
prefix=$(cd "$2" && pwd)
cd "$3"
if [ ! -d ffmpeg ]; then
    git init -q ffmpeg
    git -C ffmpeg fetch -q --depth 1 https://github.com/FFmpeg/FFmpeg.git "$rev"
    git -C ffmpeg -c advice.detachedHead=false checkout -q FETCH_HEAD
fi
test "$(git -C ffmpeg rev-parse HEAD)" = "$rev"
rm -rf build
mkdir build
cd build
t="$bin/x86_64-w64-mingw32"
# --disable-x86asm: no nasm needed (the videos are 480x272); --disable-autodetect: nothing from the build machine
../ffmpeg/configure --prefix="$prefix" --enable-cross-compile --target-os=mingw32 --arch=x86_64 \
    --cross-prefix="$t-" --cc="$t-clang" --cxx="$t-clang++" --ar="$bin/llvm-ar" --ranlib="$bin/llvm-ranlib" \
    --nm="$bin/llvm-nm" --strip="$bin/llvm-strip" \
    --disable-gpl --disable-nonfree --disable-programs --disable-doc --disable-debug \
    --disable-everything --disable-autodetect --enable-decoder=atrac3,atrac3p,h264 \
    --enable-shared --disable-static --disable-avformat --disable-swscale --disable-avfilter --disable-avdevice \
    --disable-network --disable-x86asm --enable-w32threads
make -j"$(nproc)"
rm -rf "$prefix"
make install
