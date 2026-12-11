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
 "<input type=checkbox name=mark checked><input type=radio name=mark checked value=two>"
 "<textarea name=note>one\ntwo</textarea><select name=pick><option>A</option><option selected value=B>B</option></select>"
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
 lxb_html_document_destroy(doc);
 transport_stop();
}
