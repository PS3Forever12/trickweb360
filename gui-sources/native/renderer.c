/* SPDX-License-Identifier: GPL-2.0-only */
#include "renderer.h"

#include <ctype.h>
#include <stdbool.h>
#include <string.h>

static bool matches(const char *text, size_t length, const char *name)
{
    if (length != strlen(name))
        return false;
    for (size_t i = 0; i < length; ++i)
        if (tolower((unsigned char)text[i]) != name[i])
            return false;
    return true;
}

static size_t tag_end(const char *html, size_t length, size_t i)
{
    char quote = 0;
    for (; i < length; ++i) {
        char c = html[i];
        if (quote) {
            if (c == quote)
                quote = 0;
        } else if (c == '"' || c == 39) {
            quote = c;
        } else if (c == '>') {
            break;
        }
    }
    return i;
}

void render_html(const char *html, size_t length, char *out, size_t capacity)
{
    static const char *const hidden_tags[] = {"head", "script", "style", "template"};
    static const char *const block_tags[] = {"p", "br", "li", "div", "h1", "h2", "h3", "section"};
    static const char *const entities[] = {"&amp;", "&lt;", "&gt;", "&quot;", "&#39;", "&nbsp;"};
    static const char decoded[] = "&<>\"' ";
    if (!capacity)
        return;

    const char *hidden = NULL;
    size_t written = 0;
    unsigned column = 0;
    char separator = 0;
    for (size_t i = 0; i < length && written + 1 < capacity;) {
        if (hidden) {
            size_t count = strlen(hidden);
            if (length - i > count + 2 && html[i] == '<' && html[i + 1] == '/' &&
                matches(html + i + 2, count, hidden) &&
                (html[i + count + 2] == '>' || isspace((unsigned char)html[i + count + 2]))) {
                i = tag_end(html, length, i + count + 2);
                if (i < length)
                    ++i;
                hidden = NULL;
            } else {
                ++i;
            }
            continue;
        }
        if (html[i] == '<') {
            if (length - i >= 4 && !memcmp(html + i, "<!--", 4)) {
                i += 4;
                while (length - i >= 3 && memcmp(html + i, "-->", 3))
                    ++i;
                i = length - i >= 3 ? i + 3 : length;
                continue;
            }

            size_t end = tag_end(html, length, i + 1);
            if (end == length)
                break;
            bool closing = html[i + 1] == '/';
            size_t first = i + 1 + closing;
            size_t last = first;
            while (last < end && isalnum((unsigned char)html[last]))
                ++last;
            size_t count = last - first;
            for (size_t j = 0; !closing && j < sizeof(hidden_tags) / sizeof(*hidden_tags); ++j)
                if (matches(html + first, count, hidden_tags[j]))
                    hidden = hidden_tags[j];
            for (size_t j = 0; j < sizeof(block_tags) / sizeof(*block_tags); ++j)
                if (matches(html + first, count, block_tags[j]))
                    separator = '\n'; else {
                for (size_t j = 0; !closing && j < sizeof(hidden_tags) / sizeof(*hidden_tags); ++j)
                    if (matches(html + first, count, hidden_tags[j]))
                        hidden = hidden_tags[j];
                for (size_t j = 0; j < sizeof(block_tags) / sizeof(*block_tags); ++j)
                    if (matches(html + first, count, block_tags[j]))
                        separator = '\n';
            }
            i = end + 1;
            continue;
        }
        unsigned char c = (unsigned char)html[i++];
        if (c == '&') {
            for (size_t j = 0; j < sizeof(entities) / sizeof(*entities); ++j) {
                size_t size = strlen(entities[j]) - 1;
                if (size <= length - i && !memcmp(html + i, entities[j] + 1, size)) {
                    c = (unsigned char)decoded[j];
                    i += size;
                    break;
                }
            }
        }
        if (c <= ' ') {
            if (separator != '\n')
                separator = ' ';
            continue;
        }
        if ((c & 0xC0) != 0x80 && column && (separator || column >= 76)) {
            bool wrap = separator == '\n' || column >= 75;
            if (written + 2 >= capacity)
                break;
            out[written++] = wrap ? '\n' : ' ';
            column = wrap ? 0 : column + 1;
        }
        separator = 0;
        out[written++] = (char)c;
        if ((c & 0xC0) != 0x80)
            ++column;
    }
    out[written] = 0;
}



