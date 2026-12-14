/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICKWEB360_FAULT_H
#define TRICKWEB360_FAULT_H

/* Обработчик аппаратных исключений Xenon.
 *
 * Ставится через xboxkrnl (экспорт 0x36d) только если версия ядра совпадает с
 * проверенной (17559): иначе адреса PCR-границ стека неизвестны и разбор
 * опаснее самого падения. Включён по умолчанию; рядом с .xex можно положить
 * `no-fault-handler.txt`, чтобы выключить. */
void fault_install(void);

#endif
