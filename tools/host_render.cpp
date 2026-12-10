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
    if (argc < 4) {
        printf("usage: host_render <html> <png> <url> [width height]\n");
        return 2;
    }
    FILE *file = fopen(argv[1], "rb");
    if (!file) return 3;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    std::vector<char> html((size_t)size + 1);
    if (fread(html.data(), 1, (size_t)size, file) != (size_t)size) return 4;
    fclose(file);
    html[(size_t)size] = 0;
    unsigned width = argc > 5 ? (unsigned)atoi(argv[4]) : 1220u;
    unsigned height = argc > 5 ? (unsigned)atoi(argv[5]) : 664u;

    browser_layout_set_logger(xsdk_log_write);
    struct browser_image image = {0};
    struct browser_layout *layout = browser_layout_open_viewport(
        html.data(), (size_t)size, argv[3], nullptr, nullptr, (int)width, (int)height, &image);
    if (!layout) { printf("render: failed\n"); return 5; }
    printf("render: %s %ux%u\n", argv[1], image.width, image.height);
    std::vector<unsigned char> rgb((size_t)image.width * image.height * 3);
    for (unsigned i = 0; i < image.width * image.height; ++i) {
        uint32_t pixel = image.pixels[i];
        rgb[i * 3 + 0] = (unsigned char)(pixel >> 16);
        rgb[i * 3 + 1] = (unsigned char)(pixel >> 8);
        rgb[i * 3 + 2] = (unsigned char)pixel;
    }
    if (!stbi_write_png(argv[2], (int)image.width, (int)image.height, 3, rgb.data(),
                        (int)image.width * 3))
        return 6;
    browser_layout_close(layout);
    browser_image_release(&image);
    return 0;
}
