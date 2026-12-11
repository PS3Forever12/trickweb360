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

bool form_submission_prepare(lxb_dom_node_t *form, lxb_dom_node_t *submitter,
                             const char *document_url, const char *base_href,
                             struct form_submission *out);
void form_submission_free(struct form_submission *form);

#endif
