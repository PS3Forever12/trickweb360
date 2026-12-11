/* layout_htmlayout.cpp — «стоковый» путь рендера для TrickWeb360.
 *
 * Заменяет layout_litehtml.cpp (тот остаётся сборочной опцией для откатов) и даёт тот же
 * extern "C" API из layout_litehtml.h, поэтому console.c не меняется.
 *
 * Разделение труда:
 *   lexbor    (Apache-2.0) — спека-парсер HTML5 и DOM;
 *   htmlayout (MIT)        — CSS Syntax L3 / Selectors 4 / Cascade L5 и layout
 *                            (block, inline, flex, grid, table, multicol), hit-testing;
 *   этот файл              — тонкий мост DOM→узлы движка, загрузка ресурсов, список
 *                            отрисовки и растер в канвас.
 *
 * Принципиально: CSS отдаётся движку КАК ЕСТЬ. Никаких стрипов @supports/@layer/--переменных,
 * никаких инъекционных !important-стилей — именно из-за такой самописной обвязки в Test73
 * случился фатал на Wikipedia, а вёрстка современных сайтов ломалась молча.
 */

#include "layout_litehtml.h"
#include "image_decode.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <climits>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

extern "C" {
#include <lexbor/dom/interfaces/attr.h>
#include <lexbor/dom/interfaces/character_data.h>
#include <lexbor/dom/interfaces/element.h>
#include <lexbor/html/html.h>
#include <lexbor/html/serialize.h>
#include <lexbor/html/interfaces/style_element.h>
}

#include "htmlayout/htmlayout_c.h"
extern "C" lxb_dom_node_t *form_selected_option(lxb_dom_node_t *select);
#ifdef XB360_HARFBUZZ
#include <hb.h>
#include <hb-ot.h>
#endif

extern "C" int resolve_page_link(const char *base, const char *href, char *url, size_t length);

namespace {

browser_layout_logger g_logger = nullptr;

void log(const char *format, ...)
{
    if (!g_logger)
        return;
    char line[256];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    g_logger("%s", line);
}

using clock = std::chrono::steady_clock;

unsigned ms_since(clock::time_point started)
{
    return static_cast<unsigned>(
        std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - started).count());
}

constexpr int scroll_limit = 40000;        /* px за пределы вьюпорта (те же границы, что и клики) */
constexpr int page_limit = 8 * 1024 * 1024;/* страницы больше — только текстовый режим */
constexpr unsigned css_file_limit = 64;    /* habr в Test77 упёрся в 32 и потерял CSS посередине */
constexpr size_t css_byte_limit = 6u * 1024 * 1024;
constexpr size_t css_single_limit = 2u * 1024 * 1024;
constexpr int picture_limit = 512;
constexpr size_t picture_pixel_limit = 24u * 1024 * 1024;
constexpr size_t picture_byte_limit = 48u * 1024 * 1024;

/* ---------- шрифты ---------- */

enum typeface_kind {
    TYPEFACE_REGULAR, TYPEFACE_BOLD, TYPEFACE_ITALIC, TYPEFACE_BOLD_ITALIC, TYPEFACE_MONO, TYPEFACE_FALLBACK,
    TYPEFACE_COUNT
};

struct typeface {
    std::vector<unsigned char> bytes;
    stbtt_fontinfo info{};
    int ascent = 0, descent = 0, height = 0;
    bool ready = false;
};

bool load_typeface(const char *path, typeface &face)
{
    FILE *file = std::fopen(path, "rb");
    if (!file)
        return false;
    bool okay = false;
    if (std::fseek(file, 0, SEEK_END) == 0) {
        long size = std::ftell(file);
        if (size >= 32 && size <= 8 * 1024 * 1024 && std::fseek(file, 0, SEEK_SET) == 0) {
            face.bytes.resize(static_cast<size_t>(size));
            if (std::fread(face.bytes.data(), 1, face.bytes.size(), file) == face.bytes.size()) {
                if (stbtt_InitFont(&face.info, face.bytes.data(), 0)) {
                    stbtt_GetFontVMetrics(&face.info, &face.ascent, &face.descent, nullptr);
                    face.height = face.ascent - face.descent;
                    okay = face.height > 0;
                }
            }
        }
    }
    std::fclose(file);
    face.ready = okay;
    return okay;
}

/* Шрифты читаются ОДИН раз на процесс. В логе Test77 это видно: `layout: dom ms`
 * = 810 мс и на 15 КБ странице DuckDuckGo, и на 774 КБ Wikipedia — то есть цена
 * не парсинга, а повторного чтения 3,1 МБ TTF с USB на КАЖДУЮ страницу
 * (~4 МБ/с). Разница между страницами — ~14 мс на 200 КБ, как и должно. */
struct font_set {
    typeface faces[TYPEFACE_COUNT];
    bool loaded = false;
};

static font_set g_fonts;

static bool ensure_fonts()
{
    if (g_fonts.loaded)
        return g_fonts.faces[TYPEFACE_REGULAR].ready;
    g_fonts.loaded = true;
    static const char *const paths[TYPEFACE_COUNT] = {
        "game:/reader.ttf", "game:/web-bold.ttf", "game:/web-italic.ttf",
        "game:/web-bolditalic.ttf", "game:/web-mono.ttf", "game:/web-fallback.ttf"
    };
    const clock::time_point started = clock::now();
    for (int i = 0; i < TYPEFACE_COUNT; ++i)
        if (!load_typeface(paths[i], g_fonts.faces[i]))
            load_typeface(paths[i] + 6, g_fonts.faces[i]);   /* хост-стенд: файл рядом */
    log("fonts: loaded regular=%d bold=%d italic=%d bi=%d mono=%d ms=%u",
        g_fonts.faces[0].ready ? 1 : 0, g_fonts.faces[1].ready ? 1 : 0,
        g_fonts.faces[2].ready ? 1 : 0, g_fonts.faces[3].ready ? 1 : 0,
        g_fonts.faces[4].ready ? 1 : 0, ms_since(started));
    return g_fonts.faces[TYPEFACE_REGULAR].ready;
}

/* Масштаб страницы: 1 CSS px = 1 px поверхности — на телевизоре это нечитаемо
 * (16 px = 2 мм высоты знаков). Поэтому рисуем в CSS-вьюпорте surface/zoom,
 * а список отрисовки умножаем на zoom: текст растеризуется сразу крупным
 * (не растягивается), картинки — с линейной фильтрацией. */
static unsigned g_zoom_percent = 100;   /* Test84: множитель к готовой отрисовке, 100 = как Test82 */

static float zoom_from_percent()
{
    const float z = static_cast<float>(g_zoom_percent) / 100.0f;
    return z < 0.6f ? 0.6f : (z > 3.0f ? 3.0f : z);
}

/* Растровый кэш глифа: (лицо, размер, код точка) → битмап 8-бит покрытия.
 * Инкрементальный скролл не должен заново растеризовать один и тот же текст. */
struct glyph {
    int key_face, key_size, key_cp;
    int w, h, xoff, yoff;
    std::vector<unsigned char> coverage;
    unsigned long long stamp;
};

struct glyph_cache {
    std::vector<glyph> slots;      /* открытая адресация, линейное вытеснение по stamp */
    size_t capacity = 0, used_bytes = 0, budget = 0, stamp = 0;
    unsigned hits = 0, misses = 0, evictions = 0;

    void init(size_t cap, size_t bytes)
    {
        slots.resize(cap);
        capacity = cap;
        budget = bytes;
    }
    glyph *find(int face, int size, int cp)
    {
        if (!capacity)
            return nullptr;
        size_t i = (static_cast<size_t>(face) * 1009u + static_cast<size_t>(size) * 8191u +
                    static_cast<size_t>(cp)) % capacity;
        for (size_t probes = 0; probes < 32; ++probes, i = (i + 1) % capacity) {
            glyph &g = slots[i];
            if (g.key_size && g.key_face == face && g.key_size == size && g.key_cp == cp) {
                ++hits;
                g.stamp = ++stamp;
                return &g;
            }
            if (!g.key_size)
                return nullptr;
        }
        return nullptr;
    }
    glyph *reserve(int face, int size, int cp, size_t bytes)
    {
        size_t i = (static_cast<size_t>(face) * 1009u + static_cast<size_t>(size) * 8191u +
                    static_cast<size_t>(cp)) % capacity;
        glyph *victim = nullptr;
        for (size_t probes = 0; probes < 64; ++probes, i = (i + 1) % capacity) {
            glyph &g = slots[i];
            if (!g.key_size) { victim = &g; break; }
            if (!victim || g.stamp < victim->stamp)
                victim = &g;
        }
        if (!victim)
            victim = &slots[0];
        if (victim->key_size) {
            used_bytes -= victim->coverage.size();
            ++evictions;
        }
        while (used_bytes + bytes > budget && evictions < capacity) {
            glyph *oldest = nullptr;
            for (auto &g : slots)
                if (g.key_size && (!oldest || g.stamp < oldest->stamp))
                    oldest = &g;
            if (!oldest)
                break;
            used_bytes -= oldest->coverage.size();
            oldest->key_size = 0;
            oldest->coverage.clear();
            ++evictions;
        }
        victim->key_face = face;
        victim->key_size = size;
        victim->key_cp = cp;
        victim->coverage.resize(bytes);
        victim->stamp = ++stamp;
        used_bytes += bytes;
        return victim;
    }
};

/* ---------- цвета и длины из computed style ---------- */

bool parse_color(const char *value, uint32_t *out)   /* 0xAARRGGBB */
{
    if (!value || !*value)
        return false;
    hl_color color{};
    if (hl_parse_color(value, &color)) {
        *out = (uint32_t(color.a) << 24) | (uint32_t(color.r) << 16) | (uint32_t(color.g) << 8) |
               uint32_t(color.b);
        return true;
    }
    return false;
}

float parse_px(const char *value, float fallback = 0.0f)
{
    if (!value)
        return fallback;
    while (*value == ' ')
        ++value;
    char *end = nullptr;
    double n = std::strtod(value, &end);
    if (end == value)
        return fallback;
    return static_cast<float>(n);   /* только число, единицы не разобраны */
}

/* Единицы длины из computed style: htmlayout отдаёт font-size/padding в rem и em,
 * поэтому резолвим сами, по контексту (унаследованный кегль, root 16px, размеры бокса). */
struct length_ctx {
    float font = 16.0f;    /* em — от унаследованного font-size */
    float root = 16.0f;    /* rem */
    float width = 0.0f;    /* % по ширине */
    float height = 0.0f;   /* % по высоте */
    float viewport_w = 1220.0f;
    float viewport_h = 664.0f;
};

float resolve_len(const char *value, const length_ctx &ctx, float fallback = 0.0f, bool for_font = false)
{
    if (!value || !*value)
        return fallback;
    const char *at = value;
    while (*at == ' ' || *at == '\t')
        ++at;
    if (!std::strncmp(at, "calc", 4))
        return fallback;            /* calc() уже посчитан движком в layout; тут не нужен */
    char *end = nullptr;
    double n = std::strtod(at, &end);
    if (end == at) {
        /* ключевые слова кегля — в духе UA-стилей CSS 2.1 */
        if (!std::strcmp(at, "xx-small")) return 9.0f;
        if (!std::strcmp(at, "x-small")) return 10.0f;
        if (!std::strcmp(at, "small")) return 13.0f;
        if (!std::strcmp(at, "medium")) return 16.0f;
        if (!std::strcmp(at, "large")) return 18.0f;
        if (!std::strcmp(at, "x-large")) return 24.0f;
        if (!std::strcmp(at, "xx-large")) return 32.0f;
        if (!std::strcmp(at, "smaller")) return ctx.font * 0.83f;
        if (!std::strcmp(at, "larger")) return ctx.font * 1.2f;
        return fallback;
    }
    while (*end == ' ')
        ++end;
    if (!*end)
        return static_cast<float>(n);
    if (!std::strcmp(end, "px")) return static_cast<float>(n);
    if (!std::strcmp(end, "pt")) return static_cast<float>(n * 96.0 / 72.0);
    if (!std::strcmp(end, "pc")) return static_cast<float>(n * 16.0);
    if (!std::strcmp(end, "in")) return static_cast<float>(n * 96.0);
    if (!std::strcmp(end, "cm")) return static_cast<float>(n * 96.0 / 2.54);
    if (!std::strcmp(end, "mm")) return static_cast<float>(n * 96.0 / 25.4);
    if (!std::strcmp(end, "rem")) return static_cast<float>(n) * ctx.root;
    if (!std::strcmp(end, "em") || !std::strcmp(end, "ex") || !std::strcmp(end, "ch") ||
        !std::strcmp(end, "cap") || !std::strcmp(end, "ic"))
        return static_cast<float>(n) * ctx.font * (!std::strcmp(end, "em") ? 1.0f : 0.5f);
    if (!std::strcmp(end, "%"))
        /* Для font-size процент — ОТ НАСЛЕДОВАННОГО КЕГЛЯ (100% = 16, а не ширина
         * блока!). Ошибка стоила того, что заголовки рисовались в 5-6 раз крупнее
         * своей строки и наезжали на соседний текст. Для padding/width — от блока. */
        return static_cast<float>(n) / 100.0f * (for_font ? ctx.font
                                                          : (ctx.width > 0.0f ? ctx.width : ctx.height));
    if (!std::strcmp(end, "vw")) return static_cast<float>(n) * ctx.viewport_w / 100.0f;
    if (!std::strcmp(end, "vh")) return static_cast<float>(n) * ctx.viewport_h / 100.0f;
    if (!std::strcmp(end, "vmin")) return static_cast<float>(n) *
        std::min(ctx.viewport_w, ctx.viewport_h) / 100.0f;
    if (!std::strcmp(end, "vmax")) return static_cast<float>(n) *
        std::max(ctx.viewport_w, ctx.viewport_h) / 100.0f;
    return static_cast<float>(n);
}

