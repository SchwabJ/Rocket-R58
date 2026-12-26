// REST-API von N (docs/schnittstellen.md §3), C-Übertragung von kern.py (_api und die Funktionen dahinter:
// absicht, Pläne, Regeln, Tage, Energie, Rohdaten, System, Sicherung). Gleiche Texte, Codes und Felder.
//
// Unterschiede zum Simulator (Gerät statt Simulator):
//  - POST /api/v1/sim, Matter koppeln_simulieren/befehl_simulieren: 501 (nur im Simulator).
//  - POST /api/v1/admin/ota: 501, OTA kommt später. POST /api/v1/admin/neustart startet N wirklich neu.
//  - GET /api/v1/system: Laufzeitdaten der Plattform, "modus": "geraet", kein Display, kein Kodierer.
//  - Grenzen für den Speicher: höchstens 16 Pläne, höchstens 8 Reihen je Verlaufsabfrage.
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "n_geraete.h"
#include "n_api_flash.h"
#include "n_api_platine.h"
#include "n_cnp.h"
#include "n_intern.h"
#include "n_uhr.h"

#define PLAN_TAGE_NAECHSTE 8
#define VERLAUF_MAX_REIHEN 8

static const char *const WOCHENTAGE[] = {"Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"};
static const int PAUSEN_MIN[] = {15, 30, 45, 60, 90, 120, 180, 240};
#define N_PAUSEN ((int)(sizeof PAUSEN_MIN / sizeof PAUSEN_MIN[0]))

// ------------------------------------------------------------------ Hilfen
static int fehler(n_json_t *aus, int status, const char *text, const char *code)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status;
}

static int fehler_felder(n_json_t *aus, int status, const char *text, const n_json_t *felder)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", "ungueltig");
    nj_key(aus, "felder");
    nj_roh(aus, felder->fehler ? "{}" : felder->p);
    nj_obj_ende(aus);
    return status;
}

static int hex_wert(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_dekodieren(const char *s, size_t n, char *aus, size_t max)
{
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < max; i++) {
        if (s[i] == '+') {
            aus[o++] = ' ';
        } else if (s[i] == '%' && i + 2 < n && hex_wert(s[i + 1]) >= 0 && hex_wert(s[i + 2]) >= 0) {
            aus[o++] = (char)(hex_wert(s[i + 1]) * 16 + hex_wert(s[i + 2]));
            i += 2;
        } else {
            aus[o++] = s[i];
        }
    }
    if (max) aus[o] = 0;
}

// Wie parse_qs(...)[name][0]: erster nicht leerer Wert, „+“ und %XX dekodiert
static bool q_holen(const char *query, const char *name, char *aus, size_t max)
{
    if (!query) return false;
    const char *p = query;
    while (*p) {
        const char *ende = strchr(p, '&');
        if (!ende) ende = p + strlen(p);
        const char *gleich = memchr(p, '=', (size_t)(ende - p));
        if (gleich && ende - gleich - 1 > 0) {
            char schluessel[48];
            url_dekodieren(p, (size_t)(gleich - p), schluessel, sizeof schluessel);
            if (strcmp(schluessel, name) == 0) {
                url_dekodieren(gleich + 1, (size_t)(ende - gleich - 1), aus, max);
                return true;
            }
        }
        p = *ende ? ende + 1 : ende;
    }
    return false;
}

// kern.py _zahl: int(s) mit Grenzen, sonst Standard
static int q_zahl(const char *query, const char *name, int standard, int lo, int hi)
{
    char t[32];
    if (!q_holen(query, name, t, sizeof t)) return standard;
    const char *s = t;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return standard;
    char *e;
    errno = 0;
    long long v = strtoll(s, &e, 10);
    if (e == s || !isdigit((unsigned char)e[-1])) return standard;
    while (isspace((unsigned char)*e)) e++;
    if (*e) return standard;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return (int)v;
}

int nk_q_zahl(const char *query, const char *name, int standard, int lo, int hi)
{
    return q_zahl(query, name, standard, lo, hi);
}

bool nk_q_holen(const char *query, const char *name, char *aus, size_t max) { return q_holen(query, name, aus, max); }

static bool zeit_ok(const char *s)  // ^([01]\d|2[0-3]):[0-5]\d$
{
    if (!s || strlen(s) != 5 || s[2] != ':') return false;
    if (!isdigit((unsigned char)s[0]) || !isdigit((unsigned char)s[1]) || !isdigit((unsigned char)s[3]) ||
        !isdigit((unsigned char)s[4]))
        return false;
    int h = (s[0] - '0') * 10 + (s[1] - '0');
    return h <= 23 && s[3] <= '5';
}

// Python bool(x) für einen JSON-Wert; fehlt = standard
static bool wahr(const cJSON *x, bool standard)
{
    if (!x) return standard;
    if (cJSON_IsBool(x)) return cJSON_IsTrue(x);
    if (cJSON_IsNull(x)) return false;
    if (cJSON_IsNumber(x)) return x->valuedouble != 0;
    if (cJSON_IsString(x)) return x->valuestring[0] != 0;
    return x->child != NULL;
}

// Python str(x) für einfache JSON-Werte (Objekte und Listen: leer)
static void json_text(const cJSON *x, char *aus, size_t max)
{
    if (!x || cJSON_IsNull(x)) n_kopieren(aus, max, "None");
    else if (cJSON_IsString(x)) n_kopieren(aus, max, x->valuestring);
    else if (cJSON_IsBool(x)) n_kopieren(aus, max, cJSON_IsTrue(x) ? "True" : "False");
    else if (cJSON_IsNumber(x)) n_zahl_text(aus, max, x->valuedouble);
    else n_kopieren(aus, max, "");
}

static n_wert_t json_wert(const cJSON *x)
{
    if (!x || cJSON_IsNull(x)) return nw_null();
    if (cJSON_IsBool(x)) return nw_bool(cJSON_IsTrue(x));
    if (cJSON_IsNumber(x)) return nw_zahl(x->valuedouble);
    if (cJSON_IsString(x)) return nw_text(x->valuestring);
    n_wert_t w = nw_null();
    w.art = NW_OBJEKT;  // Objekt oder Liste: besteht keine Wertprüfung
    return w;
}

static void opt_rund(n_json_t *j, const char *k, double v, int stellen)
{
    nj_key(j, k);
    if (isnan(v)) nj_null(j);
    else nj_rund(j, v, stellen);
}

// Tage seit 1970-01-01 → Datum (H. Hinnant)
static void civil(int64_t z, int *j, int *mo, int *t)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t m = mp < 10 ? mp + 3 : mp - 9;
    *t = (int)(doy - (153 * mp + 2) / 5 + 1);
    *mo = (int)m;
    *j = (int)(yoe + era * 400 + (m <= 2));
}

