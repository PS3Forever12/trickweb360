#!/bin/bash
SRC=/root/xb360-web-src/XB360-WEB-SRC
N=$SRC/gui-sources/native
ELF=$SRC/build-release/TrickWeb360
echo '=== наш ли h264bsdDecode (шим) и откуда he "Baseline" строка ==='
nm "$ELF" | grep -w 'h264bsdDecode'
nm "$ELF" | grep -c 'h264bsd'
grep -rn 'H.264 Baseline' "$N"/*.c | head -5
echo
echo '=== включён ли шим в сборку (объект) ==='
ls -l $SRC/build-release/CMakeFiles/TrickWeb360.dir/h264_ffmpeg/ 2>/dev/null | head -4
ls -l $SRC/build-release/CMakeFiles/xb360_h264.dir/ 2>/dev/null | head -6
grep -n 'h264bsd_ffmpeg.c' $SRC/build-release/build.ninja | head -3
grep -n 'deps/h264bsd/src' $SRC/build-release/build.ninja | head -3