bool style_is_zero(const char *value)
{
    return !value || !*value || !std::strcmp(value, "none") || !std::strcmp(value, "0") ||
           parse_px(value, 1.0f) == 0.0f;
}

/* ---------- узлы ---------- */

/* hlu — то, что мы вешаем на hl_node::userdata: ссылка на lexbor-узел + тег. */
struct node_ref {
    lxb_dom_node_t *dom;
    std::string tag;
    bool is_element;
};

constexpr unsigned item_rect = 0;      /* сплошной прямоугольник (фон, бордер) */
constexpr unsigned item_text = 1;      /* глифы */
constexpr unsigned item_image = 2;     /* картинка */

struct paint_item {
    unsigned kind;
    float x, y, w, h;
    float cx, cy, cw, ch;              /* окно отсечения (overflow), в координатах документа */
    uint32_t color;                    /* rect: цвет; text: цвет текста */
    int layer;                         /* z-слой: <0 позади потока, 0 поток, >0 позиционированные */
    int sequence;                      /* стабильный порядок внутри слоя */
    int picture;                       /* item_image: индекс в pictures */
    std::string text;                  /* item_text */
    float size;
    int face;
    bool underline;
    bool fixed;                        /* position:fixed — не сдвигается скроллом */
};

struct picture {
    std::string url;
    browser_image image{};
    unsigned requests = 0;
    bool failed = false;
};

} // namespace
/* ============================ ДВИЖОК ============================ */

namespace {

#ifdef XB360_LAYOUT_HTMLAYOUT
class composite_reservation {
    static constexpr size_t budget = 16 * 1024 * 1024;
    static std::atomic<size_t> in_use;
    size_t reserved = 0;
public:
    composite_reservation() = default;
    composite_reservation(const composite_reservation &) = delete;
    composite_reservation &operator=(const composite_reservation &) = delete;
    ~composite_reservation() { release(); }

    bool reserve(size_t bytes)
    {
        if (reserved || bytes > budget)
            return false;
        size_t used = in_use.load(std::memory_order_relaxed);
        while (used <= budget - bytes) {
            if (in_use.compare_exchange_weak(used, used + bytes, std::memory_order_relaxed)) {
                reserved = bytes;
                return true;
            }
        }
        return false;
    }

    void release()
    {
        if (reserved) {
            in_use.fetch_sub(reserved, std::memory_order_relaxed);
            reserved = 0;
        }
    }
};

std::atomic<size_t> composite_reservation::in_use{0};
#endif

struct engine {
    int canvas_width, canvas_height;
    std::string base, link_base;
    layout_resource load = nullptr;
    layout_resource fetch_image = nullptr;
    clock::time_point started = clock::now();
    clock::time_point hard_stop = started + std::chrono::seconds(25);
    clock::time_point resource_deadline{};
    bool deadline_armed = false;

    const typeface *faces = nullptr;      /* общий на процесс кэш (см. ensure_fonts) */
    glyph_cache glyphs;
    float zoom = 1.0f;                    /* CSS px → пиксели поверхности */

    /* куда уходит время обхода DOM (в логе Test77 habr: tree ms=11986 при 2411 элементах) */
    unsigned walk_text_ms = 0, walk_attr_ms = 0, walk_image_ms = 0, walk_api_ms = 0;
    unsigned walk_images_live = 0;

    lxb_html_document *dom = nullptr;
    hl_document *doc = nullptr;
    std::vector<std::unique_ptr<node_ref>> refs;
    std::vector<std::string> css_texts;

    std::vector<picture> pictures;
    std::vector<paint_item> items;
    static constexpr size_t paint_block_size = 64;
    struct paint_block { int top, bottom; bool fixed; };
    std::vector<paint_block> paint_blocks;
    std::vector<std::pair<float, int>> layers;   /* (z, индекс в items) для сортировки */

    int scroll = 0;
    int content_height = 0;
    uint32_t *canvas = nullptr;
#ifdef XB360_LAYOUT_HTMLAYOUT
    composite_reservation layer_memory;
    std::vector<uint32_t> composite_base, composite_overlay;
    browser_image base_image{}, overlay_image{};
    size_t overlay_begin = 0;
    bool overlay_dirty = true;
#endif

    unsigned stylesheets = 0, css_skipped = 0, css_logged = 0;
    size_t css_bytes = 0;
    unsigned images_requested = 0, images_decoded = 0, images_failed = 0, images_skipped = 0;
    unsigned items_drawn = 0, items_culled = 0;
    unsigned nodes = 0;

    /* ---------- шрифты ---------- */

    int face_for(const char *family, const char *weight)
    {
        std::string f = family ? family : "";
        for (auto &c : f)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        bool mono = f.find("mono") != std::string::npos || f.find("courier") != std::string::npos ||
                    f.find("consol") != std::string::npos;
        std::string w = weight ? weight : "";
        bool bold = w == "bold" || w == "bolder" || (w.size() && std::atoi(w.c_str()) >= 600);
        int kind = mono ? TYPEFACE_MONO : (bold ? (w.size() ? TYPEFACE_BOLD : TYPEFACE_BOLD) : TYPEFACE_REGULAR);
        if (!faces[kind].ready)
            kind = TYPEFACE_REGULAR;
        return faces[kind].ready ? kind : -1;
    }

    float scale_for(int face, float size) const
    {
        if (face < 0 || face >= TYPEFACE_COUNT || !faces[face].ready)
            return 1.0f;
        /* CSS font-size = высота em-бокса (unitsPerEm), а не ascent+descent.
         * ScaleForPixelHeight даёт именно ascent-descent → текст был на ~20 %
         * шире и страница раздувалась в разы по высоте. */
        return stbtt_ScaleForMappingEmToPixels(&faces[face].info, size != 0.0f ? size : 16.0f);
    }

    int face_for_codepoint(int preferred, unsigned cp) const
    {
        if (stbtt_FindGlyphIndex(&faces[preferred].info, static_cast<int>(cp)))
            return preferred;
        for (const int candidate : {TYPEFACE_REGULAR, TYPEFACE_FALLBACK}) {
            if (candidate != preferred && faces[candidate].ready &&
                stbtt_FindGlyphIndex(&faces[candidate].info, static_cast<int>(cp)))
                return candidate;
        }
        return preferred;
    }

    float advance(int face, unsigned cp, float size)
    {
        if (face < 0 || !faces[face].ready)
            return size * 0.5f;
        int aw = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&faces[face].info, static_cast<int>(cp), &aw, &lsb);
        return aw * scale_for(face, size);
    }

    static unsigned decode_utf8(const char *&at, const char *end)
    {
        unsigned low = static_cast<unsigned char>(*at++);
        if (low < 0x80) return low;
        if ((low & 0xE0) == 0xC0 && at < end) return ((low & 0x1F) << 6) | (static_cast<unsigned char>(*at++) & 0x3F);
        if ((low & 0xF0) == 0xE0 && at + 1 < end) {
            unsigned cp = ((low & 0x0F) << 12) | ((static_cast<unsigned char>(at[0]) & 0x3F) << 6);
            cp |= static_cast<unsigned char>(at[1]) & 0x3F; at += 2; return cp;
        }
        if ((low & 0xF8) == 0xF0 && at + 2 < end) {
            unsigned cp = ((low & 0x07) << 18) | ((static_cast<unsigned char>(at[0]) & 0x3F) << 12) |
                          ((static_cast<unsigned char>(at[1]) & 0x3F) << 6);
            cp |= static_cast<unsigned char>(at[2]) & 0x3F; at += 3; return cp;
        }
        return 0xFFFD;
    }

    float kern(int face, unsigned previous, unsigned current, float size)
    {
        if (!previous || face < 0 || !faces[face].ready)
            return 0.f;
        return stbtt_GetCodepointKernAdvance(&faces[face].info, previous, current) * scale_for(face, size);
    }

#ifdef XB360_HARFBUZZ
    struct shaped_glyph { unsigned index; int x, y, advance; };

    static void release_hb_font(hb_font_t *font)
    {
        hb_font_destroy(font);
    }

    using shaping_font = std::unique_ptr<hb_font_t, decltype(&release_hb_font)>;
    shaping_font hb_fonts[TYPEFACE_COUNT] = {
        {nullptr, release_hb_font}, {nullptr, release_hb_font}, {nullptr, release_hb_font},
        {nullptr, release_hb_font}, {nullptr, release_hb_font}, {nullptr, release_hb_font}
    };

    bool shape_run(int face, const char *text, size_t length, std::vector<shaped_glyph> &out)
    {
        if (face < 0 || !faces[face].ready || !length || length > 16384 ||
            std::memchr(text, '\n', length) || std::memchr(text, '\t', length))
            return false;
        auto &font = hb_fonts[face];
        if (!font) {
            const auto &bytes = faces[face].bytes;
            hb_blob_t *blob = hb_blob_create(reinterpret_cast<const char *>(bytes.data()),
                static_cast<unsigned>(bytes.size()), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
            hb_face_t *font_face = hb_face_create(blob, 0);
            hb_blob_destroy(blob);
            font.reset(hb_font_create(font_face));
            hb_face_destroy(font_face);
            hb_ot_font_set_funcs(font.get());
        }
        std::unique_ptr<hb_buffer_t, decltype(&hb_buffer_destroy)> buffer(hb_buffer_create(), hb_buffer_destroy);
        hb_buffer_add_utf8(buffer.get(), text, static_cast<int>(length), 0, static_cast<int>(length));
        hb_buffer_guess_segment_properties(buffer.get());
        hb_shape(font.get(), buffer.get(), nullptr, 0);
        unsigned count = 0;
        const auto *info = hb_buffer_get_glyph_infos(buffer.get(), &count);
        const auto *positions = hb_buffer_get_glyph_positions(buffer.get(), nullptr);
        if (!info || !positions || !count || count > 32768 || !hb_buffer_allocation_successful(buffer.get()))
            return false;
        out.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            if (!info[i].codepoint)
                return false; // Preserve the fallback font path for missing glyphs.
            out.push_back({info[i].codepoint, positions[i].x_offset, positions[i].y_offset,
                           positions[i].x_advance});
        }
        return true;
    }
#endif

    float measure(const char *text, size_t length, const char *family, float size, const char *weight)
    {
        const int preferred = face_for(family, weight);
#ifdef XB360_HARFBUZZ
        std::vector<shaped_glyph> shaped;
        if (shape_run(preferred, text, length, shaped)) {
            float advance_units = 0.0f;
            for (const auto &glyph : shaped)
                advance_units += glyph.advance;
            return advance_units * scale_for(preferred, size);
        }
#endif
        int previous_face = -1;
        float sum = 0.0f;
        unsigned previous = 0;
        const char *at = text, *end = text + length;
        while (at < end) {
            unsigned cp = decode_utf8(at, end);
            if (cp == '\n' || cp == '\t')
                cp = ' ';
            if (cp < 32)
                continue;
            const int face = face_for_codepoint(preferred, cp);
            if (previous_face == face)
                sum += kern(face, previous, cp, size);
            sum += advance(face, cp, size);
            previous_face = face;
            previous = cp;
        }
        return sum;
    }

    float line_height(const char *family, float size, const char *weight)
    {
        /* scale теперь em- based, поэтому нормальная строка = 1.2 кегля
         * (как line-height:normal в браузерах), а не ascent+descent × поправка. */
        (void)family; (void)weight;
        return size * 1.2f;
    }

    float ascent(const char *family, float size, const char *weight)
    {
        int face = face_for(family, weight);
        if (face < 0 || !faces[face].ready)
            return size * 0.8f;
        return faces[face].ascent * scale_for(face, size);
    }

    /* ---------- ресурсы ---------- */

    void arm_deadline()
    {
        if (!deadline_armed) {
            deadline_armed = true;
            resource_deadline = clock::now() + std::chrono::seconds(10);
        }
    }

    std::string absolute(const std::string &href, const std::string &against)
    {
        char url[1024];
        if (href.empty())
            return "";
        if (!resolve_page_link(against.c_str(), href.c_str(), url, sizeof(url)))
            return url;
        return href;
    }

    static std::string sheet_for_media(std::string css, const std::string &media)
    {
        if (media.empty())
            return css;
        /* The attribute is a media query list. Reject tokens that can close
         * the wrapper or add rules outside it. */
        if (media.size() > 1024 || media.find_first_of("{};") != std::string::npos ||
            media.find("/*") != std::string::npos || media.find('\\') != std::string::npos)
            return {};
        return "@media " + media + " {\n" + css + "\n}";
    }

