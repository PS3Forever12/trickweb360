#!/bin/bash
N=/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native
cd /root
gcc -O2 -Wall "$N/markup_prune.c" /root/prune_host.c -I "$N" -o /root/prune_host 2>&1 | head -20
echo "compiled=$?"
for page in mdn habr wiki amd pspx-prepass; do
  [ -f "/root/$page.html" ] || continue
  /root/prune_host "/root/$page.html" "/root/cpruned-$page.html" yes
done
