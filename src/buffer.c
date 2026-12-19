/* Sınırlı tampon: dairesel kuyruk, boş/dolu semaforları ve mutex. */
#include "buffer.h"

#include <string.h>

int buffer_create(buffer_t *b, int id, char name, int capacity) {
    memset(b, 0, sizeof *b);
    b->id = id;
    b->name = name;
    b->capacity = capacity;
    return 0;
}

void buffer_destroy(buffer_t *b) {
    (void)b;
}

int buffer_insert(buffer_t *b, int tid, item_t item) {
    (void)b;
    (void)tid;
    (void)item;
    return 0;
}

int buffer_remove(buffer_t *b, int tid, item_t *out) {
    (void)b;
    (void)tid;
    memset(out, 0, sizeof *out);
    return 0;
}

int buffer_wait_item(buffer_t *b, int tid) {
    (void)b;
    (void)tid;
    return 0;
}

int buffer_wait_slot(buffer_t *b, int tid) {
    (void)b;
    (void)tid;
    return 0;
}

void buffer_put(buffer_t *b, item_t item) {
    (void)b;
    (void)item;
}

item_t buffer_take(buffer_t *b) {
    item_t item = {0};

    (void)b;
    return item;
}

void buffer_post_item(buffer_t *b) {
    (void)b;
}

void buffer_post_slot(buffer_t *b) {
    (void)b;
}

int buffer_is_full(buffer_t *b) {
    (void)b;
    return 0;
}

int buffer_is_empty(buffer_t *b) {
    (void)b;
    return 0;
}

int buffer_count(buffer_t *b) {
    (void)b;
    return 0;
}
