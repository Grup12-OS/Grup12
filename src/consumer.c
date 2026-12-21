/* Tüketici ve ara tüketici thread'i. Ara tüketici öğeyi iki tamponun kilidini birlikte tutarak
   aktarır; zıt sırada kilit alan ara tüketiciler bu yüzden kilitlenebilir (Deney 3). */
#define _POSIX_C_SOURCE 200809L   /* rand_r için */

#include "consumer.h"

#include <stddef.h>
#include <stdlib.h>

#include "buffer.h"
#include "deadlock.h"
#include "logger.h"
#include "metrics.h"
#include "utils.h"

/* A ile B arasında dönen öğenin değeri her aktarımda ikiye katlanır (Deney 5).
   int taşmasın diye çarpım bu sayıya göre mod alınarak tutulur. */
#define VALUE_LIMIT 1000000000

/* Kurban seçilen ara tüketici tekrar denemeden önce 1 ile bu kadar ms arası bekler */
#define RETRY_MAX_MS 10

/* Ara tüketicinin bir aktarım denemesinin sonucu */
typedef enum { TRANSFER_DONE, TRANSFER_STOP, TRANSFER_ROLLBACK } transfer_result_t;

/* Basit tüketici: öğe gelmesini bekler, alır, işlem süresi kadar uyur.
   Bekleme, kilit ve "tuketti" logu buffer_remove içinde. */
static void run_consumer(int tid, const thread_cfg_t *self, buffer_t *in) {
    item_t item;

    while (!stop_requested()) {
        if (buffer_remove(in, tid, &item) != 0) {
            break;
        }
        metrics_consumed(tid, in->id, now_ms() - item.insert_time);
        sleep_interruptible(self->period_ms);
    }
}

/* Aktarım yarıda kaldığında tutulan kilidi bırakır ve iki semafor hakkını iade eder.
   held: tutulan kilidin bid'i, kilit yoksa -1. result: tracked_lock'un dönüşü. */
static transfer_result_t give_back(int tid, buffer_t *in, buffer_t *out, int held, int result) {
    if (held >= 0) {
        tracked_unlock(tid, held);
    }
    buffer_post_item(in);
    buffer_post_slot(out);
    return result == 2 ? TRANSFER_ROLLBACK : TRANSFER_STOP;
}

/* Bir öğeyi in'den alıp değerini ikiyle çarpar ve out'a koyar. İki kilit birlikte tutulur,
   öğe ancak ikisi de alındıktan sonra çıkarılır; geri almada öğe kaybolmaz. */
static transfer_result_t transfer_once(int tid, const thread_cfg_t *self,
                                       buffer_t *in, buffer_t *out) {
    buffer_t *first = in;
    buffer_t *second = out;
    item_t item, made;
    long long waited;
    int result;

    /* semaforlar kilitlerden önce beklenir; kilitlenme sadece kilit sırasından doğmalı */
    if (buffer_wait_item(in, tid) != 0) {
        return TRANSFER_STOP;
    }
    if (buffer_wait_slot(out, tid) != 0) {
        buffer_post_item(in);
        return TRANSFER_STOP;
    }

    /* --sirali: kilitler hep küçük bid'den büyüğe alınır, çevrimsel bekleme oluşamaz */
    if (ordered_mode() && out->id < in->id) {
        first = out;
        second = in;
    }

    result = tracked_lock(tid, first->id);
    if (result != 0) {
        return give_back(tid, in, out, -1, result);
    }
    /* işlem süresi ilk kilit tutulurken geçer, zıt sıralı thread'lerin çakışma ihtimali artar */
    sleep_interruptible(self->period_ms);
    result = tracked_lock(tid, second->id);
    if (result != 0) {
        return give_back(tid, in, out, first->id, result);
    }

    item = buffer_take(in);
    waited = now_ms() - item.insert_time;
    made.value = (int)((long long)item.value * 2 % VALUE_LIMIT);
    made.producer_tid = tid;
    made.insert_time = 0;   /* buffer_put ekleme anını yazar */
    buffer_put(out, made);
    log_event("%s aktardi: %d %c -> %c (yeni deger: %d)", self->name, item.value, in->name,
              out->name, made.value);

    tracked_unlock(tid, second->id);
    tracked_unlock(tid, first->id);
    buffer_post_slot(in);
    buffer_post_item(out);

    /* ara tüketici hem tüketir hem üretir, iki sayaç da artar */
    metrics_consumed(tid, in->id, waited);
    metrics_produced(tid, out->id);
    return TRANSFER_DONE;
}

/* Ara tüketici döngüsü. Kurban seçilirse rastgele kısa bir süre bekleyip yeniden dener;
   hemen denerse aynı çevrim tekrar kurulabilir. */
static void run_transfer(int tid, const thread_cfg_t *self, buffer_t *in, buffer_t *out) {
    unsigned int seed = (unsigned int)now_ms() + 7919u * (unsigned int)tid;
    transfer_result_t result;

    while (!stop_requested()) {
        result = transfer_once(tid, self, in, out);
        if (result == TRANSFER_STOP) {
            break;
        }
        if (result == TRANSFER_ROLLBACK) {
            metrics_rollback(tid);
            sleep_ms(1 + rand_r(&seed) % RETRY_MAX_MS);
        }
    }
}

void *consumer_run(void *arg) {
    const thread_arg_t *targ = arg;
    const thread_cfg_t *self = &targ->cfg->threads[targ->tid];
    buffer_t *in = &targ->buffers[self->in_buf];

    if (self->out_buf < 0) {
        run_consumer(targ->tid, self, in);
    } else {
        run_transfer(targ->tid, self, in, &targ->buffers[self->out_buf]);
    }
    return NULL;
}
