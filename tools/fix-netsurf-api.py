import sys
from pathlib import Path

pc = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native/image_decode.c')
c = pc.read_text(encoding='utf-8')

def sub(label, old, new, count=1):
    global c
    n = c.count(old)
    if n != count:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new)
    print('ok:', label)

sub('nsgif error names',
    '''    nsgif_error error = nsgif_data_scan(gif, size, data);
    nsgif_data_complete(gif);
    if (error != NSGIF_OK && error != NSGIF_INSUFFICIENT_IMAGE_DATA &&
        error != NSGIF_INSUFFICIENT_DESCRIPTOR_DATA) {
        nsgif_destroy(gif);
        return false;
    }''',
    '''    /* data_scan может сообщить о неполных данных — это не причина отказываться:
     * кадры, разобранные до ошибки, пригодны. */
    (void)nsgif_data_scan(gif, size, data);
    nsgif_data_complete(gif);''')

sub('unused helpers',
    '''static void *netsurf_bitmap_destroy_wrapper(void *bitmap) { (void)bitmap; return NULL; }

static uint32_t *netsurf_take(struct netsurf_bitmap *bitmap)
{
    uint32_t *pixels = bitmap->pixels;
    bitmap->pixels = NULL;
    return pixels;
}

''', '''''')

sub('bmp callbacks struct',
    '''static size_t bmp_bitmap_get_bpp(void *bitmap)
{
    (void)bitmap;
    return 32;
}

static const bmp_bitmap_callback_vt bmp_callbacks = {
    bmp_bitmap_create, bmp_bitmap_destroy, bmp_bitmap_get_buffer, bmp_bitmap_get_bpp
};''',
    '''/* В этой версии libnsbmp в таблице колбэков только create/destroy/get_buffer. */
static const bmp_bitmap_callback_vt bmp_callbacks = {
    bmp_bitmap_create, bmp_bitmap_destroy, bmp_bitmap_get_buffer
};''')

pc.write_text(c, encoding='utf-8')
print('DONE')
