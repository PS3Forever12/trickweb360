/* SPDX-License-Identifier: GPL-2.0-only */
#include "ui.h"
#include "xsdk/text.h"
#include <stddef.h>

#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_IMPLEMENTATION
#include "nuklear.h"

bool ui_surface_open(void);
float ui_text_width(const char *text, int length);
void ui_fill(int x, int y, int w, int h, uint32_t color);
void ui_text(int x, int y, const char *text, int length, uint32_t color);
void ui_surface_present(unsigned width, unsigned height, bool changed);

static float measure(nk_handle handle, float height, const char *text, int length)
{
    (void)handle;
    (void)height;
    return ui_text_width(text, length);
}

static uint32_t argb(struct nk_color color)
{
    return 0xFF000000u | (uint32_t)color.r << 16 | (uint32_t)color.g << 8 | color.b;
}

void ui_about_draw(const struct ui_state *ui, unsigned width, unsigned height)
{
    if (width < UI_WIDTH || height < UI_HEIGHT)
        return;
    if (!ui_surface_open()) {
        xsdk_text_draw(32, 200, 1, 0xFFFFFFFF, "About XB360 WEB 45");
        xsdk_text_draw(32, 232, 1, 0xFFFFFFFF, "D-pad Down, A: Export log to USB");
        xsdk_text_draw(32, 264, 1, 0xFFFFFFFF, ui->status ? "USB export complete or unavailable" : "B: Back");
        return;
    }
    static bool rendered;
    static unsigned selection;
    static const char *status;
    bool changed = !rendered || selection != ui->selection || status != ui->status;
    if (changed) {
        struct nk_context ctx;
        const struct nk_user_font font = {.height = 23, .width = measure};
        if (!nk_init_default(&ctx, &font))
            return;
        ctx.style.window.padding = nk_vec2(0, 0);
        ui_fill(0, 0, UI_WIDTH, UI_HEIGHT, argb(ctx.style.window.background));
        if (nk_begin(&ctx, "About", nk_rect(0, 0, UI_WIDTH, UI_HEIGHT), NK_WINDOW_NO_SCROLLBAR)) {
            nk_layout_space_begin(&ctx, NK_STATIC, UI_HEIGHT, 4);
            nk_layout_space_push(&ctx, nk_rect(12, 12, 416, 28));
            nk_label(&ctx, ui->selection == 0 ? "> О браузере" : "О браузере", NK_TEXT_LEFT);
            nk_layout_space_push(&ctx, nk_rect(12, 51, 416, 28));
            nk_label(&ctx, "XB360 WEB 45", NK_TEXT_LEFT);
            nk_layout_space_push(&ctx, nk_rect(4, 96, 432, 34));
            if (ui->selection == 1)
                ctx.style.button.normal = ctx.style.button.hover;
            nk_button_label(&ctx, "Экспорт лога на USB");
            nk_layout_space_push(&ctx, nk_rect(12, 136, 416, 28));
            nk_label(&ctx, ui->status ? ui->status : "B - назад", NK_TEXT_LEFT);
            nk_layout_space_end(&ctx);
        }
        nk_end(&ctx);
        const struct nk_command *command;
        nk_foreach(command, &ctx) {
            if (command->type == NK_COMMAND_RECT_FILLED) {
                const struct nk_command_rect_filled *r = (const void *)command;
                ui_fill(r->x, r->y, r->w, r->h, argb(r->color));
            } else if (command->type == NK_COMMAND_TEXT) {
                const struct nk_command_text *t = (const void *)command;
                ui_text(t->x, t->y, t->string, t->length, argb(t->foreground));
            }
        }
        nk_free(&ctx);
        rendered = true;
        selection = ui->selection;
        status = ui->status;
    }
    ui_surface_present(width, height, changed);
}
