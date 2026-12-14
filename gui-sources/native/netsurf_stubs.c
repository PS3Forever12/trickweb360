#include "layout_netsurf_core.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include "utils/errors.h"
#include "utils/corestrings.h"
#include "utils/nsoption.h"
#include "utils/log.h"
#include "utils/talloc.h"

bool verbose_log;
static void *core_context;

bool browser_netsurf_core_start(void)
{
    if (core_context)
        return true;

    void *context = talloc_init("TrickWeb360 NetSurf");
    if (!context)
        return false;
    if (nsoption_init(NULL, NULL, NULL) != NSERROR_OK) {
        talloc_free(context);
        return false;
    }
    if (corestrings_init() != NSERROR_OK) {
        nsoption_finalise(NULL, NULL);
        talloc_free(context);
        return false;
    }
    core_context = context;
    return true;
}

void browser_netsurf_core_stop(void)
{
    if (!core_context)
        return;

    corestrings_fini();
    nsoption_finalise(NULL, NULL);
    talloc_free(core_context);
    core_context = NULL;
}

void nslog_log(const char *file, const char *function, int line, const char *format, ...)
{
    if (!verbose_log)
        return;

    va_list args;
    fprintf(stderr, "NetSurf %s:%d %s: ", file, line, function);
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
}
