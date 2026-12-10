#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
N=$SRC/gui-sources/native
D=$SRC/deps
cd /root
python3 - <<'PY'
import struct
w = h = 16
row = 3 * w
pad = (-row) % 4
pixels = b''
for y in range(h):
    line = b''
    for x in range(w):
        line += bytes([255 - x * 15, 64 + y * 10, x * y % 256])
    line += b'\0' * pad
    pixels = line + pixels           # BMP хранит снизу вверх
header = b'BM' + struct.pack('<IHHI', 14 + 40 + len(pixels), 0, 0, 54)
info = struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(pixels), 2835, 2835, 0, 0)
open('/root/test.bmp', 'wb').write(header + info + pixels)
print('test.bmp', len(header + info + pixels))
PY
gcc -O2 -Wall -Wextra -Wno-unused-parameter -DXB360_NETSURF_IMAGES=1 \
    -I "$N" -I "$D/stb" -I "$D/libnsgif/include" -I "$D/libnsbmp/include" -I "$D/plutosvg/source" \
    -I "$D/plutovg/include" \
    "$N/image_decode.c" "$D/libnsgif/src/gif.c" "$D/libnsgif/src/lzw.c" "$D/libnsbmp/src/libnsbmp.c" \
    /root/host_images.c -o /root/host_images \
    /root/plutosvg-host/libplutosvg.a /root/plutovg-host/libplutovg.a -lm 2>&1 | head -30
echo "compile=$?"
/root/host_images "$SRC/gui-sources/assets/motion.gif" /root/host-motion.png gif-0 /root/host-motion.png
/root/host_images /root/test.bmp /root/host-bmp.png only /root/host-bmp.png
/root/host_images "$SRC/gui-sources/assets/earth.jpg" /root/host-jpg.png only /root/host-jpg.png
ls -l /root/host-*.png
