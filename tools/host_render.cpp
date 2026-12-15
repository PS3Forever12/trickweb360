#include "layout_litehtml.h"

#include <curl/curl.h>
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
    CURLU *handle = curl_url();
    if (!handle)
        return 1;
    char *absolute = nullptr;
    bool ok = curl_url_set(handle, CURLUPART_URL, base, 0) == CURLUE_OK &&
        curl_url_set(handle, CURLUPART_URL, href, 0) == CURLUE_OK &&
        curl_url_get(handle, CURLUPART_URL, &absolute, 0) == CURLUE_OK &&
        strlen(absolute) < length;
    if (ok)
        strcpy(url, absolute);
    curl_free(absolute);
    curl_url_cleanup(handle);
    return ok ? 0 : 1;
}

extern "C" void xsdk_log_write(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
}

static size_t receive(char *bytes, size_t size, size_t count, void *arg)
{
    auto &data = *static_cast<std::string *>(arg);
    constexpr size_t limit = 8 * 1024 * 1024;
    if (size && count > (limit - data.size()) / size)
        return 0;
    data.append(bytes, size * count);
    return size * count;
}

static std::string fetch(const char *url, std::string *effective = nullptr)
{
    CURL *request = curl_easy_init();
    if (!request)
        return {};
    std::string result;
    curl_easy_setopt(request, CURLOPT_URL, url);
    curl_easy_setopt(request, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(request, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(request, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(request, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(request, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(request, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(request, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(request, CURLOPT_WRITEDATA, &result);
    curl_easy_setopt(request, CURLOPT_USERAGENT, "TrickWeb360-host/1.0");
    long status = 0;
    if (curl_easy_perform(request) != CURLE_OK ||
        curl_easy_getinfo(request, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK ||
        status < 200 || status >= 300) {
        fprintf(stderr, "fetch failed HTTP %ld: %s\n", status, url);
        result.clear();
    } else if (effective) {
        char *final_url = nullptr;
        if (curl_easy_getinfo(request, CURLINFO_EFFECTIVE_URL, &final_url) == CURLE_OK && final_url)
            *effective = final_url;
    }
    curl_easy_cleanup(request);
    return result;
}

/* A12: загрузчик вложенного документа <iframe> для хоста. */
static char *load_frame(const char *document, const char *href, size_t *size,
                        char *final_url, size_t final_capacity, long *status)
{
    *size = 0;
    if (status)
        *status = 0;
    if (final_url && final_capacity)
        final_url[0] = 0;
    char url[2048];
    if (resolve_page_link(document, href, url, sizeof(url)))
        return nullptr;
    CURL *request = curl_easy_init();
    if (!request)
        return nullptr;
    std::string result;
    curl_easy_setopt(request, CURLOPT_URL, url);
    curl_easy_setopt(request, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(request, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(request, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(request, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(request, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(request, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(request, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(request, CURLOPT_WRITEDATA, &result);
    curl_easy_setopt(request, CURLOPT_USERAGENT, "TrickWeb360-host/1.0");
    long code = 0;
    if (curl_easy_perform(request) != CURLE_OK ||
        curl_easy_getinfo(request, CURLINFO_RESPONSE_CODE, &code) != CURLE_OK || code != 200) {
        if (status)
            *status = code;
        curl_easy_cleanup(request);
        return nullptr;
    }
    if (status)
        *status = code;
    char *final_ptr = nullptr;
    if (curl_easy_getinfo(request, CURLINFO_EFFECTIVE_URL, &final_ptr) == CURLE_OK &&
        final_ptr && final_url && final_capacity)
        snprintf(final_url, final_capacity, "%s", final_ptr);
    curl_easy_cleanup(request);
    char *copy = static_cast<char *>(malloc(result.size() + 1));
    if (!copy)
        return nullptr;
    memcpy(copy, result.c_str(), result.size() + 1);
    *size = result.size();
    return copy;
}

static char *load_resource(const char *base, const char *href, size_t *length)
{
    *length = 0;
    char url[2048];
    if (resolve_page_link(base, href, url, sizeof(url)))
        return nullptr;
    std::string body = fetch(url);
    if (body.empty())
        return nullptr;
    char *copy = static_cast<char *>(malloc(body.size() + 1));
    if (copy) {
        memcpy(copy, body.c_str(), body.size() + 1);
        *length = body.size();
    }
    return copy;
}

static bool write_png(const char *path, const browser_image &image)
{
    std::vector<unsigned char> rgb(static_cast<size_t>(image.width) * image.height * 3);
    for (size_t i = 0; i < rgb.size() / 3; ++i) {
        uint32_t pixel = image.pixels[i];
        rgb[i * 3] = static_cast<unsigned char>(pixel >> 16);
        rgb[i * 3 + 1] = static_cast<unsigned char>(pixel >> 8);
        rgb[i * 3 + 2] = static_cast<unsigned char>(pixel);
    }
    return stbi_write_png(path, image.width, image.height, 3, rgb.data(), image.width * 3) != 0;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        printf("usage: host_render <html|--url> <png> <url> [width height]\n");
        return 2;
    }
    std::string base = argv[3];
    std::vector<char> html;
    if (!strcmp(argv[1], "--url")) {
        std::string body = fetch(argv[3], &base);
        html.assign(body.begin(), body.end());
    } else {
        FILE *file = fopen(argv[1], "rb");
        if (!file)
            return 3;
        char chunk[4096];
        for (size_t bytes; (bytes = fread(chunk, 1, sizeof(chunk), file)) != 0;)
            html.insert(html.end(), chunk, chunk + bytes);
        bool read_ok = !ferror(file);
        fclose(file);
        if (!read_ok)
            return 4;
    }
    if (html.empty())
        return 4;
    unsigned width = argc > 5 ? (unsigned)atoi(argv[4]) : 1280u;
    unsigned height = argc > 5 ? (unsigned)atoi(argv[5]) : 720u;

    browser_layout_set_logger(xsdk_log_write);
    browser_layout_set_frame_loader(load_frame);
    struct browser_image image = {0};
    struct browser_layout *layout = browser_layout_open_viewport(
        html.data(), html.size(), base.c_str(), load_resource, load_resource, (int)width, (int)height, &image);
    if (!layout) { printf("render: failed\n"); return 5; }
    printf("render: %s %ux%u\n", argv[1], image.width, image.height);
    bool ok = write_png(argv[2], image);
    browser_layout_scroll(layout, 2400, &image);
    std::string second = std::string(argv[2]) + ".scroll.png";
    ok = write_png(second.c_str(), image) && ok;
    browser_layout_close(layout);
    browser_image_release(&image);
    return ok ? 0 : 6;
}
