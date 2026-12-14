#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "image_decode.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"


int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: host_images <in> <out.png>\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 3;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *data = malloc((size_t)size);
    if (!data || fread(data, 1, (size_t)size, f) != (size_t)size) return 4;
    fclose(f);

    struct browser_image image = {0};
    enum image_result result = browser_image_decode(data, (size_t)size, &image);
    printf("decode: result=%d %ux%u source=%ux%u frames=%u duration=%u\n", (int)result,
           image.width, image.height, image.source_width, image.source_height,
           image.frame_count, image.duration_ms);
    free(data);
    if (result != IMAGE_READY || !image.pixels) return 5;

    unsigned frame = image.frame_count > 1 ? 1 : 0;
    if (argc > 4) frame = (unsigned)atoi(argv[3]);
    size_t pixels = (size_t)image.width * image.height;
    const uint32_t *base = image.pixels + (size_t)frame * pixels;
    unsigned char *rgb = malloc(pixels * 3);
    for (size_t i = 0; i < pixels; ++i) {
        rgb[i * 3 + 0] = (unsigned char)(base[i] >> 16);
        rgb[i * 3 + 1] = (unsigned char)(base[i] >> 8);
        rgb[i * 3 + 2] = (unsigned char)base[i];
    }
    if (!stbi_write_png(argv[argc - 1], (int)image.width, (int)image.height, 3, rgb,
                        (int)image.width * 3))
        return 6;
    printf("saved %s (frame %u)\n", argv[argc - 1], frame);
    free(rgb);
    browser_image_release(&image);
    return 0;
}
