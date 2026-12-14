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

# --- ресемплинг из uint32 ARGB (netsurf отдаёт именно uint32, а не байты RGBA) ---
sub('resample_argb32',
    '''enum { GIF_DECODE_LIMIT = 2 * 1024 * 1024, GIF_FRAME_LIMIT = 64 };''',
    '''/* NetSurf отдаёт готовые uint32-пиксели (на big-endian это 0xAARRGGBB), поэтому
 * для его результатов нужен отдельный ресемплер: resample_argb читает байты RGBA. */
static void resample_argb32(const uint32_t *source, unsigned width, unsigned height,
                            uint32_t *pixels, unsigned out_width, unsigned out_height,
                            bool preserve_alpha)
{
    for (unsigned y = 0; y < out_height; ++y) {
        unsigned y0 = y * height / out_height, y1 = (y + 1) * height / out_height;
        for (unsigned x = 0; x < out_width; ++x) {
            unsigned x0 = x * width / out_width, x1 = (x + 1) * width / out_width;
            unsigned red = 0, green = 0, blue = 0, opacity = 0;
            for (unsigned row = y0; row < y1; ++row) {
                for (unsigned col = x0; col < x1; ++col) {
                    uint32_t value = source[(size_t)row * width + col];
                    unsigned alpha = (value >> 24) & 0xffu, inverse = 255 - alpha;
                    unsigned r = (value >> 16) & 0xffu, g = (value >> 8) & 0xffu, b = value & 0xffu;
                    if (preserve_alpha) {
                        opacity += alpha;
                        red += r * alpha;
                        green += g * alpha;
                        blue += b * alpha;
                    } else {
                        red += (r * alpha + 16 * inverse) / 255;
                        green += (g * alpha + 23 * inverse) / 255;
                        blue += (b * alpha + 34 * inverse) / 255;
                    }
                }
            }
            unsigned area = (x1 - x0) * (y1 - y0);
            uint32_t alpha = preserve_alpha ? opacity / area : 255;
            unsigned divisor = preserve_alpha ? opacity : area;
            pixels[(size_t)y * out_width + x] = divisor ? alpha << 24 |
                (red / divisor) << 16 | (green / divisor) << 8 | (blue / divisor) : 0;
        }
    }
}

enum { GIF_DECODE_LIMIT = 2 * 1024 * 1024, GIF_FRAME_LIMIT = 64 };''')

# --- GIF: учитываем лимиты текстуры ---
sub('gif size limits',
    '''    const nsgif_info_t *info = nsgif_get_info(gif);
    if (!info || !info->width || !info->height || info->width > IMAGE_SOURCE_SIDE ||
        info->height > IMAGE_SOURCE_SIDE ||
        (size_t)info->width * info->height > IMAGE_SOURCE_PIXELS) {
        nsgif_destroy(gif);
        return false;
    }''',
    '''    const nsgif_info_t *info = nsgif_get_info(gif);
    if (!info || !info->width || !info->height || info->width > IMAGE_SOURCE_SIDE ||
        info->height > IMAGE_SOURCE_SIDE ||
        (size_t)info->width * info->height > IMAGE_SOURCE_PIXELS) {
        nsgif_destroy(gif);
        return false;
    }
    unsigned out_width = info->width, out_height = info->height;
    while (out_width > IMAGE_TEXTURE_SIDE || out_height > IMAGE_TEXTURE_SIDE ||
           (size_t)out_width * out_height > IMAGE_TEXTURE_PIXELS / 4) {
        out_width = (out_width + 1) / 2;
        out_height = (out_height + 1) / 2;
    }''')

sub('gif frames scaled',
    '''    free(canvas);
    /* info указывает внутрь gif — размеры берём из сохранённой копии. */
    unsigned width = gif_width, height = gif_height;
    browser_image_release(image);
    *image = (struct browser_image){.pixels = frames, .width = width, .height = height,
                                   .source_width = width, .source_height = height,
                                   .frame_count = produced, .frame_delays = delays,
                                   .duration_ms = duration};
    return true;''',
    '''    free(canvas);
    uint32_t *pixels = frames;
    if (out_width != gif_width || out_height != gif_height) {
        uint32_t *scaled = image_alloc((size_t)out_width * out_height * produced * sizeof(uint32_t));
        if (scaled) {
            for (unsigned i = 0; i < produced; ++i)
                resample_argb32(frames + (size_t)i * gif_width * gif_height, gif_width, gif_height,
                                scaled + (size_t)i * out_width * out_height,
                                out_width, out_height, true);
            free(frames);
            pixels = scaled;
        } else {
            out_width = gif_width;
            out_height = gif_height;
        }
    }
    browser_image_release(image);
    *image = (struct browser_image){.pixels = pixels, .width = out_width, .height = out_height,
                                   .source_width = gif_width, .source_height = gif_height,
                                   .frame_count = produced, .frame_delays = delays,
                                   .duration_ms = duration};
    return true;''')

sub('gif pixels per frame uses source size',
    '''    size_t pixels_per_frame = (size_t)info->width * info->height;
    uint32_t *frames = image_alloc(pixels_per_frame * count * sizeof(uint32_t));''',
    '''    size_t pixels_per_frame = (size_t)info->width * info->height;
    uint32_t *frames = image_alloc(pixels_per_frame * count * sizeof(uint32_t));
    if ((size_t)pixels_per_frame * count * sizeof(uint32_t) > 12 * 1024 * 1024) {
        nsgif_destroy(gif);
        return false;
    }''')

# --- BMP: тот же ресемплер ---
sub('bmp resample',
    '''    resample_argb((const unsigned char *)source, width, height, pixels, out_width, out_height, page);''',
    '''    resample_argb32(source, width, height, pixels, out_width, out_height, page);''')

pc.write_text(c, encoding='utf-8')
print('DONE')
