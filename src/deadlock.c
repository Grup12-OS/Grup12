/* Kilitlenme modülü: izlenen kilitler, kaynak tablosu, bekleme grafı ile çevrim tespiti,
   tampon beklemeleri için uyandırılabilirlik analizi, izleme thread'i ve kurtarma. */
#define _POSIX_C_SOURCE 200809L /* pthread_mutex_timedlock için */

#include "deadlock.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#include "logger.h"
#include "metrics.h"
#include "utils.h"

#define LOCK_STEP_MS 50     /* kilit bekleyen thread iptal/durdurma bayrağına bu aralıkla bakar */
#define MONITOR_STEP_MS 100 /* izleme thread'inin tarama aralığı */
#define BLOCKED_MS 500      /* bundan uzun bekleyen thread bloke sayılır */

/* Bir thread'in kaynak tablosundaki satırı: neyi, ne zamandan beri beklediği, kaç kilit tuttuğu. */
typedef struct {
    wait_kind_t kind;
    int bid;              /* beklenen kilit ya da tampon, beklemiyorsa -1 */
    long long since;      /* beklemenin başladığı an (ms) */
    int blocked_reported; /* bu bekleme için BLOKE satırı basıldı mı */
    int held;             /* tuttuğu kilit sayısı */
    int cancel;           /* izleme thread'i kurban seçti: tuttuğu kilitleri bırakmalı */
    int victim_count;     /* şimdiye kadar kaç kez kurban seçildi */
} thread_state_t;

/* Bir kilidin çekişme sayaçları. */
typedef struct {
    long long waits;  /* kilit hemen alınamadığı için beklenen sayısı */
    int waiters;      /* şu anda bu kilidi bekleyen thread sayısı */
    int max_waiters;  /* aynı anda bekleyen en fazla thread */
} lock_stats_t;

static const config_t *config;
static pthread_mutex_t *buffer_locks[MAX_BUFFERS];
static int ordered = 0;

/* Kaynak tablosu. Kendi kilidi izlenmez ve loglanmaz, yoksa tablo kendini günceller. */
static pthread_mutex_t table_mutex = PTHREAD_MUTEX_INITIALIZER;
static thread_state_t states[MAX_THREADS];
static int holder[MAX_BUFFERS];  /* kilidi tutan thread, boşsa -1 */
static lock_stats_t lock_stats[MAX_BUFFERS];
static int deadlock_count = 0;        /* bekleme grafında bulunan kilit çevrimleri */
static int buffer_deadlock_count = 0; /* tampon bağımlılığından doğan kilitlenmeler */
static int rollback_count = 0;

/* Tampon kilitlenmesi sürdükçe tek olay sayılsın diye: takılı thread varken 1 */
static int stuck_active = 0;

static pthread_t monitor_thread;
static int monitor_running = 0; /* table_mutex ile korunur */

static const char *thread_name(int tid) {
    return config->threads[tid].name;
}

static char buffer_name(int bid) {
    return config->buffers[bid].name;
}

/* msg'nin pos'tan sonrasına yazar. Yer biterse metin kesilir ama tamponun dışına taşmaz;
   çok thread takıldığında mesaj tampona sığmayabilir. */
static void append(char *msg, size_t size, int *pos, const char *fmt, ...) {
    va_list args;
    int written;

    if ((size_t)*pos >= size - 1) {
        return;
    }
    va_start(args, fmt);
    written = vsnprintf(msg + *pos, size - (size_t)*pos, fmt, args);
    va_end(args);
    if (written < 0) {
        return;
    }
    *pos += written;
    if ((size_t)*pos > size - 1) {
        *pos = (int)(size - 1);
    }
}

int deadlock_init(const config_t *cfg, pthread_mutex_t **locks, int ordered_mode) {
    if (cfg == NULL || locks == NULL || cfg->buffer_count > MAX_BUFFERS
        || cfg->thread_count > MAX_THREADS) {
        return -1;
    }
    config = cfg;
    ordered = ordered_mode;
    memset(states, 0, sizeof states);
    memset(lock_stats, 0, sizeof lock_stats);
    for (int i = 0; i < cfg->thread_count; i++) {
        states[i].kind = WAIT_NONE;
        states[i].bid = -1;
    }
    for (int i = 0; i < cfg->buffer_count; i++) {
        buffer_locks[i] = locks[i];
        holder[i] = -1;
    }
    return 0;
}

