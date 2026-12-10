#!/bin/bash
set -e
cd /root/xb360-web-src/XB360-WEB-SRC
rel=/mnt/d/1/XB360-WEB-RELEASE/Test65-links
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp gui-sources/assets/reader.ttf "$rel/reader.ttf"
cp gui-sources/assets/web-bold.ttf gui-sources/assets/web-italic.ttf \
   gui-sources/assets/web-bolditalic.ttf gui-sources/assets/web-mono.ttf "$rel/"
cd "$rel"
sha256sum default.xex > default.xex.sha256
sha256sum reader.ttf web-*.ttf > fonts.sha256
ln -sfn Test65-links /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
echo '--- sha256 ---'; cat default.xex.sha256
echo '--- latest ---'; readlink /mnt/d/1/XB360-WEB-RELEASE/latest
ELF=/root/xb360-web-src/XB360-WEB-SRC/build-release/TrickWeb360
echo '--- новые строки в ELF ---'
for s in 'click: A missed at %u,%u links=%u' 'click: A has no target (aimed=%d) links=%u' \
         'No link here. Right stick aims'; do
  printf '%-50s %s\n' "$s" "$(grep -aoc "$s" $ELF)"
done
echo '--- verify ---'
cd /root/xb360-web-src/XB360-WEB-SRC
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