static int64_t heute_civil(int64_t ms)
{
    struct tm tm;
    nz_lokal(ms, &tm);
    return nz_tage_civil(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

static void datum_text(int64_t tag, char *aus, size_t max)
{
    int j, mo, t;
    civil(tag, &j, &mo, &t);
    snprintf(aus, max, "%04d-%02d-%02d", j, mo, t);
}

static const char *absicht_zustand(uint8_t z)
{
    return z == NA_ERLEDIGT ? "erledigt" : z == NA_GESCHEITERT ? "gescheitert" : "ausstehend";
}

// ------------------------------------------------------------------ Absicht (kern.py absicht)
int nk_absicht(n_kern_t *k, const char *art_text, const n_wert_t *wert, const char *quelle, char *grund,
               size_t gmax, const char **code, const na_eintrag_t **eintrag)
{
    *code = NULL;
    if (eintrag) *eintrag = NULL;
    if (gmax) grund[0] = 0;
    int art = nv_absicht_index(&k->v, art_text);
    if (art < 0) {
        snprintf(grund, gmax, "unbekannte Absicht „%s“", art_text);
        *code = "unbekannt";
        return 400;
    }
    const nv_absicht_t *a = &k->v.absichten[art];
    n_wert_t w = nw_null();
    if (a->wert_typ) {
        if (wert) w = *wert;
        if (!na_wert_pruefen(a, &w, false, grund, gmax)) {
            *code = "wert_ungueltig";
            return 400;
        }
        if (!na_grenze_pruefen(k, art, &w, grund, gmax)) {
            *code = "grenze";
            return 400;
        }
    }
    if (!na_verfuegbarkeit(k, art, quelle, nk_zustand_text(k), grund, gmax)) {
        *code = "nicht_verfuegbar";
        return 409;
    }
    if (strcmp(quelle, "lokal") == 0 || (art == RP_A_EIN && nau_gesenkt(k))) nau_lokal_melden(k);
    na_eintrag_t *e = na_neu(k, k->ms, art, &w, quelle);
    if (!e) {
        n_kopieren(grund, gmax, "kein Speicher für die Absicht");
        *code = "speicher";
        return 503;
    }
    nk_neu_bauen(k);
    if (eintrag) *eintrag = e;
    return 202;
}

// ------------------------------------------------------------------ Pläne
typedef struct {
    int64_t ms;
    uint8_t plan;
    bool ein;
    bool nacht;                  // Aus am Folgetag: gilt nicht, solange dann ein Zeitfenster läuft (im_fenster)
} np_aktion_t;

static void hhmm(const char *s, int *h, int *m)
{
    *h = (s[0] - '0') * 10 + (s[1] - '0');
    *m = (s[3] - '0') * 10 + (s[4] - '0');
}

static int wochentag(int64_t tag) { return (int)(((tag % 7) + 7 + 3) % 7) + 1; }   // ISO: Mo = 1 (1970-01-01: Donnerstag)

// Uhrzeit hhmm_text am Tag tag (Ortszeit), um s Sekunden verschoben
static int64_t ms_am(int64_t tag, const char *hhmm_text, int s)
{
    int j, mo, t, hh, mm;
    civil(tag, &j, &mo, &t);
    hhmm(hhmm_text, &hh, &mm);
    return nz_ms_aus_lokal(j, mo, t, hh, mm, s);
}

static bool ueber_nacht(const np_plan_t *p) { return strcmp(p->aus, p->zeit) <= 0; }   // „HH:MM“

// Einschalten des Plans, der am Tag tag beginnt. „bereit um“: naiv zurückrechnen wie datetime - timedelta
static int64_t plan_ein(const np_plan_t *p, int64_t tag, int erw) { return ms_am(tag, p->zeit, p->bereit_um ? -(erw + 300) : 0); }

// Sein Aus: am selben Tag, sonst (aus <= zeit) am Folgetag. Nur mit Aus-Zeit
static int64_t plan_ende(const np_plan_t *p, int64_t tag) { return ms_am(tag + (ueber_nacht(p) ? 1 : 0), p->aus, 0); }

// Modus des Zeitfensters [Ein, Aus), das bei ms läuft, „bereit“ geht vor „abgesenkt“. NULL = keines
static const char *im_fenster(const n_kern_t *k, int64_t ms, int erw)
{
    int64_t heute = heute_civil(ms);
    const char *gefunden = NULL;
    for (int i = 0; i < k->n_plaene; i++) {
        const np_plan_t *p = &k->plan[i];
        if (!p->aktiv || !p->aus[0] || strcmp(p->modus, "aus") == 0) continue;
        for (int64_t tag = heute - 1; tag <= heute + 1; tag++) {   // + 1: „bereit um“ beginnt schon vor Mitternacht
            if (!(p->tage & (1u << wochentag(tag)))) continue;
            if (plan_ein(p, tag, erw) <= ms && ms < plan_ende(p, tag)) {
                if (strcmp(p->modus, "bereit") == 0) return "bereit";
                gefunden = "abgesenkt";
            }
        }
    }
    return gefunden;
}

// kern.py _plan_aktionen: alle Aktionen ab gestern (dessen Aus kann heute liegen) bis in tage - 1 Tagen, stabil nach ms sortiert
static int plan_aktionen(n_kern_t *k, int64_t ms, int tage, np_aktion_t *aus, int max)
{
    int erw = nl_erwartet_s(&k->l, true);
    if (erw <= 0) erw = 1980;  // Python: erwartet_s("kalt") or 1980
    int64_t heute = heute_civil(ms);
    int n = 0;
    for (int i = 0; i < k->n_plaene; i++) {
        const np_plan_t *p = &k->plan[i];
        if (!p->aktiv) continue;
        bool m_aus = strcmp(p->modus, "aus") == 0;
        for (int d = -1; d < tage; d++) {
            int64_t tag = heute + d;
            if (!(p->tage & (1u << wochentag(tag)))) continue;
            if (m_aus) {  // Modus aus: nur Standby zur Zeit des Plans
                if (n < max) aus[n++] = (np_aktion_t){ms_am(tag, p->zeit, 0), (uint8_t)i, false, false};
                continue;
            }
            if (n < max) aus[n++] = (np_aktion_t){plan_ein(p, tag, erw), (uint8_t)i, true, false};
            if (p->aus[0] && n < max) aus[n++] = (np_aktion_t){plan_ende(p, tag), (uint8_t)i, false, ueber_nacht(p)};
        }
    }
    for (int a = 1; a < n; a++) {  // stabil sortieren
        np_aktion_t x = aus[a];
        int b = a - 1;
        while (b >= 0 && aus[b].ms > x.ms) {
            aus[b + 1] = aus[b];
            b--;
        }
        aus[b + 1] = x;
    }
    return n;
}

// kern.py _plan_grund: true = kein Grund (würde ausführen)
static bool plan_grund(n_kern_t *k, int art, char *grund, size_t max)
{
    if (!k->plaene_aktiv) {
        n_kopieren(grund, max, "Zeitplan aus");
        return false;
    }
    bool ok = na_verfuegbarkeit(k, art, "zeitplan", "standby", grund, max);
    if (art == RP_A_STANDBY && !ok && strcmp(grund, "läuft schon") == 0) return true;
    return ok;
}

static bool abwesend_ms(const n_kern_t *k, int64_t *ms)
{
    return k->abwesend_bis[0] && nz_iso_lesen(k->abwesend_bis, ms);
}

static void naechste_json(n_kern_t *k, n_json_t *j)
{
    int64_t ms = k->ms, ab_ms = 0;
    if (ms < UHR_GESTELLT) {
        nj_null(j);
        return;
    }
    bool ab = abwesend_ms(k, &ab_ms) && ab_ms != 0;
    int max = NP_MAX * (PLAN_TAGE_NAECHSTE + 1) * 2;   // + 1: gestern
    np_aktion_t *a = (np_aktion_t *)malloc(sizeof(np_aktion_t) * (size_t)max);
    int n = a ? plan_aktionen(k, ms, PLAN_TAGE_NAECHSTE, a, max) : 0;
    int erw = nl_erwartet_s(&k->l, true);
    if (erw <= 0) erw = 1980;
    for (int i = 0; i < n; i++) {
        if (a[i].ms <= ms || (ab && a[i].ms < ab_ms)) continue;
        if (a[i].nacht && im_fenster(k, a[i].ms, erw)) continue;
        const np_plan_t *p = &k->plan[a[i].plan];
        struct tm tm;
        nz_lokal(a[i].ms, &tm);
        const char *wt = WOCHENTAGE[(tm.tm_wday + 6) % 7];
        char zusatz[48] = "", grund[280], text[640], hinweis[280] = "";
        if (a[i].ein && p->bereit_um) snprintf(zusatz, sizeof zusatz, " (bereit %s)", p->zeit);
        bool abgesenkt = strcmp(p->modus, "abgesenkt") == 0;
        if (a[i].ein && abgesenkt) n_anhaengen(zusatz, sizeof zusatz, ", abgesenkt");
        int art = a[i].ein ? RP_A_EIN : RP_A_STANDBY;
        bool frei = plan_grund(k, art, grund, sizeof grund);
        if (frei)
            snprintf(text, sizeof text, "%s %02d:%02d %s%s", wt, tm.tm_hour, tm.tm_min, a[i].ein ? "ein" : "Standby",
                     zusatz);
        else
            snprintf(text, sizeof text, "würde %s %02d:%02d %s%s (noch nicht aktiv: %s)", wt, tm.tm_hour, tm.tm_min,
                     a[i].ein ? "einschalten" : "in Standby schalten", zusatz, grund);
        if (abgesenkt && a[i].ein) {
            char g[240];
            if (!na_grundsaetzlich(k, RP_A_SOLL_KAFFEE, "zeitplan", g, sizeof g)) {
                snprintf(hinweis, sizeof hinweis, "Absenken noch nicht aktiv: %s", g);
                if (frei) {
                    n_anhaengen(text, sizeof text, " (");
                    n_anhaengen(text, sizeof text, hinweis);
                    n_anhaengen(text, sizeof text, ")");
                }
            }
        }
        nj_obj(j);
        nj_ks(j, "art", a[i].ein ? "ein" : "standby");
        nj_ki(j, "ms", a[i].ms);
        nj_ks(j, "plan", p->id);
        nj_ks(j, "text", text);
        nj_kb(j, "aktiv", frei);
        nj_ks(j, "grund", frei ? NULL : grund);
        nj_ks(j, "modus", p->modus);
        nj_ks(j, "hinweis", hinweis[0] ? hinweis : NULL);
        nj_ks(j, "abwesend_bis", ab && ab_ms > ms ? k->abwesend_bis : NULL);
        nj_obj_ende(j);
        free(a);
        return;
    }
    free(a);
    nj_null(j);
}

// kern.py naechster_eintrag (Wert plan.naechster): wie plan_aktionen + erster Eintrag nach jetzt, aber ohne Liste
// (läuft in jedem Takt). Gleiche ms: der zuerst erzeugte gewinnt, wie die stabile Sortierung.
void np_naechster_rechnen(n_kern_t *k, int64_t ms)
{
    np_naechster_t *n = &k->plan_naechster;
    n->da = false;
    if (!k->plaene_aktiv || ms < UHR_GESTELLT) return;
    int64_t ab_ms = 0;
    bool ab = abwesend_ms(k, &ab_ms) && ab_ms != 0;
    int erw = nl_erwartet_s(&k->l, true);
    if (erw <= 0) erw = 1980;
    int64_t heute = heute_civil(ms);
    int beste_plan = -1;
    bool beste_ein = false;
    int64_t beste_ms = 0;
    for (int i = 0; i < k->n_plaene; i++) {
        const np_plan_t *p = &k->plan[i];
        if (!p->aktiv) continue;
        bool m_aus = strcmp(p->modus, "aus") == 0;
        for (int d = -1; d < PLAN_TAGE_NAECHSTE; d++) {
            int64_t tag = heute + d;
            if (!(p->tage & (1u << wochentag(tag)))) continue;
            int64_t kand[2];
            bool kein[2];
            int nk = 0;
            if (m_aus) {
                kand[nk] = ms_am(tag, p->zeit, 0);
                kein[nk++] = false;
            } else {
                kand[nk] = plan_ein(p, tag, erw);
                kein[nk++] = true;
                if (p->aus[0]) {
                    kand[nk] = plan_ende(p, tag);
                    kein[nk++] = false;
                }
            }
            for (int x = 0; x < nk; x++) {
                if (kand[x] <= ms || (ab && kand[x] < ab_ms)) continue;
                if (beste_plan >= 0 && kand[x] >= beste_ms) continue;
                // erst hier: rechnet das Fenster nur für einen neuen besten Eintrag (jeder Takt)
                if (!m_aus && !kein[x] && ueber_nacht(p) && im_fenster(k, kand[x], erw)) continue;
                beste_plan = i;
                beste_ms = kand[x];
                beste_ein = kein[x];
            }
        }
    }
    if (beste_plan < 0) return;
    const np_plan_t *p = &k->plan[beste_plan];
    struct tm tm;
    nz_lokal(beste_ms, &tm);
    n->da = true;
    n->ein = beste_ein;
    n->ms = beste_ms;
    snprintf(n->zeit, sizeof n->zeit, "%02u:%02u", (unsigned)tm.tm_hour % 24u, (unsigned)tm.tm_min % 60u);
    n_kopieren(n->bereit_um, sizeof n->bereit_um, beste_ein && p->bereit_um ? p->zeit : "");
    n_kopieren(n->plan, sizeof n->plan, p->id);
    n_kopieren(n->name, sizeof n->name, p->name);
}

void np_naechster_json(const n_kern_t *k, n_json_t *j)
{
    const np_naechster_t *n = &k->plan_naechster;
    if (!n->da) {
        nj_null(j);
        return;
    }
    nj_obj(j);
    nj_ki(j, "ms", n->ms);
    nj_ks(j, "art", n->ein ? "ein" : "standby");
    nj_ks(j, "zeit", n->zeit);
    nj_ks(j, "bereit_um", n->bereit_um[0] ? n->bereit_um : NULL);
    nj_ks(j, "plan", n->plan);
    nj_ks(j, "name", n->name);
    nj_obj_ende(j);
}

// kern.py _fenster_jetzt: Modus des Plan-Fensters [Ein, Aus), in dem N gerade steht. Nur Pläne mit
// Aus-Zeit bilden ein Fenster, „bereit“ geht vor „abgesenkt“. NULL = kein Fenster.
const char *np_fenster_jetzt(n_kern_t *k, int64_t ms)
{
    int64_t ab_ms;
    if (!k->plaene_aktiv || ms < UHR_GESTELLT || (abwesend_ms(k, &ab_ms) && ab_ms > ms))
        return NULL;
    int erw = nl_erwartet_s(&k->l, true);
    if (erw <= 0) erw = 1980;
    return im_fenster(k, ms, erw);
}

static bool erledigt(n_kern_t *k, const char *plan, bool ein, int64_t ms)
{
    for (int i = 0; i < k->plan_erledigt_n; i++) {
        const np_erledigt_t *e = &k->plan_erledigt[i];
        if (e->ms == ms && e->ein == ein && strcmp(e->plan, plan) == 0) return true;
    }
    return false;
}

static void erledigt_merken(n_kern_t *k, const char *plan, bool ein, int64_t ms)
{
    int pos;
    if (k->plan_erledigt_n < NP_ERLEDIGT) {
        pos = k->plan_erledigt_n++;
    } else {  // ältesten Eintrag ersetzen
        pos = 0;
        for (int i = 1; i < NP_ERLEDIGT; i++)
            if (k->plan_erledigt[i].ms < k->plan_erledigt[pos].ms) pos = i;
    }
    np_erledigt_t *e = &k->plan_erledigt[pos];
    e->ms = ms;
    e->ein = ein;
    n_kopieren(e->plan, sizeof e->plan, plan);
}

// kern.py _plaene_ausfuehren (ohne Stufen-Sperre: ob ein Plan schalten darf, entscheidet die Absicht)
void np_plaene_ausfuehren(n_kern_t *k, int64_t ms)
{
    int64_t ab_ms;
    if (ms < UHR_GESTELLT || (abwesend_ms(k, &ab_ms) && ab_ms > ms)) return;
    static np_aktion_t a[NP_MAX * 3 * 2];   // gestern, heute, morgen; static: zu groß für den Stapel, der Kern läuft in einem Task
    int n = plan_aktionen(k, ms, 2, a, NP_MAX * 3 * 2);
    for (int i = 0; i < n; i++) {
        const np_plan_t *p = &k->plan[a[i].plan];
        if (!(a[i].ms <= ms && ms < a[i].ms + 60000) || erledigt(k, p->id, a[i].ein, a[i].ms)) continue;
        if (a[i].nacht) {
            int erw = nl_erwartet_s(&k->l, true);
            if (im_fenster(k, a[i].ms, erw > 0 ? erw : 1980)) continue;
        }
        erledigt_merken(k, p->id, a[i].ein, a[i].ms);
        int art = a[i].ein ? RP_A_EIN : RP_A_STANDBY;
        char grund[200];
        if (!plan_grund(k, art, grund, sizeof grund)) continue;
        const char *code;
        if (nk_absicht(k, k->v.absichten[art].art, NULL, "zeitplan", grund, sizeof grund, &code, NULL) != 202) {
            char text[320];
            snprintf(text, sizeof text, "Plan %s: %s nicht möglich: %s", p->id, k->v.absichten[art].art, grund);
            nk_journal(k, "plan", text);
        }
    }
}

// kern.py plaene_pruefen. false = 400 mit Text in fehler
bool np_plaene_pruefen(const cJSON *liste, np_plan_t *aus, uint8_t *anzahl, char *fehler_text, size_t fmax)
{
    if (!cJSON_IsArray(liste)) {
        n_kopieren(fehler_text, fmax, "„plaene“ muss eine Liste sein");
        return false;
    }
    if (cJSON_GetArraySize(liste) > NP_MAX) {
        snprintf(fehler_text, fmax, "höchstens %d Pläne", NP_MAX);
        return false;
    }
    int i = 0;
    const cJSON *p;
    cJSON_ArrayForEach(p, liste)
    {
        char wo[16];
        snprintf(wo, sizeof wo, "Plan %d", i + 1);
        if (!cJSON_IsObject(p)) {
            snprintf(fehler_text, fmax, "%s: Objekt erwartet", wo);
            return false;
        }
        const cJSON *tage = cJSON_GetObjectItemCaseSensitive(p, "tage"), *t;
        uint8_t maske = 0;
        bool tage_ok = cJSON_IsArray(tage) && cJSON_GetArraySize(tage) > 0;
        cJSON_ArrayForEach(t, tage)
        {
            if (!cJSON_IsNumber(t) || t->valuedouble != floor(t->valuedouble) || t->valuedouble < 1 ||
                t->valuedouble > 7)
                tage_ok = false;
            else
                maske |= (uint8_t)(1u << (int)t->valuedouble);
        }
        if (!tage_ok) {
            snprintf(fehler_text, fmax, "%s: Tage müssen 1 (Mo) bis 7 (So) sein, mindestens einer", wo);
            return false;
        }
        const cJSON *mo = cJSON_GetObjectItemCaseSensitive(p, "modus");
        const char *modus = "bereit";   // Python: p.get("modus") or "bereit"
        if (wahr(mo, false)) {
            if (!cJSON_IsString(mo) || (strcmp(mo->valuestring, "bereit") != 0 &&
                                        strcmp(mo->valuestring, "abgesenkt") != 0 && strcmp(mo->valuestring, "aus") != 0)) {
                snprintf(fehler_text, fmax, "%s: Modus muss bereit, abgesenkt oder aus sein", wo);
                return false;
            }
            modus = mo->valuestring;
        }
        bool m_aus = strcmp(modus, "aus") == 0;
        const cJSON *art = cJSON_GetObjectItemCaseSensitive(p, "art");
        bool bereit = cJSON_IsString(art) && strcmp(art->valuestring, "bereit_um") == 0;
        bool ein_um = cJSON_IsString(art) && strcmp(art->valuestring, "ein_um") == 0;
        if (m_aus && !bereit) ein_um = true;   // Art spielt bei Modus aus keine Rolle
        if (!bereit && !ein_um) {
            snprintf(fehler_text, fmax, "%s: Art muss „bereit_um“ oder „ein_um“ sein", wo);
            return false;
        }
        const cJSON *zeit = cJSON_GetObjectItemCaseSensitive(p, "zeit");
        if (!cJSON_IsString(zeit) || !zeit_ok(zeit->valuestring)) {
            snprintf(fehler_text, fmax, "%s: Zeit muss HH:MM sein", wo);
            return false;
        }
        const cJSON *ausz = cJSON_GetObjectItemCaseSensitive(p, "aus");
        bool aus_leer = !ausz || cJSON_IsNull(ausz) || (cJSON_IsString(ausz) && !ausz->valuestring[0]);
        if (!aus_leer && (!cJSON_IsString(ausz) || !zeit_ok(ausz->valuestring))) {
            snprintf(fehler_text, fmax, "%s: Aus-Zeit muss HH:MM sein oder leer", wo);
            return false;
        }
        if (m_aus && !aus_leer) {
            snprintf(fehler_text, fmax, "%s: Modus aus schaltet zur Zeit in Standby, eine Aus-Zeit gibt es dann nicht", wo);
            return false;
        }
        if (strcmp(modus, "abgesenkt") == 0 && aus_leer) {
            snprintf(fehler_text, fmax, "%s: Modus abgesenkt braucht eine Aus-Zeit (Ende des Fensters)", wo);
            return false;
        }
        np_plan_t *z = &aus[i];
        memset(z, 0, sizeof *z);
        // ID: vorhandene behalten, sonst (oder doppelt) die erste freie p1, p2 …
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(p, "id");
        char pid[sizeof z->id] = "";
        if (wahr(id, false)) json_text(id, pid, sizeof pid);
        bool doppelt = false;
        for (int x = 0; x < i; x++)
            if (strcmp(aus[x].id, pid) == 0) doppelt = true;
        if (!pid[0] || doppelt) {
            for (int nr = 1;; nr++) {
                snprintf(pid, sizeof pid, "p%d", nr);
                bool belegt = false;
                for (int x = 0; x < i && !belegt; x++)
                    if (strcmp(aus[x].id, pid) == 0) belegt = true;
                const cJSON *q;
                cJSON_ArrayForEach(q, liste)
                {
                    char qid[sizeof z->id];
                    json_text(cJSON_IsObject(q) ? cJSON_GetObjectItemCaseSensitive(q, "id") : NULL, qid, sizeof qid);
                    if (strcmp(qid, pid) == 0) belegt = true;
                }
                if (!belegt) break;
            }
        }
        n_kopieren(z->id, sizeof z->id, pid);
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(p, "name");
        if (wahr(name, false)) json_text(name, z->name, sizeof z->name);
        else n_kopieren(z->name, sizeof z->name, wo);
        n_utf8_kuerzen(z->name, 40);
        z->tage = maske;
        z->bereit_um = bereit;
        n_kopieren(z->zeit, sizeof z->zeit, zeit->valuestring);
        if (!aus_leer) n_kopieren(z->aus, sizeof z->aus, ausz->valuestring);
        n_kopieren(z->modus, sizeof z->modus, modus);
        z->aktiv = wahr(cJSON_GetObjectItemCaseSensitive(p, "aktiv"), true);
        i++;
    }
    *anzahl = (uint8_t)i;
    return true;
}

static void plaene_antwort(n_kern_t *k, n_json_t *j, bool erwartet)
{
    nj_obj(j);
    nk_plaene_kern_json(k, j, true);
    nj_key(j, "naechste");
    naechste_json(k, j);
    if (erwartet) {
        int e = nl_erwartet_s(&k->l, true);
        nj_key(j, "erwartet_s");
        if (e < 0) nj_null(j);
        else nj_int(j, e);
    }
    nj_key(j, "leerlauf");
    nau_leerlauf_json(k, j);
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Regeln (kern.py regeln_pruefen)
static bool regel_gleich(const nv_regel_t *r, const n_regelwert_t *a, const n_regelwert_t *b)
{
    if (r->art != NR_ZAHL) return strcmp(a->t, b->t) == 0;
    return a->z == b->z || (isnan(a->z) && isnan(b->z));   // NAN = nicht gesetzt: beide nicht gesetzt ist gleich
}

static void regel_fehler(n_json_t *felder, n_json_t *liste, int *n, const char *id, const char *text)
{
    nj_ks(felder, id, text);
    if (liste) {
        char t[240];
        snprintf(t, sizeof t, "%s%s: %s", *n ? "; " : "", id, text);
        nj_text(liste, t, strlen(t));
    }
    (*n)++;
}

// Shot-Ziel: von < bis < „zu lang ab“, verglichen werden nur gesetzte Werte. Geprüft wird nur, wenn der Aufruf einen der drei
// nennt (genannt), damit ein alter Stand keine andere Regel sperrt. Der Fehler steht an einem genannten Feld, je Feld einer.
// kaputt: Feld hat schon einen Fehler, neu enthält dann noch den alten Wert.
static void ziel_reihenfolge(n_kern_t *k, const n_regelwert_t *neu, const bool genannt[NL_ZIEL_WERTE],
                             bool kaputt[NL_ZIEL_WERTE], n_json_t *felder, n_json_t *liste, int *n)
{
    int idx[NL_ZIEL_WERTE];
    for (int i = 0; i < NL_ZIEL_WERTE; i++)
        if (!nv_regel(&k->v, NL_ZIEL_ID[i], &idx[i])) return;
    static const uint8_t PAAR[3][2] = {{0, 1}, {1, 2}, {0, 2}};   // Nachbarn zuerst: ihr Text hilft am meisten
    for (int p = 0; p < 3; p++) {
        int a = PAAR[p][0], b = PAAR[p][1];
        double wa = neu[idx[a]].z, wb = neu[idx[b]].z;
        if (isnan(wa) || isnan(wb) || wa < wb || kaputt[a] || kaputt[b] || !(genannt[a] || genannt[b])) continue;
        int f = genannt[a] ? a : b, g = f == a ? b : a;
        char zt[24], text[96];
        n_zahl_text(zt, sizeof zt, neu[idx[g]].z);
        snprintf(text, sizeof text, "muss %s sein als „%s“ (%s s)", f == a ? "kleiner" : "größer", NL_ZIEL_NAME[g], zt);
        regel_fehler(felder, liste, n, NL_ZIEL_ID[f], text);
        kaputt[f] = true;
    }
}

// Prüft {regel-id: wert}. neu: Ergebnis (vorher mit den geltenden Regeln gefüllt). Fehler je Feld als
// JSON-Objekt in felder, Rückgabe Anzahl der Fehler. ohne_nur_lesen: nur-lesen-Regeln überspringen (Sicherung).
static int regeln_pruefen(n_kern_t *k, const cJSON *o, bool ohne_nur_lesen, n_regelwert_t *neu, n_json_t *felder,
                          n_json_t *liste)
{
    int n = 0;
    bool genannt[NL_ZIEL_WERTE] = {false}, kaputt[NL_ZIEL_WERTE] = {false};
    nj_obj(felder);
    const cJSON *x;
    cJSON_ArrayForEach(x, o)
    {
        int i, z = -1;
        const nv_regel_t *r = nv_regel(&k->v, x->string, &i);
        char text[160] = "";
        for (int m = 0; m < NL_ZIEL_WERTE; m++)
            if (strcmp(x->string, NL_ZIEL_ID[m]) == 0) z = m;
        if (z >= 0) genannt[z] = true;
        if (r && r->nur_lesen && ohne_nur_lesen) continue;
        if (!r) {
            n_kopieren(text, sizeof text, "unbekannte Regel");
        } else if (!strcmp(x->string, "uhr.zone")) {
            // Unbekannte Zone: Die bisherige bleibt. Eine Sicherung scheitert daran nicht
            if (!(cJSON_IsString(x) && n_uhr_zone(x->valuestring, neu[i].t, sizeof neu[i].t, NULL)) && !ohne_nur_lesen)
                n_kopieren(text, sizeof text, "unbekannte Zeitzone");
        } else if (r->nur_lesen) {
            bool gleich = r->art == NR_ZAHL ? cJSON_IsNumber(x) && x->valuedouble == k->regel[i].z
                                            : cJSON_IsString(x) && strcmp(x->valuestring, k->regel[i].t) == 0;
            if (!gleich) n_kopieren(text, sizeof text, "nur lesen");
            else continue;
        } else if (r->n_werte) {
            bool drin = false;
            for (int w = 0; w < r->n_werte && cJSON_IsString(x); w++)
                if (strcmp(r->werte[w], x->valuestring) == 0) drin = true;
            if (!drin) {
                n_kopieren(text, sizeof text, "erlaubt: ");
                for (int w = 0; w < r->n_werte; w++) {
                    if (w) strncat(text, ", ", sizeof text - strlen(text) - 1);
                    strncat(text, r->werte[w], sizeof text - strlen(text) - 1);
                }
            } else {
                n_kopieren(neu[i].t, sizeof neu[i].t, x->valuestring);
            }
        } else if (r->hat_bereich && r->ohne_standard && cJSON_IsNull(x)) {
            neu[i].z = NAN;   // wieder „nicht gesetzt“
        } else if (r->hat_bereich) {
            if (!cJSON_IsNumber(x)) {
                n_kopieren(text, sizeof text, "Zahl erwartet");
            } else if (r->ganzzahl && x->valuedouble != floor(x->valuedouble)) {
                n_kopieren(text, sizeof text, "ganze Zahl erwartet");
            } else if (r->nachkomma && fabs(x->valuedouble - n_runden(x->valuedouble, r->nachkomma)) > 1e-9) {
                snprintf(text, sizeof text, "höchstens %u %s", (unsigned)r->nachkomma,
                         r->nachkomma == 1 ? "Nachkommastelle" : "Nachkommastellen");
            } else if (!(r->lo <= x->valuedouble && x->valuedouble <= r->hi)) {
                char lo[24], hi[24];
                n_zahl_text(lo, sizeof lo, r->lo);
                n_zahl_text(hi, sizeof hi, r->hi);
                if (r->einheit) snprintf(text, sizeof text, "erlaubt %s…%s %s", lo, hi, r->einheit);
                else snprintf(text, sizeof text, "erlaubt %s…%s", lo, hi);
            } else {
                neu[i].z = x->valuedouble;
            }
        } else if (r->art == NR_TEXT && r->zeitformat) {
            if (!cJSON_IsString(x) || !zeit_ok(x->valuestring)) n_kopieren(text, sizeof text, "Uhrzeit HH:MM erwartet");
            else n_kopieren(neu[i].t, sizeof neu[i].t, x->valuestring);
        } else if (r->art == NR_TEXT) {
            if (!cJSON_IsString(x)) n_kopieren(text, sizeof text, "falscher Typ");
            else n_kopieren(neu[i].t, sizeof neu[i].t, x->valuestring);
        } else {
            if (!cJSON_IsNumber(x) || (r->ganzzahl && x->valuedouble != floor(x->valuedouble)))
                n_kopieren(text, sizeof text, "falscher Typ");
            else neu[i].z = x->valuedouble;
        }
        if (text[0]) {
            regel_fehler(felder, liste, &n, x->string, text);
            if (z >= 0) kaputt[z] = true;
        }
    }
    ziel_reihenfolge(k, neu, genannt, kaputt, felder, liste, &n);
    nj_obj_ende(felder);
    return n;
}

// ------------------------------------------------------------------ Tage, Energie
static void tage_bindung(const n_kern_t *k, bool ok[9])
{
    static const int wid[9] = {RP_W_BEZUG_HEUTE,          RP_W_BEZUG_HEUTE,         RP_W_BEZUG_HEUTE,
                               RP_W_BEZUG_KAFFEE_G_HEUTE, RP_W_MASCHINE_LAUFZEIT_S, RP_W_BEREITSCHAFT_PHASE,
                               RP_W_AUFHEIZEN_LETZTE_S,   RP_W_AUFHEIZEN_LETZTE_S,  RP_W_NETZ_ENERGIE_HEUTE_KWH};
    for (int i = 0; i < 9; i++) ok[i] = nv_verwertbar(&k->v, wid[i]);
}

static void tage_json(n_kern_t *k, int anzahl, n_json_t *j)
{
    double dosis = nk_regel_zahl(k, "shot.dosis_doppelt_g", NAN);
    bool ok[9];
    tage_bindung(k, ok);
    int64_t heute = heute_civil(k->ms);
    nj_obj(j);
    nj_key(j, "tage");
    nj_arr(j);
    for (int i = 0; i < anzahl; i++) {
        char d[16];
        datum_text(heute - i, d, sizeof d);
        nl_tageswerte_json(&k->l, d, dosis, j, ok);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
}

static double tag_kwh(const n_kern_t *k, int64_t tag)  // NAN = None
{
    char d[16];
    datum_text(tag, d, sizeof d);
    const nl_tag_t *t = nl_tag_suchen(&k->l, d);
    return t && t->energie_bekannt ? n_runden(t->energie_wh / 1000.0, 2) : NAN;
}

// Die letzten 7 Tage für die Balken, ältester zuerst. Warmhalten = kwh − aufheizen − bezug
static void strom_tage(const n_kern_t *k, int64_t heute, n_json_t *j)
{
    nj_key(j, "tage");
    nj_arr(j);
    for (int i = 6; i >= 0; i--) {
        char d[16];
        datum_text(heute - i, d, sizeof d);
        const nl_tag_t *t = nl_tag_suchen(&k->l, d);
        const bool da = t && t->energie_bekannt;
        nj_obj(j);
        nj_ks(j, "datum", d);
        opt_rund(j, "kwh", da ? t->energie_wh / 1000.0 : NAN, 2);
        opt_rund(j, "aufheizen_kwh", da ? t->auf_wh / 1000.0 : NAN, 3);
        opt_rund(j, "bezug_kwh", da ? t->bezug_wh / 1000.0 : NAN, 3);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
}

static void lohnt_leer(n_json_t *j)
{
    nj_arr(j);
    for (int i = 0; i < N_PAUSEN; i++) {
        nj_obj(j);
        nj_ki(j, "pause_min", PAUSEN_MIN[i]);
        nj_kn(j, "ersparnis_wh");
        nj_kn(j, "wartezeit_min");
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
}

// kern.py _lohnt_standby: Schätzung aus gemessenen Aufheizungen (Wärmekapazität) und Warmhalten (Verlust)
static void lohnt_standby(n_kern_t *k, double warmhalten_w, n_json_t *j)
{
    const nl_aufheizung_t *a = NULL;
    for (int i = 0; i < k->l.a_n; i++) {
        const nl_aufheizung_t *x = nl_aufheizung_nr(&k->l, i);
        if (x->kalt && !x->abgebrochen && !isnan(x->energie_bis_z_wh) && x->energie_bis_z_wh != 0 &&
            !isnan(x->start_temp)) {
            a = x;
            break;
        }
    }
    const n_wert_t *wk = &k->wert[RP_W_KESSEL_KAFFEE_SOLL], *wd = &k->wert[RP_W_KESSEL_DAMPF_SOLL];
    // Ohne gemeldete Sollwerte keine Schätzung (keine Ersatzwerte)
    const bool soll_da = wk->art == NW_ZAHL && wk->z != 0 && wd->art == NW_ZAHL && wd->z != 0;
    double sk = soll_da ? wk->z : NAN;
    double sd = soll_da ? wd->z : NAN;
    double dT = a && soll_da ? ((sk - a->start_temp) + (sd - a->start_temp)) / 2.0 : 0;
    if (!a || !soll_da || isnan(warmhalten_w) || warmhalten_w == 0 || dT <= 5) {
        nj_key(j, "lohnt_standby");
        lohnt_leer(j);
        nj_kn(j, "modell");
        return;
    }
    double c_wh = a->energie_bis_z_wh / dT;
    double t_mittel = (sk + sd) / 2.0;
    double k_w = warmhalten_w / fmax(1.0, t_mittel - RAUM_C);
    double tau_s = c_wh * 3600.0 / k_w;
    double bis_z = a->bis_z_s > 0 ? a->bis_z_s : 1080;
    double n_s = nk_regel_zahl(k, "bereitschaft.n_min", 10) * 60.0;
    nj_key(j, "lohnt_standby");
    nj_arr(j);
    for (int i = 0; i < N_PAUSEN; i++) {
        double p = PAUSEN_MIN[i];
        double f = 1.0 - exp(-p * 60.0 / tau_s);
        double e_wieder = c_wh * (t_mittel - RAUM_C) * f;
        double ersparnis = warmhalten_w * p / 60.0 - e_wieder;
        double t_k = RAUM_C + (sk - RAUM_C) * (1.0 - f);
        double warte = f * bis_z + (t_k > nk_regel_zahl(k, "bereitschaft.warm_ab_c", WARMSTART_AB_C) ? 0.0 : n_s);
        nj_obj(j);
        nj_ki(j, "pause_min", PAUSEN_MIN[i]);
        nj_ki(j, "ersparnis_wh", (int64_t)rint(ersparnis));
        nj_key(j, "wartezeit_min");
        nj_rund(j, warte / 60.0, 1);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_key(j, "modell");
    nj_obj(j);
    nj_key(j, "waermekapazitaet_wh_k");
    nj_rund(j, c_wh, 2);
    nj_key(j, "verlust_w_k");
    nj_rund(j, k_w, 2);
    nj_key(j, "zeitkonstante_h");
    nj_rund(j, tau_s / 3600.0, 1);
    nj_obj_ende(j);
}

static void energie_json(n_kern_t *k, n_json_t *j)
{
    bool p_ok = nv_verwertbar(&k->v, RP_W_NETZ_LEISTUNG_W), h_ok = nv_verwertbar(&k->v, RP_W_KESSEL_KAFFEE_HEIZT);
    // Originalplatine: keine Strommessung, die Zahlen sind aus den Stellgrößen geschätzt (n_logik.c)
    if (h_ok && k->rg && n_regel_geraet(k->rg) == RR_G_ORIGINALPLATINE) p_ok = false;
    const char *status, *herkunft;
    if (p_ok) {
        status = nv_status_text(k->v.werte[RP_W_NETZ_LEISTUNG_W].status);
        herkunft = k->regel_wert[RP_W_NETZ_LEISTUNG_W] ? "abgeleitet" : "gemessen";   // Ersatzplatine: Gesamtstrom × 230 V (Nennspannung)
    } else if (h_ok) {
        status = nv_status_text(k->v.werte[RP_W_KESSEL_KAFFEE_HEIZT].status);
        herkunft = "geschaetzt";
    } else {
        status = nv_status_text(k->v.werte[RP_W_NETZ_LEISTUNG_W].status);
        herkunft = NULL;
    }
    double preis = nk_regel_zahl(k, "energie.preis_ct_kwh", NAN);   // nicht gesetzt: keine Kosten
    nj_obj(j);
    nj_ks(j, "status", status);
    nj_ks(j, "herkunft", herkunft);
    if (!herkunft) {
        nj_kn(j, "leistung_w");
        nj_kn(j, "heute_kwh");
        nj_kn(j, "woche_kwh");
        nj_kn(j, "monat_kwh");
        nj_kz(j, "preis_ct_kwh", preis);
        nj_kn(j, "kosten_monat_eur");
        nj_kn(j, "warmhalten_w");
        nj_key(j, "takt");
        nj_obj(j);
        nj_kn(j, "pulse_h");
        nj_kn(j, "anteil");
        nj_obj_ende(j);
        nj_key(j, "lohnt_standby");
        lohnt_leer(j);
        nj_kn(j, "modell");
        nj_key(j, "tage");
        nj_arr(j);
        nj_arr_ende(j);
        nj_obj_ende(j);
        return;
    }
    int64_t heute = heute_civil(k->ms);
    int hj, hmo, ht;
    civil(heute, &hj, &hmo, &ht);
    double woche = 0, monat = 0, heute_kwh = NAN;
    for (int i = 0; i < 31; i++) {
        double v = tag_kwh(k, heute - i);
        if (i == 0) heute_kwh = v;
        double x = isnan(v) ? 0 : v;
        if (i < 7) woche += x;
        int dj, dmo, dt;
        civil(heute - i, &dj, &dmo, &dt);
        if (dj == hj && dmo == hmo) monat += x;
    }
    double wh, pulse, anteil;
    nl_warmhalten(&k->l, &wh, &pulse, &anteil);
    opt_rund(j, "leistung_w", k->l.leistung_w, 1);
    nj_key(j, "heute_kwh");
    if (isnan(heute_kwh)) nj_null(j);
    else nj_zahl(j, heute_kwh);
    opt_rund(j, "woche_kwh", woche, 2);
    opt_rund(j, "monat_kwh", monat, 2);
    nj_kz(j, "preis_ct_kwh", preis);
    opt_rund(j, "kosten_monat_eur", monat * preis / 100.0, 2);
    opt_rund(j, "warmhalten_w", wh, 1);
    nj_key(j, "takt");
    nj_obj(j);
    opt_rund(j, "pulse_h", pulse, 1);
    opt_rund(j, "anteil", anteil, 3);
    nj_obj_ende(j);
    lohnt_standby(k, wh, j);
    strom_tage(k, heute, j);
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Rohdaten
static n_wert_t umgerechnet(nv_umrechnung_t um, uint16_t roh)
{
    switch (um) {
    case NU_MINUS1000: return nw_zahl((double)roh - 1000);
    case NU_MINUS100: return nw_zahl((double)roh - 100);
    case NU_JAHR2000: return nw_zahl(2000.0 + roh);
    case NU_IGNORIEREN: return nw_null();
    default: return nw_zahl(roh);
    }
}

static int id_vergleich(const void *a, const void *b, void *ctx)
{
    const n_vertrag_t *v = (const n_vertrag_t *)ctx;
    return strcmp(v->werte[*(const int *)a].id, v->werte[*(const int *)b].id);
}

static void ids_sortieren(const n_vertrag_t *v, int *ids, int n)
{
    for (int a = 1; a < n; a++) {
        int x = ids[a], b = a - 1;
        while (b >= 0 && id_vergleich(&ids[b], &x, (void *)v) > 0) {
            ids[b + 1] = ids[b];
            b--;
        }
        ids[b + 1] = x;
    }
}

static void wert_eintrag_json(n_kern_t *k, int i, n_json_t *j)
{
    nj_obj(j);
    nj_ks(j, "id", k->v.werte[i].id);
    nj_ks(j, "label", k->v.werte[i].label);
    nj_ks(j, "status", nv_status_text(k->v.werte[i].status));
    nj_key(j, "wert");
    nk_wert_json(k, j, &k->wert[i], i);
    nj_key(j, "roh");
    if (k->wert_hat_roh[i]) nk_wert_json(k, j, &k->wert_roh[k->roh_slot[i]], i);
    else nj_null(j);
    nj_obj_ende(j);
}

static int adr_vergleich(const void *a, const void *b)
{
    return (int)*(const uint16_t *)a - (int)*(const uint16_t *)b;
}

static void rohdaten_json(n_kern_t *k, n_json_t *j)
{
    n_roh_t *roh = &k->roh;
    const n_vertrag_t *v = &k->v;
    nj_obj(j);
    nj_key(j, "vps");
    nj_arr(j);
    for (int x = 0; x < v->n_vps; x++) {
        const nv_vp_t *vp = &v->vps[x];
        int64_t geaendert = 0, empfangen = 0;
        uint32_t aenderungen = 0;
        bool hat = false;
        for (int w = 0; w < vp->wort; w++) {
            const nr_eintrag_t *e = nr_finden(roh, (uint16_t)(vp->adr + w));
            if (!e) continue;
            hat = true;
            if (e->geaendert != N_KEINE && e->geaendert > geaendert) geaendert = e->geaendert;
            if (e->empfangen != N_KEINE && e->empfangen > empfangen) empfangen = e->empfangen;
            aenderungen += e->aenderungen;
        }
        int ids[RP_W_ANZAHL], n_ids = 0, kand[RP_W_ANZAHL], n_kand = 0;
        for (int i = 0; i < RP_W_ANZAHL; i++) {
            const nv_wert_t *w = &v->werte[i];
            if (w->quellart == NQ_VP && w->vp >= vp->adr && w->vp < vp->adr + vp->wort) ids[n_ids++] = i;
            bool kandidat = false;
            for (int c = 0; c < w->n_kandidaten; c++)
                if (w->kandidaten[c] >= vp->adr && w->kandidaten[c] < vp->adr + vp->wort) kandidat = true;
            if (kandidat) kand[n_kand++] = i;
        }
        ids_sortieren(v, ids, n_ids);
        ids_sortieren(v, kand, n_kand);
        nj_obj(j);
        nj_ks(j, "adr", vp->adr_hex);
        nj_ks(j, "name", vp->name);
        nj_ks(j, "status", vp->status);
        nj_ks(j, "text", vp->text);
        nj_ks(j, "richtung", vp->richtung);
        nj_ks(j, "umrechnung", vp->um_text);
        nj_key(j, "roh");
        if (!hat) {
            nj_null(j);
        } else {
            nj_arr(j);
            for (int w = 0; w < vp->wort; w++) {
                const nr_eintrag_t *e = nr_finden(roh, (uint16_t)(vp->adr + w));
                if (e) nj_int(j, e->wort);
                else nj_null(j);
            }
            nj_arr_ende(j);
        }
        nj_key(j, "wert");
        if (!hat) {
            nj_null(j);
        } else {
            if (vp->wort != 1) nj_arr(j);
            for (int w = 0; w < vp->wort; w++) {
                const nr_eintrag_t *e = nr_finden(roh, (uint16_t)(vp->adr + w));
                n_wert_t g = e ? umgerechnet(vp->um, e->wort) : nw_null();
                if (g.art == NW_ZAHL) nj_zahl(j, g.z);
                else nj_null(j);
            }
            if (vp->wort != 1) nj_arr_ende(j);
        }
        nj_kms(j, "geaendert_ms", geaendert ? geaendert : -1);
        nj_kms(j, "empfangen_ms", empfangen ? empfangen : -1);
        nj_ki(j, "aenderungen", aenderungen);
        nj_kb(j, "im_vertrag", true);
        nj_key(j, "werte");
        nj_arr(j);
        for (int i = 0; i < n_ids; i++) wert_eintrag_json(k, ids[i], j);
        nj_arr_ende(j);
        nj_key(j, "kandidat_fuer");
        nj_arr(j);
        for (int i = 0; i < n_kand; i++) nj_str(j, v->werte[kand[i]].id);
        nj_arr_ende(j);
        nj_obj_ende(j);
    }
    // Adressen außerhalb des Vertrags, aufsteigend
    uint16_t *adr = (uint16_t *)malloc(sizeof(uint16_t) * NR_PLAETZE);
    int n_adr = 0;
    for (int i = 0; adr && i < NR_PLAETZE; i++) {
        const nr_eintrag_t *e = &roh->e[i];
        if (e->belegt && !nv_vp_an(v, e->adr, NULL)) adr[n_adr++] = e->adr;
    }
    if (adr) qsort(adr, (size_t)n_adr, sizeof(uint16_t), adr_vergleich);
    for (int i = 0; i < n_adr; i++) {
        const nr_eintrag_t *e = nr_finden(roh, adr[i]);
        char hex[8];
        snprintf(hex, sizeof hex, "%04X", (unsigned)adr[i]);
        nj_obj(j);
        nj_ks(j, "adr", hex);
        nj_kn(j, "name");
        nj_kn(j, "status");
        nj_kn(j, "text");
        nj_kn(j, "richtung");
        nj_kn(j, "umrechnung");
        nj_key(j, "roh");
        nj_arr(j);
        nj_int(j, e->wort);
        nj_arr_ende(j);
        nj_ki(j, "wert", e->wort);
        nj_kms(j, "geaendert_ms", e->geaendert == N_KEINE ? -1 : e->geaendert);
        nj_kms(j, "empfangen_ms", e->empfangen == N_KEINE ? -1 : e->empfangen);
        nj_ki(j, "aenderungen", e->aenderungen);
        nj_kb(j, "im_vertrag", false);
        nj_key(j, "werte");
        nj_arr(j);
        nj_arr_ende(j);
        nj_key(j, "kandidat_fuer");
        nj_arr(j);
        nj_arr_ende(j);
        nj_obj_ende(j);
    }
    free(adr);
    nj_arr_ende(j);
    uint16_t seite;
    nj_key(j, "seite");
    if (nr_wort(roh, 0x1001, &seite)) nj_int(j, seite);
    else nj_null(j);
    nj_key(j, "letzte_taste");
    if (roh->taste_da) {
        nj_obj(j);
        nj_ki(j, "code", roh->taste_code);
        nj_key(j, "seite");
        if (roh->taste_seite < 0) nj_null(j);
        else nj_int(j, roh->taste_seite);
        nj_ki(j, "ms", roh->taste_ms);
        nj_obj_ende(j);
    } else {
        nj_null(j);
    }
    nj_ki(j, "ms", k->ms);
    nj_key(j, "protokoll");
    nj_arr(j);
    for (int i = 0; roh->prot && i < roh->prot_n && i < 150; i++) {
        const nr_prot_t *p = &roh->prot[(roh->prot_kopf + roh->prot_n - 1 - i) % NR_PROTOKOLL];
        nj_obj(j);
        nj_ki(j, "ms", p->ms);
        if (p->marke) {
            nj_ks(j, "marke", p->text);
        } else {
            char hex[8];
            snprintf(hex, sizeof hex, "%04X", (unsigned)p->adr);
            nj_ks(j, "adr", hex);
            nj_ki(j, "alt", p->alt);
            nj_ki(j, "neu", p->neu);
        }
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ System
static void zaehlung_json(const n_vertrag_t *v, n_json_t *j)
{
    nj_obj(j);
    const char *extra[RP_ST_ANZAHL];
    int n_extra = 0;
    for (int s = 0; s < v->n_status_stufen; s++) {
        int z = 0;
        for (int i = 0; i < RP_W_ANZAHL; i++)
            if (strcmp(nv_status_text(v->werte[i].status), v->status_stufen[s]) == 0) z++;
        nj_ki(j, v->status_stufen[s], z);
    }
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        const char *st = nv_status_text(v->werte[i].status);
        bool bekannt = false;
        for (int s = 0; s < v->n_status_stufen; s++)
            if (strcmp(v->status_stufen[s], st) == 0) bekannt = true;
        for (int e = 0; e < n_extra; e++)
            if (strcmp(extra[e], st) == 0) bekannt = true;
        if (bekannt || n_extra >= RP_ST_ANZAHL) continue;
        extra[n_extra++] = st;
        int z = 0;
        for (int x = 0; x < RP_W_ANZAHL; x++)
            if (strcmp(nv_status_text(v->werte[x].status), st) == 0) z++;
        nj_ki(j, st, z);
    }
    nj_obj_ende(j);
}

static void absichten_zaehlung_json(const n_vertrag_t *v, n_json_t *j)
{
    nj_obj(j);
    for (int i = 0; i < RP_A_ANZAHL; i++) {
        const char *st = v->absichten[i].status ? v->absichten[i].status : "None";
        bool schon = false;
        for (int x = 0; x < i; x++) {
            const char *s2 = v->absichten[x].status ? v->absichten[x].status : "None";
            if (strcmp(s2, st) == 0) schon = true;
        }
        if (schon) continue;
        int z = 0;
        for (int x = i; x < RP_A_ANZAHL; x++) {
            const char *s2 = v->absichten[x].status ? v->absichten[x].status : "None";
            if (strcmp(s2, st) == 0) z++;
        }
        nj_ki(j, st, z);
    }
    nj_obj_ende(j);
}

static void leitung_json(const n_kern_t *k, int r, n_json_t *j)
{
    nj_obj(j);
    nj_ki(j, "baud", 115200);
    nj_ki(j, "rahmen", k->kanal[r].rahmen);
    nj_ki(j, "crc_fehler", k->kanal[r].crc_fehler);
    nj_ki(j, "abbrueche", k->brueche[r]);
    nj_obj_ende(j);
}

static void system_json(n_kern_t *k, n_json_t *j)
{
    n_system_info_t si;
    memset(&si, 0, sizeof si);
    si.heap_frei = si.psram_frei = si.heap_min = si.start_stapel_frei = -1;
    si.wlan_dauernd = si.bluetooth = -1;
    si.ntp_letzte_ms = N_KEINE;
    if (k->pf.system_info) k->pf.system_info(k->pf.ctx, &si);
    nj_obj(j);
    nj_kb(j, "simulator", false);
    nj_ks(j, "stufe", k->stufe);
    nj_key(j, "stufen");
    nj_arr(j);
    for (int i = 0; i < k->v.n_stufen; i++) nj_str(j, k->v.stufen[i]);
    nj_arr_ende(j);
    nj_ks(j, "modus", "geraet");
    nj_ki(j, "zeitraffer", 1);
    nj_kn(j, "replay");
    nj_key(j, "n");
    nj_obj(j);
    nj_ks(j, "fw", si.fw ? si.fw : FW_N);
    nj_ki(j, "laufzeit_s", si.laufzeit_s);
    nj_key(j, "heap_frei");
    if (si.heap_frei < 0) nj_null(j);
    else nj_int(j, si.heap_frei);
    nj_key(j, "psram_frei");
    if (si.psram_frei < 0) nj_null(j);
    else nj_int(j, si.psram_frei);
    nj_key(j, "heap_min");
    if (si.heap_min < 0) nj_null(j);
    else nj_int(j, si.heap_min);
    nj_key(j, "start_stapel_frei");
    if (si.start_stapel_frei < 0) nj_null(j);
    else nj_int(j, si.start_stapel_frei);
    nj_key(j, "wlan");
    nj_obj(j);
    nj_ks(j, "ssid", si.wlan_ssid);
    nj_key(j, "rssi");
    if (si.wlan_ssid) nj_int(j, si.wlan_rssi);
    else nj_null(j);
    nj_ks(j, "ip", si.wlan_ip);
    nj_key(j, "dauernd");
    if (si.wlan_dauernd < 0) nj_null(j);
    else nj_bool(j, si.wlan_dauernd);
    nj_obj_ende(j);
    nj_key(j, "bluetooth");
    if (si.bluetooth < 0) nj_null(j);
    else nj_bool(j, si.bluetooth);
    nj_key(j, "ntp");
    nj_obj(j);
    nj_kb(j, "ok", si.ntp_ok);
    nj_kms(j, "letzte_ms", si.ntp_letzte_ms == N_KEINE ? -1 : si.ntp_letzte_ms);
    nj_obj_ende(j);
    nj_obj_ende(j);
    nj_key(j, "b");
    nj_obj(j);
    nj_kn(j, "fw");
    nj_kb(j, "verbunden", strcmp(k->verbindung, "still") != 0);
    nj_obj_ende(j);
    nj_key(j, "display");
    nj_obj(j);
    nj_kb(j, "verbunden", false);
    nj_kn(j, "fw");
    nj_kn(j, "link");
    nj_kn(j, "seit_ms");
    nj_kn(j, "beruehrung_ms");
    nj_ki(j, "verworfen", 0);
    nj_obj_ende(j);
    nj_key(j, "leitung");
    nj_obj(j);
    nj_key(j, "m_d");
    leitung_json(k, N_RICHTUNG_M_D, j);
    nj_key(j, "d_m");
    leitung_json(k, N_RICHTUNG_D_M, j);
    if (si.betrieb) {   // nur mit Brücke: was ankommt und was N zur Maschine schickt
        nj_key(j, "bruecke");
        nj_obj(j);
        nj_ks(j, "betrieb", si.betrieb);
        nj_kb(j, "senden", si.senden);
        nj_ki(j, "bytes", si.zur_maschine_bytes);
        nj_ki(j, "rahmen", si.zur_maschine_rahmen);
        nj_ki(j, "unterdrueckt", si.unterdrueckt);
        nj_ki(j, "seitenmeldungen", si.seitenmeldungen);
        nj_ki(j, "tasten_eingespeist", si.tasten_eingespeist);
        nj_ki(j, "tasten_bestaetigt", si.tasten_bestaetigt);
        nj_ki(j, "tasten_unbestaetigt", si.tasten_unbestaetigt);
        nj_ki(j, "tasten_verworfen", si.tasten_verworfen);
        nj_ki(j, "von_maschine_rahmen", si.von_maschine_rahmen);
        nj_ki(j, "von_maschine_crc_fehler", si.von_maschine_crc_fehler);
        nj_ki(j, "folgen_ok", si.folgen_ok);
        nj_ki(j, "folgen_abgebrochen", si.folgen_abgebrochen);
        nj_kb(j, "folge_laeuft", si.folge_laeuft);
        nj_ks(j, "folge_grund", si.folge_grund);
        nj_obj_ende(j);
    }
    if (si.platine_wahl) {   // nur Trägerplatine: Originalsoftware oder eigene Software (n_platine.c)
        nj_key(j, "platine");
        nj_obj(j);
        nj_ks(j, "wahl", si.platine_wahl);
        nj_ks(j, "erkannt", si.platine_erkannt);
        nj_ks(j, "quelle", k->rg ? "eigen" : "original");
        nj_ki(j, "rahmen_original", si.platine_rahmen_original);
        nj_ki(j, "rahmen_eigen", si.platine_rahmen_eigen);
        nj_ki(j, "wechsel", si.platine_wechsel);
        nj_ki(j, "zurueckgehalten", si.platine_zurueckgehalten);
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
    nj_key(j, "speicher");
    nj_obj(j);
    nj_kz(j, "verlauf_1s_h", n_runden(NVL_SEK / 3600.0, 3));
    nj_kz(j, "verlauf_1min_h", n_runden(NVL_MIN / 60.0, 3));
    nj_ki(j, "tage", NL_TAGE);
    nj_ki(j, "bezuege", NL_BEZUEGE);
    nj_ki(j, "aufheizungen", NL_AUFHEIZUNGEN);
    nj_key(j, "dauerhaft");
    nsp_json(k, j);
    nj_obj_ende(j);
    nj_key(j, "vertrag");
    nj_obj(j);
    nj_ks(j, "stand", k->v.stand);
    nj_ks(j, "art", k->v.art);
    nj_ks(j, "pfad", "protokoll.json");
    nj_key(j, "werte");
    zaehlung_json(&k->v, j);
    nj_key(j, "absichten");
    absichten_zaehlung_json(&k->v, j);
    nj_kn(j, "kodierer");
    nj_obj_ende(j);
    nj_key(j, "bootschutz");
    nau_bootschutz_json(k, j);
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Einzelne Pfade
static int get_verlauf(n_kern_t *k, const char *query, n_json_t *aus)
{
    char bereich[16] = "1h";
    q_holen(query, "bereich", bereich, sizeof bereich);
    if (strcmp(bereich, "30min") != 0 && strcmp(bereich, "1h") != 0 && strcmp(bereich, "48h") != 0)
        return fehler(aus, 400, "bereich muss 30min, 1h oder 48h sein", "ungueltig");
    char liste[512] = "kessel.kaffee.ist,kessel.dampf.ist";
    q_holen(query, "werte", liste, sizeof liste);
    int ids[RP_W_ANZAHL], n = 0;
    char unbekannt[300] = "";
    for (char *teil = liste, *komma; teil; teil = komma ? komma + 1 : NULL) {
        komma = strchr(teil, ',');
        if (komma) *komma = 0;
        if (!*teil) continue;
        rp_wert_t w = rp_wert_suchen(teil);
        if (w >= RP_W_ANZAHL) {
            if (unbekannt[0]) strncat(unbekannt, ", ", sizeof unbekannt - strlen(unbekannt) - 1);
            strncat(unbekannt, teil, sizeof unbekannt - strlen(unbekannt) - 1);
            continue;
        }
        bool doppelt = false;
        for (int i = 0; i < n; i++)
            if (ids[i] == (int)w) doppelt = true;
        if (!doppelt && n < RP_W_ANZAHL) ids[n++] = (int)w;
    }
    if (unbekannt[0]) {
        char t[340];
        snprintf(t, sizeof t, "unbekannter Wert: %s", unbekannt);
        return fehler(aus, 400, t, "ungueltig");
    }
    if (n > VERLAUF_MAX_REIHEN) {
        char t[80];
        snprintf(t, sizeof t, "höchstens %d Werte je Abfrage", VERLAUF_MAX_REIHEN);
        return fehler(aus, 400, t, "ungueltig");
    }
    nj_obj(aus);
    nvl_abfrage(&k->verlauf, bereich, ids, n, &k->v, aus);
    nj_key(aus, "status");
    nj_obj(aus);
    for (int i = 0; i < n; i++) nj_ks(aus, k->v.werte[ids[i]].id, nv_status_text(k->v.werte[ids[i]].status));
    nj_obj_ende(aus);
    nj_obj_ende(aus);
    return 200;
}

static int get_bezuege(n_kern_t *k, const char *query, n_json_t *aus)
{
    int n = q_zahl(query, "anzahl", 50, 1, 1000);
    rp_status_t st = k->v.werte[RP_W_BEZUG_LAEUFT].status;
    nj_obj(aus);
    nj_ks(aus, "status", nv_status_text(st));
    nj_key(aus, "bezuege");
    nj_arr(aus);
    for (int i = 0; nv_verwertbar_status(st) && i < k->l.b_n && i < n; i++)
        nl_bezug_json(nl_bezug_nr(&k->l, i), aus, true);
    nj_arr_ende(aus);
    nj_obj_ende(aus);
    return 200;
}

static int get_aufheizungen(n_kern_t *k, const char *query, n_json_t *aus)
{
    int n = q_zahl(query, "anzahl", 20, 1, 60);
    nj_obj(aus);
    nj_key(aus, "aufheizungen");
    nj_arr(aus);
    for (int i = 0; i < k->l.a_n && i < n; i++) nl_aufheizung_json(nl_aufheizung_nr(&k->l, i), aus, false);
    nj_arr_ende(aus);
    int kalt = nl_erwartet_s(&k->l, true), warm = nl_erwartet_s(&k->l, false);
    nj_key(aus, "mittel_kalt_s");
    if (kalt < 0) nj_null(aus);
    else nj_int(aus, kalt);
    nj_key(aus, "mittel_warm_s");
    if (warm < 0) nj_null(aus);
    else nj_int(aus, warm);
    // Übliche Kaltstartkurve (n_logik.py ueblich): letzte 5 vollständige Kaltstarts, je Minute gemittelt
    const nl_aufheizung_t *kurven[5];
    int nk = 0;
    for (int i = 0; i < k->l.a_n && nk < 5; i++) {
        const nl_aufheizung_t *a = nl_aufheizung_nr(&k->l, i);
        if (a->kalt && !a->abgebrochen) kurven[nk++] = a;
    }
    nj_key(aus, "ueblich");
    if (!nk) {
        nj_null(aus);
    } else {
        int laenge = 0;
        for (int x = 0; x < nk; x++) if (kurven[x]->n > laenge) laenge = kurven[x]->n;
        nj_obj(aus);
        nj_ki(aus, "schritt_s", 60);
        nj_ki(aus, "anzahl", nk);
        for (int r = 0; r < 2; r++) {
            nj_key(aus, r ? "dampf" : "kaffee");
            nj_arr(aus);
            for (int i = 0; i < laenge; i += 12) {
                double summe = 0;
                int m = 0;
                for (int x = nk - 1; x >= 0; x--) {  // älteste zuerst wie Python
                    const nl_aufheizung_t *a = kurven[x];
                    int16_t v = i < a->n ? (r ? a->dampf[i] : a->kaffee[i]) : NL_KEIN_T;
                    if (v == NL_KEIN_T) continue;
                    summe += v / 10.0;
                    m++;
                }
                if (m) nj_zahl(aus, n_runden(summe / m, 1));
                else nj_null(aus);
            }
            nj_arr_ende(aus);
        }
        nj_obj_ende(aus);
    }
    nj_key(aus, "laufend");
    if (k->l.aufheizung) nl_aufheizung_json(k->l.aufheizung, aus, true);
    else nj_null(aus);
    nj_obj_ende(aus);
    return 200;
}

static int get_journal(n_kern_t *k, const char *query, n_json_t *aus)
{
    int n = q_zahl(query, "anzahl", 200, 1, 500);
    nj_obj(aus);
    nj_key(aus, "eintraege");
    nj_arr(aus);
    for (int i = 0; k->journal && i < k->j_n && i < n; i++) {
        const nj_eintrag_t *e = &k->journal[(k->j_kopf + k->j_n - 1 - i) % NJ_JOURNAL];
        nj_obj(aus);
        nj_ki(aus, "id", e->id);
        nj_ki(aus, "ms", e->ms);
        nj_ks(aus, "art", e->art);
        nj_ks(aus, "text", e->text);
        nj_obj_ende(aus);
    }
    nj_arr_ende(aus);
    nj_obj_ende(aus);
    return 200;
}

static int get_sicherung(n_kern_t *k, n_json_t *aus)
{
    char zeit[40];
    nz_iso_zone(k->ms, zeit, sizeof zeit);
    nj_obj(aus);
    nj_ki(aus, "schema", 1);
    nj_ks(aus, "erstellt", zeit);
    nj_ks(aus, "fw", FW_N);
    nj_key(aus, "regeln");
    nk_regeln_json(k, aus);
    nj_key(aus, "plaene");
    nk_plaene_kern_json(k, aus, false);
    nj_obj_ende(aus);
    return 200;
}

static int post_absicht(n_kern_t *k, const cJSON *b, const char *quelle, n_json_t *aus)
{
    const cJSON *art = cJSON_GetObjectItemCaseSensitive(b, "art");
    if (!cJSON_IsObject(b) || !art)
        return fehler(aus, 400, "Körper {\"art\": …, \"wert\": …} erwartet", "ungueltig");
    char art_text[64];
    json_text(art, art_text, sizeof art_text);
    n_wert_t wert = json_wert(cJSON_GetObjectItemCaseSensitive(b, "wert"));
    char grund[240];
    const char *code;
    const na_eintrag_t *e;
    int status = nk_absicht(k, art_text, &wert, quelle, grund, sizeof grund, &code, &e);
    if (status != 202) return fehler(aus, status, grund, code);
    nj_obj(aus);
    nj_ki(aus, "id", e->id);
    nj_ks(aus, "zustand", absicht_zustand(e->zustand));
    nj_obj_ende(aus);
    return 202;
}

static int post_marke(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    const cJSON *t = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "text") : NULL;
    char text[512];
    if (wahr(t, false)) json_text(t, text, sizeof text);
    else n_kopieren(text, sizeof text, "Marke");
    char *s = text;
    while (isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    n_utf8_kuerzen(s, 120);
    nr_marke(&k->roh, k->ms, s);
    nk_journal(k, "marke", s);
    nj_obj(aus);
    nj_kb(aus, "ok", true);
    nj_ki(aus, "ms", k->ms);
    nj_obj_ende(aus);
    return 200;
}

// Geänderte Regeln als Text „a, b“ (leer = keine) und das Ereignis dazu: Oberflächen lesen die Regeln darauf neu
static void regeln_vergleichen(const n_kern_t *k, const n_regelwert_t *neu, char *aus, size_t max)
{
    aus[0] = 0;
    for (int i = 0; i < k->v.n_regeln; i++) {
        if (regel_gleich(&k->v.regeln[i], &neu[i], &k->regel[i])) continue;
        if (aus[0]) strncat(aus, ", ", max - strlen(aus) - 1);
        strncat(aus, k->v.regeln[i].id, max - strlen(aus) - 1);
    }
}

static void regeln_melden(n_kern_t *k, const char *geaendert)
{
    if (!geaendert[0]) return;
    char t[440];
    snprintf(t, sizeof t, "Regeln geändert: %s", geaendert);
    nk_journal(k, "regeln", t);
}

static int post_sicherung(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    if (!cJSON_IsObject(b)) return fehler(aus, 400, "Sicherung muss ein JSON-Objekt sein", "ungueltig");
    struct {
        n_regelwert_t regel[NV_MAX_REGELN];
        np_plan_t plan[NP_MAX];
    } *neu = malloc(sizeof *neu);   // 7 KB
    if (!neu) return fehler(aus, 500, "Kein Speicher frei", "speicher");
    memcpy(neu->regel, k->regel, sizeof neu->regel);
    const cJSON *r = cJSON_GetObjectItemCaseSensitive(b, "regeln");
    n_json_t felder;
    nj_init(&felder, 128);
    int n_fehler = cJSON_IsObject(r) ? regeln_pruefen(k, r, true, neu->regel, &felder, NULL) : 0;
    if (n_fehler) {
        int s = fehler_felder(aus, 400, "Regeln in der Sicherung ungültig", &felder);
        nj_frei(&felder);
        free(neu);
        return s;
    }
    nj_frei(&felder);
    const cJSON *pl = cJSON_GetObjectItemCaseSensitive(b, "plaene");
    if (!cJSON_IsObject(pl)) pl = NULL;
    uint8_t n_plaene = k->n_plaene;
    memcpy(neu->plan, k->plan, sizeof neu->plan);
    const cJSON *liste = pl ? cJSON_GetObjectItemCaseSensitive(pl, "plaene") : NULL;
    if (liste) {
        char f[160];
        if (!np_plaene_pruefen(liste, neu->plan, &n_plaene, f, sizeof f)) {
            free(neu);
            return fehler(aus, 400, f, "ungueltig");
        }
    }
    char geaendert[400];
    regeln_vergleichen(k, neu->regel, geaendert, sizeof geaendert);
    memcpy(k->regel, neu->regel, sizeof neu->regel);
    memcpy(k->plan, neu->plan, sizeof neu->plan);
    free(neu);
    nuhr_anwenden(k);
    k->n_plaene = n_plaene;
    if (pl) {
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(pl, "aktiv");
        if (a) k->plaene_aktiv = wahr(a, false);
        const cJSON *ab = cJSON_GetObjectItemCaseSensitive(pl, "abwesend_bis");
        if (ab) {
            if (cJSON_IsString(ab)) n_kopieren(k->abwesend_bis, sizeof k->abwesend_bis, ab->valuestring);
            else k->abwesend_bis[0] = 0;
        }
    }
    nk_einstellungen_speichern(k);
    nk_journal(k, "admin", "Sicherung eingelesen");
    regeln_melden(k, geaendert);
    nj_obj(aus);
    nj_kb(aus, "ok", true);
    nj_obj_ende(aus);
    return 200;
}

// POST /api/v1/wlan: Heim-WLAN aus der Oberfläche hinterlegen. Das Passwort wird
// nirgends gespeichert außer im WLAN-Speicher von ESP-IDF und nie ins Journal geschrieben.
static int post_wlan(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    if (!k->pf.wlan_setzen) return fehler(aus, 501, "WLAN-Einrichtung gibt es auf diesem Gerät nicht", "nicht_verfuegbar");
    const cJSON *s = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "ssid") : NULL;
    const cJSON *p = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "passwort") : NULL;
    if (!cJSON_IsString(s) || !s->valuestring[0] || strlen(s->valuestring) > 32)
        return fehler(aus, 400, "WLAN-Name fehlt oder ist länger als 32 Zeichen", "ungueltig");
    const char *pw = cJSON_IsString(p) ? p->valuestring : "";
    size_t lp = strlen(pw);
    if (lp > 64 || (lp > 0 && lp < 8))
        return fehler(aus, 400, "Das WLAN-Passwort hat 8 bis 64 Zeichen (leer nur bei offenem WLAN)", "ungueltig");
    const int r = k->pf.wlan_setzen(k->pf.ctx, s->valuestring, pw);
    if (r == N_WLAN_NUR_AN_DER_MASCHINE)
        return fehler(aus, 403, "Zum Ändern an der Maschine „WLAN ändern“ öffnen.", "maschine");
    if (r < 0)
        return fehler(aus, 503, "WLAN ließ sich nicht übernehmen (Matter läuft noch nicht)", "wlan");
    char text[96];
    snprintf(text, sizeof text, "WLAN „%s“ hinterlegt, verbinde", s->valuestring);
    nk_journal(k, "system", text);
    nj_obj(aus);
    nj_kb(aus, "ok", true);
    nj_ks(aus, "text", text);
    nj_obj_ende(aus);
    return 200;
}

// Kopplung starten und WLAN einrichten bleiben auch im sicheren Modus erlaubt: Beides steuert die Maschine nicht.
static bool ist_kopplung_starten(const char *r, const cJSON *b)
{
    if (strcmp(r, "wlan") == 0 || strcmp(r, "wlan/netze") == 0) return true;
    if (strcmp(r, "matter") != 0 || !cJSON_IsObject(b)) return false;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(b, "aktion");
    return cJSON_IsString(a) && strcmp(a->valuestring, "kopplung_starten") == 0;
}

static int post_matter(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    if (!cJSON_IsObject(b)) return fehler(aus, 400, "Körper {\"aktion\": …} erwartet", "ungueltig");
    if (!k->v.matter) return fehler(aus, 404, "Matter ist nicht eingerichtet", "kein_matter");
    const cJSON *akt = cJSON_GetObjectItemCaseSensitive(b, "aktion");
    const char *a = cJSON_IsString(akt) ? akt->valuestring : "";
    if (strcmp(a, "zuruecksetzen") == 0) {
        const char *belegt = n_kern_belegt(k);
        if (belegt) return fehler(aus, 409, belegt, "laeuft");
        n_kern_daten_sichern(k);   // die Plattform startet danach neu
        int n = k->pf.matter_zuruecksetzen ? k->pf.matter_zuruecksetzen(k->pf.ctx) : -1;
        if (n < 0) return fehler(aus, 500, "Matter-Kopplung ließ sich nicht zurücksetzen", "matter");
        k->n_controller = 0;
        char text[160];
        snprintf(text, sizeof text, "Matter-Kopplung zurückgesetzt (%d Steuerung%s entfernt), wieder kopplungsbereit", n, n == 1 ? "" : "en");
        nk_journal(k, "matter", text);
        nk_neu_bauen(k);
        nj_obj(aus);
        nj_kb(aus, "ok", true);
        nj_ks(aus, "text", text);
        nj_ki(aus, "entfernt", n);
        nj_obj_ende(aus);
        return 200;
    }
    if (strcmp(a, "kopplung_starten") == 0) {
        int s = k->pf.matter_kopplung_starten ? k->pf.matter_kopplung_starten(k->pf.ctx) : -1;
        if (s < 0) return fehler(aus, 503, "Kopplung ließ sich nicht starten (Matter läuft noch nicht)", "matter");
        char text[160];
        snprintf(text, sizeof text, "Kopplung %d Minuten offen: in der Home-App „Gerät hinzufügen“ wählen und den Code scannen",
                 (s + 59) / 60);
        nk_journal(k, "matter", "Kopplung aus der Oberfläche gestartet");
        nj_obj(aus);
        nj_kb(aus, "ok", true);
        nj_ks(aus, "text", text);
        nj_ki(aus, "offen_s", s);
        nj_obj_ende(aus);
        return 200;
    }
    if (strcmp(a, "koppeln_simulieren") == 0 || strcmp(a, "befehl_simulieren") == 0)
        return fehler(aus, 501, "nicht auf dem Gerät, nur im Simulator", "nur_simulator");
    return fehler(aus, 400, "aktion muss zuruecksetzen, kopplung_starten, koppeln_simulieren oder befehl_simulieren sein",
                  "ungueltig");
}

static int put_regeln(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    if (!cJSON_IsObject(b)) return fehler(aus, 400, "Körper muss ein Objekt {regel-id: wert} sein", "ungueltig");
    n_regelwert_t *neu = malloc(sizeof k->regel);   // 4 KB: Über die Tasten am Display läuft das auch in der Leitungsaufgabe
    if (!neu) return fehler(aus, 500, "Kein Speicher frei", "speicher");
    memcpy(neu, k->regel, sizeof k->regel);
    n_json_t felder, liste;
    nj_init(&felder, 128);
    nj_init(&liste, 128);
    int n_fehler = regeln_pruefen(k, b, false, neu, &felder, &liste);
    if (n_fehler) {
        char t[400];
        snprintf(t, sizeof t, "Regeln ungültig: %s", liste.fehler ? "" : liste.p);
        int s = fehler_felder(aus, 400, t, &felder);
        nj_frei(&felder);
        nj_frei(&liste);
        free(neu);
        return s;
    }
    nj_frei(&felder);
    nj_frei(&liste);
    char geaendert[400];
    regeln_vergleichen(k, neu, geaendert, sizeof geaendert);
    for (int i = 0; i < 2; i++) {   // Zielzeit von oder bis von Hand: gilt bis zum nächsten Anwenden eines Rezepts
        int z;
        if (nv_regel(&k->v, NL_ZIEL_ID[i], &z) && !isnan(neu[z].z) && neu[z].z != k->regel[z].z && !k->rz.anw_schreibt) k->rz.ziel_hand = true;
    }
    memcpy(k->regel, neu, sizeof k->regel);
    free(neu);
    nuhr_anwenden(k);
    nk_einstellungen_speichern(k);
    regeln_melden(k, geaendert);
    nk_regeln_json(k, aus);
    return 200;
}

static int put_plaene(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    if (!cJSON_IsObject(b)) return fehler(aus, 400, "Körper {\"plaene\": […]} erwartet", "ungueltig");
    np_plan_t *plaene = malloc(sizeof k->plan);
    if (!plaene) return fehler(aus, 500, "Kein Speicher frei", "speicher");
    uint8_t n = 0;
    char f[160];
    if (!np_plaene_pruefen(cJSON_GetObjectItemCaseSensitive(b, "plaene"), plaene, &n, f, sizeof f)) {
        free(plaene);
        return fehler(aus, 400, f, "ungueltig");
    }
    memcpy(k->plan, plaene, sizeof(np_plan_t) * n);
    free(plaene);
    k->n_plaene = n;
    nk_einstellungen_speichern(k);
    char t[64];
    snprintf(t, sizeof t, "Pläne gespeichert (%d)", n);
    nk_journal(k, "plaene", t);
    plaene_antwort(k, aus, false);
    return 200;
}

// ------------------------------------------------------------------ Verteiler (kern.py _api)
static bool nur_leerraum(const char *s, const char *ende)
{
    for (; s < ende; s++)
        if (!isspace((unsigned char)*s)) return false;
    return true;
}

static bool endet_mit(const char *s, size_t n, const char *ende)
{
    const size_t e = strlen(ende);
    return n > e && strncasecmp(s + n - e, ende, e) == 0;
}

bool n_web_schreiben_erlaubt(const char *host, const char *origin)
{
    static const char *const HEIM[] = {".local", ".fritz.box", ".lan", ".home", ".home.arpa", ".internal", ".localdomain", ".speedport.ip"};
    if (origin && origin[0]) {
        const char *o = strstr(origin, "://");
        if (!host || !o || strcasecmp(o + 3, host) != 0) return false;
    }
    if (!host || !host[0] || host[0] == '[') return true;   // ohne Host fragt kein Browser; [ = IPv6-Adresse
    size_t n = strcspn(host, ":");
    if (n && host[n - 1] == '.') n--;
    if (strspn(host, "0123456789.") >= n || !memchr(host, '.', n)) return true;   // IPv4-Adresse, Name ohne Punkt
    for (size_t i = 0; i < sizeof HEIM / sizeof HEIM[0]; i++)
        if (endet_mit(host, n, HEIM[i])) return true;
    return false;
}

// cJSON steigt je Klammer eine Ebene tiefer (bis 1000), der Webserver hat 10 KB Stapel. Unsere tiefsten Körper sind Regeln und
// Einstellungen mit weniger als 10 Ebenen
#define JSON_TIEFE_MAX 32
static bool zu_tief(const char *s, size_t n)
{
    int tiefe = 0;
    bool text = false;
    for (size_t i = 0; i < n; i++) {
        if (text) {
            if (s[i] == '\\') i++;
            else if (s[i] == '"') text = false;
        } else if (s[i] == '"') text = true;
        else if (s[i] == '[' || s[i] == '{') {
            if (++tiefe > JSON_TIEFE_MAX) return true;
        } else if (s[i] == ']' || s[i] == '}') tiefe--;
    }
    return false;
}

int n_kern_api(n_kern_t *k, const char *methode, const char *pfad, const char *query, const char *koerper,
               size_t koerper_len, const char *quelle, n_json_t *aus)
{
    nj_leeren(aus);
    bool get = strcmp(methode, "GET") == 0, post = strcmp(methode, "POST") == 0, put = strcmp(methode, "PUT") == 0;
    // Körper zuerst (wie server.py): kaputtes JSON → 400, leerer Körper → None
    cJSON *b = NULL;
    if ((post || put) && koerper && koerper_len) {
        const char *ende = NULL;
        if (zu_tief(koerper, koerper_len)) return fehler(aus, 400, "Körper ist zu tief geschachtelt", "json");
        b = cJSON_ParseWithLengthOpts(koerper, koerper_len, &ende, false);
        if (!b || !ende || !nur_leerraum(ende, koerper + koerper_len)) {
            cJSON_Delete(b);
            return fehler(aus, 400, "Körper ist kein gültiges JSON", "json");
        }
    }
    char p[96];
    n_kopieren(p, sizeof p, pfad);
    size_t lp = strlen(p);
    while (lp && p[lp - 1] == '/') p[--lp] = 0;
    int status;
    const char *r = p + 8;
    if (strncmp(p, "/api/v1/", 8) != 0) {
        status = fehler(aus, 404, "unbekannter Pfad", "pfad");
    } else if (!get && k->bs_aktiv && strcmp(quelle, "lokal") != 0 && strcmp(r, "absicht") != 0 &&
               strcmp(r, "sim") != 0 && !ist_kopplung_starten(r, b) && !npl_nur_aus(r, b)) {
        // Sicherer Modus: Web und Matter nur lesend (wie kern.py). POST absicht prüft selbst (§7 3a).
        status = fehler(aus, 423, NA_SICHER_GRUND, "sicherer_modus");
    } else if ((status = nrz_api(k, r, get, post, put, query, b, quelle, aus)) >= 0) {
        // Rezepte und Logbuch (n_rezepte.c)
    } else if ((status = nfl_api(k, r, get, post, put, quelle, b, aus)) >= 0) {
        // Software der Originalplatine (n_api_flash.c)
    } else if ((status = npl_api(k, r, get, post, quelle, b, aus)) >= 0) {
        // Originalplatine: Diagnose, Fehler, Service, Einrichtung (n_api_platine.c)
    } else if ((status = nrg_api(k, r, get, post, put, quelle, b, aus)) >= 0) {
        // Regelrechner der Ersatzplatine (n_regel_api.c)
    } else if ((status = nc_api(k, r, get, post, quelle, b, aus)) >= 0) {
        // Erstes Aufspielen über CNP (n_cnp.c)
    } else if (get) {
        if (strcmp(r, "zustand") == 0) {
            if (strcmp(quelle, "web") == 0) {
                const char *z = n_kern_zustand_web(k);
                nj_text(aus, z, strlen(z));
            } else {
                n_kern_zustand(k, quelle, aus);
            }
            status = 200;
        } else if (strcmp(r, "vertrag") == 0) {
            nj_text(aus, k->v.json, k->v.json_len);
            status = 200;
        } else if (strncmp(r, "absicht/", 8) == 0) {
            const char *s = r + 8;
            char *e;
            long id = strtol(s, &e, 10);
            const na_eintrag_t *x = (*s && e != s && !*e) ? na_finden(k, id) : NULL;
            if (!x) {
                status = fehler(aus, 404, "Absicht nicht gefunden", "nicht_gefunden");
            } else {
                na_eintrag_json(k, x, aus);
                status = 200;
            }
        } else if (strcmp(r, "verlauf") == 0) {
            status = get_verlauf(k, query, aus);
        } else if (strcmp(r, "bezuege") == 0) {
            status = get_bezuege(k, query, aus);
        } else if (strcmp(r, "aufheizungen") == 0) {
            status = get_aufheizungen(k, query, aus);
        } else if (strcmp(r, "tage") == 0) {
            tage_json(k, q_zahl(query, "anzahl", 30, 1, 32), aus);
            status = 200;
        } else if (strcmp(r, "energie") == 0) {
            energie_json(k, aus);
            status = 200;
        } else if (strcmp(r, "plaene") == 0) {
            plaene_antwort(k, aus, true);
            status = 200;
        } else if (strcmp(r, "wartung") == 0) {
            nau_wartung_json(k, aus);
            status = 200;
        } else if (strcmp(r, "mini/mitschnitt") == 0) {   // Mitschnitt des Mini-Displays (Original-OLED), nur Ersatzplatine
            if (!nrk_ersatz(k)) {
                status = 404;
                nj_obj(aus);
                nj_ks(aus, "fehler", "keine Ersatzplatine: kein Mini-Display");
                nj_obj_ende(aus);
            } else {
                uint32_t ab = 0, max = 0;
                const char *q = query ? query : "";
                for (const char *s = q; *s;) {
                    if (strncmp(s, "ab=", 3) == 0) ab = (uint32_t)strtoul(s + 3, NULL, 10);
                    else if (strncmp(s, "max=", 4) == 0) max = (uint32_t)strtoul(s + 4, NULL, 10);
                    const char *e = strchr(s, '&');
                    if (!e) break;
                    s = e + 1;
                }
                n_geraete_mitschnitt_json(k, aus, ab, max);
                status = 200;
            }
        } else if (strcmp(r, "mini/status") == 0 && nrk_ersatz(k)) {
            n_geraete_status_json(k, aus);
            status = 200;
        } else if (strcmp(r, "regeln") == 0) {
            nk_regeln_json(k, aus);
            status = 200;
        } else if (strcmp(r, "uhr") == 0) {
            status = nuhr_api(k, false, NULL, aus);
        } else if (strcmp(r, "system") == 0) {
            system_json(k, aus);
            status = 200;
        } else if (strcmp(r, "wlan/netze") == 0) {
            status = k->pf.wlan_netze ? k->pf.wlan_netze(k->pf.ctx, false, aus)
                                      : fehler(aus, 501, "WLAN-Suche gibt es auf diesem Gerät nicht", "nicht_verfuegbar");
        } else if (strcmp(r, "rohdaten") == 0) {
            rohdaten_json(k, aus);
            status = 200;
        } else if (strcmp(r, "matter") == 0) {
            if (!k->v.matter) {
                status = fehler(aus, 404, "Matter ist nicht eingerichtet", "kein_matter");
            } else {
                nm_info_json(k, aus);
                status = 200;
            }
        } else if (strcmp(r, "journal") == 0) {
            status = get_journal(k, query, aus);
        } else if (strcmp(r, "admin/sicherung") == 0) {
            status = get_sicherung(k, aus);
        } else {
            status = fehler(aus, 404, "unbekannter Pfad", "pfad");
        }
    } else if (post) {
        if (strcmp(r, "absicht") == 0) {
            status = post_absicht(k, b, quelle, aus);
        } else if (strcmp(r, "uhr") == 0) {
            status = nuhr_api(k, true, b, aus);
        } else if (strcmp(r, "marke") == 0) {
            status = post_marke(k, b, aus);
        } else if (strcmp(r, "mini/mitschnitt/loeschen") == 0 && nrk_ersatz(k)) {
            n_geraete_mitschnitt_loeschen();
            nj_obj(aus);
            nj_kb(aus, "ok", true);
            nj_obj_ende(aus);
            status = 200;
        } else if (strcmp(r, "admin/sicherung") == 0) {
            status = post_sicherung(k, b, aus);
        } else if (strcmp(r, "admin/neustart") == 0 && n_kern_belegt(k)) {
            status = fehler(aus, 409, n_kern_belegt(k), "laeuft");
        } else if (strcmp(r, "admin/neustart") == 0) {
            nk_journal(k, "system", "Neustart des ESP angefordert");
            n_kern_daten_sichern(k);   // Bezüge, Tage, Verlauf und Diagnosezähler vor dem Neustart sichern
            k->neustart = true;
            nj_obj(aus);
            nj_kb(aus, "ok", true);
            nj_ks(aus, "text", "ESP startet neu");
            nj_obj_ende(aus);
            status = 200;
        } else if (strcmp(r, "admin/ota") == 0) {
            status = fehler(aus, 501, "OTA kommt später, bis dahin per USB flashen", "nicht_umgesetzt");
        } else if (strcmp(r, "matter") == 0) {
            status = post_matter(k, b, aus);
        } else if (strcmp(r, "wlan") == 0) {
            status = post_wlan(k, b, aus);
        } else if (strcmp(r, "wlan/netze") == 0) {
            status = k->pf.wlan_netze ? k->pf.wlan_netze(k->pf.ctx, true, aus)
                                      : fehler(aus, 501, "WLAN-Suche gibt es auf diesem Gerät nicht", "nicht_verfuegbar");
        } else if (strcmp(r, "sim") == 0) {
            status = fehler(aus, 501, "nur im Simulator", "nur_simulator");
        } else {
            status = fehler(aus, 404, "unbekannter Pfad", "pfad");
        }
    } else if (put) {
        if (strcmp(r, "regeln") == 0) status = put_regeln(k, b, aus);
        else if (strcmp(r, "plaene") == 0) status = put_plaene(k, b, aus);
        else status = fehler(aus, 404, "unbekannter Pfad", "pfad");
    } else {
        status = fehler(aus, 405, "Methode nicht erlaubt", "methode");
    }
    cJSON_Delete(b);
    if (aus->fehler) {
        nj_leeren(aus);
        return fehler(aus, 500, "kein Speicher für die Antwort", "speicher");
    }
    return status;
}