/* Kilit alındıktan sonra tabloya atama kenarını yazar ve logu basar. */
static void record_acquired(int tid, int bid) {
    pthread_mutex_lock(&table_mutex);
    holder[bid] = tid;
    states[tid].held++;
    states[tid].kind = WAIT_NONE;
    states[tid].bid = -1;
    /* kilit iptal bayrağı görülmeden alındıysa bayrak artık geçersizdir */
    states[tid].cancel = 0;
    pthread_mutex_unlock(&table_mutex);
    log_event("Is parcacigi %s, %c kilidini aldi", thread_name(tid), buffer_name(bid));
}

/* Kilit bekleme kaydını siler, bekleme süresini döndürür. */
static long long clear_wait(int tid) {
    long long waited;

    pthread_mutex_lock(&table_mutex);
    lock_stats[states[tid].bid].waiters--;
    waited = now_ms() - states[tid].since;
    states[tid].kind = WAIT_NONE;
    states[tid].bid = -1;
    pthread_mutex_unlock(&table_mutex);
    return waited;
}

/* Kurban seçilen thread'in iptal bayrağını sıfırlar ve geri almayı sayar.
   Bayrak burada sıfırlanmazsa aynı kilidi yeniden isteyen thread hep 2 alıp döner. */
static void accept_rollback(int tid) {
    char held_names[MAX_BUFFERS * 3 + 1];
    int len = 0;
    int number;

    pthread_mutex_lock(&table_mutex);
    states[tid].cancel = 0;
    number = ++rollback_count;
    for (int b = 0; b < config->buffer_count; b++) {
        if (holder[b] == tid) {
            len += snprintf(held_names + len, sizeof held_names - (size_t)len, "%s%c",
                            len > 0 ? ", " : "", buffer_name(b));
        }
    }
    held_names[len] = '\0';
    pthread_mutex_unlock(&table_mutex);

    log_event("KURTARMA: %s kurban secildi, %s kilidini birakiyor (geri alma #%d)",
              thread_name(tid), len > 0 ? held_names : "-", number);
}

int tracked_lock(int tid, int bid) {
    struct timespec deadline;
    int cancel;
    int rc;

    /* kilit boştaysa bekleme kaydı açılmaz, tablo her alışta gereksiz yere güncellenmez */
    if (pthread_mutex_trylock(buffer_locks[bid]) == 0) {
        record_acquired(tid, bid);
        return 0;
    }

    pthread_mutex_lock(&table_mutex);
    states[tid].kind = WAIT_LOCK;
    states[tid].bid = bid;
    states[tid].since = now_ms();
    states[tid].blocked_reported = 0;
    lock_stats[bid].waits++;
    /* çekişme, monitor taramasında değil beklemeye girerken ölçülür; kısa beklemeler kaçmaz */
    lock_stats[bid].waiters++;
    if (lock_stats[bid].waiters > lock_stats[bid].max_waiters) {
        lock_stats[bid].max_waiters = lock_stats[bid].waiters;
    }
    pthread_mutex_unlock(&table_mutex);

    /* kayıt her zaman aşımında silinmez; silinirse izleme thread'i kenarı göremeyebilir */
    for (;;) {
        deadline_after_ms(&deadline, LOCK_STEP_MS);
        rc = pthread_mutex_timedlock(buffer_locks[bid], &deadline);
        if (rc == 0) {
            metrics_wait(tid, 1, clear_wait(tid));
            record_acquired(tid, bid);
            return 0;
        }
        if (rc != ETIMEDOUT) {
            metrics_wait(tid, 1, clear_wait(tid));
            return 1;
        }
        /* iptal önce kontrol edilir: kurban süre biterken seçildiyse de geri alma yapılır,
           böylece sayılan her kilitlenmenin bir geri alması olur */
        pthread_mutex_lock(&table_mutex);
        cancel = states[tid].cancel;
        pthread_mutex_unlock(&table_mutex);
        if (cancel) {
            metrics_wait(tid, 1, clear_wait(tid));
            accept_rollback(tid);
            return 2;
        }
        if (stop_requested()) {
            metrics_wait(tid, 1, clear_wait(tid));
            return 1;
        }
    }
}