    bool fetch_css(const std::string &href, const std::string &against,
                   const char *what, const std::string &media)
    {
        if (!load || stylesheets >= css_file_limit || css_bytes >= css_byte_limit) {
            ++css_skipped;
            if (css_logged++ < 3)
                log("layout: css budget files=%u bytes=%zu", stylesheets, css_bytes);
            return false;
        }
        const std::string where = against.empty() ? base : against;
        std::string url = absolute(href, where);
        if (url.empty())
            return false;
        auto t0 = clock::now();
        size_t size = 0;
        char *body = load(where.c_str(), url.c_str(), &size);
        if (!body || !size || size > css_single_limit) {
            std::free(body);
            ++css_skipped;
            if (css_logged++ < 3)
                log("layout: css failed fetch=%u ms bytes=%zu", ms_since(t0), size);
            return false;
        }
        if (css_bytes + size > css_byte_limit) {
            std::free(body);
            ++css_skipped;
            return false;
        }
        std::unique_ptr<char, decltype(&std::free)> owned(body, &std::free);
        auto stylesheet = sheet_for_media(std::string(body, size), media);
        if (stylesheet.empty())
            return false;
        css_texts.push_back(std::move(stylesheet));
        ++stylesheets;
        css_bytes += size;
        log("layout: css fetch=%u ms bytes=%zu total=%zu %s", ms_since(t0), size, css_bytes, what);
        return true;
    }

    /* Возвращает индекс картинки или -1. */
    int load_picture(const std::string &src, const std::string &against)
    {
        ++images_requested;
        if (!fetch_image || src.empty() || src.size() >= 1024) {
            ++images_skipped;
            return -1;
        }
        const std::string where = against.empty() ? base : against;
        std::string url = src.compare(0, 5, "data:") == 0 ? src : absolute(src, where);
        for (size_t i = 0; i < pictures.size(); ++i)
            if (pictures[i].url == url)
                return pictures[i].image.pixels ? static_cast<int>(i) : (pictures[i].failed ? -1 : static_cast<int>(i));
        arm_deadline();
        if (clock::now() >= resource_deadline || clock::now() >= hard_stop ||
            pictures.size() >= static_cast<size_t>(picture_limit)) {
            ++images_skipped;
            return -1;
        }
        size_t bytes = 0;
        char *body = fetch_image(where.c_str(), url.c_str(), &bytes);
        if (!body || !bytes || bytes > picture_byte_limit) {
            std::free(body);
            ++images_failed;
            picture failed;
            failed.url = std::move(url);
            failed.failed = true;
            pictures.push_back(std::move(failed));
            return -1;
        }
        picture slot;
        slot.url = url;
        /* Трасса до/после декодера: обрыв лога сразу после "begin" означает,
         * что падает сам декодер (JPEG/SVG/WebP), а не обход дерева. */
        log("layout: image begin bytes=%zu url=%.96s", bytes, url.c_str());
        const clock::time_point decode_started = clock::now();
        enum image_result result = browser_image_decode_page(body, bytes, &slot.image);
        std::free(body);
        log("layout: image %s w=%u h=%u ms=%u", result == IMAGE_READY ? "ready" : "rejected",
            result == IMAGE_READY ? slot.image.width : 0u,
            result == IMAGE_READY ? slot.image.height : 0u, ms_since(decode_started));
        if (result != IMAGE_READY || !slot.image.pixels) {
            browser_image_release(&slot.image);
            ++images_failed;
            picture failed;
            failed.url = url;
            failed.failed = true;
            if (pictures.size() < static_cast<size_t>(picture_limit))
                pictures.push_back(std::move(failed));
            return -1;
        }
        pictures.push_back(std::move(slot));
        ++images_decoded;
        return static_cast<int>(pictures.size()) - 1;
    }

    /* ---------- DOM → узлы движка ---------- */

    std::string attribute(lxb_dom_node_t *node, const char *name)
    {
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
            return "";
        size_t length = 0;
        /* lexbor возвращает указатель внутрь атрибута — не освобождать */
        const lxb_char_t *value = lxb_dom_element_get_attribute(
            lxb_dom_interface_element(node), reinterpret_cast<const lxb_char_t *>(name),
            std::strlen(name), &length);
        if (!value || !length)
            return "";
        return std::string(reinterpret_cast<const char *>(value), length);
    }

    std::string tag_name(lxb_dom_node_t *node)
    {
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
            return "";
        size_t length = 0;
        const lxb_char_t *name = lxb_dom_element_local_name(lxb_dom_interface_element(node), &length);
        return name ? std::string(reinterpret_cast<const char *>(name), length) : std::string();
    }

    std::string text_of(lxb_dom_node_t *node)
    {
        size_t length = 0;
        const lxb_char_t *data = lxb_dom_node_text_content(node, &length);
        if (!data || !length)
            return "";
        std::string out(reinterpret_cast<const char *>(data), length);
        lxb_dom_document_destroy_text(node->owner_document, const_cast<lxb_char_t *>(data));
        return out;
    }

    bool build_tree(hl_node *parent, lxb_dom_node_t *node, const std::string &css_base, unsigned depth = 0)
    {
        if (depth > 160)
            return false;               /* глубина вложенности: на 4 МБ стеке воркера это предел */
        if (clock::now() >= hard_stop)
            return false;
        for (lxb_dom_node_t *child = node->first_child; child; child = child->next) {
            if (child->type == LXB_DOM_NODE_TYPE_TEXT || child->type == LXB_DOM_NODE_TYPE_CDATA_SECTION) {
                const clock::time_point text_started = clock::now();
                std::string body = text_of(child);
                walk_text_ms += ms_since(text_started);
                if (!body.empty()) {
                    hl_node *n = hl_node_create_text(doc, body.c_str());
                    if (!n)
                        continue;
                    if (parent)
                        hl_node_append_child(parent, n);
                    else if (!hl_document_get_root(doc))
                        hl_document_set_root(doc, n);
                    ++nodes;
                }
                continue;
            }
            if (child->type != LXB_DOM_NODE_TYPE_ELEMENT)
                continue;
            std::string tag = tag_name(child);
            if (tag == "script" || tag == "template")
                continue;
            if (tag == "style") {
                std::string body = text_of(child);
                if (!body.empty() && stylesheets < css_file_limit && css_bytes + body.size() <= css_byte_limit) {
                    css_bytes += body.size();
                    css_texts.push_back(sheet_for_media(std::move(body), attribute(child, "media")));
                    ++stylesheets;
                }
                continue;
            }
            if (tag == "link") {
                std::string rel = attribute(child, "rel");
                for (auto &c : rel)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const auto has_rel = [&rel](const char *token) {
                    const size_t length = std::strlen(token);
                    for (size_t pos = 0; (pos = rel.find(token, pos)) != std::string::npos; ++pos) {
                        if ((!pos || std::isspace(static_cast<unsigned char>(rel[pos - 1]))) &&
                            (pos + length == rel.size() ||
                             std::isspace(static_cast<unsigned char>(rel[pos + length]))))
                            return true;
                    }
                    return false;
                };
                if (has_rel("stylesheet") && !has_rel("alternate") &&
                    !lxb_dom_element_has_attribute(lxb_dom_interface_element(child),
                                                   reinterpret_cast<const lxb_char_t *>("disabled"), 8)) {
                    std::string href = attribute(child, "href");
                    if (!href.empty())
                        fetch_css(href, css_base, "link", attribute(child, "media"));
                }
                continue;
            }

            /* HTML-спека: у свёрнутого <details> показывается только <summary>.
             * В CSS это не выражено (правило живёт внутри движков), а без него
             * MDN раздувает документ скрытым деревом навигации до 54 000 px.
             * Проверяем НАЛИЧИЕ атрибута (open="" тоже означает «открыт»). */
            if (tag == "details" && !lxb_dom_element_has_attribute(lxb_dom_interface_element(child),
                                                                  reinterpret_cast<const lxb_char_t *>("open"), 4)) {
                hl_node *n = hl_node_create_element(doc, tag.c_str());
                if (!n) continue;
                auto ref = std::make_unique<node_ref>();
                ref->dom = child;
                ref->tag = tag;
                ref->is_element = true;
                hl_node_set_userdata(n, ref.get());
                refs.push_back(std::move(ref));
                if (parent)
                    hl_node_append_child(parent, n);
                else
                    hl_document_set_root(doc, n);
                ++nodes;
                for (lxb_dom_node_t *t = child->first_child; t; t = t->next)
                    if (t->type == LXB_DOM_NODE_TYPE_ELEMENT && tag_name(t) == "summary")
                        build_tree(n, t, css_base, depth + 1);
                continue;
            }

            if (tag == "base" && link_base.empty()) {
                const auto href = attribute(child, "href");
                if (!href.empty()) {
                    char resolved[512];
                    if (!resolve_page_link(base.c_str(), href.c_str(), resolved, sizeof(resolved)))
                        link_base = resolved;
                }
            }
            const clock::time_point api_started = clock::now();
            hl_node *n = hl_node_create_element(doc, tag.empty() ? "div" : tag.c_str());
            if (!n) {                     /* движок вернул NULL (исключение/память внутри) */
                log("layout: tree no-node at=%u tag=%.24s", nodes, tag.c_str());
                continue;
            }
            if ((nodes & 0xFF) == 0)      /* каждые 256 элементов: где именно идём */
                log("layout: tree at=%u el=%u depth=%u tag=%.24s pics=%u", nodes,
                    static_cast<unsigned>(refs.size()), depth, tag.c_str(),
                    static_cast<unsigned>(pictures.size()));
            auto ref = std::make_unique<node_ref>();
            ref->dom = child;
            ref->tag = tag;
            ref->is_element = true;
            hl_node_set_userdata(n, ref.get());
            if (parent)
                hl_node_append_child(parent, n);
            else
                hl_document_set_root(doc, n);
            refs.push_back(std::move(ref));
            walk_api_ms += ms_since(api_started);

            /* все атрибуты: по ним селекторы [attr], формы, data-* (lazy-загрузка) */
            const clock::time_point attr_started = clock::now();
            lxb_dom_element_t *el = lxb_dom_interface_element(child);
            for (lxb_dom_attr_t *a = lxb_dom_element_first_attribute(el); a;
                 a = lxb_dom_element_next_attribute(a)) {
                size_t name_length = 0, value_length = 0;
                const lxb_char_t *raw_name = lxb_dom_attr_local_name(a, &name_length);
                const lxb_char_t *raw_value = lxb_dom_attr_value(a, &value_length);
                if (!raw_name || !name_length)
                    continue;
                std::string name(reinterpret_cast<const char *>(raw_name), name_length);
                std::string value = raw_value ? std::string(reinterpret_cast<const char *>(raw_value), value_length)
                                              : std::string();
                if (name == "id") hl_node_set_id(n, value.c_str());
                else if (name == "class") hl_node_set_class(n, value.c_str());
                else if (name == "style") hl_node_set_inline_style(n, value.c_str());
                else hl_node_set_attr(n, name.c_str(), value.c_str());
            }
            walk_attr_ms += ms_since(attr_started);

            /* состояния псевдоклассов, которые можно знать без JS */
            uint32_t state = HL_STATE_NONE;
            if (tag == "a" && !attribute(child, "href").empty())
                state |= HL_STATE_LINK;
            auto has = [el](const char *name) {
                return lxb_dom_element_has_attribute(el, reinterpret_cast<const lxb_char_t *>(name), std::strlen(name));
            };
            if (has("checked") || has("selected"))
                state |= HL_STATE_CHECKED;
            if (has("disabled"))
                state |= HL_STATE_DISABLED;
            hl_node_set_state(n, state);

            std::string next_base = css_base;
            if (tag == "img" || tag == "image" || tag == "source" || tag == "video" || tag == "canvas" ||
                tag == "input" || tag == "textarea" || tag == "select" || tag == "embed" || tag == "iframe") {
                std::string src = attribute(child, "src");
                if (src.empty())
                    src = attribute(child, "data-src");
                if (src.empty())
                    src = attribute(child, "poster");
                std::string srcset = attribute(child, "srcset");
                if (src.empty() && !srcset.empty())
                    src = first_candidate(srcset);
                float aw = parse_px(attribute(child, "width").c_str(), 0.0f);
                float ah = parse_px(attribute(child, "height").c_str(), 0.0f);
                if (tag == "input") {
                    std::string type = attribute(child, "type");
                    if (type == "hidden")
                        continue;
                    const bool checkable = type == "checkbox" || type == "radio";
                    hl_node_set_intrinsic_size(n, aw > 0 ? aw : (checkable ? 13.0f : 160.0f),
                                               ah > 0 ? ah : (checkable ? 13.0f : 22.0f));
                } else if (tag == "textarea") {
                    hl_node_set_intrinsic_size(n, aw > 0 ? aw : 180.0f, ah > 0 ? ah : 60.0f);
                } else if (tag == "select") {
                    if (!has("multiple"))
                        hl_node_set_intrinsic_size(n, aw > 0 ? aw : 140.0f, ah > 0 ? ah : 24.0f);
                } else if (!src.empty()) {
                    const clock::time_point image_started = clock::now();
                    int index = load_picture(src, next_base);
                    const unsigned spent = ms_since(image_started);
                    walk_image_ms += spent;
                    if (spent > 40)
                        ++walk_images_live;      /* не было в prefetch-кэше: сеть + декод */
                    if (index >= 0 && pictures[index].image.pixels) {
                        const browser_image &pic = pictures[index].image;
                        hl_node_set_intrinsic_size(n, aw > 0 ? aw : static_cast<float>(pic.source_width),
                                                   ah > 0 ? ah : static_cast<float>(pic.source_height));
                        picture_index[n] = index;
                    } else if (aw > 0 && ah > 0) {
                        /* картинку не вытащили — держим место под неё, чтобы вёрстка не съехала */
                        hl_node_set_intrinsic_size(n, aw, ah);
                    }
                } else if (aw > 0 && ah > 0) {
                    hl_node_set_intrinsic_size(n, aw, ah);
                }
            }
            if (tag == "svg") {
                ++nodes;
                if (!fetch_image || pictures.size() >= static_cast<size_t>(picture_limit))
                    continue;
                constexpr size_t svg_limit = 128 * 1024;
                std::string svg;
                const auto append_svg = [](const lxb_char_t *data, size_t length, void *ctx) -> lxb_status_t {
                    auto &output = *static_cast<std::string *>(ctx);
                    if (length > svg_limit - output.size())
                        return LXB_STATUS_ERROR;
                    try {
                        output.append(reinterpret_cast<const char *>(data), length);
                    } catch (...) {
                        return LXB_STATUS_ERROR;
                    }
                    return LXB_STATUS_OK;
                };
                ++images_requested;
                picture slot;
                if (lxb_html_serialize_tree_cb(child, append_svg, &svg) == LXB_STATUS_OK &&
                    browser_image_decode_page(svg.data(), svg.size(), &slot.image) == IMAGE_READY) {
                    const float aw = parse_px(attribute(child, "width").c_str(), 0.0f);
                    const float ah = parse_px(attribute(child, "height").c_str(), 0.0f);
                    hl_node_set_intrinsic_size(n, aw > 0 ? aw : static_cast<float>(slot.image.source_width),
                                               ah > 0 ? ah : static_cast<float>(slot.image.source_height));
                    picture_index[n] = static_cast<int>(pictures.size());
                    pictures.push_back(std::move(slot));
                    ++images_decoded;
                } else {
                    browser_image_release(&slot.image);
                    ++images_failed;
                }
                continue;
            }

            /* узел уже пристёгнут выше (сразу после создания) */
            ++nodes;
            if (tag != "textarea" && !(tag == "select" &&
                !lxb_dom_element_has_attribute(el, reinterpret_cast<const lxb_char_t *>("multiple"), 8)))
                build_tree(n, child, next_base, depth + 1);
        }
        return true;
    }

