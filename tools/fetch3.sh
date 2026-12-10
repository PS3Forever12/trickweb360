#!/bin/bash
cd /root/libsrc
try() {
  name=$1; shift
  for url in "$@"; do
    echo "== $name <- $url"
    if curl -fsSL --connect-timeout 15 --max-time 180 -o "$name.tar.gz" "$url"; then
      rm -rf "$name"; mkdir -p "$name"
      if tar xzf "$name.tar.gz" -C "$name" --strip-components=1 2>/dev/null; then
        rm -f "$name.tar.gz"; echo "OK $name"; return 0
      fi
      echo "bad archive $url"
    fi
    rm -f "$name.tar.gz"
  done
  echo "FAILED $name"
}

try libnsgif \
  https://git.netsurf-browser.org/libnsgif.git/snapshot/libnsgif-HEAD.tar.gz \
  https://codeload.github.com/netsurf-browser/libnsgif/tar.gz/refs/heads/master \
  https://codeload.github.com/dajobe/libnsgif/tar.gz/refs/heads/main
try libnsbmp \
  https://git.netsurf-browser.org/libnsbmp.git/snapshot/libnsbmp-HEAD.tar.gz \
  https://codeload.github.com/netsurf-browser/libnsbmp/tar.gz/refs/heads/master
try harfbuzz \
  https://codeload.github.com/harfbuzz/harfbuzz/tar.gz/refs/tags/10.2.0

for d in woff2 libnsgif libnsbmp opus zlib-ng sheenbidi harfbuzz; do
  [ -d "$d" ] && echo "$d ok" || echo "$d MISSING"
done
