/* Performans metrikleri: sayaçlar ve özet tablo. */
#define _DEFAULT_SOURCE   /* getrusage ve sysconf(_SC_NPROCESSORS_ONLN) için */

#include "metrics.h"

#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

/* Bir thread'in sayaçları. Her satıra sadece kendi thread'i yazar, bu yüzden kilit gerekmez.
   Özet, thread'ler pthread_join ile beklendikten sonra okunur. */
typedef struct {
    long long produced[MAX_BUFFERS];
    long long consumed[MAX_BUFFERS];
    long long item_wait_ms[MAX_BUFFERS];  /* tüketilen öğelerin tamponda bekleme süreleri toplamı */
    long long lock_waits, lock_wait_ms;
    long long sem_waits, sem_wait_ms;
    long long rollbacks;
} thread_stats_t;

static const config_t *config;
static thread_stats_t stats[MAX_THREADS];

/* Hatalı bir tid ya da bid ile dizinin dışına yazılmasın diye her kayıtta kontrol edilir. */
static int valid_tid(int tid) {
    return config != NULL && tid >= 0 && tid < config->thread_count;
}

static int valid_bid(int bid) {
    return config != NULL && bid >= 0 && bid < config->buffer_count;
}

void metrics_init(const config_t *cfg) {
    config = cfg;
    memset(stats, 0, sizeof stats);
}

void metrics_produced(int tid, int bid) {
    if (valid_tid(tid) && valid_bid(bid)) {
        stats[tid].produced[bid]++;
    }
}

void metrics_consumed(int tid, int bid, long long wait_in_buffer_ms) {
    if (valid_tid(tid) && valid_bid(bid)) {
        stats[tid].consumed[bid]++;
        stats[tid].item_wait_ms[bid] += wait_in_buffer_ms;
    }
}

void metrics_wait(int tid, int is_lock, long long ms) {
    if (!valid_tid(tid)) {
        return;
    }
    if (is_lock) {
        stats[tid].lock_waits++;
        stats[tid].lock_wait_ms += ms;
    } else {
        stats[tid].sem_waits++;
        stats[tid].sem_wait_ms += ms;
    }
}

void metrics_rollback(int tid) {
    if (valid_tid(tid)) {
        stats[tid].rollbacks++;
    }
}

long long metrics_total_produced(int bid) {
    long long total = 0;

    if (!valid_bid(bid)) {
        return 0;
    }
    for (int t = 0; t < config->thread_count; t++) {
        total += stats[t].produced[bid];
    }
    return total;
}

long long metrics_total_consumed(int bid) {
    long long total = 0;

    if (!valid_bid(bid)) {
        return 0;
    }
    for (int t = 0; t < config->thread_count; t++) {
        total += stats[t].consumed[bid];
    }
    return total;
}

/* Bölmede sıfıra bölmeyi önler: payda 0 ise 0 döndürür. */
static double ratio(double num, double den) {
    return den > 0 ? num / den : 0.0;
}

/* Tampon başına eklenen, tüketilen, verim ve öğelerin tamponda ortalama bekleme süresi.
   Ara tüketicinin her aktarımı giriş tamponundan bir tüketim olarak sayılır. */
static void print_buffers(FILE *out, double elapsed_s) {
    long long all_in = 0, all_out = 0, all_wait = 0;

    fprintf(out, "TAMPONLAR\n");
    fprintf(out, "tampon   eklenen  tuketilen  verim (oge/s)  tamponda ort. bekleme (ms)\n");
    for (int b = 0; b < config->buffer_count; b++) {
        long long in = metrics_total_produced(b);
        long long taken = metrics_total_consumed(b);
        long long wait = 0;

        for (int t = 0; t < config->thread_count; t++) {
            wait += stats[t].item_wait_ms[b];
        }
        fprintf(out, "%-6c %9lld %10lld %14.2f %27.2f\n", config->buffers[b].name, in, taken,
                ratio((double)taken, elapsed_s), ratio((double)wait, (double)taken));
        all_in += in;
        all_out += taken;
        all_wait += wait;
    }
    fprintf(out, "%-6s %9lld %10lld %14.2f %27.2f\n", "TOPLAM", all_in, all_out,
            ratio((double)all_out, elapsed_s), ratio((double)all_wait, (double)all_out));
}

