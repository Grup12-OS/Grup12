/* Programın giriş noktası: yapılandırmayı okur ve programın yaşam döngüsünü yönetir. */
#include <stdio.h>

#include "config.h"
#include "logger.h"

/* Kullanım: ./uretici_tuketici <config_dosyasi>. Hata olursa 1 ile çıkar. */
int main(int argc, char *argv[]) {
    config_t cfg;

    if (argc != 2) {
        fprintf(stderr, "Kullanim: %s <config_dosyasi>\n", argv[0]);
        return 1;
    }
    if (logger_init(NULL, 0) != 0) {
        return 1;
    }
    /* hata mesajını satır numarasıyla config_load yazar */
    if (config_load(argv[1], &cfg) != 0) {
        logger_close();
        return 1;
    }

    logger_close();
    return 0;
}
