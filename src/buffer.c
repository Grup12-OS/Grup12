/* Sınırlı tampon: dairesel kuyruk, boş/dolu semaforları ve mutex. */
#include "buffer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "deadlock.h"
#include "logger.h"
#include "metrics.h"
#include "utils.h"

#define WAIT_STEP_MS 100  /* bekleyen thread durdurma bayrağına bu aralıkla bakar */

int buffer_create(buffer_t *b, int id, const config_t *cfg) {
    memset(b, 0, sizeof *b);
    b->id = id;
    b->name = cfg->buffers[id].name;
    b->cfg = cfg;
    b->capacity = cfg->buffers[id].capacity;

    b->items = malloc((size_t)b->capacity * sizeof *b->items);
    if (b->items == NULL) {
        fprintf(stderr, "Hata: %c tamponu icin bellek ayrilamadi\n", b->name);
        return -1;
    }
    if (sem_init(&b->empty, 0, (unsigned int)b->capacity) != 0) {
        fprintf(stderr, "Hata: %c tamponunun empty semaforu kurulamadi\n", b->name);
        free(b->items);
        return -1;
    }
    if (sem_init(&b->full, 0, 0) != 0) {
        fprintf(stderr, "Hata: %c tamponunun full semaforu kurulamadi\n", b->name);
        sem_destroy(&b->empty);
        free(b->items);
        return -1;
    }
    if (pthread_mutex_init(&b->mutex, NULL) != 0) {
        fprintf(stderr, "Hata: %c tamponunun kilidi kurulamadi\n", b->name);
        sem_destroy(&b->full);
        sem_destroy(&b->empty);
        free(b->items);
        return -1;
    }
    return 0;
}

void buffer_destroy(buffer_t *b) {
    pthread_mutex_destroy(&b->mutex);
    sem_destroy(&b->full);
    sem_destroy(&b->empty);
    free(b->items);
    b->items = NULL;
}

/* Semaforu bir azaltır, gerekirse bekler. 0: alındı, 1: süre bitti. */
static int wait_semaphore(buffer_t *b, int tid, sem_t *sem, wait_kind_t kind) {
    struct timespec deadline;
    long long start;
    int result = 1;

    /* hemen alınabiliyorsa bekleme sayılmaz: log, kilitlenme tablosu ve metrik atlanır */
    if (sem_trywait(sem) == 0) {
        return 0;
    }

    log_event("%s bekliyor: %c %s", b->cfg->threads[tid].name, b->name,
              kind == WAIT_SLOT ? "dolu" : "bos");
    start = now_ms();
    wait_begin(tid, b->id, kind);
    /* süresiz beklenirse program kapanırken thread semaforda takılı kalır */
    while (result != 0 && !stop_requested()) {
        deadline_after_ms(&deadline, WAIT_STEP_MS);
        if (sem_timedwait(sem, &deadline) == 0) {
            result = 0;
        }
    }
    wait_end(tid);
    metrics_wait(tid, 0, now_ms() - start);
    return result;
}

/* Tek kilitli ekleme ve çıkarma için tamponu kilitler. 0: alındı, 1: süre bitti. */
static int lock_buffer(buffer_t *b, int tid) {
    int result;

    /* 2 kurban seçildi demek: bırakılacak başka kilit olmadığı için aynı kilit yeniden istenir */
    do {
        result = tracked_lock(tid, b->id);
    } while (result == 2);
    return result;
}

int buffer_insert(buffer_t *b, int tid, item_t item) {
    /* önce semafor, sonra kilit: kilit tutarken beklenirse tüketici yer açamaz */
    if (buffer_wait_slot(b, tid) != 0) {
        return 1;
    }
    if (lock_buffer(b, tid) != 0) {
        buffer_post_slot(b);
        return 1;
    }
    buffer_put(b, item);
    /* doluluk kilit tutulurken basılır, böylece logdaki değer ekleme anındaki gerçek değerdir */
    log_event("%s uretti: %d -> %c (%c: %d/%d)", b->cfg->threads[tid].name, item.value,
              b->name, b->name, b->count, b->capacity);
    tracked_unlock(tid, b->id);
    buffer_post_item(b);
    return 0;
}

int buffer_remove(buffer_t *b, int tid, item_t *out) {
    if (buffer_wait_item(b, tid) != 0) {
        return 1;
    }
    if (lock_buffer(b, tid) != 0) {
        buffer_post_item(b);
        return 1;
    }
    *out = buffer_take(b);
    log_event("%s tuketti: %d <- %c (%c: %d/%d)", b->cfg->threads[tid].name, out->value,
              b->name, b->name, b->count, b->capacity);
    tracked_unlock(tid, b->id);
    buffer_post_slot(b);
    return 0;
}

int buffer_wait_item(buffer_t *b, int tid) {
    return wait_semaphore(b, tid, &b->full, WAIT_ITEM);
}

int buffer_wait_slot(buffer_t *b, int tid) {
    return wait_semaphore(b, tid, &b->empty, WAIT_SLOT);
}

void buffer_put(buffer_t *b, item_t item) {
    item.insert_time = now_ms();
    b->items[b->tail] = item;
    b->tail = (b->tail + 1) % b->capacity;
    b->count++;
    b->total_in++;
}

item_t buffer_take(buffer_t *b) {
    item_t item = b->items[b->head];

    b->head = (b->head + 1) % b->capacity;
    b->count--;
    b->total_out++;
    return item;
}

void buffer_post_item(buffer_t *b) {
    sem_post(&b->full);
}

void buffer_post_slot(buffer_t *b) {
    sem_post(&b->empty);
}

int buffer_is_full(buffer_t *b) {
    return buffer_count(b) == b->capacity;
}

int buffer_is_empty(buffer_t *b) {
    return buffer_count(b) == 0;
}

int buffer_count(buffer_t *b) {
    int count;

    /* kısa bir okuma olduğu için izli kilit kullanılmaz, yoksa her sorgu log satırı basar */
    pthread_mutex_lock(&b->mutex);
    count = b->count;
    pthread_mutex_unlock(&b->mutex);
    return count;
}
