#!/bin/bash
SRC=/root/xb360-web-src/XB360-WEB-SRC
N=$SRC/gui-sources/native
D=$SRC/deps
cd /root || exit 1
gcc -O2 -Wall -Wextra -Wno-unused-parameter -I "$N" -c "$N/markup_prune.c" -o /root/markup_prune_host.o
g++ -O2 -std=c++17 -I "$N" -I "$D/litehtml/include" -I "$D/stb" -c "$N/layout_litehtml.cpp" -o /root/layout_host.o 2>&1 | head -5
g++ -O2 -std=c++17 -I "$N" -I "$D/litehtml/include" -I "$D/stb" \
    host_css.cpp layout_host.o image_decode_host.o markup_prune_host.o \
    litehtml-host/liblitehtml.a litehtml-host/src/gumbo/libgumbo.a \
    plutovg-host/libplutovg.a plutosvg-host/libplutosvg.a -lm -lpthread -o /root/host_css 2>&1 | head -5
gcc -O2 -Wall -I "$N" prune_host.c markup_prune_host.o -o /root/prune_host
gcc -O2 -Wall -I "$N" css_check.c markup_prune_host.o -o /root/css_check

echo '=== 1. pruner: переносы строк в <pre> сохранены ==='
/root/prune_host /root/mdn.html /root/mdn-pruned.html yes
python3 - <<'PY'
import re
raw = open('/root/mdn.html', encoding='utf-8', errors='replace').read()
out = open('/root/mdn-pruned.html', encoding='utf-8', errors='replace').read()
for label, text in (('исходник', raw), ('после prune', out)):
    pre = re.findall(r'<pre[^>]*>(.*?)</pre>', text, re.S)
    print(f'{label:14} блоков pre={len(pre):3}  переносов внутри={sum(b.count(chr(10)) for b in pre):5}')
PY

echo
echo '=== 2. MDN: парс с настоящими CSS ==='
/root/host_css /root/mdn-pruned.html /root/mdn-final.png 2>&1 | grep -E 'layout: (parse|render|paint)|host_css: /' | tail -5
echo '   (до санитайзера CSS на этой же странице было parse=1043 мс; без CSS вовсе — 120 мс)'

echo
echo '=== 3. санитайзер CSS на MDN и wiki ==='
/root/css_check /root/mdn-css/styles-global.545b9476ebe03110.css /root/mdn-css/wiki.css
