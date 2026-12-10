import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'layout_litehtml.cpp'
bak = pc.with_suffix(pc.suffix + '.bak-harfbuzz-' + ts)
shutil.copy(pc, bak)
print('backup:', bak.name)
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

sub('include harfbuzz',
    '''#ifdef XB360_WOFF2
#include "woff2/decode.h"
#include <cstdint>
#endif''',
    '''#ifdef XB360_WOFF2
#include "woff2/decode.h"
#include <cstdint>
#endif
#ifdef XB360_HARFBUZZ
#include "hb.h"
#endif''')

# complex script detection helper next to next_character
sub('complex_text helper',
    '''struct typeface {''',
    '''/* Test67: сложные письменности (арабский, иврит, индийские) нельзя рисовать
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

struct typeface {''')

# storage + helpers inside browser_layout
sub('hb font storage',
    '''    typeface web_faces[WEB_FACE_LIMIT];
    std::string web_family[WEB_FACE_LIMIT];
    unsigned web_face_count = 0;
    size_t web_font_bytes = 0;''',
    '''    typeface web_faces[WEB_FACE_LIMIT];
    std::string web_family[WEB_FACE_LIMIT];
    unsigned web_face_count = 0;
    size_t web_font_bytes = 0;
#ifdef XB360_HARFBUZZ
    hb_font_t *hb_fonts[TYPEFACE_COUNT + WEB_FACE_LIMIT] = {};

    ~browser_layout()
    {
        for (auto *font : hb_fonts)
            if (font)
                hb_font_destroy(font);
    }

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
#endif''')

# text_width
sub('text_width shaped',
    '''        const auto *style = reinterpret_cast<const font *>(handle);
        const stbtt_fontinfo& face = face_of(style->kind);
        int width = 0;
        while (*text) {''',
    '''        const auto *style = reinterpret_cast<const font *>(handle);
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
        while (*text) {''')

# draw_text
sub('draw_text shaped',
    '''        unsigned char glyph[96 * 96];
        for (; *text && pen < area.right && glyph_budget; ) {''',
    '''        unsigned char glyph[96 * 96];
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
        for (; *text && pen < area.right && glyph_budget; ) {''')

pc.write_text(c, encoding='utf-8')
print('DONE')
