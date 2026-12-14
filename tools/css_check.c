#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "markup_prune.h"

static char *slurp(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(buf); return NULL; }
    buf[n] = 0;
    fclose(f);
    *size = (size_t)n;
    return buf;
}

static void count(const char *text, size_t size, int *open, int *close, int *vars, int *supports)
{
    *open = *close = *vars = *supports = 0;
    for (size_t i = 0; i < size; ++i) {
        if (text[i] == '{') ++*open;
        else if (text[i] == '}') ++*close;
        else if (text[i] == '-' && i + 1 < size && text[i + 1] == '-') ++*vars;
        else if (i + 9 <= size && !memcmp(text + i, "@supports", 9)) { ++*supports; i += 8; }
    }
}

int main(int argc, char **argv)
{
    int bad = 0;
    for (int i = 1; i < argc; ++i) {
        size_t size = 0;
        char *css = slurp(argv[i], &size);
        const char *short_name = strlen(argv[i]) > 52 ? argv[i] + strlen(argv[i]) - 52 : argv[i];
        if (!css) { printf("%-52s ПРОБЛЕМА ЧТЕНИЯ\n", short_name); continue; }
        int o0, c0, v0, s0, o1, c1, v1, s1;
        count(css, size, &o0, &c0, &v0, &s0);
        size_t out_size = 0;
        char *clean = markup_css_sanitize(css, size, &out_size);
        if (!clean) {
            printf("%-52s без изменений (%zu байт)\n", short_name, size);
            free(css);
            continue;
        }
        count(clean, out_size, &o1, &c1, &v1, &s1);
        printf("%-52s %6zu -> %6zu  блоки %d/%d -> %d/%d  @supports %d->%d  дефисы %d->%d %s\n",
               short_name, size, out_size, o0, c0, o1, c1, s0, s1, v0, v1,
               (o1 == c1 && s1 == 0) ? "OK" : "!!! ПРОБЛЕМА");
        if (o1 != c1 || s1 != 0)
            bad = 1;
        free(clean);
        free(css);
    }
    return bad;
}
