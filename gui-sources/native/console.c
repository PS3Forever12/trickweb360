#include "ui/ui.h"
#include "home_screen.h"
#include "device_screen.h"
#include "storage_device.h"
#include "media_screen.h"
#include "search_screen.h"
#include "site_screen.h"
#include "audio_wav.h"
#include "image_view.h"
#include "gfx360/gfx.h"
#ifdef XB360_LAYOUT
#include "layout_litehtml.h"
#endif
#ifdef XB360_LEXBOR
#include "html_preprocess.h"
#include "charset.h"
#include "gate.h"
#include "page_script.h"
#endif
#ifdef XB360_VIDEO
#include "video_mp4.h"
#include "video_range.h"
#ifdef XB360_HLS
#include "video_hls.h"
#endif
#endif
#include "transport.h"
#include "renderer.h"
#include "fault.h"
#ifdef XB360_LEXBOR
#include "fetch.h"
#endif
#include "certificates.h"

#include <stdbool.h>
#include <curl/curl.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "xsdk/gpu.h"
#include "xsdk/display.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/text.h"
#include "xsdk/xam.h"

#include "display_mode.h"

/* Геометрия интерфейса больше не захардкожена под 720p: базовые числа (30/188/58)
 * пересчитываются пропорционально высоте реальной поверхности — см. display_mode.c.
 * Страница при этом занимает ВЕСЬ экран, а HUD рисуется поверх неё. */
enum { PAGE_TEXT_BYTES = 16 * 1024 };
static struct browser_display g_display;
/* Картинки можно выключить (меню → Images). Нужно не для «экономии», а как
 * штатный обходной путь: если декодер какого-то формата падает на железе,
 * страница всё равно открывается и читается. Значение хранится в game:/images.txt. */
static bool g_images_enabled = true;
#define PAGE_MARGIN ((int32_t)g_display.margin)
#define PAGE_TOP ((int32_t)g_display.top)
#define PAGE_FOOTER ((int32_t)g_display.footer)
/* Остальные числа интерфейса сняты с сетки 1280x720 — пересчитываем подsurface. */
#define UI_Y(v) ((int32_t)((long long)(v) * g_display.surface_height / 720))
#define UI_X(v) ((int32_t)((long long)(v) * g_display.surface_width / 1280))

static uint64_t monotonic_ms(void);

/* Test50-fix1: the navigation worker and the render thread share nav->image.
 * This one mutex (variant A) guards every release/draw of the active image. */
static pthread_mutex_t image_mutex = PTHREAD_MUTEX_INITIALIZER;

#ifdef XB360_LEXBOR
struct page_resource_context {
    const struct page *page;
    const struct browser_links *links;
};

static char *load_page_resource(void *context, const char *href, size_t *size, bool styles)
{
    const struct page_resource_context *style = context;
    const char *document = style->page->effective_url;
    char base[BROWSER_URL_BYTES], url[BROWSER_URL_BYTES];
    if (style->links->base_href[0]) {
        if (resolve_page_link(document, style->links->base_href, base, sizeof(base)) ||
            resolve_page_link(base, href, url, sizeof(url)))
            return NULL;
        href = url;
    }
    return styles ? fetch_stylesheet(document, href, browser_ca_file(), size) :
                    fetch_script(document, href, browser_ca_file(), size);
}

static char *load_page_style(void *context, const char *href, size_t *size)
{
    return load_page_resource(context, href, size, true);
}

static char *load_page_script(void *context, const char *href, size_t *size)
{
    return load_page_resource(context, href, size, false);
}
#endif

static void preview(struct page *page, char result[PAGE_TEXT_BYTES],
                    struct browser_links *links, bool scripts)
{
    char *content = result;
    size_t available = PAGE_TEXT_BYTES;
    if (!page->media_type[0] || !strncasecmp(page->media_type, "text/html", 9)) {
#ifdef XB360_LEXBOR
        struct page_resource_context style = {page, links};
        render_html_with_styles(page->body, page->size, content, available, links, load_page_style,
                                load_page_script, &style, scripts);
#else
        (void)links;
        (void)scripts;
        render_html(page->body, page->size, content, available);
#endif
        if (!content[0])
            snprintf(content, available, page->size ? "No visible text in HTML." : "Empty response body.");
    } else if (!strncmp(page->media_type, "text/", 5) || !strcmp(page->media_type, "application/json")) {
        size_t count = page->size < available - 1 ? page->size : available - 1;
        if (count)
            memcpy(content, page->body, count);
        content[count] = 0;
    } else {
        snprintf(content, available, "Unsupported content type: %s", page->media_type);
    }
}

#ifdef XB360_LAYOUT_HTMLAYOUT
#include "form_submission.h"
#endif

struct navigation {
    char url[512];
    char result[PAGE_TEXT_BYTES];
    char effective_url[BROWSER_URL_BYTES];
    struct browser_links links;
    struct browser_image image;
#ifdef XB360_LAYOUT
    struct browser_layout *layout;
    unsigned viewport_width, viewport_height;
    unsigned layout_ms;
    unsigned dom_nodes;
    unsigned prepass_images;
    struct live_markup *live;
    char live_event[16];
    bool live_follow_link;
    bool live_timer;
    bool live_form_change;
#ifdef XB360_LAYOUT_HTMLAYOUT
    struct form_submission pending_form;
    char live_submitter[16];
    char live_control_click[16];
    char live_edit_control[16];
    bool missing_required;
#endif
#endif
#ifdef XB360_VIDEO
    struct browser_video *video;
    bool first_video_frame_logged;
#endif
    long status;
    bool edit;
    bool form_edit;
    bool requested;
    atomic_bool done;
    atomic_bool alive;      /* Test70: поток навигации жив (запрет второго потока) */
    atomic_bool cancel;
    atomic_size_t downloaded;
};

static bool read_packaged_image(const char *path, struct browser_image *image)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    bool ready = false;
    if (fseek(file, 0, SEEK_END) == 0) {
        long size = ftell(file);
        if (size > 0 && size <= 1024 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
            char *bytes = malloc((size_t)size);
            if (bytes && fread(bytes, 1, (size_t)size, file) == (size_t)size)
                ready = browser_image_decode(bytes, (size_t)size, image) == IMAGE_READY;
            free(bytes);
        }
    }
    fclose(file);
    return ready;
}

static char *read_packaged_bytes(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return NULL;
    char *data = NULL;
    size_t length = 0;
    if (fseek(file, 0, SEEK_END) == 0) {
        long bytes = ftell(file);
        if (bytes > 0 && bytes <= 16 * 1024 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
            length = (size_t)bytes;
            data = malloc(length);
            if (data && fread(data, 1, length, file) != length) {
                free(data);
                data = NULL;
            }
        }
    }
    fclose(file);
    if (data && size)
        *size = length;
    return data;
}

/* Test68: парс gumbo прервать нельзя, но все сетевые запросы layout'а можно —
 * тогда отмена по B освобождает поток за секунду, а не за 12-22 с. */
static atomic_bool layout_abort;

#ifdef XB360_LAYOUT
/* Only the navigation worker loads layout resources. Each render shares this deadline. */
static uint64_t layout_resource_deadline;

/* Сколько из parse_ms ушло на нативную клавиатуру: она открывается уже после
 * старта навигации, и без вычитания метрика открытия врёт на десятки секунд. */
static atomic_size_t site_keyboard_ms;

static char *load_layout_resource(const char *document, const char *href, size_t *size, bool image)
{
    *size = 0;
    if (atomic_load(&layout_abort))
        return NULL;
    const uint64_t now = monotonic_ms();
    const uint64_t remaining = layout_resource_deadline > now ? layout_resource_deadline - now : 0;
    const long timeout = !remaining ? -1 : remaining > 2000 ? 2000 : (long)remaining;
    return fetch_layout_resource(document, href, browser_ca_file(), size, image, timeout);
}

static char *load_layout_style(const char *document, const char *href, size_t *size)
{
    return load_layout_resource(document, href, size, false);
}

static char *load_layout_image(const char *document, const char *href, size_t *size)
{
    return load_layout_resource(document, href, size, true);
}
#if defined(XB360_LEXBOR)
static unsigned prefetch_page_resources(const char *document, const struct html_prepass *prepass)
{
    static char pool[HTML_PREPASS_PREFETCH][HTML_PREPASS_URL];
    unsigned total = 0;
    for (unsigned i = 0; i < prepass->prefetch_count && total < HTML_PREPASS_PREFETCH; ++i) {
        if (strlen(prepass->prefetch[i]) >= HTML_PREPASS_URL)
            continue;
        strcpy(pool[total++], prepass->prefetch[i]);
    }
    if (!total)
        return 0;
    const char *urls[HTML_PREPASS_PREFETCH];
    for (unsigned i = 0; i < total; ++i)
        urls[i] = pool[i];
    transport_prefetch(document, browser_ca_file(), urls, total);
    return total;
}
#endif
#endif

#ifdef XB360_LAYOUT
static char *load_demo_image(const char *document, const char *href, size_t *size)
{
    (void)document;
    const char *path = !strcmp(href, "earth.jpg") ? "game:/earth.jpg" :
                       !strcmp(href, "graphics-test.png") ? "game:/graphics-test.png" :
                       !strcmp(href, "vector-test.svg") ? "game:/vector-test.svg" : NULL;
    if (!path)
        return NULL;
    FILE *file = fopen(path, "rb");
    if (!file)
        return NULL;
    char *data = NULL;
    if (!fseek(file, 0, SEEK_END)) {
        long length = ftell(file);
        if (length > 0 && length <= 384 * 1024 && !fseek(file, 0, SEEK_SET)) {
            data = malloc((size_t)length);
            if (data && fread(data, 1, (size_t)length, file) == (size_t)length)
                *size = (size_t)length;
            else {
                free(data);
                data = NULL;
            }
        }
    }
    fclose(file);
    return data;
}

/* P8 kit: если страница сама печатает итог вида "PASS 16/16" (или "FAIL 15/16"),
 * продублировать счётчики одной строкой журнала, чтобы прогон читался по логу,
 * а не по фотографии экрана. Формат: jsself: total=<n> passed=<n> failed=<n> */
static void log_jsself_tally(const char *markup, size_t length)
{
    long passed = -1, total = -1;
    for (size_t i = 0; i + 5 < length; ++i) {
        const bool tally = (markup[i] == 'P' && !memcmp(markup + i, "PASS ", 5)) ||
                           (markup[i] == 'F' && !memcmp(markup + i, "FAIL ", 5));
        if (!tally)
            continue;
        char *end1 = NULL, *end2 = NULL;
        const long a = strtol(markup + i + 5, &end1, 10);
        if (end1 == markup + i + 5 || *end1 != '/')
            continue;
        const long b = strtol(end1 + 1, &end2, 10);
        if (end2 == end1 + 1)
            continue;
        passed = a;
        total = b;
        i = (size_t)(end2 - markup);
    }
    if (total > 0 && passed >= 0)
        xsdk_log_write("jsself: total=%ld passed=%ld failed=%ld", total, passed, total - passed);
}

#ifdef XB360_LEXBOR
static void layout_rect_emit(void *user, const char *serial, float x, float y, float w, float h)
{
    (void)user;
    browser_script_rect_add(serial, x, y, w, h);
}
#endif

static bool snapshot_layout(struct navigation *nav, const char *address, bool external)
{
    size_t length = 0;
    char *markup = live_markup_snapshot(nav->live, &length);
    if (!markup)
        return false;
    log_jsself_tally(markup, length);
#ifdef XB360_LEXBOR
    struct html_prepass prepass;
    if (!html_preprocess(markup, length, 2 * 1024 * 1024, &prepass) && prepass.rewritten) {
        free(markup);
        markup = prepass.html;
        length = prepass.size;
    }
#endif
    struct browser_image image = {0};
    struct browser_layout *layout = browser_layout_open_viewport(markup, length, address,
        external ? load_layout_style : NULL, external && g_images_enabled ? load_layout_image : NULL,
        nav->viewport_width, nav->viewport_height, &image);
    free(markup);
    if (!layout)
        return false;
    if (nav->layout) {
        browser_layout_scroll(layout, browser_layout_scroll_position(nav->layout), &image);
        browser_layout_close(nav->layout);
    }
    pthread_mutex_lock(&image_mutex);
    browser_image_release(&nav->image);
    nav->layout = layout;
    nav->image = image;
    pthread_mutex_unlock(&image_mutex);
#ifdef XB360_LEXBOR
    /* A4: геометрия для element.getBoundingClientRect. */
    browser_script_rects_begin((float)browser_layout_scroll_position(layout));
    browser_layout_export_rects(layout, layout_rect_emit, NULL);
#endif
    return true;
}
#endif

static const char google_home[] = "https://www.google.com/";
static const char google_search[] = "https://www.google.com/search";

static bool is_google_home(const char *address)
{
    return !strcmp(address, google_home) || !strcmp(address, "https://google.com/") ||
           !strcmp(address, "http://google.com/") || !strcmp(address, "http://www.google.com/");
}

static void setup_search_form(struct navigation *nav)
{
    nav->links.form = (struct browser_form){0};
    strcpy(nav->links.form.action, google_search);
    strcpy(nav->links.form.name, "q");
}

#if defined(XB360_LEXBOR) && defined(XB360_LAYOUT)
static void escape_search_html(const char *text, size_t length, char *out, size_t capacity)
{
    size_t written = 0;
    for (size_t i = 0; i < length && written + 1 < capacity; ++i) {
        const char *escape = text[i] == '&' ? "&amp;" : text[i] == '<' ? "&lt;" :
                             text[i] == '>' ? "&gt;" : text[i] == '"' ? "&quot;" : NULL;
        if (escape) {
            size_t bytes = strlen(escape);
            if (bytes >= capacity - written)
                break;
            memcpy(out + written, escape, bytes);
            written += bytes;
        } else {
            out[written++] = text[i];
        }
    }
    out[written] = 0;
}

static void paint_search_results(struct navigation *nav, const char *query, size_t query_length, const char *provider)
{
    const size_t capacity = 40 * 1024;
    char *markup = malloc(capacity);
    if (!markup)
        return;
    char input[BROWSER_URL_BYTES], escaped_query[6 * BROWSER_URL_BYTES];
    if (query_length >= sizeof(input))
        query_length = sizeof(input) - 1;
    for (size_t i = 0; i < query_length; ++i)
        input[i] = query[i] == '+' ? ' ' : query[i];
    input[query_length] = 0;
    int decoded_length = 0;
    char *decoded = curl_easy_unescape(NULL, input, (int)query_length, &decoded_length);
    escape_search_html(decoded ? decoded : input, decoded ? (size_t)decoded_length : query_length,
                       escaped_query, sizeof(escaped_query));
    curl_free(decoded);
    size_t used = (size_t)snprintf(markup, capacity,
        "<!doctype html><meta charset='utf-8'><style>"
        "body{margin:0;background:#202124;color:#e8eaed;font:16px sans-serif}"
        "header{padding:14px 22px;border-bottom:1px solid #3c4043}"
        "h1{font-size:24px;margin:0 12px 0 0;display:inline-block;color:white}"
        ".query{display:inline-block;background:#303134;border-radius:20px;padding:8px 18px}"
        "section{max-width:740px;padding:4px 22px}article{padding:10px 0}"
        "a{color:#8ab4f8;font-size:20px}small{color:#bdc1c6;font-size:13px}</style>"
        "<header><h1>%s</h1><div class='query'>%s</div></header><section>", provider, escaped_query);
    for (size_t i = 0; i < nav->links.span_count; ++i) {
        const struct browser_link_span *span = &nav->links.spans[i];
        if (span->link >= nav->links.count || span->start >= span->end)
            continue;
        char target[BROWSER_URL_BYTES], safe_href[6 * BROWSER_URL_BYTES], safe_title[1081];
        if (resolve_page_link(nav->effective_url, nav->links.href[span->link], target, sizeof(target)))
            continue;
        escape_search_html(target, strlen(target), safe_href, sizeof(safe_href));
        escape_search_html(nav->result + span->start, span->end - span->start, safe_title, sizeof(safe_title));
        const char *host = strstr(target, "://");
        host = host ? host + 3 : target;
        char safe_host[6 * BROWSER_URL_BYTES];
        escape_search_html(host, strcspn(host, "/?#"), safe_host, sizeof(safe_host));
        int written = snprintf(markup + used, capacity - used,
                               "<article><small>%s</small><br><a href=\"%s\">%s</a></article>",
                               safe_host, safe_href, safe_title);
        if (written < 0 || (size_t)written >= capacity - used)
            break;
        used += (size_t)written;
    }
#ifdef XB360_LAYOUT
    nav->layout = browser_layout_open_viewport(markup, used, nav->effective_url,
        load_layout_style, g_images_enabled ? load_layout_image : NULL,
        nav->viewport_width, nav->viewport_height, &nav->image);
#else
    nav->layout = browser_layout_open_viewport(markup, used, nav->effective_url, NULL, NULL,
        nav->viewport_width, nav->viewport_height, &nav->image);
#endif
    free(markup);
}
#endif

#ifdef XB360_LEXBOR
size_t render_ddg_results(const char *html, size_t length, char *out, size_t capacity,
                          struct browser_links *links);

static bool page_is_js_gate(const struct page *page)
{
    return gate_page_needs_js(page->body, page->size, page->status);
}

static void load_search_results(struct navigation *nav, const char *address, const char *query)
{
    const char *end = strpbrk(query, "&#");
    size_t query_length = end ? (size_t)(end - query) : strlen(query);
    struct page page;
    char error[256];
    if (fetch_page(address, browser_ca_file(), &page, error, sizeof(error))) {
        snprintf(nav->result, sizeof(nav->result), "Google search failed: %s. Press Y to try again.", error);
    } else {
        nav->status = page.status;
        bool results = page.status == 200 && page.body &&
            render_search_results(page.body, page.size, nav->result, sizeof(nav->result), &nav->links);
        free_page(&page);
        const char *provider = "Google";
        strcpy(nav->effective_url, google_search);
        if (!results) {
            xsdk_log_write("search: provider=google links=0 -> fallback=ddg");
            char fallback[BROWSER_URL_BYTES + 64];
            snprintf(fallback, sizeof(fallback), "https://html.duckduckgo.com/html/?q=%.*s",
                     (int)query_length, query);
            provider = "DuckDuckGo";
            int ddg_status = fetch_page(fallback, browser_ca_file(), &page, error, sizeof(error));
            if (!ddg_status) {
                nav->status = page.status;
                snprintf(nav->effective_url, sizeof(nav->effective_url), "%s", page.effective_url);
                results = page.status == 200 && page.body &&
                    render_ddg_results(page.body, page.size, nav->result, sizeof(nav->result), &nav->links);
                free_page(&page);
            }
            xsdk_log_write("search: provider=ddg links=%u", (unsigned)nav->links.count);
        } else {
            xsdk_log_write("search: provider=google links=%u", (unsigned)nav->links.count);
        }
        if (results) {
#ifdef XB360_LAYOUT
            paint_search_results(nav, query, query_length, provider);
#endif
        } else {
            if (nav->status == 202 || nav->status == 401 || nav->status == 403 || nav->status == 429 || nav->status == 503)
                snprintf(nav->result, sizeof(nav->result), "Search unavailable (HTTP %ld). Try again later.", nav->status);
            else
                snprintf(nav->result, sizeof(nav->result), "No results. Press Y to try another query.");
        }
    }
    setup_search_form(nav);
}
#endif

static bool keyboard_utf8(const uint16_t *entered, char *out, size_t capacity, bool search)
{
    size_t written = 0;
    for (size_t i = 0; entered[i]; ++i) {
        uint32_t code = entered[i];
        if (code < (search ? 32u : 33u) || code == 127 || (!search && code > 126))
            return false;
        if (code >= 0xD800 && code <= 0xDBFF) {
            uint32_t low = entered[++i];
            if (low < 0xDC00 || low > 0xDFFF)
                return false;
            code = 0x10000 + ((code - 0xD800) << 10) + low - 0xDC00;
        } else if (code >= 0xDC00 && code <= 0xDFFF) {
            return false;
        }
        unsigned bytes = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
        if (bytes >= capacity - written)
            return false;
        static const unsigned lead[] = {0, 0, 0xC0, 0xE0, 0xF0};
        unsigned shift = 6 * (bytes - 1);
        out[written++] = (char)(lead[bytes] | (code >> shift));
        while (shift) {
            shift -= 6;
            out[written++] = (char)(0x80 | ((code >> shift) & 63));
        }
    }
    out[written] = 0;
    return true;
}

#ifdef XB360_LAYOUT
/* Замер хост-сборкой: gumbo+litehtml занимают примерно в 128 раз больше
 * исходного HTML (1,63 МБ страницы AMD -> ~230 МБ RSS).  На консоли это
 * конец кучи тайтла, поэтому графический рендер разрешается только по
 * свободной памяти. */
/* Test70 #4: 128 превращал ограничение в «2 МБ HTML всегда» (свободно 448 МБ →
 * 3,4 МБ, плюс потолок 2 МБ).  Guard сравнивает с размером HTML, а не DOM: по
 * хост-замерам 1,12 МБ HTML = 8374 узла и несколько МБ DOM, то есть 128 занижает
 * разрешение в ~16 раз.  Восьмикратный запас от свободной памяти честнее:
 * 448 МБ свободно → 4,6 МБ HTML, 269 МБ → 3,0 МБ, и никакого искусственного
 * потолка. */
/* Запас по лёгкому: у lexbor+htmlayout DOM+стиль-кэш весят заметно меньше, чем
 * 8× от размера HTML (замер хостом: 778 КБ wiki → ~12 МБ live-структур), поэтому
 * восьмикратный запас превращал guard в отказ для нормальных сайтов.  Три —
 * консервативно, но даёт открыть страницу целиком. */
enum { LAYOUT_DOM_MULTIPLIER = 3 };

