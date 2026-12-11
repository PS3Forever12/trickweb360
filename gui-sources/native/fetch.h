#ifndef TRICKWEB_FETCH_H
#define TRICKWEB_FETCH_H

/* Test99-fetch, патч 1/5.
 *
 * fetch() для страничного QuickJS: заявка уходит в один рабочий поток,
 * main loop забирает готовые ответы через fetch_poll() и резолвит Promise.
 * Никакого блокирующего HTTP из JS: на Xenon навигация и так идёт в отдельном
 * потоке, а страница должна продолжать рисоваться.
 */

#include <stdbool.h>
#include <stddef.h>
#include "quickjs.h"

void fetch_init(void);
void fetch_shutdown(void);

/* Разбудить worker (если ещё не запущен) и забрать готовые ответы.
 * Вызывать только из main loop, когда страничный JS не выполняется. */
void fetch_poll(void);

/* Навигация/закрытие вкладки: pending-заявки отклоняются, worker не трогаем. */
void fetch_cancel_all(const char *reason);

unsigned fetch_pending_count(void);
bool fetch_is_busy(void);

/* Регистрирует global.fetch и Response; запоминает ctx/runtime для fetch_poll. */
bool fetch_register(JSContext *ctx, JSRuntime *rt);
void fetch_unregister(void);

/* 1, пока page_script.c выполняет JS (eval или клик). fetch_poll в это время
 * не имеет права трогать runtime: eval идёт в навигационном потоке. */
void fetch_note_js_busy(int busy);

/* Реальный console.log (пишет в default.log строкой "js: ..."). */
void browser_js_log(const char *text);

#endif
