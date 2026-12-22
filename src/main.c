/* Programın giriş noktası: yapılandırmayı okur, tamponları ve thread'leri kurar,
   süre dolunca thread'leri durdurup bekler, doğruluk kontrolünü ve özeti basar. */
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

/* Çıktı dosyalarının ortak önekini config adından üretir: configs/deney3.conf -> outputs/deney3,
   --sirali ile outputs/deney3_sirali. Böylece her koşunun logu ve özeti ayrı dosyada kalır. */
static int make_output_base(const options_t *opt, char *path, size_t size) {
    const char *name = strrchr(opt->config_path, '/');
    size_t len;
    int written;

    name = (name != NULL) ? name + 1 : opt->config_path;
    len = strlen(name);
    if (len > 5 && strcmp(name + len - 5, ".conf") == 0) {
        len -= 5;
    }
    written = snprintf(path, size, "%s/%.*s%s", OUTPUT_DIR, (int)len, name,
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

/* Her tampon için eklenen = çıkarılan + kalan dengesini kontrol eder ve out'a yazar.
   Kayıp ya da iki kez tüketilen öğe olsaydı denge bozulurdu. Hepsi tutarsa 0 döndürür. */
static int check_balance(FILE *out, const buffer_t *buffers, int count) {
    int failed = 0;

    for (int i = 0; i < count; i++) {
        const buffer_t *b = &buffers[i];
        int ok = (b->total_in == b->total_out + b->count);

        fprintf(out, "DOGRULUK %c: uretilen %lld = tuketilen %lld + kalan %d -> %s\n", b->name,
                b->total_in, b->total_out, b->count, ok ? "TAMAM" : "HATA");
        if (!ok) {
            failed = 1;
        }
    }
    return failed;
}

/* Tamponların program sonundaki doluluğunu yazar. Darboğazın yönünü gösterir: dolu kalan
   tamponda tüketiciler, boş kalanda üreticiler yetişememiştir (örneğin Deney 4). */
static void print_fill(FILE *out, buffer_t *buffers, int count) {
    for (int i = 0; i < count; i++) {
        buffer_t *b = &buffers[i];
        const char *state = "kismen dolu";

        if (buffer_is_full(b)) {
            state = "dolu";
        } else if (buffer_is_empty(b)) {
            state = "bos";
        }
        fprintf(out, "TAMPON %c: program sonunda %d/%d, %s\n", b->name, buffer_count(b),
                b->capacity, state);
    }
}

/* Doğruluk kontrolünü, metrik tablosunu ve kilitlenme sayılarını out'a yazar.
   Ekrana ve özet dosyasına aynı metin gitsin diye iki kez çağrılır. */
static int print_report(FILE *out, buffer_t *buffers, int count, double elapsed_s) {
    int deadlocks, rollbacks;
    int failed;

    failed = check_balance(out, buffers, count);
    print_fill(out, buffers, count);
    fprintf(out, "\n");
    metrics_print_summary(out, elapsed_s);
    fprintf(out, "\n");
    deadlock_print_contention(out);
    deadlock_stats(&deadlocks, &rollbacks);
    fprintf(out, "Kilitlenme: %d (dakikada %.2f), geri alma: %d\n", deadlocks,
            elapsed_s > 0 ? deadlocks * 60.0 / elapsed_s : 0.0, rollbacks);
    return failed;
}

/* Raporu özet dosyasına yazar. Dosya açılamazsa -1 döndürür. */
static int write_summary_file(const char *path, buffer_t *buffers, int count,
                              double elapsed_s) {
    FILE *f = fopen(path, "w");

    if (f == NULL) {
        fprintf(stderr, "Hata: ozet dosyasi acilamadi: %s (%s)\n", path, strerror(errno));
        return -1;
    }
    print_report(f, buffers, count, elapsed_s);
    if (fclose(f) != 0) {
        fprintf(stderr, "Hata: ozet dosyasi yazilamadi: %s\n", path);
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
    char base[PATH_LEN];
    char log_path[PATH_LEN + 16];
    char summary_path[PATH_LEN + 16];
    long long start_ms;
    double elapsed_s;
    int failed;
    options_t opt;

    if (parse_args(argc, argv, &opt) != 0) {
        fprintf(stderr, "Kullanim: %s <config_dosyasi> [-q] [--sirali]\n", argv[0]);
        return 1;
    }
    if (make_output_base(&opt, base, sizeof base) != 0 || make_output_dir() != 0) {
        return 1;
    }
    snprintf(log_path, sizeof log_path, "%s.log", base);
    snprintf(summary_path, sizeof summary_path, "%s_ozet.txt", base);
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
    start_ms = now_ms();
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
    /* verim gerçek süreye bölünür: kapanış t'yi birkaç ms aşabilir */
    elapsed_s = (now_ms() - start_ms) / 1000.0;

    /* thread'ler bittiği için tampon alanları kilitsiz okunabilir */
    fflush(stdout);
    failed = print_report(stdout, buffers, cfg.buffer_count, elapsed_s);
    fflush(stdout);
    if (write_summary_file(summary_path, buffers, cfg.buffer_count, elapsed_s) != 0) {
        failed = 1;
    } else {
        /* -q modunda olaylar ekranda görünmediği için tam logun yeri burada söylenir */
        log_summary("Tam log: %s, ozet: %s", log_path, summary_path);
    }

    destroy_buffers(buffers, cfg.buffer_count);
    logger_close();
    return failed ? 1 : 0;
}
