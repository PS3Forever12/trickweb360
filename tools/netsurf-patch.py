import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'image_decode.c'
shutil.copy(pc, pc.with_suffix(pc.suffix + '.bak-netsurf-' + ts))
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

sub('include netsurf',
    '''#ifdef XB360_JPEG_TURBO
#include <setjmp.h>''',
    '''#ifdef XB360_NETSURF_IMAGES
#include <nsgif.h>
#include <nsbmp.h>
#endif
#ifdef XB360_JPEG_TURBO
#include <setjmp.h>''')

netsurf = r'''
#ifdef XB360_NETSURF_IMAGES
/* Test69: libnsgif из NetSurf вместо стb-декодера GIF.  stb требует, чтобы число
 * кадров совпадало с подсчитанным вручную, и не разбирает disposal method —
 * из-за этого анимации на форумах обрываются на первом кадре.  libnsgif отдаёт
 * готовые ARGB8888-битмапы (на big-endian это наш 0xAARRGGBB) и сам считает
 * задержки. */
struct netsurf_bitmap {
    uint32_t *pixels;
    uint32_t rowspan;
    int width, height;
};

static void *netsurf_bitmap_destroy_wrapper(void *bitmap) { (void)bitmap; return NULL; }

static uint32_t *netsurf_take(struct netsurf_bitmap *bitmap)
{
    uint32_t *pixels = bitmap->pixels;
    bitmap->pixels = NULL;
    return pixels;
}

static void netsurf_bitmap_free(struct netsurf_bitmap *bitmap)
{
    if (!bitmap)
        return;
    free(bitmap->pixels);
    free(bitmap);
}

/* --- GIF --- */
static nsgif_bitmap_t *gif_bitmap_create(int width, int height)
{
    if (width <= 0 || height <= 0 || (size_t)width * (size_t)height > IMAGE_SOURCE_PIXELS)
        return NULL;
    struct netsurf_bitmap *bitmap = calloc(1, sizeof(*bitmap));
    if (!bitmap)
        return NULL;
    bitmap->pixels = calloc((size_t)width * height, sizeof(uint32_t));
    if (!bitmap->pixels) {
        free(bitmap);
        return NULL;
    }
    bitmap->width = width;
    bitmap->height = height;
    bitmap->rowspan = (uint32_t)width;
    return (nsgif_bitmap_t *)bitmap;
}

static void gif_bitmap_destroy(nsgif_bitmap_t *bitmap)
{
    netsurf_bitmap_free((struct netsurf_bitmap *)bitmap);
}

static uint8_t *gif_bitmap_get_buffer(nsgif_bitmap_t *bitmap)
{
    struct netsurf_bitmap *own = (struct netsurf_bitmap *)bitmap;
    return own && own->pixels ? (uint8_t *)own->pixels : NULL;
}

static uint32_t gif_bitmap_get_rowspan(nsgif_bitmap_t *bitmap)
{
    struct netsurf_bitmap *own = (struct netsurf_bitmap *)bitmap;
    return own ? own->rowspan : 0;
}

static const nsgif_bitmap_cb_vt gif_callbacks = {
    gif_bitmap_create, gif_bitmap_destroy, gif_bitmap_get_buffer,
    NULL, NULL, NULL, gif_bitmap_get_rowspan
};

static bool decode_animated_gif_netsurf(const unsigned char *data, size_t size,
                                        unsigned max_frames, struct browser_image *image)
{
    nsgif_t *gif = NULL;
    if (nsgif_create(&gif_callbacks, NSGIF_BITMAP_FMT_ARGB8888, &gif) != NSGIF_OK || !gif)
        return false;
    nsgif_error error = nsgif_data_scan(gif, size, data);
    nsgif_data_complete(gif);
    if (error != NSGIF_OK && error != NSGIF_INSUFFICIENT_IMAGE_DATA &&
        error != NSGIF_INSUFFICIENT_DESCRIPTOR_DATA) {
        nsgif_destroy(gif);
        return false;
    }
    const nsgif_info_t *info = nsgif_get_info(gif);
    if (!info || !info->width || !info->height || info->width > IMAGE_SOURCE_SIDE ||
        info->height > IMAGE_SOURCE_SIDE ||
        (size_t)info->width * info->height > IMAGE_SOURCE_PIXELS) {
        nsgif_destroy(gif);
        return false;
    }
    unsigned count = info->frame_count;
    if (count < 2 || count > max_frames) {
        nsgif_destroy(gif);
        return false;
    }
    size_t pixels_per_frame = (size_t)info->width * info->height;
    uint32_t *frames = image_alloc(pixels_per_frame * count * sizeof(uint32_t));
    int *delays = image_alloc(count * sizeof(int));
    uint32_t *canvas = image_alloc(pixels_per_frame * sizeof(uint32_t));
    if (!frames || !delays || !canvas) {
        free(frames);
        free(delays);
        free(canvas);
        nsgif_destroy(gif);
        return false;
    }
    /* стартовый холст — фон палитры GIF */
    uint32_t background = info->background | 0xff000000u;
    for (size_t i = 0; i < pixels_per_frame; ++i)
        canvas[i] = background;
    uint32_t *history = image_alloc(pixels_per_frame * sizeof(uint32_t));

    bool okay = true;
    unsigned duration = 0, produced = 0;
    for (unsigned step = 0; step < count; ++step) {
        nsgif_rect_t area = {0, 0, 0, 0};
        uint32_t delay_cs = 0, frame = 0;
        if (nsgif_frame_prepare(gif, &area, &delay_cs, &frame) != NSGIF_OK) {
            okay = produced >= 2;
            break;
        }
        nsgif_bitmap_t *bitmap = NULL;
        if (nsgif_frame_decode(gif, frame, &bitmap) != NSGIF_OK || !bitmap) {
            okay = produced >= 2;
            break;
        }
        const uint32_t *source = (const uint32_t *)gif_bitmap_get_buffer(bitmap);
        uint32_t span = gif_bitmap_get_rowspan(bitmap);
        const nsgif_frame_info_t *detail = nsgif_get_frame_info(gif, frame);
        if (history && detail &&
            (detail->disposal == NSGIF_DISPOSAL_RESTORE_PREV ||
             detail->disposal == NSGIF_DISPOSAL_RESTORE_QUIRK))
            for (uint32_t y = area.y0; y < area.y1 && y < info->height; ++y)
                memcpy(history + (size_t)y * info->width,
                       canvas + (size_t)y * info->width,
                       (size_t)(area.x1 - area.x0 < info->width ? area.x1 - area.x0
                                                                : info->width) * sizeof(uint32_t));
        for (uint32_t y = area.y0; y < area.y1 && y < info->height; ++y)
            for (uint32_t x = area.x0; x < area.x1 && x < info->width; ++x) {
                uint32_t pixel = source[(size_t)y * span + x];
                if (pixel >> 24)                            /* не прозрачный */
                    canvas[(size_t)y * info->width + x] = pixel;
            }
        memcpy(frames + (size_t)produced * pixels_per_frame, canvas,
               pixels_per_frame * sizeof(uint32_t));
        unsigned delay = delay_cs * 10u;
        if (delay < 30u)
            delay = 100u;
        delays[produced] = (int)delay;
        duration += delay;
        ++produced;
        if (detail && (detail->disposal == NSGIF_DISPOSAL_RESTORE_BG))
            for (uint32_t y = area.y0; y < area.y1 && y < info->height; ++y)
                for (uint32_t x = area.x0; x < area.x1 && x < info->width; ++x)
                    canvas[(size_t)y * info->width + x] = background;
        else if (history && detail &&
                 (detail->disposal == NSGIF_DISPOSAL_RESTORE_PREV ||
                  detail->disposal == NSGIF_DISPOSAL_RESTORE_QUIRK))
            for (uint32_t y = area.y0; y < area.y1 && y < info->height; ++y)
                memcpy(canvas + (size_t)y * info->width,
                       history + (size_t)y * info->width,
                       (size_t)(area.x1 - area.x0 < info->width ? area.x1 - area.x0
                                                                : info->width) * sizeof(uint32_t));
    }
    free(history);
    nsgif_destroy(gif);
    if (!okay || produced < 2) {
        free(frames);
        free(delays);
        free(canvas);
        return false;
    }
    free(canvas);
    unsigned width = info->width, height = info->height;
    browser_image_release(image);
    *image = (struct browser_image){.pixels = frames, .width = width, .height = height,
                                   .source_width = width, .source_height = height,
                                   .frame_count = produced, .frame_delays = delays,
                                   .duration_ms = duration};
    return true;
}
#endif /* XB360_NETSURF_IMAGES */

'''

anchor = 'unsigned browser_image_frame_at(const struct browser_image *image, uint64_t elapsed_ms)'
assert c.count(anchor) == 1
c = c.replace(anchor, netsurf + anchor, 1)
print('ok: netsurf gif decoder')

sub('use netsurf first',
    '''    if (gif && !page && decode_animated_gif((const unsigned char *)data, size, width, height, image)) {
        browser_image_new_generation(image);
        return IMAGE_READY;
    }''',
    '''    if (gif && !page) {
#ifdef XB360_NETSURF_IMAGES
        unsigned allowed = GIF_DECODE_LIMIT / ((size_t)width * height * 4);
        if (allowed > GIF_FRAME_LIMIT)
            allowed = GIF_FRAME_LIMIT;
        if (decode_animated_gif_netsurf((const unsigned char *)data, size, allowed, image)) {
            browser_image_new_generation(image);
            return IMAGE_READY;
        }
#endif
        if (decode_animated_gif((const unsigned char *)data, size, width, height, image)) {
            browser_image_new_generation(image);
            return IMAGE_READY;
        }
    }''')

pc.write_text(c, encoding='utf-8')
print('DONE image_decode.c')
