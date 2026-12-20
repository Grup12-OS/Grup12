/* Yapılandırma dosyası ayrıştırıcısı: ödev PDF'indeki formatı okuyup config_t yapısına doldurur.
 *
 * Desteklenen satırlar (boşluklar ve "//" sonrası yorumlar yok sayılır):
 *   A[22]    A tamponu, 22 gözlü
 *   t:20     program 20 saniye çalışır
 *   P1>A     üretici P1, A tamponuna üretir
 *   A>C1     tüketici C1, A tamponundan tüketir
 *   B>C3>A   ara tüketici C3, B'den alır ve A'ya koyar
 *   P1:2     P1'in periyodu 2 ms
 *
 * Satırların sırası serbesttir: tampon adları ve periyotlar dosya bittikten sonra
 * thread'lerle eşleştirilir. Bu yüzden bir periyot, thread'inden önce de yazılabilir.
 */
#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_LEN   512
#define MAX_VALUE  1000000  /* tampon boyutu, süre ve periyot için üst sınır */
#define MAX_ERRORS 20       /* bundan sonraki hatalar ekrana basılmaz, sadece sayılır */

/* Bir thread'in dosyadaki ham bilgisi. Tampon adları dosya bitince numaraya çevrilir. */
typedef struct {
    int  line;      /* thread'in tanımlandığı satır */
    char in_name;   /* tüketilen tamponun adı, yoksa 0 */
    char out_name;  /* üretilen tamponun adı, yoksa 0 */
    int  has_period;
} thread_src_t;

/* Thread'inden bağımsız okunan "ID:n" satırı. */
typedef struct {
    char name[NAME_LEN];
    int  value;
    int  line;
} period_src_t;

/* Ayrıştırma sırasında tutulan durum. */
typedef struct {
    const char   *path;
    config_t     *cfg;
    thread_src_t  threads[MAX_THREADS];
    int           buffer_lines[MAX_BUFFERS];
    period_src_t  periods[MAX_THREADS];
    int           period_count;
    int           t_line;       /* t:n satırı, 0 = henüz görülmedi */
    int           error_count;
    int           limit_reported;  /* sınır aşımı mesajı basıldı mı: tampon, thread, periyot */
} parser_t;

/* Hata mesajını "Hata: dosya:satir: mesaj" biçiminde stderr'e yazar ve hatayı sayar.
   line 0 ise satır numarası basılmaz (dosyanın tamamıyla ilgili hatalar). */
