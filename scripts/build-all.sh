#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

SRC="/root/xb360-web-src/XB360-WEB-SRC"
cd "$SRC"
export DEPS="$SRC/deps"
export XSDK_TOOLCHAIN="$SRC/xsdk-gcc"
export XENON_LIBS="$SRC/xenon-libs"
OUT="/mnt/d/1/XB360-WEB-RELEASE"

echo "=== [1/9] tools ==="
for t in cmake ninja python3 git tar make gcc; do
  command -v "$t" >/dev/null || { echo "MISSING: $t"; exit 1; }
done
cmake --version | head -1
ninja --version
python3 --version
git --version
gcc --version | head -1

echo "=== [2/9] fetch deps ==="
bash scripts/fetch-deps.sh

echo "=== [3/9] cross-GCC (skip by stamps if built) ==="
( cd "$DEPS/xsdk" && PREFIX="$XSDK_TOOLCHAIN" WORK="$SRC/toolchain-work" JOBS="$(nproc)" bash tools/toolchain/build.sh )
if [ ! -f "$DEPS/xsdk/build/libxsdk.a" ]; then
  make -C "$DEPS/xsdk" -j"$(nproc)" TOOLCHAIN="$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-"
else
  echo "libxsdk.a exists, skip"
fi

echo "=== [4/9] static libs (zlib, brotli, nghttp2, litehtml, FFmpeg aac) ==="
bash scripts/build-deps.sh
bash scripts/build-htmlayout.sh

echo "=== [5/9] configure ==="
bash scripts/configure-release.sh

echo "=== [6/9] build ==="
cmake --build build-release --target TrickWeb360 --parallel 4

echo "=== [7/9] rename ==="
mv -f build-release/TrickWeb360.xex build-release/default.xex

echo "=== [8/9] sha256 ==="
sha256sum build-release/default.xex | tee build-release/default.xex.sha256

echo "=== [9/9] publish ==="
mkdir -p "$OUT"
cp -f build-release/default.xex "$OUT"/
cp -f build-release/default.xex.sha256 "$OUT"/
ls -l "$OUT"

echo "DONE"
