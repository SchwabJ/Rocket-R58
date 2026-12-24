#include "n_wache.h"

void n_wache_neu(n_wache_t *w, uint32_t ms)
{
    for (int i = 0; i < NWA_ANZAHL; i++) {
        w->zuletzt[i] = ms;
        w->aktiv[i] = false;
    }
}

void n_wache_puls(n_wache_t *w, int teil, uint32_t ms)
{
    w->zuletzt[teil] = ms;
    w->aktiv[teil] = true;
}

int n_wache_haengt(const n_wache_t *w, uint32_t ms)
{
    static const uint32_t frist[NWA_ANZAHL] = {NWA_LEITUNG_MS, NWA_MATTER_MS};
    for (int i = 0; i < NWA_ANZAHL; i++) {
        const int32_t alter = (int32_t)(ms - w->zuletzt[i]);   // negativ: das Zeichen kam gerade eben
        if (w->aktiv[i] && alter > (int32_t)frist[i]) return i;
    }
    return NWA_KEINER;
}
