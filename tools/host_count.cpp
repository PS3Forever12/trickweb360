#include "layout_litehtml.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <cstdarg>
#include <chrono>
#include <set>
#include <string>
#include <vector>

extern "C" int resolve_page_link(const char *base, const char *href, char *url, size_t length)
{
    if (!href || !*href) return 1;
    if (!strncasecmp(href, "http://", 7) || !strncasecmp(href, "https://", 8)) {
        if (strlen(href) >= length) return 1;
        strcpy(url, href);
        return 0;
    }
    std::string b = base ? base : "";
    if (href[0] == '/') {
        size_t scheme = b.find("://");
        size_t host = scheme == std::string::npos ? 0 : b.find('/', scheme + 3);
        std::string out = (host == std::string::npos ? b : b.substr(0, host)) + href;
        if (out.size() >= length) return 1;
        strcpy(url, out.c_str());
        return 0;
    }
    size_t cut = b.find_first_of("?#");
    if (cut != std::string::npos) b = b.substr(0, cut);
    if (b.empty() || b.back() != '/') {
        size_t slash = b.rfind('/');
        b = slash == std::string::npos ? b + "/" : b.substr(0, slash + 1);
    }
    std::string out = b + href;
    for (;;) {
        size_t pos = out.find("/../");
        if (pos == std::string::npos) break;
        size_t prev = out.rfind('/', pos - 1);
        if (prev == std::string::npos || prev < 8) break;
        out = out.substr(0, prev) + out.substr(pos + 3);
    }
    if (out.size() >= length) return 1;
    strcpy(url, out.c_str());
    return 0;
}

static std::set<std::string> g_images, g_css;
static unsigned g_image_calls = 0, g_css_calls = 0;

static char *count_image(const char *document, const char *href, size_t *size)
{
    *size = 0;
    char absolute[2048];
    ++g_image_calls;
    if (!resolve_page_link(document, href, absolute, sizeof(absolute)))
        g_images.insert(absolute);
    return nullptr;
}

static char *count_css(const char *document, const char *href, size_t *size)
{
    *size = 0;
    char absolute[2048];
    ++g_css_calls;
    if (!resolve_page_link(document, href, absolute, sizeof(absolute)))
        g_css.insert(absolute);
    return nullptr;
}

extern "C" void xsdk_log_write(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    browser_layout_set_logger(xsdk_log_write);
    FILE *f = fopen(argv[2], "rb");
    if (!f) return 3;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<char> html((size_t)n);
    if (fread(html.data(), 1, html.size(), f) != html.size()) return 4;
    fclose(f);

    const auto started = std::chrono::steady_clock::now();
    struct browser_image image = {0};
    struct browser_layout *layout = browser_layout_open_viewport(
        html.data(), html.size(), argv[1], count_css, count_image, 1220, 664, &image);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started).count();

    printf("host: %s  html=%ld bytes  x86 layout ms=%lld  result=%s\n",
           argv[2], n, (long long)ms, layout ? "OK" : "NULL");
    printf("host: import_css calls=%u unique=%zu ; load_image calls=%u unique=%zu\n",
           g_css_calls, g_css.size(), g_image_calls, g_images.size());
    size_t shown = 0;
    for (const auto &u : g_images) {
        if (shown++ >= 6) break;
        printf("      img %s\n", u.c_str());
    }
    if (layout) browser_layout_close(layout);
    browser_image_release(&image);
    return 0;
}
