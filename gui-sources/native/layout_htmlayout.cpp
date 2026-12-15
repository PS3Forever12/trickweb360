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
#include <unordered_set>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#undef STB_TRUETYPE_IMPLEMENTATION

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
#include "text_metrics_hb.h"
#endif

extern "C" int resolve_page_link(const char *base, const char *href, char *url, size_t length);

namespace {

browser_layout_logger g_logger = nullptr;

/* A12: загрузчик вложенных документов <iframe> (ставится из console.c / host). */
browser_frame_loader g_frame_loader = nullptr;
/* Вложенный layout идёт синхронно внутри родительского collect: quiet
 * глушит его строки layout:*, чтобы журнал не путать с основным документом;
 * frame_mode включает точный размер канваса вложенного документа. */
int g_quiet_logs = 0;
bool g_opening_frame = false;
int g_frame_fetch_depth = 0;
int g_frame_render_depth = 0;

void log(const char *format, ...)
{
    if (!g_logger || g_quiet_logs)
        return;
    char line[1024];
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

/* Микросекунды: в сборе списка отдельные операции короче миллисекунды,
 * и целые миллисекунды их складывают в нули. */
uint64_t us_since(clock::time_point started)
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - started).count());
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
/* M5: рендер во внутреннем разрешении меньше экрана (75 = 960x540, 67 = ~858x482).
 * Раскладка при этом остаётся в полном вьюпорте: переносы строк не меняются,
 * уменьшается только растр — и его потом увеличивает GPU-пасс. */
static unsigned g_render_percent = 100;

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

/* ---------- отладочные флаги ---------- */

/* Окружения на приставке нет: getenv там всегда NULL. Поэтому рядом с .xex
 * можно положить debug.txt с любым числом слов:
 *   paint  — строки DEBUG BLOCK/TABLE/INPUT/HEADING при сборе списка
 *   tree   — строка каждые 256 узлов при построении дерева
 *   dump   — дамп первых элементов списка отрисовки
 * Файл читается один раз, при первом обращении. */
struct debug_flags {
    bool paint = false;
    bool tree = false;
    bool dump = false;
};

inline const debug_flags &debug_options()
{
    static const debug_flags options = []() -> debug_flags {
        debug_flags flags;
        const char *const paths[] = {"debug.txt", "game:/debug.txt"};
        for (const char *path : paths) {
            FILE *file = std::fopen(path, "rb");
            if (!file)
                continue;
            char word[32];
            while (std::fscanf(file, "%31s", word) == 1) {
                if (!std::strcmp(word, "paint"))
                    flags.paint = true;
                else if (!std::strcmp(word, "tree"))
                    flags.tree = true;
                else if (!std::strcmp(word, "dump"))
                    flags.dump = true;
            }
            std::fclose(file);
            break;
        }
        flags.paint = flags.paint || std::getenv("HL_DEBUG_PAINT") != nullptr;
        flags.tree = flags.tree || std::getenv("HL_TREE_LOG") != nullptr;
        flags.dump = flags.dump || std::getenv("HL_DUMP") != nullptr;
        return flags;
    }();
    return options;
}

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

/* ---------- linear-gradient из computed style ---------- */

struct gradient_desc {
    uint32_t colors[4];        /* 0xAARRGGBB */
    float stops[4];            /* 0..1 */
    unsigned count = 0;
    bool horizontal = false;   /* true — цвет идёт вдоль x, иначе вдоль y */
};

bool split_top_level(const char *text, std::vector<std::string> &out)
{
    out.clear();
    std::string cur;
    int depth = 0;
    for (const char *p = text; *p; ++p) {
        const char c = *p;
        if (c == '(')
            ++depth;
        else if (c == ')')
            depth = depth > 0 ? depth - 1 : 0;
        if (c == ',' && depth == 0) {
            out.push_back(cur);
            cur.clear();
            continue;
        }
        cur += c;
    }
    out.push_back(cur);
    return !out.empty();
}

std::string trimmed(const std::string &s)
{
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos)
        return std::string();
    const size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

bool starts_with(const std::string &s, const char *prefix)
{
    return s.compare(0, std::strlen(prefix), prefix) == 0;
}

/* Пробел верхнего уровня: внутри rgb(...)/rgba(...) не считаем. */
size_t space_top_level(const std::string &s)
{
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '(')
            ++depth;
        else if (c == ')')
            depth = depth > 0 ? depth - 1 : 0;
        else if ((c == ' ' || c == '\t') && depth == 0)
            return i;
    }
    return std::string::npos;
}

/* linear-gradient([направление,] цвет [доля] [, …]) — до четырёх стопов.
 * Направление: угол в deg (0 — снизу вверх, 180 — сверху вниз, 90 — слева
 * направо, 270 — справа налево) или "to right"/"to bottom"/"to left"/"to top". */
bool parse_linear_gradient(const char *css, gradient_desc *out)
{
    if (!css || !*css || !out)
        return false;
    const std::string text = trimmed(css);
    if (!starts_with(text, "linear-gradient("))
        return false;
    const size_t open = text.find('(');
    const size_t close = text.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close <= open)
        return false;

    std::vector<std::string> parts;
    split_top_level(text.substr(open + 1, close - open - 1).c_str(), parts);
    if (parts.size() < 2)
        return false;

    out->count = 0;
    out->horizontal = false;
    bool reverse = false;
    size_t first = 0;

    const std::string head = trimmed(parts[0]);
    const bool head_is_direction = head.find("deg") != std::string::npos || starts_with(head, "to ");
    if (head_is_direction) {
        first = 1;
        if (starts_with(head, "to ")) {
            const std::string dir = trimmed(head.substr(3));
            if (dir == "right") {
                out->horizontal = true;
            } else if (dir == "left") {
                out->horizontal = true;
                reverse = true;
            } else if (dir == "top") {
                reverse = true;
            }
        } else {
            const double angle = std::strtod(head.c_str(), nullptr);
            long deg = static_cast<long>(angle) % 360;
            if (deg < 0)
                deg += 360;
            if (deg >= 45 && deg < 135) {
                out->horizontal = true;
            } else if (deg >= 225 && deg < 315) {
                out->horizontal = true;
                reverse = true;
            } else if (deg >= 315 || deg < 45) {
                reverse = true;
            }
        }
    }

    const size_t available = parts.size() - first;
    if (available < 2)
        return false;
    const size_t take = std::min<size_t>(available, 4);
    for (size_t i = 0; i < take; ++i) {
        std::string spec = trimmed(parts[first + i]);
        float pos = -1.0f;
        const size_t sp = space_top_level(spec);
        if (sp != std::string::npos) {
            const std::string tail = trimmed(spec.substr(sp));
            spec = trimmed(spec.substr(0, sp));
            if (!tail.empty() && tail.back() == '%')
                pos = static_cast<float>(std::strtod(tail.c_str(), nullptr) / 100.0);
        }
        uint32_t color = 0;
        if (!parse_color(spec.c_str(), &color))
            return false;
        out->colors[i] = color;
        out->stops[i] = pos;
    }

    /* Доли без явного значения распределяем равномерно, затем выравниваем
     * по возрастанию: CSS требует монотонных стопов. */
    for (size_t i = 0; i < take; ++i)
        if (out->stops[i] < 0.0f)
            out->stops[i] = take > 1 ? static_cast<float>(i) / static_cast<float>(take - 1) : 0.0f;
    for (size_t i = 1; i < take; ++i)
        if (out->stops[i] < out->stops[i - 1])
            out->stops[i] = out->stops[i - 1];

    if (reverse) {
        for (size_t i = 0; i < take / 2; ++i) {
            std::swap(out->colors[i], out->colors[take - 1 - i]);
            std::swap(out->stops[i], out->stops[take - 1 - i]);
        }
        for (size_t i = 0; i < take; ++i)
            out->stops[i] = 1.0f - out->stops[i];
        for (size_t i = 1; i < take; ++i)
            if (out->stops[i] < out->stops[i - 1])
                out->stops[i] = out->stops[i - 1];
    }
    out->count = static_cast<unsigned>(take);
    return true;
}

/* box-shadow: смещение, размытие, растяжение и цвет. Хранится отдельно от
 * элемента, чтобы не раздувать каждый элемент списка отрисовки. */
struct shadow_desc {
    float dx = 0.0f, dy = 0.0f;
    float blur = 0.0f, spread = 0.0f;
    float radius = 0.0f;
    uint32_t color = 0x40000000u;
};

/* box-shadow: [inset] <dx> <dy> [blur] [spread] <color>. Берём первую тень
 * списка; inset пока не рисуем (возвращаем «нет тени»). */
