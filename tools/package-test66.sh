#!/bin/bash
set -e
cd /root/xb360-web-src/XB360-WEB-SRC
rel=/mnt/d/1/XB360-WEB-RELEASE/Test66-visual-libs
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp gui-sources/assets/reader.ttf gui-sources/assets/web-*.ttf "$rel/"
cd "$rel"
sha256sum default.xex > default.xex.sha256
sha256sum reader.ttf web-*.ttf > fonts.sha256
ln -sfn Test66-visual-libs /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
echo '--- sha256 ---'; cat default.xex.sha256
echo '--- latest ---'; readlink /mnt/d/1/XB360-WEB-RELEASE/latest
ELF=/root/xb360-web-src/XB360-WEB-SRC/build-release/TrickWeb360
echo '--- строки библиотек в ELF ---'
for s in 'layout: webfont family=%s' 'plutosvg_version_string' 'ConvertWOFF2ToTTF' 'PLUTOVG' 'plutovg_surface_create'; do
  printf '%-34s %s\n' "$s" "$(grep -aoc "$s" $ELF)"
done
echo '--- verify ---'
cd /root/xb360-web-src/XB360-WEB-SRC
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
