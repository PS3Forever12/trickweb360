import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')

# ---------------- CMakeLists ----------------
pc = NATIVE / 'CMakeLists.txt'
bak = pc.with_suffix(pc.suffix + '.bak-vendor-' + ts)
shutil.copy(pc, bak)
print('backup:', bak.name)
c = pc.read_text(encoding='utf-8')

anchor = '''    set(H264BSD_DIR "" CACHE PATH "h264bsd source directory")'''
addition = '''    set(PLUTOSVG_DIR "" CACHE PATH "PlutoSVG source directory")
    set(PLUTOVG_DIR "" CACHE PATH "PlutoVG source directory")
    if(EXISTS "${PLUTOSVG_DIR}/source/plutosvg.c" AND
       EXISTS "${PLUTOVG_DIR}/source/plutovg-canvas.c")
        enable_language(CXX)
        add_library(xb360_plutovg STATIC
            "${PLUTOVG_DIR}/source/plutovg-blend.c"
            "${PLUTOVG_DIR}/source/plutovg-canvas.c"
            "${PLUTOVG_DIR}/source/plutovg-font.c"
            "${PLUTOVG_DIR}/source/plutovg-matrix.c"
            "${PLUTOVG_DIR}/source/plutovg-paint.c"
            "${PLUTOVG_DIR}/source/plutovg-path.c"
            "${PLUTOVG_DIR}/source/plutovg-rasterize.c"
            "${PLUTOVG_DIR}/source/plutovg-surface.c"
            "${PLUTOVG_DIR}/source/plutovg-ft-math.c"
            "${PLUTOVG_DIR}/source/plutovg-ft-raster.c"
            "${PLUTOVG_DIR}/source/plutovg-ft-stroker.c")
        target_include_directories(xb360_plutovg PUBLIC "${PLUTOVG_DIR}/include")
        target_compile_definitions(xb360_plutovg PUBLIC PLUTOVG_BUILD_STATIC)
        add_library(xb360_plutosvg STATIC "${PLUTOSVG_DIR}/source/plutosvg.c")
        target_include_directories(xb360_plutosvg PUBLIC "${PLUTOSVG_DIR}/source")
        target_compile_definitions(xb360_plutosvg PUBLIC PLUTOSVG_BUILD_STATIC)
        target_link_libraries(xb360_plutosvg PUBLIC xb360_plutovg)
        target_link_libraries(TrickWeb360 PRIVATE xb360_plutosvg)
    endif()
    set(WOFF2_DIR "" CACHE PATH "WOFF2 source directory")
    if(EXISTS "${WOFF2_DIR}/src/woff2_dec.cc")
        enable_language(CXX)
        add_library(xb360_woff2 STATIC
            "${WOFF2_DIR}/src/woff2_common.cc"
            "${WOFF2_DIR}/src/woff2_dec.cc"
            "${WOFF2_DIR}/src/table_tags.cc"
            "${WOFF2_DIR}/src/variable_length.cc")
        target_include_directories(xb360_woff2 PUBLIC
            "${WOFF2_DIR}/include" "${WOFF2_DIR}/src")
        target_include_directories(xb360_woff2 PRIVATE "${BROTLI_INCLUDE_DIR}")
        target_link_libraries(xb360_woff2 PUBLIC
            "${BROTLIDEC_LIBRARY}" "${BROTLICOMMON_LIBRARY}")
        target_compile_definitions(TrickWeb360 PRIVATE XB360_WOFF2=1)
        target_link_libraries(TrickWeb360 PRIVATE xb360_woff2)
    endif()
''' + anchor
assert c.count(anchor) == 1
c = c.replace(anchor, addition, 1)

# image_decode needs plutosvg headers: add include dirs on the target via link interface (already PUBLIC)
pc.write_text(c, encoding='utf-8')
print('ok: cmake vendor libs')

# ---------------- layout_litehtml.cpp: @font-face ----------------
pc = NATIVE / 'layout_litehtml.cpp'
bak = pc.with_suffix(pc.suffix + '.bak-webfont-' + ts)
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

