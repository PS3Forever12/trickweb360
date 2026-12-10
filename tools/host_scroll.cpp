#include "layout_litehtml.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <vector>

extern "C" int resolve_page_link(const char *base, const char *href, char *url, size_t length)
{
    if (!href || !*href || strlen(href) >= length) return 1;
    (void)base;
    strcpy(url, href);
    return 0;
}

extern "C" void xsdk_log_write(const char *format, ...)
{
    /* тихо: поштучные логи layout нас не интересуют */
    (void)format;
}

static long now_ms(void)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: host_scroll <html> <url> [passes]\n"); return 2; }
    FILE *file = fopen(argv[1], "rb");
    if (!file) return 3;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    std::vector<char> html((size_t)size + 1);
    if (fread(html.data(), 1, (size_t)size, file) != (size_t)size) return 4;
    fclose(file);
    html[(size_t)size] = 0;
    struct browser_image image = {0};
    long open_started = now_ms();
    struct browser_layout *layout = browser_layout_open_viewport(
        html.data(), (size_t)size, argv[2], nullptr, nullptr, 1220, 664, &image);
    if (!layout) { printf("scroll: open failed\n"); return 5; }
    printf("scroll: open %ld ms\n", now_ms() - open_started);
    int passes = argc > 3 ? atoi(argv[3]) : 12;
    long total = 0, worst = 0;
    for (int i = 0; i < passes; ++i) {
        long step_started = now_ms();
        browser_layout_scroll(layout, 220, &image);
        long step = now_ms() - step_started;
        total += step;
        if (step > worst) worst = step;
    }
    for (int i = 0; i < passes; ++i) {
        long step_started = now_ms();
        browser_layout_scroll(layout, -220, &image);
        long step = now_ms() - step_started;
        total += step;
        if (step > worst) worst = step;
    }
    printf("scroll: %d passes  total %ld ms  average %ld ms  worst %ld ms\n",
           passes * 2, total, total / (passes * 2), worst);
    browser_layout_close(layout);
    browser_image_release(&image);
    return 0;
}
