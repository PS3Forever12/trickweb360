/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage_device.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef __XSDK__
#include <xsdk/log.h>
#define DEVICE_LOG(...) xsdk_log_write(__VA_ARGS__)
#else
#define DEVICE_LOG(...) ((void)0)
#endif

enum {
    DEVICE_MAX = 6,
    DEVICE_LABEL = 32,
    DEVICE_ROOT = 12,
    DEVICE_DIR = 96,
    DEVICE_PATH = 160
};

struct device_entry {
    char root[DEVICE_ROOT];
    char label[DEVICE_LABEL];
};

static struct device_entry devices[DEVICE_MAX];
static int device_count, active_index;
static bool initialized, needs_prompt;
static char data_dir[DEVICE_DIR];

static bool path_is_dir(const char *path)
{
    struct stat status;
    return stat(path, &status) == 0 && S_ISDIR(status.st_mode);
}

static bool ensure_dir(const char *path)
{
    if (mkdir(path, 0777) == 0)
        return true;
    return path_is_dir(path);
}

static bool root_exists(const char *root)
{
    char path[DEVICE_ROOT + 2];
    snprintf(path, sizeof(path), "%s/", root);
    return path_is_dir(path);
}

static void device_add(const char *root, const char *label)
{
    if (device_count >= DEVICE_MAX)
        return;
    for (int i = 0; i < device_count; ++i)
        if (!strcmp(devices[i].root, root))
            return;
    snprintf(devices[device_count].root, sizeof(devices[device_count].root), "%s", root);
    snprintf(devices[device_count].label, sizeof(devices[device_count].label), "%s", label);
    ++device_count;
}

static void update_data_dir(void)
{
    data_dir[0] = 0;
    if (active_index < 0 || active_index >= device_count)
        return;
    const char *root = devices[active_index].root;
    if (!strcmp(root, "game:"))
        snprintf(data_dir, sizeof(data_dir), "%s/", root);
    else
        snprintf(data_dir, sizeof(data_dir), "%s/TrickWeb360/", root);
}

static int device_index(const char *root)
{
    for (int i = 0; i < device_count; ++i)
        if (!strcasecmp(devices[i].root, root))
            return i;
    return -1;
}

static bool read_config(const char *path, char *root, size_t capacity)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    char line[128];
    bool found = false;
    while (!found && fgets(line, sizeof(line), file)) {
        char *at = line;
        while (*at == ' ' || *at == '\t' || *at == '"')
            ++at;
        if (!*at || *at == '#' || *at == ';' || *at == '[' || *at == '\r' || *at == '\n')
            continue;
        char *value = at;
        if (!strncasecmp(at, "root=", 5))
            value = at + 5;
        else if (!strncasecmp(at, "device=", 7))
            value = at + 7;
        while (*value == ' ' || *value == '\t' || *value == '"')
            ++value;
        char *end = value + strlen(value);
        while (end > value && (end[-1] == '\r' || end[-1] == '\n' || end[-1] == ' ' ||
                               end[-1] == '\t' || end[-1] == '"'))
            --end;
        *end = 0;
        if (*value) {
            snprintf(root, capacity, "%s", value);
            found = true;
        }
    }
    fclose(file);
    return found;
}

static bool write_config(const char *path, const char *root)
{
    FILE *file = fopen(path, "wb");
    if (!file)
        return false;
    const bool written = fprintf(file, "root=%s\n", root) > 0;
    return fclose(file) == 0 && written;
}

static bool device_writable(void)
{
    char probe[DEVICE_PATH];
    snprintf(probe, sizeof(probe), "%stw-device-probe.tmp", data_dir);
    FILE *file = fopen(probe, "wb");
    if (!file)
        return false;
    fclose(file);
    remove(probe);
    return true;
}

