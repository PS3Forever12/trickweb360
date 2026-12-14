#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
cd "$SRC" || exit 1
ELF=build-release/TrickWeb360
echo '=== что сидит в бинарнике по декодерам ==='
printf 'h264bsd (старый):        %s\n' "$(nm $ELF | grep -c 'h264bsd_decode_mb\|h264bsd_parse_slice_data_cavlc')"
printf 'ffmpeg h264:             %s\n' "$(nm $ELF | grep -c 'ff_h264_')"
printf 'наш шим h264_store_frame: %s\n' "$(nm $ELF | grep -c 'h264_store_frame')"
echo
echo '=== строки лога ==='
for s in 'input: navigation refused, worker still busy url=%s' 'Stopping the current load' \
         'layout: css budget hit applied=%u bytes=%zu, rest skipped' \
         'H.264 Baseline' 'Baseline or High'; do
  printf '%-56s %s\n' "$s" "$(grep -aoc "$s" $ELF)"
done
echo
rel=/mnt/d/1/XB360-WEB-RELEASE/Test71-ffmpeg-css
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp gui-sources/assets/reader.ttf gui-sources/assets/web-*.ttf "$rel/"
cd "$rel"
sha256sum default.xex > default.xex.sha256
sha256sum reader.ttf web-*.ttf > fonts.sha256
ln -sfn Test71-ffmpeg-css /mnt/d/1/XB360-WEB-RELEASE/latest
ls -l
cat default.xex.sha256
cd "$SRC"
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
cmp build-release/TrickWeb360.xex /mnt/d/1/XB360-WEB-RELEASE/latest/default.xex && echo 'release == build'
readlink /mnt/d/1/XB360-WEB-RELEASE/latest
