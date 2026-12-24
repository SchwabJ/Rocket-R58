// Verlauf wie werkzeuge/simulator/verlauf.py: 1 s für 1 h und 1 min für 48 h (docs/schnittstellen.md §3).
// Gespeichert werden die dekodierten Werte der Typen float, int und bool (bool als 1/0, je Minute der
// Anteil 0…1). Unterschiede, damit es in den Speicher passt:
//  - float (4 Byte) statt double. Ausgegeben wird die kürzeste Darstellung des float, also „93.4“
//    statt „93.40000152587891“. Die Minutenwerte sind ohnehin auf 3 Stellen gerundet.
//  - Die Puffer einer Reihe entstehen erst mit ihrem ersten Wert. Reihen, die nie einen Wert haben
//    (Status offen, geplant), belegen keinen Speicher und liefern wie im Simulator nur null.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_intern.h"

static int64_t pmod(int64_t a, int64_t m)
{
    int64_t r = a % m;
    return r < 0 ? r + m : r;
}

static int64_t abrunden(int64_t a, int64_t b)  // Python a // b für b > 0
{
    int64_t q = a / b;
    return (a % b != 0 && a < 0) ? q - 1 : q;
}

#if NVL_NUR_ANZEIGE
// Der kleine Bau (ESP32-C3): nur die Reihen, die die Weboberfläche zeichnet (seiten/verlauf.js, live.js,
// energie.js). Jede Reihe kostet (NVL_SEK + NVL_MIN) × 4 Byte, alle 33 verwertbaren zusammen über 60 KB.
// Andere Reihen liefert die Abfrage als leer (reihe() == NULL). N auf dem S3 führt alle.
static bool angezeigt(const char *id)
{
    static const char *const IDS[] = {"kessel.kaffee.ist", "kessel.dampf.ist", "kessel.kaffee.soll", "kessel.dampf.soll",
                                      "kessel.kaffee.heizt", "kessel.dampf.heizt", "netz.leistung_w",
                                      "kessel.kaffee.am_soll", "kessel.dampf.am_soll", NULL};
    for (int i = 0; IDS[i]; i++)
        if (strcmp(IDS[i], id) == 0) return true;
    return false;
}
#endif

void nvl_init(nvl_t *v, const n_vertrag_t *vt)
{
    memset(v, 0, sizeof *v);
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        rp_typ_t t = vt->werte[i].typ;
#if NVL_NUR_ANZEIGE
        if (!angezeigt(vt->werte[i].id)) continue;
#endif
        if (t == RP_T_FLOAT || t == RP_T_INT || t == RP_T_BOOL) v->r[v->n++].wert = i;
    }
    v->s_letzt = N_KEINE;
    v->m_akt = N_KEINE;
}

void nvl_frei(nvl_t *v)
{
    for (int i = 0; i < v->n; i++) {
        free(v->r[i].s);
        free(v->r[i].m);
        v->r[i].s = v->r[i].m = NULL;
        v->r[i].summe = v->r[i].gewicht = 0.0;
    }
}

void nvl_leeren(nvl_t *v)
{
    nvl_frei(v);
    v->s_letzt = N_KEINE;
    v->m_akt = N_KEINE;
}

static float *puffer(float **p, int n)
{
    if (!*p) {
        *p = (float *)malloc(sizeof(float) * (size_t)n);
        if (*p)
            for (int i = 0; i < n; i++) (*p)[i] = NAN;
    }
    return *p;
}

float *nvl_minutenpuffer(nvl_reihe_t *r) { return puffer(&r->m, NVL_MIN); }

static double zahl(const n_wert_t *w)
{
    if (w->art == NW_BOOL) return w->b ? 1.0 : 0.0;
    if (w->art == NW_ZAHL) return w->z;
    return NAN;
}

static void minute_abschliessen(nvl_t *v, int64_t neu)
{
    int64_t pos = pmod(v->m_akt, NVL_MIN);
    for (int i = 0; i < v->n; i++) {
        nvl_reihe_t *r = &v->r[i];
        double wert = r->gewicht > 0 ? n_runden(r->summe / r->gewicht, 3) : NAN;
        if ((r->m || !isnan(wert)) && puffer(&r->m, NVL_MIN)) r->m[pos] = (float)wert;
        r->summe = r->gewicht = 0.0;
    }
    int64_t bis = neu - v->m_akt < NVL_MIN ? neu - v->m_akt : NVL_MIN;
    for (int64_t k = 1; k < bis; k++) {
        int64_t p = pmod(v->m_akt + k, NVL_MIN);
        for (int i = 0; i < v->n; i++)
            if (v->r[i].m) v->r[i].m[p] = NAN;
    }
    v->m_akt = neu;
}

