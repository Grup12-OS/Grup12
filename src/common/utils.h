/* Zaman ölçümü, milisaniye uyku ve programı durdurma bayrağı için ortak yardımcılar. */
#ifndef UTILS_H
#define UTILS_H

#include <time.h>

/* Programın başlangıcından bu yana geçen süreyi milisaniye olarak döndürür. */
long long now_ms(void);

/* Çağıran thread'i ms milisaniye uyutur. */
void sleep_ms(int ms);

/* ms milisaniye uyur ama durdurma sinyali gelirse en geç 100 ms içinde uyanır.
   Thread'lerin periyot uykusu için: uzun periyotta da kapanış gecikmez. */
void sleep_interruptible(int ms);

/* Şu andan ms milisaniye sonrasını gösteren mutlak zamanı ts'ye yazar.
   sem_timedwait ve pthread_mutex_timedlock bu zamana kadar bekler. */
void deadline_after_ms(struct timespec *ts, int ms);

/* Süre dolduğunda tüm thread'lere çıkış sinyali verir. */
void stop_request(void);

/* Çıkış sinyali verildiyse 1, verilmediyse 0 döndürür. */
int stop_requested(void);

#endif
