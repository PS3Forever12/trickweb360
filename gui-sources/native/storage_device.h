/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_STORAGE_DEVICE_H
#define XB360_STORAGE_DEVICE_H
#include <stdbool.h>
#include <stddef.h>

/* A8: выбор накопителя для данных браузера (localStorage, cookies, settings).
 * Первый запуск без конфига — game: по умолчанию; пользователь может выбрать
 * HDD, USB или MU, если они подключены. */
void storage_device_init(void);
bool storage_device_needs_prompt(void);
int storage_device_count(void);
const char *storage_device_label(int index);
const char *storage_device_root(int index);
int storage_device_default_index(void);
int storage_device_active_index(void);
bool storage_device_choose(int index);
/* Каталог данных с завершающим '/', например "game:/" или "hdd:/TrickWeb360/". */
const char *storage_device_data_dir(void);
bool storage_device_path(char *out, size_t capacity, const char *name);
#endif
