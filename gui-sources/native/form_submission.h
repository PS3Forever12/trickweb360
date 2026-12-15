/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICKWEB360_FORM_SUBMISSION_H
#define TRICKWEB360_FORM_SUBMISSION_H

#include "transport.h"

typedef struct lxb_dom_node lxb_dom_node_t;

struct form_submission {
    char url[512];
    bool post;
    struct web_request request;
    struct web_form_field *fields;
    size_t count;
};

enum form_control_kind { FORM_CONTROL_NONE, FORM_CONTROL_TEXT, FORM_CONTROL_PASSWORD, FORM_CONTROL_SUBMIT,
                         FORM_CONTROL_CHECKBOX, FORM_CONTROL_RADIO, FORM_CONTROL_SELECT, FORM_CONTROL_OPTION };
enum form_control_kind form_control_kind(lxb_dom_node_t *node);
lxb_dom_node_t *form_control_owner(lxb_dom_node_t *node);
lxb_dom_node_t *form_submitter_owner(lxb_dom_node_t *submitter);
typedef void (*form_invalid_callback)(lxb_dom_node_t *control, void *context);
bool form_visit_invalid(lxb_dom_node_t *target, form_invalid_callback callback, void *context);
bool form_skips_validation(lxb_dom_node_t *form, lxb_dom_node_t *submitter);
bool form_required_missing(lxb_dom_node_t *form, lxb_dom_node_t *submitter);
const char *form_control_node_id(lxb_dom_node_t *node);
bool form_control_activate(lxb_dom_node_t *node);
bool form_control_checked(lxb_dom_node_t *node);
bool form_control_disabled(lxb_dom_node_t *node);
lxb_dom_node_t *form_checked_radio_peer(lxb_dom_node_t *node);
void form_restore_checked(lxb_dom_node_t *node, bool checked, lxb_dom_node_t *peer);
lxb_dom_node_t *form_option_select(lxb_dom_node_t *option);
lxb_dom_node_t *form_selected_option(lxb_dom_node_t *select);
bool form_control_set_value(lxb_dom_node_t *node, const char *value);
bool form_submission_from_button(lxb_dom_node_t *submitter, const char *document_url,
                                 const char *base_href, struct form_submission *out);

bool form_submission_prepare(lxb_dom_node_t *form, lxb_dom_node_t *submitter,
                             const char *document_url, const char *base_href,
                             struct form_submission *out);
/* A6: собрать только поля формы (текстовые, без файлов) — для JS FormData(form). */
bool form_collect_fields(lxb_dom_node_t *form, lxb_dom_node_t *submitter,
                         struct form_submission *out);
void form_submission_free(struct form_submission *form);

#endif
