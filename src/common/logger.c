/* Thread-safe loglama fonksiyonları. */
#include "logger.h"

int logger_init(const char *log_path, int quiet) {
    (void)log_path;
    (void)quiet;
    return 0;
}

void log_event(const char *fmt, ...) {
    (void)fmt;
}

void log_summary(const char *fmt, ...) {
    (void)fmt;
}

void logger_close(void) {
}
