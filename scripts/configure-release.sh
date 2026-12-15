#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S gui-sources/native -B build-release -G Ninja \
  -DXB360_RELEASE=ON -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$DEPS/xsdk/cmake/xsdk.cmake" \
  -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
  -DCURL_XENON_DIR="$DEPS/curl-xenon" -DMBEDTLS_XENON_DIR="$DEPS/mbedtls-xenon" \
  -DLEXBOR_DIR="$DEPS/lexbor" -DQUICKJS_DIR="$DEPS/quickjs" \
  -DLITEHTML_DIR="$DEPS/litehtml" -DLITEHTML_BUILD_DIR="$XENON_LIBS/litehtml" \
  -DXB360_LAYOUT_ENGINE=htmlayout -DHTMLAYOUT_BUILD_DIR="$XENON_LIBS/htmlayout" \
  -DNUKLEAR_DIR="$DEPS/nuklear" \
  -DWEBP_DIR="$DEPS/libwebp" -DSTB_DIR="$DEPS/stb" -DMINIMP3_DIR="$DEPS/minimp3" \
  -DJPEG_TURBO_DIR="$DEPS/libjpeg-turbo" -DJPEG_TURBO_BUILD_DIR="$XENON_LIBS/work/libjpeg-turbo" \
  -DH264BSD_DIR="$DEPS/h264bsd" -DMINIMP4_DIR="$DEPS/minimp4" \
  -DXB360_ENABLE_HLS=ON -DAAC_FFMPEG_DIR="$XENON_LIBS/media" \
  -DXB360_ENABLE_GZIP=ON -DXB360_ENABLE_BROTLI=ON \
  -DZLIB_INCLUDE_DIR="$XENON_LIBS/zlib-ng/include" -DZLIB_LIBRARY="$XENON_LIBS/zlib-ng/lib/libz.a" \
  -DBROTLI_INCLUDE_DIR="$DEPS/brotli/c/include" \
  -DBROTLIDEC_LIBRARY="$XENON_LIBS/brotli/libbrotlidec.a" \
  -DBROTLICOMMON_LIBRARY="$XENON_LIBS/brotli/libbrotlicommon.a" \
  -DUSE_NGHTTP2=ON -DNGHTTP2_USE_STATIC_LIBS=ON \
  -DNGHTTP2_INCLUDE_DIR="$XENON_LIBS/nghttp2/include" \
  -DNGHTTP2_LIBRARY="$XENON_LIBS/nghttp2/lib/libnghttp2.a" \
  -DPLUTOSVG_DIR="$DEPS/plutosvg" -DPLUTOVG_DIR="$DEPS/plutovg" \
  -DWOFF2_DIR="$DEPS/woff2" -DHARFBUZZ_DIR="$XENON_LIBS/harfbuzz" \
  -DSHEENBIDI_DIR="$XENON_LIBS/sheenbidi" -DOPUS_DIR="$XENON_LIBS/opus" \
  -DLIBNSGIF_DIR="$DEPS/libnsgif" -DLIBNSBMP_DIR="$DEPS/libnsbmp" \
  -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=OFF \
  -DCURL_USE_MBEDTLS=ON -DCURL_USE_OPENSSL=OFF -DCURL_USE_LIBPSL=OFF -DCURL_DISABLE_COOKIES=OFF \
  -DCURL_DISABLE_PROXY=OFF
