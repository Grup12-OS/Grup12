/* Performans metrikleri: sayaçlar ve özet tablo. */
#include <string.h>

#include "metrics.h"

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

void metrics_print_summary(FILE *out, double elapsed_s) {
    (void)out;
    (void)elapsed_s;
}
