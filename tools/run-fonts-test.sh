#!/bin/bash
cd /root
g++ -O2 -std=c++17 -I /root/xb360-web-src/XB360-WEB-SRC/gui-sources/native \
    -I /root/xb360-web-src/XB360-WEB-SRC/deps/litehtml/include \
    -I /root/xb360-web-src/XB360-WEB-SRC/deps/stb \
    host_png.cpp layout_host.o image_decode_host.o \
    litehtml-host/liblitehtml.a litehtml-host/src/gumbo/libgumbo.a \
    -lm -lpthread -o host_png
echo "g++=$?"
./host_png /root/fonts-test.png
echo "run=$?"
ls -l /root/fonts-test.png 2>/dev/null
