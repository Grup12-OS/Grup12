/* Programın giriş noktası: yapılandırmayı okur, tamponları ve thread'leri kurar,
   süre dolunca thread'leri durdurup bekler. */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "buffer.h"
#include "config.h"
#include "consumer.h"
#include "deadlock.h"
#include "logger.h"
#include "metrics.h"
#include "producer.h"
#include "utils.h"

#define OUTPUT_DIR "outputs"
#define PATH_LEN   256

/* Komut satırından okunan ayarlar. */
typedef struct {
    const char *config_path;
    int quiet;      /* -q: olaylar ekrana basılmaz, sadece dosyaya yazılır */
    int ordered;    /* --sirali: kilitler hep aynı sırayla alınır */
} options_t;

/* Argümanları okur: ilki config dosyası, ardından -q ve --sirali herhangi bir sırada.
   Hatalı kullanımda -1 döndürür. */
static int parse_args(int argc, char *argv[], options_t *opt) {
    memset(opt, 0, sizeof *opt);
    if (argc < 2 || argv[1][0] == '-') {
        return -1;
    }
    opt->config_path = argv[1];
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-q") == 0) {
            opt->quiet = 1;
        } else if (strcmp(argv[i], "--sirali") == 0) {
            opt->ordered = 1;
        } else {
            fprintf(stderr, "Hata: bilinmeyen secenek: %s\n", argv[i]);
            return -1;
        }
    }
    return 0;
}

/* Log dosyasının yolunu config adından üretir: configs/deney3.conf -> outputs/deney3.log,
   --sirali ile outputs/deney3_sirali.log. Böylece her koşunun logu ayrı dosyada kalır. */
static int make_log_path(const options_t *opt, char *path, size_t size) {
    const char *name = strrchr(opt->config_path, '/');
    size_t len;
    int written;

    name = (name != NULL) ? name + 1 : opt->config_path;
    len = strlen(name);
    if (len > 5 && strcmp(name + len - 5, ".conf") == 0) {
        len -= 5;
    }
    written = snprintf(path, size, "%s/%.*s%s.log", OUTPUT_DIR, (int)len, name,
                       opt->ordered ? "_sirali" : "");
    if (written < 0 || (size_t)written >= size) {
        fprintf(stderr, "Hata: config dosyasinin adi cok uzun: %s\n", opt->config_path);
        return -1;
    }
    return 0;
}

/* Git boş klasörü saklamadığı için outputs/ temiz bir klonda bulunmayabilir. */
static int make_output_dir(void) {
    if (mkdir(OUTPUT_DIR, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "Hata: %s klasoru olusturulamadi: %s\n", OUTPUT_DIR, strerror(errno));
        return -1;
    }
    return 0;
}

/* İlk count tamponu kapatır. Kurulum yarıda kalırsa da kullanılır. */
static void destroy_buffers(buffer_t *buffers, int count) {
    for (int i = 0; i < count; i++) {
        buffer_destroy(&buffers[i]);
    }
}

/* Her thread'i türüne göre başlatır. Biri başlatılamazsa çalışanlar durdurulup beklenir,
   yoksa onlar silinmiş tamponlara erişmeye devam eder. */
static int start_threads(const config_t *cfg, buffer_t *buffers, thread_arg_t *args,
                         pthread_t *threads) {
    for (int i = 0; i < cfg->thread_count; i++) {
        void *(*run)(void *) = (cfg->threads[i].kind == THREAD_PRODUCER) ? producer_run
                                                                         : consumer_run;

        args[i].tid = i;
        args[i].cfg = cfg;
        args[i].buffers = buffers;
        if (pthread_create(&threads[i], NULL, run, &args[i]) != 0) {
            fprintf(stderr, "Hata: %s thread'i baslatilamadi\n", cfg->threads[i].name);
            stop_request();
            for (int j = 0; j < i; j++) {
                pthread_join(threads[j], NULL);
            }
            return -1;
        }
    }
    return 0;
}

/* Kullanım: ./uretici_tuketici <config_dosyasi> [-q] [--sirali]. Hata olursa 1 ile çıkar. */
int main(int argc, char *argv[]) {
    config_t cfg;
    buffer_t buffers[MAX_BUFFERS];
    thread_arg_t args[MAX_THREADS];
    pthread_t threads[MAX_THREADS];
    pthread_mutex_t *locks[MAX_BUFFERS];
    char log_path[PATH_LEN];
    options_t opt;

    if (parse_args(argc, argv, &opt) != 0) {
        fprintf(stderr, "Kullanim: %s <config_dosyasi> [-q] [--sirali]\n", argv[0]);
        return 1;
    }
    if (make_log_path(&opt, log_path, sizeof log_path) != 0 || make_output_dir() != 0) {
        return 1;
    }
    /* loglardaki 0 ms bu çağrıyla başlar */
    if (logger_init(log_path, opt.quiet) != 0) {
        return 1;
    }
    /* hata mesajını satır numarasıyla config_load yazar */
    if (config_load(opt.config_path, &cfg) != 0) {
        logger_close();
        return 1;
    }

    for (int i = 0; i < cfg.buffer_count; i++) {
        if (buffer_create(&buffers[i], i, &cfg) != 0) {
            destroy_buffers(buffers, i);
            logger_close();
            return 1;
        }
        locks[i] = &buffers[i].mutex;
    }
    if (deadlock_init(&cfg, locks, opt.ordered) != 0) {
        fprintf(stderr, "Hata: kilitlenme modulu baslatilamadi\n");
        destroy_buffers(buffers, cfg.buffer_count);
        logger_close();
        return 1;
    }
    metrics_init(&cfg);
    if (monitor_start() != 0) {
        fprintf(stderr, "Hata: izleme thread'i baslatilamadi\n");
        destroy_buffers(buffers, cfg.buffer_count);
        logger_close();
        return 1;
    }
    if (start_threads(&cfg, buffers, args, threads) != 0) {
        monitor_stop();
        destroy_buffers(buffers, cfg.buffer_count);
        logger_close();
        return 1;
    }

    sleep_ms(cfg.run_seconds * 1000);
    /* thread'ler bayrağı en geç 100 ms'lik bekleme adımlarında görüp çıkar */
    stop_request();
    for (int i = 0; i < cfg.thread_count; i++) {
        pthread_join(threads[i], NULL);
    }
    /* monitor çalışan thread'leri izlediği için onlar bittikten sonra durdurulur */
    monitor_stop();

    destroy_buffers(buffers, cfg.buffer_count);
    logger_close();
    return 0;
}
