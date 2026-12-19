/* Yapılandırma dosyasının program içindeki karşılığı: tamponlar, thread'ler ve çalışma süresi. */
#ifndef CONFIG_H
#define CONFIG_H

#define MAX_BUFFERS 8
#define MAX_THREADS 64
#define NAME_LEN    8

typedef enum { THREAD_PRODUCER, THREAD_CONSUMER } thread_kind_t;

typedef struct {
    char name;          /* 'A', 'B' */
    int  capacity;
} buffer_cfg_t;

typedef struct {
    char name[NAME_LEN];  /* "P1", "C3" */
    thread_kind_t kind;
    int  in_buf;          /* tüketilen tampon, yoksa -1 */
    int  out_buf;         /* üretilen tampon, yoksa -1 */
    int  period_ms;
} thread_cfg_t;

typedef struct {
    buffer_cfg_t buffers[MAX_BUFFERS];
    int          buffer_count;
    thread_cfg_t threads[MAX_THREADS];
    int          thread_count;
    int          run_seconds;   /* t:60 */
} config_t;

/* Yapılandırma dosyasını okuyup cfg'ye doldurur. Ara tüketicide in_buf ve out_buf ikisi de doludur.
   Hata varsa satır numarasıyla stderr'e yazar ve -1 döndürür. */
int config_load(const char *path, config_t *cfg);

#endif