    static std::string first_candidate(const std::string &srcset)
    {
        /* srcset="a.jpg 1x, b.jpg 2x" — берём первый (стоковый 1x-вариант) */
        size_t comma = srcset.find(',');
        std::string first = comma == std::string::npos ? srcset : srcset.substr(0, comma);
        size_t space = first.find(' ');
        while (space != std::string::npos && space + 1 < first.size() && first[space + 1] == ' ')
            ++space;
        if (space == std::string::npos)
            return first;
        return first.substr(0, space);
    }

    std::unordered_map<hl_node *, int> picture_index;

    /* ---------- список отрисовки ---------- */

    const char *style(hl_node *n, const char *name) { return hl_node_get_style(n, name); }

    uint32_t style_color(hl_node *n, const char *name, uint32_t fallback)
    {
        uint32_t value = fallback;
        const char *raw = style(n, name);
        if (raw && *raw && std::strcmp(raw, "transparent") && std::strcmp(raw, "currentcolor"))
            parse_color(raw, &value);
        return value;
    }

    void push_rect(hl_node *n, float x, float y, float w, float h, uint32_t color, const float *clip, int layer,
                   bool fixed = false)
    {
        if (w <= 0.0f || h <= 0.0f || (color >> 24) == 0)
            return;
        paint_item item{};
        item.kind = item_rect;
        item.x = z(x); item.y = z(y); item.w = z(w); item.h = z(h);
        item.color = color;
        item.layer = layer;
        item.sequence = sequence++;
        item.fixed = fixed;
        if (clip) { item.cx = z(clip[0]); item.cy = z(clip[1]); item.cw = z(clip[2]); item.ch = z(clip[3]); }
        else { item.cx = -1e6f; item.cy = -1e6f; item.cw = 2e6f; item.ch = 2e6f; }
        if (!fixed)
            note_depth(item.y + item.h);
        items.push_back(std::move(item));
    }

    /* CSS px → пиксели поверхности */
    /* Во время сбора списка координаты остаются в CSS-пикселях (collect_scale = 1),
     * потому что итоговый масштаб страницы известен только после всего обхода:
     * страница должна ещё и влезть в ширину экрана (fit-to-width). */
    float collect_scale = 1.0f;
    float z(float value) const { return value * collect_scale; }
    void note_depth(float device_bottom)
    {
        if (device_bottom > content_height)
            content_height = static_cast<int>(device_bottom < 1e7f ? device_bottom : 1e7f);
    }

    float fit_scale() const
    {
        float right = static_cast<float>(canvas_width);
        for (const paint_item &item : items) {
            if (item.fixed)
                continue;
            const float edge = item.x + item.w;
            if (edge > right && edge < canvas_width * 8.0f)
                right = edge;
        }
        return static_cast<float>(zoom) * canvas_width / right;
    }

    void apply_fit_scale()
    {
        const float scale = fit_scale();
        display_scale = scale;
        content_height = static_cast<int>(std::min(1e7f, flow_bottom * scale));
        for (paint_item &item : items) {
            item.x *= scale;
            item.y *= scale;
            item.w *= scale;
            item.h *= scale;
            item.cx *= scale;
            item.cy *= scale;
            item.cw *= scale;
            item.ch *= scale;
            item.size *= scale;
            const float bottom = std::min(item.y + item.h, item.cy + item.ch);
            if (!item.fixed && bottom > content_height)
                content_height = static_cast<int>(std::min(1e7f, bottom));
        }
        log("layout: fit scale=%.3f (user=%.3f, items=%zu)", scale, zoom, items.size());
    }

    float flow_bottom = 0.0f;

    uint32_t canvas_background = 0xFFFFFFFFu;

    float display_scale = 1.0f;                 /* фактический CSS px → пиксели поверхности */

    /* Координаты в C API — ОТНОСИТЕЛЬНО content-начала родителя (и боксы, и текстовые
     * прогоны). Поэтому в обходе держим pox/poy — абсолютное content-начало родителя,
     * а текст наследуем от ближайшего элемента: у текстового узла стиля нет. */
    struct text_ctx {
        float size = 16.0f;
        int face = TYPEFACE_REGULAR;
        uint32_t color = 0xFF000000u;
        bool underline = false;
        bool has_color = false;
        std::string raw_font;      /* сырая computed-строка font-size — см. resolve_text */
    };

    text_ctx resolve_text(hl_node *n, const text_ctx &inherited)
    {
        text_ctx t = inherited;
        length_ctx lc{inherited.size, 16.0f, 0.0f, 0.0f, static_cast<float>(canvas_width),
                      static_cast<float>(canvas_height)};
        const char *fs = style(n, "font-size");
        /* computed-стиль отдаёт и НАСЛЕДОВАННУЮ строку: у <h1 style=1.8em> внутри
         * <span> снова будет "1.8em". Если перемножать на каждом уровне, кегль
         * растёт геометрически (16 → 28.8 → 51.8 → 93.3) — именно так заголовки
         * вики становились 96 px и наезжали на соседние строки. Наследованное
         * значение применяем один раз. */
        const bool inherited_value = fs && inherited.raw_font == fs;
        if (fs && *fs && !inherited_value) {
            const float v = resolve_len(fs, lc, 0.0f, /*for_font*/true);
            if (v >= 1.0f && v <= 200.0f)
                t.size = std::clamp(v, 5.0f, 96.0f);
            t.raw_font = fs;
        }
        t.face = face_for(style(n, "font-family"), style(n, "font-weight"));
        const char *col = style(n, "color");
        if (col && *col) {
            uint32_t value = t.color;
            if (parse_color(col, &value)) {
                t.color = value;
                t.has_color = true;
            }
        }
        const char *dec = style(n, "text-decoration-line");
        if (!dec)
            dec = style(n, "text-decoration");
        if (dec)
            t.underline = std::strstr(dec, "underline") != nullptr;
        return t;
    }

    void push_text(hl_node *n, const hl_text_run &run, float pox, float poy, const float *clip, int layer,
                   const text_ctx &text, bool fixed = false)
    {
        ++stat_runs;
        if (!run.text) { ++stat_run_no_text; return; }
        if (!run.text_len) { ++stat_run_empty; return; }
        if (run.width <= 0.0f) { ++stat_run_no_width; return; }
        if (clip && (clip[2] <= 0.0f || clip[3] <= 0.0f)) { ++stat_run_clip_empty; return; }
        ++stat_run_pushed;
        paint_item item{};
        item.kind = item_text;
        item.x = z(pox + run.x);
        item.y = z(poy + run.y);
        item.w = z(run.width);
        item.h = run.height > 0.0f ? z(run.height) : z(text.size * 1.2f);
        item.text.assign(run.text, run.text_len);
        /* кегль для растра — уже в пикселях поверхности: глифы рисуем крупно,
         * а не растягиваем битмап */
        item.size = std::clamp(z(text.size), 4.0f, 256.0f);
        item.face = text.face;
        item.color = text.color;
        item.underline = text.underline;
        item.layer = layer;
        item.sequence = sequence++;
        item.fixed = fixed;
        if (clip) { item.cx = z(clip[0]); item.cy = z(clip[1]); item.cw = z(clip[2]); item.ch = z(clip[3]); }
        else { item.cx = -1e6f; item.cy = -1e6f; item.cw = 2e6f; item.ch = 2e6f; }
        items.push_back(std::move(item));
        /* текст глубже своего бокса (overflow:visible) тоже расширяет документ */
        if (!fixed)
            note_depth(item.y + item.h);
        (void)n;
    }

    void push_image(int index, float x, float y, float w, float h, const float *clip, int layer, bool fixed)
    {
        paint_item item{};
        item.kind = item_image;
        item.x = z(x); item.y = z(y); item.w = z(w); item.h = z(h);
        item.picture = index;
        item.layer = layer;
        item.sequence = sequence++;
        item.fixed = fixed;
        if (clip) { item.cx = z(clip[0]); item.cy = z(clip[1]); item.cw = z(clip[2]); item.ch = z(clip[3]); }
        else { item.cx = -1e6f; item.cy = -1e6f; item.cw = 2e6f; item.ch = 2e6f; }
        if (!fixed)
            note_depth(item.y + item.h);
        items.push_back(std::move(item));
    }

    static bool clips_intersect(float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh,
                                float *out)
    {
        float x = std::max(ax, bx), y = std::max(ay, by);
        float right = std::min(ax + aw, bx + bw), bottom = std::min(ay + ah, by + bh);
        if (right <= x || bottom <= y)
            return false;
        out[0] = x; out[1] = y; out[2] = right - x; out[3] = bottom - y;
        return true;
    }

