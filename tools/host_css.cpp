#include "layout_litehtml.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
}

extern "C" int resolve_page_link(const char *base, const char *href, char *url, size_t length)
{
    if (!href || !*href || strlen(href) >= length) return 1;
    (void)base;
    strcpy(url, href);
    return 0;
}

extern "C" void xsdk_log_write(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
}

static std::string read_file(const char *path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/* Имена файлов MDN-стилей лежат в /root/mdn-css по basename из urls.txt. */
static std::vector<std::string> g_css_names;
static const char *g_only = nullptr;
static unsigned g_css_calls = 0, g_css_served = 0;

static char *serve_css(const char *document, const char *href, size_t *size)
{
    ++g_css_calls;
    *size = 0;
    char absolute[2048];
    if (resolve_page_link(document, href, absolute, sizeof(absolute)))
        return nullptr;
    const std::string url = absolute;
    const size_t slash = url.find_last_of('/');
    std::string name = slash == std::string::npos ? url : url.substr(slash + 1);
    const size_t query = name.find_first_of("?#");
    if (query != std::string::npos)
        name = name.substr(0, query);
    for (const auto& candidate : g_css_names) {
        if (candidate.find(name) == std::string::npos)
            continue;
        if (g_only && candidate.find(g_only) == std::string::npos)
            continue;
        const std::string body = read_file(("/root/mdn-css/" + candidate).c_str());
        if (body.empty())
            continue;
        char *out = static_cast<char *>(malloc(body.size()));
        memcpy(out, body.data(), body.size());
        *size = body.size();
        ++g_css_served;
        return out;
    }
    return nullptr;
}

static char *no_image(const char *, const char *, size_t *size)
{
    *size = 0;
    return nullptr;
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: host_css <html> <png> [no-css|<маска CSS>]\n"); return 2; }
    const bool use_css = argc < 4 || std::string("no-css") != argv[3];
    if (argc > 3 && use_css) g_only = argv[3];   /*Serve только файлы, содержащие маску */
    for (const char *n : {"styles-global.545b9476ebe03110.css", "270.c4deb27edf934078.css",
         "styles-reference-layout.632d2f3884f10ca3.css", "9228.c46ef79d5582674d.css",
         "styles-content-section.ee79aa021892f35a.css", "styles-heading-anchor.0eec5185ab9425b7.css",
         "styles-reference-toc.9b9bd019efd16b86.css", "styles-article-footer.81ae18c89fc527dc.css",
         "styles-left-sidebar.46e37af4d0b5c883.css", "styles-page-layout.5a4354f33e894319.css",
         "styles-a11y-menu.5796ee87cb69f93f.css", "styles-navigation.c3ebf384e65df345.css",
         "styles-logo.aea5ff6edf1b9cfb.css", "styles-menu.dda947eed04ea42d.css",
         "styles-breadcrumbs-bar.2d1bed1ab424b6b3.css", "styles-breadcrumbs.87eb742f4e711dc3.css",
         "styles-footer.66072dd619a4ef50.css"})
        g_css_names.push_back(n);
    const std::string html = read_file(argv[1]);
    printf("host_css: html=%zu bytes, css=%s\n", html.size(), use_css ? "on" : "off");

    auto started = std::chrono::steady_clock::now();
    struct browser_image image = {0};
    browser_layout_set_logger(xsdk_log_write);
    struct browser_layout *layout = browser_layout_open_viewport(
        html.data(), html.size(), "https://developer.mozilla.org/en-US/docs/Web/CSS/CSS_Flexible_Box_Layout",
        use_css ? serve_css : no_image, no_image, 1220, 664, &image);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started).count();
    printf("host_css: %s  layout ms=%lld  css calls=%u served=%u  result=%s\n",
           argv[1], (long long)ms, g_css_calls, g_css_served, layout ? "OK" : "FAILED");
    if (!layout) return 5;
    printf("host_css: canvas=%ux%u stylesheets=%u\n", image.width, image.height,
           browser_layout_stylesheets(layout));

    std::vector<unsigned char> rgb((size_t)image.width * image.height * 3);
    for (size_t i = 0; i < (size_t)image.width * image.height; ++i) {
        uint32_t pixel = image.pixels[i];
        rgb[i * 3 + 0] = (unsigned char)(pixel >> 16);
        rgb[i * 3 + 1] = (unsigned char)(pixel >> 8);
        rgb[i * 3 + 2] = (unsigned char)pixel;
    }
    stbi_write_png(argv[2], (int)image.width, (int)image.height, 3, rgb.data(),
                   (int)image.width * 3);
    printf("host_css: saved %s\n", argv[2]);
    browser_layout_close(layout);
    browser_image_release(&image);
    return 0;
}