static size_t layout_free_bytes(unsigned *megabytes)
{
    MM_QUERY_STATISTICS_RESULT memory = {.size = sizeof(memory)};
    if (megabytes)
        *megabytes = 0;
    if (!NT_SUCCESS(MmQueryStatistics(&memory)))
        return 0;
    if (megabytes)
        *megabytes = memory.title.available_pages / 256;
    return (size_t)memory.title.available_pages * 4096u;
}

static size_t layout_allowed_bytes(size_t free_bytes)
{
    /* Резерв: canvas 1220x664x4 = 3,2 МБ, декодированные картинки до 16 МБ,
     * HTTP-кэш 8 МБ и сливки на фрагментацию кучи. */
    enum { LAYOUT_RESERVE = 24u * 1024 * 1024 };
    if (free_bytes <= LAYOUT_RESERVE)
        return 1024 * 1024;   /* Test70 #4: было 192 КБ */
    size_t allowed = (free_bytes - LAYOUT_RESERVE) / LAYOUT_DOM_MULTIPLIER;
    /* Test70 #4: потолка 2 МБ больше нет — он делал guard бессмысленным
     * (allowed=2097152 при free=448MB).  Нижняя граница 1 МБ, чтобы маленький
     * title-heap не отрезал обычные страницы целиком. */
    if (allowed < 1024 * 1024)
        allowed = 1024 * 1024;
    return allowed;
}
#endif

/* A3: политика JavaScript. Страницы с числом узлов не больше порога получают JS
 * автоматически (reason=budget); большие — только по префиксу js: (prefix) или
 * по белому списку хостов hdd:/TrickWeb360/js-whitelist.txt (whitelist). */
enum { JS_BUDGET_NODE_LIMIT = 3000 };

static char js_ascii_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* Хост из URL против белого списка: по строке host, # — комментарий;
 * запись pspx.ru совпадает и с www.pspx.ru. */
static bool js_host_in_whitelist(const char *url)
{
    if (!url || !*url)
        return false;
    const char *scheme = strstr(url, "://");
    const char *at = scheme ? scheme + 3 : url;
    const size_t rest = strcspn(at, "/?#");
    char host[128];
    size_t used = 0;
    for (size_t i = 0; i < rest; ++i) {
        const char c = at[i];
        if (c == '@') { used = 0; continue; }   /* userinfo перед хостом */
        if (c == ':') break;                     /* порт не входит в host */
        if (used + 1 >= sizeof(host))
            return false;
        host[used++] = js_ascii_lower(c);
    }
    host[used] = 0;
    if (!used)
        return false;
    /* A8: белый список читается с выбранного накопителя, HDD — запасной. */
    char whitelist[192] = {0};
    FILE *file = NULL;
    if (storage_device_path(whitelist, sizeof(whitelist), "js-whitelist.txt"))
        file = fopen(whitelist, "rb");
    if (!file)
        file = fopen("hdd:/TrickWeb360/js-whitelist.txt", "rb");
    if (!file)
        return false;
    bool match = false;
    char line[256];
    while (!match && fgets(line, sizeof(line), file)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') ++s;
        char *e = s + strlen(s);
        while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) --e;
        *e = 0;
        if (!*s || *s == '#')
            continue;
        char entry[128];
        size_t n = 0;
        for (; s[n] && n + 1 < sizeof(entry); ++n)
            entry[n] = js_ascii_lower(s[n]);
        entry[n] = 0;
        if (!n)
            continue;
        if (used == n)
            match = memcmp(host, entry, n) == 0;
        else if (used > n && host[used - n - 1] == '.' && memcmp(host + used - n, entry, n) == 0)
            match = true;
    }
    fclose(file);
    return match;
}

#if defined(XB360_LAYOUT)
/* A12: есть ли в документе <script> (без запуска JS для простых iframe). */
static bool frame_has_script(const char *body, size_t size)
{
    for (size_t i = 0; i + 7 < size; ++i) {
        if (body[i] != '<')
            continue;
        const char *tag = body + i + 1;
        if (!strncasecmp(tag, "script", 6) &&
            (tag[6] == ' ' || tag[6] == '\t' || tag[6] == '\r' || tag[6] == '\n' || tag[6] == '>'))
            return true;
    }
    return false;
}

/* A12: загрузчик документа для <iframe>. layout_htmlayout.cpp зовёт его из
 * build_tree::iframe; сеть — transport fetch_layout_frame, затем JS вложенного
 * документа в СВОЁМ live-контексте (свой документ/QuickJS, политика A3: белый
 * список хоста или бюджет узлов), и на раскладку уходит уже изменённый DOM. */
static char *load_layout_frame(const char *document, const char *href, size_t *size,
                               char *final_url, size_t final_url_capacity, long *status)
{
    *size = 0;
    if (status)
        *status = 0;
    if (final_url && final_url_capacity)
        final_url[0] = 0;
    if (atomic_load(&layout_abort))
        return NULL;
    const uint64_t now = monotonic_ms();
    const uint64_t remaining = layout_resource_deadline > now ? layout_resource_deadline - now : 0;
    const long timeout = remaining > 4000 ? 4000 : (long)remaining;
    if (timeout <= 0)
        return NULL;
    char *body = fetch_layout_frame(document, href, browser_ca_file(), size, final_url,
                                    final_url_capacity, status, timeout);
    if (!body || !*size)
        return body;
#ifdef XB360_LEXBOR
    if (!frame_has_script(body, *size)) {
        xsdk_log_write("iframe: js live=0 url=%s reason=no-script",
                       final_url && final_url[0] ? final_url : href);
        return body;
    }
    struct html_prepass prepass;
    unsigned nodes = 0;
    bool have_nodes = html_preprocess(body, *size, 2 * 1024 * 1024, &prepass) == 0;
    if (have_nodes) {
        nodes = prepass.nodes;
        if (prepass.rewritten) {
            free(body);
            body = prepass.html;
            *size = prepass.size;
        }
    }
    const char *frame_url = final_url && final_url[0] ? final_url : href;
    const bool js_enabled = js_host_in_whitelist(frame_url) ||
                            (have_nodes && nodes <= (unsigned)JS_BUDGET_NODE_LIMIT);
    if (!js_enabled) {
        xsdk_log_write("iframe: js live=0 url=%s reason=budget nodes=%u", frame_url, nodes);
        return body;
    }
    struct page frame_page;
    memset(&frame_page, 0, sizeof(frame_page));
    snprintf(frame_page.effective_url, sizeof(frame_page.effective_url), "%s", frame_url);
    struct browser_links links;
    memset(&links, 0, sizeof(links));
    struct page_resource_context context = {&frame_page, &links};
    const unsigned watchdogs_before = browser_script_watchdogs();
    struct live_markup *live = live_markup_open(body, *size, load_page_script, &context, frame_url);
    if (live && browser_script_watchdogs() == watchdogs_before) {
        size_t mutated = 0;
        char *html = live_markup_snapshot(live, &mutated);
        if (html && mutated) {
            free(body);
            body = html;
            *size = mutated;
            xsdk_log_write("iframe: js live=1 url=%s bytes=%zu", frame_url, mutated);
        } else {
            free(html);
            xsdk_log_write("iframe: js live=1 url=%s snapshot=failed", frame_url);
        }
    } else {
        xsdk_log_write("iframe: js live=0 url=%s reason=%s", frame_url,
                       live ? "watchdog" : "open-failed");
    }
    if (live)
        live_markup_close(live);
#endif
    return body;
}
#endif

#ifdef XB360_LAYOUT_HTMLAYOUT
static void form_action_without_query(const char *url, char *out, size_t capacity)
{
    if (!out || !capacity)
        return;
    out[0] = 0;
    if (!url)
        return;
    size_t length = strcspn(url, "?#");
    if (length >= capacity)
        length = capacity - 1;
    memcpy(out, url, length);
    out[length] = 0;
}

/* A5: строки формы — новые, в конец журнала. */
static void log_form_submit(bool post, const char *action, bool prevented)
{
    char clean[BROWSER_URL_BYTES];
    form_action_without_query(action, clean, sizeof(clean));
    xsdk_log_write("form: submit method=%s action=%s prevented=%d",
                   post ? "POST" : "GET", clean, prevented ? 1 : 0);
}
#endif

