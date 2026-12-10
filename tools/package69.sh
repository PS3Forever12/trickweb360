#!/bin/bash
set -e
cd /root/xb360-web-src/XB360-WEB-SRC
ELF=build-release/TrickWeb360
echo '--- новые строки в ELF ---'
for s in 'html: pruned bytes=%zu scripts=%u comments=%u attrs=%u' 'markup_prune' 'glyph_cache'; do
  printf '%-58s %s\n' "$s" "$(grep -aoc "$s" $ELF)"
done
echo '--- стек потока навигации ---'
objdump -d --no-show-raw-insn $ELF 2>/dev/null | grep -A 40 '<start_navigation' | grep -m1 -B 0 'li.*r[0-9]*,4096\|lis.*r[0-9]*,-1' || echo '(не проверено статически)'
strings -a $ELF | grep -c 'html: pruned'

rel=/mnt/d/1/XB360-WEB-RELEASE/Test69-speed
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp gui-sources/assets/reader.ttf gui-sources/assets/web-*.ttf "$rel/"
cd "$rel"
sha256sum default.xex > default.xex.sha256
sha256sum reader.ttf web-*.ttf > fonts.sha256
ln -sfn Test69-speed /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
echo '--- sha256 ---'; cat default.xex.sha256
echo '--- latest ---'; readlink /mnt/d/1/XB360-WEB-RELEASE/latest
cd /root/xb360-web-src/XB360-WEB-SRC
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
