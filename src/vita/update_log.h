#pragma once
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#define UPDATE_LOG "ux0:data/vitashelflauncher/updater.log"

static void update_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void update_log(const char *format, ...) {
    int saved = errno;
    FILE *log = fopen(UPDATE_LOG, "ab");
    if (log && !fseek(log, 0, SEEK_END) && ftell(log) >= 128 * 1024) {
        fclose(log);
        log = fopen(UPDATE_LOG, "wb");
    }
    if (log) {
        va_list args;
        fprintf(log, "[%lld] ", (long long)time(NULL));
        va_start(args, format);
        vfprintf(log, format, args);
        va_end(args);
        fputc('\n', log);
        fclose(log);
    }
    errno = saved;
}