static void *navigate(void *context)
{
    struct navigation *nav = context;
    nav->requested = false;
#ifdef XB360_LAYOUT
    /* 6 с оказалось меньше самой раскладки (16 с на статье Википедии): всё, что
     * нужно позже, получало ~350 мс остатка и падало как таймаут. 15 с — выше
     * раскладки, но всё ещё ограничивает зависший CDN. */
    layout_resource_deadline = monotonic_ms() + 15000;
#endif
#ifdef XB360_LAYOUT_HTMLAYOUT
    if (nav->live_control_click[0]) {
        bool edit_control;
        const bool changed = live_markup_click_control(nav->live, nav->live_control_click, &edit_control);
        if (changed) {
            const bool external = strncmp(nav->url, "about:", 6) != 0;
            snapshot_layout(nav, external ? nav->effective_url : nav->url, external);
        }
        if (edit_control)
            snprintf(nav->live_edit_control, sizeof(nav->live_edit_control), "%s", nav->live_control_click);
        nav->live_control_click[0] = 0;
        goto done;
    }
    if (nav->live_submitter[0]) {
        bool changed;
        const bool prepared = live_markup_submit(nav->live, nav->live_submitter, nav->effective_url,
                                                 nav->links.base_href, &nav->pending_form, &changed,
                                                 &nav->missing_required);
        nav->live_submitter[0] = 0;
        const char prefix[] = "site:js:";
#ifdef XB360_LEXBOR
        {
            const char *live_action = browser_script_form_action();
            const bool have_action = live_action && live_action[0];
            log_form_submit(have_action ? browser_script_form_post() :
                                           (prepared && nav->pending_form.post),
                            have_action ? live_action :
                                          (prepared ? nav->pending_form.url : ""),
                            !prepared);
        }
#endif
        if (!prepared || strlen(nav->pending_form.url) + sizeof(prefix) > sizeof(nav->url)) {
            if (changed)
                snapshot_layout(nav, nav->effective_url, true);
            if (nav->missing_required)
                xsdk_log_write("input: required form control is empty or unchecked");
            nav->missing_required = false;
            xsdk_log_write("input: live form did not navigate");
            goto done;
        }
        snprintf(nav->url, sizeof(nav->url), "%s%s", prefix, nav->pending_form.url);
        xsdk_log_write("input: submitting live form method=%s", nav->pending_form.post ? "POST" : "GET");
    }
    bool native_form = nav->pending_form.fields != NULL;
    bool native_post = nav->pending_form.post;
#else
    const bool native_form = false;
    const bool native_post = false;
#endif
#ifdef XB360_LAYOUT
    if (nav->live_event[0] || nav->live_timer) {
        const bool timer = nav->live_timer;
        nav->live_timer = false;
        const bool form_change = nav->live_form_change;
        nav->live_form_change = false;
        bool canceled = false;
        const bool changed = form_change ? live_markup_form_changed(nav->live, nav->live_event) :
                             timer ? live_markup_tick(nav->live) :
                                     live_markup_click(nav->live, nav->live_event, &canceled);
        const char prefix[] = "site:js:";
        char target[BROWSER_URL_BYTES];
        const bool follow = nav->live_follow_link && !canceled && !atomic_load(&nav->cancel) &&
            live_markup_link_url(nav->live, nav->live_event, nav->effective_url, nav->links.base_href,
                                 target, sizeof(target) - (sizeof(prefix) - 1));
        if (follow)
            snprintf(nav->url, sizeof(nav->url), "%s%s", prefix, target);
        nav->live_event[0] = 0;
        nav->live_follow_link = false;
        if (!follow) {
            if (changed) {
                const bool external = strncmp(nav->url, "about:", 6) != 0;
                if (snapshot_layout(nav, external ? nav->effective_url : nav->url, external))
                    xsdk_log_write("Live DOM: %s repainted the current document", form_change ? "form change" : timer ? "timer" : "click");
            }
#ifdef XB360_LEXBOR
            struct form_submission js_form;
            if (browser_script_take_blocked_submit()) {
                log_form_submit(browser_script_form_post(), browser_script_form_action(), true);
                goto done;
            }
            if (browser_script_take_pending_submission(&js_form)) {
                if (strlen(js_form.url) + sizeof(prefix) <= sizeof(nav->url)) {
                    const bool js_post = js_form.post;
                    nav->pending_form = js_form;
                    native_form = nav->pending_form.fields != NULL;
                    native_post = nav->pending_form.post;
                    snprintf(nav->url, sizeof(nav->url), "%s%s", prefix, js_form.url);
                    const char *js_action = browser_script_form_action();
                    log_form_submit(js_post, js_action && js_action[0] ? js_action : nav->pending_form.url, false);
                } else {
                    form_submission_free(&js_form);
                    goto done;
                }
            } else
#endif
            goto done;
        }
    }
#endif
    bool scripts = false, text_mode = false, stream = false, site_mode = false;
#ifdef XB360_LAYOUT
#endif
    char address[BROWSER_URL_BYTES];
    if (nav->edit) {
        uint16_t initial[512] = {0}, entered[512] = {0};
        const uint16_t title[] = {'W', 'e', 'b', ' ', 'a', 'd', 'd', 'r', 'e', 's', 's', 0};
        const uint16_t search[] = {'S','e','a','r','c','h',' ','p','a','g','e',0};
        if (!nav->form_edit)
            for (size_t i = 0; nav->url[i]; ++i)
                initial[i] = (unsigned char)nav->url[i];
        const uint16_t description[] = {'H','T','T','P',' ','o','r',' ','H','T','T','P','S',' ','a','d','d','r','e','s','s',0};
        XAM_OVERLAPPED operation = {0};
        const uint64_t keyboard_began = monotonic_ms();
        uint32_t status = xsdk_xam_keyboard(0, nav->form_edit ? search : title,
                                            nav->form_edit ? NULL : description,
                                            initial, entered, 512, &operation);
        DbgPrint("TrickWeb360 keyboard open: %lu\n", (unsigned long)status);
        if (status == ERROR_IO_PENDING)
            status = xsdk_xam_wait(&operation, UINT32_MAX, NULL);
        DbgPrint("TrickWeb360 keyboard result: %lu\n", (unsigned long)status);
        /* Время клавиатуры исключаем из метрики открытия, но показываем числом. */
        atomic_store(&site_keyboard_ms, (size_t)(monotonic_ms() - keyboard_began));
        if (status != ERROR_SUCCESS || !entered[0])
            goto done;
        entered[511] = 0;
        char text[BROWSER_URL_BYTES];
        if (!keyboard_utf8(entered, text, sizeof(text), nav->form_edit)) {
            xsdk_log_write("Keyboard: unsupported character or text too long");
            goto done;
        }
        if (nav->form_edit) {
            const char *document = nav->effective_url[0] ? nav->effective_url : nav->url;
            if (browser_form_url(document, nav->links.base_href, &nav->links.form,
                                 text, nav->url, sizeof(nav->url))) {
                xsdk_log_write("Form: unsupported action or query too long");
                goto done;
            }
        } else {
            snprintf(nav->url, sizeof(nav->url), "%s", text);
        }
    }

    browser_wav_stop();
#ifdef XB360_VIDEO
    browser_video_close(nav->video);
    nav->video = NULL;
    nav->first_video_frame_logged = false;
#endif
#ifdef XB360_LAYOUT
    browser_layout_close(nav->layout);
    nav->layout = NULL;
    live_markup_close(nav->live);
    nav->live = NULL;
#endif
    pthread_mutex_lock(&image_mutex);
    browser_image_release(&nav->image);
    pthread_mutex_unlock(&image_mutex);
    nav->requested = true;
    nav->links.count = 0;
    nav->links.span_count = 0;
    nav->links.form.name[0] = 0;
    nav->links.base_href[0] = 0;
    nav->effective_url[0] = 0;
    nav->status = 0;
#ifdef XB360_LAYOUT
    if (!strcmp(nav->url, "about:test38") || !strcmp(nav->url, "about:test39") || !strcmp(nav->url, "about:test40")) {
        static const char html[] =
            "<!doctype html><meta charset='utf-8'><style>"
            "body{margin:0;background:#101b2c;color:#ecf6fb;padding:18px;font:16px sans-serif}"
            "header{padding:18px;background:linear-gradient(90deg,#284ba0,#187e74)}"
            "h1{margin:0;font-size:26px}header p{margin:8px 0 0}.tiles{display:grid;grid-template-columns:1fr 1fr;gap:14px;margin:14px 0}"
            "article{background:#1b3048;padding:12px}img{max-width:100%;height:auto}a{color:#60edd1}"
            ".stripe{height:12px;background:linear-gradient(90deg,#41bcf0,#fab454)}"
            "</style><header><h1>XB360 WEB - Graphics test</h1><p>CSS layout, images and clickable links</p></header>"
            "<div class='tiles'><article><img src='earth.jpg' width='260'><p>JPEG - Blue Marble</p></article>"
            "<article><img src='graphics-test.png' width='260'><p>PNG - transparency</p></article></div>"
            "<div class='stripe'></div><p><img src='vector-test.svg' width='260' height='90'> SVG image</p>"
            "<p><img src='data:image/svg+xml,%3Csvg%20width=%2240%22%20height=%2220%22%3E%3Crect%20width=%2240%22%20height=%2220%22%20fill=%22%2342ddaa%22/%3E%3C/svg%3E'> Embedded image</p>"
            "<p><a href='https://www.w3.org/Style/CSS/Overview.en.html'>Open the W3C CSS page</a></p>"
            "<p><a href='about:test37'>Open video and JavaScript tests</a></p>";
        nav->layout = browser_layout_open_viewport(html, sizeof(html) - 1, nav->url, NULL,
            load_demo_image, nav->viewport_width, nav->viewport_height, &nav->image);
        snprintf(nav->result, sizeof(nav->result), "%s", nav->layout ?
                 "Graphics test. Left stick or D-pad: scroll." : "Graphics test unavailable. Keep reader.ttf beside the XEX.");
        goto report;
    }
    if (!strcmp(nav->url, "about:events")) {
        static const char html[] =
            "<!doctype html><meta charset=utf-8>"
            "<style>body{margin:30px;font:22px sans-serif}"
            "button,a,input[type=checkbox]{background:#e2ebfc;color:#102040;padding:8px}"
            "input[type=checkbox]{width:30px;height:30px;border:2px solid #253a55}</style>"
            "<h1>TrickWeb360 event test</h1><p>A on an item runs the check.</p>"
            "<section id=area><p><button id=phases type=button>Event phases</button></p>"
            "<p><input id=check type=checkbox> Canceled checkbox</p>"
            "<p><a id=link href='https://example.com/'>Canceled link</a></p>"
            "<form id=form action='https://example.com/'><p><button>Cancel form submission</button></p></form></section>"
            "<p id=result>Ready.</p><script>"
            "const el=id=>document.getElementById(id);"
            "const area=el('area'),out=el('result');"
            "function report(name,ok){out.textContent=(ok?'PASS: ':'FAIL: ')+name;}"
            "let phases=[];"
            "area.addEventListener('click',e=>{"
            " if(e.target===el('phases'))phases=[e.eventPhase];},true);"
            "el('phases').onclick=e=>{phases.push(e.eventPhase);};"
            "area.addEventListener('click',e=>{"
            " if(e.target===el('phases')){phases.push(e.eventPhase);report('capture, target, bubble',phases.join(',')==='1,2,3');}});"
            "el('check').onclick=e=>{"
            " const wasCheckedDuringClick=e.target.checked;"
            " e.preventDefault();"
            " setTimeout(()=>report('checkbox rolled back',wasCheckedDuringClick&&!el('check').checked),0);};"
            "el('link').onclick=e=>{e.preventDefault();report('link canceled',e.defaultPrevented);};"
            "el('form').onsubmit=e=>{e.preventDefault();report('submit canceled',e.defaultPrevented);};"
            "</script>";
        nav->live = live_markup_open(html, sizeof(html) - 1, NULL, NULL, NULL);
        if (!nav->live)
            snprintf(nav->result, sizeof(nav->result), "Event test: JavaScript initialization failed. See script: lines in the log.");
        else if (!snapshot_layout(nav, nav->url, false))
            snprintf(nav->result, sizeof(nav->result), "Event test: layout initialization failed. See layout: and fonts: lines in the log.");
        else
            snprintf(nav->result, sizeof(nav->result), "Event test ready.");
        goto report;
    }
    if (!strcmp(nav->url, "about:layout") || !strcmp(nav->url, "about:test36") || !strcmp(nav->url, "about:test37")) {
        static const char html[] =
            "<!doctype html><meta charset=\"utf-8\"><style>"
            "body{margin:0;padding:20px;background:#10273e;color:#eef6ff}"
            "h1{font-size:30px;margin:0 0 8px}a{color:#70edda}"
            "#status.ready{color:#70edda;font-weight:bold}.row{display:flex;gap:14px}.row div,.grid div{padding:14px;background:#214969;"
            "border:2px solid #477185;flex:1}.grid{display:grid;grid-template-columns:1fr 2fr;"
            "gap:12px;margin:14px 0}.bottom{margin-top:190px}"
            "</style><h1>XB360 WEB - CSS layout</h1><p id=\"status\">Starting JavaScript...</p>"
            "<script>document.getElementById('status').textContent='QuickJS and CSS are working.';document.getElementById('status').className='ready';</script>"
            "<div class=\"row\"><div>Flex left</div><div>Flex right</div></div>"
            "<div class=\"grid\"><div>Grid 1</div><div>Grid 2</div></div>"
            "<p><button id=\"tap\">Click to test live JavaScript</button></p><p id=\"count\">Clicks: 0</p>"
            "<script>let taps=0;document.getElementById('tap').addEventListener('click',()=>{"
            "document.getElementById('count').textContent='Clicks: '+(++taps);});</script>"
            "<p><a href=\"about:video\">Play MP4 480p with sound</a></p>"
            "<p><a href=\"about:video-hd\">Play MP4 720p with sound</a></p>"
            "<p><a href=\"about:test34\">Open the QuickJS demo</a></p>"
            "<p class=\"bottom\">Scrolled to the bottom.</p>";
        nav->live = live_markup_open(html, sizeof(html) - 1, NULL, NULL, NULL);
        if (!nav->live || !snapshot_layout(nav, nav->url, false))
            nav->layout = browser_layout_open(html, sizeof(html) - 1, nav->url, NULL, NULL, &nav->image);
        snprintf(nav->result, sizeof(nav->result), "%s", nav->layout ?
                 "CSS layout. Left stick or D-pad: scroll." : "CSS demo unavailable. Keep reader.ttf beside the XEX.");
        goto report;
    }
#endif
#ifdef XB360_VIDEO
    if (!strcmp(nav->url, "about:video") || !strcmp(nav->url, "about:video-hd") ||
        !strcmp(nav->url, "about:motion")) {
        bool hd = !strcmp(nav->url, "about:video-hd");
        bool motion = !strcmp(nav->url, "about:motion");
        bool fallback = false;
        FILE *file = fopen(motion ? "game:/motion.mp4" :
                           hd ? "game:/av-test-hd.mp4" : "game:/av-test.mp4", "rb");
        if (!file && !hd && !motion) {
            file = fopen("game:/motion.mp4", "rb");
            fallback = file != NULL;
        }
        if (file) {
            if (fseek(file, 0, SEEK_END) == 0) {
                long bytes = ftell(file);
                if (bytes > 0 && bytes <= 32 * 1024 * 1024)
                    nav->video = browser_video_open_file(file, NULL, (size_t)bytes, &nav->image);
            }
            if (!nav->video)
                fclose(file);
        }
        if (nav->video) {
            xsdk_log_write("media: open %s", motion || fallback ? "motion.mp4" : "av-test.mp4");
            snprintf(nav->result, sizeof(nav->result), "%u x %u MP4%s. Start: pause.",
                     nav->image.width, nav->image.height,
                     browser_video_has_audio(nav->video) ? " / AAC" : "");
        } else {
            xsdk_log_write("media: video unavailable");
            snprintf(nav->result, sizeof(nav->result), "Video demo unavailable.");
        }
        goto report;
    }
#endif
#ifdef XB360_LEXBOR
    if (!strcmp(nav->url, "about:gif") || !strcmp(nav->url, "about:earth") ||
        !strcmp(nav->url, "about:graphics") || !strcmp(nav->url, "about:vector")) {
        bool gif = !strcmp(nav->url, "about:gif");
        bool earth = !strcmp(nav->url, "about:earth");
        bool graphics = !strcmp(nav->url, "about:graphics");
        const char *path = gif ? "game:/motion.gif" : earth ? "game:/earth.jpg" :
                           graphics ? "game:/graphics-test.png" : "game:/vector-test.svg";
        const char *name = gif ? "motion.gif" : earth ? "earth.jpg" :
                           graphics ? "graphics-test.png" : "vector-test.svg";
        if (read_packaged_image(path, &nav->image)) {
            if (gif) {
                xsdk_log_write("media: image motion.gif %u frames", nav->image.frame_count);
                snprintf(nav->result, sizeof(nav->result), "GIF: %u frames", nav->image.frame_count);
            } else {
                xsdk_log_write("media: image %s %ux%u", name,
                               nav->image.width, nav->image.height);
                snprintf(nav->result, sizeof(nav->result), "%s: %u x %u", name,
                         nav->image.width, nav->image.height);
            }
        } else {
            xsdk_log_write("media: image %s unavailable", name);
            snprintf(nav->result, sizeof(nav->result), "Packaged image unavailable: %s", name);
        }
        goto report;
    }
    if (!strcmp(nav->url, "about:testmp3") || !strcmp(nav->url, "about:testwav")) {
        bool mp3 = !strcmp(nav->url, "about:testmp3");
        const char *name = mp3 ? "test.mp3" : "test.wav";
        size_t bytes = 0;
        char *data = read_packaged_bytes(mp3 ? "game:/test.mp3" : "game:/test.wav", &bytes);
        enum wav_result audio = data ?
            (mp3 ? browser_mp3_play(data, bytes) : browser_wav_play(data, bytes)) : WAV_UNRECOGNIZED;
        if (audio == WAV_STARTED) {
            xsdk_log_write("media: audio %s", name);
            snprintf(nav->result, sizeof(nav->result), "Playing %s.", name);
        } else {
            free(data);
            xsdk_log_write("media: audio %s unavailable", name);
            snprintf(nav->result, sizeof(nav->result), "Audio unavailable: %s", name);
        }
        goto report;
    }
    if (!strcmp(nav->url, "about:test34") || !strcmp(nav->url, "about:test31") ||
        !strcmp(nav->url, "about:test30")) {
        static const char html[] =
            "<h1>Test34: browser compatibility demo</h1><p id=\"status\">JavaScript did not run</p>"
            "<p class=\"hide\">This line should disappear</p>"
            "<script type=\"module\">"
            "const points = [18, 12, 12].map(n => n).reduce((a,b) => a+b, 0);"
            "const state = {points};"
            "document.addEventListener('DOMContentLoaded', async () => {"
            "  const score = await Promise.resolve(state?.points ?? 0);"
            "  document.querySelector('#status').textContent = `QuickJS OK: ${score}`;"
            "  document.querySelector('.hide').hidden = true;"
            "});</script>"
            "<pre>CSS reader<br>    keeps code indentation</pre>"
            "<p><a href=\"about:gif\">Open animated GIF</a></p>"
            "<p><iframe title=\"Open example.com frame\" src=\"https://example.com/\"></iframe></p>"
            "<p><a href=\"https://www.gstatic.com/webp/gallery/1.webp\">Open WebP over HTTP/2</a></p>";
        render_html_with_styles(html, sizeof(html) - 1, nav->result, sizeof(nav->result),
                                &nav->links, NULL, NULL, NULL, true);
        strcpy(nav->effective_url, "https://www.gstatic.com/");
        goto report;
    }
#endif
    if (!strcmp(nav->url, "about:test23")) {
        static const char html[] = "<!doctype html>\n<title>TrickWeb360 Test23</title>\n<style>.hide { display: none; }</style>\n<main>\n<h1>TrickWeb360 Test23</h1>\n<p id=\"status\">JavaScript did not run</p>\n<p class=\"hide\">CSS DID NOT HIDE THIS</p>\n<p>Keep this visible</p>\n<script>document.getElementById('status').textContent = 'JavaScript OK: ' + (6 * 7);</script>\n</main>\n";
#ifdef XB360_LEXBOR
        render_html_test(html, sizeof(html) - 1, nav->result, sizeof(nav->result));
#else
        render_html(html, sizeof(html) - 1, nav->result, sizeof(nav->result));
#endif
        goto report;
    }
#ifdef XB360_WEBP
    if (!strcmp(nav->url, "about:test28") || !strcmp(nav->url, "about:test27")) {
        static const char html[] =
            "<h1>Test28: HTTP/2 and full-screen images</h1>"
            "<p>Use the right stick. A or R3 opens the image. B returns to this page.</p>"
            "<p><picture><source type=\"image/webp\" srcset=\"https://www.gstatic.com/webp/gallery/1.webp 1x\">"
            "<img alt=\"WebP photo (picture source)\" src=\"https://dummyimage.com/320x180/163051/ffffff.png\">"
            "</picture></p>"
            "<p><img alt=\"Lossless WebP with alpha\" src=\"https://www.gstatic.com/webp/gallery3/1_webp_ll.webp\"></p>"
            "<p><a href=\"https://dummyimage.com/1920x1080/163051/ffffff.png\">"
            "1920 x 1080 PNG (full-screen check)</a></p>";
        render_html_with_links(html, sizeof(html) - 1, nav->result, sizeof(nav->result),
                               &nav->links);
        strcpy(nav->effective_url, "https://www.gstatic.com/");
        goto report;
    }
#endif
    if (!strcmp(nav->url, "about:test26") || !strcmp(nav->url, "about:test25") ||
        !strcmp(nav->url, "about:test24")) {
        static const char html[] =
            "<h1>Test26: full-screen image viewer</h1>"
            "<p>Move the pointer over the blue link and click A or R3.</p>"
            "<a href=\"https://dummyimage.com/1920x1080/163051/ffffff.png\">"
            ""
            "<img alt=\"Full image (1920 x 1080)\" src=\"https://dummyimage.com/320x180/163051/ffffff.png\">"
            "</a>";
        render_html_with_links(html, sizeof(html) - 1, nav->result, sizeof(nav->result),
                               &nav->links);
        strcpy(nav->effective_url, "https://dummyimage.com/");
        goto report;
    }
    const char *input = nav->url;
    if (!strncmp(input, "site:", 5)) {
        site_mode = true;
        input += 5;
    }
#ifdef XB360_LEXBOR
    if (!strncmp(input, "js:", 3)) {
        scripts = true;
        input += 3;
    }
#endif
#ifdef XB360_LAYOUT
    if (!strncmp(input, "css:", 4))
        input += 4;
    if (!strncmp(input, "text:", 5)) {
        text_mode = true;
        input += 5;
    }
#endif
#ifdef XB360_VIDEO
    if (!strncmp(input, "stream:", 7)) {
        stream = true;
        input += 7;
    }
#endif
    const char *scheme = strstr(input, "://");
    bool try_www = !scheme || (size_t)(scheme - input) > strcspn(input, "/?#");
    size_t address_capacity = sizeof(address) - (scripts ? 3 : 0) - (text_mode ? 5 : 0) - (stream ? 7 : 0) - (site_mode ? 5 : 0);
    if (normalize_page_url(input, address, address_capacity)) {
        snprintf(nav->result, sizeof(nav->result), "Enter a valid HTTP(S) address.");
        goto report;
    }
#ifdef XB360_LEXBOR
    static const char search_prefix[] = "https://www.google.com/search?q=";
    if (!native_form && !stream && !strncmp(address, search_prefix, sizeof(search_prefix) - 1)) {
        refresh_browser_ca();
        load_search_results(nav, address, address + sizeof(search_prefix) - 1);
        snprintf(nav->url, sizeof(nav->url), "%s", address);
        goto report;
    }
#endif
    struct page page;
    char error[256];
    atomic_store(&nav->alive, true);
    if (!strncmp(address, "https://", 8))
        refresh_browser_ca();
#ifdef XB360_VIDEO
    if (stream) {
        struct video_range *range = video_range_open(address, browser_ca_file());
        nav->video = browser_video_open_stream(range, &nav->image);
        if (!nav->video)
            video_range_close(range);
        snprintf(nav->result, sizeof(nav->result), "%s", nav->video ?
                 "HTTP range MP4. Start: pause (video only)." :
                 "Streaming needs an H.264 MP4 (Baseline or High) and a server with byte ranges and ETag.");
        goto copy_address;
    }
#endif
    int network_error;
#ifdef XB360_LAYOUT_HTMLAYOUT
    if (native_post) {
        nav->pending_form.request.cancel = &nav->cancel;
        network_error = transport_web_request(address, browser_ca_file(), &nav->pending_form.request,
                                              &page, error, sizeof(error));
        form_submission_free(&nav->pending_form);
        if (!network_error && page.effective_url[0])
            snprintf(address, sizeof(address), "%s", page.effective_url);
        site_mode = true;
    } else
#endif
        network_error = fetch_browser_page(address, address_capacity, try_www, browser_ca_file(),
                                           &page, error, sizeof(error), &nav->downloaded);
    if (network_error) {
        if (native_post)
            snprintf(error, sizeof(error), "Form submission failed");
        snprintf(nav->result, sizeof(nav->result), "Network error: %s", error);
        DbgPrint("TrickWeb360 network error: %s\n", error);
    } else {
        if (atomic_load(&nav->cancel)) {
            free_page(&page);
            goto done;
        }
        DbgPrint("TrickWeb360 response: HTTP %ld, body %lu bytes, type %s\n",
                 page.status, (unsigned long)page.size, page.media_type);
        xsdk_log_write("page: media_type_is_html=%d viewport=%ux%u",
                        (int)(!strncasecmp(page.media_type, "text/html", 9) ||
                              !strncasecmp(page.media_type, "application/xhtml+xml", 21)),
                        nav->viewport_width, nav->viewport_height);
        xsdk_log_write("site: downloaded t=%llu bytes=%zu status=%ld",
                       (unsigned long long)monotonic_ms(), page.size, page.status);

        const char *protocol = page.http_version == CURL_HTTP_VERSION_2_0 ? "2" :
                               page.http_version == CURL_HTTP_VERSION_1_0 ? "1.0" : "1.1";
        xsdk_log_write("HTTP/%s %ld", protocol, page.status);
        xsdk_log_write("HTTP content encoding: %s",
                       page.content_encoding[0] ? page.content_encoding : "identity");
        memcpy(nav->effective_url, page.effective_url, sizeof(nav->effective_url));
        nav->status = page.status;
#ifdef XB360_LAYOUT_HTMLAYOUT
        if (native_form)
            xsdk_log_write("form: response status=%ld redirect=%s", page.status,
                           page.effective_url[0] ? page.effective_url : address);
#endif
#ifdef XB360_LEXBOR
        if (((page.status == 401 || page.status == 403) && page_is_js_gate(&page)) ||
            page.status == 202 || page.status == 429 || page.status == 503) {
            xsdk_log_write("page: response pending or blocked status=%ld bytes=%zu", page.status, page.size);
            const char *reason = page.status == 202 ? "The server has not returned the page yet." :
                                 page.status == 429 ? "Too many requests. Try again later." :
                                 page.status == 503 ? "The server is temporarily unavailable." :
                                 "The site requires browser verification.";
            snprintf(nav->result, sizeof(nav->result), "HTTP %ld: %s", page.status, reason);
            free_page(&page);
            goto copy_address;
        }
#endif
#ifdef XB360_VIDEO
#ifdef XB360_HLS
        if (page.status == 200 && browser_hls_playlist(&page)) {
            struct page cached = {0};
            snprintf(error, sizeof(error), "Could not create the video cache.");
            if (browser_video_cache_open(&cached) &&
                browser_hls_to_mp4(&page, browser_ca_file(), cached.video_file, &nav->downloaded,
                                   error, sizeof(error))) {
                long bytes = ftell(cached.video_file);
                if (bytes > 0)
                    nav->video = browser_video_open_file(cached.video_file, cached.video_path,
                                                         (size_t)bytes, &nav->image);
                if (nav->video) {
                    cached.video_file = NULL;
                    cached.video_path[0] = 0;
                    xsdk_log_write("HLS: cached %lu bytes", (unsigned long)bytes);
                } else {
                    snprintf(error, sizeof(error), "Cached HLS video could not be decoded.");
                }
            }
            if (nav->video)
                snprintf(nav->result, sizeof(nav->result), "%u x %u HLS%s. Start: pause.",
                         nav->image.width, nav->image.height,
                         browser_video_has_audio(nav->video) ? " / AAC" : "");
            else
                snprintf(nav->result, sizeof(nav->result), "%s", error);
            free_page(&cached);
            free_page(&page);
            goto copy_address;
        }
#endif
        bool mp4 = page.video_file || (page.size >= 8 && !memcmp(page.body + 4, "ftyp", 4));
        if (mp4 && (page.status < 200 || page.status >= 300)) {
            snprintf(nav->result, sizeof(nav->result), "Video download failed (HTTP %ld).", page.status);
            free_page(&page);
            goto copy_address;
        }
        if (mp4) {
            nav->video = page.video_file ?
                browser_video_open_file(page.video_file, page.video_path, page.size, &nav->image) :
                browser_video_open(page.body, page.size, &nav->image);
            if (nav->video) {
                if (page.video_file)
                    xsdk_log_write("MP4 disk cache: %lu bytes", (unsigned long)page.size);
                page.body = NULL;
                page.video_file = NULL;
            }
            snprintf(nav->result, sizeof(nav->result), "%s", nav->video ?
                     (browser_video_has_audio(nav->video) ? "MP4 / AAC. Start: pause." : "MP4 / H.264. Start: pause (video only).") :
                     "Unsupported MP4. H.264 up to 1280 x 720, Baseline or High.");
            free_page(&page);
            goto copy_address;
        }
#endif
#ifdef XB360_LAYOUT
        const bool page_ok = page.status >= 200 && page.status < 300;
        const bool html_document = !strncasecmp(page.media_type, "text/html", 9) ||
             !strncasecmp(page.media_type, "application/xhtml+xml", 21) ||
             (site_mode && !page.media_type[0]);
        unsigned free_mb = 0;
        const size_t layout_allowed = layout_allowed_bytes(layout_free_bytes(&free_mb));
        const bool memory_skipped = page.size > layout_allowed;
        if (!text_mode && html_document)
            nav->result[0] = 0;
        if (!text_mode && html_document && (page_ok || page.status >= 400) &&
            page.body && page.size && !memory_skipped) {
            /* WIP4: keep the original layout if JavaScript cannot paint. */
            if (!nav->viewport_width)
                nav->viewport_width = 960;
            if (!nav->viewport_height)
                nav->viewport_height = 540;
            
#ifdef XB360_LEXBOR
    /* Legacy Russian pages (windows-1251, koi8-r) must be UTF-8 before
     * lexbor/litehtml see them, otherwise every Cyrillic glyph is broken. */
    {
        size_t converted = 0;
        char charset[32] = "";
        char *utf8 = charset_convert_to_utf8(page.body, page.size, page.media_type,
                                             &converted, charset, sizeof(charset));
        if (utf8) {
            free(page.body);
            page.body = utf8;
            page.size = converted;
            xsdk_log_write("charset: %s -> utf-8 bytes=%zu", charset, converted);
        } else if (charset[0]) {
            xsdk_log_write("charset: %s", charset);
        }
    }
#endif

    /* Самописная инъекция `* {float:none!important}` для vBulletin убрана: она
     * ломала авторскую вёрстку форумов (двухколоночные темы схлопывались).
     * Настоящий float теперь считает htmlayout. */

#ifdef XB360_LEXBOR
    /* Rewrite srcset/lazy-load attributes and warm the image cache before
     * litehtml starts its synchronous layout. */
    nav->dom_nodes = 0;
    nav->prepass_images = 0;
    struct html_prepass prepass;
    if (!html_preprocess(page.body, page.size, 2 * 1024 * 1024, &prepass)) {
        nav->dom_nodes = prepass.nodes;
        nav->prepass_images = prepass.images;
        if (prepass.rewritten) {
            free(page.body);
            page.body = prepass.html;
            page.size = prepass.size;
        }
        xsdk_log_write("html: prepass nodes=%u images=%u lazy=%u srcset=%u css_links=%u bytes=%zu rewritten=%u",
                       prepass.nodes, prepass.images, prepass.lazy_fixed,
                       prepass.srcset_fixed, prepass.link_count, page.size, prepass.rewritten);
        if (prepass.pruned_bytes)
            xsdk_log_write("html: pruned bytes=%zu scripts=%u comments=%u attrs=%u",
                           prepass.pruned_bytes, prepass.pruned_scripts,
                           prepass.pruned_comments, prepass.pruned_attrs);
        transport_cache_reset_page();
        unsigned warmed = prefetch_page_resources(nav->effective_url, &prepass);
        if (warmed) {
            unsigned entries = 0;
            size_t cached_bytes = 0;
            transport_cache_report(NULL, NULL, &entries, &cached_bytes);
            unsigned stored = 0, incomplete = 0, http_bad = 0, body_bad = 0;
            transport_prefetch_report(&stored, &incomplete, &http_bad, &body_bad);
            xsdk_log_write("prefetch: urls=%u stored=%u incomplete=%u http_bad=%u body_bad=%u "
                           "css_links=%u entries=%u blocked=%u bytes=%zu",
                           warmed, stored, incomplete, http_bad, body_bad,
                           prepass.link_count, entries, transport_blocked_count(), cached_bytes);
        }
    } else {
        xsdk_log_write("html: prepass failed bytes=%zu", page.size);
    }
#endif
#ifdef XB360_LEXBOR
    /* A3: политика JS. Приоритет: префикс js: → белый список → бюджет узлов. */
    bool js_enabled = false;
    const char *js_reason = "budget";
    if (scripts) {
        js_enabled = true;
        js_reason = "prefix";
    } else if (js_host_in_whitelist(nav->effective_url)) {
        js_enabled = true;
        js_reason = "whitelist";
    } else if (nav->dom_nodes <= (unsigned)JS_BUDGET_NODE_LIMIT) {
        js_enabled = true;
    }
    xsdk_log_write("js: policy nodes=%u enabled=%d reason=%s",
                   nav->dom_nodes, js_enabled ? 1 : 0, js_reason);
#endif
    xsdk_log_write("site: prepared t=%llu", (unsigned long long)monotonic_ms());
    if (atomic_load(&nav->cancel)) {
        free_page(&page);
        goto done;
    }
    xsdk_log_write("layout: begin nodes=%u prepass_images=%u html_bytes=%zu free=%uMB allowed=%zu",
                   nav->dom_nodes, nav->prepass_images, page.size, free_mb, layout_allowed);
    unsigned long long layout_started = monotonic_ms();
    layout_resource_deadline = layout_started + 15000;
#ifdef XB360_LEXBOR
    render_html_with_links(page.body, page.size, nav->result, sizeof(nav->result), &nav->links);
    if (page_ok && js_enabled) {
        struct page_resource_context context = {&page, &nav->links};
        const unsigned watchdogs_before = browser_script_watchdogs();
        nav->live = live_markup_open(page.body, page.size, load_page_script, &context, nav->effective_url);
        if (nav->live && browser_script_watchdogs() != watchdogs_before) {
            /* A3: watchdog прервал скрипт — страница перерисовывается без JS:
             * live-дерево выбрасываем, ниже обычный layout по исходному HTML. */
            live_markup_close(nav->live);
            nav->live = NULL;
        } else if (nav->live && !snapshot_layout(nav, nav->effective_url, true)) {
            live_markup_close(nav->live);
            nav->live = NULL;
        }
    }
#endif
    if (!nav->layout)
        nav->layout = browser_layout_open_viewport(page.body, page.size, nav->effective_url,
            load_layout_style, g_images_enabled ? load_layout_image : NULL,
            nav->viewport_width, nav->viewport_height, &nav->image);
    nav->layout_ms = (unsigned)(monotonic_ms() - layout_started);
    if (atomic_load(&nav->cancel)) {
        free_page(&page);
        goto done;
    }
#ifdef XB360_LEXBOR
    {
        unsigned decoded = nav->layout ? browser_layout_decoded_images(nav->layout) : 0u;
        unsigned sheets = nav->layout ? browser_layout_stylesheets(nav->layout) : 0u;
        xsdk_log_write("layout: done ms=%u canvas=%ux%u decoded=%u css=%u",
                       nav->layout_ms, nav->image.width, nav->image.height, decoded, sheets);
        if (nav->layout) {
            struct browser_layout_image_stats stats;
            browser_layout_image_stats(nav->layout, &stats);
            xsdk_log_write("layout: images requested=%u decoded=%u fetch_failed=%u "
                           "decode_failed=%u deadline=%u budget_skipped=%u drawn=%u "
                           "draw_skipped=%u culled=%u",
                           stats.requested, stats.decoded, stats.fetch_failed,
                           stats.decode_failed, stats.deadline_skipped,
                           stats.budget_skipped, stats.drawn, stats.draw_skipped,
                           stats.culled);
        }
        unsigned hits = 0, misses = 0, entries = 0;
        size_t cached_bytes = 0;
        transport_cache_report(&hits, &misses, &entries, &cached_bytes);
        xsdk_log_write("layout: cache hits=%u misses=%u entries=%u bytes=%zu",
                       hits, misses, entries, cached_bytes);
    }
#endif
            if (nav->layout) {
                if (page_ok)
                    snprintf(nav->result, sizeof(nav->result),
                             "Graphics %u x %u. Left stick or D-pad: scroll.",
                             nav->image.width, nav->image.height);
                else {
                    xsdk_log_write("site: graphical HTTP error page, status=%ld", page.status);
                    snprintf(nav->result, sizeof(nav->result), "HTTP %ld: server returned an error page.", page.status);
                }
                free_page(&page);
                goto copy_address;
            }
        }
        if (!text_mode && html_document) {
            xsdk_log_write("layout: failed status=%ld bytes=%zu budget=%zu",
                           page.status, page.size, layout_allowed);
            if (memory_skipped || !nav->result[0])
                snprintf(nav->result, sizeof(nav->result), "HTTP %ld: %s", page.status,
                         memory_skipped ? "Page exceeds graphics memory budget." :
                                          "The page has no visible content.");
            else
                xsdk_log_write("layout: showing text fallback");
            free_page(&page);
            goto copy_address;
        }
#endif
        enum wav_result audio = page.status >= 200 && page.status < 300 ?
            browser_wav_play(page.body, page.size) : WAV_UNRECOGNIZED;
        bool mp3 = false;
        if (audio == WAV_UNRECOGNIZED && page.status >= 200 && page.status < 300) {
            size_t url_length = strcspn(page.effective_url, "?#");
            mp3 = !strcmp(page.media_type, "audio/mpeg") || !strcmp(page.media_type, "audio/mp3") ||
                  (url_length >= 4 && !strncasecmp(page.effective_url + url_length - 4, ".mp3", 4));
            if (mp3)
                audio = browser_mp3_play(page.body, page.size);
        }
        if (audio == WAV_UNRECOGNIZED) {
            enum image_result image = page.status >= 200 && page.status < 300 ?
                browser_image_decode(page.body, page.size, &nav->image) : IMAGE_OTHER;
            if (image == IMAGE_READY) {
                const struct browser_image *shown = &nav->image;
                if (shown->width != shown->source_width || shown->height != shown->source_height)
                    snprintf(nav->result, sizeof(nav->result), "Image: %u x %u -> %u x %u",
                             shown->source_width, shown->source_height, shown->width, shown->height);
                else
                    snprintf(nav->result, sizeof(nav->result), "Image: %u x %u",
                             shown->width, shown->height);
            } else if (image == IMAGE_REJECTED)
                snprintf(nav->result, sizeof(nav->result), "Image unsupported or over size limit.");
            else
                preview(&page, nav->result, &nav->links, scripts);
        } else {
            const char *message = audio == WAV_STARTED ? (mp3 ? "Playing MP3 audio." : "Playing WAV audio.") :
                audio == WAV_UNSUPPORTED ? (mp3 ? "Unsupported MP3 or decoded audio exceeds 16 MiB." :
                    "Unsupported WAV. Expected 16-bit PCM, mono or stereo.") :
                "Could not start Xbox audio.";
            snprintf(nav->result, sizeof(nav->result), "HTTP %ld\n\n%s", page.status, message);
            if (audio == WAV_STARTED)
                page.body = NULL;
        }
        DbgPrint("TrickWeb360 preview: %lu bytes\n", (unsigned long)strlen(nav->result));
        free_page(&page);
    }
#if defined(XB360_VIDEO) || defined(XB360_LAYOUT)
copy_address:
#endif
    snprintf(nav->url, sizeof(nav->url), "%s%s%s%s%s", site_mode ? "site:" : "", scripts ? "js:" : "", text_mode ? "text:" : "", stream ? "stream:" : "", address);
report:
    if (!native_form) {
        xsdk_log_write_bytes(nav->result, strlen(nav->result));
        xsdk_log_write_bytes("\n", 1);
    }
done:
#ifdef XB360_LAYOUT_HTMLAYOUT
    nav->missing_required |= live_markup_take_validation_hint(nav->live);
    form_submission_free(&nav->pending_form);
#endif
    atomic_store(&nav->done, true);
    atomic_store(&nav->alive, false);
    return NULL;
}

