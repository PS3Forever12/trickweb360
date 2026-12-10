/* Стенд: gumbo (HTML5) → htmlayout (cascade+layout) на РЕАЛЬНЫХ страницах.
   Цель — сравнить с litehtml (tools/host_css.cpp) по времени parse/layout и по высоте
   документа/числу боксов, до портирования в XEX. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <chrono>
#include "htmlayout/htmlayout_c.h"
#include "gumbo.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

static stbtt_fontinfo g_font;
static int g_have_font = 0, g_f_ascent = 1, g_f_descent = 0;

static float advance_for(unsigned cp)
{
    if (!g_have_font)
        return 0.5f;
    int w, h;
    stbtt_GetCodepointHMetrics(&g_font, (int)cp, &w, &h);
    return (float)w / (float)g_f_ascent;
}

static float text_width(const char *t, size_t len, float size)
{
    float sum = 0;
    const unsigned char *p = (const unsigned char *)t, *end = p + len;
    while (p < end) {
        unsigned cp = *p++;
        if (cp >= 0xF0 && p + 2 < end) { cp = ((cp & 7) << 18) | ((*p++ & 63) << 12) | ((*p++ & 63) << 6) | (*p++ & 63); }
        else if (cp >= 0xE0 && p + 1 < end) { cp = ((cp & 15) << 12) | ((*p++ & 63) << 6) | (*p++ & 63); }
        else if (cp >= 0xC0 && p < end) { cp = ((cp & 31) << 6) | (*p++ & 63); }
        sum += (cp == ' ') ? 0.28f : (cp >= 33 ? advance_for(cp) : 0.0f);
    }
    return sum * size;
}

static float tm_measure(void *, const char *text, size_t len, const char *, float size, const char *)
{
    return text_width(text, len, size);
}
static float tm_line(void *, const char *, float size, const char *) { return size * 1.35f; }
static float tm_ascent(void *, const char *, float size, const char *) { return size * 0.85f; }

static std::string read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return "";
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string s((size_t)n, 0);
    if (n > 0 && fread(&s[0], 1, (size_t)n, f) != (size_t)n) s.clear();
    fclose(f);
    return s;
}

static unsigned g_elements = 0, g_texts = 0, g_skipped = 0;

static void build(hl_document *doc, hl_node *parent, GumboNode *node, std::string &inline_css)
{
    if (node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_WHITESPACE) {
        const char *t = node->v.text.text;
        if (t && *t && parent) {
            hl_node *n = hl_node_create_text(doc, t);
            hl_node_append_child(parent, n);
            ++g_texts;
        }
        return;
    }
    if (node->type == GUMBO_NODE_DOCUMENT) {
        GumboVector kids = node->v.element.children;
        for (unsigned i = 0; i < kids.length; ++i)
            build(doc, parent, (GumboNode *)kids.data[i], inline_css);
        return;
    }
    if (node->type != GUMBO_NODE_ELEMENT)
        return;
    GumboElement *el = &node->v.element;
    const char *tag = gumbo_normalized_tagname(el->tag);
    if (el->tag == GUMBO_TAG_SCRIPT || el->tag == GUMBO_TAG_STYLE ||
        el->tag == GUMBO_TAG_LINK || el->tag == GUMBO_TAG_META ||
        el->tag == GUMBO_TAG_TITLE) {
        /* <style> забираем себе, остальное пропускаем вместе с потомками */
        if (el->tag == GUMBO_TAG_STYLE && el->children.length == 1 &&
            ((GumboNode *)el->children.data[0])->type == GUMBO_NODE_TEXT)
            inline_css += ((GumboNode *)el->children.data[0])->v.text.text, inline_css += "\n";
        ++g_skipped;
        return;
    }
    if (!tag || !*tag)
        tag = "div";
    hl_node *n = hl_node_create_element(doc, tag);
    GumboAttribute *id = (GumboAttribute *)gumbo_get_attribute(&el->attributes, "id");
    if (id) hl_node_set_id(n, id->value);
    GumboAttribute *cls = (GumboAttribute *)gumbo_get_attribute(&el->attributes, "class");
    if (cls) hl_node_set_class(n, cls->value);
    GumboAttribute *sty = (GumboAttribute *)gumbo_get_attribute(&el->attributes, "style");
    if (sty) hl_node_set_inline_style(n, sty->value);
    for (unsigned i = 0; i < el->attributes.length; ++i) {
        GumboAttribute *a = (GumboAttribute *)el->attributes.data[i];
        hl_node_set_attr(n, a->name, a->value);
    }
    GumboAttribute *img_w = (GumboAttribute *)gumbo_get_attribute(&el->attributes, "width");
    GumboAttribute *img_h = (GumboAttribute *)gumbo_get_attribute(&el->attributes, "height");
    if (img_w && img_h)
        hl_node_set_intrinsic_size(n, strtof(img_w->value, NULL), strtof(img_h->value, NULL));
    if (!parent)
        hl_document_set_root(doc, n);
    else
        hl_node_append_child(parent, n);
    ++g_elements;
    GumboVector kids = el->children;
    for (unsigned i = 0; i < kids.length; ++i)
        build(doc, n, (GumboNode *)kids.data[i], inline_css);
}

