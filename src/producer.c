/* Üretici thread'i: periyodu aralığıyla çıkış tamponuna benzersiz tamsayılar ekler. */
#include "producer.h"

#include <stddef.h>

#include "buffer.h"
#include "metrics.h"
#include "utils.h"

/* Değer (tid + 1) * VALUE_BASE + sıra olur. Plandaki 1001, 2001 düzeni 1000 öğeden sonra
   çakışıyordu; 60 saniyede 1 ms periyotla bile sıra 100000'e ulaşmaz. */
#define VALUE_BASE 100000

void *producer_run(void *arg) {
    const thread_arg_t *targ = arg;
    const thread_cfg_t *self = &targ->cfg->threads[targ->tid];
    buffer_t *out = &targ->buffers[self->out_buf];
    item_t item;
    int seq = 1;

    while (!stop_requested()) {
        item.value = (targ->tid + 1) * VALUE_BASE + seq;
        item.producer_tid = targ->tid;
        item.insert_time = 0;   /* buffer_put ekleme anını yazar */

        if (buffer_insert(out, targ->tid, item) != 0) {
            break;
        }
        metrics_produced(targ->tid, out->id);
        seq++;
        /* uzun periyotta da süre bitince en geç 100 ms içinde çıkılır */
        sleep_interruptible(self->period_ms);
    }
    return NULL;
}