void storage_device_init(void)
{
    if (initialized)
        return;
    initialized = true;
    active_index = 0;
    needs_prompt = true;
    device_add("game:", "Game folder");
    if (root_exists("hdd:"))
        device_add("hdd:", "Hard disk");
    if (root_exists("usb0:"))
        device_add("usb0:", "USB drive");
    else if (root_exists("usb:"))
        device_add("usb:", "USB drive");
    if (root_exists("mu0:"))
        device_add("mu0:", "Memory unit");
    else if (root_exists("mu:"))
        device_add("mu:", "Memory unit");
    update_data_dir();

    char root[DEVICE_ROOT] = "";
    bool configured = read_config("game:/TrickWeb360-device.txt", root, sizeof(root));
    for (int i = 0; !configured && i < device_count; ++i) {
        if (!strcmp(devices[i].root, "game:"))
            continue;
        char path[DEVICE_PATH];
        snprintf(path, sizeof(path), "%s/TrickWeb360/TrickWeb360-device.txt", devices[i].root);
        configured = read_config(path, root, sizeof(root));
    }
    if (configured) {
        const int index = device_index(root);
        if (index >= 0) {
            active_index = index;
            needs_prompt = false;
            update_data_dir();
        } else {
            DEVICE_LOG("device: config root=%s unavailable", root);
        }
    }
    if (needs_prompt)
        DEVICE_LOG("device: prompt count=%d default=%s", device_count, devices[0].root);
    else
        DEVICE_LOG("device: root=%s dir=%s", devices[active_index].root, data_dir);
}

bool storage_device_needs_prompt(void)
{
    return !initialized || needs_prompt;
}

int storage_device_count(void)
{
    return device_count;
}

const char *storage_device_label(int index)
{
    return index >= 0 && index < device_count ? devices[index].label : "";
}

const char *storage_device_root(int index)
{
    return index >= 0 && index < device_count ? devices[index].root : "";
}

int storage_device_default_index(void)
{
    return 0;
}

int storage_device_active_index(void)
{
    return active_index;
}

bool storage_device_choose(int index)
{
    if (index < 0 || index >= device_count)
        return false;
    active_index = index;
    update_data_dir();
    if (strcmp(devices[index].root, "game:")) {
        char directory[DEVICE_DIR];
        snprintf(directory, sizeof(directory), "%s", data_dir);
        size_t length = strlen(directory);
        while (length > 1 && directory[length - 1] == '/')
            directory[--length] = 0;
        if (!ensure_dir(directory)) {
            DEVICE_LOG("device: mkdir failed dir=%s", directory);
            return false;
        }
    }
    if (!device_writable()) {
        DEVICE_LOG("device: not writable root=%s", devices[index].root);
        return false;
    }
    char path[DEVICE_PATH];
    bool saved = write_config("game:/TrickWeb360-device.txt", devices[index].root);
    if (!strcmp(devices[index].root, "game:"))
        snprintf(path, sizeof(path), "game:/TrickWeb360-device.txt");
    else
        snprintf(path, sizeof(path), "%sTrickWeb360-device.txt", data_dir);
    if (strcmp(path, "game:/TrickWeb360-device.txt"))
        saved = write_config(path, devices[index].root) || saved;
    if (!saved) {
        /* game: бывает только для чтения: тогда выбор запоминаем на HDD. */
        (void)mkdir("hdd:/TrickWeb360", 0777);
        saved = write_config("hdd:/TrickWeb360/TrickWeb360-device.txt", devices[index].root);
    }
    needs_prompt = false;
    DEVICE_LOG("device: selected root=%s dir=%s config=%s", devices[index].root,
               data_dir, saved ? "ok" : "failed");
    return true;
}

const char *storage_device_data_dir(void)
{
    return data_dir[0] ? data_dir : NULL;
}

bool storage_device_path(char *out, size_t capacity, const char *name)
{
    if (!out || !capacity || !name || !data_dir[0])
        return false;
    snprintf(out, capacity, "%s%s", data_dir, name);
    return true;
}
