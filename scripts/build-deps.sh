#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cross="$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-"
sdk="$DEPS/xsdk"
work="$XENON_LIBS/work"
mkdir -p "$work/media"
flags=(-G Ninja "-DCMAKE_TOOLCHAIN_FILE=$sdk/cmake/xsdk.cmake" "-DXSDK_TOOLCHAIN=$XSDK_TOOLCHAIN" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF)
cmake -S "$DEPS/zlib" -B "$work/zlib" "${flags[@]}" -DZLIB_BUILD_SHARED=OFF -DZLIB_BUILD_STATIC=ON -DZLIB_BUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX="$XENON_LIBS/zlib"
cmake --build "$work/zlib" --parallel
cmake --install "$work/zlib"
cmake -S "$DEPS/brotli" -B "$XENON_LIBS/brotli" "${flags[@]}" -DBROTLI_DISABLE_TESTS=ON
cmake --build "$XENON_LIBS/brotli" --target brotlidec brotlicommon --parallel
cmake -S "$DEPS/nghttp2" -B "$work/nghttp2" "${flags[@]}" -DENABLE_LIB_ONLY=ON -DBUILD_STATIC_LIBS=ON -DBUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX="$XENON_LIBS/nghttp2"
cmake --build "$work/nghttp2" --parallel
cmake --install "$work/nghttp2"
cmake -S "$DEPS/litehtml" -B "$XENON_LIBS/litehtml" "${flags[@]}" -DCMAKE_BUILD_TYPE=MinSizeRel -DLITEHTML_BUILD_TESTING=OFF -DLITEHTML_BUILD_CONTAINER_CAIRO=OFF -DLITEHTML_BUILD_CONTAINER_PANGO=OFF
cmake --build "$XENON_LIBS/litehtml" --target litehtml gumbo --parallel
cd "$work/media"
"$DEPS/ffmpeg-test36/configure" --prefix="$XENON_LIBS/media" --arch=ppc --cpu=cell \
  --target-os=none --enable-cross-compile --cross-prefix="$cross" \
  --extra-cflags="-isystem $sdk/include" --extra-ldflags="-nostdlib -T $sdk/src/xsdk.ld" \
  --extra-libs="-Wl,--start-group $sdk/build/libxsdk.a -lc -lm -lgcc -Wl,--end-group" \
  --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect \
  --disable-asm --disable-inline-asm --disable-altivec --disable-pthreads --enable-avformat \
  --enable-demuxer=mov,mpegts --enable-parser=h264,aac --enable-muxer=mp4 --disable-avfilter \
  --disable-avdevice --disable-swscale --disable-swresample --enable-decoder=aac --enable-small
make -j"$(nproc)"
make install
