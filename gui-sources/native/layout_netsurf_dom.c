#include "layout_netsurf_dom.h"

#include <dom/dom.h>
#include <dom/bindings/hubbub/parser.h>

dom_document *browser_netsurf_parse_utf8(const char *html, size_t length)
{
    if (!html || !length)
        return NULL;

    // The transport and Lexbor/QuickJS pipeline already emits UTF-8.
    dom_hubbub_parser_params params = {0};
    params.enc = "UTF-8";
    params.fix_enc = true;
    dom_document *document = NULL;
    dom_hubbub_parser *parser = NULL;
    if (dom_hubbub_parser_create(&params, &parser, &document) != DOM_HUBBUB_OK)
        return NULL;

    dom_hubbub_error error = dom_hubbub_parser_parse_chunk(
        parser, (const uint8_t *)html, length);
    if (error == DOM_HUBBUB_OK)
        error = dom_hubbub_parser_completed(parser);
    dom_hubbub_parser_destroy(parser);
    if (error != DOM_HUBBUB_OK) {
        dom_node_unref(document);
        return NULL;
    }
    return document;
}
