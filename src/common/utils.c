/* Zaman ölçümü, milisaniye uyku ve durdurma bayrağı fonksiyonları. */
#define _POSIX_C_SOURCE 200809L   /* clock_gettime ve nanosleep için */

#include "utils.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>

#define STOP_CHECK_MS 100  /* sleep_interruptible bayrağa en geç bu aralıkla bakar */

static struct timespec start_time;
static pthread_once_t start_once = PTHREAD_ONCE_INIT;

/* thread'ler aynı anda okuyup yazdığı için atomik; ayrıca kilit gerekmez */
static atomic_int stop_flag = 0;

/* Başlangıç zamanını kaydeder. pthread_once sayesinde sadece ilk çağrıda bir kez çalışır. */
static void record_start_time(void) {
    clock_gettime(CLOCK_MONOTONIC, &start_time);
}

long long now_ms(void) {
    struct timespec now;
    long long elapsed_ns;

    pthread_once(&start_once, record_start_time);
    /* sistem saati değişse de geriye gitmeyen saat kullanılır */
    clock_gettime(CLOCK_MONOTONIC, &now);
    elapsed_ns = (long long)(now.tv_sec - start_time.tv_sec) * 1000000000LL
                 + (now.tv_nsec - start_time.tv_nsec);
    return elapsed_ns / 1000000LL;
}

void sleep_ms(int ms) {
    struct timespec remaining;

    if (ms <= 0) {
        return;
    }
    remaining.tv_sec = ms / 1000;
    remaining.tv_nsec = (long)(ms % 1000) * 1000000L;
    /* bir sinyal uykuyu bölerse kalan süre kadar uyumaya devam edilir */
    while (nanosleep(&remaining, &remaining) == -1 && errno == EINTR) {
        continue;
    }
}

void sleep_interruptible(int ms) {
    int step;

    /* uzun uyku parçalara bölünür, her parçadan sonra durdurma bayrağına bakılır */
    while (ms > 0 && !stop_requested()) {
        step = ms < STOP_CHECK_MS ? ms : STOP_CHECK_MS;
        sleep_ms(step);
        ms -= step;
    }
}

void deadline_after_ms(struct timespec *ts, int ms) {
    /* sem_timedwait ve pthread_mutex_timedlock mutlak zamanı CLOCK_REALTIME ile karşılaştırır */
    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_sec += ms / 1000;
    ts->tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts->tv_nsec >= 1000000000L) {
        ts->tv_sec += 1;
        ts->tv_nsec -= 1000000000L;
    }
}

void stop_request(void) {
    atomic_store(&stop_flag, 1);
}

int stop_requested(void) {
    return atomic_load(&stop_flag);
}