    void collect(hl_node *n, const float *clip, int layer, unsigned depth, float pox, float poy,
                 const text_ctx &inherited, bool fixed_subtree, bool fixed_containing_block)
    {
        if (!n || depth > 200 || items.size() > 120000)
            return;
        hl_box box;
        if (!hl_node_get_box(n, &box)) {
            ++stat_nobox;
            return;                     /* display:none → поддерево не рисуется вообще */
        }
        const hl_rect &c = box.content_rect;

        // htmlayout stores every content box relative to its immediate parent,
        // including boxes positioned by layoutAbsoluteElements.
        const char *position = style(n, "position");
        const bool is_absolute = position && !std::strcmp(position, "absolute");
        const bool is_fixed = position && !std::strcmp(position, "fixed");
        const bool is_relative = position && !std::strcmp(position, "relative");
        const bool is_sticky = position && !std::strcmp(position, "sticky");
        const bool viewport_fixed = is_fixed && !fixed_containing_block;
        fixed_subtree = fixed_subtree || viewport_fixed;
        if (viewport_fixed)
            clip = nullptr;
        const float abs_x = pox + c.x;
        const float abs_y = poy + c.y;
        const auto non_none = [this, n](const char *name) {
            const char *value = style(n, name);
            return value && *value && std::strcmp(value, "none");
        };
        const char *contain = style(n, "contain");
        fixed_containing_block = fixed_containing_block || non_none("transform") ||
            non_none("filter") || (contain && (std::strstr(contain, "paint") ||
            std::strstr(contain, "layout") || std::strstr(contain, "strict") ||
            std::strstr(contain, "content")));

        if (hl_node_is_text(n)) {
            size_t runs = hl_node_text_run_count(n);
            for (size_t i = 0; i < runs && i < 4096; ++i) {
                hl_text_run run{};
                if (hl_node_get_text_run(n, i, &run))
                    push_text(n, run, pox, poy, clip, layer, inherited, fixed_subtree);
            }
            return;
        }

        const text_ctx text = resolve_text(n, inherited);
        /* ВАЖНО: движок для display:none возвращает Валидный нулевой бокс, а не false.
           Проверка «нет бокса» поэтому ничего не пропускала (в логе Test77: nobox=0),
           и всё, что сайт прячет — панели MDN, свёрнутые секции, шаблонные <template>-
           куски — рисовалось поверх страницы. Смотрим именно computed display. */
        const char *disp = style(n, "display");
        if (disp && !std::strcmp(disp, "none")) {
            ++stat_display_none;
            return;
        }
        const char *visibility = style(n, "visibility");
        const bool hidden = visibility && !std::strcmp(visibility, "hidden");
        if (hidden)
            ++stat_hidden;

        length_ctx lctx{text.size, 16.0f, c.width, c.height, static_cast<float>(canvas_width),
                        static_cast<float>(canvas_height)};
        float pad[4] = {resolve_len(style(n, "padding-top"), lctx),
                        resolve_len(style(n, "padding-right"), lctx),
                        resolve_len(style(n, "padding-bottom"), lctx),
                        resolve_len(style(n, "padding-left"), lctx)};
        /* border-width может быть ключевым словом — там свои масштабы */
        auto border_width = [&](const char *side) {
            char key[40];
            std::snprintf(key, sizeof(key), "border-%s-width", side);
            const char *raw = style(n, key);
            if (!raw)
                return 0.0f;
            if (!std::strcmp(raw, "thin")) return 1.0f;
            if (!std::strcmp(raw, "medium")) return 3.0f;
            if (!std::strcmp(raw, "thick")) return 5.0f;
            return resolve_len(raw, lctx);
        };
        float bwd[4] = {border_width("top"), border_width("right"), border_width("bottom"),
                        border_width("left")};
        const float bx = abs_x - pad[3] - bwd[3];
        const float by = abs_y - pad[0] - bwd[0];
        const float bw = c.width + pad[1] + pad[3] + bwd[1] + bwd[3];
        const float bh = c.height + pad[0] + pad[2] + bwd[0] + bwd[2];
        // An unpainted box can still extend the scrolling area.
        if (!fixed_subtree && bh > 0.0f) {
            float visible[4];
            if (!clip)
                flow_bottom = std::max(flow_bottom, by + bh);
            else if (bw > 0.0f &&
                     clips_intersect(bx, by, bw, bh, clip[0], clip[1], clip[2], clip[3], visible))
                flow_bottom = std::max(flow_bottom, visible[1] + visible[3]);
        }

        int next_layer = layer;
        const char *zraw = style(n, "z-index");
        if (is_absolute || is_fixed || is_sticky || is_relative) {
            if (zraw && *zraw && std::strcmp(zraw, "auto"))
                next_layer = std::clamp(std::atoi(zraw), -100000, 100000);
            else if (is_absolute || is_fixed || is_sticky)
                next_layer = std::max(layer, 1);  /* позиционированные без z-index — поверх потока */
        }

        if (!hidden) {
            /* фон элемента — по border box (как в CSS) */
            uint32_t background = style_color(n, "background-color", 0x00000000u);
            if (background)
                push_rect(n, bx, by, bw, bh, background, clip, next_layer, fixed_subtree);

            /* границы: четыре стороны отдельно, стили inset/outset/ridge пока как solid */
            static const char *sides[4] = {"top", "right", "bottom", "left"};
            for (int s = 0; s < 4; ++s) {
                if (bwd[s] <= 0.0f)
                    continue;
                char key[40];
                std::snprintf(key, sizeof(key), "border-%s-style", sides[s]);
                const char *bstyle = style(n, key);
                if (!bstyle || !std::strcmp(bstyle, "none") || !std::strcmp(bstyle, "hidden"))
                    continue;
                std::snprintf(key, sizeof(key), "border-%s-color", sides[s]);
                uint32_t color = style_color(n, key, 0xFF000000u);
                if (s == 0) push_rect(n, bx, by, bw, bwd[0], color, clip, next_layer, fixed_subtree);
                if (s == 2) push_rect(n, bx, by + bh - bwd[2], bw, bwd[2], color, clip, next_layer, fixed_subtree);
                if (s == 3) push_rect(n, bx, by, bwd[3], bh, color, clip, next_layer, fixed_subtree);
                if (s == 1) push_rect(n, bx + bw - bwd[1], by, bwd[1], bh, color, clip, next_layer, fixed_subtree);
            }
        }

        /* overflow: обрезаем потомков clip box (padding+content) в АБСОЛЮТНЫХ координатах */
        const float *child_clip = clip;
        float child_area[4];
        const char *overflow = style(n, "overflow");
        if (overflow && (std::strstr(overflow, "hidden") || std::strstr(overflow, "scroll") ||
                         std::strstr(overflow, "auto") || std::strstr(overflow, "clip"))) {
            const float px = abs_x - pad[3], py = abs_y - pad[0];
            const float pw = c.width + pad[1] + pad[3], ph = c.height + pad[0] + pad[2];
            if (!clip) {
                child_area[0] = px;
                child_area[1] = py;
                child_area[2] = pw;
                child_area[3] = ph;
            } else if (!clips_intersect(px, py, pw, ph, clip[0], clip[1], clip[2], clip[3], child_area)) {
                return;
            }
            child_clip = child_area;
        }

        auto it = picture_index.find(n);
        if (it != picture_index.end() && !hidden && it->second >= 0 &&
            it->second < static_cast<int>(pictures.size()) && pictures[it->second].image.pixels) {
            const auto &image = pictures[it->second].image;
            const char *fit = style(n, "object-fit");
            float w = c.width, h = c.height;
            if (fit && strcmp(fit, "fill") && image.width && image.height && w > 0 && h > 0) {
                const float fit_x = w / image.width, fit_y = h / image.height;
                float scale = std::min(fit_x, fit_y);
                if (!strcmp(fit, "cover"))
                    scale = std::max(fit_x, fit_y);
                else if (!strcmp(fit, "none"))
                    scale = 1.f;
                else if (!strcmp(fit, "scale-down"))
                    scale = std::min(scale, 1.f);
                w = image.width * scale;
                h = image.height * scale;
            }
            float image_clip[4] = {abs_x, abs_y, c.width, c.height};
            if (!child_clip || clips_intersect(abs_x, abs_y, c.width, c.height,
                                               child_clip[0], child_clip[1], child_clip[2], child_clip[3], image_clip))
                push_image(it->second, abs_x + (c.width - w) * 0.5f, abs_y + (c.height - h) * 0.5f,
                           w, h, image_clip, next_layer, fixed_subtree);
        }

        const auto *control = static_cast<const node_ref *>(hl_node_get_userdata(n));
        if (!hidden && control && control->tag == "option" &&
            lxb_dom_element_has_attribute(lxb_dom_interface_element(control->dom),
                reinterpret_cast<const lxb_char_t *>("selected"), 8)) {
            push_rect(n, abs_x, abs_y, c.width, c.height,
                      0x403B82F6u, child_clip, next_layer, fixed_subtree);
        }
        if (!hidden && control && (control->tag == "input" || control->tag == "textarea" ||
            control->tag == "select") && c.width > 0 && c.height > 0) {
            const bool textarea = control->tag == "textarea";
            const std::string type = textarea ? "" : attribute(control->dom, "type");
            const bool button = type == "submit" || type == "reset" || type == "button";
            const bool select = control->tag == "select" &&
                !lxb_dom_element_has_attribute(lxb_dom_interface_element(control->dom),
                    reinterpret_cast<const lxb_char_t *>("multiple"), 8);
            if ((type == "checkbox" || type == "radio") &&
                lxb_dom_element_has_attribute(lxb_dom_interface_element(control->dom),
                    reinterpret_cast<const lxb_char_t *>("checked"), 7)) {
                const float mark = std::min(c.width, c.height) * 0.60f;
                push_rect(n, abs_x + (c.width - mark) * 0.5f, abs_y + (c.height - mark) * 0.5f,
                          mark, mark, text.color, child_clip, next_layer, fixed_subtree);
            }
            if (button || select || (type.empty() && control->tag != "select") || type == "text" || type == "search" ||
                type == "email" || type == "url" || type == "tel" || type == "password" ||
                type == "number") {
                std::string label;
                if (select) {
                    if (auto *option = form_selected_option(control->dom))
                        label = text_of(option);
                } else {
                    label = textarea ? text_of(control->dom) : attribute(control->dom, "value");
                }
                text_ctx label_style = text;
                if (type == "password" && !label.empty())
                    label.assign(std::min<size_t>(label.size(), 64), '*');
                else if (label.empty() && (type == "submit" || type == "reset"))
                    label = type == "submit" ? "Submit" : "Reset";
                else if (label.empty() && !button) {
                    label = attribute(control->dom, "placeholder");
                    label_style.color = (label_style.color & 0x00FFFFFFu) | 0x99000000u;
                }
                float field_clip[4] = {abs_x, abs_y, c.width, c.height};
                if (!label.empty() && (!child_clip || clips_intersect(abs_x, abs_y, c.width, c.height,
                    child_clip[0], child_clip[1], child_clip[2], child_clip[3], field_clip))) {
                    hl_text_run run{};
                    run.x = 2.0f;
                    run.height = std::min(c.height, text.size * 1.2f);
                    run.y = (c.height - run.height) * 0.5f;
                    run.width = c.width;
                    run.text = label.c_str();
                    run.text_len = label.size();
                    push_text(n, run, abs_x, abs_y, field_clip, next_layer, label_style, fixed_subtree);
                }
            }
        }

        size_t runs = hl_node_text_run_count(n);
        for (size_t i = 0; i < runs && i < 4096 && !hidden; ++i) {
            hl_text_run run{};
            if (hl_node_get_text_run(n, i, &run))
                push_text(n, run, abs_x, abs_y, child_clip, next_layer, text, fixed_subtree);
        }

        /* высоту документа считает note_depth() в пикселях поверхности */

        for (size_t i = 0; i < hl_node_child_count(n); ++i) {
            hl_node *child = hl_node_child_at(n, i);
            if (child)
                collect(child, child_clip, next_layer, depth + 1, abs_x, abs_y, text, fixed_subtree, fixed_containing_block);
        }
    }

    void sort_items()
    {
        std::sort(items.begin(), items.end(), [](const paint_item &a, const paint_item &b) {
            if (a.layer != b.layer)
                return a.layer < b.layer;
            return a.sequence < b.sequence;
        });
        paint_blocks.clear();
        for (size_t i = 0; i < items.size(); ++i) {
            if (i % paint_block_size == 0)
                paint_blocks.push_back({INT_MAX, INT_MIN, false});
            const paint_item &item = items[i];
            auto &block = paint_blocks.back();
            const int y = static_cast<int>(item.y);
            int h = static_cast<int>(item.h + 0.5f);
            if (item.kind == item_text && h <= 0)
                h = static_cast<int>(item.size * 1.4f);
            block.top = std::min(block.top, y);
            block.bottom = std::max(block.bottom, y + h);
            block.fixed |= item.fixed;
        }
    }

    hl_node *hit_at(unsigned x, unsigned y)
    {
        if (x >= static_cast<unsigned>(canvas_width) || y >= static_cast<unsigned>(canvas_height))
            return nullptr;
        return hl_document_hit_test_viewport(doc, x / display_scale, y / display_scale,
                                             0.0f, scroll / display_scale);
    }

    /* ---------- растер в канвас ---------- */

    static uint32_t blend(uint32_t dst, uint32_t src, unsigned coverage)
    {
        if (coverage >= 255)
            return 0xff000000u | (src & 0x00ffffffu);
        unsigned a = coverage, b = 255 - a;
        unsigned r = (((dst >> 16) & 255) * b + ((src >> 16) & 255) * a) / 255;
        unsigned g = (((dst >> 8) & 255) * b + ((src >> 8) & 255) * a) / 255;
        unsigned bl = ((dst & 255) * b + (src & 255) * a) / 255;
        unsigned alpha = a + ((dst >> 24) * b) / 255;
        return (alpha << 24) | (r << 16) | (g << 8) | bl;
    }

    void fill_rect(int x, int y, int w, int h, uint32_t color)
    {
        int x0 = std::max(0, x), y0 = std::max(0, y);
        int x1 = std::min(canvas_width, x + w), y1 = std::min(canvas_height, y + h);
        unsigned alpha = color >> 24;
        for (int row = y0; row < y1; ++row) {
            uint32_t *line = canvas + static_cast<size_t>(row) * canvas_width;
            if (alpha >= 255)
                std::fill(line + x0, line + x1, 0xff000000u | (color & 0x00ffffffu));
            else if (alpha)
                for (int col = x0; col < x1; ++col)
                    line[col] = blend(line[col], color, alpha);
        }
    }