void nvl_eintragen(nvl_t *v, int64_t ms, const n_wert_t *werte, double gewicht)
{
    int64_t sek = abrunden(ms, 1000);
    if (v->s_letzt != N_KEINE && sek <= v->s_letzt) return;
    double z[RP_W_ANZAHL];
    for (int i = 0; i < v->n; i++) z[i] = zahl(&werte[v->r[i].wert]);
    // Sekundenpuffer: Lücken mit None, im Vorlauf (gewicht > 1) mit dem Wert füllen
    if (v->s_letzt != N_KEINE) {
        int64_t luecke = sek - v->s_letzt - 1 < NVL_SEK ? sek - v->s_letzt - 1 : NVL_SEK;
        for (int i = 0; i < v->n; i++) {
            nvl_reihe_t *r = &v->r[i];
            double f = gewicht > 1 ? z[i] : NAN;
            if (!r->s && isnan(f)) continue;
            if (!puffer(&r->s, NVL_SEK)) continue;
            for (int64_t k = 0; k < luecke; k++) r->s[pmod(v->s_letzt + 1 + k, NVL_SEK)] = (float)f;
        }
    }
    int64_t pos = pmod(sek, NVL_SEK);
    for (int i = 0; i < v->n; i++) {
        nvl_reihe_t *r = &v->r[i];
        if (!r->s && isnan(z[i])) continue;
        if (puffer(&r->s, NVL_SEK)) r->s[pos] = (float)z[i];
    }
    v->s_letzt = sek;
    // Minutenpuffer
    int64_t minute = abrunden(sek, 60);
    if (v->m_akt == N_KEINE) v->m_akt = minute;
    if (minute != v->m_akt) minute_abschliessen(v, minute);
    for (int i = 0; i < v->n; i++) {
        if (isnan(z[i])) continue;
        v->r[i].summe += z[i] * gewicht;
        v->r[i].gewicht += gewicht;
    }
}

static const nvl_reihe_t *reihe(const nvl_t *v, int wert)
{
    for (int i = 0; i < v->n; i++)
        if (v->r[i].wert == wert) return &v->r[i];
    return NULL;
}

// Kürzeste Darstellung eines float, die beim Zurücklesen denselben float ergibt. Gleiche Werte
// folgen oft aufeinander, darum merkt sich die Ausgabe den letzten Text.
typedef struct {
    float f;
    bool gueltig;
    char t[24];
} nvl_text_t;

static void zahl_aus(n_json_t *j, float f, nvl_text_t *c)
{
    if (isnan(f)) {
        nj_null(j);
        return;
    }
    if (!c->gueltig || f != c->f || signbit(f) != signbit(c->f)) {
        for (int p = 6; p <= 9; p++) {
            snprintf(c->t, sizeof c->t, "%.*g", p, (double)f);
            if (strtof(c->t, NULL) == f) break;
        }
        if (isinf(f)) n_kopieren(c->t, sizeof c->t, "null");
        c->f = f;
        c->gueltig = true;
    }
    nj_roh(j, c->t);
}

// Schreibt bereich, start_ms, schritt_ms und reihen in das offene Objekt j.
bool nvl_abfrage(nvl_t *v, const char *bereich, const int *ids, int n_ids, const n_vertrag_t *vt, n_json_t *j)
{
    bool sekunden = strcmp(bereich, "30min") == 0 || strcmp(bereich, "1h") == 0;
    if (!sekunden && strcmp(bereich, "48h") != 0) return false;
    nj_ks(j, "bereich", bereich);
    if (v->s_letzt == N_KEINE) {
        nj_kn(j, "start_ms");
        nj_ki(j, "schritt_ms", 1000);
        nj_key(j, "reihen");
        nj_obj(j);
        for (int x = 0; x < n_ids; x++) {
            nj_key(j, vt->werte[ids[x]].id);
            nj_arr(j);
            nj_arr_ende(j);
        }
        nj_obj_ende(j);
        return true;
    }
    nvl_text_t c = {0};
    int n_sek = strcmp(bereich, "30min") == 0 ? 1800 : 3600;
    // Der kleine Bau (ESP32-C3) hält nur NVL_SEK Sekunden (300): reicht das nicht für den Bereich, kommen Minutenwerte, damit
    // „1 Stunde“ auch auf dem C3 eine Stunde zeigt (vorher nur die letzten 5 Minuten)
    bool minuten = !sekunden || n_sek > NVL_SEK;
    if (!minuten) {
        int n = n_sek;
        int64_t ende = v->s_letzt, start = ende - n + 1;
        nj_ki(j, "start_ms", start * 1000);
        nj_ki(j, "schritt_ms", 1000);
        nj_key(j, "reihen");
        nj_obj(j);
        for (int x = 0; x < n_ids; x++) {
            const nvl_reihe_t *r = reihe(v, ids[x]);
            nj_key(j, vt->werte[ids[x]].id);
            nj_arr(j);
            for (int64_t k = start; k <= ende; k++) zahl_aus(j, r && r->s ? r->s[pmod(k, NVL_SEK)] : NAN, &c);
            nj_arr_ende(j);
        }
        nj_obj_ende(j);
        return true;
    }
    // 48 h (bzw. der Bereich in Minuten): abgeschlossene Minuten plus die laufende
    int n_min = sekunden && n_sek / 60 < NVL_MIN ? n_sek / 60 : NVL_MIN;
    int64_t ende = v->m_akt, start = ende - n_min + 1;
    nj_ki(j, "start_ms", start * 60000);
    nj_ki(j, "schritt_ms", 60000);
    nj_key(j, "reihen");
    nj_obj(j);
    for (int x = 0; x < n_ids; x++) {
        const nvl_reihe_t *r = reihe(v, ids[x]);
        nj_key(j, vt->werte[ids[x]].id);
        nj_arr(j);
        if (!r) {
            for (int k = 0; k < n_min; k++) nj_null(j);
        } else {
            for (int64_t k = start; k < ende; k++) zahl_aus(j, r->m ? r->m[pmod(k, NVL_MIN)] : NAN, &c);
            if (r->gewicht > 0) nj_rund(j, r->summe / r->gewicht, 3);
            else nj_null(j);
        }
        nj_arr_ende(j);
    }
    nj_obj_ende(j);
    return true;
}
