#include "n_waage_zwei.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FRISCH_MS 1500
#define FENSTER_MS 1000               // so lange muss sie stillstehen
#define SPANNE_MS 700                 // … und so viel davon muss mit Werten belegt sein
#define RUHIG_CG 20

void nwz_wiegen(nwz_t *z, int64_t ms) { z->bis = ms + NWZ_WIEGEN_MS; }

bool nwz_gebraucht(const nwz_t *z, int64_t ms, const nwk_maschine_t *m)
{
    return z->bis && ms < z->bis && m->bekannt && !m->standby && !m->hebel && !m->bezug && !m->misst;
}

void nwz_leeren(nwz_t *z)
{
    z->n = z->i = 0;
    z->aus = false;
}

void nwz_meldung(nwz_t *z, const nww_meldung_t *q)
{
    if (q->art == NWW_AN) return;
    if (q->art == NWW_TARA || !q->probe.ok) {
        nwz_leeren(z);
        z->aus = q->art == NWW_GEWICHT && q->probe.grund == NWG_G_AUS;
        return;
    }
    z->aus = false;
    z->wert[z->i].ms = q->ms;
    z->wert[z->i].cg = q->probe.cg;
    z->i = (uint8_t)((z->i + 1) % NWZ_WERTE);
    if (z->n < NWZ_WERTE) z->n++;
}

// k = 0: der neueste
static int fach(const nwz_t *z, int k) { return (z->i + 2 * NWZ_WERTE - 1 - k) % NWZ_WERTE; }

bool nwz_brutto(const nwz_t *z, int64_t ms, int32_t *cg)
{
    if (!z->n || ms - z->wert[fach(z, 0)].ms > FRISCH_MS) return false;
    *cg = z->wert[fach(z, 0)].cg;
    return true;
}

bool nwz_ruhig(const nwz_t *z, int64_t ms)
{
    int32_t cg;
    if (!nwz_brutto(z, ms, &cg)) return false;
    const int64_t neu = z->wert[fach(z, 0)].ms;
    int32_t lo = cg, hi = cg;
    int64_t alt = neu;
    for (int k = 1; k < z->n && neu - z->wert[fach(z, k)].ms <= FENSTER_MS; k++) {
        const int32_t w = z->wert[fach(z, k)].cg;
        if (w < lo) lo = w;
        if (w > hi) hi = w;
        alt = z->wert[fach(z, k)].ms;
    }
    return neu - alt >= SPANNE_MS && hi - lo <= RUHIG_CG;
}

#define ANDERS_CG 15                  // weniger ist Zappeln der letzten Stelle

bool nwz_hoert_zu(const nwz_t *z, const nwk_maschine_t *m)
{
    return z->leer_cg > 0 && m->ratio && m->bekannt && !m->standby && !m->hebel && !m->bezug && !m->misst;
}

bool nwz_von_selbst(nwz_auto_t *a, const nwz_stand_t *s, bool passt)
{
    if (!s->wert || !s->ruhig || s->leer_cg <= 0) return false;
    if (s->brutto_cg <= s->leer_cg / 2) return nwz_auto_neu(a), false;     // abgehoben
    if (!passt || abs(s->netto_cg - a->cg) <= ANDERS_CG) return false;
    a->cg = s->netto_cg;
    return true;
}

uint32_t nwz_pause_ms(uint32_t vergebens) { return vergebens < 4 ? 1000 : 3000; }

bool nwz_name_fragen(bool adresse, uint32_t vergebens) { return !adresse || (vergebens && vergebens % 10 == 0); }

void nwz_auto_neu(nwz_auto_t *a) { a->cg = 0; }

nwz_lage_t nwz_lage(bool eingerichtet, const char *zustand, bool aus)
{
    if (!eingerichtet) return NWZ_S_KEINE;
    if (!strcmp(zustand, "ruht")) return NWZ_S_RUHT;
    if (!strcmp(zustand, "verbindet")) return NWZ_S_VERBINDET;
    if (!strcmp(zustand, "verbunden")) return aus ? NWZ_S_AUS : NWZ_S_DA;
    return NWZ_S_WEG;
}

nwz_grund_t nwz_leer_wiegen(const nwz_t *z, int64_t ms, int32_t *cg)
{
    int32_t w;
    if (!nwz_ruhig(z, ms) || !nwz_brutto(z, ms, &w)) return NWZ_UNRUHIG;
    if (w < NWZ_LEER_MIN_CG || w > NWZ_LEER_MAX_CG) return NWZ_NICHTS_DRAUF;
    *cg = w;
    return NWZ_OK;
}

bool nwz_leer_von_hand(double g, int32_t *cg)
{
    if (!(g * 100 >= NWZ_LEER_MIN_CG && g * 100 <= NWZ_LEER_MAX_CG)) return false;
    *cg = (int32_t)lround(g * 100);
    return true;
}

// Liegt viel weniger darauf als der leere Siebträger wiegt, ist sie mit ihm tariert oder der Kaffee liegt in einem Becher
int32_t nwz_netto(const nwz_t *z, int32_t brutto_cg)
{
    return z->leer_cg > 0 && brutto_cg > z->leer_cg / 2 ? brutto_cg - z->leer_cg : brutto_cg;
}
