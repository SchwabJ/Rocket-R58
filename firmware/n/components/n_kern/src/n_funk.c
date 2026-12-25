#include "n_funk.h"

#include <string.h>

#define WERTE_MIN 20                 // darunter sagen 95 % nichts

bool nfk_dauernd(const nfk_lage_t *l) { return l->bereit && !l->bt_an && !l->ruhe; }

nfk_tat_t nfk_tat(const nfk_lage_t *l)
{
    if (!l->bereit || l->fremd) return NFK_NICHTS;
    if (l->bt_an) return l->bt_soll_aus && !l->koppelt ? NFK_BT_AUS : NFK_NICHTS;
    return l->selbst_aus && !l->bt_soll_aus && !l->gekoppelt ? NFK_NEUSTART : NFK_NICHTS;
}

void nfk_verzug_neu(nfk_verzug_t *v) { memset(v, 0, sizeof *v); }

void nfk_verzug_wert(nfk_verzug_t *v, int64_t jetzt, uint32_t start, uint32_t waage_ms)
{
    if (v->n && start != v->start) nfk_verzug_neu(v);
    v->waage_ms = v->n ? v->waage_ms + (int32_t)(waage_ms - v->waage_vor) : (int64_t)waage_ms;
    v->waage_vor = waage_ms;
    const int64_t d = jetzt - v->waage_ms;
    if (!v->n) {
        v->start = start;
        v->erster = v->kleinster = v->groesster = d;
    } else if (jetzt - v->zuletzt > v->pause_ms) {
        v->pause_ms = (int32_t)(jetzt - v->zuletzt);
    }
    v->zuletzt = jetzt;
    v->n++;
    if (d < v->kleinster) v->kleinster = d;
    if (d > v->groesster) v->groesster = d;
    int64_t f = (d - v->erster + 1000) / NFK_FACH_MS;
    if (f < 0) f = 0;
    if (f >= NFK_FAECHER) f = NFK_FAECHER - 1;
    if (v->fach[f] < UINT16_MAX) v->fach[f]++;
}

bool nfk_verzug(const nfk_verzug_t *v, int *p95_ms, int *hoechstens_ms)
{
    if (v->n < WERTE_MIN) return false;
    const int64_t h = v->groesster - v->kleinster;
    uint32_t bis = 0;
    int f = 0;
    while (f < NFK_FAECHER - 1 && (bis += v->fach[f]) * 100u < v->n * 95u) f++;
    int64_t p = v->erster - 1000 + (int64_t)(f + 1) * NFK_FACH_MS - v->kleinster;   // obere Kante des Fachs
    if (p > h) p = h;
    if (p < 0) p = 0;
    *p95_ms = (int)p;
    *hoechstens_ms = (int)h;
    return true;
}
