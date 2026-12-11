#!/usr/bin/env bash
# Кросс-сборка htmlayout (MIT, C++20: CSS cascade + layout flex/grid/table) под Xenon.
# Результат: $XENON_LIBS/htmlayout/lib/*.a + include/htmlayout/htmlayout_c.h
#
#   DEPS=… XSDK_TOOLCHAIN=… XENON_LIBS=… bash scripts/build-htmlayout.sh
#
# См. docs/ROADMAP-stock-web.md (этап E).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
: "${DEPS:=$root/deps}"
: "${XSDK_TOOLCHAIN:=$root/xsdk-gcc}"
: "${XENON_LIBS:=$root/xenon-libs}"
src="$DEPS/htmlayout"
out="$XENON_LIBS/htmlayout"
jobs=${JOBS:-$(nproc)}

[ -f "$src/CMakeLists.txt" ] || { echo "нет $src — запусти scripts/fetch-deps.sh"; exit 1; }

patch="$root/scripts/patches/htmlayout-viewport-hit-test.patch"
if ! git -C "$src" apply --reverse --check "$patch"; then
  git -C "$src" apply --check "$patch"
  git -C "$src" apply "$patch"
fi

cmake -S "$src" -B "$out/work" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$DEPS/xsdk/cmake/xsdk.cmake" \
  -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=OFF \
  -DHTMLAYOUT_BUILD_TESTS=OFF \
  -DHTMLAYOUT_BUILD_BENCH=OFF \
  -DHTMLAYOUT_BUILD_SHARED=OFF \
  -DCMAKE_INSTALL_PREFIX="$out" \
  -DCMAKE_C_FLAGS_RELEASE="-O2 -mcpu=cell -fno-pic" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -mcpu=cell -fno-pic"
cmake --build "$out/work" -j"$jobs"
cmake --install "$out/work"

objdump="$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-objdump"
for a in "$out"/lib*/libhtmlayout*.a; do
  [ -e "$a" ] || continue
  vmx=$("$objdump" -d "$a" | grep -coE '\b(lvx|stvx|vperm|lvsl|lvsr) ' || true)
  vsx=$("$objdump" -d "$a" | grep -coE '\b(lxv|stxv|xxswapd|xxpermdi|lxvd2x|mtvsrd|mfvsrd) ' || true)
  printf '%s: VMX=%s VSX=%s\n' "$(basename "$a")" "$vmx" "$vsx"
done
ls -l "$out"/lib*/libhtmlayout*.a
