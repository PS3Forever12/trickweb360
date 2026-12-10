#include "markup_prune.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 3;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *html = malloc((size_t)size + 1);
    if (!html || fread(html, 1, (size_t)size, f) != (size_t)size) return 4;
    html[size] = 0;
    fclose(f);
    size_t out_size = 0;
    struct markup_prune_stats stats = {0};
    char *out = markup_prune(html, (size_t)size, &out_size, &stats, argc > 3);
    if (!out) { printf("no prune (out=NULL)\n"); return 5; }
    FILE *w = fopen(argv[2], "wb");
    fwrite(out, 1, out_size, w);
    fclose(w);
    printf("%ld -> %zu bytes (-%.1f%%) scripts=%u comments=%u attrs=%u\n",
           size, out_size, 100.0 * (size - (long)out_size) / size,
           stats.scripts, stats.comments, stats.attributes);
    free(out);
    free(html);
    return 0;
}
