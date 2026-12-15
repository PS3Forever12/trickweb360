/* SPDX-License-Identifier: GPL-2.0-only */
/* A8 host-тест: JSON-файл на «HDD», лимит 2 МБ, LRU, sessionStorage. */
#include "storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* page_script.o тянет сертификаты, но тесту хранилища они не нужны. */
const char *browser_ca_file(void);

const char *browser_ca_file(void)
{
    return NULL;
}

static int failures;

static void check(const char *name, int condition)
{
    if (!condition) {
        fprintf(stderr, "A8 FAIL %s\n", name);
        ++failures;
    }
}

int main(void)
{
    char directory[] = "/tmp/a8-storage-XXXXXX";
    if (!mkdtemp(directory)) {
        perror("mkdtemp");
        return 1;
    }
    if (chdir(directory) != 0) {
        perror("chdir");
        return 1;
    }

    struct browser_storage *storage = browser_storage_open("https://pspx.ru/forum", true);
    check("open", storage && !browser_storage_disabled(storage));
    check("set t", storage && browser_storage_set(storage, "t", "1") == 0);
    check("count 1", storage && browser_storage_count(storage) == 1);
    check("get t", storage && !strcmp(browser_storage_get(storage, "t") ?: "", "1"));
    browser_storage_close(storage);

    FILE *file = fopen("hdd:/TrickWeb360/ls/pspx.ru.json", "rb");
    check("file on hdd", file != NULL);
    if (file) {
        char text[512] = {0};
        fread(text, 1, sizeof(text) - 1, file);
        fclose(file);
        check("json origin", strstr(text, "\"origin\":\"pspx.ru\"") != NULL);
        check("json t", strstr(text, "[\"t\",\"1\"]") != NULL);
    }

    storage = browser_storage_open("https://pspx.ru/other", true);
    check("reload t", storage && !strcmp(browser_storage_get(storage, "t") ?: "", "1"));
    const char *special_key = "a\"b\\c\nd\te";
    const char *special_value = "Привет / \"мир\"\n";
    check("set special", storage && browser_storage_set(storage, special_key, special_value) == 0);
    check("get special", storage && !strcmp(browser_storage_get(storage, special_key) ?: "", special_value));
    check("remove", (browser_storage_remove(storage, "t"), browser_storage_get(storage, "t") == NULL));
    check("clear", (browser_storage_clear(storage), browser_storage_count(storage) == 0));
    browser_storage_close(storage);

    storage = browser_storage_open("https://pspx.ru/", true);
    check("cleared on disk", storage && browser_storage_count(storage) == 0);
    browser_storage_close(storage);

    storage = browser_storage_open("https://pspx.ru/session", false);
    check("session open", storage && !browser_storage_disabled(storage));
    check("session set", storage && browser_storage_set(storage, "s", "2") == 0);
    check("session get", storage && !strcmp(browser_storage_get(storage, "s") ?: "", "2"));
    browser_storage_close(storage);
    storage = browser_storage_open("https://pspx.ru/session", false);
    check("session reset", storage && browser_storage_count(storage) == 0);
    browser_storage_close(storage);

    char value[200001];
    memset(value, 'x', sizeof(value) - 1);
    value[sizeof(value) - 1] = 0;
    storage = browser_storage_open("https://lru.example/", true);
    for (int i = 0; i < 10; ++i) {
        char key[8];
        snprintf(key, sizeof(key), "k%d", i);
        check("lru fill", browser_storage_set(storage, key, value) == 0);
    }
    check("lru count", browser_storage_count(storage) == 10);
    check("lru touch k0", browser_storage_get(storage, "k0") != NULL);
    check("lru add k10", browser_storage_set(storage, "k10", value) == 0);
    check("lru keeps touched", browser_storage_get(storage, "k0") != NULL);
    check("lru evicts oldest", browser_storage_get(storage, "k1") == NULL);
    check("lru keeps new", browser_storage_get(storage, "k10") != NULL);
    char *huge = malloc(2 * 1024 * 1024 + 1);
    if (huge) {
        memset(huge, 'y', 2 * 1024 * 1024);
        huge[2 * 1024 * 1024] = 0;
        check("quota single", browser_storage_set(storage, "huge", huge) == 1);
        free(huge);
    }
    browser_storage_close(storage);

    storage = browser_storage_open("https://lru.example/", true);
    check("lru persisted", storage && browser_storage_count(storage) == 10);
    check("lru persisted value", storage && browser_storage_get(storage, "k10") != NULL);
    browser_storage_close(storage);

    if (chdir("/") != 0) {
        perror("chdir");
        return 1;
    }
    char cleanup[512];
    snprintf(cleanup, sizeof(cleanup), "rm -rf '%s'", directory);
    if (system(cleanup) != 0)
        fprintf(stderr, "cleanup failed: %s\n", cleanup);
    printf("A8 STORAGE HOST %s\n", failures ? "FAIL" : "OK");
    return failures ? 1 : 0;
}
