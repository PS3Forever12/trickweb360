#!/bin/bash
cd /root
mkdir -p /root/libsrc
cd /root/libsrc

fetch() {
  name=$1; url=$2
  if [ -d "$name" ]; then echo "have $name"; return; fi
  echo "== clone $name"
  timeout 180 git clone --depth 1 "$url" "$name" 2>&1 | tail -2
}

fetch woff2     https://github.com/google/woff2.git
fetch plutosvg  https://github.com/sammycage/plutosvg.git
fetch plutovg   https://github.com/sammycage/plutovg.git
fetch libnsgif  https://github.com/dajobe/libnsgif.git
fetch libnsbmp  https://github.com/dajobe/libnsbmp.git
fetch opus      https://github.com/xiph/opus.git
fetch zlib-ng   https://github.com/zlib-ng/zlib-ng.git
fetch harfbuzz  https://github.com/harfbuzz/harfbuzz.git
fetch sheenbidi https://github.com/Tehreer/SheenBidi.git

echo '--- results ---'
for d in */; do
  if [ -d "$d/.git" ]; then
    echo "$d $(git -C "$d" rev-parse --short HEAD) $(git -C "$d" log -1 --format=%cd --date=short)"
  else
    echo "$d MISSING"
  fi
done
