#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
S=$SRC
rel=/mnt/d/1/XB360-WEB-RELEASE/Test69-speed-images
mkdir -p "$rel"
cp "$SRC/build-release/TrickWeb360.xex" "$rel/default.xex"
cp "$SRC/gui-sources/assets/reader.ttf" "$SRC/gui-sources/assets/web-"*.ttf "$rel/"
cd "$rel"
sha256sum default.xex > default.xex.sha256
sha256sum reader.ttf web-*.ttf > fonts.sha256
rm -rf /mnt/d/1/XB360-WEB-RELEASE/Test69-speed
ln -sfn Test69-speed-images /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
echo '--- sha256 ---'; cat default.xex.sha256
echo '--- latest ---'; readlink /mnt/d/1/XB360-WEB-RELEASE/latest
ELF=$SRC/build-release/TrickWeb360
echo '--- что видно в ELF ---'
for s in 'html: pruned bytes' 'nsgif_create' 'bmp_analyse' 'plutovg_surface_create' 'hb_shape' 'ConvertWOFF2ToTTF' '1.3.1.zlib-ng' '0.18.0'; do
  printf '%-26s %s\n' "$s" "$(grep -aoc "$s" $ELF)"
done
echo '--- verify ---'
cd "$SRC"
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