static void parse_error(parser_t *p, int line, const char *fmt, ...) {
    va_list args;

    p->error_count++;
    if (p->error_count > MAX_ERRORS) {
        return;
    }
    if (line > 0) {
        fprintf(stderr, "Hata: %s:%d: ", p->path, line);
    } else {
        fprintf(stderr, "Hata: %s: ", p->path);
    }
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

enum { LIMIT_BUFFERS = 1, LIMIT_THREADS = 2, LIMIT_PERIODS = 4 };

/* Sınır aşımını sadece ilk seferde bildirir. Sonraki satırlar sessizce atlanır,
   yoksa 100 thread'lik bir dosya 36 aynı mesaj basar. */
static void report_limit(parser_t *p, int line, int which, const char *fmt, int limit) {
    if (p->limit_reported & which) {
        return;
    }
    p->limit_reported |= which;
    parse_error(p, line, fmt, limit);
}

/* "//" ile başlayan yorumu ve satırdaki tüm boşlukları atar. "P1 > A" ile "P1>A" aynı okunur.
   Windows'ta kaydedilmiş dosyalardaki '\r' de boşluk sayıldığı için burada gider. */
static void strip_line(char *s) {
    char *comment = strstr(s, "//");
    char *dst = s;

    if (comment != NULL) {
        *comment = '\0';
    }
    for (char *src = s; *src != '\0'; src++) {
        if (!isspace((unsigned char)*src)) {
            *dst++ = *src;
        }
    }
    *dst = '\0';
}

/* s[0..len) tek bir büyük harf mi? Tampon adları tek harftir: A, B, ... */
static int is_buffer_name(const char *s, size_t len) {
    return len == 1 && isupper((unsigned char)s[0]);
}

/* s[0..len) geçerli bir thread kimliği mi? Harfle başlar, en az 2 karakterdir: P1, C12.
   Tek harf olamaz, yoksa tampon adıyla karışır. */
static int is_thread_id(const char *s, size_t len) {
    if (len < 2 || len >= NAME_LEN || !isalpha((unsigned char)s[0])) {
        return 0;
    }
    for (size_t i = 1; i < len; i++) {
        if (!isalnum((unsigned char)s[i])) {
            return 0;
        }
    }
    return 1;
}

/* s[0..len) sadece rakamlardan oluşuyorsa ve 1..MAX_VALUE aralığındaysa *out'a yazar.
   Başarılıysa 0, değilse -1 döndürür. */
static int parse_number(const char *s, size_t len, int *out) {
    long value = 0;

    if (len == 0) {
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        if (!isdigit((unsigned char)s[i])) {
            return -1;
        }
        value = value * 10 + (s[i] - '0');
        /* sınır aşılınca hemen durulur, böylece çok uzun sayılar long'u taşırmaz */
        if (value > MAX_VALUE) {
            return -1;
        }
    }
    if (value < 1 || value > MAX_VALUE) {
        return -1;
    }
    *out = (int)value;
    return 0;
}

/* Adı verilen tamponun numarasını (bid) döndürür, tanımlı değilse -1. */
static int find_buffer(const config_t *cfg, char name) {
    for (int i = 0; i < cfg->buffer_count; i++) {
        if (cfg->buffers[i].name == name) {
            return i;
        }
    }
    return -1;
}

/* Adı verilen thread'in numarasını (tid) döndürür, tanımlı değilse -1. */
static int find_thread(const config_t *cfg, const char *name) {
    for (int i = 0; i < cfg->thread_count; i++) {
        if (strcmp(cfg->threads[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* "X[n]" satırı: yeni tampon tanımı. */
static void add_buffer(parser_t *p, int line, char name, const char *num, size_t num_len) {
    config_t *cfg = p->cfg;
    int capacity;
    int existing = find_buffer(cfg, name);

    if (parse_number(num, num_len, &capacity) != 0) {
        parse_error(p, line, "%c tamponunun boyutu 1 ile %d arasinda bir tamsayi olmali",
                    name, MAX_VALUE);
        return;
    }
    if (existing >= 0) {
        parse_error(p, line, "%c tamponu iki kez tanimlanmis (ilk tanim: satir %d)",
                    name, p->buffer_lines[existing]);
        return;
    }
    if (cfg->buffer_count == MAX_BUFFERS) {
        report_limit(p, line, LIMIT_BUFFERS, "en fazla %d tampon tanimlanabilir", MAX_BUFFERS);
        return;
    }
    p->buffer_lines[cfg->buffer_count] = line;
    cfg->buffers[cfg->buffer_count].name = name;
    cfg->buffers[cfg->buffer_count].capacity = capacity;
    cfg->buffer_count++;
}

/* "t:n" satırı: çalışma süresi (saniye). */
static void set_run_time(parser_t *p, int line, const char *num, size_t num_len) {
    int seconds;

    if (parse_number(num, num_len, &seconds) != 0) {
        parse_error(p, line, "t degeri 1 ile %d arasinda bir tamsayi (saniye) olmali", MAX_VALUE);
        return;
    }
    if (p->t_line > 0) {
        parse_error(p, line, "t iki kez tanimlanmis (ilk tanim: satir %d)", p->t_line);
        return;
    }
    p->t_line = line;
    p->cfg->run_seconds = seconds;
}

/* "P1>A", "A>C1" ve "B>C3>A" satırları: yeni thread. in_name/out_name yoksa 0'dır. */
static void add_thread(parser_t *p, int line, const char *id, size_t id_len,
                       thread_kind_t kind, char in_name, char out_name) {
    config_t *cfg = p->cfg;
    char name[NAME_LEN];
    int existing;

    memcpy(name, id, id_len);
    name[id_len] = '\0';
    existing = find_thread(cfg, name);
    if (existing >= 0) {
        parse_error(p, line, "%s iki kez tanimlanmis (ilk tanim: satir %d)",
                    name, p->threads[existing].line);
        return;
    }
    if (cfg->thread_count == MAX_THREADS) {
        report_limit(p, line, LIMIT_THREADS, "en fazla %d thread tanimlanabilir", MAX_THREADS);
        return;
    }
    /* aynı tampondan alıp aynı tampona koyan thread kendi kilidini iki kez ister ve takılır */
    if (in_name != 0 && in_name == out_name) {
        parse_error(p, line, "%s ayni tampondan (%c) alip ayni tampona koyamaz", name, in_name);
        return;
    }

    thread_cfg_t *t = &cfg->threads[cfg->thread_count];
    strcpy(t->name, name);
    t->kind = kind;
    t->in_buf = -1;     /* dosya bitince tampon adından numaraya çevrilir */
    t->out_buf = -1;
    t->period_ms = 0;

    p->threads[cfg->thread_count].line = line;
    p->threads[cfg->thread_count].in_name = in_name;
    p->threads[cfg->thread_count].out_name = out_name;
    p->threads[cfg->thread_count].has_period = 0;
    cfg->thread_count++;
}

/* "ID:n" satırı: periyot. Thread daha sonra tanımlanabileceği için şimdilik saklanır. */
static void add_period(parser_t *p, int line, const char *id, size_t id_len,
                       const char *num, size_t num_len, const char *raw) {
    period_src_t *period;

    if (!is_thread_id(id, id_len)) {
        if (id_len == 1 && id[0] == 'T') {
            parse_error(p, line,
                        "taninmayan satir: \"%s\" (calisma suresi kucuk t ile yazilir: t:20)", raw);
        } else {
            parse_error(p, line, "taninmayan satir: \"%s\" (beklenen: P1:2 gibi periyot)", raw);
        }
        return;
    }
    if (p->period_count == MAX_THREADS) {
        report_limit(p, line, LIMIT_PERIODS, "en fazla %d periyot satiri olabilir", MAX_THREADS);
        return;
    }
    period = &p->periods[p->period_count];
    memcpy(period->name, id, id_len);
    period->name[id_len] = '\0';
    if (parse_number(num, num_len, &period->value) != 0) {
        parse_error(p, line, "%s periyodu 1 ile %d arasinda bir tamsayi (ms) olmali",
                    period->name, MAX_VALUE);
        return;
    }
    for (int i = 0; i < p->period_count; i++) {
        if (strcmp(p->periods[i].name, period->name) == 0) {
            parse_error(p, line, "%s periyodu iki kez verilmis (ilk: satir %d)",
                        period->name, p->periods[i].line);
            return;
        }
    }
    period->line = line;
    p->period_count++;
}

/* "a>b" ya da "a>b>c" satırını parçalarına ayırıp türünü belirler. */
static void parse_link(parser_t *p, int line, const char *s, const char *raw) {
    const char *gt1 = strchr(s, '>');
    const char *gt2 = strchr(gt1 + 1, '>');
    const char *a = s;
    size_t a_len = (size_t)(gt1 - s);
    const char *b = gt1 + 1;
    size_t b_len = (gt2 != NULL) ? (size_t)(gt2 - b) : strlen(b);

    if (gt2 == NULL) {
        if (is_thread_id(a, a_len) && is_buffer_name(b, b_len)) {
            add_thread(p, line, a, a_len, THREAD_PRODUCER, 0, b[0]);       /* P1>A */
            return;
        }
        if (is_buffer_name(a, a_len) && is_thread_id(b, b_len)) {
            add_thread(p, line, b, b_len, THREAD_CONSUMER, a[0], 0);       /* A>C1 */
            return;
        }
    } else {
        const char *c = gt2 + 1;
        size_t c_len = strlen(c);

        if (is_buffer_name(a, a_len) && is_thread_id(b, b_len) && is_buffer_name(c, c_len)) {
            add_thread(p, line, b, b_len, THREAD_CONSUMER, a[0], c[0]);    /* B>C3>A */
            return;
        }
    }
    parse_error(p, line, "taninmayan satir: \"%s\" (beklenen: P1>A, A>C1 ya da B>C3>A)", raw);
}

/* Yorumu ve boşlukları atılmış tek bir satırı türüne göre işler. raw hata mesajı içindir. */
static void parse_line(parser_t *p, int line, const char *s, const char *raw) {
    size_t len = strlen(s);
    const char *colon = strchr(s, ':');

    if (len >= 4 && s[1] == '[' && s[len - 1] == ']' && is_buffer_name(s, 1)) {
        add_buffer(p, line, s[0], s + 2, len - 3);                              /* A[22] */
    } else if (s[0] == 't' && s[1] == ':') {
        set_run_time(p, line, s + 2, len - 2);                                  /* t:20 */
    } else if (colon != NULL && strchr(s, '>') == NULL) {
        add_period(p, line, s, (size_t)(colon - s), colon + 1, strlen(colon + 1), raw);  /* P1:2 */
    } else if (strchr(s, '>') != NULL && strchr(s, ':') == NULL && strchr(s, '[') == NULL) {
        parse_link(p, line, s, raw);
    } else {
        parse_error(p, line, "taninmayan satir: \"%s\"", raw);
    }
}

/* Ham satırın başındaki ve sonundaki boşlukları atar (sadece hata mesajında göstermek için). */
static void trim_for_message(char *dst, size_t size, const char *src) {
    const char *comment = strstr(src, "//");
    size_t len = (comment != NULL) ? (size_t)(comment - src) : strlen(src);

    while (len > 0 && isspace((unsigned char)*src)) {
        src++;
        len--;
    }
    while (len > 0 && isspace((unsigned char)src[len - 1])) {
        len--;
    }
    if (len >= size) {
        len = size - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

enum { LINE_OK, LINE_EOF, LINE_TOO_LONG, LINE_HAS_NUL };

/* Dosyadan bir satır okur ve satır sonunu atar. Satır sonu olarak "\n", "\r\n" ve tek "\r"
   kabul edilir. Sığmayan satırın kalanı okunup atılır, böylece satır numaraları kaymaz.
   fgets kullanılmaz, çünkü satırdaki NUL baytından sonrasını sessizce yok sayar. */
static int read_line(FILE *f, char *buf, size_t size) {
    size_t len = 0;
    int status = LINE_OK;
    int ch;

    while ((ch = fgetc(f)) != EOF && ch != '\n') {
        if (ch == '\r') {
            int next = fgetc(f);

            if (next != '\n' && next != EOF) {
                ungetc(next, f);
            }
            break;
        }
        if (ch == '\0') {
            status = LINE_HAS_NUL;
        } else if (len + 1 < size) {
            buf[len++] = (char)ch;
        } else if (status == LINE_OK) {
            status = LINE_TOO_LONG;
        }
    }
    buf[len] = '\0';
    if (ch == EOF && len == 0 && status == LINE_OK) {
        return LINE_EOF;   /* son satır boşsa ya da dosya bittiyse */
    }
    return status;
}

/* Dosya bitince yapılan kontroller: tampon adlarını numaraya çevirir, periyotları eşleştirir,
   eksik t, eksik periyot ve 3'ten az thread hatalarını bulur. */
static void resolve(parser_t *p) {
    config_t *cfg = p->cfg;

    if (p->t_line == 0) {
        parse_error(p, 0, "calisma suresi tanimlanmamis (ornek: t:20)");
    }

    for (int i = 0; i < cfg->thread_count; i++) {
        thread_src_t *src = &p->threads[i];
        thread_cfg_t *t = &cfg->threads[i];

        if (src->in_name != 0) {
            t->in_buf = find_buffer(cfg, src->in_name);
            if (t->in_buf < 0) {
                parse_error(p, src->line, "%s tanimsiz tampondan (%c) tuketiyor",
                            t->name, src->in_name);
            }
        }
        if (src->out_name != 0) {
            t->out_buf = find_buffer(cfg, src->out_name);
            if (t->out_buf < 0) {
                parse_error(p, src->line, "%s tanimsiz tampona (%c) uretiyor",
                            t->name, src->out_name);
            }
        }
    }

    for (int i = 0; i < p->period_count; i++) {
        int tid = find_thread(cfg, p->periods[i].name);

        if (tid < 0) {
            parse_error(p, p->periods[i].line, "periyodu verilen %s tanimli degil",
                        p->periods[i].name);
            continue;
        }
        cfg->threads[tid].period_ms = p->periods[i].value;
        p->threads[tid].has_period = 1;
    }

    for (int i = 0; i < cfg->thread_count; i++) {
        if (!p->threads[i].has_period) {
            parse_error(p, p->threads[i].line, "%s icin periyot verilmemis (ornek: %s:10)",
                        cfg->threads[i].name, cfg->threads[i].name);
        }
    }

    if (cfg->thread_count < 3) {
        parse_error(p, 0, "en az 3 thread gerekli, dosyada %d tane var", cfg->thread_count);
    }
}

int config_load(const char *path, config_t *cfg) {
    parser_t p;
    char buf[LINE_LEN];
    char raw[LINE_LEN];
    int line = 0;
    FILE *f;

    memset(cfg, 0, sizeof *cfg);
    memset(&p, 0, sizeof p);
    p.path = path;
    p.cfg = cfg;

    f = fopen(path, "r");
    if (f == NULL) {
        fprintf(stderr, "Hata: config dosyasi acilamadi: %s (%s)\n", path, strerror(errno));
        return -1;
    }

    for (;;) {
        int status = read_line(f, buf, sizeof buf);
        char *s = buf;

        if (status == LINE_EOF) {
            break;
        }
        line++;
        if (status == LINE_TOO_LONG) {
            parse_error(&p, line, "satir cok uzun (en fazla %d karakter)", LINE_LEN - 1);
            continue;
        }
        if (status == LINE_HAS_NUL) {
            parse_error(&p, line, "satirda gecersiz karakter (NUL) var, dosya metin dosyasi degil");
            continue;
        }
        /* Windows'ta "UTF-8 BOM" ile kaydedilmiş dosyalarda ilk 3 bayt atlanır */
        if (line == 1 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB
            && (unsigned char)s[2] == 0xBF) {
            s += 3;
        }
        trim_for_message(raw, sizeof raw, s);
        strip_line(s);
        if (s[0] != '\0') {
            parse_line(&p, line, s, raw);
        }
    }
    if (ferror(f)) {
        parse_error(&p, 0, "dosya okunurken hata olustu");
    }
    fclose(f);

    resolve(&p);

    if (p.error_count > MAX_ERRORS) {
        fprintf(stderr, "Hata: %s: toplam %d hata var, ilk %d tanesi gosterildi\n",
                path, p.error_count, MAX_ERRORS);
    }
    return (p.error_count > 0) ? -1 : 0;
}
