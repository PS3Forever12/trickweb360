#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Кросс-сборка библиотек, которые TrickWeb360 линкует как готовые .a
# (в отличие от deps/, где CMake собирает всё сам).
# requires: DEPS, XENON_LIBS, XSDK_TOOLCHAIN из окружения build-all.sh
set -euo pipefail
cd "$(dirname "$0")/.."
: "${DEPS:?}"; : "${XENON_LIBS:?}"; : "${XSDK_TOOLCHAIN:?}"
flags=(-G Ninja "-DCMAKE_TOOLCHAIN_FILE=$DEPS/xsdk/cmake/xsdk.cmake"
       "-DXSDK_TOOLCHAIN=$XSDK_TOOLCHAIN" -DCMAKE_BUILD_TYPE=Release
       -DBUILD_SHARED_LIBS=OFF)
jobs="$(nproc)"


# Test72: libjpeg-turbo с AltiVec-SIMD.  Раньше собирался с WITH_SIMD=0
# (ни build-deps.sh, ни build-vendor-libs.sh его вообще не собирали), хотя
# Xenon VMX умеет.  Собираем отдельно туда, откуда его берёт
# configure-release.sh (JPEG_TURBO_BUILD_DIR).
cmake -S "$DEPS/libjpeg-turbo" -B "$XENON_LIBS/work/libjpeg-turbo" -G Ninja \
  "-DCMAKE_TOOLCHAIN_FILE=$DEPS/xsdk/cmake/xsdk.cmake" "-DXSDK_TOOLCHAIN=$XSDK_TOOLCHAIN" \
  -DCMAKE_BUILD_TYPE=Release -DWITH_SIMD=1 -DENABLE_STATIC=ON -DENABLE_SHARED=OFF \
  -DREQUIRE_SIMD=OFF -DWITH_JPEG8=ON -DWITH_JPEG7=OFF -DWITH_TURBOJPEG=ON \
  -DWITH_ARITH_DEC=ON -DWITH_ARITH_ENC=ON -DWITH_12BIT=OFF -DWITH_JAVA=OFF -DWITH_FUZZ=OFF \
  -DCMAKE_C_FLAGS='-mcpu=cell -fno-pic -maltivec' -DCMAKE_CXX_FLAGS='-mcpu=cell -fno-pic -maltivec'
cmake --build "$XENON_LIBS/work/libjpeg-turbo" --parallel "$jobs"

# zlib-ng собираем generic: его VMX-реализация (adler32_vmx/slide_hash_vmx)
# выбирается только через runtime-детект cf.power.has_altivec, а детект ищет
# Linux getauxval(AT_HWCAP) — на bare-metal Xenon его нет, поэтому VMX-объекты
# оставались мёртвым грузом.  Форсить has_altivec патчем vendored functable.c
# не стали: выигрыш (только adler32 при inflate) не стоит риска.  POWER8/9 и
# так OFF по умолчанию для этого тулчейна; -mno-vsx страхует от VSX.
cmake -S "$DEPS/zlib-ng" -B "$XENON_LIBS/work/zlib-ng" "${flags[@]}" \
  -DZLIB_COMPAT=ON -DZLIB_ENABLE_TESTS=OFF -DWITH_GTEST=OFF \
  -DWITH_POWER8=OFF -DWITH_POWER9=OFF -DWITH_RUNTIME_CPU_DETECTION=OFF \
  -DCMAKE_C_FLAGS='-mcpu=cell -fno-pic -maltivec -mno-vsx' \
  -DCMAKE_INSTALL_PREFIX="$XENON_LIBS/zlib-ng"
cmake --build "$XENON_LIBS/work/zlib-ng" --parallel "$jobs"
cmake --install "$XENON_LIBS/work/zlib-ng"

cmake -S "$DEPS/opus" -B "$XENON_LIBS/work/opus" "${flags[@]}" \
  -DOPUS_BUILD_SHARED_LIBRARY=OFF -DOPUS_BUILD_TESTING=OFF -DOPUS_BUILD_PROGRAMS=OFF \
  -DOPUS_FIXED_POINT=ON -DOPUS_DISABLE_INTRINSICS=ON \
  -DCMAKE_INSTALL_PREFIX="$XENON_LIBS/opus"
cmake --build "$XENON_LIBS/work/opus" --parallel "$jobs"
cmake --install "$XENON_LIBS/work/opus"

cmake -S "$DEPS/sheenbidi" -B "$XENON_LIBS/work/sheenbidi" "${flags[@]}" \
  -DSB_CONFIG_UNITY=ON -DBUILD_GENERATOR=OFF \
  -DCMAKE_INSTALL_PREFIX="$XENON_LIBS/sheenbidi"
cmake --build "$XENON_LIBS/work/sheenbidi" --parallel "$jobs"
cmake --install "$XENON_LIBS/work/sheenbidi"

cmake -S "$DEPS/harfbuzz" -B "$XENON_LIBS/work/harfbuzz" "${flags[@]}" \
  -DHB_BUILD_SUBSET=OFF -DHB_BUILD_UTILS=OFF -DHB_BUILD_TESTS=OFF \
  -DHB_HAVE_FREETYPE=OFF -DHB_HAVE_GLIB=OFF -DHB_HAVE_ICU=OFF \
  -DHB_HAVE_GRAPHITE2=OFF -DHB_HAVE_CAIRO=OFF -DHB_HAVE_GOBJECT=OFF \
  -DCMAKE_INSTALL_PREFIX="$XENON_LIBS/harfbuzz"
cmake --build "$XENON_LIBS/work/harfbuzz" --parallel "$jobs"
cmake --install "$XENON_LIBS/work/harfbuzz"

# FFmpeg: тот же конфиг, что в build-deps.sh, но с h264-декодером (High profile).
# Включён, только когда раскомментирована строка --enable-decoder=h264 ниже.
mkdir -p "$XENON_LIBS/work/media"
cd "$XENON_LIBS/work/media"
"$DEPS/ffmpeg-test36/configure" --prefix="$XENON_LIBS/media" --arch=ppc --cpu=cell \
  --target-os=none --enable-cross-compile --cross-prefix="$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-" \
  --extra-cflags="-isystem $DEPS/xsdk/include" --extra-ldflags="-nostdlib -T $DEPS/xsdk/src/xsdk.ld" \
  --extra-libs="-Wl,--start-group $DEPS/xsdk/build/libxsdk.a -lc -lm -lgcc -Wl,--end-group" \
  --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect \
  --disable-asm --disable-inline-asm --disable-altivec --disable-pthreads --enable-avformat \
  --enable-demuxer=mov,mpegts --enable-parser=h264,aac --enable-muxer=mp4 --disable-avfilter \
  --disable-avdevice --disable-swscale --disable-swresample --enable-decoder=aac \
  --enable-decoder=h264 --enable-small
make -j"$jobs"
make install