sub('include woff2',
    '''#include "stb_truetype.h"''',
    '''#include "stb_truetype.h"

#ifdef XB360_WOFF2
#include "woff2/decode.h"
#include <cstdint>
#endif''')

# web faces storage
sub('web font storage',
    '''struct browser_layout final : litehtml::document_container {
    typeface faces[TYPEFACE_COUNT];''',
    '''struct browser_layout final : litehtml::document_container {
    enum { WEB_FACE_LIMIT = 4 };
    typeface faces[TYPEFACE_COUNT];
    typeface web_faces[WEB_FACE_LIMIT];
    std::string web_family[WEB_FACE_LIMIT];
    unsigned web_face_count = 0;
    size_t web_font_bytes = 0;''')

# create_font uses unified lookup
sub('create_font face lookup',
    '''        int size = std::clamp(coord(desc.size), 6, 72);
        const int kind = face_for(desc);
        const stbtt_fontinfo& face = faces[kind].info;''',
    '''        int size = std::clamp(coord(desc.size), 6, 72);
        const int kind = face_for(desc);
        const stbtt_fontinfo& face = face_of(kind);''')

# text_width / draw_text unified lookup
c = c.replace('''        const auto *style = reinterpret_cast<const font *>(handle);
        const stbtt_fontinfo& face = faces[style->kind].info;''',
    '''        const auto *style = reinterpret_cast<const font *>(handle);
        const stbtt_fontinfo& face = face_of(style->kind);''')

# helper + web matching inside face_for
sub('face_for web match',
    '''    int face_for(const litehtml::font_description& desc) const
    {
        const bool bold = desc.weight >= 600;
        const bool italic = desc.style != litehtml::font_style_normal;
        int kind = bold ? (italic ? TYPEFACE_BOLD_ITALIC : TYPEFACE_BOLD)
                        : (italic ? TYPEFACE_ITALIC : TYPEFACE_REGULAR);
        if (!faces[kind].ready)
            kind = bold ? TYPEFACE_BOLD : TYPEFACE_REGULAR;
        if (!faces[kind].ready)
            kind = TYPEFACE_REGULAR;
        std::string family;
        family.reserve(desc.family.size());
        for (char ch : desc.family)
            family.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        if (faces[TYPEFACE_MONO].ready &&
            (family.find("mono") != std::string::npos ||
             family.find("courier") != std::string::npos ||
             family.find("consol") != std::string::npos ||
             family.find("menlo") != std::string::npos))
            kind = TYPEFACE_MONO;
        return kind;
    }''',
    '''    const stbtt_fontinfo& face_of(int kind) const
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
            if (c == '\\'' || c == '"' || c == ' ')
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
    }''')

# add webfont collection before import_css
sub('collect_font_faces',
    '''    void import_css(std::string& text, const std::string& url, std::string& css_base) override''',
    '''    void collect_font_faces(const std::string& css, const std::string& origin)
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
            while (!href.empty() && (href.front() == '\\'' || href.front() == '"' || href.front() == ' '))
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

    void import_css(std::string& text, const std::string& url, std::string& css_base) override''')

# call collection after CSS is applied
sub('collect from external css',
    '''            text.assign(css.get(), size);
            layout_log("layout: css fetch=%u ms bytes=%zu total=%zu href=%s",
                       fetch_ms, size, css_bytes, absolute);''',
    '''            text.assign(css.get(), size);
            collect_font_faces(text, absolute);
            layout_log("layout: css fetch=%u ms bytes=%zu total=%zu href=%s",
                       fetch_ms, size, css_bytes, absolute);''')

# inline @font-face in the document itself
sub('collect inline font-face',
    '''        layout->base = url;
        layout->load = load_css;
        layout->fetch_image = load_image;
        layout->document = litehtml::document::createFromString(std::string(html, length), layout.get());''',
    '''        layout->base = url;
        layout->load = load_css;
        layout->fetch_image = load_image;
        if (length <= 512 * 1024) {
            std::string markup(html, length);
            if (markup.find("@font-face") != std::string::npos)
                layout->collect_font_faces(markup, layout->base);
        }
        layout->document = litehtml::document::createFromString(std::string(html, length), layout.get());''')

pc.write_text(c, encoding='utf-8')
print('DONE')
