#include "page_script.h"
#include "form_submission.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lexbor/html/html.h>

const char *browser_ca_file(void) { return NULL; }

int main(void)
{
    const char html[] =
        "<main id=outer><form id=f method=post action=/form>"
        "<input id=token name=token type=hidden value=before>"
        "<textarea id=note name=note>Before</textarea>"
        "<input id=required required><input id=manual required value=ready></form></main>"
        "<button id=send form=f name=which value=send>Send</button>"
        "<script>"
        "const f=document.getElementById('f'), send=document.getElementById('send');"
        "const required=document.getElementById('required'),manual=document.getElementById('manual');"
        "let invalidCount=0;"
        "f.addEventListener('invalid',()=>f.setAttribute('data-bubbled','yes'));"
        "required.addEventListener('invalid',e=>{"
        " if(e.cancelable&&!e.bubbles&&e.target.getAttribute('id')==='required'&&++invalidCount===3)"
        "   f.setAttribute('data-invalid','yes');"
        " e.preventDefault();"
        "});"
        "if(!f.checkValidity()&&!required.reportValidity()) f.setAttribute('data-checked','yes');"
        "f.addEventListener('submit',e=>{"
        " if(e.type==='submit'&&e.cancelable&&e.bubbles&&e.target.getAttribute('id')==='f'&&"
        "    e.submitter.getAttribute('id')==='send'){"
        " document.getElementById('token').value='after';"
        " document.getElementById('note').value='Changed';"
        " }});"
        "document.getElementById('outer').addEventListener('submit',e=>{"
        " e.preventDefault();"
        " if(e.defaultPrevented) f.setAttribute('data-canceled','yes');"
        "}, {once:true});"
        "</script>";
    lxb_html_document_t *doc = lxb_html_document_create();
    assert(lxb_html_document_parse(doc, (const lxb_char_t *)html, strlen(html)) == LXB_STATUS_OK);
    lxb_dom_element_t *root = lxb_dom_document_element(lxb_dom_interface_document(doc));
    struct script_run *run = browser_script_start(doc, NULL, NULL, "https://example.com/");
    assert(run);
    lxb_dom_node_t *submitter = lxb_dom_interface_node(lxb_dom_element_by_id(root, (const lxb_char_t *)"send", 4));
    lxb_dom_node_t *form = form_submitter_owner(submitter);
    assert(form);
    bool canceled, missing;
    lxb_dom_element_t *element = lxb_dom_interface_element(form);
    assert(lxb_dom_element_has_attribute(element, (const lxb_char_t *)"data-checked", 12));
    assert(!browser_script_take_validation_hint(run));
    assert(browser_script_submit(run, form, submitter, &canceled, &missing) && missing);
    assert(lxb_dom_element_has_attribute(element, (const lxb_char_t *)"data-invalid", 12));
    assert(!lxb_dom_element_has_attribute(element, (const lxb_char_t *)"data-bubbled", 12));
    assert(!lxb_dom_element_has_attribute(element, (const lxb_char_t *)"data-canceled", 13));
    assert(!browser_script_take_validation_hint(run));
    lxb_dom_node_t *required = lxb_dom_interface_node(lxb_dom_element_by_id(root, (const lxb_char_t *)"required", 8));
    lxb_dom_node_t *manual = lxb_dom_interface_node(lxb_dom_element_by_id(root, (const lxb_char_t *)"manual", 6));
    assert(form_control_set_value(required, "ready") && form_control_set_value(manual, ""));
    browser_script_submit(run, form, submitter, &canceled, &missing);
    assert(missing && browser_script_take_validation_hint(run));
    assert(!browser_script_take_validation_hint(run));
    assert(form_control_set_value(manual, "ready"));
    assert(browser_script_submit(run, form, submitter, &canceled, &missing) && canceled && !missing);
    assert(lxb_dom_element_has_attribute(lxb_dom_interface_element(form), (const lxb_char_t *)"data-canceled", 13));
    assert(browser_script_submit(run, form, submitter, &canceled, &missing) && !canceled && !missing);
    struct form_submission post;
    assert(form_submission_from_button(submitter, "https://example.com/", NULL, &post));
    assert(post.post && !strcmp(post.request.body, "token=after&note=Changed&which=send"));
    form_submission_free(&post);
    browser_script_close(run);
    lxb_html_document_destroy(doc);
    puts("PASS: validity methods, invalid event, hint suppression, submit and edited POST fields");
}
