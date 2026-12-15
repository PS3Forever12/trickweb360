/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_LAYOUT_LITEHTML_H
#define XB360_LAYOUT_LITEHTML_H

#include "image_decode.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct browser_layout;
typedef char *(*layout_resource)(const char *document, const char *href, size_t *size);

struct browser_layout_image_stats {
    unsigned requested;
    unsigned decoded;
    unsigned fetch_failed;
    unsigned decode_failed;
    unsigned deadline_skipped;
    unsigned budget_skipped;
    unsigned drawn;
    unsigned draw_skipped;
    unsigned culled;
};

struct browser_layout *browser_layout_open(const char *html, size_t length, const char *url,
                                           layout_resource load_css, layout_resource load_image, struct browser_image *image);
struct browser_layout *browser_layout_open_viewport(const char *html, size_t length, const char *url,
                                                    layout_resource load_css, layout_resource load_image,
                                                    unsigned width, unsigned height, struct browser_image *image);
void browser_layout_close(struct browser_layout *layout);
bool browser_layout_scroll(struct browser_layout *layout, int delta, struct browser_image *image);
int browser_layout_scroll_position(const struct browser_layout *layout);
#ifdef XB360_LAYOUT_HTMLAYOUT
struct lxb_dom_node *browser_layout_form_node(struct browser_layout *layout, unsigned x, unsigned y);
struct lxb_dom_node *browser_layout_find_form_node(struct browser_layout *layout, const char *id);
bool browser_layout_repaint_form(struct browser_layout *layout, struct browser_image *image);

bool browser_layout_composite_layers(const struct browser_layout *layout,
                                     const struct browser_image **base,
                                     const struct browser_image **overlay);
bool browser_layout_hit_search_field(struct browser_layout *layout, unsigned x, unsigned y,
                                     const char *name, const char *action);
#endif
bool browser_layout_click_target(struct browser_layout *layout, unsigned x, unsigned y,
                                 char *out, size_t capacity, char *node, size_t node_capacity);
bool browser_layout_click(struct browser_layout *layout, unsigned x, unsigned y, char *out, size_t capacity);
unsigned browser_layout_decoded_images(const struct browser_layout *layout);
unsigned browser_layout_stylesheets(const struct browser_layout *layout);
void browser_layout_image_stats(const struct browser_layout *layout,
                                struct browser_layout_image_stats *stats);

/* Логгер для поэтапной диагностики: без него падение внутри open_viewport
 * неотличимо от зависания.  format-строка в стиле printf. */
typedef void (*browser_layout_logger)(const char *format, ...);
void browser_layout_set_logger(browser_layout_logger logger);

/* A12: загрузка вложенного документа <iframe>. document — базовый URL
 * родителя, href — src (абсолютный или относительный). Возвращает malloc'ом
 * тело (UTF-8, освобождает вызывающий), *size — его длину, final_url —
 * конечный URL после редиректов, *status — HTTP-код (0, если не дошли).
 * NULL — документ не загружен. */
typedef char *(*browser_frame_loader)(const char *document, const char *href, size_t *size,
                                      char *final_url, size_t final_url_capacity, long *status);
void browser_layout_set_frame_loader(browser_frame_loader loader);

/* A4: геометрия для JS getBoundingClientRect. Обходит дерево раскладки и для
 * элементов с атрибутом data-xbw-node отдаёт border-box в CSS-пикселях
 * документа (начало координат — левый верхний угол страницы). */
typedef void (*browser_rect_emit)(void *user, const char *serial, float x, float y, float w, float h);
unsigned browser_layout_export_rects(const struct browser_layout *layout, browser_rect_emit emit, void *user);

/* Масштаб страницы: 100 = один CSS-пиксель на пиксель поверхности.
 * Влияет на все последующие browser_layout_open*. */
void browser_layout_set_zoom_percent(unsigned percent);
unsigned browser_layout_zoom_percent(void);

/* M5: внутреннее разрешение растра в процентах от экрана (100, 75, 67).
 * Раскладка остаётся в полном вьюпорте; увеличивает GPU-пасс. */
void browser_layout_set_render_percent(unsigned percent);
unsigned browser_layout_render_percent(void);

#ifdef __cplusplus
}
#endif
#endif
