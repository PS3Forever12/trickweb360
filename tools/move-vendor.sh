#!/bin/bash
set -e
SRC=/root/libsrc
DST=/root/xb360-web-src/XB360-WEB-SRC/deps
for name in plutosvg plutovg woff2 zlib-ng opus sheenbidi harfbuzz libnsgif libnsbmp; do
  if [ -d "$DST/$name" ]; then echo "already in deps: $name"; continue; fi
  [ -d "$SRC/$name" ] || { echo "MISSING $name"; continue; }
  rsync -a --exclude '.git' --exclude 'tests' --exclude 'test' --exclude 'docs' "$SRC/$name/" "$DST/$name/"
  echo "copied $name"
done
echo '=== hashes / versions ==='
for name in plutosvg plutovg libnsgif libnsbmp; do
  printf '%-12s %s %s\n' "$name" "$(git -C $DST/$name rev-parse HEAD 2>/dev/null)" "$(git -C $DST/$name config --get remote.origin.url 2>/dev/null)"
done
printf 'woff2        %s\n' "$(grep -o 'VERSION [0-9.]*' $DST/woff2/CMakeLists.txt | head -1)"
printf 'zlib-ng      %s\n' "$(grep -E 'set\(VERSION' $DST/zlib-ng/CMakeLists.txt | head -1)"
printf 'opus         %s\n' "$(grep -E 'OPUS_PACKAGE_VERSION' $DST/opus/VERSION 2>/dev/null || echo '?')"
printf 'harfbuzz     %s\n' "$(grep -E 'HARFBUZZ_VERSION' $DST/harfbuzz/VERSION 2>/dev/null || echo '?')"
printf 'sheenbidi    %s\n' "$(grep -E 'project\(SheenBidi VERSION' $DST/sheenbidi/CMakeLists.txt | head -1)"
du -sh $DST/{plutosvg,plutovg,woff2,zlib-ng,opus,sheenbidi,harfbuzz,libnsgif,libnsbmp} 2>/dev/null
