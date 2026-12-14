#!/bin/bash
cd /root/xb360-web-src/XB360-WEB-SRC
echo '=== git ==='
git rev-parse --is-inside-work-tree 2>/dev/null && git log --oneline -3 && git status --porcelain | head -5
echo '=== docs ==='
ls README* AGENTS* 2>/dev/null
echo '=== cache vars (non-default) ==='
grep -E '^(CURL_XENON_DIR|MBEDTLS_XENON_DIR|LEXBOR_DIR|QUICKJS_DIR|LITEHTML_DIR|LITEHTML_BUILD_DIR|WEBP_DIR|STB_DIR|MINIMP3_DIR|MINIMP4_DIR|H264BSD_DIR|AAC_FFMPEG_DIR|NGHTTP2_INCLUDE_DIR|NGHTTP2_LIBRARY|JPEG_TURBO_DIR|JPEG_TURBO_BUILD_DIR|NUKLEAR_DIR|ZLIB|BROTLI|PLUTOSVG_DIR|PLUTOVG_DIR|WOFF2_DIR|HARFBUZZ_DIR|SHEENBIDI_DIR|OPUS_DIR|LIBNSGIF_DIR|LIBNSBMP_DIR|XB360_RELEASE|XB360_ENABLE_GZIP|XB360_ENABLE_BROTLI|CMAKE_BUILD_TYPE):' build-release/CMakeCache.txt
echo '=== toolchain ==='
grep -E '^(CMAKE_TOOLCHAIN_FILE|XSDK_TOOLCHAIN):' build-release/CMakeCache.txt
echo '=== scripts ==='
ls scripts | head -20
echo '=== native files ==='
ls gui-sources/native/*.c gui-sources/native/*.cpp gui-sources/native/*.h | head -40
