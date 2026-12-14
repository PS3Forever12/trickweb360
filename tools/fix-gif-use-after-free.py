import sys
from pathlib import Path

pc = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native/image_decode.c')
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

sub('capture size before destroy',
    '''    unsigned count = info->frame_count;
    if (count < 2 || count > max_frames) {''',
    '''    unsigned count = info->frame_count;
    const unsigned gif_width = info->width, gif_height = info->height;
    const uint32_t gif_background = info->background | 0xff000000u;
    if (count < 2 || count > max_frames) {''')

sub('background local',
    '''    /* стартовый холст — фон палитры GIF */
    uint32_t background = info->background | 0xff000000u;''',
    '''    /* стартовый холст — фон палитры GIF */
    uint32_t background = gif_background;''')

sub('frame size after destroy',
    '''    free(canvas);
    unsigned width = info->width, height = info->height;
    browser_image_release(image);''',
    '''    free(canvas);
    /* info указывает внутрь gif — размеры берём из сохранённой копии. */
    unsigned width = gif_width, height = gif_height;
    browser_image_release(image);''')

pc.write_text(c, encoding='utf-8')
print('DONE')
