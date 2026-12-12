/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_MARKUP_PRUNE_H
#define XB360_MARKUP_PRUNE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct markup_prune_stats {
    unsigned scripts;
    unsigned comments;
    unsigned attributes;
};

/* Вырезает из разметки то, что рендер никогда не увидит: теги script/noscript/
 * template, комментарии, обработчики on-*, aria- и data-атрибуты и пустые
 * пробелы между тегами.  Возвращает буфер (malloc) и его размер, либо NULL,
 * если чистка невозможна/не выгодна.  Память освобождает вызывающий. */
char *markup_prune(const char *html, size_t length, size_t *out_size,
                   struct markup_prune_stats *stats, bool drop_scripts);

/* Test71: CSS-полифиллы, которые litehtml всё равно не понимает, стоят ему
 * кратных секунд парса.  На MDN один файл styles-global.css поднимал
 * layout: parse ms со 120 до 870 мс (на Xenon это ×22 — ~16 с на один файл):
 * внутри @supports сидят правила вида `:root * { --color-…: var(…) }`,
 * которые движок применяет к каждому узлу.  Санитайзер выбрасывает @supports
 * целиком и объявления --переменных, а @layer/@container/@scope разворачивает,
 * оставляя их содержимое обычными правилами.  Возвращает новый буфер (malloc)
 * и его размер либо NULL, если менять почти нечего. */
char *markup_css_sanitize(const char *css, size_t length, size_t *out_size);

#ifdef __cplusplus
}
#endif

#endif