static bool start_navigation(pthread_t *thread, struct navigation *nav)
{
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0)
        return false;
    /* Test69: 512 КБ на рекурсивный парсер мало; свободной памяти ~400 МБ. */
    /* Test70: флаг «поток жив» ставится ДО pthread_create — иначе UI успевал
     * увидеть alive == false между созданием потока и началом его тела и
     * запускал второй поток на тот же nav.  Если поток не создался, флаг
     * обязательно снимаем, иначе навигация встанет навсегда. */
    atomic_store(&nav->alive, true);
    bool started = pthread_attr_setstacksize(&attributes, 4 * 1024 * 1024) == 0 &&
                   pthread_create(thread, &attributes, navigate, nav) == 0;
    if (!started)
        atomic_store(&nav->alive, false);
    pthread_attr_destroy(&attributes);
    return started;
}

struct performance_hud {
    uint64_t sampled_ms;
    uint32_t flips;
    bool initialized;
    char label[80];
};

static void update_performance_hud(struct performance_hud *hud)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return;

    uint64_t now = (uint64_t)time.tv_sec * 1000 + (uint64_t)time.tv_nsec / 1000000;
    uint64_t elapsed = now - hud->sampled_ms;
    if (hud->initialized && elapsed < 1000)
        return;

    XsdkPresentStats present;
    xsdk_present_stats(&present);
    char fps[20] = "--";
    if (hud->initialized) {
        uint32_t frames = present.flips - hud->flips;
        uint64_t tenths = ((uint64_t)frames * 10000 + elapsed / 2) / elapsed;
        snprintf(fps, sizeof(fps), "%u.%u", (unsigned)(tenths / 10), (unsigned)(tenths % 10));
    }
    hud->initialized = true;
    hud->sampled_ms = now;
    hud->flips = present.flips;

    MM_QUERY_STATISTICS_RESULT memory = {.size = sizeof(memory)};
    char free_ram[30] = "--";
    if (NT_SUCCESS(MmQueryStatistics(&memory))) {
        // MmQueryStatistics reports 4 KiB pages.
        snprintf(free_ram, sizeof(free_ram), "%u MiB",
                 (unsigned)(memory.title.available_pages / 256));
    }
    snprintf(hud->label, sizeof(hud->label), "FPS %s  |  Free RAM %s", fps, free_ram);
}

static const char *line_end(const char *text, uint32_t columns)
{
    while (*text && *text != '\n') {
        if (((unsigned char)*text & 0xC0) != 0x80) {
            if (!columns)
                break;
            --columns;
        }
        ++text;
    }
    return text;
}

static const char *next_line(const char *end)
{
    return *end == '\n' ? end + 1 : end;
}

struct page_scroll {
    uint16_t offsets[PAGE_TEXT_BYTES];
    size_t rows;
    size_t top;
    uint64_t next_step_ms;
    int direction;
};

static void index_page(struct page_scroll *scroll, const char *text, uint32_t columns)
{
    scroll->rows = 0;
    scroll->top = 0;
    scroll->direction = 0;
    for (const char *line = text; *line; line = next_line(line_end(line, columns)))
        scroll->offsets[scroll->rows++] = (uint16_t)(line - text);
}

static uint64_t monotonic_ms(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return 0;
    return (uint64_t)time.tv_sec * 1000 + (uint64_t)time.tv_nsec / 1000000;
}

static int stick_scroll(struct page_scroll *scroll, int16_t thumb_y)
{
    int amount = thumb_y;
    int direction = amount < -8000 ? 1 : amount > 8000 ? -1 : 0;
    if (!direction) {
        scroll->direction = 0;
        return 0;
    }

    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return 0;
    uint64_t now = (uint64_t)time.tv_sec * 1000 + (uint64_t)time.tv_nsec / 1000000;
    if (direction == scroll->direction && now < scroll->next_step_ms)
        return 0;
    unsigned strength = (unsigned)(amount < 0 ? -amount : amount);
    scroll->direction = direction;
    scroll->next_step_ms = now + 240 - (strength - 8000) * 195 / 24768;
    return direction;
}

static size_t move_selection(struct page_scroll *scroll, size_t current, size_t last,
                             uint16_t pressed, int16_t thumb_y)
{
    int step = stick_scroll(scroll, thumb_y);
    if (pressed & INPUT_GAMEPAD_DPAD_UP)
        step = -1;
    else if (pressed & INPUT_GAMEPAD_DPAD_DOWN)
        step = 1;
    if (current > last)
        current = last;
    if (step < 0 && current)
        return current - 1;
    if (step > 0 && current < last)
        return current + 1;
    return current;
}

static size_t page_link_at(const struct browser_links *links, size_t offset)
{
    size_t low = 0, high = links->span_count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (links->spans[mid].end <= offset)
            low = mid + 1;
        else
            high = mid;
    }
    return low < links->span_count && links->spans[low].start <= offset
         ? links->spans[low].link : BROWSER_LINK_LIMIT;
}

static size_t page_link_under_cursor(const char *text, const struct browser_links *links,
                                     const struct page_scroll *scroll, size_t visible,
                                     unsigned columns, unsigned scale, int x, int y)
{
    if (x < PAGE_MARGIN || y < PAGE_TOP)
        return BROWSER_LINK_LIMIT;
    size_t row = (unsigned)(y - PAGE_TOP) / (XSDK_TEXT_CELL_HEIGHT * scale);
    unsigned column = (unsigned)(x - PAGE_MARGIN) / (XSDK_TEXT_CELL_WIDTH * scale);
    if (row >= visible || scroll->top + row >= scroll->rows || column >= columns)
        return BROWSER_LINK_LIMIT;
    const char *line = text + scroll->offsets[scroll->top + row];
    const char *glyph = line_end(line, column);
    return glyph < line_end(line, columns) ? page_link_at(links, glyph - text) : BROWSER_LINK_LIMIT;
}

static void draw_page(const char *text, uint32_t width, size_t visible, uint32_t columns,
                      uint32_t scale, struct page_scroll *scroll, const struct browser_links *links)
{
    size_t max_top = scroll->rows > visible ? scroll->rows - visible : 0;
    uint32_t line_height = XSDK_TEXT_CELL_HEIGHT * scale;
    if (!visible)
        return;

    for (size_t row = 0; row < visible && row + scroll->top < scroll->rows; ++row) {
        char line[128 * 4 + 1];
        const char *start = text + scroll->offsets[row + scroll->top];
        const char *end = line_end(start, columns);
        unsigned column = 0;
        while (start < end) {
            const char *run = start;
            size_t link = page_link_at(links, run - text);
            unsigned x = PAGE_MARGIN + column * XSDK_TEXT_CELL_WIDTH * scale;
            do {
                ++run;
                while (run < end && ((unsigned char)*run & 0xC0) == 0x80)
                    ++run;
                ++column;
            } while (run < end && run - start < (int)sizeof(line) - 4 &&
                     page_link_at(links, run - text) == link);
            size_t bytes = (size_t)(run - start);
            if (bytes >= sizeof(line))
                bytes = sizeof(line) - 1;
            memcpy(line, start, bytes);
            line[bytes] = 0;
            xsdk_text_draw(x, PAGE_TOP + (int32_t)row * line_height,
                           scale, link < links->count ? 0xFF66CFFF : 0xFFE9EEF5, line);
            start = run;
        }
    }

    if (max_top) {
        size_t thumb = visible * visible / scroll->rows;
        if (!thumb)
            thumb = 1;
        size_t first = scroll->top * (visible - thumb) / max_top;
        for (size_t row = 0; row < visible; ++row) {
            bool active = row >= first && row - first < thumb;
            xsdk_text_draw((int32_t)width - PAGE_MARGIN - 10, PAGE_TOP + (int32_t)row * line_height,
                           1, active ? 0xFF66E3C4 : 0xFF344761, active ? "\xE2\x96\x88" : "|");
        }
    }
}
enum { HISTORY_LIMIT = 16 };

struct browser_history {
    char urls[HISTORY_LIMIT][512];
    size_t count;
    size_t current;
};

static void remember_address(struct browser_history *history, const char *url)
{
    if (history->count && !strcmp(history->urls[history->current], url))
        return;

    size_t index = history->count ? history->current + 1 : 0;
    if (index == HISTORY_LIMIT) {
        memmove(history->urls, history->urls + 1,
                (HISTORY_LIMIT - 1) * sizeof(history->urls[0]));
        --index;
    }
    snprintf(history->urls[index], sizeof(history->urls[index]), "%s", url);
    history->current = index;
    history->count = index + 1;
}

enum { TAB_LIMIT = 4, KEY_COLUMNS = 15 };
enum panel { PAGE, MENU, LINKS, KEYBOARD, IMAGE_FULL };
enum command { ADDRESS, PREVIOUS, FORWARD, RELOAD, HOME, OPEN_LINKS,
               NEW_TAB, CLOSE_TAB, ZOOM, DIAGNOSTICS, SEARCH_PAGE, DISPLAY_MODE,
               IMAGES_TOGGLE, PAGE_ZOOM, COMMAND_COUNT };
enum app_screen { SCREEN_DEVICE, SCREEN_HOME, SCREEN_MEDIA_BROWSER, SCREEN_SEARCH, SCREEN_SITE, SCREEN_BROWSER };

static bool media_url(const char *url)
{
    return url &&
           (!strcmp(url, "about:video") || !strcmp(url, "about:video-hd") ||
            !strcmp(url, "about:motion") || !strcmp(url, "about:earth") ||
            !strcmp(url, "about:graphics") || !strcmp(url, "about:gif") ||
            !strcmp(url, "about:vector") || !strcmp(url, "about:testmp3") ||
            !strcmp(url, "about:testwav"));
}

static const char *const command_names[COMMAND_COUNT] = {
    "Address", "Back", "Forward", "Reload", "Home", "Page links",
    "New tab", "Close tab", "Text zoom", "Diagnostics", "Search page", "Screen mode",
    "Images: on/off", "Page zoom"
};
static const char keys[] =
    "abcdefghijklmnopqrstuvwxyz0123456789-._~:/?#[]@!$&'()*+,;=%ABCDEFGHIJKLMNOPQRSTUVWXYZ \"\\<>^{}|`";

struct browser_tab {
    struct navigation nav;
    struct browser_history history;
    size_t top;
    bool open;
};

/* Текст интерфейса лежит ПОВЕРХ страницы (страница теперь во весь экран), поэтому
 * каждая строка рисуется с контрастной подложкой: тёмное гало + сам глиф. */
static void hud_text(int32_t x, int32_t y, uint32_t scale, uint32_t color, const char *text)
{
    xsdk_text_draw(x + 1, y + 1, scale, 0xFF000000, text);
    xsdk_text_draw(x, y, scale, color, text);
}

static void rule(uint32_t width, int32_t y)
{
    char line[129];
    size_t count = (width - 2 * PAGE_MARGIN) / XSDK_TEXT_CELL_WIDTH;
    if (count > sizeof(line) - 1)
        count = sizeof(line) - 1;
    memset(line, '_', count);
    line[count] = 0;
    xsdk_text_draw(PAGE_MARGIN, y, 1, 0xFF344761, line);
}

static void draw_keyboard(size_t key, bool form)
{
    xsdk_text_draw(PAGE_MARGIN, PAGE_TOP, 1, 0xFF66E3C4, form ? "SEARCH PAGE" : "ENTER ADDRESS");
    for (size_t i = 0; i < sizeof(keys) - 1; ++i) {
        char label[] = {i == key ? '[' : ' ', (keys[i] == ' ' ? '_' : keys[i]), i == key ? ']' : ' ', 0};
        xsdk_text_draw(PAGE_MARGIN + (int32_t)(i % KEY_COLUMNS) * 32,
                       PAGE_TOP + 28 + (int32_t)(i / KEY_COLUMNS) * 24,
                       1, i == key ? 0xFF66E3C4 : 0xFFE9EEF5, label);
    }
}

struct browser_pointer { int x, y; bool visible; };

static int pointer_step(int axis)
{
    const int deadzone = 6500;
    if (axis > deadzone)
        return 1 + (axis - deadzone) / 1600;
    if (axis < -deadzone)
        return -1 + (axis + deadzone) / 1600;
    return 0;
}

static int analog_step(int16_t axis, bool *latched)
{
    if (axis > 20000 && !*latched) {
        *latched = true;
        return -1;
    }
    if (axis < -20000 && !*latched) {
        *latched = true;
        return 1;
    }
    if (axis > -10000 && axis < 10000)
        *latched = false;
    return 0;
}

static int pointer_clamp(int coordinate, unsigned extent)
{
    if (coordinate < 0)
        return 0;
    return (unsigned)coordinate < extent ? coordinate : (int)extent - 1;
}

static bool open_page_link(struct navigation *nav, size_t index)
{
    const char *href = nav->links.href[index];
    if ((!strcmp(nav->url, "about:test34") || !strcmp(nav->url, "about:test31") ||
         !strcmp(nav->url, "about:test30")) &&
        !strcmp(href, "about:gif")) {
        snprintf(nav->url, sizeof(nav->url), "%s", href);
        return true;
    }
    const char *base = nav->effective_url[0] ? nav->effective_url : nav->url;
    char link_base[BROWSER_URL_BYTES];
    if (nav->links.base_href[0] &&
        !resolve_page_link(base, nav->links.base_href, link_base, sizeof(link_base)))
        base = link_base;
    return resolve_page_link(base, href, nav->url, sizeof(nav->url)) == 0;
}

static void move_pointer(struct browser_pointer *pointer, const INPUT_GAMEPAD *gamepad,
                         unsigned width, unsigned height)
{
    int dx = pointer_step(gamepad->thumb_rx), dy = pointer_step(gamepad->thumb_ry);
    if (dx || dy) {
        pointer->visible = true;
        pointer->x = pointer_clamp(pointer->x + dx, width);
        pointer->y = pointer_clamp(pointer->y - dy, height);
    }
}

static size_t items_in_panel(unsigned height)
{
    return height > PAGE_TOP + PAGE_FOOTER + 24 ?
        (height - PAGE_TOP - PAGE_FOOTER - 24) / XSDK_TEXT_CELL_HEIGHT : 0;
}

static size_t panel_first(size_t selection, size_t visible)
{
    return visible && selection >= visible ? selection - visible + 1 : 0;
}


static bool pointer_in_image(const struct browser_pointer *pointer, struct media_rect rect)
{
    unsigned x = (unsigned)pointer->x, y = (unsigned)pointer->y;
    return x >= rect.x && x - rect.x < rect.width && y >= rect.y && y - rect.y < rect.height;
}

/* Страница занимает ВЕСЬ экран (кроме полей 16:10), поэтому экранные координаты
 * курсора превращаются в координаты страницы вычитанием поля, а не через
 * media_fit с полями 30/188/58 — та схема осталась от 1220x664 внутри рамки и
 * именно из-за неё клики приходили мимо (`click: A missed at …`). */
static bool page_point_of_pointer(const struct browser_pointer *pointer, const struct browser_image *image,
                                  unsigned *x, unsigned *y)
{
    if (pointer->x < 0 || pointer->y < (int)g_display.page_offset_y)
        return false;
    const unsigned px = (unsigned)pointer->x;
    const unsigned py = (unsigned)(pointer->y - (int)g_display.page_offset_y);
    if (px >= g_display.page_width || py >= g_display.page_height || !image->width || !image->height)
        return false;
    *x = (unsigned)((uint64_t)px * image->width / g_display.page_width);
    *y = (unsigned)((uint64_t)py * image->height / g_display.page_height);
    return true;
}

static void draw_pointer(const struct browser_pointer *pointer, unsigned width, unsigned height)
{
    if (pointer->visible && width >= XSDK_TEXT_CELL_WIDTH && height >= XSDK_TEXT_CELL_HEIGHT)
        xsdk_text_draw(pointer_clamp(pointer->x, width - XSDK_TEXT_CELL_WIDTH + 1),
                       pointer_clamp(pointer->y, height - XSDK_TEXT_CELL_HEIGHT + 1),
                       1, 0xFFFFDE77, "+");
}

