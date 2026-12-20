/* Kilitlenme modülü. Bu sürümde kilitler izlenmeden doğrudan alınıp bırakılır,
   böylece diğer modüller gerçek tespit kodu gelmeden çalışabilir. */
#include <stddef.h>
#include "deadlock.h"

static pthread_mutex_t *buffer_locks[MAX_BUFFERS];
static int lock_count = 0;

/* Tampon kilitlerinin adreslerini bid sırasıyla saklar */
int deadlock_init(const config_t *cfg, pthread_mutex_t **locks, int ordered) {
    int i;

    if (cfg == NULL || locks == NULL || cfg->buffer_count > MAX_BUFFERS) {
        return -1;
    }
    (void)ordered;
    lock_count = cfg->buffer_count;
    for (i = 0; i < lock_count; i++) {
        buffer_locks[i] = locks[i];
    }
    return 0;
}

/* Kilidi beklenerek alır; geçersiz bid için -1 döner */
int tracked_lock(int tid, int bid) {
    (void)tid;
    if (bid < 0 || bid >= lock_count) {
        return -1;
    }
    pthread_mutex_lock(buffer_locks[bid]);
    return 0;
}

/* Kilidi bırakır */
void tracked_unlock(int tid, int bid) {
    (void)tid;
    if (bid < 0 || bid >= lock_count) {
        return;
    }
    pthread_mutex_unlock(buffer_locks[bid]);
}

/* Semafor beklemesi henüz tabloya yazılmıyor */
void wait_begin(int tid, int bid, wait_kind_t kind) {
    (void)tid;
    (void)bid;
    (void)kind;
}

void wait_end(int tid) {
    (void)tid;
}

/* Sıralı mod henüz desteklenmiyor: kilitler giriş -> çıkış sırasıyla alınır */
int ordered_mode(void) {
    return 0;
}

int monitor_start(void) {
    return 0;
}

void monitor_stop(void) {
}

/* Tespit olmadığı için iki sayaç da sıfır */
void deadlock_stats(int *deadlocks, int *rollbacks) {
    if (deadlocks != NULL) {
        *deadlocks = 0;
    }
    if (rollbacks != NULL) {
        *rollbacks = 0;
    }
}