    void clip_fill(int x, int y, int w, int h, uint32_t color, int ix0, int iy0, int ix1, int iy1)
    {
        int x0 = std::max(ix0, x), y0 = std::max(iy0, y);
        int x1 = std::min(ix1, x + w), y1 = std::min(iy1, y + h);
        if (x1 <= x0 || y1 <= y0)
            return;
        unsigned alpha = color >> 24;
        for (int row = y0; row < y1; ++row) {
            uint32_t *line = canvas + static_cast<size_t>(row) * canvas_width;
            if (alpha >= 255)
                std::fill(line + x0, line + x1, 0xff000000u | (color & 0x00ffffffu));
            else if (alpha)
                for (int col = x0; col < x1; ++col)
                    line[col] = blend(line[col], color, alpha);
        }
    }

    const glyph *glyph_for(int face, unsigned index, int size)
    {
        if (face < 0 || !faces[face].ready || size < 4 || size > 128)
            return nullptr;
        if (glyph *cached = glyphs.find(face, size, static_cast<int>(index)))
            return cached;
        ++glyphs.misses;
        int x0, y0, x1, y1;
        stbtt_GetGlyphBitmapBox(&faces[face].info, static_cast<int>(index), scale_for(face, size),
                                    scale_for(face, size), &x0, &y0, &x1, &y1);
        int w = x1 - x0, h = y1 - y0;
        if (w <= 0 || h <= 0 || w > 256 || h > 256) {
            glyph *blank = glyphs.reserve(face, size, static_cast<int>(index), 0);
            if (blank) {
                blank->w = blank->h = 0;
                blank->xoff = blank->yoff = 0;
            }
            return blank;
        }
        glyph *slot = glyphs.reserve(face, size, static_cast<int>(index), static_cast<size_t>(w) * h);
        if (!slot)
            return nullptr;
        slot->w = w; slot->h = h; slot->xoff = x0; slot->yoff = y0;
        stbtt_MakeGlyphBitmapSubpixel(&faces[face].info, slot->coverage.data(), w, h, w,
                                          scale_for(face, size), scale_for(face, size), 0.0f, 0.0f,
                                          static_cast<int>(index));
        return slot;
    }

    void draw_text(const paint_item &item, int ix0, int iy0, int ix1, int iy1, int off)
    {
        int size = std::max(4, std::min(128, static_cast<int>(item.size + 0.5f)));
        if (item.face < 0 || !faces[item.face].ready)
            return;
        int ascent_pixels = static_cast<int>(faces[item.face].ascent * scale_for(item.face, size) + 0.5f);
        int baseline = static_cast<int>(item.y) - off + ascent_pixels;
        float pen_x = item.x;
        const auto paint_glyph = [&](const glyph &g, int gx, int gy) {
            for (int row = 0; row < g.h; ++row) {
                int py = gy + row;
                if (py < iy0 || py >= iy1 || py >= canvas_height || py < 0)
                    continue;
                const unsigned char *src = g.coverage.data() + static_cast<size_t>(row) * g.w;
                uint32_t *dst = canvas + static_cast<size_t>(py) * canvas_width;
                for (int col = 0; col < g.w; ++col) {
                    unsigned coverage = src[col];
                    if (!coverage)
                        continue;
                    int px = gx + col;
                    if (px < ix0 || px >= ix1 || px >= canvas_width || px < 0)
                        continue;
                    unsigned alpha = (coverage * (item.color >> 24 ? item.color >> 24 : 255u)) / 255u;
                    dst[px] = blend(dst[px], item.color, alpha);
                }
            }
        };
#ifdef XB360_HARFBUZZ
        std::vector<shaped_glyph> shaped;
        if (shape_run(item.face, item.text.data(), item.text.size(), shaped)) {
            const float scale = scale_for(item.face, item.size);
            for (const auto &entry : shaped) {
                if (const glyph *g = glyph_for(item.face, entry.index, size))
                    paint_glyph(*g, static_cast<int>(std::round(pen_x + entry.x * scale)) + g->xoff,
                                baseline - static_cast<int>(std::round(entry.y * scale)) + g->yoff);
                pen_x += entry.advance * scale;
            }
        } else
#endif
        {
            unsigned previous = 0;
            int previous_face = -1;
            const char *at = item.text.c_str(), *end = at + item.text.size();
            while (at < end) {
                unsigned cp = decode_utf8(at, end);
                if (cp == '\n' || cp == '\t')
                    cp = ' ';
                if (cp < 32)
                    continue;
                const int face = face_for_codepoint(item.face, cp);
                if (previous_face == face)
                    pen_x += kern(face, previous, cp, item.size);
                previous_face = face;
                previous = cp;
                const auto index = static_cast<unsigned>(stbtt_FindGlyphIndex(&faces[face].info, cp));
                if (const glyph *g = glyph_for(face, index, size))
                    paint_glyph(*g, static_cast<int>(std::round(pen_x)) + g->xoff, baseline + g->yoff);
                pen_x += advance(face, cp, item.size);
            }
        }
        if (item.underline)
            clip_fill(static_cast<int>(item.x), baseline + 2, static_cast<int>(item.w), 1,
                      item.color, ix0, iy0, ix1, iy1);
    }

    void draw_image(const paint_item &item, int ix0, int iy0, int ix1, int iy1, int off)
    {
        if (item.picture < 0 || item.picture >= static_cast<int>(pictures.size()))
            return;
        const browser_image &src = pictures[item.picture].image;
        if (!src.pixels || !src.width || !src.height)
            return;
        int x = static_cast<int>(item.x), y = static_cast<int>(item.y) - off;
        int w = static_cast<int>(item.w + 0.5f), h = static_cast<int>(item.h + 0.5f);
        if (w <= 0 || h <= 0)
            return;
        int x0 = std::max(ix0, x), y0 = std::max(iy0, y);
        int x1 = std::min(ix1, x + w), y1 = std::min(iy1, y + h);
        /* При увеличении (zoom > 1) берём билинейную интерполяцию: nearest даёт
         * «кирпичи», а это как раз то, что видно на скриншотах масштабированных картинок. */
        const bool smooth = w > static_cast<int>(src.width) || h > static_cast<int>(src.height);
        for (int row = y0; row < y1; ++row) {
            uint32_t *dst = canvas + static_cast<size_t>(row) * canvas_width;
            if (!smooth) {
                unsigned sy = static_cast<unsigned>((static_cast<long long>(row - y) * src.height) / h);
                if (sy >= src.height) sy = src.height - 1;
                const uint32_t *srcline = src.pixels + static_cast<size_t>(sy) * src.width;
                for (int col = x0; col < x1; ++col) {
                    unsigned sx = static_cast<unsigned>((static_cast<long long>(col - x) * src.width) / w);
                    if (sx >= src.width) sx = src.width - 1;
                    uint32_t pixel = srcline[sx];
                    unsigned alpha = pixel >> 24;
                    if (alpha >= 255) dst[col] = pixel;
                    else if (alpha) dst[col] = blend(dst[col], pixel, alpha);
                }
                continue;
            }
            const float fy = (row - y + 0.5f) * src.height / h - 0.5f;
            int sy0 = static_cast<int>(std::floor(fy));
            const float ty = fy - sy0;
            if (sy0 < 0) { sy0 = 0; }
            if (sy0 > static_cast<int>(src.height) - 1) sy0 = static_cast<int>(src.height) - 1;
            const int sy1 = std::min(sy0 + 1, static_cast<int>(src.height) - 1);
            for (int col = x0; col < x1; ++col) {
                const float fx = (col - x + 0.5f) * src.width / w - 0.5f;
                int sx0 = static_cast<int>(std::floor(fx));
                const float tx = fx - sx0;
                if (sx0 < 0) { sx0 = 0; }
                if (sx0 > static_cast<int>(src.width) - 1) sx0 = static_cast<int>(src.width) - 1;
                const int sx1 = std::min(sx0 + 1, static_cast<int>(src.width) - 1);
                const uint32_t *r0 = src.pixels + static_cast<size_t>(sy0) * src.width;
                const uint32_t *r1 = src.pixels + static_cast<size_t>(sy1) * src.width;
                auto lerp4 = [](uint32_t a, uint32_t b, float k) {
                    const unsigned w1 = static_cast<unsigned>(k * 256.0f);   /* 0..256 */
                    const unsigned w0 = 256u - w1;
                    const unsigned aa = ((a >> 24) * w0 + (b >> 24) * w1) >> 8;
                    const unsigned ar = (((a >> 16) & 255u) * w0 + ((b >> 16) & 255u) * w1) >> 8;
                    const unsigned ag = (((a >> 8) & 255u) * w0 + ((b >> 8) & 255u) * w1) >> 8;
                    const unsigned ab = ((a & 255u) * w0 + (b & 255u) * w1) >> 8;
                    return (aa << 24) | (ar << 16) | (ag << 8) | ab;
                };
                const uint32_t top = lerp4(r0[sx0], r0[sx1], tx);
                const uint32_t bottom = lerp4(r1[sx0], r1[sx1], tx);
                const uint32_t pixel = lerp4(top, bottom, ty);
                const unsigned alpha = pixel >> 24;
                if (alpha >= 255) dst[col] = pixel;
                else if (alpha) dst[col] = blend(dst[col], pixel, alpha);
            }
        }
    }

    void paint_range(size_t begin, size_t end)
    {
        for (size_t i = begin; i < end; ++i) {
            const auto &block = paint_blocks[i / paint_block_size];
            if (!block.fixed && (block.bottom <= scroll || block.top - scroll >= canvas_height)) {
                const size_t next = std::min(end, (i / paint_block_size + 1) * paint_block_size);
                items_culled += next - i;
                i = next - 1;
                continue;
            }
            const paint_item &item = items[i];
            /* position:fixed живёт во вьюпорте и скроллом не сдвигается */
            const int off = item.fixed ? 0 : scroll;
            int sx = static_cast<int>(item.x);
            int sy = static_cast<int>(item.y) - off;
            int sw = static_cast<int>(item.w + 0.5f);
            int sh = static_cast<int>(item.h + 0.5f);
            if (item.kind == item_text && sh <= 0)
                sh = static_cast<int>(item.size * 1.4f);
            if (sx >= canvas_width || sy >= canvas_height || sx + sw <= 0 || sy + sh <= 0) {
                ++items_culled;
                continue;
            }
            int ix0 = std::max(0, static_cast<int>(item.cx));
            int iy0 = std::max(0, static_cast<int>(item.cy) - off);
            int ix1 = std::min(canvas_width, static_cast<int>(item.cx + item.cw));
            int iy1 = std::min(canvas_height, static_cast<int>(item.cy + item.ch) - off);
            if (ix1 <= ix0 || iy1 <= iy0) { ++items_culled; continue; }
            switch (item.kind) {
                case item_rect: clip_fill(sx, sy, sw, sh, item.color, ix0, iy0, ix1, iy1); break;
                case item_text: draw_text(item, ix0, iy0, ix1, iy1, off); break;
                case item_image: draw_image(item, ix0, iy0, ix1, iy1, off); break;
                default: break;
            }
            ++items_drawn;
        }
    }

#ifdef XB360_LAYOUT_HTMLAYOUT
    void init_composite_layers()
    {
        // Only a contiguous topmost suffix may be separated without
        // changing the order of overlapping fixed and scrolling items.
        overlay_begin = items.size();
        while (overlay_begin && items[overlay_begin - 1].fixed)
            --overlay_begin;
        const size_t pixels = static_cast<size_t>(canvas_width) * canvas_height;
        constexpr size_t layer_budget = 8 * 1024 * 1024;
        if (overlay_begin == items.size() || pixels > layer_budget / (2 * sizeof(uint32_t)))
            return;
        if (!layer_memory.reserve(pixels * 2 * sizeof(uint32_t)))
            return;
        try {
            composite_base.resize(pixels);
            composite_overlay.resize(pixels);
        } catch (...) {
            std::vector<uint32_t>().swap(composite_base);
            std::vector<uint32_t>().swap(composite_overlay);
            layer_memory.release();
            return;
        }
        base_image.pixels = composite_base.data();
        overlay_image.pixels = composite_overlay.data();
        base_image.width = overlay_image.width = canvas_width;
        base_image.height = overlay_image.height = canvas_height;
        browser_image_new_generation(&base_image);
        browser_image_new_generation(&overlay_image);
        log("layout: Xenos layers base+fixed pixels=%zu", pixels);
    }
#endif

    void paint()
    {
        if (!canvas)
            return;
        const size_t pixels = static_cast<size_t>(canvas_width) * canvas_height;
        items_drawn = 0;
        items_culled = 0;
#ifdef XB360_LAYOUT_HTMLAYOUT
        if (base_image.pixels) {
            if (overlay_dirty) {
                uint32_t *output = canvas;
                canvas = composite_overlay.data();
                std::fill(composite_overlay.begin(), composite_overlay.end(), 0u);
                try {
                    paint_range(overlay_begin, items.size());
                } catch (...) {
                    canvas = output;
                    throw;
                }
                canvas = output;
                overlay_dirty = false;
            }
            std::fill(canvas, canvas + pixels, canvas_background);
            paint_range(0, overlay_begin);
            std::copy(canvas, canvas + pixels, composite_base.begin());
            ++base_image.revision;
            // Keep the CPU image byte-for-byte equivalent on allocation/fence
            // failure. The presentation path normally consumes the two layers.
            paint_range(overlay_begin, items.size());
            return;
        }
#endif
        std::fill(canvas, canvas + pixels, canvas_background);
        paint_range(0, items.size());
    }

