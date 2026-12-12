/* SPDX-License-Identifier: GPL-2.0-only */
#include "layout_litehtml.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "litehtml.h"

extern "C" int resolve_page_link(const char *base, const char *href, char *url, size_t length);

namespace {
browser_layout_logger g_layout_logger = nullptr;

void layout_log(const char *format, ...)
{
    if (!g_layout_logger)
        return;
    char line[256];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    g_layout_logger("%s", line);
}

unsigned layout_ms_since(std::chrono::steady_clock::time_point started)
{
    using clock = std::chrono::steady_clock;
    return static_cast<unsigned>(
        std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - started).count());
}
} // namespace

extern "C" void browser_layout_set_logger(browser_layout_logger logger)
{
    g_layout_logger = logger;
}

/* Путь litehtml масштабом не управляет (там это делал text zoom в UI);
 * функции существуют, чтобы console.c собирался с любым движком. */
extern "C" void browser_layout_set_zoom_percent(unsigned percent)
{
    (void)percent;
    layout_log("layout: zoom percent=%u ignored by litehtml engine", percent);
}

extern "C" unsigned browser_layout_zoom_percent(void)
{
    return 100u;
}
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include "markup_prune.h"

#ifdef XB360_WOFF2
#include "woff2/decode.h"
#include <cstdint>
#endif
#ifdef XB360_HARFBUZZ
#include "hb.h"
#endif

