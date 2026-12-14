// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the exact L2 metrics and compare against the CPU raster pen. */
#ifndef L2_TEXT_SOURCE
#define L2_TEXT_SOURCE "../gui-sources/netsurf-l1/text_layout.c"
#endif
#include L2_TEXT_SOURCE
#include <time.h>

css_fixed nscss_screen_dpi;

static const struct {
    const char *name, *text;
    size_t probe, expected;
} cases[] = {
    {"information", "information", 5, 11},
    {"seventh", "seventh", 4, 7},
    {"long", "antidisestablishmentarianismantidisestablishmentarianismunbrokenlongword", 15, 71},
    {"url", "https://example.com/averylongpathwithoutspaces", 12, 45},
    {"hyphen", "well-known", 7, 5},
    {"nbsp", "alpha\xc2\xa0" "beta", 7, 11},
    {"cyrillic", "И\xcc\x86од молоко", 4, 9},
};

static int raster_advance(const struct plot_font_style *style, const char *text, size_t length)
{
    struct run run;
    if (shape(style, text, length, &run) != NSERROR_OK)
        return INT_MIN;
    float pen = 0;
    for (unsigned i = 0; i < run.count; ++i)
        pen += run.glyphs[i].x_advance * run.scale;
    hb_buffer_destroy(run.buffer);
    return lroundf(pen);
}

static bool byte_boundary(const char *text, size_t length, size_t index)
{
    return index <= length && (index == length ||
           ((unsigned char)text[index] & 0xc0) != 0x80);
}

int main(void)
{
    if (browser_netsurf_text_init() != NSERROR_OK)
        return 2;
    unsigned failures = 0, widths = 0;
    int max_delta = 0;
    for (unsigned scale = 100; scale <= 150; scale += 50) {
        struct plot_font_style style = {
            .size = 12 * PLOT_STYLE_SCALE * scale / 100, .weight = 400
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
            const char *text = cases[i].text;
            const size_t length = strlen(text);
            const size_t expected = i == 2 || i == 3 ? length : cases[i].expected;
            int avail, width, actual;
            size_t offset;
            if (text_width(&style, text, cases[i].probe, &avail) != NSERROR_OK ||
                text_width(&style, text, length, &width) != NSERROR_OK)
                return 2;
            const clock_t start = clock();
            if (split(&style, text, length, avail, &offset, &actual) != NSERROR_OK)
                return 2;
            const double ms = 1000.0 * (clock() - start) / CLOCKS_PER_SEC;
            const bool byte = offset > 0 && byte_boundary(text, length, offset);
            const bool word = offset == expected;
            printf("layout: split avail=%d ret=%zu byte=%d word=%d ms=%.3f case=%s scale=%u expected=%zu width=%d actual=%d\n",
                   avail, offset, byte, word, ms, cases[i].name, scale, expected, width, actual);
            failures += !(byte && word);
            for (int x = 0; x <= width; ++x) {
                if (position(&style, text, length, x, &offset, &actual) != NSERROR_OK)
                    return 2;
                if (!byte_boundary(text, length, offset) || (i == 6 && offset == 2))
                    ++failures;
            }
            int center_actual;
            if (position(&style, text, length, width / 2, &offset, &center_actual) != NSERROR_OK)
                return 2;
            printf("position case=%s scale=%u x=%d byte=%zu actual=%d\n",
                   cases[i].name, scale, width / 2, offset, center_actual);
            const int delta = abs(width - raster_advance(&style, text, length));
            if (delta > max_delta)
                max_delta = delta;
            failures += delta > 1;
            ++widths;
        }
        const char *extra[] = {"AV office Latin", "Привет мир", "abc def ghi"};
        for (unsigned i = 0; i < 3; ++i) {
            const size_t length = strlen(extra[i]);
            int width;
            if (text_width(&style, extra[i], length, &width) != NSERROR_OK)
                return 2;
            const int delta = abs(width - raster_advance(&style, extra[i], length));
            if (delta > max_delta)
                max_delta = delta;
            failures += delta > 1;
            ++widths;
        }
    }
    printf("width_samples=%u max_delta=%d failures=%u\n", widths, max_delta, failures);
    browser_netsurf_text_destroy();
    return failures != 0;
}
