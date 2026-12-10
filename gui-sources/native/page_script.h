#ifndef XB360_PAGE_SCRIPT_H
#define XB360_PAGE_SCRIPT_H
#include <lexbor/html/interfaces/document.h>
#include "renderer.h"

enum { PAGE_SCRIPT_HTML_LIMIT = 128 * 1024 };
void browser_run_scripts(lxb_html_document_t *document, browser_resource_loader load, void *context);
struct script_run;
struct script_run *browser_script_start(lxb_html_document_t *document, browser_resource_loader load, void *context);
bool browser_script_click(struct script_run *run, const char *id);
void browser_script_close(struct script_run *run);
#endif
