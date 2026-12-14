#include "form_submission.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lexbor/html/html.h>

static lxb_dom_node_t *node(lxb_dom_element_t *root, const char *id)
{
    lxb_dom_element_t *element = lxb_dom_element_by_id(root, (const lxb_char_t *)id, strlen(id));
    assert(element);
    return lxb_dom_interface_node(element);
}

int main(void)
{
    const char html[] =
        "<input id=external form=f required>"
        "<form id=f><input required disabled><input required readonly>"
        "<input type=hidden required>"
        "<textarea id=note required></textarea><input id=mark type=checkbox required>"
        "<input name=group type=radio required><input id=radio name=group type=radio>"
        "<select id=single required><option value=''>Choose</option><option>One</option></select>"
        "<select required multiple><option id=multi>Two</option></select>"
        "<select id=list required size=2><option>Three</option></select>"
        "<button id=send>Send</button><button id=skip formnovalidate>Skip</button></form>"
        "<form><input type=radio name=group checked></form>"
        "<form id=optional novalidate><input required><button id=sendoptional>Send</button></form>";
    lxb_html_document_t *doc = lxb_html_document_create();
    assert(lxb_html_document_parse(doc, (const lxb_char_t *)html, strlen(html)) == LXB_STATUS_OK);
    lxb_dom_element_t *root = lxb_dom_document_element(lxb_dom_interface_document(doc));
    lxb_dom_node_t *submitter = node(root, "send");
    lxb_dom_node_t *form = form_submitter_owner(submitter);
    assert(form);
    assert(!form_required_missing(form, node(root, "skip")));
    assert(!form_required_missing(node(root, "optional"), node(root, "sendoptional")));
    assert(form_required_missing(form, submitter));
    assert(form_control_set_value(node(root, "external"), "ok"));
    assert(form_required_missing(form, submitter));
    assert(form_control_set_value(node(root, "note"), "ok"));
    assert(form_required_missing(form, submitter));
    const char *controls[] = {"mark", "radio", "single", "multi", "list"};
    for (size_t i = 0; i < sizeof(controls) / sizeof(*controls); ++i) {
        assert(form_required_missing(form, submitter));
        assert(form_control_activate(node(root, controls[i])));
    }
    assert(!form_required_missing(form, submitter));
    lxb_html_document_destroy(doc);
    puts("PASS: required text, checkbox, radio group, select and novalidate");
}
