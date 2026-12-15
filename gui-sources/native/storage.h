/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_BROWSER_STORAGE_H
#define XB360_BROWSER_STORAGE_H
#include <stdbool.h>
#include <stddef.h>

/* A8: localStorage/sessionStorage. Локальное хранилище живёт в
 * HDD:\TrickWeb360\ls\<host>.json, сессионное — только в памяти документа. */
struct browser_storage;

struct browser_storage *browser_storage_open(const char *address, bool persistent);
void browser_storage_close(struct browser_storage *storage);

size_t browser_storage_count(const struct browser_storage *storage);
const char *browser_storage_key(const struct browser_storage *storage, size_t index);
const char *browser_storage_get(struct browser_storage *storage, const char *key);
/* 0 — значение сохранено, 1 — квота/память, 2 — хранилище отключено. */
int browser_storage_set(struct browser_storage *storage, const char *key, const char *value);
void browser_storage_remove(struct browser_storage *storage, const char *key);
void browser_storage_clear(struct browser_storage *storage);
bool browser_storage_disabled(const struct browser_storage *storage);
#endif
