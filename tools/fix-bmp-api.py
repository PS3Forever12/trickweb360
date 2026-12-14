import sys
from pathlib import Path

pc = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native/image_decode.c')
c = pc.read_text(encoding='utf-8')

pairs = [
    ('bmp_destroy(&bmp);', 'bmp_finalise(&bmp);'),
    ('result != BMP_OK && result != BMP_DATA_TRUNCATION', 'result != BMP_OK && result != BMP_INSUFFICIENT_DATA'),
]
for old, new in pairs:
    n = c.count(old)
    if not n:
        print('FAIL', old)
        sys.exit(1)
    c = c.replace(old, new)
    print(f'ok: {old} -> {new} ({n})')

pc.write_text(c, encoding='utf-8')

# проверка, что netsurf-код компилируется на x86 (headers + сигнатуры)
print('заменено')