bool parse_box_shadow(const char *css, shadow_desc *out)
{
    if (!css || !*css || !out)
        return false;
    std::vector<std::string> parts;
    split_top_level(css, parts);
    const std::string text = trimmed(parts.empty() ? std::string() : parts[0]);
    if (text.empty() || text == "none")
        return false;

    float numbers[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    int count = 0;
    bool have_color = false;
    uint32_t color = 0;

    std::vector<std::string> tokens;
    {
        std::string cur;
        int depth = 0;
        for (char c : text) {
            if (c == '(')
                ++depth;
            else if (c == ')')
                depth = depth > 0 ? depth - 1 : 0;
            if ((c == ' ' || c == '\t') && depth == 0) {
                if (!cur.empty()) {
                    tokens.push_back(cur);
                    cur.clear();
                }
                continue;
            }
            cur += c;
        }
        if (!cur.empty())
            tokens.push_back(cur);
    }

    for (const std::string &tok : tokens) {
        if (tok == "inset")
            return false;
        const char c0 = tok.empty() ? '\0' : tok[0];
        const bool numeric = c0 == '-' || c0 == '+' || c0 == '.' || (c0 >= '0' && c0 <= '9');
        if (numeric) {
            if (count < 4)
                numbers[count] = static_cast<float>(std::strtod(tok.c_str(), nullptr));
            ++count;
            continue;
        }
        uint32_t parsed = 0;
        if (!have_color && parse_color(tok.c_str(), &parsed)) {
            color = parsed;
            have_color = true;
        }
    }
    if (count < 2)
        return false;
    out->dx = numbers[0];
    out->dy = numbers[1];
    out->blur = count > 2 ? std::max(0.0f, numbers[2]) : 0.0f;
    out->spread = count > 3 ? numbers[3] : 0.0f;
    if (have_color)
        out->color = color;
    return true;
}

float parse_px(const char *value, float fallback = 0.0f){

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

/* ---------- background-image: url(...) ---------- */

/* Первый url(...) из CSS-значения. Возвращает false, если картинки нет. */
bool css_first_url(const char *value, std::string *out)
{
    if (!value)
        return false;
    const char *at = std::strstr(value, "url(");
    if (!at)
        return false;
    at += 4;
    while (*at == ' ' || *at == '\t')
        ++at;
    char quote = 0;
    if (*at == '"' || *at == '\'')
        quote = *at++;
    const char *end = quote ? std::strchr(at, quote) : std::strchr(at, ')');
    if (!end || end <= at)
        return false;
    out->assign(at, static_cast<size_t>(end - at));
    return !out->empty();
}

/* Одно значение background-size: px, % или auto. */
float bg_length(const char *token, float basis, float natural)
{
    if (!token || !*token || !std::strcmp(token, "auto"))
        return natural;
    char *end = nullptr;
    const double n = std::strtod(token, &end);
    if (end == token)
        return natural;
    if (*end == '%')
        return static_cast<float>(n * basis / 100.0);
    return static_cast<float>(n);
}

void parse_bg_size(const char *raw, float box_w, float box_h, float img_w, float img_h,
                   float *out_w, float *out_h)
{
    *out_w = img_w;
    *out_h = img_h;
    if (!raw || !*raw || !std::strcmp(raw, "auto"))
        return;
    if (!std::strcmp(raw, "cover") || !std::strcmp(raw, "contain")) {
        if (img_w <= 0.0f || img_h <= 0.0f || box_w <= 0.0f || box_h <= 0.0f)
            return;
        const float sx = box_w / img_w, sy = box_h / img_h;
        const float s = !std::strcmp(raw, "cover") ? std::max(sx, sy) : std::min(sx, sy);
        *out_w = img_w * s;
        *out_h = img_h * s;
        return;
    }
    char first[64] = {0}, second[64] = {0};
    const int got = std::sscanf(raw, "%63s %63s", first, second);
    if (got < 1)
        return;
    *out_w = bg_length(first, box_w, img_w);
    if (got >= 2)
        *out_h = bg_length(second, box_h, img_h);
    else if (img_w > 0.0f)
        *out_h = img_h * (*out_w / img_w);   /* одно значение — пропорционально */
    else
        *out_h = img_h;
}

/* Смещение тайла по одной оси: ключевые слова, %, px. */
float bg_position(const char *raw, bool horizontal, float box, float tile)
{
    if (!raw || !*raw)
        return 0.0f;                          /* по умолчанию 0% 0% */
    char a[64] = {0}, b[64] = {0};
    const int got = std::sscanf(raw, "%63s %63s", a, b);
    if (got < 1)
        return 0.0f;
    const char *tok = horizontal ? a : (got >= 2 ? b : "center");
    if (!std::strcmp(tok, "left") || !std::strcmp(tok, "top"))
        return 0.0f;
    if (!std::strcmp(tok, "center"))
        return (box - tile) * 0.5f;
    if (!std::strcmp(tok, "right") || !std::strcmp(tok, "bottom"))
        return box - tile;
    char *end = nullptr;
    const double n = std::strtod(tok, &end);
    if (end == tok)
        return 0.0f;
    if (*end == '%')
        return static_cast<float>((box - tile) * n / 100.0);
    return static_cast<float>(n);
}

void parse_bg_repeat(const char *raw, bool *rx, bool *ry)
{
    *rx = true;
    *ry = true;
    if (!raw || !*raw)
        return;
    if (!std::strcmp(raw, "no-repeat")) { *rx = false; *ry = false; return; }
    if (!std::strcmp(raw, "repeat-x")) { *ry = false; return; }
    if (!std::strcmp(raw, "repeat-y")) { *rx = false; return; }
    /* repeat, space, round — тайлим как repeat */
}


/* Единицы длины из computed style: htmlayout отдаёт font-size/padding в rem и em,
 * поэтому резолвим сами, по контексту (унаследованный кегль, root 16px, размеры бокса). */
struct length_ctx {
    float font = 16.0f;    /* em — от унаследованного font-size */
    float root = 16.0f;    /* rem */
    float width = 0.0f;    /* % по ширине */
    float height = 0.0f;   /* % по высоте */
    float viewport_w;
    float viewport_h;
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
constexpr unsigned item_shadow = 3;    /* тень под элементом (box-shadow) */
constexpr unsigned item_bg = 4;        /* фон-картинка (background-image: url) */
constexpr unsigned item_frame = 5;     /* A12: вложенный документ <iframe> */

struct paint_item {
    unsigned kind;
    float x, y, w, h;
    float cx, cy, cw, ch;              /* окно отсечения (overflow), в координатах документа */
    uint32_t color;                    /* rect: цвет; text: цвет текста */
    int gradient = -1;                 /* item_rect: индекс в gradients, -1 — сплошной цвет */
    int shadow = -1;                   /* item_shadow: индекс в shadows */
    int layer;                         /* z-слой: <0 позади потока, 0 поток, >0 позиционированные */
    int sequence;                      /* стабильный порядок внутри слоя */
    int picture;                       /* item_image: индекс в pictures */
    int bg = -1;                       /* item_bg: индекс в backgrounds */
    int frame = -1;                    /* item_frame: индекс в frames */
    std::string text;                  /* item_text */
    float size;
    int face;
    bool underline;
    float radius;                      /* item_rect: скругление углов в пикселях, 0 — прямой угол */
    bool fixed;                        /* position:fixed — не сдвигается скроллом */
};

struct picture {
    std::string url;
    browser_image image{};
    unsigned requests = 0;
    bool failed = false;
};

/* Фон-картинка: тайл, его размер и смещение. Всё в CSS-пикселях, масштаб
 * страницы применяется в apply_fit_scale вместе с остальными элементами. */
struct bg_desc {
    int picture = -1;
    float w = 0.0f, h = 0.0f;      /* размер тайла; 0 — натуральный */
    float off_x = 0.0f, off_y = 0.0f;
    bool repeat_x = true, repeat_y = true;
};

/* A12: <iframe> как вложенный документ. frame_input — загруженный документ
 * (HTML после скриптов вложенного контекста), frame_render — его готовый
 * канвас и прямоугольник в CSS-пикселях родителя. */
struct frame_input {
    std::string src;               /* абсолютный URL (или about:blank) */
    std::string url;               /* конечный URL после редиректов */
    std::string html;
    long status = 0;
    bool ok = false;
};

struct frame_render {
    browser_image image{};         /* канвас вложенного документа (владеем) */
    std::string src;
    long status = 0;
    float x = 0, y = 0, w = 0, h = 0;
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
    int canvas_width, canvas_height;      /* поверхность растра: вьюпорт * render_percent */
    int layout_width, layout_height;      /* CSS-вьюпорт раскладки: всегда полный экран */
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
    std::vector<bg_desc> backgrounds;
    unsigned images_bg = 0;        /* сколько фонов-картинок попало в список */
    std::vector<paint_item> items;
    std::vector<gradient_desc> gradients;
    std::vector<shadow_desc> shadows;
    static constexpr size_t paint_block_size = 64;
    struct paint_block { int top, bottom; bool fixed; };
    std::vector<paint_block> paint_blocks;
    std::vector<std::pair<float, int>> layers;   /* (z, индекс в items) для сортировки */

    int scroll = 0;
    int content_height = 0;
    unsigned style_calls = 0;          /* сколько раз спросили computed style за страницу */
    uint64_t text_us = 0, style_us = 0;/* из collect: текстовые прогоны и чтения стиля */
    uint64_t style_all_us = 0;         /* сумма всех чтений стиля (диагностика) */
    uint64_t box_us = 0, runs_us = 0;  /* из collect: hl_node_get_box и перебор прогонов текста */
    bool timing_style = false;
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
    std::unordered_set<std::string> presentation_rules;
    std::string presentation_css;

    void table_length_hint(const std::string &tag, const char *name, const char *property,
                           const std::string &value)
    {
        const size_t digits = value.find_first_not_of("0123456789");
        if (value.empty() || digits == 0 || value.size() > 8)
            return;
        const std::string unit = digits == std::string::npos ? "px" : value.substr(digits);
        if (unit != "px" && unit != "%")
            return;
        std::string length = value.substr(0, digits) + unit;
        // A legacy full-width cell asks for the space left by the other
        // tracks. Giving it the full table width in addition to those tracks
        // makes htmlayout's percentage floor expand the table.
        if (std::strcmp(name, "width") == 0 && (tag == "td" || tag == "th") &&
            length == "100%")
            length = "auto";
        const bool cell_padding = std::strcmp(name, "cellpadding") == 0;
        if (unit == "%" && (cell_padding || std::strcmp(name, "cellspacing") == 0))
            return;
        const std::string selector = tag + "[" + name + "=\"" + value + "\"]";
        // Table padding hints apply only to this table's cells.
        const std::string target = cell_padding ?
            selector + " > :is(thead,tbody,tfoot) > tr > :is(td,th)," +
            selector + " > tr > :is(td,th)" : selector;
        const std::string rule = ":where(" + target + "){" + property + ":" + length + ";}";
        if (presentation_rules.size() < 512 && presentation_rules.insert(rule).second)
            presentation_css += rule;
    }
    unsigned images_requested = 0, images_decoded = 0, images_failed = 0, images_skipped = 0;
    unsigned items_drawn = 0, items_culled = 0;
    unsigned nodes = 0;
    /* A9: сколько элементов получили вычисленный display:grid / inline-grid. */
    unsigned grid_nodes = 0;
    /* A11: style="" всех элементов — для счётчика var()/@media. */
    std::string inline_css;
    /* A12: вложенные документы <iframe>. */
    std::unordered_map<hl_node *, frame_input> frame_inputs;
    std::vector<frame_render> frames;

    ~engine()
    {
        for (auto &frame : frames)
            browser_image_release(&frame.image);
    }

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
#ifdef XB360_HARFBUZZ
        return browser_metrics_em_scale(&faces[face].info, size != 0.0f ? size : 16.0f);
#else
        return stbtt_ScaleForMappingEmToPixels(&faces[face].info, size != 0.0f ? size : 16.0f);
#endif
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
            font.reset(browser_metrics_font(bytes.data(), static_cast<unsigned>(bytes.size())));
        }
        std::unique_ptr<hb_buffer_t, decltype(&hb_buffer_destroy)> buffer(hb_buffer_create(), hb_buffer_destroy);
        browser_metrics_shape(font.get(), buffer.get(), text, static_cast<int>(length));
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

    struct measure_entry {
        int face;
        float size;
        float width;
        std::string text;
    };

    /* Харфбаз-шейпинг на Xenon стоит десятки микросекунд, а движок меряет текст
     * по словам и префиксам: на статье Wikipedia — 285 000 вызовов при 13 256
     * уникальных строках (95 % повторов). Кэш не меняет результат измерения,
     * поэтому разбивка строк и геометрия остаются прежними. */
    std::unordered_map<uint64_t, std::vector<measure_entry>> measure_cache;
    unsigned measure_calls = 0, measure_cached = 0;
    uint64_t measure_shaped_us = 0;   /* время реального шейпинга в measure() */

    static uint64_t measure_hash(int face, float size, const char *text, size_t length)
    {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h](const void *data, size_t bytes) {
            const auto *p = static_cast<const unsigned char *>(data);
            for (size_t i = 0; i < bytes; ++i) {
                h ^= p[i];
                h *= 1099511628211ull;
            }
        };
        mix(&face, sizeof(face));
        mix(&size, sizeof(size));
        mix(text, length);
        return h;
    }

    float measure(const char *text, size_t length, const char *family, float size, const char *weight)
    {
        const int preferred = face_for(family, weight);
        ++measure_calls;
        if (preferred >= 0) {
            const uint64_t hash = measure_hash(preferred, size, text, length);
            auto found = measure_cache.find(hash);
            if (found != measure_cache.end()) {
                for (const auto &entry : found->second) {
                    if (entry.face == preferred && entry.size == size && entry.text.size() == length &&
                        std::memcmp(entry.text.data(), text, length) == 0) {
                        ++measure_cached;
                        return entry.width;
                    }
                }
            }
            const clock::time_point shape_began = clock::now();
            const float width = measure_impl(text, length, family, size, weight);
            measure_shaped_us += us_since(shape_began);
            if (measure_cache.size() < 65536) {
                measure_entry entry;
                entry.face = preferred;
                entry.size = size;
                entry.width = width;
                entry.text.assign(text, length);
                measure_cache[hash].push_back(std::move(entry));
            }
            return width;
        }
        const clock::time_point shape_began = clock::now();
        const float width = measure_impl(text, length, family, size, weight);
        measure_shaped_us += us_since(shape_began);
        return width;
    }

    float measure_impl(const char *text, size_t length, const char *family, float size, const char *weight)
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
        /* Две строки на каждую картинку — это ~50 синхронных записей на статью
         * (~17 мс каждая). Оставляем только медленные и отказы: они и нужны. */
        const clock::time_point decode_started = clock::now();
        enum image_result result = browser_image_decode_page(body, bytes, &slot.image);
        std::free(body);
        const unsigned decode_ms = ms_since(decode_started);
        if (result != IMAGE_READY || decode_ms > 120)
            log("layout: image %s bytes=%zu w=%u h=%u ms=%u url=%.96s",
                result == IMAGE_READY ? "ready" : "rejected", bytes,
                result == IMAGE_READY ? slot.image.width : 0u,
                result == IMAGE_READY ? slot.image.height : 0u, decode_ms, url.c_str());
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
            /* Каждые 256 элементов — строка в журнал. На статье это 38 строк по
             * ~17 мс (синхронная запись), то есть ~0,65 с из обхода дерева.
             * Включается только переменной окружения (на хосте). */
            if (tree_logging && (nodes & 0xFF) == 0)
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
                else if (name == "style") {
                    hl_node_set_inline_style(n, value.c_str());
                    if (inline_css.size() < 1024 * 1024) {
                        inline_css += value;
                        inline_css += ';';
                    }
                }
                else hl_node_set_attr(n, name.c_str(), value.c_str());
            }
            if (tag == "table" || tag == "td" || tag == "th" || tag == "col" || tag == "colgroup")
                table_length_hint(tag, "width", "width", attribute(child, "width"));
            if (tag == "table" || tag == "tr" || tag == "td" || tag == "th")
                table_length_hint(tag, "height", "height", attribute(child, "height"));
            if (tag == "table") {
                table_length_hint(tag, "cellspacing", "border-spacing", attribute(child, "cellspacing"));
                table_length_hint(tag, "cellpadding", "padding", attribute(child, "cellpadding"));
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
                tag == "input" || tag == "textarea" || tag == "select" || tag == "embed") {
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
            if (tag == "iframe") {
                /* A12: <iframe> — вложенный документ. Размер по умолчанию
                 * 300x150 (как у replaced-элемента), атрибуты width/height —
                 * intrinsic size; CSS width/height имеют приоритет. */
                const float aw = parse_px(attribute(child, "width").c_str(), 0.0f);
                const float ah = parse_px(attribute(child, "height").c_str(), 0.0f);
                hl_node_set_intrinsic_size(n, aw > 0 ? aw : 300.0f, ah > 0 ? ah : 150.0f);
                frame_input input;
                std::string src = attribute(child, "src");
                if (!src.empty()) {
                    std::string resolved = absolute(src, css_base);
                    if (resolved.empty())
                        resolved = src;
                    input.src = resolved;
                    input.url = resolved;
                    if (g_frame_loader && g_frame_fetch_depth < 2) {
                        char final_url[512] = {0};
                        size_t frame_size = 0;
                        long frame_status = 0;
                        ++g_frame_fetch_depth;
                        char *frame_body = g_frame_loader(css_base.c_str(), resolved.c_str(),
                                                          &frame_size, final_url, sizeof(final_url),
                                                          &frame_status);
                        --g_frame_fetch_depth;
                        input.status = frame_status;
                        if (final_url[0])
                            input.url = final_url;
                        if (frame_body && frame_size) {
                            input.html.assign(frame_body, frame_size);
                            input.ok = true;
                        }
                        std::free(frame_body);
                    }
                }
                frame_inputs[n] = std::move(input);
                ++nodes;
                continue;           /* фолбэк-содержимое <iframe> не раскладываем */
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

    const char *style(hl_node *n, const char *name)
    {
        ++style_calls;
        if (timing_style) {
            const clock::time_point began = clock::now();
            const char *value = hl_node_style_fast(n, name);
            style_all_us += us_since(began);
            return value;
        }
        return hl_node_style_fast(n, name);
    }

    uint32_t style_color(hl_node *n, const char *name, uint32_t fallback)
    {
        uint32_t value = fallback;
        const char *raw = style(n, name);
        if (raw && *raw && std::strcmp(raw, "transparent") && std::strcmp(raw, "currentcolor"))
            parse_color(raw, &value);
        return value;
    }

    /* Радиус скругления: htmlayout раскладывает border-radius в четыре угла и
     * отдаёт их как computed style. Берём наибольший угол; проценты пока не
     * считаются (для них нужен размер бокса, а он приходит позже). */
    float style_radius(hl_node *n)
    {
        static const char *corners[4] = {"border-top-left-radius", "border-top-right-radius",
                                         "border-bottom-right-radius", "border-bottom-left-radius"};
        float radius = 0.0f;
        for (const char *name : corners) {
            const char *raw = style(n, name);
            if (!raw || !*raw)
                continue;
            const float px = parse_px(raw, 0.0f);
            if (px > radius)
                radius = px;
        }
        if (radius <= 0.0f) {
            const float px = parse_px(style(n, "border-radius"), 0.0f);
            if (px > 0.0f)
                radius = px;
        }
        return radius;
    }

    void push_rect(hl_node *n, float x, float y, float w, float h, uint32_t color, const float *clip, int layer,
                   bool fixed = false, float radius = 0.0f)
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
        item.radius = radius > 0.0f ? z(radius) : 0.0f;
        if (clip) { item.cx = z(clip[0]); item.cy = z(clip[1]); item.cw = z(clip[2]); item.ch = z(clip[3]); }
        else { item.cx = -1e6f; item.cy = -1e6f; item.cw = 2e6f; item.ch = 2e6f; }
        if (!fixed)
            note_depth(item.y + item.h);
        items.push_back(std::move(item));
    }

    /* Фон-градиент: тот же прямоугольник, что у push_rect, но заливка берётся
     * из списка градиентов. Описание хранится отдельно, чтобы не раздувать
     * каждый элемент списка отрисовки. */
    void push_gradient_rect(float x, float y, float w, float h, const gradient_desc &grad, const float *clip,
                            int layer, bool fixed, float radius)
    {
        if (w <= 0.0f || h <= 0.0f || grad.count < 2)
            return;
        paint_item item{};
        item.kind = item_rect;
        item.x = z(x); item.y = z(y); item.w = z(w); item.h = z(h);
        item.color = 0u;
        item.gradient = static_cast<int>(gradients.size());
        item.layer = layer;
        item.sequence = sequence++;
        item.fixed = fixed;
        item.radius = radius > 0.0f ? z(radius) : 0.0f;
        if (clip) { item.cx = z(clip[0]); item.cy = z(clip[1]); item.cw = z(clip[2]); item.ch = z(clip[3]); }
        else { item.cx = -1e6f; item.cy = -1e6f; item.cw = 2e6f; item.ch = 2e6f; }
        gradients.push_back(grad);
        if (!fixed)
            note_depth(item.y + item.h);
        items.push_back(std::move(item));
    }

    /* Тень под элементом: тот же прямоугольник со сдвигом и растяжением,
     * рисуется до фона и потому остаётся позади. */
    void push_shadow(float x, float y, float w, float h, float radius, shadow_desc sh, const float *clip,
                     int layer, bool fixed)
    {
        if (w <= 0.0f || h <= 0.0f || (sh.color >> 24) == 0)
            return;
        paint_item item{};
        item.kind = item_shadow;
        item.x = z(x); item.y = z(y); item.w = z(w); item.h = z(h);
        item.color = 0u;
        item.shadow = static_cast<int>(shadows.size());
        item.layer = layer;
        item.sequence = sequence++;
        item.fixed = fixed;
        sh.radius = radius;
        sh.dx = z(sh.dx); sh.dy = z(sh.dy); sh.blur = z(sh.blur); sh.spread = z(sh.spread);
        if (clip) { item.cx = z(clip[0]); item.cy = z(clip[1]); item.cw = z(clip[2]); item.ch = z(clip[3]); }
        else { item.cx = -1e6f; item.cy = -1e6f; item.cw = 2e6f; item.ch = 2e6f; }
        shadows.push_back(sh);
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
            const float left = std::max(item.x, item.cx);
            const float edge = std::min(item.x + item.w, item.cx + item.cw);
            if (edge > left && edge > right && edge < canvas_width * 8.0f)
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
            item.radius *= scale;
            if (item.kind == item_shadow && item.shadow >= 0 &&
                static_cast<size_t>(item.shadow) < shadows.size()) {
                shadow_desc &sh = shadows[static_cast<size_t>(item.shadow)];
                sh.dx *= scale; sh.dy *= scale; sh.blur *= scale; sh.spread *= scale; sh.radius *= scale;
            }
            const float bottom = std::min(item.y + item.h, item.cy + item.ch);
            if (!item.fixed && bottom > content_height)
                content_height = static_cast<int>(std::min(1e7f, bottom));
        }
        for (bg_desc &bg : backgrounds) {
            bg.w *= scale;
            bg.h *= scale;
            bg.off_x *= scale;
            bg.off_y *= scale;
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
        bool heading = false;
        std::string raw_font;      /* сырая computed-строка font-size — см. resolve_text */
    };

    text_ctx resolve_text(hl_node *n, const text_ctx &inherited)
    {
        const clock::time_point began = clock::now();
        text_ctx result = resolve_text_impl(n, inherited);
        style_us += us_since(began);
        return result;
    }

    text_ctx resolve_text_impl(hl_node *n, const text_ctx &inherited)
    {
        text_ctx t = inherited;
        const auto *ref = static_cast<const node_ref *>(hl_node_get_userdata(n));
        if (ref && ref->tag.size() == 2 && ref->tag[0] == 'h' &&
            ref->tag[1] >= '1' && ref->tag[1] <= '6')
            t.heading = true;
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
        const clock::time_point began = clock::now();
        push_text_impl(n, run, pox, poy, clip, layer, text, fixed);
        text_us += us_since(began);
    }

    void push_text_impl(hl_node *n, const hl_text_run &run, float pox, float poy, const float *clip, int layer,
                        const text_ctx &text, bool fixed)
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
        if (debug_paint && text.heading && debug_headings < 24) {
            ++debug_headings;
            log("DEBUG HEADING: x=%.1f y=%.1f run_height=%.1f width=%.1f",
                item.x, item.y, item.h, item.w);
        }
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

    void push_frame(int index, float x, float y, float w, float h, const float *clip,
                    int layer, bool fixed)
    {
        paint_item item{};
        item.kind = item_frame;
        item.frame = index;
        item.x = z(x); item.y = z(y); item.w = z(w); item.h = z(h);
        if (clip) { item.cx = z(clip[0]); item.cy = z(clip[1]); item.cw = z(clip[2]); item.ch = z(clip[3]); }
        else { item.cx = -1e6f; item.cy = -1e6f; item.cw = 2e6f; item.ch = 2e6f; }
        item.layer = layer;
        item.sequence = sequence++;
        item.fixed = fixed;
        if (!fixed)
            note_depth(item.y + item.h);
        items.push_back(std::move(item));
    }

    void push_bg_rect(float x, float y, float w, float h, int index, const float *clip, int layer, bool fixed)
    {
        if (w <= 0.0f || h <= 0.0f || index < 0)
            return;
        paint_item item{};
        item.kind = item_bg;
        item.x = z(x); item.y = z(y); item.w = z(w); item.h = z(h);
        item.bg = index;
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

    /* Подробные DEBUG-строки про блоки/таблицы/поля стоили больше, чем весь
     * остальной сбор списка: каждая строка — синхронная запись на флешку
     * (~17 мс), их набегало до 190. Включаются только переменной окружения. */
    const bool debug_paint = debug_options().paint;
    const bool tree_logging = debug_options().tree;
    unsigned debug_tables = 0, debug_floats = 0, debug_inputs = 0;
    unsigned debug_headings = 0, debug_articles = 0;
    std::unordered_map<hl_node *, float> input_paint_right;

    void collect(hl_node *n, const float *clip, int layer, unsigned depth, float pox, float poy,
                 const text_ctx &inherited, bool fixed_subtree, bool fixed_containing_block)
    {
        if (!n || depth > 200 || items.size() > 120000)
            return;
        hl_box box;
        const clock::time_point box_began = clock::now();
        const bool have_box = hl_node_get_box(n, &box);
        if (timing_style)
            box_us += us_since(box_began);
        if (!have_box) {
            ++stat_nobox;
            return;                     /* display:none → поддерево не рисуется вообще */
        }
        hl_rect c = box.content_rect;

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
            const clock::time_point runs_began = clock::now();
            size_t runs = hl_node_text_run_count(n);
            std::vector<hl_text_run> batch;
            if (runs && runs <= 4096) {
                batch.resize(runs);
                for (size_t i = 0; i < runs; ++i)
                    hl_node_get_text_run(n, i, &batch[i]);
            }
            if (timing_style)
                runs_us += us_since(runs_began);
            for (size_t i = 0; i < batch.size(); ++i)
                push_text(n, batch[i], pox, poy, clip, layer, inherited, fixed_subtree);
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

        // Layout already applies margins (including auto), alignment and
        // containing-block offsets to content_rect. Its size excludes borders
        // and padding even when the CSS width is specified as border-box.
        // Use the resolved edges to derive the paint and clip boxes:
        // percentage padding depends on the containing block, even vertically.
        const hl_edges &pad = box.padding;
        const hl_edges &border = box.border;
        const auto *control = static_cast<const node_ref *>(hl_node_get_userdata(n));
        if (depth == 0) {
            input_paint_right.clear();
            debug_tables = debug_floats = debug_inputs = 0;
            debug_headings = debug_articles = 0;
        }
        if (debug_paint && control && debug_articles < 32) {
            const bool article = control->tag == "main" || control->tag == "article";
            const std::string id = article || depth < 22 ? attribute(control->dom, "id") : "";
            if (article || id == "mw-content-text" || id == "firstHeading" ||
                (depth < 9 && (box.margin.left != 0.0f ||
                 (disp && (!std::strcmp(disp, "flex") || !std::strcmp(disp, "grid")))))) {
                ++debug_articles;
                log("DEBUG BLOCK: tag=%s id=%.40s width=%.1f margin_left=%.1f x=%.1f y=%.1f display=%s",
                    control->tag.c_str(), id.c_str(), c.width, box.margin.left,
                    abs_x, abs_y, disp ? disp : "");
            }
        }
        const bool input = control && control->tag == "input";
        const bool table = debug_paint && control && debug_tables < 24 &&
            (control->tag == "table" || control->tag == "td" || control->tag == "th");
        const char *float_value = debug_paint && control && debug_floats < 12 ? style(n, "float") : nullptr;
        const bool right_float = float_value && !std::strcmp(float_value, "right");
        if (control && (input || table || right_float)) {
            const std::string &tag = control->tag;
            hl_box parent_box{};
            hl_node *parent = hl_node_parent(n);
            const bool has_parent = parent && hl_node_get_box(parent, &parent_box);
            const float parent_width = has_parent ? parent_box.content_rect.width :
                                                   static_cast<float>(canvas_width);
            const float width = c.width + pad.left + pad.right + border.left + border.right;
            if (table && (debug_tables < 16 || width > parent_width + 1.0f)) {
                ++debug_tables;
                log("DEBUG TABLE: tag=%s x=%.1f width=%.1f parent_width=%.1f content_width=%.1f",
                    tag.c_str(), abs_x - pad.left - border.left, width, parent_width, c.width);
            }
            if (right_float) {
                ++debug_floats;
                log("DEBUG FLOAT RIGHT: tag=%s x=%.1f parent_right=%.1f width=%.1f",
                    tag.c_str(), abs_x - pad.left - border.left, pox + parent_width, width);
            }
            if (input) {
                if (has_parent && !hidden && !is_absolute && !is_fixed) {
                    const float max_width = std::max(0.0f, parent_width - c.x - pad.right - border.right);
                    if (c.width > max_width) {
                        c.width = max_width;
                        input_paint_right.emplace(n, abs_x + c.width + pad.right + border.right);
                    }
                }
                if (debug_paint && debug_inputs < 12) {
                    ++debug_inputs;
                    log("DEBUG INPUT: x=%.1f width=%.1f paint_width=%.1f parent_width=%.1f",
                        abs_x - pad.left - border.left, width,
                        c.width + pad.left + pad.right + border.left + border.right, parent_width);
                }
            }
        }
        const float px = abs_x - pad.left;
        const float py = abs_y - pad.top;
        const float pw = c.width + pad.left + pad.right;
        const float ph = c.height + pad.top + pad.bottom;
        const float bx = px - border.left;
        const float by = py - border.top;
        const float bw = pw + border.left + border.right;
        const float bh = ph + border.top + border.bottom;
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
            /* фон элемента — по border box (как в CSS).
             * Порядок важен для цены: сначала узнаём, есть ли вообще чем красить.
             * Радиус и тень нужны только тем элементам, у которых есть фон,
             * градиент или рамка; на статье это экономит ~40 тыс. чтений стиля. */
            uint32_t background = style_color(n, "background-color", 0x00000000u);
            gradient_desc grad;
            const char *bgimage = style(n, "background-image");
            const bool gradient_only = bgimage && *bgimage && parse_linear_gradient(bgimage, &grad);
            /* Фон-картинка: url(...) из background-image. Градиент и картинка
             * взаимоисключающие на практике; картинка рисуется поверх цвета. */
            int bg_index = -1;
            if (bgimage && *bgimage && !gradient_only) {
                std::string bg_src;
                if (css_first_url(bgimage, &bg_src)) {
                    const int pic = load_picture(bg_src, base);
                    if (pic >= 0 && static_cast<size_t>(pic) < pictures.size() &&
                        pictures[pic].image.pixels) {
                        const browser_image &im = pictures[pic].image;
                        bg_desc d;
                        d.picture = pic;
                        parse_bg_size(style(n, "background-size"), bw, bh,
                                      static_cast<float>(im.width), static_cast<float>(im.height),
                                      &d.w, &d.h);
                        const char *pos = style(n, "background-position");
                        d.off_x = bg_position(pos, true, bw, d.w);
                        d.off_y = bg_position(pos, false, bh, d.h);
                        parse_bg_repeat(style(n, "background-repeat"), &d.repeat_x, &d.repeat_y);
                        bg_index = static_cast<int>(backgrounds.size());
                        backgrounds.push_back(d);
                        ++images_bg;
                    }
                }
            }
            const bool bordered = border.top > 0.0f || border.right > 0.0f ||
                                  border.bottom > 0.0f || border.left > 0.0f;
            const bool painted = background != 0u || gradient_only || bordered;
            const float radius = painted ? style_radius(n) : 0.0f;
            shadow_desc shadow;
            /* Тень читаем всегда: она бывает и у элемента без фона и рамки
             * (на статье Википедии ровно такой случай), а это одно чтение. */
            if (parse_box_shadow(style(n, "box-shadow"), &shadow))
                push_shadow(bx, by, bw, bh, radius, shadow, clip, next_layer, fixed_subtree);
            if (gradient_only)
                push_gradient_rect(bx, by, bw, bh, grad, clip, next_layer, fixed_subtree, radius);
            else if (background)
                push_rect(n, bx, by, bw, bh, background, clip, next_layer, fixed_subtree, radius);
            if (bg_index >= 0)
                push_bg_rect(bx, by, bw, bh, bg_index, clip, next_layer, fixed_subtree);

            /* границы: четыре стороны отдельно, стили inset/outset/ridge пока как solid */
            static const char *sides[4] = {"top", "right", "bottom", "left"};
            const float bwd[4] = {border.top, border.right, border.bottom, border.left};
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

        if (control && control->tag == "iframe") {
            /* A12: вложенный документ — отдельный кадр. Содержимое <iframe>
             * в дерево родителя не попадает; JS вложенного документа уже
             * выполнен загрузчиком в своём документе/контексте. */
            auto found = frame_inputs.find(n);
            if (found != frame_inputs.end() && !hidden) {
                frame_render frame;
                frame.src = found->second.src.empty() ? std::string("about:blank") : found->second.src;
                frame.status = found->second.status;
                frame.x = abs_x; frame.y = abs_y; frame.w = c.width; frame.h = c.height;
                if (found->second.ok && c.width > 0.0f && c.height > 0.0f && g_frame_render_depth < 2) {
                    const unsigned fw = static_cast<unsigned>(std::max(1.0f, std::floor(c.width + 0.5f)));
                    const unsigned fh = static_cast<unsigned>(std::max(1.0f, std::floor(c.height + 0.5f)));
                    const bool saved_opening = g_opening_frame;
                    ++g_quiet_logs;
                    ++g_frame_render_depth;
                    g_opening_frame = true;
                    struct browser_layout *sub = browser_layout_open_viewport(
                        found->second.html.data(), found->second.html.size(), found->second.url.c_str(),
                        load, fetch_image, fw, fh, &frame.image);
                    g_opening_frame = saved_opening;
                    --g_frame_render_depth;
                    --g_quiet_logs;
                    if (sub)
                        browser_layout_close(sub);
                }
                log("iframe: src=%s rect=%.0f,%.0f,%.0f,%.0f status=%ld",
                    frame.src.c_str(), frame.x, frame.y, frame.w, frame.h, frame.status);
                const int index = static_cast<int>(frames.size());
                frames.push_back(std::move(frame));
                push_frame(index, abs_x, abs_y, c.width, c.height, child_clip, next_layer, fixed_subtree);
            }
            return;
        }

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
        const float doc_x = x / display_scale;
        hl_node *hit = hl_document_hit_test_viewport(doc, doc_x, y / display_scale,
                                                    0.0f, scroll / display_scale);
        const auto limited = input_paint_right.find(hit);
        return limited != input_paint_right.end() && doc_x >= limited->second ? hl_node_parent(hit) : hit;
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

    /* Скруглённый прямоугольник: цвет и окно отсечения те же, что у clip_fill,
     * но углы срезаны по окружности. Геометрия элемента не меняется — это
     * только маска заливки, поэтому разбивка строк и позиции не затрагиваются.
     * Если передан градиент, цвет берётся из него по оси (вертикаль/горизонталь). */
    void fill_shaded(int x, int y, int w, int h, float radius, uint32_t color, const gradient_desc *grad,
                     int ix0, int iy0, int ix1, int iy1)
    {
        if (w <= 0 || h <= 0)
            return;
        if (!grad && radius <= 0.5f) {
            clip_fill(x, y, w, h, color, ix0, iy0, ix1, iy1);
            return;
        }
        const bool round = radius > 0.5f;
        const float r = round ? std::min(radius, 0.5f * static_cast<float>(std::min(w, h))) : 0.0f;
        int x0 = std::max(ix0, x), y0 = std::max(iy0, y);
        int x1 = std::min(ix1, x + w), y1 = std::min(iy1, y + h);
        if (x1 <= x0 || y1 <= y0)
            return;

        const auto sample = [grad](float t) -> uint32_t {
            if (!grad || grad->count == 0)
                return 0xff000000u;
            if (t <= grad->stops[0])
                return grad->colors[0];
            for (unsigned i = 1; i < grad->count; ++i) {
                if (t <= grad->stops[i]) {
                    const float span = grad->stops[i] - grad->stops[i - 1];
                    const float k = span > 0.0f ? (t - grad->stops[i - 1]) / span : 0.0f;
                    const uint32_t a = grad->colors[i - 1], b = grad->colors[i];
                    const unsigned ka = static_cast<unsigned>(k * 256.0f + 0.5f);
                    const unsigned kb = 256u - ka;
                    const unsigned aa = (((a >> 24) & 255u) * kb + ((b >> 24) & 255u) * ka) >> 8;
                    const unsigned ar = (((a >> 16) & 255u) * kb + ((b >> 16) & 255u) * ka) >> 8;
                    const unsigned ag = (((a >> 8) & 255u) * kb + ((b >> 8) & 255u) * ka) >> 8;
                    const unsigned ab = ((a & 255u) * kb + (b & 255u) * ka) >> 8;
                    return (aa << 24) | (ar << 16) | (ag << 8) | ab;
                }
            }
            return grad->colors[grad->count - 1];
        };

        for (int row = y0; row < y1; ++row) {
            float inset = 0.0f;
            if (round) {
                const float cy = static_cast<float>(row) + 0.5f;
                float dy = 0.0f;
                if (cy < static_cast<float>(y) + r)
                    dy = static_cast<float>(y) + r - cy;
                else if (cy > static_cast<float>(y + h) - r)
                    dy = cy - (static_cast<float>(y + h) - r);
                if (dy > 0.0f) {
                    if (dy >= r)
                        continue;
                    inset = r - std::sqrt(r * r - dy * dy);
                }
            }
            const float left = static_cast<float>(x) + inset;
            const float right = static_cast<float>(x + w) - inset;
            if (right <= left)
                continue;
            uint32_t row_color = color;
            if (grad && !grad->horizontal)
                row_color = sample((static_cast<float>(row) + 0.5f - static_cast<float>(y)) /
                                   static_cast<float>(h));
            uint32_t *line = canvas + static_cast<size_t>(row) * canvas_width;
            const int col0 = std::max(x0, static_cast<int>(std::floor(left)));
            const int col1 = std::min(x1, static_cast<int>(std::ceil(right)));
            for (int col = col0; col < col1; ++col) {
                float covered = std::min(static_cast<float>(col + 1) - left,
                                         right - static_cast<float>(col));
                if (covered <= 0.0f)
                    continue;
                if (covered > 1.0f)
                    covered = 1.0f;
                uint32_t pixel = row_color;
                if (grad && grad->horizontal)
                    pixel = sample((static_cast<float>(col) + 0.5f - static_cast<float>(x)) /
                                   static_cast<float>(w));
                unsigned coverage = static_cast<unsigned>(covered * 255.0f + 0.5f);
                const unsigned pixel_alpha = (pixel >> 24) & 255u;
                if (pixel_alpha < 255u)
                    coverage = coverage * pixel_alpha / 255u;
                if (!coverage)
                    continue;
                if (coverage >= 255)
                    line[col] = 0xff000000u | (pixel & 0x00ffffffu);
                else
                    line[col] = blend(line[col], pixel, coverage);
            }
        }
    }

    /* Тень: расстояние до скруглённого прямоугольника, размытие — линейный
     * спад на blur пикселей (50 % на границе). Один проход, без колец:
     * кольца давали тёмную кайму вместо мягкой тени. */
    void draw_shadow(const paint_item &item, int ix0, int iy0, int ix1, int iy1, int off)
    {
        if (item.shadow < 0 || static_cast<size_t>(item.shadow) >= shadows.size())
            return;
        const shadow_desc &sh = shadows[static_cast<size_t>(item.shadow)];
        const unsigned base_alpha = (sh.color >> 24) & 255u;
        if (!base_alpha)
            return;
        const float half_w = item.w * 0.5f + sh.spread;
        const float half_h = item.h * 0.5f + sh.spread;
        if (half_w <= 0.0f || half_h <= 0.0f)
            return;
        const float cx = item.x + sh.dx + item.w * 0.5f;
        const float cy = item.y + sh.dy - static_cast<float>(off) + item.h * 0.5f;
        float rr = sh.radius + sh.spread;
        rr = std::max(0.0f, std::min(rr, std::min(half_w, half_h)));
        const float reach = sh.blur > 0.0f ? sh.blur * 0.5f + 1.0f : 1.0f;

        const int x0 = std::max(ix0, static_cast<int>(std::floor(cx - half_w - reach)));
        const int x1 = std::min(ix1, static_cast<int>(std::ceil(cx + half_w + reach)));
        const int y0 = std::max(iy0, static_cast<int>(std::floor(cy - half_h - reach)));
        const int y1 = std::min(iy1, static_cast<int>(std::ceil(cy + half_h + reach)));
        if (x1 <= x0 || y1 <= y0)
            return;

        const uint32_t rgb = sh.color & 0x00ffffffu;
        const float inner_w = half_w - rr, inner_h = half_h - rr;
        for (int row = y0; row < y1; ++row) {
            const float py = static_cast<float>(row) + 0.5f - cy;
            const float qy = std::fabs(py) - inner_h;
            uint32_t *line = canvas + static_cast<size_t>(row) * canvas_width;
            for (int col = x0; col < x1; ++col) {
                const float px = static_cast<float>(col) + 0.5f - cx;
                const float qx = std::fabs(px) - inner_w;
                float d;
                if (qx > 0.0f && qy > 0.0f)
                    d = std::sqrt(qx * qx + qy * qy) - rr;
                else
                    d = std::max(qx, qy) - rr;
                float a;
                if (sh.blur > 0.25f)
                    a = std::clamp(0.5f - d / sh.blur, 0.0f, 1.0f);
                else
                    a = d <= 0.0f ? 1.0f : 0.0f;
                if (a <= 0.0f)
                    continue;
                unsigned coverage = static_cast<unsigned>(a * static_cast<float>(base_alpha) + 0.5f);
                if (!coverage)
                    continue;
                if (coverage >= 255)
                    line[col] = 0xff000000u | rgb;
                else
                    line[col] = blend(line[col], 0xff000000u | rgb, coverage);
            }
        }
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

    /* Общий рисователь RGBA-источника (картинка страницы или канвас iframe). */
    void draw_source(const browser_image &src, float dx, float dy, float dw, float dh,
                     int ix0, int iy0, int ix1, int iy1, int off)
    {
        if (!src.pixels || !src.width || !src.height)
            return;
        int x = static_cast<int>(dx), y = static_cast<int>(dy) - off;
        int w = static_cast<int>(dw + 0.5f), h = static_cast<int>(dh + 0.5f);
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

    void draw_image(const paint_item &item, int ix0, int iy0, int ix1, int iy1, int off)
    {
        if (item.picture < 0 || item.picture >= static_cast<int>(pictures.size()))
            return;
        draw_source(pictures[item.picture].image, item.x, item.y, item.w, item.h, ix0, iy0, ix1, iy1, off);
    }

    /* A12: канвас вложенного документа масштабируется в прямоугольник iframe
     * (при масштабе 1 — пиксель в пиксель) и обрезается его clip-окном. */
    void draw_frame(const paint_item &item, int ix0, int iy0, int ix1, int iy1, int off)
    {
        if (item.frame < 0 || item.frame >= static_cast<int>(frames.size()))
            return;
        draw_source(frames[item.frame].image, item.x, item.y, item.w, item.h, ix0, iy0, ix1, iy1, off);
    }

    /* Фон-картинка: тайлим внутри бокса элемента и окна отсечения.
     * Пиксели берём ближайшим соседом — фоны почти всегда 1:1. */
    void draw_bg(const paint_item &item, int ix0, int iy0, int ix1, int iy1, int off)
    {
        if (item.bg < 0 || static_cast<size_t>(item.bg) >= backgrounds.size())
            return;
        const bg_desc &d = backgrounds[static_cast<size_t>(item.bg)];
        if (d.picture < 0 || static_cast<size_t>(d.picture) >= pictures.size())
            return;
        const browser_image &src = pictures[static_cast<size_t>(d.picture)].image;
        if (!src.pixels || !src.width || !src.height)
            return;
        const int bx = static_cast<int>(item.x), by = static_cast<int>(item.y) - off;
        const int bw = static_cast<int>(item.w + 0.5f), bh = static_cast<int>(item.h + 0.5f);
        if (bw <= 0 || bh <= 0)
            return;
        int tw = static_cast<int>(d.w + 0.5f), th = static_cast<int>(d.h + 0.5f);
        if (tw <= 0) tw = static_cast<int>(src.width);
        if (th <= 0) th = static_cast<int>(src.height);
        if (tw <= 0 || th <= 0)
            return;
        const int x0 = std::max(ix0, bx), y0 = std::max(iy0, by);
        const int x1 = std::min(ix1, bx + bw), y1 = std::min(iy1, by + bh);
        if (x1 <= x0 || y1 <= y0)
            return;
        const int start_x = bx + static_cast<int>(d.off_x);
        const int start_y = by + static_cast<int>(d.off_y);
        for (int row = y0; row < y1; ++row) {
            int ry = row - start_y;
            if (!d.repeat_y) {
                if (ry < 0 || ry >= th)
                    continue;
            } else {
                ry %= th;
                if (ry < 0) ry += th;
            }
            unsigned sy = static_cast<unsigned>((static_cast<long long>(ry) * src.height) / th);
            if (sy >= src.height) sy = src.height - 1;
            const uint32_t *srow = src.pixels + static_cast<size_t>(sy) * src.width;
            uint32_t *dst = canvas + static_cast<size_t>(row) * canvas_width;
            for (int col = x0; col < x1; ++col) {
                int rx = col - start_x;
                if (!d.repeat_x) {
                    if (rx < 0 || rx >= tw)
                        continue;
                } else {
                    rx %= tw;
                    if (rx < 0) rx += tw;
                }
                unsigned sx = static_cast<unsigned>((static_cast<long long>(rx) * src.width) / tw);
                if (sx >= src.width) sx = src.width - 1;
                const uint32_t pixel = srow[sx];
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
                case item_rect: {
                    const gradient_desc *grad =
                        (item.gradient >= 0 && static_cast<size_t>(item.gradient) < gradients.size())
                            ? &gradients[static_cast<size_t>(item.gradient)]
                            : nullptr;
                    fill_shaded(sx, sy, sw, sh, item.radius, item.color, grad, ix0, iy0, ix1, iy1);
                    break;
                }
                case item_text: draw_text(item, ix0, iy0, ix1, iy1, off); break;
                case item_shadow: draw_shadow(item, ix0, iy0, ix1, iy1, off); break;
            case item_bg: draw_bg(item, ix0, iy0, ix1, iy1, off); break;
                case item_image: draw_image(item, ix0, iy0, ix1, iy1, off); break;
                case item_frame: draw_frame(item, ix0, iy0, ix1, iy1, off); break;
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

/* A11: var() и @media. Счётчики по авторскому CSS (style, link, style=""):
 * vars — сколько раз в CSS встречается var( (подстановок), media — сколько
 * блоков @media, applied — сколько их условий истинны в данном вьюпорте.
 * Сам разбор и подстановку делает htmlayout; здесь только минимальная оценка
 * условий для счётчика: min/max-width/height, orientation,
 * prefers-color-scheme (в сборке всегда light), resolution, screen/print/all,
 * and/not/запятые и простая range-форма (width >= Npx). */
struct css_feature_stats {
    unsigned vars = 0, media = 0, applied = 0;
};

std::string css_trim_lower(std::string text)
{
    size_t begin = 0, end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
        --end;
    text = text.substr(begin, end - begin);
    for (char &c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

float css_media_number(const std::string &value)
{
    char *end = nullptr;
    const float number = std::strtof(value.c_str(), &end);
    return end == value.c_str() ? -1.0f : number;
}

bool css_media_feature(const std::string &raw, float vw, float vh)
{
    const std::string f = css_trim_lower(raw);
    if (f.empty())
        return false;
    const size_t colon = f.find(':');
    if (colon == std::string::npos) {
        /* range-форма: [feature|value] op [value|feature] */
        const size_t op = f.find_first_of("<>=");
        if (op == std::string::npos)
            return true;                /* булева фича вроде (color) */
        std::string left = css_trim_lower(f.substr(0, op));
        std::string right = css_trim_lower(f.substr(op + 1));
        bool op_le = false, op_ge = false, strict_left = false;
        if (right.rfind("=", 0) == 0) {
            right = css_trim_lower(right.substr(1));
            if (f[op] == '<') op_le = true;
            else op_ge = true;
        } else {
            if (f[op] == '<') { op_le = true; strict_left = true; }
            else op_ge = true;
        }
        float feature = -1.0f, number = -1.0f;
        if (left == "width") { feature = vw; number = css_media_number(right); }
        else if (left == "height") { feature = vh; number = css_media_number(right); }
        else if (right == "width") { feature = vw; number = css_media_number(left); }
        else if (right == "height") { feature = vh; number = css_media_number(left); }
        if (feature < 0 || number < 0)
            return false;
        if (op_le) return strict_left ? feature < number : feature <= number;
        return strict_left ? feature > number : feature >= number;
    }
    const std::string name = css_trim_lower(f.substr(0, colon));
    const std::string value = css_trim_lower(f.substr(colon + 1));
    if (name == "prefers-color-scheme")
        return value == "light";
    if (name == "orientation") {
        const bool portrait = vh >= vw;
        return value == (portrait ? "portrait" : "landscape");
    }
    if (name == "resolution" || name == "-webkit-device-pixel-ratio") {
        const float number = css_media_number(value);
        if (number < 0)
            return false;
        float dppx = number;
        if (value.find("dpi") != std::string::npos) dppx = number / 96.0f;
        else if (value.find("dpcm") != std::string::npos) dppx = number * 2.54f / 96.0f;
        return std::fabs(dppx - 1.0f) < 1e-4f;
    }
    const float number = css_media_number(value);
    if (number < 0)
        return false;
    if (name == "min-width") return vw >= number;
    if (name == "max-width") return vw <= number;
    if (name == "width") return std::fabs(vw - number) < 1e-4f;
    if (name == "min-height") return vh >= number;
    if (name == "max-height") return vh <= number;
    if (name == "height") return std::fabs(vh - number) < 1e-4f;
    return false;                       /* неизвестная фича движок тоже не применяет */
}

bool css_media_single(std::string q, float vw, float vh)
{
    q = css_trim_lower(q);
    if (q.empty())
        return true;
    if (q.compare(0, 4, "not ") == 0)
        return !css_media_single(q.substr(4), vw, vh);
    if (q.compare(0, 5, "only ") == 0)
        q = css_trim_lower(q.substr(5));
    if (q[0] != '(') {
        const std::string type = q.substr(0, q.find_first_of(" ("));
        if (type != "screen" && type != "all")
            return false;
        const size_t open = q.find('(');
        if (open == std::string::npos)
            return true;
        q = q.substr(open);
    }
    bool any = false;
    for (size_t k = 0; k < q.size();) {
        if (q[k] == '(') {
            int level = 1;
            size_t j = k + 1;
            for (; j < q.size() && level; ++j) {
                if (q[j] == '(') ++level;
                else if (q[j] == ')') --level;
            }
            if (level)
                return false;
            any = true;
            if (!css_media_feature(q.substr(k + 1, j - k - 2), vw, vh))
                return false;
            k = j;
        } else {
            ++k;
        }
    }
    return any;
}

bool css_media_matches(const std::string &query, float vw, float vh)
{
    /* список через запятую: достаточно любого */
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i <= query.size(); ++i) {
        const char c = i < query.size() ? query[i] : ',';
        if (c == '(') ++depth;
        else if (c == ')' && depth) --depth;
        if ((c == ',' && depth == 0) || i == query.size()) {
            if (css_media_single(query.substr(start, i - start), vw, vh))
                return true;
            start = i + 1;
        }
    }
    return false;
}

void scan_css_features(const std::string &css, float vw, float vh, css_feature_stats &stats)
{
    const size_t length = css.size();
    size_t i = 0;
    while (i < length) {
        if (css[i] == '/' && i + 1 < length && css[i + 1] == '*') {
            const size_t end = css.find("*/", i + 2);
            i = end == std::string::npos ? length : end + 2;
            continue;
        }
        if (css.compare(i, 4, "var(") == 0) {
            ++stats.vars;
            i += 4;
            continue;
        }
        if (css[i] == '@' && css.compare(i, 6, "@media") == 0) {
            const size_t after = i + 6;
            const bool boundary = after >= length ||
                !(std::isalnum(static_cast<unsigned char>(css[after])) ||
                  css[after] == '-' || css[after] == '_');
            if (boundary) {
                const size_t brace = css.find('{', after);
                if (brace != std::string::npos) {
                    const std::string condition = css.substr(after, brace - after);
                    ++stats.media;
                    if (css_media_matches(condition, vw, vh))
                        ++stats.applied;
                    i = brace + 1;
                    continue;
                }
            }
        }
        ++i;
    }
}

/* A9: Grid. Считаем элементы с ВЫЧИСЛЕННЫМ display:grid / inline-grid — после
 * каскада (как просили: «grep по computed style перед layout»), поэтому
 * учитываются <style>, style="", внешние листы, @media, var() и shorthand.
 * Это не текст CSS: элемент с display:none внутри не считается. */
unsigned count_grid_nodes(hl_document *doc)
{
    hl_node *root = hl_document_get_root(doc);
    if (!root)
        return 0;
    unsigned count = 0;
    std::vector<hl_node *> stack;
    stack.push_back(root);
    while (!stack.empty()) {
        hl_node *node = stack.back();
        stack.pop_back();
        const char *display = nullptr;
        if (!hl_node_is_text(node)) {
            display = hl_node_style_fast(node, "display");
            if (display && (!std::strcmp(display, "grid") || !std::strcmp(display, "inline-grid")))
                ++count;
        }
        if (display && !std::strcmp(display, "none"))
            continue;               /* поддерево display:none не рисуется — не считаем */
        const size_t children = hl_node_child_count(node);
        for (size_t i = 0; i < children; ++i)
            if (hl_node *child = hl_node_child_at(node, i))
                stack.push_back(child);
    }
    return count;
}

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

/* A12: загрузчик вложенных документов <iframe> (console.c / host_render). */
extern "C" void browser_layout_set_frame_loader(browser_frame_loader loader)
{
    g_frame_loader = loader;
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

/* Внутреннее разрешение растра в процентах от экрана (M5). 100 — как было. */
extern "C" void browser_layout_set_render_percent(unsigned percent)
{
    g_render_percent = percent < 50u ? 50u : (percent > 100u ? 100u : percent);
    log("layout: render percent=%u", g_render_percent);
}

extern "C" unsigned browser_layout_render_percent(void)
{
    return g_render_percent;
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
    const bool frame_mode = g_opening_frame;   /* A12: вложенный документ <iframe> */
    engine *e = nullptr;
    try {
        e = new engine();
        if (frame_mode) {
            /* Вложенный документ: вьюпорт = прямоугольник iframe в CSS px,
             * канвас 1:1 по CSS-пикселям, без общего zoom — родитель сам
             * масштабирует канвас в свой прямоугольник при отрисовке. */
            e->layout_width = std::clamp(static_cast<int>(width), 32, 1280);
            e->layout_height = std::clamp(static_cast<int>(height), 32, 1024);
            e->canvas_width = e->layout_width;
            e->canvas_height = e->layout_height;
            e->zoom = 1.0f;
        } else {
            /* Поверхность = то, что реально выводит приставка: до 1280x1024 (4:3 и 5:4).
             * Страница занимает ВЕСЬ экран, а не 1220x664 внутри рамки. */
            e->layout_width = std::clamp(static_cast<int>(width), 320, 1280);
            e->layout_height = std::clamp(static_cast<int>(height), 180, 1024);
            const unsigned render = g_render_percent ? g_render_percent : 100u;
            e->canvas_width = std::clamp(static_cast<int>(std::lround(e->layout_width * render / 100.0)),
                                         200, e->layout_width);
            e->canvas_height = std::clamp(static_cast<int>(std::lround(e->layout_height * render / 100.0)),
                                          120, e->layout_height);
            e->zoom = zoom_from_percent();
        }
        e->load = load_css;
        e->fetch_image = load_image;
        e->base = url ? url : "";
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
            ":where(table, tr, td, th) { box-sizing: border-box; }"
            ":where(td:empty:not([width]), th:empty:not([width])) { width: 10px; }"
            ":where(table[align=center i]) { margin-left: auto; margin-right: auto; }"
            ":where(table[align=left i]) { float: left; }"
            ":where(table[align=right i]) { float: right; }"
            ":where(td[nowrap], th[nowrap]) { white-space: nowrap; }"
            ":where(tr[align=center], td[align=center], th[align=center]) { text-align: center; }"
            ":where(tr[align=left], td[align=left], th[align=left]) { text-align: left; }"
            ":where(tr[align=right], td[align=right], th[align=right]) { text-align: right; }"
            ":where(input, textarea, select) { box-sizing: border-box; min-width: 0; max-width: 100%; }"
            ":where(input, textarea, select, button) { background-color: white; border: 1px solid #767676; }"
            ":where(button, input[type=submit], input[type=button], input[type=reset]) { background-color: #efefef; }"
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

        if (!e->presentation_css.empty())
            hl_document_add_stylesheet(e->doc, e->presentation_css.c_str());
        for (size_t i = 0; i < e->css_texts.size(); ++i)
            hl_document_add_stylesheet(e->doc, e->css_texts[i].c_str());

        hl_text_metrics metrics = {cb_measure, cb_line, cb_ascent, e};
        log("layout: css loaded=%u skipped=%u bytes=%zu", e->stylesheets, e->css_skipped, e->css_bytes);
        const clock::time_point layout_started = clock::now();
        /* Раскладка — всегда в полном вьюпорте: render percent уменьшает только
         * поверхность растра, поэтому переносы строк и геометрия не меняются. */
        const float vp_w = static_cast<float>(e->layout_width);
        const float vp_h = static_cast<float>(e->layout_height);
        log("DEBUG VIEWPORT: width=%.0f height=%.0f", vp_w, vp_h);
        {
            /* A11: сколько в документе var() и @media и что из @media применилось. */
            css_feature_stats features;
            for (size_t i = 0; i < e->css_texts.size(); ++i)
                scan_css_features(e->css_texts[i], vp_w, vp_h, features);
            scan_css_features(e->inline_css, vp_w, vp_h, features);
            log("layout: vars=%u media=%u applied=%u", features.vars, features.media, features.applied);
        }
        const clock::time_point styles_started = clock::now();
        hl_document_resolve_styles_at(e->doc, vp_w, vp_h);
        const unsigned styles_ms = ms_since(styles_started);
        {
            double rebuild_ms = 0.0, resolve_ms = 0.0, text_copy_ms = 0.0;
            unsigned nodes = 0, text_nodes = 0;
            if (hl_document_style_timing(e->doc, &rebuild_ms, &resolve_ms, &text_copy_ms,
                                         &nodes, &text_nodes))
                log("layout: styles rebuild=%.0f resolve=%.0f text_copy=%.0f nodes=%u text=%u",
                    rebuild_ms, resolve_ms, text_copy_ms, nodes, text_nodes);
            double match_ms = 0.0, build_ms = 0.0, rules_total = 0.0;
            unsigned long long candidates = 0, elements = 0, multi_chain = 0;
            hl_cascade_timing(&match_ms, &build_ms);
            hl_cascade_counts(&rules_total, &candidates, &elements, &multi_chain);
            log("layout: styles match=%.0f build=%.0f rules=%.0f cand=%llu el=%llu multi=%llu "
                "cand_per_el=%.0f", match_ms, build_ms, rules_total, candidates, elements,
                multi_chain, elements ? static_cast<double>(candidates) / static_cast<double>(elements) : 0.0);
        }
        /* A9: Grid. Решение — вариант A: страницы с display:grid идут путём
         * htmlayout (он раскладывает grid), обычные — текущим основным путём
         * (в этой сборке это тоже lexbor + htmlayout, M4 не затронут).
         * Проверка — по вычисленному стилю, до раскладки. */
        e->grid_nodes = count_grid_nodes(e->doc);
        if (e->grid_nodes)
            log("render: path=htmlayout reason=grid nodes=%u", e->grid_nodes);
        else
            log("render: path=htmlayout reason=default nodes=0");
        const clock::time_point boxes_started = clock::now();
        hl_document_layout(e->doc, vp_w, vp_h, &metrics);
        const unsigned boxes_ms = ms_since(boxes_started);
        log("layout: styles ms=%u boxes ms=%u", styles_ms, boxes_ms);
        {
            /* Разложение самого прохода раскладки: поток / absolute / hit-bounds
             * и счётчики — по ним видно, что именно стоит 3,9 с. */
            hl_layout_stats stats{};
            if (hl_layout_stats_last(&stats))
                log("layout: boxes tree=%.0f absolute=%.0f hit=%.0f visits=%u laid=%u reused=%u "
                    "revisits=%u lookups=%llu misses=%llu shapes=%llu/%llu resolves=%llu "
                    "res_hits=%llu res_us=%llu",
                    stats.tree_ms, stats.absolute_ms, stats.hit_bounds_ms, stats.visits,
                    stats.laid_out, stats.reused, stats.revisits, stats.style_lookups,
                    stats.style_misses, stats.text_shaped, stats.text_measures,
                    stats.length_resolves, stats.length_hits, stats.length_us);
        }
        log("layout: measure calls=%u cached=%u unique=%zu shaped_us=%llu", e->measure_calls,
            e->measure_cached, e->measure_cache.size(), (unsigned long long)e->measure_shaped_us);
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
        e->timing_style = true;
        e->collect(hl_document_get_root(e->doc), root_clip, 0, 0, 0.0f, 0.0f, initial, false, false);
        e->timing_style = false;
        const unsigned collect_ms = ms_since(list_started);
        if (e->items.empty() && e->grid_nodes) {
            /* A9: grid-страница не дала ни одного элемента отрисовки (пустой
             * экран). Не сдаёмся: повторяем каскад и раскладку с block-fallback
             * для grid-контейнеров — содержимое должно остаться видимым. */
            log("render: path=htmlayout reason=grid-fallback nodes=%u", e->grid_nodes);
            hl_document_add_stylesheet(e->doc, "* { display: block !important; }");
            hl_document_resolve_styles_at(e->doc, vp_w, vp_h);
            hl_document_layout(e->doc, vp_w, vp_h, &metrics);
            hl_document_apply_overflow_clipping(e->doc);
            if (hl_node *root = hl_document_get_root(e->doc)) {
                e->items.clear();
                e->timing_style = true;
                e->collect(root, root_clip, 0, 0, 0.0f, 0.0f, initial, false, false);
                e->timing_style = false;
            }
            if (!e->items.empty())
                log("render: path=htmlayout reason=grid-fallback items=%zu", e->items.size());
        }
        if (e->items.empty()) {
            log("layout: no paintable content, falling back to page status or text");
            browser_layout_close(reinterpret_cast<struct browser_layout *>(e));
            return nullptr;
        }
        const clock::time_point fit_started = clock::now();
        e->apply_fit_scale();               /* сжатие под ширину экрана до сортировки и растера */
        const unsigned fit_ms = ms_since(fit_started);
        const clock::time_point sort_started = clock::now();
        e->sort_items();
#ifdef XB360_LAYOUT_HTMLAYOUT
        e->init_composite_layers();
#endif
        const unsigned sort_ms = ms_since(sort_started);
        log("layout: list items=%zu height=%d ms=%u collect=%u fit=%u sort=%u style_reads=%u "
            "text_us=%llu style_us=%llu style_all_us=%llu box_us=%llu runs_us=%llu",
            e->items.size(), e->content_height, ms_since(list_started), collect_ms, fit_ms, sort_ms,
            e->style_calls, (unsigned long long)e->text_us, (unsigned long long)e->style_us,
            (unsigned long long)e->style_all_us, (unsigned long long)e->box_us,
            (unsigned long long)e->runs_us);
        {
            unsigned rounded = 0, shaded = 0, shadowed = 0;
            for (const paint_item &item : e->items) {
                if (item.kind == item_rect && item.radius > 0.5f)
                    ++rounded;
                if (item.kind == item_rect && item.gradient >= 0)
                    ++shaded;
                if (item.kind == item_shadow)
                    ++shadowed;
            }
            log("layout: extras rounded=%u gradients=%u shadows=%u", rounded, shaded, shadowed);
        if (const unsigned long long api_errors = hl_api_error_count())
            log("layout: api_errors=%llu", api_errors);
        }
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
        log("layout: images requested=%u decoded=%u fetch_failed=%u decode_failed=%u skipped=%u drawn=%u culled=%u bg=%u",
            e->images_requested, e->images_decoded, e->images_failed, 0u, e->images_skipped, e->items_drawn,
            e->items_culled, e->images_bg);
        if (debug_options().dump) {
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

extern "C" unsigned browser_layout_export_rects(const struct browser_layout *layout,
                                                browser_rect_emit emit, void *user)
{
    const engine *e = reinterpret_cast<const engine *>(layout);
    if (!e || !e->doc || !emit)
        return 0;
    unsigned count = 0;
    struct walker {
        const engine *e;
        browser_rect_emit emit;
        void *user;
        unsigned *count;
        void visit(hl_node *n, float pox, float poy) const
        {
            if (!n)
                return;
            hl_box box;
            if (!hl_node_get_box(n, &box))
                return;
            const float abs_x = pox + box.content_rect.x;
            const float abs_y = poy + box.content_rect.y;
            if (!hl_node_is_text(n)) {
                const auto *ref = static_cast<const node_ref *>(hl_node_get_userdata(n));
                if (ref && ref->dom && ref->dom->type == LXB_DOM_NODE_TYPE_ELEMENT) {
                    size_t serial_length = 0;
                    const lxb_char_t *serial = lxb_dom_element_get_attribute(
                        lxb_dom_interface_element(ref->dom), (const lxb_char_t *)"data-xbw-node", 13,
                        &serial_length);
                    if (serial && serial_length && serial_length < 12) {
                        char key[12];
                        memcpy(key, serial, serial_length);
                        key[serial_length] = 0;
                        const hl_edges &pad = box.padding;
                        const hl_edges &border = box.border;
                        const float x = abs_x - pad.left - border.left;
                        const float y = abs_y - pad.top - border.top;
                        const float w = box.content_rect.width + pad.left + pad.right +
                                        border.left + border.right;
                        const float h = box.content_rect.height + pad.top + pad.bottom +
                                        border.top + border.bottom;
                        emit(user, key, x, y, w > 0.0f ? w : 0.0f, h > 0.0f ? h : 0.0f);
                        ++*count;
                    }
                }
            }
            const size_t children = hl_node_child_count(n);
            for (size_t i = 0; i < children; ++i)
                visit(hl_node_child_at(n, i), abs_x, abs_y);
        }
    };
    walker w{e, emit, user, &count};
    w.visit(hl_document_get_root(e->doc), 0.0f, 0.0f);
    (void)w.e;
    return count;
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
        for (auto &frame : e->frames)
            browser_image_release(&frame.image);
        e->frames.clear();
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
