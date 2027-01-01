#include "n_waage_zwei.h"

#include <stdlib.h>
#include <math.h>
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

void nwz_an(nwz_t *z)
{
    z->an = true;
    z->aus_ms = 0;
}

void nwz_schluss(nwz_t *z) { z->bis = 0; }

bool nwz_ausschalten(nwz_t *z, int64_t ms, nww_t *w)
{
    if (!z->an || !w->offen) return false;
    if (!z->aus_ms) {
        z->aus_ms = ms;
        w->wunsch = NWW_W_AUS;
        return true;
    }
    if ((w->wunsch == NWW_W_AUS || w->aus_n) && ms - z->aus_ms < NWZ_AUS_MS) return true;
    z->an = false;
    z->aus_ms = 0;
    return false;
}

uint32_t nwz_pause_ms(uint32_t vergebens) { return vergebens < 4 ? 1000 : 3000; }

bool nwz_name_fragen(bool adresse, uint32_t vergebens) { return !adresse || (vergebens && vergebens % 10 == 0); }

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

// ------------------------------------------------------------------ Akku
// Kein cJSON: seine vielen kleinen Stücke lägen im knappen internen Speicher
int nwz_akku_lesen(const char *antwort, int8_t *balken, bool *laedt)
{
    *balken = -1, *laedt = false;
    if (strncmp(antwort, "HTTP/1.1 200", 12)) return -1;
    const char *k = strstr(antwort, "\r\n\r\n");
    if (!k || k[4] != '{') return -1;
    const char *a = strstr(k, "\"akku\":{");   // in einem Text stünde es mit \" und zählt nicht
    if (!a) return strstr(k, "\"netze\"") || antwort[strlen(antwort) - 1] == '}' ? 0 : -1;
    const char *ende = strchr(a, '}'), *b = strstr(a, "\"balken\":"), *l = strstr(a, "\"laedt\":");
    if (!ende || !b || !l || b > ende || l > ende) return -1;
    const long n = strtol(b + 9, NULL, 10);
    *balken = n >= 0 && n <= 3 ? (int8_t)n : -1;
    *laedt = !strncmp(l + 8, "true", 4);
    return 1;
}

static bool fast_leer(const nwz_akku_t *a, int i) { return a->w[i].balken >= 0 && a->w[i].balken <= 1 && !a->w[i].laedt; }

void nwz_akku_merken(nwz_akku_t *a, int64_t ms, int balken, bool laedt)
{
    a->w[1] = a->w[0];
    a->w[0].balken = (int8_t)balken, a->w[0].laedt = laedt;
    if (a->n < 2) a->n++;
    a->ms = ms;
}

void nwz_akku_gefragt(nwz_akku_t *a, int64_t ms) { a->gefragt = true, a->gefragt_ms = ms; }

bool nwz_akku_faellig(const nwz_akku_t *a, int64_t ms)
{
    if (!a->gefragt) return true;
    const bool offen = a->n && a->w[0].balken >= 0 && a->w[0].balken <= 1 && !nwz_akku_warnung(a);
    return ms - a->gefragt_ms >= (offen ? NWZ_AKKU_NOCHMAL_MS : NWZ_AKKU_ABSTAND_MS);
}

bool nwz_akku_warnung(const nwz_akku_t *a) { return a->n == 2 && fast_leer(a, 0) && fast_leer(a, 1); }