#ifdef XB360_VIDEO
void browser_video_check_flip(struct browser_video *video);
void browser_video_queue_flip(struct browser_video *video, const struct browser_image *image, unsigned render_us);

static uint64_t render_time_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static void log_video_frame(struct navigation *nav)
{
    size_t got, total;
    if (!nav->first_video_frame_logged && browser_video_range_progress(nav->video, &got, &total)) {
        xsdk_log_write("Range first frame submitted: %lu / %lu bytes",
                       (unsigned long)got, (unsigned long)total);
        nav->first_video_frame_logged = true;
    }
}
#endif

#ifdef XB360_VIDEO_GPU_YUV
#include "xsdk/shader.h"
#include "xsdk/texture.h"
#include "texture_shaders.h"

/* ---------- снимок кадра своими силами ---------- */

/* XBDM-снимок отдаёт 640x480, хотя страница рисуется в 1280x720. Поэтому умеем
 * сохранять канвас сами: файл game:/shot.bmp (24-bit BMP) рядом с .xex, а с ПК
 * забираем его по XBDM. Включается наличием game:/shot.txt. */
static bool shot_done;

static bool shot_requested(void)
{
    FILE *flag = fopen("game:/shot.txt", "rb");
    if (!flag) {
        shot_done = true;
        return false;
    }
    fclose(flag);
    return true;
}

static void save_canvas_bmp(const struct browser_image *image)
{
    if (!image || !image->pixels || !image->width || !image->height)
        return;
    const unsigned width = image->width, height = image->height;
    const unsigned row_bytes = width * 3u;
    const unsigned padding = (4u - (row_bytes & 3u)) & 3u;
    const unsigned stride = row_bytes + padding;
    const unsigned pixel_bytes = stride * height;
    const unsigned file_bytes = 54u + pixel_bytes;
    FILE *file = fopen("game:/shot.bmp", "wb");
    if (!file)
        return;
    unsigned char header[54] = {0};
    header[0] = 'B';
    header[1] = 'M';
    header[2] = (unsigned char)(file_bytes);
    header[3] = (unsigned char)(file_bytes >> 8);
    header[4] = (unsigned char)(file_bytes >> 16);
    header[5] = (unsigned char)(file_bytes >> 24);
    header[10] = 54;
    header[14] = 40;
    header[18] = (unsigned char)(width);
    header[19] = (unsigned char)(width >> 8);
    header[20] = (unsigned char)(width >> 16);
    header[21] = (unsigned char)(width >> 24);
    header[22] = (unsigned char)(height);
    header[23] = (unsigned char)(height >> 8);
    header[24] = (unsigned char)(height >> 16);
    header[25] = (unsigned char)(height >> 24);
    header[26] = 1;
    header[28] = 24;
    header[34] = (unsigned char)(pixel_bytes);
    header[35] = (unsigned char)(pixel_bytes >> 8);
    header[36] = (unsigned char)(pixel_bytes >> 16);
    header[37] = (unsigned char)(pixel_bytes >> 24);
    fwrite(header, 1, sizeof(header), file);
    unsigned char *row = (unsigned char *)malloc(stride);
    if (!row) {
        fclose(file);
        return;
    }
    for (unsigned y = height; y-- > 0;) {
        const uint32_t *src = image->pixels + (size_t)y * width;
        for (unsigned x = 0; x < width; ++x) {
            const uint32_t pixel = src[x];
            row[x * 3 + 0] = (unsigned char)(pixel & 0xFF);          /* B */
            row[x * 3 + 1] = (unsigned char)((pixel >> 8) & 0xFF);   /* G */
            row[x * 3 + 2] = (unsigned char)((pixel >> 16) & 0xFF);  /* R */
        }
        for (unsigned pad = 0; pad < padding; ++pad)
            row[row_bytes + pad] = 0;
        fwrite(row, 1, stride, file);
    }
    free(row);
    fclose(file);
    shot_done = true;
    remove("game:/shot.txt");
    xsdk_log_write("shot: saved game:/shot.bmp %ux%u bytes=%u", width, height, file_bytes);
}

/* Fetch Y/U/V into r1/r2/r3, then three MADs accumulate RGB and export alpha=1.
   Constants c0/c1/c2 are the matrix columns and c3 supplies the range bias. */
static const uint32_t video_pixel_shader[] = {
	0x102A1100, 0x00000074, 0x00000060, 0x00000000, 0x00000024, 0x00000000,
	0x00000050, 0x00000000, 0x00000000, 0x00000028, 0x0000001C, 0x00000023,
	0xFFFF0300, 0x00000000, 0x00000000, 0x00001000, 0x0000001C, 0x70735F33,
	0x5F300078, 0x6F737400, 0x00000000, 0x00000060, 0x10000400, 0x00000008,
	0x00000000, 0x00002023, 0x00010007, 0x00000001, 0x00000050, 0x00153002,
	0x00001200, 0xC4000000, 0x00003005, 0x00002200, 0x00000000, 0x90001001,
	0x1FFFF688, 0x00004002, 0x90102001, 0x1FFFF688, 0x00004002, 0x90203001,
	0x1FFFF688, 0x00004002, 0xC80F0004, 0x006C0000, 0x8B010003, 0xC80F0004,
	0x006C0000, 0xAB020104, 0xC80F8000, 0x006C0000, 0xAB030204,
};

static struct {
    uint64_t create, upload, bind, draw, present, since;
    uint64_t plane_copy, plane_flush;
    unsigned frames, uploads, y_pitch, tex_pitch;
} video_render_times;

static void record_video_present(uint64_t start)
{
    uint64_t now = render_time_us();
    video_render_times.present += now - start;
    unsigned n = ++video_render_times.frames;
    if (!video_render_times.since)
        video_render_times.since = start;
    if (now - video_render_times.since < 1000000)
        return;
    xsdk_log_write("render_breakdown: create_tex_us=%llu upload_us=%llu shader_bind_us=%llu draw_us=%llu present_us=%llu",
                   (unsigned long long)(video_render_times.create / n),
                   (unsigned long long)(video_render_times.upload / n),
                   (unsigned long long)(video_render_times.bind / n),
                   (unsigned long long)(video_render_times.draw / n),
                   (unsigned long long)(video_render_times.present / n));
    if (video_render_times.uploads)
        xsdk_log_write("upload_breakdown: lock_us=0 memcpy_us=%llu unlock_us=0 staging_create_us=0 staging_destroy_us=0 flush_us=%llu y_pitch=%u tex_pitch=%u",
                       (unsigned long long)(video_render_times.plane_copy / video_render_times.uploads),
                       (unsigned long long)(video_render_times.plane_flush / video_render_times.uploads),
                       video_render_times.y_pitch, video_render_times.tex_pitch);
    memset(&video_render_times, 0, sizeof(video_render_times));
    video_render_times.since = now;
}

struct video_texture_slot {
    XsdkTexture planes[3];
    volatile uint32_t *plane_memory;
    unsigned plane_bytes;
    volatile uint32_t *vertices;
    uint32_t fence;
    unsigned generation, revision;
};

static struct {
    XsdkShader vertex, pixel;
    XsdkSamplerState sampler;
    struct video_texture_slot slots[2];
    unsigned width, height, next;
} video_view;

static void close_video_view(void)
{
    for (unsigned i = 0; i < 2; ++i) {
        struct video_texture_slot *slot = &video_view.slots[i];
        if (slot->fence && !xsdk_gpu_fence_done(slot->fence))
            return;
    }
    for (unsigned i = 0; i < 2; ++i) {
        struct video_texture_slot *slot = &video_view.slots[i];
        if (slot->vertices)
            xsdk_gpu_free(slot->vertices);
        if (slot->plane_memory)
            xsdk_gpu_free(slot->plane_memory);
    }
    if (video_view.vertex.microcode)
        xsdk_shader_free(&video_view.vertex);
    if (video_view.pixel.microcode)
        xsdk_shader_free(&video_view.pixel);
    memset(&video_view, 0, sizeof(video_view));
}

/* Linear R8 keeps the visible width in the sampler and pads the row pitch.
   Write whole words to the write-combined allocation, including the row tail. */
static void upload_video_plane(const XsdkTexture *texture, const uint8_t *source,
                               unsigned stride)
{
    for (unsigned y = 0; y < texture->height; ++y) {
        volatile uint32_t *dst = texture->texels + (size_t)y * texture->pitch / 4;
        unsigned x = 0;
        for (; x + 4 <= texture->width; x += 4) {
            uint32_t word;
            memcpy(&word, source + x, sizeof(word));
            *dst++ = word;
        }
        if (x < texture->width) {
            uint32_t word = 0;
            memcpy(&word, source + x, texture->width - x);
            *dst = word;
        }
        source += stride;
    }
}

static bool draw_video_yuv(const struct browser_image *image, unsigned width, unsigned height,
                           struct media_rect rect)
{
    if (!image->pixels || !rect.width || !rect.height)
        return false;
    struct browser_yuv_frame frame = browser_video_yuv_frame(image);
    const unsigned strides[] = {frame.stride_y, frame.stride_u, frame.stride_v};
    const uint8_t *planes[] = {frame.plane_y, frame.plane_u, frame.plane_v};
    if (video_view.width != frame.width || video_view.height != frame.height) {
        close_video_view();
        if (video_view.width)
            return false;
        static const XsdkVertexElement layout[] = {
            {.usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0},
            {.usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 16},
        };
        if (!NT_SUCCESS(xsdk_shader_load(&video_view.vertex, texture_vertex_shader, sizeof texture_vertex_shader)) ||
            !NT_SUCCESS(xsdk_shader_load(&video_view.pixel, video_pixel_shader, sizeof video_pixel_shader)) ||
            !NT_SUCCESS(xsdk_shader_set_vertex_layout(&video_view.vertex, layout, 2, (const uint32_t[]){24})))
            goto setup_failed;
        uint64_t create_start = render_time_us();
        for (unsigned bank = 0; bank < 2; ++bank) {
            struct video_texture_slot *slot = &video_view.slots[bank];
            unsigned offsets[3];
            for (unsigned i = 0; i < 3; ++i) {
                if (!NT_SUCCESS(xsdk_texture_init(&slot->planes[i], XSDK_FORMAT_R8, strides[i],
                                                  i ? (frame.height + 1) / 2 : frame.height, 1, false)))
                    goto setup_failed;
                offsets[i] = slot->plane_bytes;
                slot->plane_bytes += (slot->planes[i].size_bytes + 4095u) & ~4095u;
            }
            slot->plane_memory = xsdk_gpu_alloc(slot->plane_bytes);
            if (!slot->plane_memory)
                goto setup_failed;
            for (unsigned i = 0; i < 3; ++i)
                xsdk_texture_attach(&slot->planes[i], slot->plane_memory + offsets[i] / 4);
            slot->vertices = xsdk_gpu_alloc(6 * 24);
            if (!slot->vertices)
                goto setup_failed;
        }
        video_render_times.create += render_time_us() - create_start;
        xsdk_log_write("video: textures_reused=yes gpu_wait=removed texture_format=L8 shader_compiled_once=yes render_target=backbuffer");
        xsdk_texture_sampler_state(&video_view.sampler, &(const XsdkSampler){
            .mag_filter = XSDK_FILTER_LINEAR, .min_filter = XSDK_FILTER_LINEAR,
            .address_u = XSDK_ADDRESS_CLAMP, .address_v = XSDK_ADDRESS_CLAMP,
        });
        unsigned pitch = video_view.slots[0].planes[0].pitch;
        xsdk_log_write("video: tex_aligned=yes tex_width=%u pitch_match=%s y_pitch=%u tex_pitch=%u upload_batched=yes memcpy_path=cpu",
                       frame.width, pitch == frame.stride_y ? "yes" : "no", frame.stride_y, pitch);
        video_view.width = frame.width;
        video_view.height = frame.height;
    }

    unsigned bank = video_view.next;
    struct video_texture_slot *slot = &video_view.slots[bank];
    if (slot->fence && !xsdk_gpu_fence_done(slot->fence)) {
        bank ^= 1;
        slot = &video_view.slots[bank];
        if (slot->fence && !xsdk_gpu_fence_done(slot->fence))
            return false;
    }
    video_view.next = bank ^ 1;

    uint64_t upload_start = render_time_us();
    bool upload = slot->generation != image->generation || slot->revision != image->revision;
    if (upload) {
        uint64_t copy_start = render_time_us();
        for (unsigned i = 0; i < 3; ++i)
            upload_video_plane(&slot->planes[i], planes[i], strides[i]);
        video_render_times.plane_copy += render_time_us() - copy_start;
        ++video_render_times.uploads;
        video_render_times.y_pitch = frame.stride_y;
        video_render_times.tex_pitch = slot->planes[0].pitch;
    }

    float left = 2.0f * ((float)rect.x - 0.5f) / width - 1.0f;
    float right = left + 2.0f * rect.width / width;
    float top = 1.0f - 2.0f * ((float)rect.y - 0.5f) / height;
    float bottom = top - 2.0f * rect.height / height;
    const float quad[6][6] = {
        {left, top, 0, 1, 0, 0}, {right, top, 0, 1, 1, 0}, {left, bottom, 0, 1, 0, 1},
        {left, bottom, 0, 1, 0, 1}, {right, top, 0, 1, 1, 0}, {right, bottom, 0, 1, 1, 1},
    };
    uint32_t words[36];
    memcpy(words, quad, sizeof(words));
    for (unsigned i = 0; i < 36; ++i)
        slot->vertices[i] = words[i];
    uint64_t flush_start = render_time_us();
    __asm__ volatile("sync" ::: "memory");
    xsdk_gpu_invalidate(xsdk_gpu_address(slot->vertices), sizeof(words));
    if (upload) {
        xsdk_gpu_invalidate(slot->planes[0].address, slot->plane_bytes);
        video_render_times.plane_flush += render_time_us() - flush_start;
        slot->generation = image->generation;
        slot->revision = image->revision;
    }

    video_render_times.upload += render_time_us() - upload_start;

    uint64_t bind_start = render_time_us();
    float y_scale = frame.full_range ? 1.0f : 255.0f / 219.0f;
    float c_scale = frame.full_range ? 1.0f : 255.0f / 224.0f;
    float y_bias = frame.full_range ? 0.0f : -16.0f / 219.0f;
    float rv = (frame.bt709 ? 1.5748f : 1.402f) * c_scale;
    float gu = (frame.bt709 ? -0.187324f : -0.344136f) * c_scale;
    float gv = (frame.bt709 ? -0.468124f : -0.714136f) * c_scale;
    float bu = (frame.bt709 ? 1.8556f : 1.772f) * c_scale;
    float center = 128.0f / 255.0f;
    const float matrix[4][4] = {
        {y_scale, y_scale, y_scale, 0},
        {0, gu, bu, 0},
        {rv, gv, 0, 0},
        {y_bias - center * rv, y_bias - center * (gu + gv), y_bias - center * bu, 1},
    };
    xsdk_gpu_set_shaders(&video_view.vertex, &video_view.pixel);
    xsdk_gpu_set_pixel_constants(0, &matrix[0][0], 4);
    xsdk_gpu_set_vertices(0, xsdk_gpu_address(slot->vertices), sizeof(words));
    for (unsigned i = 0; i < 3; ++i)
        xsdk_gpu_set_texture(i, &slot->planes[i], &video_view.sampler);
    uint64_t draw_start = render_time_us();
    video_render_times.bind += draw_start - bind_start;
    xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, 6);
    slot->fence = xsdk_gpu_fence();
    video_render_times.draw += render_time_us() - draw_start;
    return true;

setup_failed:
    xsdk_log_write("video: GPU YUV shader or texture setup failed");
    close_video_view();
    return false;
}
#endif

