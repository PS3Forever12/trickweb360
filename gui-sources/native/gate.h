/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_GATE_H
#define XB360_GATE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { GATE_FIELD_MAX = 128 };

/* Заглушка «включите JavaScript»: pspx "Security Check", DuckDuckGo "anomaly",
 * HumanSign и прочие анти-бот страницы.  Определяется по коду ответа и по
 * характерным меткам в теле. */
bool gate_page_needs_js(const char *body, size_t size, long status);

/* Тот же класс страниц, но конкретно PoW-форма pspx: в теле есть вызовы
 * _gate_init и _gate_challenge. */
bool gate_page_is_pow(const char *body, size_t size);

/* scheme://host[:port] из абсолютного URL.  Возвращает 0 при успехе. */
int gate_origin(const char *url, char *out, size_t capacity);

/* Текст или число поля JSON-ответа: {"token":"abc","ts":1796849541}. */
bool gate_json_text(const char *json, size_t size, const char *field, char *out, size_t capacity);

/* nonce, при котором sha256(token ":" nonce) начинается с четырёх нулей —
 * то же условие, что в скрипте страницы pspx. */
bool gate_find_nonce(const char *token, char *out, size_t capacity);

unsigned long long gate_now_ms(void);
void gate_pause_ms(unsigned long long milliseconds);

#ifdef __cplusplus
}
#endif

#endif
