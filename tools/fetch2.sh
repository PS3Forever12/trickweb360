#!/bin/bash
cd /root/libsrc
dl() {
  name=$1; url=$2
  if [ -e "$name" ]; then echo "have $name"; return; fi
  echo "== $name"
  for attempt in 1 2 3 4; do
    if curl -fsSL --retry 3 --connect-timeout 15 --max-time 300 -o "$name.tar.gz" "$url"; then
      mkdir -p "$name" && tar xzf "$name.tar.gz" -C "$name" --strip-components=1 && rm "$name.tar.gz" && echo "ok $name" && return
    fi
    echo "retry $name ($attempt)"; sleep 3
  done
  echo "FAILED $name"
  rm -f "$name.tar.gz"; rmdir "$name" 2>/dev/null
}

dl woff2     https://codeload.github.com/google/woff2/tar.gz/refs/heads/master
dl libnsgif  https://git.netsurf-browser.org/libnsgif.git/snapshot/libnsgif-master.tar.gz
dl libnsbmp  https://git.netsurf-browser.org/libnsbmp.git/snapshot/libnsbmp-master.tar.gz
dl opus      https://codeload.github.com/xiph/opus/tar.gz/refs/heads/main
dl zlib-ng   https://codeload.github.com/zlib-ng/zlib-ng/tar.gz/refs/tags/2.2.4
dl sheenbidi https://codeload.github.com/Tehreer/SheenBidi/tar.gz/refs/heads/master

echo '--- finals ---'
for d in woff2 libnsgif libnsbmp opus zlib-ng sheenbidi plutosvg plutovg; do
  if [ -d "$d" ]; then echo "$d ok $(ls "$d" | head -3 | tr '\n' ' ')"; else echo "$d MISSING"; fi
done
