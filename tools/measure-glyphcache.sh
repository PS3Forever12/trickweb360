#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
N=$SRC/gui-sources/native
NEW=$(ls -t "$N"/layout_litehtml.cpp.bak-glyphcache-* | head -1)
echo "старый файл: $NEW"
cd /root
cp -f "$NEW" /root/layout_old.cpp
g++ -O2 -std=c++17 -I "$N" -I "$SRC/deps/litehtml/include" -I "$SRC/deps/stb" \
    -c /root/layout_old.cpp -o /root/layout_old.o
for variant in new old; do
  obj=/root/layout_host.o; [ "$variant" = old ] && obj=/root/layout_old.o
  g++ -O2 -std=c++17 -I "$N" -I "$SRC/deps/litehtml/include" -I "$SRC/deps/stb" \
      host_scroll.cpp "$obj" image_decode_host.o \
      litehtml-host/liblitehtml.a litehtml-host/src/gumbo/libgumbo.a -lm -lpthread -o /root/host_scroll_$variant
done
for page in mdn wiki habr; do
  echo "== $page"
  /root/host_scroll_new "/root/cpruned-$page.html" "https://x/" 15 | sed 's/^/  cache: /'
  /root/host_scroll_old "/root/cpruned-$page.html" "https://x/" 15 | sed 's/^/  без:   /'
done
