#!/bin/bash
SRC=/root/xb360-web-src/XB360-WEB-SRC
cd "$SRC" || exit 1
cmake -S gui-sources/native -B build-release -DXB360_H264_FFMPEG=ON > /root/conf71.log 2>&1
echo CONFIGURE=$?
tail -4 /root/conf71.log
cmake --build build-release --target TrickWeb360 --parallel 4 > /root/build-test71.log 2>&1
echo BUILD=$?
grep -nE 'error:|undefined reference|FAILED' /root/build-test71.log | head -25
ls -l build-release/TrickWeb360.xex 2>/dev/null
