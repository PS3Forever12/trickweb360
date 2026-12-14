#include "layout_litehtml.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <string>
#include <vector>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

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

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    const char *html =
        "<html><body style='background:#f8fafc;color:#111;padding:16px;font-size:18px'>"
        "<h1>Заголовок H1 — bold</h1>"
        "<p>Regular text. <b>Bold text.</b> <i>Italic text.</i> <b><i>Bold italic.</i></b></p>"
        "<p style='font-family:monospace'>mono: 0123456789 const x = 1;</p>"
        "<p style='font-weight:300'>weight 300</p>"
        "<p style='font-weight:900'>weight 900</p>"
        "</body></html>";
    browser_layout_set_logger(xsdk_log_write);
    struct browser_image image = {0};
    struct browser_layout *layout = browser_layout_open_viewport(
        html, strlen(html), "https://local/", nullptr, nullptr, 700, 320, &image);
    if (!layout) return 3;
    std::vector<unsigned char> rgb((size_t)image.width * image.height * 3);
    for (unsigned i = 0; i < image.width * image.height; ++i) {
        uint32_t p = image.pixels[i];
        rgb[i * 3 + 0] = (unsigned char)(p >> 16);
        rgb[i * 3 + 1] = (unsigned char)(p >> 8);
        rgb[i * 3 + 2] = (unsigned char)p;
    }
    if (!stbi_write_png(argv[1], (int)image.width, (int)image.height, 3, rgb.data(), (int)image.width * 3))
        return 4;
    printf("saved %s %ux%u\n", argv[1], image.width, image.height);
    browser_layout_close(layout);
    browser_image_release(&image);
    return 0;
}
