/* Zaman ölçümü, milisaniye uyku ve durdurma bayrağı fonksiyonları. */
#include "utils.h"

long long now_ms(void) {
    return 0;
}

void sleep_ms(int ms) {
    (void)ms;
}

void deadline_after_ms(struct timespec *ts, int ms) {
    (void)ms;
    ts->tv_sec = 0;
    ts->tv_nsec = 0;
}

void stop_request(void) {
}

int stop_requested(void) {
    return 0;
}
