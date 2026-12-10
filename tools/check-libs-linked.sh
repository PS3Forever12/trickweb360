#!/bin/bash
SRC=/root/xb360-web-src/XB360-WEB-SRC
ELF=$SRC/build-release/TrickWeb360
echo '--- symbols in ELF ---'
for pat in 'hb_shape' 'hb_buffer_guess' 'plutovg_surface' 'plutosvg_document' 'woff2' 'inflate_' 'zlibVersion'; do
  printf '%-22s %s\n' "$pat" "$(nm $ELF 2>/dev/null | grep -c "$pat")"
done
echo '--- harfbuzz objects linked from ---'
nm $ELF 2>/dev/null | grep -c 'hb_'
echo '--- zlib-ng version string ---'
strings $ELF | grep -iE '^zlib ?[0-9]|zlib-ng' | head -5
ls -l /mnt/d/1/XB360-WEB-RELEASE/latest/ | head -12