void tracked_unlock(int tid, int bid) {
    pthread_mutex_lock(&table_mutex);
    holder[bid] = -1;
    states[tid].held--;
    pthread_mutex_unlock(&table_mutex);
    /* log kilit bırakılmadan basılır, yoksa sıradaki thread'in "aldi" satırı önce görünebilir */
    log_event("Is parcacigi %s, %c kilidini birakti", thread_name(tid), buffer_name(bid));
    pthread_mutex_unlock(buffer_locks[bid]);
}

void wait_begin(int tid, int bid, wait_kind_t kind) {
    pthread_mutex_lock(&table_mutex);
    states[tid].kind = kind;
    states[tid].bid = bid;
    states[tid].since = now_ms();
    states[tid].blocked_reported = 0;
    pthread_mutex_unlock(&table_mutex);
}

void wait_end(int tid) {
    pthread_mutex_lock(&table_mutex);
    states[tid].kind = WAIT_NONE;
    states[tid].bid = -1;
    pthread_mutex_unlock(&table_mutex);
}

int ordered_mode(void) {
    return ordered;
}

/* Bekleme grafı: Ti, Tj'nin tuttuğu kilidi bekliyorsa Ti -> Tj. Sadece kilitler (tek örnekli
   kaynaklar) kenar oluşturur, bu yüzden çevrim varsa kilitlenme kesindir. */
static void build_wait_for_graph(int edge[MAX_THREADS][MAX_THREADS]) {
    int n = config->thread_count;

    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            edge[i][j] = 0;
        }
        if (states[i].kind == WAIT_LOCK && holder[states[i].bid] >= 0
            && holder[states[i].bid] != i) {
            edge[i][holder[states[i].bid]] = 1;
        }
    }
}

enum { WHITE, GRAY, BLACK };

/* Derinlik öncelikli arama. Gri bir düğüme ulaşılırsa geri kenar, yani çevrim vardır;
   çevrimin başlangıç düğümü *start'a yazılır, düğümler parent zinciriyle bulunur. */
static int dfs(int u, int edge[MAX_THREADS][MAX_THREADS], int color[], int parent[],
               int *start, int *end) {
    color[u] = GRAY;
    for (int v = 0; v < config->thread_count; v++) {
        if (!edge[u][v]) {
            continue;
        }
        if (color[v] == GRAY) {
            *start = v;
            *end = u;
            return 1;
        }
        if (color[v] == WHITE) {
            parent[v] = u;
            if (dfs(v, edge, color, parent, start, end)) {
                return 1;
            }
        }
    }
    color[u] = BLACK;
    return 0;
}

/* Grafta çevrim arar. Bulursa düğümleri sırasıyla cycle'a yazar ve uzunluğunu döndürür. */
static int find_cycle(int edge[MAX_THREADS][MAX_THREADS], int cycle[]) {
    int color[MAX_THREADS];
    int parent[MAX_THREADS];
    int start, end, len = 0;

    for (int i = 0; i < config->thread_count; i++) {
        color[i] = WHITE;
        parent[i] = -1;
    }
    for (int i = 0; i < config->thread_count; i++) {
        if (color[i] == WHITE && dfs(i, edge, color, parent, &start, &end)) {
            /* end'den parent zinciriyle start'a geri gidilir, sonra sıra ters çevrilir */
            for (int v = end; v != start; v = parent[v]) {
                cycle[len++] = v;
            }
            cycle[len++] = start;
            for (int a = 0, b = len - 1; a < b; a++, b--) {
                int tmp = cycle[a];
                cycle[a] = cycle[b];
                cycle[b] = tmp;
            }
            return len;
        }
    }
    return 0;
}

/* Kilit çevrimini raporlar ve en düşük maliyetli thread'i kurban seçer.
   Maliyet = tuttuğu kilit sayısı + önceki kurban seçilme sayısı; hep aynı thread seçilip
   açlık oluşmasın diye ikinci terim eklenir. table_mutex tutulurken çağrılır. */
