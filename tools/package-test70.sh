#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
rel=/mnt/d/1/XB360-WEB-RELEASE/Test70-cancel-fix
cd "$SRC" || exit 1
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp -f /mnt/d/1/XB360-WEB-RELEASE/Test53b-height/reader.ttf "$rel/" 2>/dev/null || cp gui-sources/assets/reader.ttf "$rel/"
cp -f gui-sources/assets/web-bold.ttf gui-sources/assets/web-italic.ttf \
      gui-sources/assets/web-bolditalic.ttf gui-sources/assets/web-mono.ttf "$rel/"
cd "$rel"
sha256sum default.xex > default.xex.sha256
sha256sum reader.ttf web-*.ttf > fonts.sha256
ln -sfn Test70-cancel-fix /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
echo '--- sha256 ---'; cat default.xex.sha256
echo '--- reader.ttf (этот же файл во всех релизах Test55+) ---'
sha256sum reader.ttf
echo '--- latest ---'; readlink /mnt/d/1/XB360-WEB-RELEASE/latest
cmp "$SRC/build-release/TrickWeb360.xex" default.xex && echo 'release == build'
