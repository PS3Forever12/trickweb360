import sys, shutil, datetime
from pathlib import Path

PC = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native/layout_litehtml.cpp')
ts = datetime.datetime.now().strftime('%H%M%S')
bak = PC.with_suffix(PC.suffix + '.bak-fonts-' + ts)
shutil.copy(PC, bak)
print('backup:', bak.name)

c = PC.read_text(encoding='utf-8')
n_changes = 0

def sub(old, new, label):
    global c, n_changes
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n} вхождений')
        sys.exit(1)
    c = c.replace(old, new, 1)
    n_changes += 1
    print('ok:', label)

# 1. типы шрифтов
sub("""struct font {
    float scale;
    int ascent;
    bool underline;
};""",
    """enum typeface_kind {
    TYPEFACE_REGULAR, TYPEFACE_BOLD, TYPEFACE_ITALIC, TYPEFACE_BOLD_ITALIC, TYPEFACE_MONO,
    TYPEFACE_COUNT
};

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
};""",
    'типы шрифтов')

# 2. загрузчик одного файла
sub("""bool load_typeface(std::vector<unsigned char>& bytes, stbtt_fontinfo& face)
{
    FILE *file = std::fopen("game:/reader.ttf", "rb");
    if (!file)
        return false;
    bool okay = false;
    if (std::fseek(file, 0, SEEK_END) == 0) {
        long size = std::ftell(file);
        if (size >= 32 && size <= 1024 * 1024 && std::fseek(file, 0, SEEK_SET) == 0) {
            bytes.resize(static_cast<size_t>(size));
            if (std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size())
                okay = stbtt_InitFont(&face, bytes.data(), 0) != 0;
        }
    }
    std::fclose(file);
    return okay;
}""",
    """bool load_typeface(const char *path, typeface& face)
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
}""",
    'load_typeface(path)')

# 3. поля контейнера
sub("""struct browser_layout final : litehtml::document_container {
    std::vector<unsigned char> font_data;
    stbtt_fontinfo face{};""",
    """struct browser_layout final : litehtml::document_container {
    typeface faces[TYPEFACE_COUNT];""",
    'faces[] в контейнере')

# 4. выбор гарнитуры + create_font
sub("""    litehtml::uint_ptr create_font(const litehtml::font_description& desc, const litehtml::document*,
                                  litehtml::font_metrics *metrics) override
    {
        int size = std::clamp(coord(desc.size), 6, 72);
        float scale = stbtt_ScaleForMappingEmToPixels(&face, static_cast<float>(size));
        int ascent, descent, gap, advance, bearing;
        stbtt_GetFontVMetrics(&face, &ascent, &descent, &gap);
        stbtt_GetCodepointHMetrics(&face, '0', &advance, &bearing);
        auto *result = new font{scale, static_cast<int>(std::ceil(ascent * scale)),
                                bool(desc.decoration_line & litehtml::text_decoration_line_underline)};""",
    """    int face_for(const litehtml::font_description& desc) const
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
    }

    litehtml::uint_ptr create_font(const litehtml::font_description& desc, const litehtml::document*,
                                  litehtml::font_metrics *metrics) override
    {
        int size = std::clamp(coord(desc.size), 6, 72);
        const int kind = face_for(desc);
        const stbtt_fontinfo& face = faces[kind].info;
        float scale = stbtt_ScaleForMappingEmToPixels(&face, static_cast<float>(size));
        int ascent, descent, gap, advance, bearing;
        stbtt_GetFontVMetrics(&face, &ascent, &descent, &gap);
        stbtt_GetCodepointHMetrics(&face, '0', &advance, &bearing);
        auto *result = new font{scale, static_cast<int>(std::ceil(ascent * scale)),
                                bool(desc.decoration_line & litehtml::text_decoration_line_underline),
                                kind};""",
    'face_for + create_font')

# 5. text_width
sub("""        const auto *style = reinterpret_cast<const font *>(handle);
        int width = 0;
        while (*text) {
            int advance, bearing;
            stbtt_GetCodepointHMetrics(&face, next_character(text), &advance, &bearing);""",
    """        const auto *style = reinterpret_cast<const font *>(handle);
        const stbtt_fontinfo& face = faces[style->kind].info;
        int width = 0;
        while (*text) {
            int advance, bearing;
            stbtt_GetCodepointHMetrics(&face, next_character(text), &advance, &bearing);""",
    'text_width')

# 6. draw_text
sub("""        const auto *style = reinterpret_cast<const font *>(handle);
        int pen = coord(box.x), origin = pen;""",
    """        const auto *style = reinterpret_cast<const font *>(handle);
        const stbtt_fontinfo& face = faces[style->kind].info;
        int pen = coord(box.x), origin = pen;""",
    'draw_text')

# 7. загрузка всех гарнитур в open_viewport
sub("""        if (!load_typeface(layout->font_data, layout->face)) {
            layout_log("layout: failed font=reader.ttf");
            return nullptr;
        }""",
    """        /* Test64: regular/bold/italic/mono.  reader.ttf остаётся базовым, остальные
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
                layout_log("layout: font %s missing, using reader.ttf", font_paths[i]);""",
    'загрузка гарнитур')

PC.write_text(c, encoding='utf-8')
print('DONE:', n_changes, 'правок')
