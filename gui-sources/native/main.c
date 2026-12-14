/* SPDX-License-Identifier: GPL-2.0-only */
#include "transport.h"

#include <stdio.h>

int main(int argc, char **argv)
{
    const char *url = argc > 1 ? argv[1] : "http://example.com/";
    if (transport_start() != 0)
        return 1;

    struct page page;
    char error[256];
    int result = fetch_page(url, NULL, &page, error, sizeof(error));
    if (result) {
        fprintf(stderr, "%s\n", error);
    } else {
        printf("HTTP %ld\n", page.status);
        if (page.size)
            fwrite(page.body, 1, page.size, stdout);
        free_page(&page);
    }
    transport_stop();
    return result;
}