static double ms_since(std::chrono::steady_clock::time_point t0)
{
    return (double)std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now() - t0).count() / 1000.0;
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: host_hl <html> <css-файл|none> [ещё css…]\n"); return 2; }
    std::string ttf = read_file("/root/xb360-web-src/XB360-WEB-SRC/gui-sources/assets/reader.ttf");
    g_have_font = !ttf.empty() && stbtt_InitFont(&g_font, (const unsigned char *)ttf.data(), 0);
    if (g_have_font) {
        int desc = 0, li = 0;
        stbtt_GetFontVMetrics(&g_font, &g_f_ascent, &desc, &li);
        if (g_f_ascent <= 0) g_f_ascent = 1;
    }
    std::string html = read_file(argv[1]);
    if (html.empty()) { printf("нет html\n"); return 3; }

    auto t0 = std::chrono::steady_clock::now();
    GumboOutput *out = gumbo_parse(html.c_str());
    double parse_ms = ms_since(t0);

    hl_document *doc = hl_document_create();
    hl_document_add_ua_stylesheet(doc);
    std::string inline_css;
    auto t1 = std::chrono::steady_clock::now();
    build(doc, nullptr, out->document, inline_css);
    if (!hl_document_get_root(doc)) { printf("host_hl: корень не построен\n"); return 4; }
    double build_ms = ms_since(t1);

    auto t2 = std::chrono::steady_clock::now();
    size_t css_total = 0;
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "none")) continue;
        std::string css = read_file(argv[i]);
        if (!css.empty()) { hl_document_add_stylesheet(doc, css.c_str()); css_total += css.size(); }
    }
    if (!inline_css.empty()) { hl_document_add_stylesheet(doc, inline_css.c_str()); css_total += inline_css.size(); }
    auto t3 = std::chrono::steady_clock::now();
    static hl_text_metrics metrics = { tm_measure, tm_line, tm_ascent, nullptr };
    hl_document_layout(doc, 1220.0f, 664.0f, &metrics);
    double layout_ms = ms_since(t3);
    double css_and_layout = ms_since(t2);
    hl_document_apply_overflow_clipping(doc);

    /* обходим результат: боксы, текстовые прогоны, высота */
    unsigned boxes = 0, runs = 0;
    float max_bottom = 0;
    std::vector<hl_node *> stack;
    if (hl_node *root = hl_document_get_root(doc)) {
        stack.push_back(root);
        while (!stack.empty()) {
            hl_node *n = stack.back();
            stack.pop_back();
            hl_box b;
            if (hl_node_get_box(n, &b)) {
                ++boxes;
                float bottom = b.content_rect.y + b.content_rect.height + b.margin.bottom;
                if (bottom > max_bottom) max_bottom = bottom;
            }
            runs += (unsigned)hl_node_text_run_count(n);
            size_t kc = hl_node_child_count(n);
            for (size_t i = 0; i < kc; ++i)
                if (hl_node *c = hl_node_child_at(n, i))
                    stack.push_back(c);
        }
    }
    printf("host_hl: %s\n", hl_version_string());
    printf("  gumbo parse   = %8.1f ms  (html %zu байт)\n", parse_ms, html.size());
    printf("  dom→hl build  = %8.1f ms  (элементов %u, текстов %u, пропущено %u)\n",
           build_ms, g_elements, g_texts, g_skipped);
    printf("  css+resolve+layout = %8.1f ms  (css %zu байт, из них парс css %.1f ms)\n",
           layout_ms, css_total, css_and_layout - layout_ms);

    /* второй проход без изменений — инкрементальный relayout (это путь скролла) */
    auto t4 = std::chrono::steady_clock::now();
    hl_document_layout_incremental(doc, 1220.0f, 664.0f, &metrics);
    double incr_ms = ms_since(t4);
    auto t5 = std::chrono::steady_clock::now();
    unsigned hits = 0;
    for (int i = 0; i < 500; ++i)
        if (hl_document_hit_test(doc, (float)(i * 2 % 1220), (float)(i * 3 % 660)))
            ++hits;
    double hit_ms = ms_since(t5);
    printf("  incremental relayout = %6.1f ms   hit-test 500 точек = %.1f ms (попаданий %u)\n",
           incr_ms, hit_ms, hits);
    printf("  боксов %u, текстовых прогонов %u, высота документа %.0f px\n", boxes, runs, max_bottom);
    hl_document_destroy(doc);
    gumbo_destroy_output(&kGumboDefaultOptions, out);
    return 0;
}
