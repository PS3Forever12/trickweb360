/* SPDX-License-Identifier: GPL-2.0-only */
#include "certificates.h"
#include "transport.h"

#include <mbedtls/x509_crt.h>
#include <stdio.h>
#include <time.h>

#include "xsdk/log.h"

static const char bootstrap[] = "game:/cacert.pem";
static const char updated[] = "game:/cacert-updated.pem";
static const char temporary[] = "game:/cacert-update.tmp";

const char *browser_ca_file(void)
{
    FILE *file = fopen(updated, "rb");
    if (!file)
        return bootstrap;
    fclose(file);
    return updated;
}

static int current(void)
{
    FILE *file = fopen("game:/cacert-updated.time", "r");
    long long checked = 0;
    if (file) {
        if (fscanf(file, "%lld", &checked) != 1)
            checked = 0;
        fclose(file);
    }
    time_t now = time(NULL);
    return now >= 0 && checked > 0 && now >= checked && now - checked < 7 * 86400;
}

void refresh_browser_ca(void)
{
    if (browser_ca_file() == updated && current())
        return;

    struct page page;
    char error[256];
    if (fetch_ca_bundle(bootstrap, &page, error, sizeof(error))) {
        xsdk_log_write("CA update: %s", error);
        return;
    }
    if (page.status != 200 || !page.size) {
        xsdk_log_write("CA update: unexpected HTTP status %ld or empty response", page.status);
        free_page(&page);
        return;
    }

    mbedtls_x509_crt bundle;
    mbedtls_x509_crt_init(&bundle);
    int parsed = mbedtls_x509_crt_parse(&bundle, (const unsigned char *)page.body, page.size + 1);
    mbedtls_x509_crt_free(&bundle);
    if (parsed == 0) {
        FILE *file = fopen(temporary, "wb");
        if (file) {
            int ok = fwrite(page.body, 1, page.size, file) == page.size;
            if (fclose(file) != 0)
                ok = 0;
            if (ok && rename(temporary, updated) == 0) {
                FILE *stamp = fopen("game:/cacert-updated.time", "w");
                if (stamp) {
                    fprintf(stamp, "%lld\n", (long long)time(NULL));
                    fclose(stamp);
                }
                xsdk_log_write("CA update: installed");
            } else {
                remove(temporary);
                xsdk_log_write("CA update: could not install bundle");
            }
        }
    } else {
        xsdk_log_write("CA update: invalid PEM (%d)", parsed);
    }
    free_page(&page);
}
