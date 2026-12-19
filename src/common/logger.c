/* Thread-safe loglama: tek bir mutex, farklı thread'lerin satırlarının karışmasını önler. */
#include "logger.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>

#include "utils.h"

static FILE *log_file = NULL;
static int quiet_mode = 0;

/* Bu kilit kilitlenme modülünde izlenmez ve loglanmaz, yoksa loglama kendini çağırır. */
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Bir satırı hedefe yazar ve hemen boşaltır. Program takılsa da o ana kadarki loglar kaybolmaz. */
static void write_line(FILE *out, const char *prefix, const char *fmt, va_list args) {
    if (prefix != NULL) {
        fputs(prefix, out);
    }
    vfprintf(out, fmt, args);
    fputc('\n', out);
    fflush(out);
}

int logger_init(const char *log_path, int quiet) {
    /* zaman ölçümü burada başlatılır, böylece loglardaki 0 ms programın başlangıcı olur */
    now_ms();

    pthread_mutex_lock(&log_mutex);
    quiet_mode = quiet;
    if (log_path != NULL) {
        log_file = fopen(log_path, "w");
        if (log_file == NULL) {
            pthread_mutex_unlock(&log_mutex);
            fprintf(stderr, "Hata: log dosyasi acilamadi: %s\n", log_path);
            return -1;
        }
    }
    pthread_mutex_unlock(&log_mutex);
    return 0;
}

void log_event(const char *fmt, ...) {
    char prefix[32];
    va_list args;

    pthread_mutex_lock(&log_mutex);
    /* zaman damgası kilit içinde alınır, böylece satırlar dosyada zaman sırasıyla durur */
    snprintf(prefix, sizeof prefix, "[%6lld ms] ", now_ms());
    if (!quiet_mode) {
        va_start(args, fmt);
        write_line(stdout, prefix, fmt, args);
        va_end(args);
    }
    if (log_file != NULL) {
        va_start(args, fmt);
        write_line(log_file, prefix, fmt, args);
        va_end(args);
    }
    pthread_mutex_unlock(&log_mutex);
}

void log_summary(const char *fmt, ...) {
    va_list args;

    pthread_mutex_lock(&log_mutex);
    va_start(args, fmt);
    write_line(stdout, NULL, fmt, args);
    va_end(args);
    if (log_file != NULL) {
        va_start(args, fmt);
        write_line(log_file, NULL, fmt, args);
        va_end(args);
    }
    pthread_mutex_unlock(&log_mutex);
}

void logger_close(void) {
    pthread_mutex_lock(&log_mutex);
    if (log_file != NULL) {
        fclose(log_file);
        log_file = NULL;
    }
    pthread_mutex_unlock(&log_mutex);
}