static void handle_cycle(const int cycle[], int len, char *msg, size_t size) {
    int victim = cycle[0];
    int pos;

    /* kurban henüz geri çekilmediyse bu, zaten sayılmış olan kilitlenmedir. Kurban çekildikten
       sonra aynı thread'ler yeniden kilitlenirse bu yeni bir olaydır ve yeniden sayılır. */
    for (int i = 0; i < len; i++) {
        if (states[cycle[i]].cancel) {
            msg[0] = '\0';
            return;
        }
    }
    deadlock_count++;

    for (int i = 1; i < len; i++) {
        const thread_state_t *a = &states[cycle[i]];
        const thread_state_t *b = &states[victim];

        if (a->held + a->victim_count < b->held + b->victim_count) {
            victim = cycle[i];
        }
    }
    states[victim].cancel = 1;
    states[victim].victim_count++;

    pos = 0;
    append(msg, size, &pos, "!!! OLUMCUL KILITLENME: ");
    for (int i = 0; i < len; i++) {
        append(msg, size, &pos, "%s -> ", thread_name(cycle[i]));
    }
    append(msg, size, &pos, "%s (", thread_name(cycle[0]));
    for (int i = 0; i < len; i++) {
        int t = cycle[i];

        for (int b = 0; b < config->buffer_count; b++) {
            if (holder[b] == t) {
                append(msg, size, &pos, "%s: %c'yi tutuyor, ", thread_name(t), buffer_name(b));
            }
        }
        append(msg, size, &pos, "%c'yi bekliyor%s", buffer_name(states[t].bid),
               i + 1 < len ? " | " : ")");
    }
    append(msg, size, &pos, " -> kurban: %s", thread_name(victim));
}

/* Tampon gözleri çok örnekli kaynaktır, çevrim tek başına kilitlenme demek değildir.
   Ders kitabındaki tespit algoritmasının (Work/Finish) fikrinden uyarlanmıştır: beklemeyen
   thread'ler bitebilir sayılır; bekleyen bir thread'i uyandırabilecek thread'lerden biri
   bitebiliyorsa o da bitebilir. Sonunda bitemeyen ve uzun süredir bekleyenler kilitlenmiştir.
   table_mutex tutulurken çağrılır. Kilitlenen thread kümesini döndürür. */
static uint64_t find_stuck_threads(long long now) {
    int n = config->thread_count;
    int finish[MAX_THREADS];
    int changed = 1;
    uint64_t stuck = 0;

    for (int i = 0; i < n; i++) {
        finish[i] = (states[i].kind == WAIT_NONE);
    }
    while (changed) {
        changed = 0;
        for (int i = 0; i < n; i++) {
            const thread_state_t *s = &states[i];

            if (finish[i]) {
                continue;
            }
            for (int j = 0; j < n && !finish[i]; j++) {
                const thread_cfg_t *w = &config->threads[j];

                if (!finish[j]) {
                    continue;
                }
                /* dolu tamponda yer açan tüketici, boş tampona öğe koyan üretici,
                   kilidi tutan thread bırakarak uyandırır */
                if ((s->kind == WAIT_SLOT && w->in_buf == s->bid)
                    || (s->kind == WAIT_ITEM && w->out_buf == s->bid)
                    || (s->kind == WAIT_LOCK && holder[s->bid] == j)) {
                    finish[i] = 1;
                    changed = 1;
                }
            }
            if (s->kind == WAIT_LOCK && holder[s->bid] < 0) {
                finish[i] = 1;
                changed = 1;
            }
        }
    }
    /* kilit beklemeleri bekleme grafında yakalanır; burada sadece tampon beklemeleri raporlanır.
       Anlık bir görüntüde geçiş halindeki thread'ler yanıltmasın diye kısa beklemeler sayılmaz. */
    for (int i = 0; i < n; i++) {
        if (!finish[i] && states[i].kind != WAIT_LOCK && now - states[i].since >= BLOCKED_MS) {
            stuck |= (uint64_t)1 << i;
        }
    }
    return stuck;
}

/* Tampon bağımlılığından doğan kilitlenmeyi raporlar. Sadece "takılı thread yok"tan "var"a
   geçişte sayılır; takılı küme kilitlenme sürerken değişse de aynı olaydır.
   table_mutex tutulurken çağrılır. */
