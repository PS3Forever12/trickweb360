// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include "plot_list.h"

int main(void)
{
    struct plot_list list = {0};
    const struct redraw_context ctx = { .plot = &browser_netsurf_plotters, .priv = &list };
    const struct plotter_table *plot = ctx.plot;
    const struct rect viewport = { 0, 0, 1280, 720 };
    const struct rect outside[] = {
        { -40, 0, -20, 200 }, { 1300, 0, 1440, 200 },
        { 0, -40, 200, -20 }, { 0, 750, 200, 820 },
        { 100, 100, 20, 20 },
    };
    for (size_t i = 0; i < sizeof(outside) / sizeof(*outside); ++i) {
        plot_list_reset(&list, viewport);
        assert(plot->clip(&ctx, &outside[i]) == NSERROR_OK);
        assert(list.clip.x0 == list.clip.x1 || list.clip.y0 == list.clip.y1);
    }
    plot_list_reset(&list, viewport);

    const plot_style_t style = {0};
    const plot_font_style_t font = {0};
    const struct rect bounds = { 10, 20, 30, 40 };
    int points[] = { -30, 20, 50, 60, 2, 14 };
    float commands[] = { PLOTTER_PATH_MOVE, 0, 0, PLOTTER_PATH_LINE, 10, 20, PLOTTER_PATH_CLOSE };
    const float matrix[] = { 2, 0, 0, 2, 5, 6 };
    const char empty[] = "";
    assert(plot->group_start(&ctx, "fixture") == NSERROR_OK);
    assert(plot->clip(&ctx, &viewport) == NSERROR_OK);
    assert(plot->rectangle(&ctx, &style, &bounds) == NSERROR_OK);
    assert(plot->line(&ctx, &style, &bounds) == NSERROR_OK);
    assert(plot->polygon(&ctx, &style, points, 3) == NSERROR_OK);
    assert(plot->path(&ctx, &style, commands, sizeof(commands) / sizeof(*commands), matrix) == NSERROR_OK);
    assert(plot->bitmap(&ctx, NULL, 10, 20, 30, 40, 0, BITMAPF_REPEAT_X) == NSERROR_OK);
    assert(plot->text(&ctx, &font, 10, 20, empty, 0) == NSERROR_OK);
    assert(plot->arc(&ctx, &style, 10, 20, 5, 90, 180) == NSERROR_OK);
    assert(plot->disc(&ctx, &style, 10, 20, 6) == NSERROR_OK);
    assert(plot->group_end(&ctx) == NSERROR_OK);

    for (unsigned kind = 0; kind < PLOT_COUNT; ++kind)
        assert(list.types[kind] == 1);

    points[0] = 0;
    commands[1] = 30;
    assert(list.ops[4].data.polygon.points[0] == -30);
    assert(list.ops[5].data.path.points[1] == 0);
    assert(list.ops[5].bbox.x1 == 25 && list.ops[5].bbox.y1 == 46);
    assert(list.ops[6].bbox.x0 == 0 && list.ops[6].bbox.x1 == 1280);
    assert(list.ops[7].data.text.bytes == empty);
    assert(!plot->flush && !plot->option_knockout);
    plot_list_destroy(&list);
    assert(!list.ops && !list.count);
}
