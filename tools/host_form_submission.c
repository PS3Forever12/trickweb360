#include "form_submission.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lexbor/html/html.h>
int main(int argc, char **argv){
 assert(argc==2 && !transport_start());
 const char html[]="<input form=f name=extra value=1><form id=f method=post action=/form>"
 "<input id=user name=user value=old><input id=pass name=password type=password>"
 "<input type=hidden name=csrf value=fixture>"
 "<fieldset disabled><legend><input name=legend value=ok></legend><input name=omit value=no></fieldset>"
 "<input id=check type=checkbox name=mark><input type=radio name=mark checked value=old><input id=radio type=radio name=mark value=two>"
 "<textarea name=note>one\ntwo</textarea><select id=pick name=pick><option>A</option><option disabled>skip</option><option value=B>B</option></select>"
 "<button id=get name=which value=\"a b+\xD1\x8F\" formmethod=get formaction=results?old=1#section>Get</button>"
 "<button name=which value=first>One</button><button id=second name=which value=second>Two</button></form>";
 lxb_html_document_t *doc=lxb_html_document_create();
 assert(lxb_html_document_parse(doc,(const lxb_char_t*)html,strlen(html))==LXB_STATUS_OK);
 lxb_dom_element_t *root=lxb_dom_document_element(lxb_dom_interface_document(doc));
 lxb_dom_element_t *user=lxb_dom_element_by_id(root,(const lxb_char_t*)"user",4);
 lxb_dom_element_t *pass=lxb_dom_element_by_id(root,(const lxb_char_t*)"pass",4);
 assert(form_control_kind(lxb_dom_interface_node(user))==FORM_CONTROL_TEXT);
 assert(form_control_kind(lxb_dom_interface_node(pass))==FORM_CONTROL_PASSWORD);
 assert(form_control_set_value(lxb_dom_interface_node(user),"alice"));
 assert(form_control_set_value(lxb_dom_interface_node(pass),"test"));
 const char *controls[] = {"check", "radio", "pick"};
 for (unsigned i = 0; i < sizeof(controls) / sizeof(*controls); ++i) {
    lxb_dom_element_t *control = lxb_dom_element_by_id(root, (const lxb_char_t *)controls[i], strlen(controls[i]));
    assert(control && form_control_activate(lxb_dom_interface_node(control)));
 }
 lxb_dom_element_t *button=lxb_dom_element_by_id(root,(const lxb_char_t*)"second",6);
 struct form_submission post;
 assert(form_submission_from_button(lxb_dom_interface_node(button),argv[1],NULL,&post)&&post.post);
 struct page page;
 char error[256];
 assert(!transport_web_request(post.url,NULL,&post.request,&page,error,sizeof(error)));
 assert(page.status==200 && !strcmp(page.body,"session=ok"));
 free_page(&page);
 assert(!fetch_page(argv[1],NULL,&page,error,sizeof(error)));
 assert(page.status==200 && !strcmp(page.body,"session=ok"));
 free_page(&page);
 form_submission_free(&post);
 lxb_dom_element_t *get=lxb_dom_element_by_id(root,(const lxb_char_t*)"get",3);
 struct form_submission query;
 assert(form_submission_from_button(lxb_dom_interface_node(get),argv[1],"/base/",&query)&&!query.post);
 assert(strstr(query.url,"/base/results?extra=1&"));
 assert(strstr(query.url,"&which=a+b%2B%D1%8F#section"));
 assert(!strstr(query.url,"old=1"));
 assert(!fetch_page(query.url,NULL,&page,error,sizeof(error)));
 assert(page.status==200 && !strcmp(page.body,"session=ok"));
 free_page(&page);
 form_submission_free(&query);
 lxb_html_document_destroy(doc);
 transport_stop();
}
