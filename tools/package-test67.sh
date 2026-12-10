#!/bin/bash
set -e
cd /root/xb360-web-src/XB360-WEB-SRC
rel=/mnt/d/1/XB360-WEB-RELEASE/Test67-quickjs018
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp gui-sources/assets/reader.ttf gui-sources/assets/web-*.ttf "$rel/"
cd "$rel"
sha256sum default.xex > default.xex.sha256
sha256sum reader.ttf web-*.ttf > fonts.sha256
ln -sfn Test67-quickjs018 /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
echo '--- sha256 ---'; cat default.xex.sha256
echo '--- latest ---'; readlink /mnt/d/1/XB360-WEB-RELEASE/latest
ELF=/root/xb360-web-src/XB360-WEB-SRC/build-release/TrickWeb360
echo '--- версия QuickJS-NG в бинарнике ---'
strings "$ELF" | grep -E '^0\.1[0-9]\.[0-9]+$' | head -3
strings "$ELF" | grep -c 'array-like length exceeds browser limit'
echo '--- verify ---'
cd /root/xb360-web-src/XB360-WEB-SRC
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
