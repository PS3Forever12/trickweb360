/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_PAGE_SCRIPT_H
#define XB360_PAGE_SCRIPT_H
#include <lexbor/html/interfaces/document.h>
#include "renderer.h"

enum { PAGE_SCRIPT_HTML_LIMIT = 128 * 1024 };
void browser_run_scripts(lxb_html_document_t *document, browser_resource_loader load, void *context);
struct script_run;
struct script_run *browser_script_start(lxb_html_document_t *document, browser_resource_loader load, void *context, const char *address);
bool browser_script_set_form_value(struct script_run *run, lxb_dom_node_t *node, const char *value);
bool browser_script_form_changed(struct script_run *run, const char *id);
bool browser_script_submit(struct script_run *run, lxb_dom_node_t *form,
                           lxb_dom_node_t *submitter, bool *canceled, bool *missing_required);
bool browser_script_take_validation_hint(struct script_run *run);
bool browser_script_click(struct script_run *run, const char *id, bool *canceled);
bool browser_script_timer_due(const struct script_run *run);
/* A3: сколько раз watchdog прерывал скрипты за время работы браузера. */
unsigned browser_script_watchdogs(void);
/* A4: прямоугольники последнего layout (data-xbw-node -> border-box в CSS px
 * документа) для element.getBoundingClientRect. scroll_y — прокрутка окна. */
void browser_script_rects_begin(float scroll_y);
void browser_script_rect_add(const char *serial, float x, float y, float w, float h);
/* A5: формы — method/action последней отправки (для лога при preventDefault)
 * и отложенная нативная отправка из JS (form.submit / form.requestSubmit). */
struct form_submission;
const char *browser_script_form_action(void);
bool browser_script_form_post(void);
bool browser_script_has_pending_submission(void);
bool browser_script_take_pending_submission(struct form_submission *out);
bool browser_script_take_blocked_submit(void);
bool browser_script_tick(struct script_run *run);
void browser_script_close(struct script_run *run);
#endif
