#!/bin/bash
SRC=/root/xb360-web-src/XB360-WEB-SRC
N=$SRC/gui-sources/native
D=$SRC/deps
cd /root
gcc -O2 -Wall -Wextra -Wno-unused-parameter -DXB360_NETSURF_IMAGES=1 -I "$N" -I "$D/stb" \
    -I "$D/libnsgif/include" -I "$D/libnsbmp/include" -I "$D/plutosvg/source" -I "$D/plutovg/include" \
    -c "$N/markup_prune.c" -o /root/markup_prune_new.o 2>&1 | head -10
gcc -O2 -Wall /root/prune_host.c "$N/markup_prune.c" -I "$N" -o /root/prune_host 2>&1 | head -5
for page in mdn habr wiki amd; do
  [ -f "/root/$page.html" ] && /root/prune_host "/root/$page.html" "/root/cpruned-$page.html" yes | sed "s/^/$page /"
done
for page in mdn habr wiki; do
  /root/host_count "https://x/" "/root/$page.html" 2>&1 | grep 'host:' | sed "s/^/orig  /"
  /root/host_count "https://x/" "/root/cpruned-$page.html" 2>&1 | grep 'host:' | sed "s/^/prune /"
done
for page in mdn habr wiki; do
  /root/host_render "/root/$page.html" "/root/render-$page-orig.png" "https://x/" >/dev/null 2>&1
  /root/host_render "/root/cpruned-$page.html" "/root/render-$page-pruned.png" "https://x/" >/dev/null 2>&1
  if cmp -s "/root/render-$page-orig.png" "/root/render-$page-pruned.png"; then
    echo "$page: PNG идентичны"
  else
    echo "$page: ВНИМАНИЕ — PNG различаются"
  fi
done
