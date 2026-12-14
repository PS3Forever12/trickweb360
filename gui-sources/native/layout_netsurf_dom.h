#ifndef TRICKWEB360_LAYOUT_NETSURF_DOM_H
#define TRICKWEB360_LAYOUT_NETSURF_DOM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct dom_document;

/* Returns an owned LibDOM reference. Release it with dom_node_unref(). */
struct dom_document *browser_netsurf_parse_utf8(const char *html, size_t length);

#ifdef __cplusplus
}
#endif

#endif
