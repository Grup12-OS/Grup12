/* Performans metrikleri: sayaçlar ve özet tablo. */
#include "metrics.h"

void metrics_init(const config_t *cfg) {
    (void)cfg;
}

void metrics_produced(int tid, int bid) {
    (void)tid;
    (void)bid;
}

void metrics_consumed(int tid, int bid, long long wait_in_buffer_ms) {
    (void)tid;
    (void)bid;
    (void)wait_in_buffer_ms;
}

void metrics_wait(int tid, int is_lock, long long ms) {
    (void)tid;
    (void)is_lock;
    (void)ms;
}

void metrics_rollback(int tid) {
    (void)tid;
}

long long metrics_total_produced(int bid) {
    (void)bid;
    return 0;
}

long long metrics_total_consumed(int bid) {
    (void)bid;
    return 0;
}

void metrics_print_summary(FILE *out, double elapsed_s) {
    (void)out;
    (void)elapsed_s;
}