static void handle_stuck(uint64_t stuck, char *msg, size_t size) {
    int pos = 0;
    int first = 1;

    msg[0] = '\0';
    if (stuck == 0) {
        stuck_active = 0;
        return;
    }
    if (stuck_active) {
        return;
    }
    stuck_active = 1;
    buffer_deadlock_count++;
    append(msg, size, &pos, "!!! TAMPON KILITLENMESI: hicbir thread uyandiramiyor (");
    for (int i = 0; i < config->thread_count; i++) {
        if (stuck & ((uint64_t)1 << i)) {
            append(msg, size, &pos, "%s%s: %c %s", first ? "" : " | ", thread_name(i),
                   buffer_name(states[i].bid), states[i].kind == WAIT_SLOT ? "dolu" : "bos");
            first = 0;
        }
    }
    append(msg, size, &pos, ")");
}

/* Eşik süreden uzun bekleyen thread'leri her bekleme için bir kez raporlar. */
static void check_blocked(long long now) {
    char line[128];

    for (int i = 0; i < config->thread_count; i++) {
        thread_state_t *s = &states[i];
        long long waited = now - s->since;

        if (s->kind == WAIT_NONE || waited < BLOCKED_MS || s->blocked_reported) {
            continue;
        }
        s->blocked_reported = 1;
        if (s->kind == WAIT_LOCK) {
            snprintf(line, sizeof line, "BLOKE: %s, %c kilidini %lld ms'dir bekliyor",
                     thread_name(i), buffer_name(s->bid), waited);
        } else {
            snprintf(line, sizeof line, "BLOKE: %s, %c %s oldugu icin %lld ms'dir bekliyor",
                     thread_name(i), buffer_name(s->bid), s->kind == WAIT_SLOT ? "dolu" : "bos",
                     waited);
        }
        /* log_event kendi kilidini alır; table_mutex -> log sırası her yerde aynıdır */
        log_event("%s", line);
    }
}

/* İzleme thread'i: 100 ms'de bir kaynak tablosunu tarar. */
static void *monitor_run(void *arg) {
    int edge[MAX_THREADS][MAX_THREADS];
    int cycle[MAX_THREADS];
    char msg[2048];
    int running = 1;

    (void)arg;
    while (running) {
        sleep_ms(MONITOR_STEP_MS);

        pthread_mutex_lock(&table_mutex);
        long long now = now_ms();
        int len;

        running = monitor_running;
        msg[0] = '\0';
        /* süre bitince thread'ler zaten kapanıyor; bu sırada görülen bekleme tespit sayılmaz */
        if (stop_requested()) {
            pthread_mutex_unlock(&table_mutex);
            continue;
        }
        check_blocked(now);
        build_wait_for_graph(edge);
        len = find_cycle(edge, cycle);
        if (len > 0) {
            handle_cycle(cycle, len, msg, sizeof msg);
        } else {
            handle_stuck(find_stuck_threads(now), msg, sizeof msg);
        }
        pthread_mutex_unlock(&table_mutex);

        if (msg[0] != '\0') {
            log_event("%s", msg);
        }
    }
    return NULL;
}

int monitor_start(void) {
    pthread_mutex_lock(&table_mutex);
    monitor_running = 1;
    pthread_mutex_unlock(&table_mutex);
    if (pthread_create(&monitor_thread, NULL, monitor_run, NULL) != 0) {
        monitor_running = 0;
        return -1;
    }
    return 0;
}

void monitor_stop(void) {
    pthread_mutex_lock(&table_mutex);
    monitor_running = 0;
    pthread_mutex_unlock(&table_mutex);
    pthread_join(monitor_thread, NULL);
}

void deadlock_print_contention(FILE *out) {
    pthread_mutex_lock(&table_mutex);
    for (int b = 0; b < config->buffer_count; b++) {
        fprintf(out, "CEKISME %c: kilit %lld kez beklendi, ayni anda en fazla %d thread bekledi\n",
                buffer_name(b), lock_stats[b].waits, lock_stats[b].max_waiters);
    }
    fprintf(out, "Tampon kilitlenmesi: %d\n", buffer_deadlock_count);
    pthread_mutex_unlock(&table_mutex);
}

void deadlock_stats(int *deadlocks, int *rollbacks) {
    pthread_mutex_lock(&table_mutex);
    if (deadlocks != NULL) {
        *deadlocks = deadlock_count;
    }
    if (rollbacks != NULL) {
        *rollbacks = rollback_count;
    }
    pthread_mutex_unlock(&table_mutex);
}
