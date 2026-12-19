/* Performans metrikleri: verim, bekleme süreleri, bloke süreleri ve geri alma sayıları. */
#ifndef METRICS_H
#define METRICS_H

#include <stdio.h>

#include "config.h"

/* Sayaçları sıfırlar. Thread'ler başlamadan önce bir kez çağrılır. */
void metrics_init(const config_t *cfg);

/* tid thread'inin bid tamponuna bir öğe eklediğini kaydeder. */
void metrics_produced(int tid, int bid);

/* tid thread'inin bid tamponundan bir öğe aldığını kaydeder.
   wait_in_buffer_ms: öğenin tamponda beklediği süre. */
void metrics_consumed(int tid, int bid, long long wait_in_buffer_ms);

/* Bir bekleme süresini kaydeder. is_lock: 1 kilit beklemesi, 0 semafor beklemesi. */
void metrics_wait(int tid, int is_lock, long long ms);

/* tid thread'inin kurban seçilip geri alma yaptığını kaydeder. */
void metrics_rollback(int tid);

/* Özet tablo için bid tamponuna eklenen ve tampondan alınan toplam öğe sayısı. */
long long metrics_total_produced(int bid);
long long metrics_total_consumed(int bid);

/* Özet tabloyu out'a yazar. elapsed_s: programın gerçek çalışma süresi (saniye). */
void metrics_print_summary(FILE *out, double elapsed_s);

#endif
