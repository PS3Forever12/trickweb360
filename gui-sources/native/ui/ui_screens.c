/* SPDX-License-Identifier: GPL-2.0-only */
#include "ui.h"
#include "xsdk/log.h"
#include <stdio.h>
#include <string.h>

const char *ui_export_log(void)
{
    const char *path = xsdk_log_path();
    if (!path)
        return "Журнал недоступен";
    const char *source = path;
    char mapped[160];
    static const char *const prefixes[] = {
        "\\Device\\Harddisk0\\Partition1\\", "\\Device\\Mass0\\",
    };
    static const char *const drives[] = {"hdd:/", "usb0:/"};
    for (unsigned i = 0; i < 2; ++i) {
        size_t length = strlen(prefixes[i]);
        if (!strncmp(path, prefixes[i], length)) {
            snprintf(mapped, sizeof(mapped), "%s%s", drives[i], path + length);
            source = mapped;
            break;
        }
    }
    FILE *input = fopen(source, "rb");
    if (!input)
        return "Журнал недоступен";
    static const char *const destinations[] = {
        "usb0:/XB360-WEB-export.log", "usb1:/XB360-WEB-export.log", "usb2:/XB360-WEB-export.log",
    };
    const char *result = "USB недоступен";
    for (unsigned i = 0; i < 3; ++i) {
        FILE *output = fopen(destinations[i], "wb");
        if (!output)
            continue;
        char buffer[4096];
        size_t bytes;
        bool ok = true;
        while ((bytes = fread(buffer, 1, sizeof(buffer), input)) != 0) {
            if (fwrite(buffer, 1, bytes, output) != bytes) {
                ok = false;
                break;
            }
        }
        ok = !ferror(input) && ok;
        if (fclose(output))
            ok = false;
        if (!ok)
            remove(destinations[i]);
        result = ok ? "Журнал сохранён на USB" : "Ошибка записи на USB";
        break;
    }
    fclose(input);
    return result;
}
