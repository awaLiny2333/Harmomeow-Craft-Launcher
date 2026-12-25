#ifndef MEOW_TEST_HILOG_STUB_H
#define MEOW_TEST_HILOG_STUB_H
/* Host-only stub for compiling meowglguard.c without OHOS headers.
 * Prints messages to stderr (with the OHOS "%{public}" qualifier stripped) so
 * run.sh can assert the A12 format-name log contract. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef enum { LOG_APP = 0 } LogType;
typedef enum { LOG_INFO = 0, LOG_WARN = 1, LOG_ERROR = 2 } LogLevel;

static inline int OH_LOG_Print(LogType t, LogLevel l, unsigned int d,
                               const char *tag, const char *fmt, ...) {
    char clean[1024];
    size_t j = 0;
    for (size_t i = 0; fmt[i] != '\0' && j + 2 < sizeof(clean); i++) {
        if (fmt[i] == '%' && strncmp(fmt + i, "%{public}", 9) == 0) {
            clean[j++] = '%';
            i += 8;
        } else {
            clean[j++] = fmt[i];
        }
    }
    clean[j] = '\0';
    char msg[1200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), clean, ap);
    va_end(ap);
    (void)t; (void)l; (void)d; (void)tag;
    fprintf(stderr, "[hilog] %s\n", msg);
    return 0;
}
#endif
