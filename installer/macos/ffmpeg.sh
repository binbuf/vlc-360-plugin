#!/bin/bash
# Build the LGPL-only FFmpeg subset used by the two camera formats.
set -euo pipefail
mkdir -p dist .deps
archive=ffmpeg-8.0.4.tar.xz
curl --fail --location --retry 3 "https://ffmpeg.org/releases/$archive" -o "dist/$archive"
echo "4ac09a40b68b0d5328c195b264ed92021d821bfc26dfba80c3be25c47aec2e3a  dist/$archive" | shasum -a 256 -c -
tar -xf "dist/$archive" -C .deps
prefix="$PWD/.deps/ffmpeg-mac"
cd .deps/ffmpeg-8.0.4
./configure --prefix="$prefix" --disable-autodetect --disable-debug \
    --disable-programs --disable-doc --disable-network --disable-everything \
    --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample \
    --enable-pic --enable-static --disable-shared --enable-protocol=file \
    --enable-demuxer=mov --enable-parser=hevc,aac --enable-decoder=hevc,aac
make -j "$(sysctl -n hw.logicalcpu)"
make install
