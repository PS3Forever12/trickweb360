#include "layout_litehtml.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <cstdarg>
#include <string>
#include <vector>

extern "C" int resolve_page_link(const char *base, const char *href, char *url, size_t length)
{
    if (!href || !*href)
        return 1;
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

static char *no_resource(const char *, const char *, size_t *size)
{
    *size = 0;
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
    if (argc < 2) return 2;
    browser_layout_set_logger(xsdk_log_write);
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 3;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<char> html((size_t)n);
    if (fread(html.data(), 1, html.size(), f) != html.size()) return 4;
    fclose(f);
    struct browser_image image = {0};
    struct browser_layout *layout = browser_layout_open_viewport(html.data(), html.size(),
        "https://en.wikipedia.org/wiki/AMD", no_resource, no_resource, 1220, 664, &image);
    printf("RESULT: %s decoded=%u\n", layout ? "OK" : "NULL",
           layout ? browser_layout_decoded_images(layout) : 0u);
    if (layout) browser_layout_close(layout);
    browser_image_release(&image);
    return 0;
}