/* Thread başına üretim, tüketim, bekleme sayıları ve ortalamaları, bloke süresi, geri alma.
   Bloke süresi = kilit beklemesi + semafor beklemesi, yüzdesi çalışma süresine göre. */
static void print_threads(FILE *out, double elapsed_s) {
    double elapsed_ms = elapsed_s * 1000.0;
    long long all_made = 0, all_taken = 0, all_rollbacks = 0;
    long long lock_n = 0, lock_ms = 0, sem_n = 0, sem_ms = 0;

    fprintf(out, "THREAD'LER (bekleme: adet / ortalama ms, bloke: kilit + semafor beklemesi)\n");
    fprintf(out, "thread  uretti  tuketti    kilit bekleme   semafor bekleme  bloke (ms)  bloke %%"
                 "  geri alma\n");
    for (int t = 0; t < config->thread_count; t++) {
        const thread_stats_t *s = &stats[t];
        long long made = 0, taken = 0;
        long long blocked = s->lock_wait_ms + s->sem_wait_ms;

        for (int b = 0; b < config->buffer_count; b++) {
            made += s->produced[b];
            taken += s->consumed[b];
        }
        fprintf(out, "%-6s %7lld %8lld  %6lld / %6.1f  %6lld / %6.1f %11lld %8.1f %10lld\n",
                config->threads[t].name, made, taken,
                s->lock_waits, ratio((double)s->lock_wait_ms, (double)s->lock_waits),
                s->sem_waits, ratio((double)s->sem_wait_ms, (double)s->sem_waits),
                blocked, 100.0 * ratio((double)blocked, elapsed_ms), s->rollbacks);
        all_made += made;
        all_taken += taken;
        lock_n += s->lock_waits;
        lock_ms += s->lock_wait_ms;
        sem_n += s->sem_waits;
        sem_ms += s->sem_wait_ms;
        all_rollbacks += s->rollbacks;
    }
    /* toplam satırındaki yüzde, thread başına ortalama bloke oranıdır */
    fprintf(out, "%-6s %7lld %8lld  %6lld / %6.1f  %6lld / %6.1f %11lld %8.1f %10lld\n",
            "TOPLAM", all_made, all_taken,
            lock_n, ratio((double)lock_ms, (double)lock_n),
            sem_n, ratio((double)sem_ms, (double)sem_n),
            lock_ms + sem_ms,
            100.0 * ratio((double)(lock_ms + sem_ms), elapsed_ms * config->thread_count),
            all_rollbacks);
}

/* Sürecin harcadığı CPU zamanı (kullanıcı + sistem) ve bunun gerçek süreye oranı.
   Birden çok çekirdek kullanıldığında oran %100'ü geçebilir. */
static void print_cpu(FILE *out, double elapsed_s) {
    struct rusage usage;
    double user_s, sys_s;
    long cores = sysconf(_SC_NPROCESSORS_ONLN);

    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        fprintf(out, "CPU kullanimi olculemedi\n");
        return;
    }
    user_s = (double)usage.ru_utime.tv_sec + (double)usage.ru_utime.tv_usec / 1e6;
    sys_s = (double)usage.ru_stime.tv_sec + (double)usage.ru_stime.tv_usec / 1e6;
    fprintf(out, "CPU zamani: kullanici %.2f s + sistem %.2f s = %.2f s\n", user_s, sys_s,
            user_s + sys_s);
    fprintf(out, "CPU kullanimi: gercek sureye orani %%%.1f",
            100.0 * ratio(user_s + sys_s, elapsed_s));
    if (cores > 0) {
        fprintf(out, " (%ld cekirdek, en fazla %%%ld)", cores, cores * 100);
    }
    fprintf(out, "\n");
}

void metrics_print_summary(FILE *out, double elapsed_s) {
    if (out == NULL || config == NULL) {
        return;
    }
    fprintf(out, "=============================== OZET ===============================\n");
    fprintf(out, "Calisma suresi: %.2f s\n\n", elapsed_s);
    print_buffers(out, elapsed_s);
    fprintf(out, "\n");
    print_threads(out, elapsed_s);
    fprintf(out, "\n");
    print_cpu(out, elapsed_s);
}
