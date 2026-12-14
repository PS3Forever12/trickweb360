#!/bin/bash
SRC=/root/xb360-web-src/XB360-WEB-SRC
N=$SRC/gui-sources/native
D=$SRC/deps
cd /root || exit 1
gcc -O2 -Wall -c "$N/markup_prune.c" -o /root/markup_prune_host.o 2>&1 | head -20
echo "prune compile=$?"
g++ -O2 -std=c++17 -I "$N" -I "$D/litehtml/include" -I "$D/stb" -c "$N/layout_litehtml.cpp" -o /root/layout_host.o 2>&1 | head -20
g++ -O2 -std=c++17 -I "$N" -I "$D/litehtml/include" -I "$D/stb" \
    host_css.cpp layout_host.o image_decode_host.o /root/markup_prune_host.o \
    litehtml-host/liblitehtml.a litehtml-host/src/gumbo/libgumbo.a \
    plutovg-host/libplutovg.a plutosvg-host/libplutosvg.a -lm -lpthread -o /root/host_css 2>&1 | head -10
echo "link=$?"
echo '=== MDN: все CSS (санитайзер включён) ==='
/root/host_css /root/mdn-pruned.html /root/mdn-sanitized.png 2>&1 | grep -E 'host_css:|layout: (parse|render|canvas|paint|css budget)' | tail -8
echo '=== для сравнения: тот же прогон до санитайзера был parse=1043 ==='
ls -l /root/mdn-*.png