static void show(uint32_t width, uint32_t height, struct navigation *initial, bool network)
{
    static struct browser_tab tabs[TAB_LIMIT];
    struct browser_tab *tab = &tabs[0];
    struct navigation *nav = &tab->nav;
    char home[BROWSER_URL_BYTES];
    snprintf(home, sizeof(home), "%s", initial->url);
    snprintf(nav->url, sizeof(nav->url), "%s", initial->url);
    snprintf(nav->result, sizeof(nav->result), "%s", initial->result);
    memcpy(nav->effective_url, initial->effective_url, sizeof(nav->effective_url));
    nav->status = initial->status;
    nav->links = initial->links;
    nav->image = initial->image;
#ifdef XB360_LAYOUT
    nav->layout = initial->layout;
    nav->live = initial->live;
    initial->layout = NULL;
    initial->live = NULL;
#endif
#ifdef XB360_VIDEO
    nav->video = initial->video;
    initial->video = NULL;
#endif
    initial->image = (struct browser_image){0};
    tab->open = true;
    if (nav->url[0])
        remember_address(&tab->history, nav->url);

    uint32_t text_width = width > 2 * PAGE_MARGIN + 20 ? width - 2 * PAGE_MARGIN - 20 : 10;
    uint32_t columns = text_width / XSDK_TEXT_CELL_WIDTH;
    if (columns > 128)
        columns = 128;
#ifdef XB360_LAYOUT
    for (unsigned i = 0; i < TAB_LIMIT; ++i) {
        /* Страница занимает ВЕСЬ экран: вьюпорт = вся поверхность вывода,
         * никаких 30-пиксельных полей и 56 строк «шапки».  Интерфейс сверху
         * накладывается узкой полосой (see draw_hud_band). */
        tabs[i].nav.viewport_width = g_display.page_width ? g_display.page_width : width;
        tabs[i].nav.viewport_height = g_display.page_height ? g_display.page_height : height;
    }
#endif
    unsigned active = 0;
    unsigned scale = 1;
    enum command toolbar = ADDRESS;
    enum panel panel = PAGE;
    struct ui_state ui = {.address_visible = true};
    enum app_screen screen = SCREEN_HOME;
    enum app_screen last_browser_origin = SCREEN_HOME;
    bool screen_stick_latched = false;
    bool screen_submit = false;
    bool media_image_pending = false;
    char screen_url[BROWSER_URL_BYTES] = {0};
    bool site_pending = false;
    uint64_t site_started_ms = 0;

    char page_hint[192] = {0};
    /* Справка: что ответила приставка и под что подстроились (виден 9 секунд). */
    browser_display_describe(&g_display, page_hint, sizeof(page_hint));
    uint64_t image_hint_until = 0;
    uint64_t page_hint_until = monotonic_ms() + 9000;
    /* Test71: никакой «загрузки вне страницы».  Пока поток навигации жив,
     * новая страница не стартует и ничего не запоминается: A/B только отменяют
     * текущую загрузку, а следующий заход — исключительно по воле пользователя. */
    bool clear_image_frame = false;
    size_t selection = 0, key = 0;
    bool diagnostics = true, working = false, link_error = false;
    enum command pending = COMMAND_COUNT;
    uint16_t previous = 0;
    pthread_t worker;
    struct page_scroll scroll = {0};
    struct performance_hud hud = {.label = "FPS --  |  Free RAM --"};
    VIDEO_MODE mode = {0};
    VdQueryVideoMode(&mode);
    struct media_aspect media_aspect = media_output_aspect(mode.display_width, mode.display_height,
                                                          mode.is_widescreen,
                                                          !mode.is_interlaced && !mode.is_widescreen);
    xsdk_log_write("Video output: %ux%u%s, render surface: %ux%u",
                   (unsigned)mode.display_width, (unsigned)mode.display_height,
                   mode.is_interlaced ? " interlaced" : "", width, height);
    bool system_keyboard = !mode.is_interlaced && width >= 852 && height >= 480;
    char entry[BROWSER_URL_BYTES] = {0};
    bool form_entry = false;
#ifdef XB360_LAYOUT_HTMLAYOUT
    lxb_dom_node_t *editing_control = NULL;
    bool password_entry = false;
#endif
#ifdef XB360_LAYOUT
    uint64_t next_timer_poll = 0;
#endif
    struct browser_pointer pointer = {(int)width / 2, (int)height / 2, false};
    bool pointer_aimed = false;
    /* A13/L2 signoff: разовый клик A из game:/click.txt (x,y или auto). */
    bool click_injected = false;
    uint64_t click_poll_at = 0;
    index_page(&scroll, nav->result, columns);
    home_init();
    if (storage_device_needs_prompt()) {
        home_deactivate();
        device_screen_activate();
        screen = SCREEN_DEVICE;
    } else {
        home_activate();
    }

    /* Test50: no page loads until the user picks a home item. */

    /* Автозапуск из game:\url.txt: позволяет проверять сборку по сети без
     * нажатий на приставке — залил файл, запустил титул, снял лог и кадр. */
    {
        FILE *auto_url = fopen("game:/url.txt", "rb");
        if (auto_url) {
            if (fgets(screen_url, sizeof(screen_url), auto_url)) {
                size_t length = strlen(screen_url);
                while (length && (screen_url[length - 1] == '\n' || screen_url[length - 1] == '\r' ||
                                  screen_url[length - 1] == ' '))
                    screen_url[--length] = 0;
                if (length) {
                    screen_submit = true;
                    /* Без этого экран остаётся домашним: страница грузится, но
                     * пользователь её не видит (рейс показывал home в кадре). */
                    last_browser_origin = SCREEN_HOME;
                    screen = SCREEN_BROWSER;
                }
            }
            fclose(auto_url);
        }
    }

    /* Автовыход для приёмки по сети: game:/exit.txt = через сколько секунд
     * после первой завершённой загрузки страницы закрыть браузер (штатный
     * выход, как Back на домашнем экране — transport_stop успевает записать
     * cookie-jar). Без файла поведение прежнее. */
    unsigned auto_exit_seconds = 0;
    {
        FILE *exit_file = fopen("game:/exit.txt", "rb");
        if (exit_file) {
            char digits[8] = {0};
            if (fgets(digits, sizeof(digits), exit_file))
                auto_exit_seconds = (unsigned)strtoul(digits, NULL, 10);
            fclose(exit_file);
        }
    }
    uint64_t auto_exit_at = 0;
    /* Экран выбора накопителя не открывает страницу, поэтому таймер приёмки
     * для него запускается сразу: иначе титул на этом экране не закрыть по сети. */
    if (auto_exit_seconds && screen == SCREEN_DEVICE)
        auto_exit_at = monotonic_ms() + (uint64_t)auto_exit_seconds * 1000u;

    for (;;) {
        if (auto_exit_at && monotonic_ms() >= auto_exit_at) {
            xsdk_log_write("exit: auto timer %u s elapsed", auto_exit_seconds);
            break;
        }
        if (working && atomic_load(&nav->done)) {
            pthread_join(worker, NULL);
            if (atomic_load(&nav->cancel)) {
                atomic_store(&nav->cancel, false);
                nav->requested = false;
#ifdef XB360_LAYOUT
                nav->live_event[0] = 0;
                nav->live_follow_link = false;
                nav->live_form_change = false;
#ifdef XB360_LAYOUT_HTMLAYOUT
                nav->missing_required = false;
                nav->live_control_click[0] = 0;
                nav->live_edit_control[0] = 0;
#endif
#endif
                site_pending = false;
                working = false;
                xsdk_log_write("navigation: cancelled by B, results discarded");
                continue;
            }
            toolbar = ADDRESS;
            if (nav->requested && pending != PREVIOUS && pending != FORWARD)
                remember_address(&tab->history, nav->url);
            working = false;
            if (auto_exit_seconds && !auto_exit_at)
                auto_exit_at = monotonic_ms() + (uint64_t)auto_exit_seconds * 1000u;
#ifdef XB360_LAYOUT_HTMLAYOUT
            if (nav->live_edit_control[0]) {
                editing_control = browser_layout_find_form_node(nav->layout, nav->live_edit_control);
                nav->live_edit_control[0] = 0;
                const enum form_control_kind kind = form_control_kind(editing_control);
                if (kind == FORM_CONTROL_TEXT || kind == FORM_CONTROL_PASSWORD) {
                    password_entry = kind == FORM_CONTROL_PASSWORD;
                    form_entry = true;
                    memset(entry, 0, sizeof(entry));
                    key = 0;
                    panel = KEYBOARD;
                } else {
                    editing_control = NULL;
                }
            }
            if (nav->missing_required) {
                snprintf(page_hint, sizeof(page_hint), "Fill in the required fields.");
                page_hint_until = monotonic_ms() + 3000;
                nav->missing_required = false;
            }
#endif
            if (nav->requested)
                index_page(&scroll, nav->result, columns);
            if (media_image_pending && screen == SCREEN_BROWSER && nav->image.pixels) {
                panel = IMAGE_FULL;
                image_hint_until = monotonic_ms() + 2000;
                clear_image_frame = true;
                xsdk_log_write("media: image viewer opened");
            }
            media_image_pending = false;
            if (site_pending) {
                unsigned long long elapsed = site_started_ms ?
                    (unsigned long long)(monotonic_ms() - site_started_ms) : 0;
                unsigned decoded_imgs = 0u;
                unsigned css_cnt = 0u;
#ifdef XB360_LAYOUT
                if (nav->layout) {
                    decoded_imgs = browser_layout_decoded_images(nav->layout);
                    css_cnt = browser_layout_stylesheets(nav->layout);
                }
#endif
                transport_flush_timings();
                const unsigned long long keyboard_ms = atomic_load(&site_keyboard_ms);
                const unsigned long long parse_net = elapsed > keyboard_ms ? elapsed - keyboard_ms : 0;
                xsdk_log_write("site: metrics parse_ms=%llu layout_ms=%u dom_nodes=%u "
                               "images=%u css_rules=%u ram_peak=--MB fps_scroll=-- first_paint_ms=%llu "
                               "keyboard_ms=%llu parse_net_ms=%llu",
                               elapsed, nav->layout_ms, nav->dom_nodes,
                               decoded_imgs, css_cnt, elapsed, keyboard_ms, parse_net);
                unsigned cache_hits = 0, cache_misses = 0, cache_entries = 0;
                size_t cache_size = 0;
                transport_cache_report(&cache_hits, &cache_misses, &cache_entries, &cache_size);
                xsdk_log_write("site: resources images=%u/%u css=%u cache_hits=%u cache_misses=%u cache_entries=%u cache_bytes=%zu",
                               decoded_imgs, nav->prepass_images, css_cnt, cache_hits,
                               cache_misses, cache_entries, cache_size);
                if (!decoded_imgs && nav->prepass_images)
                    xsdk_log_write("site: images=0 hint=check-mime-lazy-srcset-cache");
                if (!nav->status || nav->status < 200 || nav->status >= 300)
                    xsdk_log_write("site: render failed reason=HTTP %ld", nav->status);
                else if (!nav->result[0])
                    xsdk_log_write("site: render failed reason=empty");
                site_pending = false;
            }
        }

        /* Two front buffers allow one pending flip. Wait before sampling the pad. */
        uint32_t address;
        if (!NT_SUCCESS(xsdk_present_begin(&address, 5000)))
            break;
        INPUT_STATE input = {0};
        XamInputGetState(0, 0, &input);
        uint16_t buttons = input.gamepad.buttons;
        uint16_t pressed = buttons & ~previous;
        previous = buttons;
        bool pad_direction = (pressed & (INPUT_GAMEPAD_DPAD_LEFT | INPUT_GAMEPAD_DPAD_RIGHT |
                                         INPUT_GAMEPAD_DPAD_UP | INPUT_GAMEPAD_DPAD_DOWN)) != 0;
        bool panel_focus = (panel == MENU || panel == LINKS) &&
                           (input.gamepad.thumb_ly < -8000 || input.gamepad.thumb_ly > 8000);
        if (pad_direction || panel_focus)
            pointer.visible = false;
        else {
            move_pointer(&pointer, &input.gamepad, width, height);
            if (pointer.visible)
                pointer_aimed = true;
        }
        if (screen == SCREEN_BROWSER && pointer.visible && panel != KEYBOARD &&
            (pressed & INPUT_GAMEPAD_RIGHT_THUMB))
            pressed |= INPUT_GAMEPAD_A;
        if ((buttons & (INPUT_GAMEPAD_LEFT_SHOULDER | INPUT_GAMEPAD_RIGHT_SHOULDER)) ==
            (INPUT_GAMEPAD_LEFT_SHOULDER | INPUT_GAMEPAD_RIGHT_SHOULDER) &&
            (pressed & INPUT_GAMEPAD_BACK)) {
            diagnostics = !diagnostics;
            pressed = 0;
        }

        /* A13/L2 signoff: разовый клик A из game:/click.txt — x,y в пикселях
         * экрана или "auto" (первая ссылка в раскладке). Идёт тем же путём,
         * что и геймпад: указатель → page_point_of_pointer → hit-test →
         * строка click: A href=… target=…. Файл нужен только приёмке. */
        if (!click_injected && screen == SCREEN_BROWSER && !working && panel == PAGE &&
            nav->image.pixels && nav->layout && monotonic_ms() >= click_poll_at) {
            click_poll_at = monotonic_ms() + 200;
            FILE *click_file = fopen("game:/click.txt", "rb");
            if (click_file) {
                char spec[64] = {0};
                int cx = -1, cy = -1;
                if (fgets(spec, sizeof(spec), click_file) &&
                    (sscanf(spec, "%d,%d", &cx, &cy) != 2 && sscanf(spec, "%d %d", &cx, &cy) != 2)) {
                    cx = -1;
                    cy = -1;
                }
                fclose(click_file);
                if (cx < 0 || cy < 0) {
                    char href[BROWSER_URL_BYTES], id[16];
                    for (unsigned sy = 0; sy < nav->image.height && cx < 0; sy += 8) {
                        for (unsigned sx = 0; sx < nav->image.width; sx += 8) {
                            if (browser_layout_click_target(nav->layout, sx, sy, href, sizeof(href),
                                                            id, sizeof(id))) {
                                cx = g_display.page_width ?
                                    (int)((uint64_t)sx * g_display.page_width / nav->image.width) : (int)sx;
                                cy = (int)g_display.page_offset_y + (g_display.page_height ?
                                    (int)((uint64_t)sy * g_display.page_height / nav->image.height) : (int)sy);
                                break;
                            }
                        }
                    }
                }
                if (cx >= 0 && cy >= 0 && cx < (int)width && cy < (int)height) {
                    pointer.x = cx;
                    pointer.y = cy;
                    pointer.visible = true;
                    pointer_aimed = true;
                    pressed |= INPUT_GAMEPAD_A;
                    click_injected = true;
                    xsdk_log_write("click: injected at=%d,%d", cx, cy);
                }
            }
        }

        int analog = analog_step(input.gamepad.thumb_ly, &screen_stick_latched);
        bool ui_frame = screen != SCREEN_BROWSER;
        if (screen == SCREEN_DEVICE) {
            if ((pressed & INPUT_GAMEPAD_DPAD_UP) || analog < 0)
                device_screen_move(-1);
            if ((pressed & INPUT_GAMEPAD_DPAD_DOWN) || analog > 0)
                device_screen_move(1);
            int index = device_screen_cursor();
            bool choose = (pressed & INPUT_GAMEPAD_A) != 0;
            if (!choose && (pressed & (INPUT_GAMEPAD_BACK | INPUT_GAMEPAD_B))) {
                index = storage_device_default_index();
                choose = true;
            }
            if (choose && storage_device_choose(index)) {
                home_activate();
                screen = SCREEN_HOME;
            }
            pressed = 0;
        } else if (screen == SCREEN_HOME) {
            if ((pressed & INPUT_GAMEPAD_DPAD_UP) || analog < 0)
                home_move(-1);
            if ((pressed & INPUT_GAMEPAD_DPAD_DOWN) || analog > 0)
                home_move(1);
            if (pressed & INPUT_GAMEPAD_A) {
                home_item_t selected = home_select();
                xsdk_log_write("home: selected=%d", (int)selected);
                media_image_pending = false;
                if (selected == HOME_MEDIA) {
                    media_screen_activate();
                    screen = SCREEN_MEDIA_BROWSER;
                } else if (selected == HOME_SEARCH) {
                    search_screen_activate();
                    screen = SCREEN_SEARCH;
                } else {
                    site_screen_activate();
                    screen = SCREEN_SITE;
                }
            }
        } else if (screen == SCREEN_MEDIA_BROWSER) {
            if ((pressed & INPUT_GAMEPAD_DPAD_UP) || analog < 0)
                media_screen_move(-1);
            if ((pressed & INPUT_GAMEPAD_DPAD_DOWN) || analog > 0)
                media_screen_move(1);
            if (pressed & INPUT_GAMEPAD_A) {
                int item = media_screen_select();
                if (media_screen_url(item, screen_url, sizeof(screen_url))) {
                    /* Test70: A работает всегда; если поток занят — submit-блок
                     * сам отменит текущую навигацию и поставит адрес в pending. */
                    media_screen_log(item);
                    media_image_pending = media_screen_is_image(item);
                    last_browser_origin = SCREEN_MEDIA_BROWSER;
                    screen = SCREEN_BROWSER;
                    screen_submit = true;
                }
            }
        } else if (screen == SCREEN_SEARCH) {
            if (search_screen_is_editing()) {
                pressed &= ~(INPUT_GAMEPAD_DPAD_LEFT | INPUT_GAMEPAD_DPAD_RIGHT |
                             INPUT_GAMEPAD_A | INPUT_GAMEPAD_B | INPUT_GAMEPAD_BACK | INPUT_GAMEPAD_START); pressed = 0;
            } else if (search_screen_keyboard_submit(screen_url, sizeof(screen_url))) {
                last_browser_origin = SCREEN_SEARCH;
                screen = SCREEN_BROWSER;
                screen_submit = true;
                pressed = 0;
            } else {
                if ((pressed & INPUT_GAMEPAD_DPAD_UP) || analog < 0)
                    search_screen_move(-1);
                if ((pressed & INPUT_GAMEPAD_DPAD_DOWN) || analog > 0)
                    search_screen_move(1);
                if (pressed & INPUT_GAMEPAD_A) {
                    bool search = search_screen_cursor() == 1;
                    xsdk_log_write("search: A on %s pressed", search ? "SEARCH" : "URL");
                    search_screen_open_keyboard(search);
                }
            }
        } else if (screen == SCREEN_SITE) {
            if ((pressed & INPUT_GAMEPAD_DPAD_UP) || analog < 0)
                site_screen_move(-1);
            if ((pressed & INPUT_GAMEPAD_DPAD_DOWN) || analog > 0)
                site_screen_move(1);
            if (pressed & INPUT_GAMEPAD_A) {
                int item = site_screen_select();
                if (site_screen_url(item, screen_url, sizeof(screen_url))) {
                    /* Test70: A работает всегда.  Тайминги навигации ставит
                     * submit-блок (Test70 #2), а не этот обработчик. */
                    xsdk_log_write("site: open %s", screen_url);
                    media_image_pending = false;
                    const char *picked = screen_url;
                    if (!strncmp(picked, "site:", 5) || !strncmp(picked, "text:", 5))
                        picked += 5;
                    const size_t site_length = strlen(picked);
                    if (site_length + sizeof("site:") <= sizeof(screen_url)) {
                        memmove(screen_url + 5, picked, site_length + 1);
                        memcpy(screen_url, "site:", 5);
                    }
                    last_browser_origin = SCREEN_SITE;
                    screen = SCREEN_BROWSER;
                    screen_submit = true;
                }
            }
        }

        bool back_exit = false;
        if (screen == SCREEN_HOME) {
            if (pressed & INPUT_GAMEPAD_BACK) {
                back_exit = true;
                pressed &= ~INPUT_GAMEPAD_BACK;
            }
        } else if (ui_frame) {
            if (pressed & (INPUT_GAMEPAD_BACK | INPUT_GAMEPAD_B)) {
                if (screen == SCREEN_SEARCH)
                    search_screen_close();
                if (screen == SCREEN_MEDIA_BROWSER)
                    xsdk_log_write("input: B in media browser -> home");
                media_image_pending = false;
                last_browser_origin = SCREEN_HOME;
                home_activate();
                screen = SCREEN_HOME;
                pressed &= ~(INPUT_GAMEPAD_BACK | INPUT_GAMEPAD_B);
            }
        } else {
            if (panel != KEYBOARD && (pressed & (INPUT_GAMEPAD_BACK | INPUT_GAMEPAD_B))) {
                if (working) {
                    atomic_store(&nav->cancel, true);
                    atomic_store(&layout_abort, true);
                    snprintf(page_hint, sizeof(page_hint), "Cancelling...  the page stays until it stops");
                    page_hint_until = monotonic_ms() + 2500;
                    xsdk_log_write("input: B cancels the running navigation");
                }
                bool was_image_viewer = panel == IMAGE_FULL;
                bool video_closed = false;
                if (was_image_viewer) {
                    /* Test50-fix1: B leaves fullscreen before anything else. */
                    panel = PAGE;
                    image_hint_until = 0;
                }
                browser_wav_stop();
#ifdef XB360_VIDEO
                if (nav->video) {
                    browser_video_close(nav->video);
                    nav->video = NULL;
                    nav->first_video_frame_logged = false;
                    video_closed = true;
                }
#endif
                bool back_to_media = was_image_viewer || media_url(nav->url);
                if (was_image_viewer) {
                    if (!working && !video_closed) {
                        pthread_mutex_lock(&image_mutex);
                        browser_image_release(&nav->image);
                        pthread_mutex_unlock(&image_mutex);
                        xsdk_log_write("input: B in image viewer");
                        xsdk_log_write("input: B in viewer -> media browser (not home)");
                    } else {
                        xsdk_log_write("input: B in image viewer while media active, image kept");
                    }
                } else if (back_to_media) {
                    xsdk_log_write("input: B in media page -> media browser");
                }
                media_image_pending = false;
                if (back_to_media) {
                    media_screen_resume();
                    screen = SCREEN_MEDIA_BROWSER;
                } else if (last_browser_origin == SCREEN_SEARCH) {
                    last_browser_origin = SCREEN_HOME;
                    search_screen_activate();
                    screen = SCREEN_SEARCH;
                    xsdk_log_write("input: B in browser -> search");
                } else if (last_browser_origin == SCREEN_SITE) {
                    last_browser_origin = SCREEN_HOME;
                    site_screen_activate();
                    screen = SCREEN_SITE;
                    xsdk_log_write("input: B in browser -> site");
                } else {
                    home_activate();
                    screen = SCREEN_HOME;
                }
                pressed = 0;
            }
        }
        if (back_exit)
            break;
        if (ui_frame)
            pressed = 0;

        /* Test49: Nuklear UI removed; page input is handled below. */
        bool ui_handled = false;
        size_t visible = height > PAGE_TOP + PAGE_FOOTER ?
                         (height - PAGE_TOP - PAGE_FOOTER) / (XSDK_TEXT_CELL_HEIGHT * scale) : 0;
        enum command action = COMMAND_COUNT;
        bool submit = false, edit = false;
        unsigned next_tab = active;
        if (screen_submit) {
            snprintf(nav->url, sizeof(nav->url), "%s", screen_url);
            submit = true;
            screen_submit = false;
        }
#ifdef XB360_VIDEO
        if (!ui_handled && !working && nav->video && (panel == PAGE || panel == IMAGE_FULL) &&
            (pressed & INPUT_GAMEPAD_START)) {
            browser_video_pause(nav->video);
            pressed &= ~INPUT_GAMEPAD_START;
        }
#endif
        if (ui_handled) {
            scroll.direction = 0;
        } else if (panel == IMAGE_FULL) {
            if (pressed & INPUT_GAMEPAD_Y || pointer_step(input.gamepad.thumb_rx) ||
                pointer_step(input.gamepad.thumb_ry))
                image_hint_until = monotonic_ms() + 2000;
            if (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_B | INPUT_GAMEPAD_BACK))
                panel = PAGE;
        } else if (!working && panel == KEYBOARD) {
            size_t length = strlen(entry);
#ifdef XB360_LAYOUT_HTMLAYOUT
            if (editing_control && (pressed & (INPUT_GAMEPAD_START | INPUT_GAMEPAD_BACK))) {
                if ((pressed & INPUT_GAMEPAD_START) && form_control_set_value(editing_control, entry)) {
                    const char *id = form_control_node_id(editing_control);
                    if (id && live_markup_set_form_value(nav->live, id, entry)) {
                        snprintf(nav->live_event, sizeof(nav->live_event), "%s", id);
                        nav->live_form_change = true;
                    }
                    xsdk_log_write("input: committed form field");
                    browser_layout_repaint_form(nav->layout, &nav->image);
                }
                memset(entry, 0, sizeof(entry));
                editing_control = NULL;
                password_entry = false;
                panel = PAGE;
            } else
#endif
            if (pressed & INPUT_GAMEPAD_BACK)
                panel = PAGE;
            else if ((pressed & INPUT_GAMEPAD_START) && length) {
                if (form_entry) {
                    const char *document = nav->effective_url[0] ? nav->effective_url : nav->url;
                    submit = !browser_form_url(document, nav->links.base_href, &nav->links.form,
                                               entry, nav->url, sizeof(nav->url));
                } else {
                    snprintf(nav->url, sizeof(nav->url), "%s", entry);
                    submit = true;
                }
                panel = PAGE;
            } else if ((pressed & INPUT_GAMEPAD_B) && length)
                entry[length - 1] = 0;
            else if (pressed & INPUT_GAMEPAD_X)
                entry[0] = 0;
            else if ((pressed & INPUT_GAMEPAD_A) && length + 1 < sizeof(entry)) {
                if (form_entry || keys[key] != ' ') {
                    entry[length] = keys[key];
                    entry[length + 1] = 0;
                }
            } else if ((pressed & INPUT_GAMEPAD_DPAD_RIGHT) && key + 1 < sizeof(keys) - 1)
                ++key;
            else if ((pressed & INPUT_GAMEPAD_DPAD_LEFT) && key)
                --key;
            else if ((pressed & INPUT_GAMEPAD_DPAD_UP) && key >= KEY_COLUMNS)
                key -= KEY_COLUMNS;
            else if ((pressed & INPUT_GAMEPAD_DPAD_DOWN) && key + KEY_COLUMNS < sizeof(keys) - 1)
                key += KEY_COLUMNS;
        } else if (!working && panel != PAGE) {
            if (pointer.visible && (pressed & INPUT_GAMEPAD_A)) {
                size_t rows = items_in_panel(height);
                size_t count = panel == MENU ? COMMAND_COUNT : nav->links.count;
                int y = pointer.y - (PAGE_TOP + 24);
                size_t row = y >= 0 ? (size_t)y / XSDK_TEXT_CELL_HEIGHT : rows;
                size_t clicked = panel_first(selection, rows) + row;
                if (pointer.x >= PAGE_MARGIN && pointer.x < (int)width - PAGE_MARGIN &&
                    row < rows && clicked < count)
                    selection = clicked;
            }
            if (pressed & (INPUT_GAMEPAD_B | INPUT_GAMEPAD_BACK | INPUT_GAMEPAD_Y)) {
                panel = PAGE;
                scroll.direction = 0;
            } else if (pressed & INPUT_GAMEPAD_A) {
                if (panel == MENU) {
                    action = (enum command)selection;
                    xsdk_log_write("Menu: %s (%s)", command_names[action], pointer.visible ? "pointer" : "pad");
                    panel = PAGE;
                } else if (nav->links.count) {
                    link_error = !open_page_link(nav, selection);
                    if (!link_error) {
                        panel = PAGE;
                        submit = true;
                    }
                }
            } else {
                size_t last = panel == MENU ? COMMAND_COUNT - 1 :
                              nav->links.count ? nav->links.count - 1 : 0;
                size_t next = move_selection(&scroll, selection, last, pressed, input.gamepad.thumb_ly);
                if (next != selection)
                    link_error = false;
                selection = next;
            }
        } else if (working && (pressed & INPUT_GAMEPAD_A)) {
            /* Test68: A во время загрузки страницы не молчит — говорим, что происходит. */
            snprintf(page_hint, sizeof(page_hint), "Loading...  B cancels");
            page_hint_until = monotonic_ms() + 2000;
            xsdk_log_write("input: A on page while loading");
        } else if (!working) {
#ifdef XB360_LAYOUT
            const bool chrome_visible = !nav->layout || !nav->image.pixels;
#else
            const bool chrome_visible = true;
#endif
            if (pressed & INPUT_GAMEPAD_A) {
                xsdk_log_write("input: A page pointer=%d aimed=%d at=%d,%d panel=%d",
                               pointer.visible ? 1 : 0, pointer_aimed ? 1 : 0,
                               pointer.x, pointer.y, (int)panel);
                if (!pointer.visible && (!pointer_aimed || chrome_visible)) {
                    snprintf(page_hint, sizeof(page_hint),
                             "No link here. Right stick aims, Start opens links.");
                    page_hint_until = monotonic_ms() + 2500;
                    xsdk_log_write("click: A has no target (aimed=%d) links=%u",
                                   pointer_aimed ? 1 : 0, nav->links.count);
                } else if (chrome_visible && ui.address_visible && pointer.x >= PAGE_MARGIN && pointer.y >= 110 && pointer.y < 146) {
                    unsigned offset = (unsigned)(pointer.x - PAGE_MARGIN);
                    if (pointer.x >= (int)width - PAGE_MARGIN - 44) {
                        /* Test49: About menu removed; button is a no-op. */
                    } else {
                        toolbar = offset < 240 ? (enum command)(PREVIOUS + offset / 60) : ADDRESS;
                        action = toolbar;
                    }
                } else if (chrome_visible && pointer.x >= PAGE_MARGIN && pointer.y >= 66 && pointer.y < 97) {
                    unsigned offset = (unsigned)(pointer.x - PAGE_MARGIN);
                    unsigned clicked = offset / 110;
                    if (clicked < TAB_LIMIT && tabs[clicked].open)
                        next_tab = clicked;
                    else if (offset >= TAB_LIMIT * 110 && offset < TAB_LIMIT * 110 + 48)
                        action = NEW_TAB;
                } else if (nav->image.pixels) {
                    unsigned page_x = 0, page_y = 0;
                    if (page_point_of_pointer(&pointer, &nav->image, &page_x, &page_y)) {
#ifdef XB360_LAYOUT
                        if (nav->layout) {
                            unsigned x = page_x, y = page_y;
                            char href[BROWSER_URL_BYTES], target[BROWSER_URL_BYTES];
                            char id[16] = {0};
#ifdef XB360_LAYOUT_HTMLAYOUT
                            lxb_dom_node_t *control = browser_layout_form_node(nav->layout, x, y);
                            enum form_control_kind kind = form_control_kind(control);
                            const char *control_id = form_control_node_id(control);
                            if (form_control_disabled(control)) {
                                xsdk_log_write("input: disabled form control ignored");
                            } else if (kind == FORM_CONTROL_SUBMIT && nav->live && control_id) {
                                snprintf(nav->live_submitter, sizeof(nav->live_submitter), "%s", control_id);
                                submit = true;
                            } else if (kind != FORM_CONTROL_NONE && kind != FORM_CONTROL_SUBMIT && nav->live && control_id) {
                                snprintf(nav->live_control_click, sizeof(nav->live_control_click), "%s", control_id);
                                submit = true;
                            } else if (kind == FORM_CONTROL_SUBMIT &&
                                       form_required_missing(form_submitter_owner(control), control)) {
                                snprintf(page_hint, sizeof(page_hint), "Fill in the required fields.");
                                page_hint_until = monotonic_ms() + 3000;
                                xsdk_log_write("input: required form control is empty");
                            } else if (kind == FORM_CONTROL_SUBMIT) {
                                struct form_submission form;
                                const char *prefix = nav->live ? "site:js:" : "site:";
                                if (form_submission_from_button(control, nav->effective_url,
                                                               nav->links.base_href, &form) &&
                                    strlen(prefix) + strlen(form.url) < sizeof(nav->url)) {
                                    nav->pending_form = form;
                                    log_form_submit(form.post, form.url, false);
                                    snprintf(nav->url, sizeof(nav->url), "%s%s", prefix, form.url);
                                    xsdk_log_write("input: submitting form method=%s", form.post ? "POST" : "GET");
                                    submit = true;
                                } else {
                                    form_submission_free(&form);
                                    snprintf(page_hint, sizeof(page_hint), "Form unavailable or URL too long.");
                                    page_hint_until = monotonic_ms() + 2500;
                                }
                            } else if (kind == FORM_CONTROL_CHECKBOX || kind == FORM_CONTROL_RADIO ||
                                       kind == FORM_CONTROL_SELECT || kind == FORM_CONTROL_OPTION) {
                                if (form_control_activate(control)) {
                                    xsdk_log_write("input: activated form control kind=%d", kind);
                                    browser_layout_repaint_form(nav->layout, &nav->image);
                                    if (kind == FORM_CONTROL_SELECT) {
                                        snprintf(page_hint, sizeof(page_hint), "A selects the next option");
                                        page_hint_until = monotonic_ms() + 1800;
                                    }
                                }
                            } else if (browser_layout_hit_search_field(nav->layout, x, y, nav->links.form.name,
                                                               nav->links.form.action)) {
                                xsdk_log_write("input: A opens keyboard for page search field");
                                action = SEARCH_PAGE;
                            } else if (kind == FORM_CONTROL_TEXT || kind == FORM_CONTROL_PASSWORD) {
                                editing_control = control;
                                password_entry = kind == FORM_CONTROL_PASSWORD;
                                form_entry = true;
                                memset(entry, 0, sizeof(entry));
                                key = 0;
                                panel = KEYBOARD;
                            } else
#endif
                            if (browser_layout_click_target(nav->layout, x, y, href, sizeof(href), id, sizeof(id))) {
                                bool media_demo = !strcmp(nav->url, "about:layout") || !strcmp(nav->url, "about:test36") ||
                                                  !strcmp(nav->url, "about:test37");
                                if ((media_demo && (!strcmp(href, "about:video") || !strcmp(href, "about:video-hd") ||
                                                    !strcmp(href, "about:test34"))) ||
                                    ((!strcmp(nav->url, "about:test38") || !strcmp(nav->url, "about:test39") ||
                                      !strcmp(nav->url, "about:test40")) &&
                                     !strcmp(href, "about:test37"))) {
                                    snprintf(nav->url, sizeof(nav->url), "%s", href);
                                    submit = true;
                                } else {
                                    const char *prefix = nav->live ? "site:js:" :
                                        !strncmp(nav->url, "site:", 5) ? "site:" : "";
                                    const char *base = nav->effective_url[0] ? nav->effective_url : NULL;
                                    if (!resolve_page_link(base, href, target, sizeof(target) - strlen(prefix))) {
                                        /* L2 signoff: успешный клик A по ссылке должен быть виден
                                         * в журнале так же, как промах. Строка только дополняет
                                         * лог, на навигацию не влияет. */
                                        xsdk_log_write("click: A href=%.96s target=%.96s%s%.32s",
                                                       href, target, prefix, id);
                                        if (nav->live && id[0]) {
                                            snprintf(nav->live_event, sizeof(nav->live_event), "%s", id);
                                            nav->live_follow_link = true;
                                        } else {
                                            snprintf(nav->url, sizeof(nav->url), "%s%s", prefix, target);
                                        }
                                        submit = true;
                                    }
                                }
                            } else if (nav->live && id[0]) {
                                snprintf(nav->live_event, sizeof(nav->live_event), "%s", id);
                                submit = true;
                            } else {
                                snprintf(page_hint, sizeof(page_hint),
                                         "No link here. Start opens the link list.");
                                page_hint_until = monotonic_ms() + 2500;
                                xsdk_log_write("click: A missed at %u,%u canvas=%ux%u scroll=%d links=%u",
                                               x, y, nav->image.width, nav->image.height,
                                               browser_layout_scroll_position(nav->layout), nav->links.count);
                            }
                        } else
#endif
                        {
                            panel = IMAGE_FULL;
                            image_hint_until = monotonic_ms() + 2000;
                            clear_image_frame = true;
                        }
                    }
                } else {
                    size_t link = page_link_under_cursor(nav->result, &nav->links, &scroll,
                                                         visible, columns, scale, pointer.x, pointer.y);
                    if (link < nav->links.count) {
                        link_error = !open_page_link(nav, link);
                        submit = !link_error;
                        if (link_error)
                            action = OPEN_LINKS;
                    } else {
                        snprintf(page_hint, sizeof(page_hint),
                                 "No link at the cursor. Start opens the link list.");
                        page_hint_until = monotonic_ms() + 2500;
                    }
                }
            } else if (pressed & INPUT_GAMEPAD_Y) {
                /* Test63: Y действительно открывает меню, как написано внизу
                 * экрана ("Y Menu"); раньше кнопка молчала. */
                panel = MENU;
                selection = 0;
                scroll.direction = 0;
                link_error = false;
                xsdk_log_write("input: Y opens the browser menu");
            } else if (pressed & INPUT_GAMEPAD_B)
                action = PREVIOUS;
            else if (pressed & INPUT_GAMEPAD_X)
                action = RELOAD;
            else if (pressed & INPUT_GAMEPAD_START)
                action = OPEN_LINKS;
            else if (chrome_visible && ui.address_visible && (pressed & INPUT_GAMEPAD_DPAD_LEFT) && toolbar != PREVIOUS)
                toolbar = toolbar == ADDRESS ? HOME : (enum command)(toolbar - 1);
            else if (chrome_visible && ui.address_visible && (pressed & INPUT_GAMEPAD_DPAD_RIGHT) && toolbar != ADDRESS)
                toolbar = toolbar == HOME ? ADDRESS : (enum command)(toolbar + 1);
            else if (pressed & (INPUT_GAMEPAD_LEFT_SHOULDER | INPUT_GAMEPAD_RIGHT_SHOULDER)) {
                unsigned step = pressed & INPUT_GAMEPAD_LEFT_SHOULDER ? TAB_LIMIT - 1 : 1;
                do {
                    next_tab = (next_tab + step) % TAB_LIMIT;
                } while (!tabs[next_tab].open);
            }
        }

        switch (action) {
        case ADDRESS:
        case SEARCH_PAGE:
            if (action == SEARCH_PAGE && !nav->links.form.name[0]) {
                panel = MENU;
                selection = SEARCH_PAGE;
                break;
            }
            form_entry = action == SEARCH_PAGE;
            if (network && system_keyboard) {
                edit = true;
                submit = true;
            } else if (network) {
                snprintf(entry, sizeof(entry), "%s", form_entry ? "" : nav->url);
                key = 0;
                panel = KEYBOARD;
            }
            break;
        case PREVIOUS:
        case FORWARD:
            if (network && ((action == PREVIOUS && tab->history.current) ||
                (action == FORWARD && tab->history.current + 1 < tab->history.count))) {
                size_t index = action == PREVIOUS ? tab->history.current - 1 : tab->history.current + 1;
                snprintf(nav->url, sizeof(nav->url), "%s", tab->history.urls[index]);
                submit = true;
            }
            break;
        case RELOAD: submit = network; break;
        case HOME:
            media_image_pending = false;
            browser_wav_stop();
#ifdef XB360_VIDEO
            browser_video_close(nav->video);
            nav->video = NULL;
            nav->first_video_frame_logged = false;
#endif
            home_activate();
            screen = SCREEN_HOME;
            break;
        case OPEN_LINKS:
            panel = LINKS;
            selection = 0;
            scroll.direction = 0;
            link_error = false;
            break;
        case NEW_TAB:
            for (unsigned i = 0; i < TAB_LIMIT; ++i) {
                if (!tabs[i].open) {
                    tabs[i].open = true;
                    snprintf(tabs[i].nav.url, sizeof(tabs[i].nav.url), "%s", home);
                    snprintf(tabs[i].nav.result, sizeof(tabs[i].nav.result), "New tab. Back returns home.");
                    next_tab = i;
                    submit = network;
                    break;
                }
            }
            break;
        case CLOSE_TAB:
            for (unsigned i = 0; i < TAB_LIMIT; ++i) {
                if (i != active && tabs[i].open) {
                    tab->open = false;
#ifdef XB360_VIDEO
                    browser_video_close(nav->video);
                    nav->video = NULL;
#endif
#ifdef XB360_LAYOUT
                    browser_layout_close(nav->layout);
                    nav->layout = NULL;
                    live_markup_close(nav->live);
                    nav->live = NULL;
#endif
                    browser_image_release(&nav->image);
                    tab->top = 0;
                    tab->history.count = 0;
                    tab->history.current = 0;
                    nav->status = 0;
                    nav->links.count = 0;
                    nav->links.span_count = 0;
                    nav->links.form.name[0] = 0;
                    nav->effective_url[0] = 0;
                    next_tab = i;
                    break;
                }
            }
            break;
        case ZOOM:
            scale = scale == 1 ? 2 : 1;
            columns = text_width / (XSDK_TEXT_CELL_WIDTH * scale);
            if (!columns)
                columns = 1;
            if (columns > 128)
                columns = 128;
            for (unsigned i = 0; i < TAB_LIMIT; ++i)
                tabs[i].top = 0;
            index_page(&scroll, nav->result, columns);
            break;
        case DIAGNOSTICS: diagnostics = !diagnostics; break;
        case DISPLAY_MODE: {
            /* Все варианты вывода: auto → 16:9 → 4:3 → 16:10 → 5:4.
             * Размер фронт-буфера меняется только при открытии дисплея, поэтому
             * пишем выбор в файл настройки и предупреждаем про перезапуск. */
            const unsigned next = (browser_display_get_choice() + 1) % DISPLAY_ASPECT_COUNT;
            browser_display_set_choice(next);
            browser_display_probe(&g_display);
            browser_display_apply_surface(&g_display, width, height);
            FILE *setting = fopen("game:/display.txt", "wb");
            if (setting) {
                fprintf(setting, "%s\n", browser_display_choice_name(next));
                fclose(setting);
            }
            char line[192];
            browser_display_describe(&g_display, line, sizeof(line));
            xsdk_log_write("display: choice=%s %s", browser_display_choice_name(next), line);
            snprintf(nav->result, sizeof(nav->result), "Screen mode: %s — %s. Перезапуск применит буфер.",
                     browser_display_choice_name(next), g_display.name);
            panel = PAGE;
            break;
        }
        case PAGE_ZOOM: {
            /* 1 CSS px = 1 px поверхности на телевизоре нечитаем: 16 px ≈ 2 мм.
             * Перебор масштаба, применяемого ко ВСЕМ последующим загрузкам. */
            static const unsigned steps[] = {100u, 125u, 150u, 200u, 250u};
            unsigned next = 100u;
            const unsigned current = browser_layout_zoom_percent();
            for (size_t i = 0; i < sizeof(steps) / sizeof(*steps); ++i)
                if (steps[i] > current) { next = steps[i]; break; }
            browser_layout_set_zoom_percent(next);
            FILE *zoom_file = fopen("game:/zoom.txt", "wb");
            if (zoom_file) {
                fprintf(zoom_file, "%u\n", next);
                fclose(zoom_file);
            }
            snprintf(nav->result, sizeof(nav->result), "Масштаб страницы %u%% — нажми X для перезагрузки.",
                     next);
            panel = PAGE;
            break;
        }
        case IMAGES_TOGGLE:
            g_images_enabled = !g_images_enabled;
            FILE *images_setting = fopen("game:/images.txt", "wb");
            if (images_setting) {
                fprintf(images_setting, "%s\n", g_images_enabled ? "on" : "off");
                fclose(images_setting);
            }
            snprintf(nav->result, sizeof(nav->result),
                     "Картинки %s. Перезагрузи страницу (X), чтобы применить.",
                     g_images_enabled ? "включены" : "выключены");
            panel = PAGE;
            xsdk_log_write("images: %s", g_images_enabled ? "on" : "off");
            break;
        case COMMAND_COUNT: break;
        }

        if (next_tab != active) {
#ifdef XB360_VIDEO
            browser_video_suspend(nav->video);
#endif
            if (tab->open)
                tab->top = scroll.top;
            active = next_tab;
            tab = &tabs[active];
            nav = &tab->nav;
            index_page(&scroll, nav->result, columns);
            scroll.top = tab->top;
            pressed = 0;
        }
        if (submit) {
            /* Test71: воркер навигации один на все вкладки, поэтому занятие
             * считается по всем tab->nav.alive.  Второй поток поверх живого
             * портит nav->layout/nav->image, а «pending» превращался в загрузку,
             * которую нельзя ни отменить, ни увидеть.  Только отмена. */
            bool worker_busy = atomic_load(&nav->alive);
            for (unsigned i = 0; i < TAB_LIMIT && !worker_busy; ++i)
                worker_busy = atomic_load(&tabs[i].nav.alive);
            if (worker_busy) {
                atomic_store(&nav->cancel, true);
                atomic_store(&layout_abort, true);
                submit = false;
                screen_submit = false;
#ifdef XB360_LAYOUT_HTMLAYOUT
                form_submission_free(&nav->pending_form);
                nav->live_submitter[0] = 0;
#endif
                /* Test71: возврат на тот экран, откуда пользователь и нажал A —
                 * иначе он оказывается на экране браузера, где второе нажатие A
                 * уже ни к чему не приводит. */
                if (last_browser_origin != SCREEN_HOME && last_browser_origin != SCREEN_BROWSER)
                    screen = last_browser_origin;
                snprintf(page_hint, sizeof(page_hint), "Stopping the current load...  press A again");
                page_hint_until = monotonic_ms() + 2500;
                xsdk_log_write("input: navigation refused, worker still busy screen=%d", (int)screen);
            }
        }
        if (submit) {
            nav->edit = edit;
            nav->form_edit = edit && action == SEARCH_PAGE;
            pending = action;
            atomic_store_explicit(&nav->downloaded, 0, memory_order_relaxed);
            atomic_store(&nav->cancel, false);
            atomic_store(&layout_abort, false);
            atomic_store(&nav->done, false);
            /* Test70 #2: отсчёт метрики ставится на СТАРТЕ каждой навигации, а не
             * в обработчике экрана: раньше site_started_ms переживал отмену и
             * следующие переходы, и metrics давал parse_ms=101778. */
            site_pending = false;
            site_started_ms = 0;
            atomic_store(&site_keyboard_ms, 0);
            working = start_navigation(&worker, nav);
            if (working && !strncmp(nav->url, "site:", 5)) {
                site_pending = true;
                site_started_ms = monotonic_ms();
                xsdk_log_write("site: navigation started t=%llu",
                               (unsigned long long)site_started_ms);
            }
            if (working && action == PREVIOUS)
                --tab->history.current;
            if (working && action == FORWARD)
                ++tab->history.current;
            if (!working) {
                media_image_pending = false;
#ifdef XB360_LAYOUT_HTMLAYOUT
                form_submission_free(&nav->pending_form);
                nav->live_submitter[0] = 0;
                nav->live_control_click[0] = 0;
#endif
#ifdef XB360_LAYOUT
                nav->live_event[0] = 0;
                nav->live_follow_link = false;
                nav->live_form_change = false;
#endif
                snprintf(nav->result, sizeof(nav->result), "Could not start navigation.");
                nav->links.count = 0;
                nav->links.span_count = 0;
                nav->status = 0;
                index_page(&scroll, nav->result, columns);
                if (site_pending) {
                    xsdk_log_write("site: render failed reason=start_navigation");
                    site_pending = false;
                }
            }
        }

        if (!ui_handled && !working && panel == PAGE && !submit && screen == SCREEN_BROWSER) {
            int step = stick_scroll(&scroll, input.gamepad.thumb_ly);
            if (pressed & INPUT_GAMEPAD_DPAD_UP)
                step = -1;
            else if (pressed & INPUT_GAMEPAD_DPAD_DOWN)
                step = 1;
            if (step > 0)
                ui.address_visible = false;
            bool fast_scroll = input.gamepad.right_trigger >= 128;
#ifdef XB360_LAYOUT
            if (nav->layout) {
                if (step)
                    browser_layout_scroll(nav->layout, step * (fast_scroll ? 320 : 80), &nav->image);
            } else
#endif
            if (step) {
                size_t max_top = scroll.rows > visible ? scroll.rows - visible : 0;
                size_t rows = fast_scroll ? (visible ? visible : 1) : 1;
                if (step < 0)
                    scroll.top = scroll.top > rows ? scroll.top - rows : 0;
                else
                    scroll.top = scroll.top + rows < max_top ? scroll.top + rows : max_top;
            }
        }
#ifdef XB360_LAYOUT
        if (!working && !submit && !ui_handled && (!pressed || nav->live_form_change) &&
            panel == PAGE && screen == SCREEN_BROWSER && nav->live) {
            const uint64_t now = monotonic_ms();
            if (nav->live_form_change || now >= next_timer_poll) {
                next_timer_poll = now + 16;
                if (nav->live_form_change || live_markup_timer_due(nav->live)) {
                    nav->live_timer = !nav->live_form_change;
                    atomic_store(&nav->cancel, false);
                    atomic_store(&layout_abort, false);
                    atomic_store(&nav->done, false);
                    pending = COMMAND_COUNT;
                    working = start_navigation(&worker, nav);
                    if (!working)
                        nav->live_timer = false;
                }
            }
        }
#endif


#ifdef XB360_VIDEO
        if (!working && screen == SCREEN_BROWSER) {
            if (panel == PAGE || panel == IMAGE_FULL)
                browser_video_tick(nav->video, &nav->image, monotonic_ms());
            else
                browser_video_suspend(nav->video);
        }
#endif
#ifdef XB360_VIDEO
        struct browser_video *present_video = working ? NULL : nav->video;
        browser_video_check_flip(present_video);
        uint64_t render_start = present_video ? render_time_us() : 0;
        bool video_drawn = false;
#endif
        xsdk_gpu_set_target(width, height);
        if (panel == IMAGE_FULL && (screen != SCREEN_BROWSER || working)) {
            xsdk_log_write("warn: panel=IMAGE_FULL but screen=%d working=%d, resetting panel",
                           (int)screen, working ? 1 : 0);
            panel = PAGE;
        }
        if (panel == IMAGE_FULL) {
#ifdef XB360_VIDEO
            bool entering_fullscreen = clear_image_frame;
#endif
            if (clear_image_frame) {
#ifdef XB360_VIDEO_GPU_YUV
                if (!present_video) {
#endif
                xsdk_gpu_set_resolve_clears(true, true);
                xsdk_gpu_resolve(address, width, height, 0xFF101722);
                xsdk_gpu_set_target(width, height);
#ifdef XB360_VIDEO_GPU_YUV
                }
#endif
                clear_image_frame = false;
            }
            struct media_rect rect = media_fit(nav->image.width, nav->image.height, width, height,
                                              media_aspect, 0, 0, 0, true);

        if (g_display.edge_inset && rect.width > 2 * g_display.edge_inset &&
            rect.height > 2 * g_display.edge_inset) {
            rect.x += (int)g_display.edge_inset;
            rect.y += (int)g_display.edge_inset;
            rect.width -= 2 * g_display.edge_inset;
            rect.height -= 2 * g_display.edge_inset;
        }
            pthread_mutex_lock(&image_mutex);
#ifdef XB360_VIDEO_GPU_YUV
            bool drawn = present_video ? draw_video_yuv(&nav->image, width, height, rect) :
                                         browser_image_draw_rect(&nav->image, width, height, rect);
#else
            bool drawn = browser_image_draw_rect(&nav->image, width, height, rect);
#endif
            pthread_mutex_unlock(&image_mutex);
#ifdef XB360_VIDEO
            video_drawn = present_video && drawn;
            if (video_drawn && entering_fullscreen)
                xsdk_log_write("render: mode=fullscreen resolution=%ux%u vsync=on video_rect=%u,%u,%u,%u",
                               width, height, rect.x, rect.y, rect.width, rect.height);
#endif
            if (monotonic_ms() < image_hint_until) {
                const int32_t x = PAGE_MARGIN + (int32_t)width / 32;
                const int32_t y = (int32_t)height - 44 - (int32_t)height / 24;
                xsdk_text_draw(x + 1, y + 1, 2, 0xFF000000, "B  Back");
                xsdk_text_draw(x, y, 2, 0xFFFFFFFF, "B  Back");
            }
            xsdk_gpu_resolve(address, width, height, 0xFF101722);
#ifdef XB360_VIDEO
#ifdef XB360_VIDEO_GPU_YUV
            uint64_t present_start = video_drawn ? render_time_us() : 0;
#endif
            if (video_drawn)
                browser_video_queue_flip(present_video, &nav->image, (unsigned)(render_time_us() - render_start));
#endif
            xsdk_present_end();
#ifdef XB360_VIDEO_GPU_YUV
            if (present_start)
                record_video_present(present_start);
#endif
            continue;
        }
        update_performance_hud(&hud);
#ifdef XB360_LAYOUT
        /* Страница — ПЕРВОЙ и на ВЕСЬ экран (1280x720 / 1280x960 / 1280x1024 — что
         * показала приставка), интерфейс сверху с контрастным гало. */
        bool page_first = false;
        if (screen == SCREEN_BROWSER && panel == PAGE && !working && nav->image.pixels) {
            const unsigned inset = g_display.edge_inset;
            unsigned page_w = g_display.page_width ? g_display.page_width : width;
            unsigned page_h = g_display.page_height ? g_display.page_height : height;
            if (inset && page_w > 2 * inset && page_h > 2 * inset) {
                page_w -= 2 * inset;
                page_h -= 2 * inset;
            }
            struct media_rect rect = {inset, (g_display.page_offset_y ? g_display.page_offset_y : 0) + inset,
                                      page_w, page_h};
            pthread_mutex_lock(&image_mutex);
            if (nav->layout
#ifdef XB360_VIDEO
                && !present_video
#endif
            )
                page_first = gfx_page_dirty(&nav->image, rect);
#ifdef XB360_LAYOUT_HTMLAYOUT
            const struct browser_image *base, *overlay;
            if (!page_first && nav->layout && browser_layout_composite_layers(nav->layout, &base, &overlay))
                page_first = browser_image_composite(base, overlay, width, height, rect);
#endif
            if (!page_first) {
#ifdef XB360_VIDEO_GPU_YUV
                page_first = present_video ? draw_video_yuv(&nav->image, width, height, rect)
                                           : browser_image_draw_rect(&nav->image, width, height, rect);
#else
                page_first = browser_image_draw_rect(&nav->image, width, height, rect);
#endif
            }
            pthread_mutex_unlock(&image_mutex);
#ifdef XB360_VIDEO
            if (page_first && present_video) {
                video_drawn = true;
                log_video_frame(nav);
            }
#endif
            if (page_first && !shot_done && shot_requested())
                save_canvas_bmp(&nav->image);
            (void)page_first;
        }
#else
        bool page_first = false;
#endif
#ifdef XB360_LAYOUT
        if (page_first && nav->layout) {
            draw_pointer(&pointer, width, height);
            gfx_present(address);
            continue;
        }
#endif
        if (screen == SCREEN_BROWSER)
            hud_text(PAGE_MARGIN, UI_Y(26), 2, 0xFFE9EEF5, "TrickWeb360");
        if (diagnostics) {
            uint32_t hud_width, hud_height;
            xsdk_text_measure(hud.label, 1, &hud_width, &hud_height);
            int32_t x = width > hud_width + PAGE_MARGIN ? (int32_t)(width - hud_width - PAGE_MARGIN) : 0;
            hud_text(x, x >= PAGE_MARGIN + UI_X(200) ? UI_Y(36) : UI_Y(52), 1, 0xFFCCD9EA, hud.label);
        }
        if (screen != SCREEN_BROWSER) {
            if (screen == SCREEN_DEVICE)
                device_screen_draw(width, height);
            else if (screen == SCREEN_HOME)
                home_draw(width, height);
            else if (screen == SCREEN_MEDIA_BROWSER)
                media_screen_draw(width, height);
            else if (screen == SCREEN_SEARCH)
                search_screen_draw(width, height);
            else if (screen == SCREEN_SITE)
                site_screen_draw(width, height);
            /* Test68: видно, почему страница ещё не открылась. */
            if (working) {
                char status[BROWSER_URL_BYTES + 64];
                snprintf(status, sizeof(status), "Loading: %s  (B cancels)", nav->url);
                hud_text(PAGE_MARGIN, (int32_t)height - PAGE_FOOTER - 6, 1, 0xFFFFDE77, status);
            }
            xsdk_gpu_resolve(address, width, height, 0xFF101722);
            xsdk_present_end();
            continue;
        }
        for (unsigned i = 0; i < TAB_LIMIT; ++i) {
            if (tabs[i].open) {
                char label[32];
                const char *tab_url = tabs[i].nav.url;
                if (working && i == active)
                    tab_url = "";
                const char *scheme = strstr(tab_url, "://");
                const char *host = scheme ? scheme + 3 : "New tab";
                if (!strncmp(host, "www.", 4))
                    host += 4;
                size_t host_length = strcspn(host, "/?#");
                snprintf(label, sizeof(label), i == active ? "[%.*s]" : " %.*s",
                         host_length > 10 ? 10 : (int)host_length, host);
                hud_text(PAGE_MARGIN + (int32_t)i * UI_X(110), UI_Y(75), 1,
                         i == active ? 0xFF66E3C4 : 0xFF9CAFC6, label);
            }
        }
        hud_text(PAGE_MARGIN + TAB_LIMIT * UI_X(110), UI_Y(75), 1, 0xFF66E3C4, "+ Tab");
        rule(width, UI_Y(91));

        if (ui.address_visible || panel == KEYBOARD) {
            static const char *const nav_labels[] = {"Back", "Next", "Reload", "Home"};
            for (enum command item = PREVIOUS; item <= HOME; ++item) {
                bool focused = panel == PAGE && item == toolbar;
                hud_text(PAGE_MARGIN + (int32_t)(item - PREVIOUS) * UI_X(60), UI_Y(120), 1,
                         focused ? 0xFF66E3C4 : 0xFF9CAFC6, nav_labels[item - PREVIOUS]);
            }
            hud_text(PAGE_MARGIN + UI_X(240), UI_Y(120), 1, toolbar == ADDRESS ? 0xFF66E3C4 : 0xFF9CAFC6, ">");
            hud_text((int32_t)width - PAGE_MARGIN - UI_X(38), UI_Y(120), 1, 0xFF9CAFC6, "Menu");
            if (!working) {
                const char *url = panel == KEYBOARD ? entry : nav->url;
#ifdef XB360_LAYOUT_HTMLAYOUT
                char masked[sizeof(entry)];
                if (panel == KEYBOARD && password_entry) {
                    const size_t length = strlen(entry);
                    memset(masked, '*', length);
                    masked[length] = 0;
                    url = masked;
                }
#endif
                char address_label[129];
                int limit = ((int)width - 2 * PAGE_MARGIN - UI_X(305)) / XSDK_TEXT_CELL_WIDTH;
                if (limit > 128)
                    limit = 128;
                if (limit > 0) {
                    size_t length = strlen(url);
                    if (panel == KEYBOARD && length > (size_t)limit)
                        url += length - (size_t)limit;
                    snprintf(address_label, sizeof(address_label), "%.*s", limit, url);
                    hud_text(PAGE_MARGIN + UI_X(255), UI_Y(120), 1, 0xFFE9EEF5, address_label);
                }
            }
            rule(width, UI_Y(151));

        }

        if (working) {
            char loading[80];
            size_t bytes = atomic_load_explicit(&nav->downloaded, memory_order_relaxed);
            if (bytes >= 1024)
                snprintf(loading, sizeof(loading), "Loading... %lu KiB  (B cancels)",
                         (unsigned long)(bytes / 1024));
            else
                snprintf(loading, sizeof(loading), "%s", edit ? "Waiting for keyboard..." :
                         "Loading page...  (B cancels)");
            hud_text(PAGE_MARGIN, PAGE_TOP, 1, 0xFF66E3C4, loading);
        } else if (panel == KEYBOARD)
            draw_keyboard(key, form_entry);
        else if (panel == PAGE) {
            if (nav->image.pixels) {
                if (!is_google_home(nav->url)) {
                    const char *label = !strncmp(nav->url, google_search, sizeof(google_search) - 1) ?
                        "Y Search again   Start Links" : nav->result;
                    hud_text(PAGE_MARGIN, PAGE_TOP, 1, 0xFFE9EEF5, label);
                }
                if (!page_first) {
                    /* только если страница ещё не легла полноэкранным кадром выше */
                    pthread_mutex_lock(&image_mutex);
#ifdef XB360_VIDEO_GPU_YUV
                    bool drawn = present_video ? draw_video_yuv(&nav->image, width, height,
                        media_fit(nav->image.width, nav->image.height, width, height, media_aspect,
                                  PAGE_MARGIN, PAGE_TOP + 24, PAGE_FOOTER, false)) :
#else
                    bool drawn =
#endif
                        browser_image_draw(&nav->image, width, height, media_aspect,
                                                    PAGE_MARGIN, PAGE_TOP + 24, PAGE_FOOTER, false);
                    pthread_mutex_unlock(&image_mutex);
                    if (!drawn)
                        hud_text(PAGE_MARGIN, PAGE_TOP + 24, 1, 0xFFE9EEF5, "Image preview unavailable.");
#ifdef XB360_VIDEO
                    else {
                        video_drawn = present_video != NULL;
                        log_video_frame(nav);
                    }
#endif
                }
            } else {
                draw_page(nav->result, width, visible, columns, scale, &scroll, &nav->links);
            }
        } else {
            const char *title = panel == MENU ? "BROWSER MENU" : link_error ? "LINK CANNOT BE OPENED" :
                                nav->links.count ? "PAGE LINKS" : "NO PAGE LINKS";
            xsdk_text_draw(PAGE_MARGIN, PAGE_TOP, 1, 0xFF66E3C4, title);
            size_t rows = items_in_panel(height);
            size_t first = panel_first(selection, rows);
            size_t count = panel == MENU ? COMMAND_COUNT : nav->links.count;
            int label_width = (int)(text_width / XSDK_TEXT_CELL_WIDTH);
            if (label_width > 125)
                label_width = 125;
            for (size_t i = first; i < count && i - first < rows; ++i) {
                char label[129];
                snprintf(label, sizeof(label), "%s %.*s", i == selection ? ">" : " ",
                         label_width, panel == MENU ?
                            (i == SEARCH_PAGE && !nav->links.form.name[0] ? "Search page (unavailable)" :
                             command_names[i]) : nav->links.href[i]);
                xsdk_text_draw(PAGE_MARGIN, PAGE_TOP + 24 + (int32_t)(i - first) * XSDK_TEXT_CELL_HEIGHT,
                               1, i == selection ? 0xFF66E3C4 : 0xFFE9EEF5, label);
            }
        }

        rule(width, (int32_t)height - PAGE_FOOTER + 1);
        const char *controls = panel == KEYBOARD ? "A Add   B Erase   X Clear   Start Go   Back Cancel" :
                               panel != PAGE ? "A Select   B Close" :
                               "Y Menu   LB/RB Tabs   B Back   X Reload   Start Links";
        hud_text(PAGE_MARGIN, (int32_t)height - UI_Y(35), 1, 0xFFCCD9EA, controls);
        if (!working && nav->status && width >= 700) {
            char status[24];
            snprintf(status, sizeof(status), "HTTP %ld", nav->status);
            hud_text((int32_t)width - UI_X(118), (int32_t)height - UI_Y(35), 1, 0xFF66E3C4, status);
        }
        draw_pointer(&pointer, width, height);
        if (monotonic_ms() < page_hint_until)
            hud_text(PAGE_MARGIN, (int32_t)height - PAGE_FOOTER - 18, 1, 0xFFFFDE77, page_hint);
        xsdk_gpu_resolve(address, width, height, 0xFF101722);
#ifdef XB360_VIDEO
#ifdef XB360_VIDEO_GPU_YUV
        uint64_t present_start = video_drawn ? render_time_us() : 0;
#endif
        if (video_drawn)
            browser_video_queue_flip(present_video, &nav->image, (unsigned)(render_time_us() - render_start));
#endif
        xsdk_present_end();
#ifdef XB360_VIDEO_GPU_YUV
        if (present_start)
            record_video_present(present_start);
#endif
    }
    if (working)
        pthread_join(worker, NULL);
    browser_image_view_close();
    for (unsigned i = 0; i < TAB_LIMIT; ++i) {
#ifdef XB360_VIDEO
        browser_video_close(tabs[i].nav.video);
#endif
#ifdef XB360_LAYOUT
        browser_layout_close(tabs[i].nav.layout);
        live_markup_close(tabs[i].nav.live);
#endif
        browser_image_release(&tabs[i].nav.image);
    }
}

