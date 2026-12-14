import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'layout_litehtml.cpp'
shutil.copy(pc, pc.with_suffix(pc.suffix + '.bak-glyphcache-' + ts))
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

# 1. size в struct font — ключ кэша
sub('font.size',
    '''struct font {
    float scale;
    int ascent;
    bool underline;
    int kind;
};''',
    '''struct font {
    float scale;
    int ascent;
    bool underline;
    int kind;
    int size;
};''')

sub('create_font size',
    '''        auto *result = new font{scale, static_cast<int>(std::ceil(ascent * scale)),
                                bool(desc.decoration_line & litehtml::text_decoration_line_underline),
                                kind};''',
    '''        auto *result = new font{scale, static_cast<int>(std::ceil(ascent * scale)),
                                bool(desc.decoration_line & litehtml::text_decoration_line_underline),
                                kind, size};''')

# 2. кэш глифов
sub('glyph cache struct',
    '''bool load_typeface(const char *path, typeface& face)''',
    '''/* Test69: глифы растеризовались заново при каждой перерисовке — на скролле это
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

bool load_typeface(const char *path, typeface& face)''')

# 3. поле в контейнере
sub('cache member',
    '''    typeface faces[TYPEFACE_COUNT];
    typeface web_faces[WEB_FACE_LIMIT];''',
    '''    typeface faces[TYPEFACE_COUNT];
    glyph_cache glyphs;
    typeface web_faces[WEB_FACE_LIMIT];''')

# 4. draw_text через кэш
sub('draw_text cache',
    '''        for (; *text && pen < area.right && glyph_budget; ) {
            int code = static_cast<int>(next_character(text));
            int x0, y0, x1, y1, advance, bearing;
            stbtt_GetCodepointBitmapBox(&face, code, style->scale, style->scale, &x0, &y0, &x1, &y1);
            int w = x1 - x0, h = y1 - y0;
            int x = pen + x0, y = baseline + y0;
            if (w > 0 && w <= 96 && h > 0 && h <= 96 && x < area.right && x + w > area.left &&
                y < area.bottom && y + h > area.top && unsigned(w * h) <= glyph_budget) {
                glyph_budget -= unsigned(w * h);
                stbtt_MakeCodepointBitmap(&face, glyph, w, h, w, style->scale, style->scale, code);
                for (int row = std::max(0, area.top - y); row < std::min(h, area.bottom - y); ++row)
                    for (int col = std::max(0, area.left - x); col < std::min(w, area.right - x); ++col) {
                        auto& pixel = target[(y + row) * canvas_width + x + col];
                        pixel = mix(pixel, color, glyph[row * w + col]);
                    }
            }
            stbtt_GetCodepointHMetrics(&face, code, &advance, &bearing);
            pen += static_cast<int>(std::round(advance * style->scale));
        }''',
    '''        for (; *text && pen < area.right && glyph_budget; ) {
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
                glyph_slot *slot = glyphs.store(style->kind, style->size, code, x0, y0, w, h, 0);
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
        }''')

# advance в кэш-слот проставляем сразу (store вызывается до замера метрик)
sub('store advance',
    '''                glyph_slot *slot = glyphs.store(style->kind, style->size, code, x0, y0, w, h, 0);
                if (slot && slot->bits) {
                    bits = slot->bits;''',
    '''                int metrics = 0, metrics_bearing = 0;
                stbtt_GetCodepointHMetrics(&face, code, &metrics, &metrics_bearing);
                glyph_slot *slot = glyphs.store(style->kind, style->size, code, x0, y0, w, h, metrics);
                if (slot && slot->bits) {
                    bits = slot->bits;''')

pc.write_text(c, encoding='utf-8')
print('DONE')
