#include "form_submission.h"
#include "renderer.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lexbor/html/html.h>

const char *browser_ca_file(void) { return NULL; }

static bool snapshot_contains(struct live_markup *page, const char *expected)
{
    size_t size;
    char *snapshot = live_markup_snapshot(page, &size);
    assert(snapshot && size);
    const bool found = strstr(snapshot, expected) != NULL;
    free(snapshot);
    return found;
}

static bool snapshot_control(struct live_markup *page, const char *html_id, char *runtime_id)
{
    size_t size;
    char *snapshot = live_markup_snapshot(page, &size);
    lxb_html_document_t *doc = lxb_html_document_create();
    assert(snapshot && doc &&
           lxb_html_document_parse(doc, (const lxb_char_t *)snapshot, size) == LXB_STATUS_OK);
    lxb_dom_element_t *root = lxb_dom_document_element(lxb_dom_interface_document(doc));
    lxb_dom_element_t *element = lxb_dom_element_by_id(root, (const lxb_char_t *)html_id, strlen(html_id));
    assert(element);
    lxb_dom_node_t *node = lxb_dom_interface_node(element);
    if (runtime_id)
        snprintf(runtime_id, 16, "%s", form_control_node_id(node));
    const bool checked = form_control_checked(node);
    lxb_html_document_destroy(doc);
    free(snapshot);
    return checked;
}

int main(void)
{
    const char html[] =
        "<main id=parent><form id=f method=post action=/form>"
        "<input id=check type=checkbox name=mark>"
        "<input id=first type=radio name=group checked>"
        "<input id=second type=radio name=group>"
        "<input id=editor name=text>"
        "<button id=send onclick='this.removeAttribute(&quot;onclick&quot;);return false'>Go</button>"
        "</form><a id=link href=/old>Link</a><p id=status></p></main>"
        "<script>"
        "const check=document.getElementById('check'), first=document.getElementById('first'),"
        " second=document.getElementById('second'), f=document.getElementById('f'),"
        " parent=document.getElementById('parent'), status=document.getElementById('status');"
        "const trace=[];"
        "const ac=new AbortController();check.addEventListener('click',()=>trace.push('aborted'),{signal:ac.signal});"
        "ac.abort();"
        "window.addEventListener('click',e=>trace.push(e.composedPath().at(-1)===window&&e.eventPhase===1?'win':'bad'),true);"
        "parent.addEventListener('click',e=>trace.push(e.eventPhase===1?'cap':'bad'),true);"
        "check.addEventListener('click',e=>{trace.push(this===window&&e.isTrusted&&e.target.checked?'target':'bad');"
        " e.preventDefault();},{once:true,passive:true});"
        "check.onclick=function(e){trace.push('handler');this.onclick=null;return false;};"
        "parent.addEventListener('click',()=>{trace.push('bubble');status.textContent=trace.join(',');});"
        "f.addEventListener('input',()=>{status.textContent+=':input';});"
        "f.addEventListener('change',()=>{status.textContent+=':change';});"
        "second.addEventListener('click',e=>{status.textContent=second.checked&&!first.checked?'radio preactivated':'bad';"
        "e.preventDefault();},{once:true});"
        "document.getElementById('editor').onclick=()=>false;"
        "f.onsubmit=function(){this.onsubmit=null;return false;};"
        "document.getElementById('link').onclick=function(){this.setAttribute('href','next');trace.length=0;};"
        "const bus=new EventTarget(), ev=new CustomEvent('unused');"
        "ev.initCustomEvent('sample',false,true,42);"
        "bus.addEventListener('sample',{handleEvent(e){"
        "if(e.detail===42&&!e.isTrusted&&e.composedPath()[0]===bus){e.returnValue=false;}"
        "}});"
        "if(!bus.dispatchEvent(ev)&&ev.defaultPrevented&&ev.composedPath().length===0)"
        " status.setAttribute('data-event-ok','yes');"
        "</script>";
    struct live_markup *page = live_markup_open(html, sizeof(html) - 1, NULL, NULL, "https://example.test/");
    assert(page);
    assert(snapshot_contains(page, "data-event-ok"));
    char check[16], second[16], editor[16], send[16], link[16];
    snapshot_control(page, "check", check);
    snapshot_control(page, "second", second);
    snapshot_control(page, "editor", editor);
    snapshot_control(page, "send", send);
    snapshot_control(page, "link", link);
    bool canceled;
    assert(live_markup_click(page, link, &canceled) && !canceled);
    char url[256];
    assert(live_markup_link_url(page, link, "https://example.test/old/", "/base/", url, sizeof(url)));
    assert(!strcmp(url, "https://example.test/base/next"));

    bool edit;
    assert(live_markup_click_control(page, check, &edit) && !edit);
    assert(snapshot_contains(page, "win,cap,target,handler,bubble"));
    assert(!snapshot_control(page, "check", NULL));
    assert(live_markup_click_control(page, check, &edit) && !edit);
    assert(snapshot_control(page, "check", NULL) && snapshot_contains(page, ":input:change"));

    assert(live_markup_click_control(page, second, &edit) && !edit);
    assert(snapshot_contains(page, "radio preactivated"));
    assert(snapshot_control(page, "first", NULL) && !snapshot_control(page, "second", NULL));
    live_markup_click_control(page, editor, &edit);
    assert(!edit);

    struct form_submission post = {0};
    bool changed, missing;
    assert(!live_markup_submit(page, send, "https://example.test/", NULL, &post, &changed, &missing));
    assert(!live_markup_submit(page, send, "https://example.test/", NULL, &post, &changed, &missing));
    assert(live_markup_submit(page, send, "https://example.test/", NULL, &post, &changed, &missing));
    assert(post.post && strstr(post.request.body, "mark=on"));
    form_submission_free(&post);
    live_markup_close(page);
    puts("PASS: native click propagation, abort, passive/once, rollback, canceled editor and form submission");
}
