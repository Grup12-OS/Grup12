/* Kilitlenme modülü: izlenen kilitler, kaynak tablosu, tespit ve kurtarma arayüzü. */
#ifndef DEADLOCK_H
#define DEADLOCK_H

#include <pthread.h>
#include <stdio.h>

#include "config.h"

/* Bir thread'in o anda neyi beklediği */
typedef enum { WAIT_NONE, WAIT_LOCK, WAIT_SLOT, WAIT_ITEM } wait_kind_t;

/* Tampon kilitlerini (bid sırasıyla) saklar; ordered_mode: --sirali verildi mi */
int  deadlock_init(const config_t *cfg, pthread_mutex_t **locks, int ordered_mode);

/* bid numaralı tamponun kilidini alır.
   Dönüş: 0 = alındı, 1 = süre bitti, 2 = kurban seçildi (tutulan kilitler bırakılmalı) */
int  tracked_lock(int tid, int bid);
void tracked_unlock(int tid, int bid);

/* Semafor beklemesini kaynak tablosuna yazar / siler */
void wait_begin(int tid, int bid, wait_kind_t kind);
void wait_end(int tid);

/* --sirali modunda 1 döner: kilitler hep küçük bid'den büyüğe alınır */
int  ordered_mode(void);

/* Bekleme grafını periyodik tarayan izleme thread'ini başlatır / durdurur */
int  monitor_start(void);
void monitor_stop(void);

/* Özet tablo için bekleme grafında bulunan kilitlenme ve geri alma sayıları.
   Her kilitlenme bir kurbanla çözüldüğü için iki sayı eşit olur. */
void deadlock_stats(int *deadlocks, int *rollbacks);

/* Kilit başına çekişmeyi (kaç kez beklendi, aynı anda en fazla kaç thread bekledi) ve
   tampon kilitlenmesi sayısını out'a yazar. Thread'ler bittikten sonra çağrılır. */
void deadlock_print_contention(FILE *out);

#endif