namespace {
constexpr unsigned default_width = 600;
constexpr unsigned default_height = 360;
constexpr int scroll_limit = 20000;
constexpr int page_limit = 2 * 1024 * 1024;

int coord(litehtml::pixel_t value)
{
    double n = value.value();
    if (!std::isfinite(n))
        return 0;
    return static_cast<int>(std::clamp(n, -100000.0, 100000.0));
}

struct bounds {
    int left, top, right, bottom;
};

enum typeface_kind {
    TYPEFACE_REGULAR, TYPEFACE_BOLD, TYPEFACE_ITALIC, TYPEFACE_BOLD_ITALIC, TYPEFACE_MONO,
    TYPEFACE_COUNT
};

/* Test67: сложные письменности (арабский, иврит, индийские) нельзя рисовать
 * по одной кодовой точке — нужен HarfBuzz. Латиница и кириллица идут старым
 * быстрым путём, чтобы не потерять скорость. */
static bool complex_text(const char *text)
{
    const char *at = text;
    while (*at) {
        unsigned low = static_cast<unsigned char>(*at);
        unsigned cp;
        if (low < 0x80) {
            cp = low;
            at += 1;
        } else if ((low & 0xE0) == 0xC0) {
            cp = ((low & 0x1F) << 6) | (static_cast<unsigned char>(at[1]) & 0x3F);
            at += 2;
        } else if ((low & 0xF0) == 0xE0) {
            cp = ((low & 0x0F) << 12) | ((static_cast<unsigned char>(at[1]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(at[2]) & 0x3F);
            at += 3;
        } else {
            cp = ((low & 0x07) << 18) | ((static_cast<unsigned char>(at[1]) & 0x3F) << 12) |
                 ((static_cast<unsigned char>(at[2]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(at[3]) & 0x3F);
            at += 4;
        }
        if ((cp >= 0x0590 && cp <= 0x08FF) ||   /* Hebrew, Arabic, Syriac, Thaana */
            (cp >= 0x0900 && cp <= 0x0DFF) ||   /* Indic */
            (cp >= 0x0E00 && cp <= 0x0FFF) ||   /* Thai, Lao, Tibetan */
            (cp >= 0x1000 && cp <= 0x109F) ||   /* Myanmar */
            (cp >= 0x1780 && cp <= 0x17FF))     /* Khmer */
            return true;
    }
    return false;
}

struct typeface {
    std::vector<unsigned char> bytes;
    stbtt_fontinfo info{};
    bool ready = false;
};

struct font {
    float scale;
    int ascent;
    bool underline;
    int kind;
    int size;
};

uint32_t mix(uint32_t old, litehtml::web_color color, unsigned coverage)
{
    unsigned a = coverage * color.alpha / 255, b = 255 - a;
    unsigned r = (((old >> 16) & 255) * b + color.red * a) / 255;
    unsigned g = (((old >> 8) & 255) * b + color.green * a) / 255;
    unsigned bl = ((old & 255) * b + color.blue * a) / 255;
    return 0xff000000u | r << 16 | g << 8 | bl;
}

unsigned next_character(const char *&text)
{
    unsigned lead = static_cast<unsigned char>(*text++);
    if (lead < 0x80)
        return lead;
    int count = lead >= 0xc2 && lead < 0xe0 ? 1 :
                lead >= 0xe0 && lead < 0xf0 ? 2 : lead >= 0xf0 && lead <= 0xf4 ? 3 : 0;
    if (!count)
        return 0xfffd;
    unsigned code = lead & (0x7f >> (count + 1));
    while (count--) {
        unsigned byte = static_cast<unsigned char>(*text);
        if ((byte & 0xc0) != 0x80)
            return 0xfffd;
        ++text;
        code = (code << 6) | (byte & 0x3f);
    }
    return code;
}

char *decode_data_image(std::string_view url, size_t *size)
{
    size_t comma = url.find(',');
    if (comma == std::string_view::npos || comma > 64)
        return nullptr;
    auto mime = url.substr(5, comma - 5);
    static constexpr std::string_view base64_marker = ";base64";
    bool base64 = mime.size() >= base64_marker.size() &&
                  mime.substr(mime.size() - base64_marker.size()) == base64_marker;
    if (base64)
        mime.remove_suffix(base64_marker.size());
    if (mime != "image/svg+xml" && mime != "image/png" && mime != "image/jpeg" &&
        mime != "image/gif" && mime != "image/webp")
        return nullptr;

    auto data = url.substr(comma + 1);
    std::unique_ptr<char, decltype(&std::free)> output(static_cast<char *>(std::malloc(data.size() + 1)), std::free);
    if (!output)
        return nullptr;
    constexpr char digits[] = "0123456789abcdef";
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t written = 0;
    unsigned value = 0, bits = 0;
    for (size_t i = 0; i < data.size(); ++i) {
        unsigned char c = data[i];
        if (c == '%') {
            if (i + 2 >= data.size())
                return nullptr;
            auto hex = [&](unsigned char digit) {
                const char *found = std::strchr(digits, digit >= 'A' && digit <= 'F' ? digit + 32 : digit);
                return found && *found ? static_cast<int>(found - digits) : -1;
            };
            int hi = hex(data[i + 1]), lo = hex(data[i + 2]);
            if (hi < 0 || lo < 0)
                return nullptr;
            c = static_cast<unsigned char>(16 * hi + lo);
            i += 2;
        }
        if (!base64) {
            output.get()[written++] = static_cast<char>(c);
            continue;
        }
        if (c == '=')
            break;
        const char *index = std::strchr(alphabet, c);
        if (!index || !*index)
            return nullptr;
        value = (value << 6) | static_cast<unsigned>(index - alphabet);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            output.get()[written++] = static_cast<char>(value >> bits);
        }
    }
    *size = written;
    return output.release();
}

/* Test69: глифы растеризовались заново при каждой перерисовке — на скролле это
 * десятки тысяч stbtt-вызовов в секунду на Xenon.  Кэш хранит уже готовую маску
 * (key = гарнитура + размер + кодовая точка).  Переполнение сбрасывает весь кэш:
 * просто и без аллокатора. */
struct glyph_slot {
    int code;
    int size;
    int kind;
    int x0, y0, width, height, advance;
    unsigned char *bits;
};

struct glyph_cache {
    static constexpr size_t LIMIT = 8192;
    static constexpr size_t BYTES = 3 * 1024 * 1024;
    std::vector<glyph_slot> slots;          /* открытая адресация, размер — степень 2 */
    std::vector<unsigned char> arena;
    size_t used = 0;
    size_t filled = 0;

    glyph_cache() : slots(8192), arena(BYTES) {}

    static size_t hash_of(int kind, int size, int code)
    {
        unsigned long long value = (unsigned long long)(kind + 1) * 1000003ull +
            (unsigned long long)(size + 1) * 8191ull + (unsigned long long)code;
        value ^= value >> 16;
        return static_cast<size_t>(value & (LIMIT - 1));
    }

    const glyph_slot* find(int kind, int size, int code) const
    {
        if (slots.empty())
            return nullptr;
        size_t index = hash_of(kind, size, code);
        for (size_t probe = 0; probe < 16; ++probe) {
            const glyph_slot& slot = slots[(index + probe) & (LIMIT - 1)];
            if (slot.bits && slot.kind == kind && slot.size == size && slot.code == code)
                return &slot;
            if (!slot.bits)
                return nullptr;
        }
        return nullptr;
    }

    void reset()
    {
        for (auto& slot : slots)
            slot.bits = nullptr;
        used = 0;
        filled = 0;
    }

    /* Выделяет слот под глиф w*h; возвращает nullptr, если места нет. */
    glyph_slot* store(int kind, int size, int code, int x0, int y0, int w, int h, int advance)
    {
        if (w <= 0 || h <= 0 || w > 96 || h > 96)
            return nullptr;
        size_t bytes = static_cast<size_t>(w) * h;
        if (used + bytes > arena.size()) {
            reset();
        }
        size_t index = hash_of(kind, size, code);
        for (size_t probe = 0; probe < 16; ++probe) {
            glyph_slot& slot = slots[(index + probe) & (LIMIT - 1)];
            if (!slot.bits || (slot.kind == kind && slot.size == size && slot.code == code)) {
                if (slot.bits)
                    used -= static_cast<size_t>(slot.width) * slot.height;
                else
                    ++filled;
                if (filled > LIMIT * 3 / 4)
                    reset();
                slot.kind = kind;
                slot.size = size;
                slot.code = code;
                slot.x0 = x0;
                slot.y0 = y0;
                slot.width = w;
                slot.height = h;
                slot.advance = advance;
                slot.bits = arena.data() + used;
                used += bytes;
                return &slot;
            }
        }
        reset();
        glyph_slot& slot = slots[index];
        slot.kind = kind;
        slot.size = size;
        slot.code = code;
        slot.x0 = x0;
        slot.y0 = y0;
        slot.width = w;
        slot.height = h;
        slot.advance = advance;
        slot.bits = arena.data() + used;
        used += bytes;
        ++filled;
        return &slot;
    }
};

bool load_typeface(const char *path, typeface& face)
{
    FILE *file = std::fopen(path, "rb");
    if (!file)
        return false;
    bool okay = false;
    if (std::fseek(file, 0, SEEK_END) == 0) {
        long size = std::ftell(file);
        if (size >= 32 && size <= 4 * 1024 * 1024 && std::fseek(file, 0, SEEK_SET) == 0) {
            face.bytes.resize(static_cast<size_t>(size));
            if (std::fread(face.bytes.data(), 1, face.bytes.size(), file) == face.bytes.size())
                okay = stbtt_InitFont(&face.info, face.bytes.data(), 0) != 0;
        }
    }
    std::fclose(file);
    face.ready = okay;
    return okay;
}
} // namespace

struct browser_layout final : litehtml::document_container {
    enum { WEB_FACE_LIMIT = 4 };
    typeface faces[TYPEFACE_COUNT];
    glyph_cache glyphs;
    typeface web_faces[WEB_FACE_LIMIT];
    std::string web_family[WEB_FACE_LIMIT];
    unsigned web_face_count = 0;
    size_t web_font_bytes = 0;
#ifdef XB360_HARFBUZZ
    hb_font_t *hb_fonts[TYPEFACE_COUNT + WEB_FACE_LIMIT] = {};

    hb_font_t *hb_font_of(int kind)
    {
        if (kind < 0 || kind >= TYPEFACE_COUNT + WEB_FACE_LIMIT)
            return nullptr;
        if (hb_fonts[kind])
            return hb_fonts[kind];
        typeface& tf = kind >= TYPEFACE_COUNT ? web_faces[kind - TYPEFACE_COUNT] : faces[kind];
        if (!tf.ready || tf.bytes.empty())
            return nullptr;
        hb_blob_t *blob = hb_blob_create(reinterpret_cast<const char *>(tf.bytes.data()),
                                         static_cast<unsigned>(tf.bytes.size()),
                                         HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        hb_face_t *face = hb_face_create(blob, 0);
        hb_blob_destroy(blob);
        hb_font_t *font = hb_font_create(face);
        hb_face_destroy(face);
        hb_fonts[kind] = font;
        return font;
    }

    struct shaped_glyph { unsigned glyph; float x, y, advance; };

    bool shape_text(int kind, const char *text, std::vector<shaped_glyph>& out)
    {
        hb_font_t *font = hb_font_of(kind);
        if (!font)
            return false;
        hb_buffer_t *buffer = hb_buffer_create();
        hb_buffer_add_utf8(buffer, text, -1, 0, -1);
        hb_buffer_guess_segment_properties(buffer);
        hb_shape(font, buffer, nullptr, 0);
        unsigned count = 0;
        const hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buffer, &count);
        const hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buffer, &count);
        if (!info || !pos) {
            hb_buffer_destroy(buffer);
            return false;
        }
        out.clear();
        out.reserve(count);
        for (unsigned i = 0; i < count; ++i)
            out.push_back({info[i].codepoint, float(pos[i].x_offset), float(pos[i].y_offset),
                           float(pos[i].x_advance)});
        hb_buffer_destroy(buffer);
        return true;
    }
#endif
    litehtml::document::ptr document;
    std::string base;
    std::string clicked;
    layout_resource load = nullptr, fetch_image = nullptr;
    struct picture {
        std::string url;
        browser_image image{};
    };
    picture pictures[128];
    std::vector<std::string> failed_picture_urls;
    unsigned image_attempts = 0;
    size_t picture_pixels = 0;
    size_t image_bytes = 0;
    unsigned decoded_image_count = 0;
    unsigned image_requested = 0;
    unsigned image_fetch_failed = 0;
    unsigned image_decode_failed = 0;
    unsigned image_deadline_skipped = 0;
    unsigned image_budget_skipped = 0;
    unsigned image_drawn = 0;
    unsigned image_draw_skipped = 0;
    unsigned image_culled = 0;
    unsigned image_budget = 0;
    int canvas_width, canvas_height;
    using clock = std::chrono::steady_clock;
    // Дедлайн взводится, когда layout реально начинает просить ресурсы, а не в
    // конструкторе: 1 МБ страница сжигает весь бюджет на парсе и CSS.
    clock::time_point resource_deadline{};
    const clock::time_point hard_stop = clock::now() + std::chrono::seconds(20);
    /* Замер на консоли: парс 1,12 МБ Wikipedia = 11,6 с против 0,52 с на x86 (×22).
     * Шесть современных CSS могут стоить дороже самой страницы, поэтому у CSS
     * отдельный бюджет времени и байт. */
    /* Test70 #3: css_deadline в конструкторе убран — он взводился до парса и
     * истекал к первому import_css (applied=0, rest skipped).  Тот же класс бага,
     * что был у resource_deadline до Test59.  Остались только реальные лимиты:
     * 6 файлов и 512 КБ. */
    size_t css_bytes = 0;
    unsigned css_skipped = 0;
    unsigned css_budget_logged = 0;
    /* Test71: MDN подключает 17 маленьких файлов (478…25163 байт).  Предел 6
     * обрезал страницу-layout и sidebar, поэтому вёрстка разваливалась. */
    enum { CSS_FILE_LIMIT = 18, CSS_BYTE_LIMIT = 1024 * 1024 };
    bool deadline_armed = false;
    void arm_deadline() {
        if (!deadline_armed) {
            deadline_armed = true;
            resource_deadline = clock::now() + std::chrono::seconds(8);
        }
    }

    browser_layout(unsigned width, unsigned height) :
        canvas_width(static_cast<int>(std::clamp(width, 320u, 1220u))),
        canvas_height(static_cast<int>(std::clamp(height, 180u, 720u))) {}
    unsigned image_count = 0;
    unsigned stylesheet_count = 0;
    uint32_t *target = nullptr;
    int scroll = 0;
    unsigned paint_budget = 0;
    unsigned glyph_budget = 0;

    // Keep the typeface and adapter alive while litehtml releases its fonts.
    ~browser_layout() override {
        document.reset();
#ifdef XB360_HARFBUZZ
        for (auto *font : hb_fonts)
            if (font)
                hb_font_destroy(font);
#endif
        for (auto& picture : pictures)
            browser_image_release(&picture.image);
    }

    bounds clip_rect(const litehtml::position& pos, const litehtml::clipping *clip) const
    {
        bounds area{std::max(0, coord(pos.x)), std::max(0, coord(pos.y)),
                    std::min(canvas_width, coord(pos.right())), std::min(canvas_height, coord(pos.bottom()))};
        for (; clip; clip = clip->parent()) {
            const auto& box = clip->pos();
            if (clip->clips_x()) {
                area.left = std::max(area.left, coord(box.x));
                area.right = std::min(area.right, coord(box.right()));
            }
            if (clip->clips_y()) {
                area.top = std::max(area.top, coord(box.y));
                area.bottom = std::min(area.bottom, coord(box.bottom()));
            }
        }
        return area;
    }

    void fill(const litehtml::position& box, litehtml::web_color color, const litehtml::clipping *clip)
    {
        auto area = clip_rect(box, clip);
        if (area.left >= area.right || area.top >= area.bottom || !color.alpha)
            return;
        unsigned pixels = static_cast<unsigned>((area.right - area.left) * (area.bottom - area.top));
        if (pixels > paint_budget)
            return;
        paint_budget -= pixels;
        for (int y = area.top; y < area.bottom; ++y) {
            uint32_t *line = target + y * canvas_width;
            if (color.alpha == 255) {
                uint32_t value = 0xff000000u | unsigned(color.red) << 16 | unsigned(color.green) << 8 | color.blue;
                std::fill(line + area.left, line + area.right, value);
            } else {
                for (int x = area.left; x < area.right; ++x)
                    line[x] = mix(line[x], color, 255);
            }
        }
    }

    const stbtt_fontinfo& face_of(int kind) const
    {
        if (kind >= TYPEFACE_COUNT)
            return web_faces[kind - TYPEFACE_COUNT].info;
        return faces[kind].info;
    }

    static std::string normalize_family(const std::string& value)
    {
        std::string out;
        out.reserve(value.size());
        for (char ch : value) {
            unsigned char c = static_cast<unsigned char>(ch);
            if (c == '\'' || c == '"' || c == ' ')
                continue;
            out.push_back(static_cast<char>(std::tolower(c)));
        }
        return out;
    }

    int face_for(const litehtml::font_description& desc) const
    {
        const std::string family = normalize_family(desc.family);
        /* Test66: @font-face важнее встроенных TTF. */
        for (unsigned i = 0; i < web_face_count; ++i) {
            if (!web_faces[i].ready || web_family[i].empty())
                continue;
            const std::string& name = web_family[i];
            if (family == name || family.find(name) != std::string::npos ||
                name.find(family) != std::string::npos)
                return static_cast<int>(i) + TYPEFACE_COUNT;
        }
        const bool bold = desc.weight >= 600;
        const bool italic = desc.style != litehtml::font_style_normal;
        int kind = bold ? (italic ? TYPEFACE_BOLD_ITALIC : TYPEFACE_BOLD)
                        : (italic ? TYPEFACE_ITALIC : TYPEFACE_REGULAR);
        if (!faces[kind].ready)
            kind = bold ? TYPEFACE_BOLD : TYPEFACE_REGULAR;
        if (!faces[kind].ready)
            kind = TYPEFACE_REGULAR;
        if (faces[TYPEFACE_MONO].ready &&
            (family.find("mono") != std::string::npos ||
             family.find("courier") != std::string::npos ||
             family.find("consol") != std::string::npos ||
             family.find("menlo") != std::string::npos))
            kind = TYPEFACE_MONO;
        return kind;
    }

    litehtml::uint_ptr create_font(const litehtml::font_description& desc, const litehtml::document*,
                                  litehtml::font_metrics *metrics) override
    {
        int size = std::clamp(coord(desc.size), 6, 72);
        const int kind = face_for(desc);
        const stbtt_fontinfo& face = face_of(kind);
        float scale = stbtt_ScaleForMappingEmToPixels(&face, static_cast<float>(size));
        int ascent, descent, gap, advance, bearing;
        stbtt_GetFontVMetrics(&face, &ascent, &descent, &gap);
        stbtt_GetCodepointHMetrics(&face, '0', &advance, &bearing);
        auto *result = new font{scale, static_cast<int>(std::ceil(ascent * scale)),
                                bool(desc.decoration_line & litehtml::text_decoration_line_underline),
                                kind, size};
        *metrics = {};
        metrics->font_size = litehtml::pixel_t(size);
        metrics->ascent = litehtml::pixel_t(result->ascent);
        metrics->descent = litehtml::pixel_t(static_cast<int>(std::ceil(-descent * scale)));
        metrics->height = metrics->ascent + metrics->descent;
        metrics->x_height = litehtml::pixel_t(size / 2);
        metrics->ch_width = litehtml::pixel_t(static_cast<int>(advance * scale));
        return reinterpret_cast<litehtml::uint_ptr>(result);
    }

    void delete_font(litehtml::uint_ptr handle) override { delete reinterpret_cast<font *>(handle); }

    litehtml::pixel_t text_width(const char *text, litehtml::uint_ptr handle) override
    {
        const auto *style = reinterpret_cast<const font *>(handle);
        const stbtt_fontinfo& face = face_of(style->kind);
#ifdef XB360_HARFBUZZ
        if (complex_text(text)) {
            std::vector<shaped_glyph> glyphs;
            if (shape_text(style->kind, text, glyphs)) {
                float width = 0;
                for (const auto& glyph : glyphs)
                    width += glyph.advance;
                return litehtml::pixel_t(static_cast<int>(std::round(width * style->scale)));
            }
        }
#endif
        int width = 0;
        while (*text) {
            int advance, bearing;
            stbtt_GetCodepointHMetrics(&face, next_character(text), &advance, &bearing);
            width += static_cast<int>(std::round(advance * style->scale));
        }
        return litehtml::pixel_t(width);
    }

    void draw_text(litehtml::uint_ptr, const char *text, litehtml::uint_ptr handle, litehtml::web_color color,
                   const litehtml::position& box, const litehtml::clipping *clip) override
    {
        const auto *style = reinterpret_cast<const font *>(handle);
        const stbtt_fontinfo& face = face_of(style->kind);
        int pen = coord(box.x), origin = pen;
        int baseline = coord(box.y) + style->ascent;
        auto area = clip_rect({litehtml::pixel_t(0), litehtml::pixel_t(0),
                              litehtml::pixel_t(canvas_width), litehtml::pixel_t(canvas_height)}, clip);
        unsigned char glyph[96 * 96];
#ifdef XB360_HARFBUZZ
        if (complex_text(text)) {
            std::vector<shaped_glyph> shaped;
            if (shape_text(style->kind, text, shaped)) {
                for (const auto& item : shaped) {
                    if (!glyph_budget || pen >= area.right)
                        break;
                    int x0, y0, x1, y1;
                    stbtt_GetGlyphBitmapBox(&face, static_cast<int>(item.glyph), style->scale, style->scale,
                                            &x0, &y0, &x1, &y1);
                    int w = x1 - x0, h = y1 - y0;
                    int x = pen + static_cast<int>(std::round(item.x * style->scale)) + x0;
                    int y = baseline - static_cast<int>(std::round(item.y * style->scale)) + y0;
                    if (w > 0 && w <= 96 && h > 0 && h <= 96 && x < area.right && x + w > area.left &&
                        y < area.bottom && y + h > area.top && unsigned(w * h) <= glyph_budget) {
                        glyph_budget -= unsigned(w * h);
                        stbtt_MakeGlyphBitmap(&face, glyph, w, h, w, style->scale, style->scale,
                                              static_cast<int>(item.glyph));
                        for (int row = std::max(0, area.top - y); row < std::min(h, area.bottom - y); ++row)
                            for (int col = std::max(0, area.left - x); col < std::min(w, area.right - x); ++col) {
                                auto& pixel = target[(y + row) * canvas_width + x + col];
                                pixel = mix(pixel, color, glyph[row * w + col]);
                            }
                    }
                    pen += static_cast<int>(std::round(item.advance * style->scale));
                }
                using litehtml::pixel_t;
                if (style->underline)
                    fill({pixel_t(origin), pixel_t(baseline + 1), pixel_t(pen - origin), pixel_t(1)}, color, clip);
                return;
            }
        }
#endif
        for (; *text && pen < area.right && glyph_budget; ) {
            int code = static_cast<int>(next_character(text));
            int advance = 0, bearing = 0;
            const glyph_slot* cached = glyphs.find(style->kind, style->size, code);
            if (cached) {
                advance = cached->advance;
                int x = pen + cached->x0, y = baseline + cached->y0;
                int w = cached->width, h = cached->height;
                if (w > 0 && h > 0 && x < area.right && x + w > area.left &&
                    y < area.bottom && y + h > area.top) {
                    for (int row = std::max(0, area.top - y); row < std::min(h, area.bottom - y); ++row)
                        for (int col = std::max(0, area.left - x); col < std::min(w, area.right - x); ++col) {
                            auto& pixel = target[(y + row) * canvas_width + x + col];
                            pixel = mix(pixel, color, cached->bits[row * w + col]);
                        }
                }
                pen += static_cast<int>(std::round(advance * style->scale));
                continue;
            }
            int x0, y0, x1, y1;
            stbtt_GetCodepointBitmapBox(&face, code, style->scale, style->scale, &x0, &y0, &x1, &y1);
            int w = x1 - x0, h = y1 - y0;
            int x = pen + x0, y = baseline + y0;
            bool worth_caching = w > 0 && w <= 96 && h > 0 && h <= 96;
            if (worth_caching) {
                unsigned char *bits = nullptr;
                int metrics = 0, metrics_bearing = 0;
                stbtt_GetCodepointHMetrics(&face, code, &metrics, &metrics_bearing);
                glyph_slot *slot = glyphs.store(style->kind, style->size, code, x0, y0, w, h, metrics);
                if (slot && slot->bits) {
                    bits = slot->bits;
                    stbtt_MakeGlyphBitmapSubpixel(&face, bits, w, h, w, style->scale, style->scale,
                                                  0.f, 0.f, stbtt_FindGlyphIndex(&face, code));
                    advance = slot->advance;
                }
                if (!bits) {
                    stbtt_MakeCodepointBitmap(&face, glyph, w, h, w, style->scale, style->scale, code);
                    bits = glyph;
                }
                if (x < area.right && x + w > area.left && y < area.bottom && y + h > area.top &&
                    unsigned(w * h) <= glyph_budget) {
                    glyph_budget -= unsigned(w * h);
                    for (int row = std::max(0, area.top - y); row < std::min(h, area.bottom - y); ++row)
                        for (int col = std::max(0, area.left - x); col < std::min(w, area.right - x); ++col) {
                            auto& pixel = target[(y + row) * canvas_width + x + col];
                            pixel = mix(pixel, color, bits[row * w + col]);
                        }
                }
            }
            stbtt_GetCodepointHMetrics(&face, code, &advance, &bearing);
            pen += static_cast<int>(std::round(advance * style->scale));
        }
        using litehtml::pixel_t;
        if (style->underline)
            fill({pixel_t(origin), pixel_t(baseline + 1), pixel_t(pen - origin), pixel_t(1)}, color, clip);
    }

    litehtml::pixel_t pt_to_px(float pt) const override { return litehtml::pixel_t(pt * 4 / 3); }
    litehtml::pixel_t get_default_font_size() const override { return litehtml::pixel_t(16); }
    const char* get_default_font_name() const override { return "DejaVu Sans"; }

    void draw_list_marker(litehtml::uint_ptr, const litehtml::list_marker& marker,
                          const litehtml::clipping *clip) override
    {
        using litehtml::pixel_t;
        fill({marker.pos.x, marker.pos.y, pixel_t(4), pixel_t(4)}, marker.color, clip);
    }
    litehtml::uint_ptr load_image(const std::string& src, const std::string& css_base, bool) override
    {
        ++image_requested;
        bool embedded = src.compare(0, 5, "data:") == 0;
        if (src.empty() || (embedded ? src.size() > 24 * 1024 : !fetch_image || src.size() >= 512))
            return 0;
        const std::string& origin = css_base.empty() ? base : css_base;
        char absolute[512];
        std::string url = !embedded && !resolve_page_link(origin.c_str(), src.c_str(), absolute, sizeof(absolute))
            ? absolute : src;
        for (unsigned i = 0; i < image_count; ++i)
            if (pictures[i].url == url)
                return pictures[i].image.pixels ? i + 1 : 0;
        if (std::find(failed_picture_urls.begin(), failed_picture_urls.end(), url) != failed_picture_urls.end())
            return 0;
        constexpr unsigned attempt_limit = 256;
        constexpr size_t encoded_limit = 4 * 1024 * 1024;
        constexpr size_t pixel_limit = 4 * 1024 * 1024;
        constexpr size_t byte_limit = 8 * 1024 * 1024;
        if (image_count >= sizeof(pictures) / sizeof(*pictures) || picture_pixels >= pixel_limit ||
            image_bytes >= byte_limit || image_attempts >= attempt_limit) {
            ++image_budget_skipped;
            return 0;
        }
        arm_deadline();
        if (image_attempts >= 20 && clock::now() >= resource_deadline) {
            ++image_deadline_skipped;
            return 0;
        }
        if (clock::now() >= hard_stop)
            return 0;
        size_t bytes = 0;
        ++image_attempts;
        char *payload = embedded ? decode_data_image(url, &bytes) : fetch_image(origin.c_str(), url.c_str(), &bytes);
        std::unique_ptr<char, decltype(&std::free)> data(payload, std::free);
        if (!data || !bytes) {
            failed_picture_urls.push_back(std::move(url));
            ++image_fetch_failed;
            return 0;
        }
        if (bytes > encoded_limit || bytes > byte_limit - image_bytes) {
            failed_picture_urls.push_back(std::move(url));
            ++image_budget_skipped;
            return 0;
        }
        // Charge received bytes even when decoding fails.
        image_bytes += bytes;
        unsigned index = image_count;
        auto& picture = pictures[index];
        picture.url = url;
        /* Test74: трасса перед декодом — обрыв лога сразу после этой строки
         * означает падение внутри image_decode (JPEG/GIF/BMP). */
        layout_log("layout: image decode begin bytes=%zu url=%s", bytes, url.c_str());
        if (browser_image_decode_page(data.get(), bytes, &picture.image) != IMAGE_READY) {
            browser_image_release(&picture.image);
            failed_picture_urls.push_back(std::move(picture.url));
            picture.url.clear();
            ++image_decode_failed;
            return 0;
        }
        size_t pixels = static_cast<size_t>(picture.image.width) * picture.image.height;
        if (!pixels || pixels > pixel_limit - picture_pixels) {
            browser_image_release(&picture.image);
            failed_picture_urls.push_back(std::move(picture.url));
            picture.url.clear();
            ++image_budget_skipped;
            return 0;
        }
        ++image_count;
        ++decoded_image_count;
        picture_pixels += pixels;
        return index + 1;
    }
    void get_image_size(litehtml::uint_ptr id, litehtml::size& size) override
    {
        size = {};
        if (id && id <= image_count) {
            const auto& image = pictures[id - 1].image;
            size.width = litehtml::pixel_t(static_cast<int>(image.width));
            size.height = litehtml::pixel_t(static_cast<int>(image.height));
        }
    }
    void draw_image(litehtml::uint_ptr, const litehtml::background_layer& layer, litehtml::uint_ptr id,
                    const litehtml::clipping* clip) override
    {
        if (!id || id > image_count)
            return;
        const auto& image = pictures[id - 1].image;
        if (!image.pixels)
            return;
        const auto& box = layer.origin_box;
        int left = coord(box.x), top = coord(box.y), width = coord(box.width), height = coord(box.height);
        if (width <= 0 || height <= 0)
            return;
        auto area = clip_rect(layer.clip_box, clip);
        bool repeat_x = layer.repeat == litehtml::background_repeat_repeat ||
                        layer.repeat == litehtml::background_repeat_repeat_x;
        bool repeat_y = layer.repeat == litehtml::background_repeat_repeat ||
                        layer.repeat == litehtml::background_repeat_repeat_y;
        if (!repeat_x) {
            area.left = std::max(area.left, left);
            area.right = std::min(area.right, left + width);
        }
        if (!repeat_y) {
            area.top = std::max(area.top, top);
            area.bottom = std::min(area.bottom, top + height);
        }
        if (area.left >= area.right || area.top >= area.bottom) {
            if (!(repeat_x || repeat_y))
                ++image_culled;
            return;
        }
        unsigned pixels = static_cast<unsigned>((area.right - area.left) * (area.bottom - area.top));
        /* Backgrounds and content images have separate budgets so a tiled page
         * background cannot starve the actual <img> elements. */
        unsigned &budget = (repeat_x || repeat_y) ? paint_budget : image_budget;
        if (pixels > budget) {
            if (!(repeat_x || repeat_y))
                ++image_draw_skipped;
            return;
        }
        budget -= pixels;
        if (!(repeat_x || repeat_y))
            ++image_drawn;
        auto offset = [](int coordinate, int origin, int extent, bool repeat) {
            int value = coordinate - origin;
            if (repeat) {
                value %= extent;
                if (value < 0)
                    value += extent;
            }
            return static_cast<unsigned>(value);
        };
        for (int y = area.top; y < area.bottom; ++y) {
            unsigned row = offset(y, top, height, repeat_y) * image.height / static_cast<unsigned>(height);
            for (int x = area.left; x < area.right; ++x) {
                unsigned col = offset(x, left, width, repeat_x) * image.width / static_cast<unsigned>(width);
                uint32_t pixel = image.pixels[row * image.width + col];
                unsigned alpha = pixel >> 24;
                auto& dest = target[y * canvas_width + x];
                if (alpha == 255)
                    dest = pixel;
                else if (alpha)
                    dest = mix(dest, litehtml::web_color((pixel >> 16) & 255, (pixel >> 8) & 255,
                                                        pixel & 255, alpha), 255);
            }
        }
    }
    void draw_solid_fill(litehtml::uint_ptr, const litehtml::background_layer& layer, const litehtml::web_color& color,
                         const litehtml::clipping* clip) override { fill(layer.clip_box, color, clip); }
    void draw_linear_gradient(litehtml::uint_ptr, const litehtml::background_layer& layer,
                              const litehtml::background_layer::linear_gradient& gradient,
                              const litehtml::clipping* clip) override
    {
        const auto& stops = gradient.color_points;
        if (stops.empty())
            return;
        auto area = clip_rect(layer.clip_box, clip);
        float dx = gradient.end.x - gradient.start.x, dy = gradient.end.y - gradient.start.y;
        float length = dx * dx + dy * dy;
        if (stops.size() == 1 || stops.size() > 32 || !std::isfinite(length) || length < 1.f) {
            fill(layer.clip_box, stops.front().color, clip);
            return;
        }
        if (area.left >= area.right || area.top >= area.bottom)
            return;
        unsigned pixels = static_cast<unsigned>((area.right - area.left) * (area.bottom - area.top));
        if (pixels > paint_budget)
            return;
        paint_budget -= pixels;
        float step_x = dx / length, step_y = dy / length;
        auto channel = [](unsigned a, unsigned b, float t) {
            return static_cast<unsigned char>(a * (1.f - t) + b * t + .5f);
        };
        for (int y = area.top; y < area.bottom; ++y) {
            float t = (area.left - gradient.start.x) * step_x + (y - gradient.start.y) * step_y;
            for (int x = area.left; x < area.right; ++x, t += step_x) {
                size_t stop = 1;
                while (stop + 1 < stops.size() && t > stops[stop].offset)
                    ++stop;
                const auto& a = stops[stop - 1];
                const auto& b = stops[stop];
                float f = b.offset > a.offset ? std::clamp((t - a.offset) / (b.offset - a.offset), 0.f, 1.f) : 1.f;
                auto color = litehtml::web_color(channel(a.color.red, b.color.red, f),
                                                channel(a.color.green, b.color.green, f),
                                                channel(a.color.blue, b.color.blue, f),
                                                channel(a.color.alpha, b.color.alpha, f));
                auto& pixel = target[y * canvas_width + x];
                pixel = mix(pixel, color, 255);
            }
        }
    }
    void draw_radial_gradient(litehtml::uint_ptr, const litehtml::background_layer&,
                              const litehtml::background_layer::radial_gradient&, const litehtml::clipping*) override {}
    void draw_conic_gradient(litehtml::uint_ptr, const litehtml::background_layer&,
                             const litehtml::background_layer::conic_gradient&, const litehtml::clipping*) override {}
    void draw_borders(litehtml::uint_ptr, const litehtml::borders& b, const litehtml::position& p, bool,
                      const litehtml::clipping* clip) override
    {
        fill({p.x, p.y, b.left.width, p.height}, b.left.color, clip);
        fill({p.right() - b.right.width, p.y, b.right.width, p.height}, b.right.color, clip);
        fill({p.x, p.y, p.width, b.top.width}, b.top.color, clip);
        fill({p.x, p.bottom() - b.bottom.width, p.width, b.bottom.width}, b.bottom.color, clip);
    }
    void draw_combobox_marker(litehtml::uint_ptr, const litehtml::position&, const litehtml::web_color&,
                              const litehtml::clipping*) override {}
    void draw_checkbox_marker(litehtml::uint_ptr, const litehtml::position&, const litehtml::web_color&,
                              const litehtml::clipping*) override {}
    void set_caption(const char*) override {}
    void set_base_url(const char *href) override
    {
        char absolute[512];
        if (href && !resolve_page_link(base.c_str(), href, absolute, sizeof(absolute)))
            base = absolute;
    }
    void link(const litehtml::document::ptr&, const litehtml::element::ptr&) override {}
    void on_anchor_click(const char *url, const litehtml::element::ptr&) override { clicked = url ? url : ""; }
    void on_mouse_event(const litehtml::element::ptr&, litehtml::mouse_event) override {}
    void set_cursor(const char*) override {}
    void transform_text(std::string&, litehtml::text_transform) override {}
    void collect_font_faces(const std::string& css, const std::string& origin)
    {
        if (!load || web_face_count >= WEB_FACE_LIMIT)
            return;
        size_t at = 0;
        while ((at = css.find("@font-face", at)) != std::string::npos) {
            size_t open = css.find('{', at), close = open == std::string::npos ? open : css.find('}', open);
            if (open == std::string::npos || close == std::string::npos)
                return;
            const std::string block = css.substr(open + 1, close - open - 1);
            at = close + 1;
            size_t family_at = block.find("font-family");
            size_t src_at = block.find("src");
            if (family_at == std::string::npos || src_at == std::string::npos)
                continue;
            family_at = block.find(':', family_at);
            src_at = block.find(':', src_at);
            if (family_at == std::string::npos || src_at == std::string::npos)
                continue;
            std::string family = block.substr(family_at + 1, block.find(';', family_at) - family_at - 1);
            std::string src = block.substr(src_at + 1, block.find(';', src_at) - src_at - 1);
            size_t url_at = src.find("url(");
            if (url_at == std::string::npos)
                continue;
            url_at += 4;
            size_t url_end = src.find(')', url_at);
            if (url_end == std::string::npos)
                continue;
            std::string href = src.substr(url_at, url_end - url_at);
            while (!href.empty() && (href.front() == '\'' || href.front() == '"' || href.front() == ' '))
                href.erase(href.begin());
            while (!href.empty() && (href.back() == ' '))
                href.pop_back();
            const bool woff2 = href.size() > 6 &&
                normalize_family(href.substr(href.size() - 6)) == ".woff2";
            const bool raw_ttf = (href.size() > 4 && normalize_family(href.substr(href.size() - 4)) == ".ttf") ||
                                 (href.size() > 4 && normalize_family(href.substr(href.size() - 4)) == ".otf");
            if (!woff2 && !raw_ttf)
                continue;
            if (web_font_bytes >= 512 * 1024)
                return;
            char absolute[512];
            if (resolve_page_link(origin.c_str(), href.c_str(), absolute, sizeof(absolute)))
                continue;
            size_t size = 0;
            std::unique_ptr<char, decltype(&std::free)> bytes(load(origin.c_str(), absolute, &size), std::free);
            if (!bytes || size < 64 || size > 384 * 1024)
                continue;
            typeface& face = web_faces[web_face_count];
            if (woff2) {
#ifdef XB360_WOFF2
                size_t final_size = woff2::ComputeWOFF2FinalSize(
                    reinterpret_cast<const uint8_t *>(bytes.get()), size);
                if (final_size < 64 || final_size > 4 * 1024 * 1024)
                    continue;
                face.bytes.resize(final_size);
                if (!woff2::ConvertWOFF2ToTTF(face.bytes.data(), final_size,
                                              reinterpret_cast<const uint8_t *>(bytes.get()), size))
                    continue;
#endif
            } else {
                face.bytes.assign(reinterpret_cast<unsigned char *>(bytes.get()),
                                  reinterpret_cast<unsigned char *>(bytes.get()) + size);
            }
            face.ready = !face.bytes.empty() &&
                         stbtt_InitFont(&face.info, face.bytes.data(), 0) != 0;
            if (!face.ready)
                continue;
            web_family[web_face_count] = normalize_family(family);
            if (web_family[web_face_count].empty())
                continue;
            web_font_bytes += face.bytes.size();
            ++web_face_count;
            layout_log("layout: webfont family=%s bytes=%zu url=%s",
                       web_family[web_face_count - 1].c_str(), face.bytes.size(), absolute);
        }
    }

    void import_css(std::string& text, const std::string& url, std::string& css_base) override
    {
        if (!load)
            return;
        /* Границы CSS: 12 файлов и 1 МБ суммарно.  Без них страница уровня MDN
         * с 17 ссылками на стили не заканчивает парс: на x86 её разбор занимает
         * 170 мс, а на Xenon это ×22.  Временного лимита больше нет: нормальная
         * страница выбирает стили за сотню миллисекунд, а 5 секунд отсчёта от
         * конструктора съедали весь бюджет до первой загрузки (Test69: applied=0). */
        if (stylesheet_count >= CSS_FILE_LIMIT || css_bytes >= CSS_BYTE_LIMIT) {
            /* litehtml зовёт import_css для каждого @import: habr даёт 53 вызова,
             * поэтому сообщение о границе бюджета пишем один раз. */
            ++css_skipped;
            if (css_budget_logged++ == 0)
                layout_log("layout: css budget hit applied=%u bytes=%zu, rest skipped",
                           stylesheet_count, css_bytes);
            return;
        }
        const std::string& origin = css_base.empty() ? base : css_base;
        char absolute[512];
        if (resolve_page_link(origin.c_str(), url.c_str(), absolute, sizeof(absolute)))
            return;
        const auto fetch_started = clock::now();
        size_t size = 0;
        std::unique_ptr<char, decltype(&std::free)> css(load(origin.c_str(), absolute, &size), std::free);
        const unsigned fetch_ms = layout_ms_since(fetch_started);
        if (css && size && size <= 256 * 1024) {
            // Count only stylesheets that were actually applied.
            ++stylesheet_count;
            css_bytes += size;
            css_base = absolute;
            /* Test71: см. markup_css_sanitize — полифиллы @supports/:root * с
             * --переменными умножали время парса на MDN в 7 раз. */
            /* Test74: трасса до санитайзера — если лг обрывается сразу после
             * этой строки, падение в markup_css_sanitize/parse (а не в JPEG). */
            layout_log("layout: css sanitize begin bytes=%zu href=%s", size, absolute);
            size_t clean_size = 0;
            char *cleaned = markup_css_sanitize(css.get(), size, &clean_size);
            if (cleaned) {
                text.assign(cleaned, clean_size);
                std::free(cleaned);
            } else {
                text.assign(css.get(), size);
            }
            collect_font_faces(text, absolute);
            layout_log("layout: css fetch=%u ms bytes=%zu total=%zu href=%s",
                       fetch_ms, size, css_bytes, absolute);
        } else {
            ++css_skipped;
            layout_log("layout: css failed fetch=%u ms bytes=%zu href=%s",
                       fetch_ms, size, absolute);
        }
    }
    void get_viewport(litehtml::position& viewport) const override
    {
        using litehtml::pixel_t;
        viewport = {pixel_t(0), pixel_t(0), pixel_t(canvas_width), pixel_t(canvas_height)};
    }
    litehtml::element::ptr create_element(const char*, const litehtml::string_map&,
                                         const litehtml::document::ptr&) override { return nullptr; }
    void get_media_features(litehtml::media_features& media) const override
    {
        using litehtml::pixel_t;
        media = {};
        media.type = litehtml::media_type_screen;
        media.width = media.device_width = pixel_t(canvas_width);
        media.height = media.device_height = pixel_t(canvas_height);
        media.color = 8;
        media.resolution = pixel_t(96);
    }
    void get_language(std::string& language, std::string& culture) const override
    {
        language = "en";
        culture = "US";
    }

    void paint(browser_image *image)
    {
        target = image->pixels;
        paint_budget = 4 * canvas_width * canvas_height;
        // Content images get their own, much larger budget than backgrounds.
        image_budget = 16 * canvas_width * canvas_height;
        // Nested backgrounds must not exhaust the budget for readable text.
        glyph_budget = canvas_width * canvas_height;
        std::fill_n(target, canvas_width * canvas_height, 0xfff8fafc);
        litehtml::position viewport;
        get_viewport(viewport);
        document->draw(0, litehtml::pixel_t(0), litehtml::pixel_t(-scroll), &viewport);
        target = nullptr;
        ++image->revision;
    }
};

extern "C" browser_layout *browser_layout_open_viewport(const char *html, size_t length, const char *url,
                                                          layout_resource load_css, layout_resource load_image,
                                                          unsigned width, unsigned height, browser_image *image)
{
    if (!html || !length || length > page_limit) {
        layout_log("layout: rejected bytes=%zu limit=%d", length, page_limit);
        return nullptr;
    }
    const auto stage_started = std::chrono::steady_clock::now();
    try {
        auto layout = std::make_unique<browser_layout>(width, height);
        const int canvas_width = layout->canvas_width, canvas_height = layout->canvas_height;
        /* Test64: regular/bold/italic/mono.  reader.ttf остаётся базовым, остальные
         * лежат рядом с XEX; отсутствующие честно падают обратно в regular. */
        static const char *const font_paths[TYPEFACE_COUNT] = {
            "game:/reader.ttf", "game:/web-bold.ttf", "game:/web-italic.ttf",
            "game:/web-bolditalic.ttf", "game:/web-mono.ttf"
        };
        for (int i = 0; i < TYPEFACE_COUNT; ++i)
            load_typeface(font_paths[i], layout->faces[i]);
        if (!layout->faces[TYPEFACE_REGULAR].ready) {
            layout_log("layout: failed font=reader.ttf");
            return nullptr;
        }
        for (int i = TYPEFACE_BOLD; i < TYPEFACE_COUNT; ++i)
            if (!layout->faces[i].ready)
                layout_log("layout: font %s missing, using reader.ttf", font_paths[i]);
        layout->base = url;
        layout->load = load_css;
        layout->fetch_image = load_image;
        if (length <= 512 * 1024) {
            std::string markup(html, length);
            if (markup.find("@font-face") != std::string::npos)
                layout->collect_font_faces(markup, layout->base);
        }
        /* Test74: последняя трасса перед входом в парсер.  Обрыв лога сразу
         * после этой строки = падение внутри litehtml/gumbo (парс HTML+CSS),
         * а не в декодировании картинок (там свои "image decode begin"). */
        layout_log("layout: parse begin stylesheets=%u css_bytes=%zu html_bytes=%zu",
                   layout->stylesheet_count, layout->css_bytes, length);
        layout->document = litehtml::document::createFromString(std::string(html, length), layout.get());
        layout_log("layout: parse ms=%u bytes=%zu", layout_ms_since(stage_started), length);
        if (!layout->document) {
            layout_log("layout: failed parse (no document)");
            return nullptr;
        }
        const auto render_started = std::chrono::steady_clock::now();
        layout->document->render(litehtml::pixel_t(canvas_width));
        layout_log("layout: render ms=%u", layout_ms_since(render_started));
        const auto canvas_started = std::chrono::steady_clock::now();
        auto *pixels = static_cast<uint32_t *>(std::malloc(canvas_width * canvas_height * sizeof(uint32_t)));
        if (!pixels) {
            layout_log("layout: failed canvas alloc %d x %d", canvas_width, canvas_height);
            return nullptr;
        }
        layout_log("layout: canvas ms=%u", layout_ms_since(canvas_started));
        browser_image_release(image);
        image->pixels = pixels;
        image->width = image->source_width = canvas_width;
        image->height = image->source_height = canvas_height;
        browser_image_new_generation(image);
        const auto paint_started = std::chrono::steady_clock::now();
        try {
            layout->paint(image);
            layout_log("layout: paint ms=%u", layout_ms_since(paint_started));
        } catch (...) {
            layout_log("layout: failed in paint");
            browser_image_release(image);
            return nullptr;
        }
        return layout.release();
    } catch (...) {
        layout_log("layout: failed with exception after %u ms", layout_ms_since(stage_started));
        return nullptr;
    }
}

extern "C" unsigned browser_layout_decoded_images(const browser_layout *layout)
{
    return layout ? layout->decoded_image_count : 0u;
}

extern "C" unsigned browser_layout_stylesheets(const browser_layout *layout)
{
    return layout ? layout->stylesheet_count : 0u;
}

extern "C" void browser_layout_image_stats(const browser_layout *layout,
                                           struct browser_layout_image_stats *stats)
{
    if (!stats)
        return;
    *stats = {};
    if (!layout)
        return;
    stats->requested = layout->image_requested;
    stats->decoded = layout->decoded_image_count;
    stats->fetch_failed = layout->image_fetch_failed;
    stats->decode_failed = layout->image_decode_failed;
    stats->deadline_skipped = layout->image_deadline_skipped;
    stats->budget_skipped = layout->image_budget_skipped;
    stats->drawn = layout->image_drawn;
    stats->draw_skipped = layout->image_draw_skipped;
    stats->culled = layout->image_culled;
}
extern "C" browser_layout *browser_layout_open(const char *html, size_t length, const char *url,
                                                 layout_resource load_css, layout_resource load_image, browser_image *image)
{
    return browser_layout_open_viewport(html, length, url, load_css, load_image, default_width, default_height, image);
}

extern "C" void browser_layout_close(browser_layout *layout) { delete layout; }
extern "C" bool browser_layout_scroll(browser_layout *layout, int delta, browser_image *image)
{
    try {
        int limit = std::clamp(coord(layout->document->height()) - layout->canvas_height, 0, scroll_limit);
        int next = std::clamp(layout->scroll + delta, 0, limit);
        if (next == layout->scroll)
            return false;
        layout->scroll = next;
        layout->paint(image);
        return true;
    } catch (...) {
        return false;
    }
}
extern "C" int browser_layout_scroll_position(const browser_layout *layout)
{
    return layout->scroll;
}
/* Test65: палец/курсор на Xbox попадает в ссылку не пиксель-в-пиксель.
 * Поэтому клик сначала пробуется точно, а затем по сетке +-6/+12 px:
 * так мелкие текстовые ссылки перестают "промахиваться". */
extern "C" bool browser_layout_click_target(browser_layout *layout, unsigned x, unsigned y,
                                            char *out, size_t capacity, char *node, size_t node_capacity)
{
    if (!layout || !layout->document || !out || !capacity)
        return false;
    if (x >= static_cast<unsigned>(layout->canvas_width) || y >= static_cast<unsigned>(layout->canvas_height))
        return false;
    try {
        using litehtml::pixel_t;
        const int origin_x = std::clamp(static_cast<int>(x), 0, std::max(0, layout->canvas_width - 1));
        const int origin_y = std::clamp(static_cast<int>(y), 0, std::max(0, layout->canvas_height - 1));
        auto ignore = [](const litehtml::position&) {};
        std::string found_href, found_node, found_image;

        auto probe = [&](int cx, int cy, bool exact) -> bool {
            cx = std::clamp(cx, 0, std::max(0, layout->canvas_width - 1));
            cy = std::clamp(cy, 0, std::max(0, layout->canvas_height - 1));
            const int doc_y_val = std::max(0, cy + layout->scroll);
            const pixel_t px(cx), py(cy), document_y(doc_y_val);
            layout->clicked.clear();
            layout->document->on_mouse_over(px, document_y, px, py, ignore);
            std::string node_id;
            for (auto el = layout->document->get_over_element(); el; el = el->parent()) {
                const char *id = el->get_attr("data-xbw-node", "");
                size_t length = id ? std::strlen(id) : 0;
                if (length && length < node_capacity) {
                    node_id.assign(id, length);
                    break;
                }
            }
            layout->document->on_lbutton_down(px, document_y, px, py, ignore);
            layout->document->on_lbutton_up(px, document_y, px, py, ignore);
            if (layout->clicked.empty() && exact) {
                auto el = layout->document->get_over_element();
                std::string image_src;
                bool inside_form_control = false;
                for (auto current = el; current; current = current->parent()) {
                    const char *tag = current->get_tagName();
                    if (!tag)
                        continue;
                    if (!std::strcmp(tag, "button") || !std::strcmp(tag, "form") || !std::strcmp(tag, "label")) {
                        inside_form_control = true;
                    } else if (!std::strcmp(tag, "input")) {
                        const char *itype = current->get_attr("type", "");
                        if (!std::strcmp(itype, "submit") || !std::strcmp(itype, "image") ||
                            !std::strcmp(itype, "checkbox") || !std::strcmp(itype, "radio")) {
                            inside_form_control = true;
                        }
                    } else if (!std::strcmp(tag, "a")) {
                        const char *href = current->get_attr("href", "");
                        if (href && *href && href[0] != '#') {
                            layout->clicked = href;
                            break;
                        }
                    } else if (!std::strcmp(tag, "img") && image_src.empty()) {
                        const char *src = current->get_attr("src", "");
                        if (src && *src)
                            image_src = src;
                    }
                }
                if (layout->clicked.empty() && !inside_form_control && !image_src.empty() &&
                    (layout->base.compare(0, 8, "https://") == 0 || layout->base.compare(0, 7, "http://") == 0)) {
                    found_image = image_src;
                }
            }
            if (!layout->clicked.empty()) {
                char absolute[512];
                std::string target = layout->clicked;
                if (!resolve_page_link(layout->base.c_str(), layout->clicked.c_str(), absolute, sizeof(absolute)))
                    target = absolute;
                if (target.size() < capacity) {
                    found_href = target;
                    found_node = node_id;
                    return true;
                }
            }
            if (exact && !node_id.empty() && node_capacity) {
                found_node = node_id;
                return true;
            }
            return false;
        };

        bool hit = probe(origin_x, origin_y, true);
        if (!hit && found_image.empty()) {
            static const int offsets[][2] = {
                {0, -6}, {0, 6}, {-6, 0}, {6, 0},
                {-6, -6}, {6, -6}, {-6, 6}, {6, 6},
                {0, -12}, {0, 12}, {-12, 0}, {12, 0},
                {-12, -12}, {12, -12}, {-12, 12}, {12, 12},
                {0, -20}, {0, 20}, {-20, 0}, {20, 0}
            };
            for (const auto& offset : offsets) {
                if (probe(origin_x + offset[0], origin_y + offset[1], false)) {
                    hit = true;
                    break;
                }
            }
        }

        if (node && node_capacity)
            snprintf(node, node_capacity, "%s", found_node.c_str());
        if (hit && !found_href.empty()) {
            std::memcpy(out, found_href.c_str(), found_href.size() + 1);
            return true;
        }
        if (!found_image.empty()) {
            char absolute[512];
            if (resolve_page_link(layout->base.c_str(), found_image.c_str(), absolute, sizeof(absolute)))
                return false;
            const size_t length = std::strlen(absolute);
            if (length >= capacity)
                return false;
            std::memcpy(out, absolute, length + 1);
            return true;
        }
        return false;
    } catch (...) {
        return false;
    }
}


extern "C" bool browser_layout_click(browser_layout *layout, unsigned x, unsigned y,
                                       char *out, size_t capacity)
{
    return browser_layout_click_target(layout, x, y, out, capacity, nullptr, 0);
}
