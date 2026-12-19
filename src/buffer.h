/* Sınırlı tampon: iki sayma semaforu ve bir mutex ile korunan dairesel kuyruk. */
#ifndef BUFFER_H
#define BUFFER_H

#include <pthread.h>
#include <semaphore.h>

#include "config.h"

typedef struct {
    int value;
    int producer_tid;
    long long insert_time;  /* now_ms(), tamponda bekleme süresi için */
} item_t;

typedef struct {
    int    id;
    char   name;
    item_t *items;
    int    capacity, head, tail, count;
    long long total_in, total_out;  /* doğruluk kontrolü: eklenen / çıkarılan toplam öğe */
    sem_t  empty, full;             /* boş göz / dolu göz sayısı */
    pthread_mutex_t mutex;
} buffer_t;

/* Üretici ve tüketici thread'lerine verilen ortak argüman. */
typedef struct {
    int tid;                /* cfg->threads içindeki sıra */
    const config_t *cfg;
    buffer_t *buffers;
} thread_arg_t;

/* Tamponu capacity gözle kurar. Bellek ya da semafor hatasında -1 döndürür. */
int buffer_create(buffer_t *b, int id, char name, int capacity);

/* Tamponun belleğini ve senkronizasyon nesnelerini bırakır. Thread'ler bittikten sonra çağrılır. */
void buffer_destroy(buffer_t *b);

/* Öğeyi ekler, tampon doluysa yer açılmasını bekler. 0: eklendi, 1: süre bitti. */
int buffer_insert(buffer_t *b, int tid, item_t item);

/* En eski öğeyi out'a alır, tampon boşsa öğe gelmesini bekler. 0: alındı, 1: süre bitti. */
int buffer_remove(buffer_t *b, int tid, item_t *out);

/* Aşağıdaki parçalar ara tüketici içindir: iki tamponun kilidini birlikte tuttuğu için
   hazır ekleme ve çıkarma akışını kullanamaz. */

/* Dolu ya da boş bir göz ayırır. Kilit tutarken çağrılmaz, yoksa tampon tıkanır.
   0: ayrıldı, 1: süre bitti. */
int buffer_wait_item(buffer_t *b, int tid);
int buffer_wait_slot(buffer_t *b, int tid);

/* Kuyruğa ekler ve kuyruktan alır. Kendileri kilitlemez, tamponun kilidi tutulurken çağrılır. */
void buffer_put(buffer_t *b, item_t item);
item_t buffer_take(buffer_t *b);

/* full ve empty semaforunu artırır. Geri almada ayrılan gözü iade etmek için de kullanılır. */
void buffer_post_item(buffer_t *b);
void buffer_post_slot(buffer_t *b);

/* Tamponun o anki durumu. Diğer thread'ler çalışırken sonuç hemen eskiyebilir. */
int buffer_is_full(buffer_t *b);
int buffer_is_empty(buffer_t *b);

/* Tamponda kalan öğe sayısı. Doğruluk kontrolü: total_in = total_out + count. */
int buffer_count(buffer_t *b);

#endif
