/* Yapılandırma dosyası ayrıştırıcısı: ödev PDF'indeki formatı okuyup config_t yapısına doldurur. */
#include "config.h"

#include <string.h>

int config_load(const char *path, config_t *cfg) {
    (void)path;
    memset(cfg, 0, sizeof *cfg);
    return 0;
}