    unsigned sequence = 0;
    /* диагностика: где именно теряется текст (счётчики выводятся одной строкой) */
    unsigned stat_runs = 0, stat_run_pushed = 0, stat_run_no_text = 0, stat_run_empty = 0;
    unsigned stat_run_no_width = 0, stat_run_clip_empty = 0, stat_hidden = 0, stat_nobox = 0;
    unsigned stat_display_none = 0;   /* сколько поддеревьев отсечено по display:none */
};

/* callbacks для C API */
float cb_measure(void *ud, const char *text, size_t length, const char *family, float size, const char *weight)
{
    return static_cast<engine *>(ud)->measure(text, length, family, size, weight);
}
float cb_line(void *ud, const char *family, float size, const char *weight)
{
    return static_cast<engine *>(ud)->line_height(family, size, weight);
}
float cb_ascent(void *ud, const char *family, float size, const char *weight)
{
    return static_cast<engine *>(ud)->ascent(family, size, weight);
}

} // namespace

/* ============================ ПУБЛИЧНЫЙ API ============================ */
/* Совпадает с layout_litehtml.h: console.c не знает, какой движок за спиной. */

extern "C" void browser_layout_set_logger(browser_layout_logger logger)
{
    g_logger = logger;
}

/* Масштаб страницы для всех последующих загрузок: 100 = 1 CSS px на пиксель
 * поверхности (на телевизоре нечитаемо), 150 по умолчанию при 720p. */
extern "C" void browser_layout_set_zoom_percent(unsigned percent)
{
    g_zoom_percent = percent < 100u ? 100u : (percent > 300u ? 300u : percent);
    log("layout: zoom percent=%u", g_zoom_percent);
}

extern "C" unsigned browser_layout_zoom_percent(void)
{
    return g_zoom_percent;
}

extern "C" struct browser_layout *browser_layout_open_viewport(const char *html, size_t length, const char *url,
                                                              layout_resource load_css, layout_resource load_image,
                                                              unsigned width, unsigned height,
                                                              struct browser_image *image)
{
    if (!html || !length || length > static_cast<size_t>(page_limit)) {
        log("layout: rejected bytes=%zu limit=%d", length, page_limit);
        return nullptr;
    }
    const clock::time_point stage_started = clock::now();
    engine *e = nullptr;
    try {
        e = new engine();
        /* Поверхность = то, что реально выводит приставка: до 1280x1024 (4:3 и 5:4).
         * Страница занимает ВЕСЬ экран, а не 1220x664 внутри рамки. */
        e->canvas_width = std::clamp(static_cast<int>(width), 320, 1280);
        e->canvas_height = std::clamp(static_cast<int>(height), 180, 1024);
        e->load = load_css;
        e->fetch_image = load_image;
        e->base = url ? url : "";
        e->zoom = zoom_from_percent();
        /* Вектор растеризуем сразу под конечный размер экрана. */
        browser_image_set_svg_scale(1.5f * e->zoom);

        /* Шрифты — один раз на процесс (см. font_set выше). */
        if (!ensure_fonts()) {
            log("layout: failed font=reader.ttf");
            delete e;
            return nullptr;
        }
        e->faces = g_fonts.faces;
        e->glyphs.init(16384, 12u * 1024 * 1024);

        e->dom = lxb_html_document_create();
        if (!e->dom) { delete e; return nullptr; }
        if (lxb_html_document_parse(e->dom, reinterpret_cast<const lxb_char_t *>(html), length) != LXB_STATUS_OK) {
            log("layout: failed lexbor parse bytes=%zu", length);
            lxb_html_document_destroy(e->dom);
            e->dom = nullptr;
            delete e;
            return nullptr;
        }
        log("layout: dom bytes=%zu ms=%u", length, ms_since(stage_started));

        e->doc = hl_document_create();
        if (!e->doc) { lxb_html_document_destroy(e->dom); e->dom = nullptr; delete e; return nullptr; }
        hl_document_add_ua_stylesheet(e->doc);
        hl_document_add_stylesheet(e->doc,
            "select[multiple] { display: inline-block; }"
            "select[multiple] option, select[multiple] optgroup { display: block; }");

        const clock::time_point tree_started = clock::now();
        e->build_tree(nullptr, lxb_dom_interface_node(e->dom), e->base);
        log("layout: tree nodes=%u elements=%u css=%u/%zu images=%u/%u ms=%u", e->nodes,
            static_cast<unsigned>(e->refs.size()), e->stylesheets, e->css_bytes, e->images_decoded,
            e->images_requested, ms_since(tree_started));
        /* из чего сложился обход: сеть+декод картинок обычно и есть главный виновник */
        log("layout: walk text=%u attr=%u image=%u api=%u ms, live-картинок=%u",
            e->walk_text_ms, e->walk_attr_ms, e->walk_image_ms, e->walk_api_ms, e->walk_images_live);

        for (size_t i = 0; i < e->css_texts.size(); ++i)
            hl_document_add_stylesheet(e->doc, e->css_texts[i].c_str());

        hl_text_metrics metrics = {cb_measure, cb_line, cb_ascent, e};
        log("layout: css loaded=%u skipped=%u bytes=%zu", e->stylesheets, e->css_skipped, e->css_bytes);
        const clock::time_point layout_started = clock::now();
        const float vp_w = static_cast<float>(e->canvas_width);
        const float vp_h = static_cast<float>(e->canvas_height);
        hl_document_layout(e->doc, vp_w, vp_h, &metrics);
        hl_document_apply_overflow_clipping(e->doc);
        // An opaque HTML root background paints the canvas. With a transparent
        // root, the HTML body can supply it instead.
        if (hl_node *root = hl_document_get_root(e->doc)) {
            uint32_t bg = e->style_color(root, "background-color", 0);
            if (!(bg >> 24)) {
                for (size_t i = 0; i < hl_node_child_count(root); ++i) {
                    hl_node *child = hl_node_child_at(root, i);
                    auto *ref = child ? static_cast<node_ref *>(hl_node_get_userdata(child)) : nullptr;
                    if (ref && ref->tag == "body") {
                        const char *display = e->style(child, "display");
                        if (!display || std::strcmp(display, "none"))
                            bg = e->style_color(child, "background-color", 0);
                        break;
                    }
                }
            }
            if ((bg >> 24) == 255)
                e->canvas_background = bg;
        }
        const unsigned layout_ms = ms_since(layout_started);

        const clock::time_point list_started = clock::now();
        float root_clip[4] = {0.0f, 0.0f, 1e6f, 1e6f};
        engine::text_ctx initial;
        e->collect(hl_document_get_root(e->doc), root_clip, 0, 0, 0.0f, 0.0f, initial, false, false);
        if (e->items.empty()) {
            log("layout: no paintable content, falling back to page status or text");
            browser_layout_close(reinterpret_cast<struct browser_layout *>(e));
            return nullptr;
        }
        e->apply_fit_scale();               /* сжатие под ширину экрана до сортировки и растера */
        e->sort_items();
#ifdef XB360_LAYOUT_HTMLAYOUT
        e->init_composite_layers();
#endif
        log("layout: list items=%zu height=%d ms=%u", e->items.size(), e->content_height, ms_since(list_started));
        log("layout: text runs=%u pushed=%u no-text=%u empty=%u no-width=%u clip-empty=%u hidden=%u nobox=%u display-none=%u",
            e->stat_runs, e->stat_run_pushed, e->stat_run_no_text, e->stat_run_empty, e->stat_run_no_width,
            e->stat_run_clip_empty, e->stat_hidden, e->stat_nobox, e->stat_display_none);

        e->canvas = static_cast<uint32_t *>(std::malloc(static_cast<size_t>(e->canvas_width) * e->canvas_height * 4));
        if (!e->canvas) {
            log("layout: failed canvas alloc %d x %d", e->canvas_width, e->canvas_height);
            delete e;
            return nullptr;
        }
        if (image) {
            browser_image_release(image);
            image->pixels = e->canvas;
            image->width = image->source_width = e->canvas_width;
            image->height = image->source_height = e->canvas_height;
            browser_image_new_generation(image);
        } else {
            /* нет владельца канваса — иначе утечка на 3 МБ */
            std::free(e->canvas);
            e->canvas = nullptr;
        }
        const clock::time_point paint_started = clock::now();
        e->paint();
        if (image)
            ++image->revision;
        log("layout: parse ms=%u bytes=%zu", layout_ms, length);
        log("layout: render ms=%u", ms_since(list_started));
        log("layout: paint ms=%u drawn=%u culled=%u", ms_since(paint_started), e->items_drawn, e->items_culled);
        log("layout: done ms=%u canvas=%dx%d decoded=%u css=%u", ms_since(stage_started), e->canvas_width,
            e->canvas_height, e->images_decoded, e->stylesheets);
        log("layout: images requested=%u decoded=%u fetch_failed=%u decode_failed=%u skipped=%u drawn=%u culled=%u",
            e->images_requested, e->images_decoded, e->images_failed, 0u, e->images_skipped, e->items_drawn,
            e->items_culled);
        if (std::getenv("HL_DUMP")) {
            /* отладка на хосте: первые элементы по Y — видно, где начинается текст */
            std::vector<const paint_item *> top;
            for (const auto &item : e->items)
                top.push_back(&item);
            std::stable_sort(top.begin(), top.end(), [](const paint_item *a, const paint_item *b) {
                return a->y != b->y ? a->y < b->y : a->x < b->x;
            });
            if (const char *window = std::getenv("HL_WINDOW")) {
                /* HL_WINDOW="100:300" — печать текста только в этом коридоре Y */
                float lo = 0.0f, hi = 1e9f;
                std::sscanf(window, "%f:%f", &lo, &hi);
                unsigned printed = 0;
                for (const paint_item *item : top) {
                    if (item->kind != item_text || item->y < lo || item->y > hi)
                        continue;
                    log("window: y=%.0f x=%.0f size=%.1f face=%d color=%08x '%.70s'",
                        item->y, item->x, item->size, item->face, item->color, item->text.c_str());
                    if (++printed >= 200000)
                        break;
                }
            }
            unsigned shown = 0;
            for (auto it = top.rbegin(); it != top.rend() && std::getenv("HL_DEEP"); ++it) {
                const paint_item *item = *it;
                if (item->kind != item_text)
                    continue;
                log("deep-item: y=%.0f x=%.0f size=%.1f layer=%d fixed=%d '%.60s'",
                    item->y, item->x, item->size, item->layer, item->fixed ? 1 : 0, item->text.c_str());
                if (++shown >= 10)
                    break;
            }
            shown = 0;
            for (const paint_item *item : top) {
                if (item->kind != item_text)
                    continue;
                if (++shown > 40)
                    break;
                log("dump: y=%.0f x=%.0f w=%.0f size=%.1f face=%d color=%08x '%.40s'", item->y, item->x,
                    item->w, item->size, item->face, item->color, item->text.c_str());
            }
            if (std::getenv("HL_DEEP")) {
                /* самые глубокие боксы обычного потока — кто раздувает документ */
                std::vector<hl_node *> stack;
                if (hl_node *root = hl_document_get_root(e->doc))
                    stack.push_back(root);
                unsigned printed = 0, walked = 0;
                while (!stack.empty() && printed < 14) {
                    hl_node *n = stack.back();
                    stack.pop_back();
                    if (++walked > 200000)
                        break;
                    hl_box b;
                    node_ref *ref = static_cast<node_ref *>(hl_node_get_userdata(n));
                    if (hl_node_get_box(n, &b)) {
                        const char *pos = hl_node_get_style(n, "position");
                        const char *hgt = hl_node_get_style(n, "height");
                        const float bottom = b.content_rect.y + b.content_rect.height;
                        if (!hl_node_is_text(n) && bottom > 12000.0f &&
                            (!pos || !std::strcmp(pos, "static"))) {
                            log("deep: %s y=%.0f h=%.0f bottom=%.0f height=%s overflow=%s",
                                ref ? ref->tag.c_str() : "?", b.content_rect.y, b.content_rect.height,
                                bottom, hgt ? hgt : "-",
                                hl_node_get_style(n, "overflow") ? hl_node_get_style(n, "overflow") : "-");
                            ++printed;
                        }
                    }
                    for (size_t i = 0; i < hl_node_child_count(n); ++i)
                        if (hl_node *c = hl_node_child_at(n, i))
                            stack.push_back(c);
                }
            }
            if (const char *needle = std::getenv("HL_FIND")) {
                /* HL_FIND="language-switcher" — показать computed-стилы узлов,
                 * чей id/class содержит эту строку (разбор «почему панель видно») */
                std::vector<hl_node *> stack;
                if (hl_node *root = hl_document_get_root(e->doc))
                    stack.push_back(root);
                unsigned walked = 0, shown = 0;
                while (!stack.empty() && shown < 12) {
                    hl_node *n = stack.back();
                    stack.pop_back();
                    if (++walked > 120000)
                        break;
                    node_ref *ref = static_cast<node_ref *>(hl_node_get_userdata(n));
                    if (ref && ref->dom) {
                        const std::string id = e->attribute(ref->dom, "id");
                        const std::string cls = e->attribute(ref->dom, "class");
                        if (id.find(needle) != std::string::npos || cls.find(needle) != std::string::npos) {
                            hl_box b{};
                            hl_node_get_box(n, &b);
                            log("find: <%s> id=%.40s class=%.40s display=%s visibility=%s box=(%.0f,%.0f)%.0fx%.0f font-size=%s color=%s",
                                ref ? ref->tag.c_str() : "?", id.c_str(), cls.c_str(),
                                hl_node_get_style(n, "display") ? hl_node_get_style(n, "display") : "-",
                                hl_node_get_style(n, "visibility") ? hl_node_get_style(n, "visibility") : "-",
                                b.content_rect.x, b.content_rect.y, b.content_rect.width, b.content_rect.height,
                                hl_node_get_style(n, "font-size") ? hl_node_get_style(n, "font-size") : "-",
                                hl_node_get_style(n, "color") ? hl_node_get_style(n, "color") : "-");
                            /* цепочка font-size вверх: видно, на кого умножается em */
                            std::string chain;
                            for (hl_node *p = n; p && chain.size() < 300; p = hl_node_parent(p)) {
                                node_ref *pr = static_cast<node_ref *>(hl_node_get_userdata(p));
                                chain = (pr ? pr->tag : std::string("?")) + ":" +
                                        std::string(hl_node_get_style(p, "font-size") ? hl_node_get_style(p, "font-size") : "-") +
                                        " < " + chain;
                            }
                            log("chain: %.240s", chain.c_str());
                            ++shown;
                        }
                    }
                    for (size_t i = 0; i < hl_node_child_count(n); ++i)
                        if (hl_node *c = hl_node_child_at(n, i))
                            stack.push_back(c);
                }
            }
            if (std::getenv("HL_DUMP_STYLE")) {
                /* сырые computed-строки: в каких единицах движок отдаёт font-size */
                unsigned walked = 0;
                std::vector<hl_node *> stack;
                if (hl_node *root = hl_document_get_root(e->doc))
                    stack.push_back(root);
                while (!stack.empty() && walked < 40) {
                    hl_node *n = stack.back();
                    stack.pop_back();
                    ++walked;
                    node_ref *ref = static_cast<node_ref *>(hl_node_get_userdata(n));
                    const char *fs = hl_node_get_style(n, "font-size");
                    const char *cc = hl_node_get_style(n, "color");
                    const char *ff = hl_node_get_style(n, "font-family");
                    log("style: %s font-size=%s color=%s font-family=%.40s",
                        ref ? ref->tag.c_str() : (hl_node_is_text(n) ? "#text" : "?"),
                        fs ? fs : "-", cc ? cc : "-", ff ? ff : "-");
                    for (size_t i = 0; i < hl_node_child_count(n); ++i)
                        if (hl_node *c = hl_node_child_at(n, i))
                            stack.push_back(c);
                }
            }
        }
        return reinterpret_cast<struct browser_layout *>(e);
    } catch (...) {
        log("layout: failed with exception after %u ms", ms_since(stage_started));
        delete e;
        return nullptr;
    }
}

