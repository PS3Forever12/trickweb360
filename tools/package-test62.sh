#!/bin/bash
set -e
cd /root/xb360-web-src/XB360-WEB-SRC
rel=/mnt/d/1/XB360-WEB-RELEASE/Test62-css-budget
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp gui-sources/assets/reader.ttf "$rel/reader.ttf"
cd "$rel"
sha256sum default.xex > default.xex.sha256
ln -sfn Test62-css-budget /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
echo '--- sha256 ---'; cat default.xex.sha256
echo '--- latest ---'; readlink /mnt/d/1/XB360-WEB-RELEASE/latest
echo '--- строки нового лога в ELF ---'
ELF=/root/xb360-web-src/XB360-WEB-SRC/build-release/TrickWeb360
for s in 'layout: css fetch=%u ms bytes=%zu total=%zu href=%s' 'layout: css budget hit' 'layout: css failed' 'free=%uMB allowed=%zu' 'mem: skip graphics'; do
  printf '%-52s %s\n' "$(echo "$s" | cut -c1-52)" "$(grep -aoc "$s" $ELF)"
done
echo '--- verify ---'
cd /root/xb360-web-src/XB360-WEB-SRC
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
