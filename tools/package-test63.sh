#!/bin/bash
set -e
cd /root/xb360-web-src/XB360-WEB-SRC
rel=/mnt/d/1/XB360-WEB-RELEASE/Test63-abutton
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp gui-sources/assets/reader.ttf "$rel/reader.ttf"
cd "$rel"
sha256sum default.xex > default.xex.sha256
ln -sfn Test63-abutton /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
echo '--- sha256 ---'; cat default.xex.sha256
echo '--- latest ---'; readlink /mnt/d/1/XB360-WEB-RELEASE/latest
ELF=/root/xb360-web-src/XB360-WEB-SRC/build-release/TrickWeb360
echo '--- новые строки в ELF ---'
for s in 'input: A page pointer=%d aimed=%d' 'click: A has no target' 'click: A missed at' \
         'click: A followed the link' 'input: Y opens the browser menu' \
         'input: B cancels the running navigation' 'navigation: cancelled by B' \
         'No link here. Right stick aims'; do
  printf '%-46s %s\n' "$s" "$(grep -aoc "$s" $ELF)"
done
echo '--- verify ---'
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
