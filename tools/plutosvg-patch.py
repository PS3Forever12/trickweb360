import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'image_decode.c'
bak = pc.with_suffix(pc.suffix + '.bak-plutosvg-' + ts)
shutil.copy(pc, bak)
print('backup:', bak.name)
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

sub('includes nanosvg -> plutosvg',
    '''#include "third_party/nanosvg/nanosvg.h"''',
    '''#include "plutosvg.h"
#include "plutovg.h"''')
sub('remove nanosvg raster include',
    '''#include "third_party/nanosvg/nanosvgrast.h"''',
    '''''')

# Remove bounded_svg function entirely
start = c.index('static bool bounded_svg(const NSVGimage *svg, float scale)')
end = c.index('static enum image_result decode_svg(', start)
c = c[:start] + c[end:]
print('ok: remove bounded_svg')

old = '''static enum image_result decode_svg(const char *data, size_t size, struct browser_image *image, bool page)
{
    if (size > 64 * 1024 || memchr(data, 0, size))
        return IMAGE_REJECTED;
    char *xml = malloc(size + 1);
    if (!xml)
        return IMAGE_REJECTED;
    memcpy(xml, data, size);
    xml[size] = 0;
    NSVGimage *svg = nsvgParse(xml, "px", 96);
    free(xml);
    if (!svg)
        return IMAGE_REJECTED;
    uint32_t *pixels = NULL;
    unsigned width = 0, height = 0;
    if (isfinite(svg->width) && isfinite(svg->height) && svg->width >= 1 && svg->height >= 1 &&
        svg->width <= 8192 && svg->height <= 8192) {
        float longest = fmaxf(svg->width, svg->height);
        float max_side = page ? 640.0f : 1024.0f;
        float scale = fminf(1.0f, max_side / longest);
        width = (unsigned)ceilf(svg->width * scale);
        height = (unsigned)ceilf(svg->height * scale);
        if (bounded_svg(svg, scale)) {
            NSVGrasterizer *raster = nsvgCreateRasterizer();
            if (raster) {
                pixels = image_alloc((size_t)width * height * 4);
                if (pixels)
                    nsvgRasterize(raster, svg, 0, 0, scale, (unsigned char *)pixels, width, height, width * 4);
                nsvgDeleteRasterizer(raster);
            }
        }
    }
    if (pixels) {
        resample_argb((const unsigned char *)pixels, width, height, pixels, width, height, page);
        browser_image_release(image);
        *image = (struct browser_image){.pixels = pixels, .width = width, .height = height,
                                       .source_width = (unsigned)ceilf(svg->width),
                                       .source_height = (unsigned)ceilf(svg->height)};
        browser_image_new_generation(image);
    }
    nsvgDelete(svg);
    return pixels ? IMAGE_READY : IMAGE_REJECTED;
}'''

new = '''/* Test66: PlutoSVG/PlutoVG вместо nanosvg — градиенты, clipPath, маски. */
static enum image_result decode_svg(const char *data, size_t size, struct browser_image *image, bool page)
{
    if (size > 64 * 1024 || memchr(data, 0, size))
        return IMAGE_REJECTED;
    char *xml = malloc(size + 1);
    if (!xml)
        return IMAGE_REJECTED;
    memcpy(xml, data, size);
    xml[size] = 0;
    plutosvg_document_t *document =
        plutosvg_document_load_from_data(xml, (int)size, -1.f, -1.f, free, xml);
    if (!document) {
        free(xml);
        return IMAGE_REJECTED;
    }
    float source_w = plutosvg_document_get_width(document);
    float source_h = plutosvg_document_get_height(document);
    unsigned width = 0, height = 0;
    uint32_t *pixels = NULL;
    if (isfinite(source_w) && isfinite(source_h) && source_w >= 1 && source_h >= 1 &&
        source_w <= 8192 && source_h <= 8192) {
        float longest = fmaxf(source_w, source_h);
        float max_side = page ? 640.0f : 1024.0f;
        float scale = fminf(1.0f, max_side / longest);
        width = (unsigned)ceilf(source_w * scale);
        height = (unsigned)ceilf(source_h * scale);
        if (width && height && (size_t)width * height <= 4 * 1024 * 1024) {
            plutovg_surface_t *surface = plutosvg_document_render_to_surface(
                document, NULL, (int)width, (int)height, NULL, NULL, NULL);
            if (surface) {
                const unsigned char *src = plutovg_surface_get_data(surface);
                int stride = plutovg_surface_get_stride(surface);
                pixels = image_alloc((size_t)width * height * 4);
                if (pixels && src) {
                    for (unsigned y = 0; y < height; ++y)
                        memcpy((unsigned char *)pixels + (size_t)y * width * 4,
                               src + (size_t)y * stride, (size_t)width * 4);
                } else {
                    free(pixels);
                    pixels = NULL;
                }
                plutovg_surface_destroy(surface);
            }
        }
    }
    if (pixels) {
        resample_argb((const unsigned char *)pixels, width, height, pixels, width, height, page);
        browser_image_release(image);
        *image = (struct browser_image){.pixels = pixels, .width = width, .height = height,
                                       .source_width = (unsigned)ceilf(source_w),
                                       .source_height = (unsigned)ceilf(source_h)};
        browser_image_new_generation(image);
    }
    plutosvg_document_destroy(document);
    return pixels ? IMAGE_READY : IMAGE_REJECTED;
}'''
sub('decode_svg plutosvg', old, new)

pc.write_text(c, encoding='utf-8')
print('DONE')
