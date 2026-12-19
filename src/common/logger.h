/* Zaman damgalı, thread-safe loglama: olaylar hem ekrana hem log dosyasına yazılır. */
#ifndef LOGGER_H
#define LOGGER_H

/* Log dosyasını açar. log_path NULL ise sadece ekrana yazılır.
   quiet 1 ise olaylar ekrana basılmaz, sadece dosyaya yazılır. Hata olursa -1 döndürür. */
int logger_init(const char *log_path, int quiet);

/* "[  1532 ms] " önekiyle bir olay satırı yazar. Satır sonu otomatik eklenir. */
void log_event(const char *fmt, ...);

/* Önek eklemeden özet satırı yazar. Sessiz modda da ekrana basılır. */
void log_summary(const char *fmt, ...);

/* Log dosyasını kapatır. */
void logger_close(void);

#endif