extern "C" struct browser_layout *browser_layout_open(const char *html, size_t length, const char *url,
                                                     layout_resource load_css, layout_resource load_image,
                                                     struct browser_image *image)
{
    return browser_layout_open_viewport(html, length, url, load_css, load_image, 600, 360, image);
}

extern "C" void browser_layout_close(struct browser_layout *layout)
{
    engine *e = reinterpret_cast<engine *>(layout);
    if (!e)
        return;
    try {
        /* Канвас принадлежит browser_image: его освободит console.c через
         * browser_image_release(&nav->image) сразу после close(). Здесь — только
         * движок, DOM и картинки страницы. */
        if (e->doc)
            hl_document_destroy(e->doc);
        for (auto &slot : e->pictures)
            browser_image_release(&slot.image);
        if (e->dom)
            lxb_html_document_destroy(e->dom);
    } catch (...) {
        log("layout: failed while closing");
    }
    delete e;
}

#ifdef XB360_LAYOUT_HTMLAYOUT
extern "C" bool browser_layout_composite_layers(const struct browser_layout *layout,
                                                const struct browser_image **base,
                                                const struct browser_image **overlay)
{
    const auto *e = reinterpret_cast<const engine *>(layout);
    if (!e || !base || !overlay || !e->base_image.pixels || e->overlay_dirty)
        return false;
    *base = &e->base_image;
    *overlay = &e->overlay_image;
    return true;
}
#endif

extern "C" bool browser_layout_scroll(struct browser_layout *layout, int delta, struct browser_image *image)
{
    engine *e = reinterpret_cast<engine *>(layout);
    if (!e || !e->canvas)
        return false;
    try {
        int limit = std::clamp(e->content_height - e->canvas_height, 0, scroll_limit);
        int next = std::clamp(e->scroll + delta, 0, limit);
        if (next == e->scroll)
            return false;
        const clock::time_point started = clock::now();
        e->scroll = next;
        e->paint();
        if (image)
            ++image->revision;
        static unsigned slow = 0;
        unsigned spent = ms_since(started);
        if (spent > 40 && slow++ < 8)
            log("layout: scroll repaint ms=%u drawn=%u", spent, e->items_drawn);
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" int browser_layout_scroll_position(const struct browser_layout *layout)
{
    const engine *e = reinterpret_cast<const engine *>(layout);
    return e ? e->scroll : 0;
}

extern "C" lxb_dom_node_t *browser_layout_form_node(struct browser_layout *layout, unsigned x, unsigned y)
{
    auto *e = reinterpret_cast<engine *>(layout);
    if (!e || !e->doc || x >= e->canvas_width || y >= e->canvas_height)
        return nullptr;
    hl_node *hit = e->hit_at(x, y);
    for (hl_node *node = hit; node; node = hl_node_parent(node)) {
        const auto *ref = static_cast<const node_ref *>(hl_node_get_userdata(node));
        if (ref && (ref->tag == "input" || ref->tag == "textarea" || ref->tag == "button" || ref->tag == "select" || ref->tag == "option"))
            return ref->dom;
    }
    return nullptr;
}

extern "C" lxb_dom_node_t *browser_layout_find_form_node(struct browser_layout *layout, const char *id)
{
    auto *e = reinterpret_cast<engine *>(layout);
    if (e && id && *id)
        for (const auto &ref : e->refs)
            if (ref->is_element && e->attribute(ref->dom, "data-xbw-node") == id)
                return ref->dom;
    return nullptr;
}

extern "C" bool browser_layout_repaint_form(struct browser_layout *layout, struct browser_image *image)
{
    auto *e = reinterpret_cast<engine *>(layout);
    if (!e || !e->canvas || !image)
        return false;
    try {
        e->items.clear();
        e->sequence = 0;
        e->flow_bottom = 0;
        const float clip[] = {0, 0, 1e6f, 1e6f};
        engine::text_ctx initial;
        e->collect(hl_document_get_root(e->doc), clip, 0, 0, 0, 0, initial, false, false);
        e->apply_fit_scale();
        e->sort_items();
#ifdef XB360_LAYOUT_HTMLAYOUT
        e->base_image = {};
        e->overlay_image = {};
        std::vector<uint32_t>().swap(e->composite_base);
        std::vector<uint32_t>().swap(e->composite_overlay);
        e->layer_memory.release();
        e->overlay_dirty = true;
        e->init_composite_layers();
#endif
        e->paint();
        ++image->revision;
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" bool browser_layout_hit_search_field(struct browser_layout *layout, unsigned x, unsigned y,
                                                 const char *name, const char *action)
{
    auto *e = reinterpret_cast<engine *>(layout);
    if (!e || !e->doc || !name || !*name || !action || x >= e->canvas_width || y >= e->canvas_height)
        return false;
    try {
        hl_node *hit = e->hit_at(x, y);
        auto *ref = hit ? static_cast<node_ref *>(hl_node_get_userdata(hit)) : nullptr;
        if (!ref || ref->tag != "input" || e->attribute(ref->dom, "name") != name)
            return false;
        const std::string type = e->attribute(ref->dom, "type");
        if (!type.empty() && type != "text" && type != "search")
            return false;
        auto *input = lxb_dom_interface_element(ref->dom);
        if (lxb_dom_element_has_attribute(input, reinterpret_cast<const lxb_char_t *>("disabled"), 8) ||
            lxb_dom_element_has_attribute(input, reinterpret_cast<const lxb_char_t *>("readonly"), 8) ||
            lxb_dom_element_has_attribute(input, reinterpret_cast<const lxb_char_t *>("form"), 4))
            return false;
        for (auto *parent = ref->dom->parent; parent; parent = parent->parent) {
            if (parent->type != LXB_DOM_NODE_TYPE_ELEMENT)
                continue;
            if (parent->local_name == LXB_TAG_FIELDSET &&
                lxb_dom_element_has_attribute(lxb_dom_interface_element(parent),
                                              reinterpret_cast<const lxb_char_t *>("disabled"), 8))
                return false;
            if (parent->local_name != LXB_TAG_FORM)
                continue;
            std::string method = e->attribute(parent, "method");
            for (char &c : method)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return (method.empty() || method == "get") && e->attribute(parent, "action") == action;
        }
    } catch (...) {
        return false;
    }
    return false;
}

extern "C" bool browser_layout_click_target(struct browser_layout *layout, unsigned x, unsigned y,
                                           char *out, size_t capacity, char *node, size_t node_capacity)
{
    engine *e = reinterpret_cast<engine *>(layout);
    if (!e || !e->doc || !out || !capacity)
        return false;
    if (x >= static_cast<unsigned>(e->canvas_width) || y >= static_cast<unsigned>(e->canvas_height))
        return false;
    out[0] = 0;
    if (node && node_capacity)
        node[0] = 0;
    try {
        /* хит-тест по спецификации: z-order, overflow, pointer-events.
         * Если попали в текст — поднимаемся к элементу-владельцу. */
        /* Экранные пиксели страницы → CSS-координаты движка: делим на zoom,
         * скролл тоже в пикселях поверхности. */
        /* Экранные пиксели страницы → CSS-координаты движка: делим на фактический
         * масштаб (он мог сжаться из-за fit-to-width), скролл в пикселях поверхности. */
        hl_node *hit = e->hit_at(x, y);
        if (hit && hl_node_is_text(hit))
            hit = hl_node_parent(hit);
        for (hl_node *n = hit; n; n = hl_node_parent(n)) {
            node_ref *ref = static_cast<node_ref *>(hl_node_get_userdata(n));
            if (!ref || !ref->is_element)
                continue;
            if (node && node_capacity && !node[0] && ref->dom) {
                std::string id = e->attribute(ref->dom, "data-xbw-node");
                if (!id.empty()) {
                    std::strncpy(node, id.c_str(), node_capacity - 1);
                    node[node_capacity - 1] = 0;
                }
            }
            if (ref->tag == "a" || ref->tag == "area") {
                std::string href = e->attribute(ref->dom, "href");
                if (href.empty())
                    continue;
                const std::string &base = e->link_base.empty() ? e->base : e->link_base;
                if (href.compare(0, 6, "about:") == 0 && href.size() < capacity) {
                    std::memcpy(out, href.c_str(), href.size() + 1);
                    return true;
                }
                return resolve_page_link(base.c_str(), href.c_str(), out, capacity) == 0;
            }
        }
        return false;
    } catch (...) {
        return false;
    }
}

extern "C" bool browser_layout_click(struct browser_layout *layout, unsigned x, unsigned y, char *out,
                                    size_t capacity)
{
    return browser_layout_click_target(layout, x, y, out, capacity, nullptr, 0);
}

extern "C" unsigned browser_layout_decoded_images(const struct browser_layout *layout)
{
    const engine *e = reinterpret_cast<const engine *>(layout);
    return e ? e->images_decoded : 0u;
}

extern "C" unsigned browser_layout_stylesheets(const struct browser_layout *layout)
{
    const engine *e = reinterpret_cast<const engine *>(layout);
    return e ? e->stylesheets : 0u;
}

extern "C" void browser_layout_image_stats(const struct browser_layout *layout,
                                          struct browser_layout_image_stats *stats)
{
    const engine *e = reinterpret_cast<const engine *>(layout);
    if (!stats)
        return;
    std::memset(stats, 0, sizeof(*stats));
    if (!e)
        return;
    stats->requested = e->images_requested;
    stats->decoded = e->images_decoded;
    stats->fetch_failed = e->images_failed;
    stats->budget_skipped = e->images_skipped;
    stats->drawn = e->items_drawn;
    stats->culled = e->items_culled;
}