static void copy_log_to_trickweb(void)
{
    const char *path = xsdk_log_path();
    if (!path || !path[0])
        return;
    const char *name = path;
    for (const char *c = path; *c; ++c) {
        if (*c == '\\' || *c == '/' || *c == ':')
            name = c + 1;
    }
    if (!strcasecmp(name, "TrickWeb360.log"))
        return;
    FILE *in = fopen(path, "rb");
    if (!in)
        return;
    char target[256];
    size_t prefix = (size_t)(name - path);
    if (prefix + sizeof "TrickWeb360.log" > sizeof(target))
        return;
    memcpy(target, path, prefix);
    memcpy(target + prefix, "TrickWeb360.log", sizeof "TrickWeb360.log");
    FILE *out = fopen(target, "wb");
    if (out) {
        char buffer[4096];
        size_t length;
        while ((length = fread(buffer, 1, sizeof(buffer), in)) > 0)
            fwrite(buffer, 1, length, out);
        fclose(out);
    }
    fclose(in);
}


int main(void)
{
    struct navigation nav = {0};

    /* Ставим первым: падение на старте тоже должно оставить причину в журнале. */
    fault_install();

    /* A8: до transport_start, чтобы cookies/settings/localStorage читались
     * с уже выбранного накопителя. */
    storage_device_init();

#ifdef XB360_LAYOUT
    browser_layout_set_logger(xsdk_log_write);
    browser_layout_set_frame_loader(load_layout_frame);
#endif
    bool network = transport_start() == 0;
    if (!network) {
        snprintf(nav.result, sizeof(nav.result), "Could not initialize the network transport");
        DbgPrint("TrickWeb360: curl_global_init failed\n");
    }

    int error = 1;
    if (NT_SUCCESS(xsdk_gpu_open())) {
        /* Сохранённый вручную аспект (меню → Screen mode) читаем ДО опроса: он меняет
         * выбор поверхности, но не отменяет ответ приставки. */
        FILE *zoom_file = fopen("game:/zoom.txt", "rb");
        if (zoom_file) {
            char digits[8] = {0};
            if (fgets(digits, sizeof(digits), zoom_file)) {
                const unsigned percent = (unsigned)strtoul(digits, NULL, 10);
                if (percent >= 100 && percent <= 300)
                    browser_layout_set_zoom_percent(percent);
            }
            fclose(zoom_file);
        }
        FILE *images_file = fopen("game:/images.txt", "rb");
        if (images_file) {
            char word[8] = {0};
            if (fgets(word, sizeof(word), images_file) && !strncmp(word, "off", 3))
                g_images_enabled = false;
            fclose(images_file);
        }
        DbgPrint("TrickWeb360: images %s\n", g_images_enabled ? "on" : "off");
        FILE *setting = fopen("game:/display.txt", "rb");
        if (setting) {            char word[16] = {0};
            if (fgets(word, sizeof(word), setting)) {
                if (!strncmp(word, "auto", 4)) browser_display_set_choice(DISPLAY_ASPECT_AUTO);
                else if (!strncmp(word, "4:3", 3)) browser_display_set_choice(DISPLAY_ASPECT_4_3);
                else if (!strncmp(word, "16:9", 4)) browser_display_set_choice(DISPLAY_ASPECT_16_9);
                else if (!strncmp(word, "16:10", 5)) browser_display_set_choice(DISPLAY_ASPECT_16_10);
                else if (!strncmp(word, "5:4", 3)) browser_display_set_choice(DISPLAY_ASPECT_5_4);
            }
            fclose(setting);
        }
        /* Поля под оверскан: читаем до открытия дисплея, значение живёт в
         * display_mode и переживает probe/apply_surface. */
        {
            FILE *edge_file = fopen("game:/edge.txt", "rb");
            if (edge_file) {
                char digits[8] = {0};
                if (fgets(digits, sizeof(digits), edge_file))
                    browser_display_set_edge_inset((unsigned)strtoul(digits, NULL, 10));
                fclose(edge_file);
            }
            if (browser_display_edge_inset())
                xsdk_log_write("display: edge inset=%u px (overscan)",
                               browser_display_edge_inset());
        }
        /* Спрашиваем приставку, какой у неё вывод, и подстраиваемся ДО открытия
         * дисплея: на 4:3 просим letterbox-поверхность 1280x960. */
        browser_display_probe(&g_display);
        xsdk_display_force_letterbox(g_display.surface_height >= 960);
        DbgPrint("TrickWeb360: display %s\n", g_display.report);
        uint32_t width = 0, height = 0;
        if (NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, 2, 1, &width, &height))) {
            /* Финальная геометрия — по фактическому размеру поверхности. */
            browser_display_apply_surface(&g_display, width, height);
            DbgPrint("TrickWeb360: surface %ux%u page %ux%u offset %u\n", g_display.surface_width,
                     g_display.surface_height, g_display.page_width, g_display.page_height,
                     g_display.page_offset_y);
            if (NT_SUCCESS(xsdk_text_open())) {
                uint32_t gfx_flags = 0;
                FILE *cas = fopen("game:/gfx-cas.txt", "rb");
                if (cas) {
                    if (fgetc(cas) == '1')
                        gfx_flags |= GFX_SHARPEN_CAS;
                    fclose(cas);
                }
                /* M5: game:/upscale.txt вида "75 cas" — внутреннее разрешение и
                 * апскейлер. Без файла всё как раньше: 100 % и без пасса. */
                FILE *upscale = fopen("game:/upscale.txt", "rb");
                if (upscale) {
                    unsigned percent = 100;
                    char mode[16] = {0};
                    if (fscanf(upscale, "%u %15s", &percent, mode) >= 1) {
                        browser_layout_set_render_percent(percent);
                        if (!strcmp(mode, "cas"))
                            gfx_flags |= GFX_SHARPEN_CAS;
                        else if (!strcmp(mode, "nis"))
                            gfx_flags |= GFX_UPSCALE_NIS;
                        else if (!strcmp(mode, "easu"))
                            gfx_flags |= GFX_UPSCALE_EASU;
                        xsdk_log_write("gfx: upscale request percent=%u mode=%s", percent,
                                       mode[0] ? mode : "bilinear");
                    }
                    fclose(upscale);
                }
                (void)gfx_init(width, height, gfx_flags);
                show(width, height, &nav, network);
                (void)gfx_init(0, 0, 0);
                xsdk_text_close();
                error = 0;
            }
            xsdk_present_close();
#ifdef XB360_VIDEO_GPU_YUV
            close_video_view();
#endif
        }
        xsdk_gpu_close();
    }
    browser_wav_stop();
#ifdef XB360_VIDEO
    browser_video_close(nav.video);
#endif
#ifdef XB360_LAYOUT
    browser_layout_close(nav.layout);
    live_markup_close(nav.live);
#endif
    browser_image_release(&nav.image);
#ifdef XB360_LEXBOR
    script_fetch_shutdown();
#endif
    if (network)
        transport_stop();
    copy_log_to_trickweb();
    return error;
}







