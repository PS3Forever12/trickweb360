/* SPDX-License-Identifier: GPL-2.0-only */
/* Журнал последнего шанса при аппаратном исключении.
 *
 * До этой правки фатальный сбой на приставке не оставлял ничего: XSDK не даёт
 * зарегистрировать векторы 0x200-0x700, а буфер журнала до флешки не доходит.
 * Здесь ставится обработчик ядра и разбирается стек — код исключения, адрес,
 * PC/LR/SP и цепочка возвратов. Приём и раскладка проверенной ABI повторяют
 * подход Tube360 (MIT) из client/x360/player-fault.c, переписанный под наш
 * журнал; сами таблицы смещений те же: PCR 13 -> границы стека 0x70/0x74.
 *
 * Обработчик включается только на проверенной версии ядра и всегда завершает
 * титул: лучше чистый выход с записанной причиной, чем зависание.
 */
#include "fault.h"
#include "transport.h"

#include <stdint.h>
#include <stdio.h>

#ifdef __XSDK__
#include <xsdk/kernel.h>
#include <xsdk/log.h>

/* Смещения и экспорт проверены на ядре 17559 (dashboard 2.0.17559). */
enum { KERNEL_ABI_XENON = 17559, FAULT_HANDLER_EXPORT = 0x36d, KERNEL_VERSION_EXPORT = 0x158 };

static unsigned fault_handling;

static uint32_t fault_word(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

static int fault_in_stack(uint32_t p, uint32_t n, uint32_t low, uint32_t high)
{
    return !(p & 3u) && p >= low && p < high && n <= high - p;
}

static int fault_report(uint32_t pointers)
{
    if (__atomic_exchange_n(&fault_handling, 1, __ATOMIC_ACQ_REL))
        return 0;

    /* Всё, что ещё в памяти, — в журнал: иначе последние строки пропадут. */
    transport_flush_timings();

    uint32_t pcr;
    __asm__("mr %0,13" : "=r"(pcr));
    const uint32_t low = fault_word(pcr + 0x74);
    const uint32_t high = fault_word(pcr + 0x70);

    xsdk_log_write("fault: exception stack=%08x-%08x pointers=%08x", low, high, pointers);
    if (fault_in_stack(pointers, 8, low, high)) {
        const uint32_t record = fault_word(pointers);
        const uint32_t context = fault_word(pointers + 4);
        if (fault_in_stack(record, 20, low, high))
            xsdk_log_write("fault: code=%08x address=%08x", fault_word(record),
                           fault_word(record + 12));
        if (fault_in_stack(context, 0x28, low, high)) {
            uint32_t sp = fault_word(context + 0x24);
            xsdk_log_write("fault: PC=%08x LR=%08x SP=%08x", fault_word(context + 8),
                           fault_word(context + 12), sp);
            for (unsigned i = 0; i < 32 && fault_in_stack(sp, 4, low, high); ++i) {
                const uint32_t next = fault_word(sp);
                if (next <= sp || !fault_in_stack(next, 8, low, high))
                    break;
                xsdk_log_write("fault: stack %u sp=%08x ret=%08x", i, sp, fault_word(next + 4));
                sp = next;
            }
        }
    }
    xsdk_log_write("fault: terminating the title after the exception");
    XamLoaderTerminateTitle();
    return 0;
}

void fault_install(void)
{
    FILE *option = fopen("game:/no-fault-handler.txt", "rb");
    if (option) {
        fclose(option);
        xsdk_log_write("fault: handler disabled by no-fault-handler.txt");
        return;
    }

    HANDLE kernel = 0;
    void *version = NULL;
    if (XexGetModuleHandle("xboxkrnl.exe", &kernel) != 0 ||
        XexGetProcedureAddress(kernel, KERNEL_VERSION_EXPORT, &version) < 0 || !version ||
        ((const uint16_t *)version)[2] != KERNEL_ABI_XENON) {
        xsdk_log_write("fault: handler not installed, kernel ABI is not %d", KERNEL_ABI_XENON);
        return;
    }

    void *install = NULL;
    if (XexGetProcedureAddress(kernel, FAULT_HANDLER_EXPORT, &install) < 0 || !install) {
        xsdk_log_write("fault: handler export %x missing, continuing without it",
                       FAULT_HANDLER_EXPORT);
        return;
    }

    typedef uint32_t (*fault_register)(uintptr_t, uintptr_t);
    const uint32_t status = ((fault_register)install)((uintptr_t)fault_report,
                                                      (uintptr_t)fault_report);
    xsdk_log_write("fault: handler installed status=%08x (kernel %d, opt-out: no-fault-handler.txt)",
                   status, KERNEL_ABI_XENON);
}

#else

void fault_install(void)
{
    /* На хосте аппаратных исключений Xenon нет: обработчик не нужен. */
}

#endif
