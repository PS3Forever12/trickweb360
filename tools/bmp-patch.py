import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'image_decode.c'
shutil.copy(pc, pc.with_suffix(pc.suffix + '.bak-bmp-' + ts))
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

bmp_code = r'''
#ifdef XB360_NETSURF_IMAGES
/* --- BMP/ICO (libnsbmp).  До этого BMP вообще не декодировался: stb-путь в
 * decode_image принимает только png/jpeg/gif.  libnsbmp пишет ARGB в нативный
 * uint32, то есть на big-endian это ровно наш 0xAARRGGBB. */
struct bmp_bitmap {
    uint32_t *pixels;
    int width, height;
};

static void *bmp_bitmap_create(int width, int height, unsigned int state)
{
    (void)state;
    if (width <= 0 || height <= 0 || (size_t)width * (size_t)height > IMAGE_SOURCE_PIXELS)
        return NULL;
    struct bmp_bitmap *bitmap = calloc(1, sizeof(*bitmap));
    if (!bitmap)
        return NULL;
    bitmap->pixels = calloc((size_t)width * height, sizeof(uint32_t));
    if (!bitmap->pixels) {
        free(bitmap);
        return NULL;
    }
    bitmap->width = width;
    bitmap->height = height;
    return bitmap;
}

static void bmp_bitmap_destroy(void *bitmap)
{
    struct bmp_bitmap *own = bitmap;
    if (!own)
        return;
    free(own->pixels);
    free(own);
}

static unsigned char *bmp_bitmap_get_buffer(void *bitmap)
{
    struct bmp_bitmap *own = bitmap;
    return own && own->pixels ? (unsigned char *)own->pixels : NULL;
}

static size_t bmp_bitmap_get_bpp(void *bitmap)
{
    (void)bitmap;
    return 32;
}

static const bmp_bitmap_callback_vt bmp_callbacks = {
    bmp_bitmap_create, bmp_bitmap_destroy, bmp_bitmap_get_buffer, bmp_bitmap_get_bpp
};

static enum image_result decode_bmp(const char *data, size_t size,
                                    struct browser_image *image, bool page)
{
    bmp_image bmp = {0};
    if (bmp_create(&bmp, (bmp_bitmap_callback_vt *)&bmp_callbacks) != BMP_OK)
        return IMAGE_REJECTED;
    /* libnsbmp не изменяет вход — const снимается из- сигнатуры библиотеки. */
    if (bmp_analyse(&bmp, size, (uint8_t *)(uintptr_t)data) != BMP_OK) {
        bmp_destroy(&bmp);
        return IMAGE_REJECTED;
    }
    if (!bmp.width || !bmp.height || bmp.width > IMAGE_SOURCE_SIDE ||
        bmp.height > IMAGE_SOURCE_SIDE ||
        (size_t)bmp.width * bmp.height > IMAGE_SOURCE_PIXELS) {
        bmp_destroy(&bmp);
        return IMAGE_REJECTED;
    }
    bmp_result result = bmp_decode(&bmp);
    if (result != BMP_OK && result != BMP_DATA_TRUNCATION) {
        bmp_destroy(&bmp);
        return IMAGE_REJECTED;
    }
    struct bmp_bitmap *bitmap = bmp.bitmap;
    uint32_t *source = bitmap ? bitmap->pixels : NULL;
    if (!source) {
        bmp_destroy(&bmp);
        return IMAGE_REJECTED;
    }
    unsigned width = bmp.width, height = bmp.height;
    unsigned out_width = width, out_height = height;
    while (out_width > IMAGE_TEXTURE_SIDE || out_height > IMAGE_TEXTURE_SIDE ||
           (size_t)out_width * out_height > IMAGE_TEXTURE_PIXELS) {
        out_width = (out_width + 1) / 2;
        out_height = (out_height + 1) / 2;
    }
    uint32_t *pixels = image_alloc((size_t)out_width * out_height * sizeof(*pixels));
    if (!pixels) {
        bmp_destroy(&bmp);
        return IMAGE_REJECTED;
    }
    resample_argb((const unsigned char *)source, width, height, pixels, out_width, out_height, page);
    browser_image_release(image);
    *image = (struct browser_image){.pixels = pixels, .width = out_width, .height = out_height,
                                   .source_width = width, .source_height = height};
    bmp_destroy(&bmp);
    browser_image_new_generation(image);
    return IMAGE_READY;
}
#endif /* XB360_NETSURF_IMAGES */

'''

anchor = 'unsigned browser_image_frame_at(const struct browser_image *image, uint64_t elapsed_ms)'
assert c.count(anchor) == 1
c = c.replace(anchor, bmp_code + anchor, 1)
print('ok: decode_bmp')

sub('bmp dispatch',
    '''    static const unsigned char png[] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    static const unsigned char jpeg[] = {255, 216, 255};
    bool gif = size >= 6 && (!memcmp(data, "GIF87a", 6) || !memcmp(data, "GIF89a", 6));''',
    '''    static const unsigned char png[] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    static const unsigned char jpeg[] = {255, 216, 255};
    bool gif = size >= 6 && (!memcmp(data, "GIF87a", 6) || !memcmp(data, "GIF89a", 6));
#ifdef XB360_NETSURF_IMAGES
    if (size >= 14 && data[0] == 'B' && data[1] == 'M')
        return decode_bmp(data, size, image, page);
#endif''')

pc.write_text(c, encoding='utf-8')
print('DONE')
