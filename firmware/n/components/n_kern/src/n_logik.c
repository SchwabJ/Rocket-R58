// Abgeleitete Werte von N (docs/schnittstellen.md §6). C-Übertragung von werkzeuge/simulator/n_logik.py.
// Abweichungen (Speicher auf dem ESP32):
//  - Warmhalten-Stichproben in 10-s-Eimern statt je Schritt (Rand des 2-h-Fensters ±10 s).
//  - Bezugskurve höchstens 300 s (Python 600), 200 Bezüge (Python 1000), 30 Aufheizungen (Python 60).
//  - Tage: die letzten 40 (Python unbegrenzt).
//  - Temperaturen in Aufheiz- und Bezugskurven auf 0,1 °C (die Leitung liefert ganze Grad).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_intern.h"

static const char *const AUS_ZUSTAENDE[] = {"aus", "start", "standby", "eco", NULL};
static const char *const NICHT_LAUFEND[] = {"aus", "start", "standby", NULL};

static bool in(const char *s, const char *const *liste)
{
    if (!s) return false;
    for (int i = 0; liste[i]; i++)
        if (strcmp(s, liste[i]) == 0) return true;
    return false;
}

static bool gleich(const char *a, const char *b)
{
    return a && b && strcmp(a, b) == 0;
}

static bool zahl(const n_wert_t *w, double *z)
{
    if (w->art == NW_ZAHL) {
        *z = w->z;
        return true;
    }
    if (w->art == NW_BOOL) {  // Python: bool ist int
        *z = w->b ? 1 : 0;
        return true;
    }
    return false;
}

static bool ist_wahr(const n_wert_t *w) { return w->art == NW_BOOL && w->b; }
static bool ist_falsch(const n_wert_t *w) { return w->art == NW_BOOL && !w->b; }
static bool wahrheit(const n_wert_t *w)  // Python bool(x)
{
    if (w->art == NW_BOOL) return w->b;
    if (w->art == NW_ZAHL) return w->z != 0;
    if (w->art == NW_TEXT) return w->t[0] != 0;
    return false;
}

static int16_t t10(bool hat, double t)
{
    if (!hat) return NL_KEIN_T;
    double x = rint(t * 10.0);
    if (x > 32767) x = 32767;
    if (x < -32767) x = -32767;
    return (int16_t)x;
}

static void kurve_json(n_json_t *j, const int16_t *k, uint16_t n)
{
    nj_arr(j);
    for (uint16_t i = 0; i < n; i++) {
        if (k[i] == NL_KEIN_T) nj_null(j);
        else nj_zahl(j, k[i] / 10.0);
    }
    nj_arr_ende(j);
}

static void opt_zahl(n_json_t *j, const char *key, double z)
{
    nj_key(j, key);
    if (isnan(z)) nj_null(j);
    else nj_zahl(j, z);
}

// ------------------------------------------------------------------ Leben
void nl_init(nl_t *l)
{
    memset(l, 0, sizeof *l);
    l->letzt_ms = N_KEINE;
    l->zustand_seit_ms = l->ein_flanke_ms = l->gruppe_seit_ms = l->bereit_seit_ms = N_KEINE;
    l->rest_s = INT32_MIN;
    l->fortschritt = NAN;
    l->bereit_um_ms = N_KEINE;
    l->teilung = NAN;
    l->letztes_bezug_ende_ms = N_KEINE;
    l->erholung_nr = -1;
    l->heizt_vorher = -1;
    l->fehler_seit_ms = N_KEINE;
    l->uhr_minute_vorher = -1;
    l->leistung_w = NAN;
    l->bew_neu = true;
    l->bew_dosis = l->g_heute = l->lauf_soll = NAN;
    for (int i = 0; i < 2; i++) {
        l->am_soll[i] = -1;
        l->am_soll_seit_ms[i] = N_KEINE;
        l->soll_vorher[i] = l->ueber_ist[i] = l->ueber_soll[i] = l->wechsel_ist[i] = NAN;
    }
    l->fenster = (nl_probe_t *)calloc(NL_FENSTER, sizeof(nl_probe_t));
}

void nl_frei(nl_t *l)
{
    free(l->fenster);
    free(l->bezuege);
    free(l->aufheizung);
    free(l->aufheizungen);
    l->fenster = NULL;
    l->bezuege = NULL;
    l->aufheizung = NULL;
    l->aufheizungen = NULL;
}

void nl_neu_beginnen(nl_t *l)
{
    nl_frei(l);
    nl_init(l);
}

// Die Werte kommen ab jetzt von einer anderen Software (Trägerplatine). Alles, was aus den bisherigen Messwerten gerade
// läuft, gilt nicht mehr: Zustand, Bereitschaft, laufende Aufheizung, laufender Bezug (ohne Eintrag, sein Ende kennt
// niemand), Warmhalten, Uhr der Maschine, Fehlermeldung. Was schon fertig ist, bleibt: Bezüge, Aufheizungen, Tage, Zähler.
void nl_quelle_gewechselt(nl_t *l)
{
    l->letzt_ms = N_KEINE;
    l->zustand = l->phase = NULL;
    l->zustand_seit_ms = l->ein_flanke_ms = l->gruppe_seit_ms = l->bereit_seit_ms = N_KEINE;
    l->warmstart = l->nach_rueckfall = false;
    l->durch_ms = 0;
    l->f_kopf = l->f_n = 0;
    l->rest_s = INT32_MIN;
    l->fortschritt = l->teilung = NAN;
    l->bereit_um_ms = N_KEINE;
    l->bezug_aktiv = false;
    l->erholung_nr = -1;
    free(l->aufheizung);
    l->aufheizung = NULL;
    l->e_kopf = l->e_n = 0;
    l->heizt_vorher = -1;
    l->fehler_vorher = 0;
    l->fehler_seit_ms = N_KEINE;
    l->uhr_minute_hat = l->uhr_abw_hat = false;
    l->uhr_minute_vorher = -1;
    l->n_meldungen = 0;            // „fehler“ und „uhr“ der bisherigen Software; nl_schritt stellt Geltendes neu ein
    l->leistung_herkunft = NULL;
    l->leistung_w = NAN;
    for (int i = 0; i < 2; i++) {
        l->am_soll[i] = -1;
        l->am_soll_seit_ms[i] = N_KEINE;
        l->unter_soll[i] = l->ueber_gemeldet[i] = false;
        l->soll_vorher[i] = l->ueber_ist[i] = l->ueber_soll[i] = l->wechsel_ist[i] = NAN;
    }
}

// ------------------------------------------------------------------ Tage, Meldungen
static nl_tag_t *tag_von_datum(nl_t *l, const char *d)
{
    for (int i = 0; i < l->n_tage; i++)
        if (strcmp(l->tage[i].datum, d) == 0) return &l->tage[i];
    int platz;
    if (l->n_tage < NL_TAGE) {
        platz = l->n_tage++;
    } else {
        platz = 0;  // ältestes Datum ersetzen
        for (int i = 1; i < NL_TAGE; i++)
            if (strcmp(l->tage[i].datum, l->tage[platz].datum) < 0) platz = i;
    }
    nl_tag_t *t = &l->tage[platz];
    memset(t, 0, sizeof *t);
    n_kopieren(t->datum, sizeof t->datum, d);
    return t;
}

static nl_tag_t *tag(nl_t *l, int64_t ms)
{
    char d[16];
    nz_datum(ms, d, sizeof d);
    return tag_von_datum(l, d);
}

const nl_tag_t *nl_tag_suchen(const nl_t *l, const char *datum)
{
    for (int i = 0; i < l->n_tage; i++)
        if (strcmp(l->tage[i].datum, datum) == 0) return &l->tage[i];
    return NULL;
}

// Nach dem Laden: Die gespeicherte Bezugsliste belegt je Tag eine Untergrenze. Fehlen den Tageswerten Zähler (bis 0.2.0
// überschrieb ein Kaltstart die gespeicherten Tage), werden sie daraus angehoben. Höchstwert statt Addieren: beliebig oft
// wiederholbar. Aufheizungen, Zeiten und Strom stehen nicht in der Liste und bleiben, wie sie sind.
void nl_tage_nachrechnen(nl_t *l, int64_t jetzt_ms)
{
    char heute[16], datum[NL_TAGE][11];
    int32_t zahl[NL_TAGE][4] = {{0}};   // Bezüge, Spülen, Reinigung, Wasser
    int n = 0;
    int32_t bezuege = 0;
    nz_datum(jetzt_ms, heute, sizeof heute);
    for (int i = 0; i < l->b_n; i++) {  // neueste zuerst: über NL_TAGE hinaus fallen die ältesten Tage weg
        const nl_bezug_t *b = nl_bezug_nr(l, i);
        const int art = b->klasse == NLK_BEZUG ? 0 : b->klasse == NLK_SPUELEN ? 1
                        : b->klasse == NLK_REINIGUNG ? 2 : b->klasse == NLK_WASSER ? 3 : -1;
        if (art < 0 || b->start_ms < NSP_UHR_AB_MS) continue;
        if (art == 0) bezuege++;
        char d[16];
        nz_datum(b->start_ms, d, sizeof d);
        int t = 0;
        while (t < n && strcmp(datum[t], d)) t++;
        if (t == n) {
            if (n == NL_TAGE) continue;
            n_kopieren(datum[n++], sizeof datum[0], d);
        }
        zahl[t][art]++;
    }
    for (int i = 0; i < n; i++) {
        nl_tag_t *t = (nl_tag_t *)nl_tag_suchen(l, datum[i]);
        if (!t) {
            if (l->n_tage == NL_TAGE) {     // voll: nur ein älterer Tag weicht
                bool aelter = false;
                for (int j = 0; j < NL_TAGE; j++) aelter = aelter || strcmp(l->tage[j].datum, datum[i]) < 0;
                if (!aelter) continue;
            }
            t = tag_von_datum(l, datum[i]);
            if (strcmp(datum[i], heute) < 0) t->auf_wh = t->bezug_wh = NAN;   // Strom von damals unbekannt
        }
        if (t->bezuege < zahl[i][0]) t->bezuege = zahl[i][0];
        if (t->spuelen < zahl[i][1]) t->spuelen = zahl[i][1];
        if (t->reinigung < zahl[i][2]) t->reinigung = zahl[i][2];
        if (t->wasser < zahl[i][3]) t->wasser = zahl[i][3];
    }
    if (l->gesamt < bezuege) l->gesamt = bezuege;   // „Bezüge gesamt“ stand im selben Satz wie die Tage
}

static void meldung_json(n_json_t *j, const nl_meldung_t *m)
{
    nj_obj(j);
    nj_ks(j, "id", m->id);
    nj_ks(j, "stufe", m->stufe);
    nj_ks(j, "text", m->text);
    nj_ki(j, "seit_ms", m->seit_ms);
    nj_obj_ende(j);
}

static void meldung(n_kern_t *k, const char *id, const char *stufe, const char *text, int64_t ms)
{
    nl_t *l = &k->l;
    nl_meldung_t *alt = NULL;
    for (int i = 0; i < l->n_meldungen; i++)
        if (strcmp(l->meldungen[i].id, id) == 0) alt = &l->meldungen[i];
    if (alt && strcmp(alt->text, text) == 0 && strcmp(alt->stufe, stufe) == 0) return;
    nl_meldung_t *m = alt;
    if (!m) {
        if (l->n_meldungen >= NL_MELDUNGEN) return;
        m = &l->meldungen[l->n_meldungen++];
        n_kopieren(m->id, sizeof m->id, id);
        m->seit_ms = ms;
    }
    n_kopieren(m->stufe, sizeof m->stufe, stufe);
    n_kopieren(m->text, sizeof m->text, text);
    if (!alt) {
        n_json_t j;
        nj_init(&j, 256);
        meldung_json(&j, m);
        nk_ereignis(k, "meldung", j.p);
        nj_frei(&j);
    }
}

static void meldung_weg(nl_t *l, const char *id)
{
    for (int i = 0; i < l->n_meldungen; i++) {
        if (strcmp(l->meldungen[i].id, id) == 0) {
            memmove(&l->meldungen[i], &l->meldungen[i + 1], (size_t)(l->n_meldungen - i - 1) * sizeof(nl_meldung_t));
            l->n_meldungen--;
            return;
        }
    }
}

static void journal(n_kern_t *k, const char *art, const char *text)
{
    nk_journal(k, art, text);
}

// ------------------------------------------------------------------ Auswertungen
const nl_aufheizung_t *nl_aufheizung_nr(const nl_t *l, int i)
{
    if (!l->aufheizungen || i < 0 || i >= l->a_n) return NULL;
    return &l->aufheizungen[(l->a_kopf + l->a_n - 1 - i) % NL_AUFHEIZUNGEN];
}

const nl_bezug_t *nl_bezug_nr(const nl_t *l, int i)
{
    if (!l->bezuege || i < 0 || i >= l->b_n) return NULL;
    return &l->bezuege[(l->b_kopf + l->b_n - 1 - i) % NL_BEZUEGE];
}

int nl_erwartet_s(const nl_t *l, bool kalt)
{
    double summe = 0;
    int n = 0;
    for (int i = 0; i < l->a_n && n < 5; i++) {  // neueste zuerst, höchstens 5
        const nl_aufheizung_t *a = nl_aufheizung_nr(l, i);
        if (a->kalt == kalt && !a->abgebrochen && a->bis_bereit_s >= 0) {
            summe += a->bis_bereit_s;
            n++;
        }
    }
    return n ? (int)rint(summe / n) : -1;
}

int nl_letzte_s(const nl_t *l)
{
    for (int i = 0; i < l->a_n; i++) {
        const nl_aufheizung_t *a = nl_aufheizung_nr(l, i);
        if (!a->abgebrochen && a->bis_bereit_s >= 0) return a->bis_bereit_s;
    }
    return -1;
}

void nl_warmhalten(const nl_t *l, double *w, double *pulse, double *anteil)
{
    double dauer = 0, e = 0, mit_p = 0, h_dauer = 0, h_an = 0, flanken = 0;
    for (int i = 0; i < l->e_n; i++) {
        const nl_eimer_t *b = &l->eimer[(l->e_kopf + i) % NL_WARM_EIMER];
        dauer += b->dt;
        e += b->e;
        mit_p += b->dt_p;
        h_dauer += b->dt_h;
        h_an += b->dt_h_an;
        flanken += b->flanken;
    }
    *w = *pulse = *anteil = NAN;
    if (dauer < 600) return;
    if (mit_p >= 600) *w = e / mit_p;
    if (h_dauer >= 600) {
        *pulse = flanken / (h_dauer / 3600.0);
        *anteil = h_an / h_dauer;
    }
}

const char *nl_klasse_text(uint8_t k)
{
    static const char *const t[] = {"geste", "spuelen", "bezug", "wasser", "reinigung"};
    return k < 5 ? t[k] : "geste";
}

const char *nl_bewertung_text(uint8_t b)
{
    static const char *const t[] = {NULL, "kurz", "ziel", "lang", "warnung"};
    return b < 5 ? t[b] : NULL;
}

static uint8_t klasse_von(n_kern_t *k, double d)
{
    if (d < nk_regel_zahl(k, "bezugsklassen.geste_bis_s", 1)) return NLK_GESTE;
    if (d < nk_regel_zahl(k, "bezugsklassen.spuelen_bis_s", 8)) return NLK_SPUELEN;
    if (d <= nk_regel_zahl(k, "bezugsklassen.bezug_bis_s", 60)) return NLK_BEZUG;
    return NLK_WASSER;
}

// ------------------------------------------------------------------ Shot-Ziel (eine Quelle, siehe n_intern.h)
const char *const NL_ZIEL_ID[NL_ZIEL_WERTE] = {"shot.ziel_von_s", "shot.ziel_bis_s", "shot.warn_ab_s"};
const char *const NL_ZIEL_NAME[NL_ZIEL_WERTE] = {"Ziel von", "Ziel bis", "Zu lang ab"};   // Namen wie in der Oberfläche

static void ziel_regeln(const n_kern_t *k, double r[NL_ZIEL_WERTE])
{
    for (int i = 0; i < NL_ZIEL_WERTE; i++) r[i] = nk_regel_zahl(k, NL_ZIEL_ID[i], NAN);
}

bool nl_ziel_passt(const double w[NL_ZIEL_WERTE])
{
    for (int a = 0; a < NL_ZIEL_WERTE; a++)
        for (int b = a + 1; b < NL_ZIEL_WERTE; b++)
            if (!isnan(w[a]) && !isnan(w[b]) && w[a] >= w[b]) return false;
    return true;
}

bool nl_ziel_schritt(double w[NL_ZIEL_WERTE], int feld, int richtung, const double bereich[NL_ZIEL_WERTE][2], uint8_t *mit,
                     int *grenze)
{
    double neu[NL_ZIEL_WERTE];
    memcpy(neu, w, sizeof neu);
    *mit = 0;
    *grenze = -1;
    if (isnan(neu[feld])) return false;
    neu[feld] += richtung;
    for (int i = feld, p = -1; i >= 0 && i < NL_ZIEL_WERTE; i += richtung) {
        if (isnan(neu[i])) continue;
        if (p >= 0) {
            if ((neu[i] - neu[p]) * richtung > 0) break;   // Abstand reicht, dahinter ändert sich nichts
            neu[i] = neu[p] + richtung;
            *mit |= (uint8_t)(1u << i);
        }
        if (neu[i] < bereich[i][0] || neu[i] > bereich[i][1]) {
            *mit = 0;
            *grenze = i;
            return false;
        }
        p = i;
    }
    memcpy(w, neu, sizeof neu);
    return true;
}

// Ziel des Rezepts (rezept 0 = keins), sonst die Regeln. Ein Ziel braucht von und bis; „zu lang ab“ ist freiwillig und kommt
// immer aus der Regel. Fehlt es oder liegt es nicht hinter bis, ist alles nach dem Fenster „lang“.
bool nl_ziel(const n_kern_t *k, uint32_t rezept, nl_ziel_t *z)
{
    double r[NL_ZIEL_WERTE];
    ziel_regeln(k, r);
    const nrz_rezept_t *x = nrz_rezept(k, rezept);
    z->rezept = 0;
    if (x && x->von && x->bis >= x->von) {
        r[0] = x->von;
        r[1] = x->bis;
        z->rezept = x->id;
    }
    z->von = r[0];
    z->bis = r[1];
    z->warn = isnan(r[2]) || r[2] <= r[1] ? INFINITY : r[2];
    return !isnan(r[0]) && !isnan(r[1]);
}

uint32_t nl_rezept_jetzt(const n_kern_t *k, uint32_t rezept) { return k->rz.ziel_hand && rezept == k->rz.aktiv ? 0 : rezept; }

void nl_letzter_festhalten(n_kern_t *k)
{
    nl_t *l = &k->l;
    if (!l->letzter_da || l->letzter_fest) return;
    nl_ziel_t z;
    l->fest_gilt = nl_ziel(k, l->letzter_rezept, &z);
    l->fest_von = z.von;
    l->fest_bis = z.bis;
    l->fest_warn = z.warn;
    l->fest_rezept = z.rezept;
    l->letzter_fest = true;
}

long nl_sekunden(double dauer_s) { return (long)(dauer_s + 1e-6); }   // wie beide Displays: abgeschnitten

uint8_t nl_bewertung(const n_kern_t *k, uint32_t rezept, double d)
{
    nl_ziel_t z;
    if (!nl_ziel(k, rezept, &z)) return NLB_KEINE;
    d = (double)nl_sekunden(d);          // das Urteil gilt für die Zahl, die die Displays zeigen
    if (d < z.von) return NLB_KURZ;
    if (d <= z.bis) return NLB_ZIEL;
    return d < z.warn ? NLB_LANG : NLB_WARNUNG;
}

static void ziel_objekt(const n_kern_t *k, bool da, uint32_t rezept, const nl_ziel_t *fest, n_json_t *j)
{
    nl_ziel_t z;
    if (fest) z = *fest;
    if (!da || (!fest && !nl_ziel(k, rezept, &z))) {
        nj_null(j);
        return;
    }
    nj_obj(j);
    nj_kz(j, "von_s", z.von);
    nj_kz(j, "bis_s", z.bis);
    if (isinf(z.warn)) nj_kn(j, "zu_lang_ab_s");
    else nj_kz(j, "zu_lang_ab_s", z.warn);
    if (z.rezept) nj_ki(j, "rezept_id", z.rezept);
    else nj_kn(j, "rezept_id");
    nj_obj_ende(j);
}

// jetzt: im laufenden Bezug das Ziel mit dem Rezept vom Start (danach wird er bewertet), sonst mit dem aktiven Rezept.
// letzter: das Ziel, nach dem der letzte Shot bewertet ist. null = kein Ziel bzw. kein Shot. Liest den Flash nicht: Vor dem
// ersten Schritt sind die Rezepte noch nicht geladen, dann gelten die Regeln.
void nl_ziel_json(const n_kern_t *k, n_json_t *j)
{
    const nl_t *l = &k->l;
    nj_obj(j);
    nj_key(j, "jetzt");
    ziel_objekt(k, true, nl_rezept_jetzt(k, l->bezug_aktiv ? l->lauf_rezept : k->rz.aktiv), NULL, j);
    nj_key(j, "letzter");
    const nl_ziel_t fest = {.von = l->fest_von, .bis = l->fest_bis, .warn = l->fest_warn, .rezept = l->fest_rezept};
    ziel_objekt(k, l->letzter_da && (!l->letzter_fest || l->fest_gilt), l->letzter_rezept, l->letzter_fest ? &fest : NULL, j);
    nj_obj_ende(j);
}

static bool gleich_nan(double a, double b) { return (isnan(a) && isnan(b)) || a == b; }

// Bewertung gespeicherter Bezüge und Kaffee heute in g (n_rezepte.c), wenn sich etwas geändert hat: Zielfenster oder
// Dosis der Regeln, Tag, Bezüge geladen oder beendet, Rezepte oder Logbuch geändert
static void bewertungen_pruefen(n_kern_t *k, int64_t ms)
{
    nl_t *l = &k->l;
    double r[NL_ZIEL_WERTE];
    ziel_regeln(k, r);
    double dosis = nk_regel_zahl(k, "shot.dosis_doppelt_g", NAN);
    char heute[16];
    nz_datum(ms, heute, sizeof heute);
    if (!l->bew_neu && gleich_nan(r[0], l->bew_regeln[0]) && gleich_nan(r[1], l->bew_regeln[1]) &&
        gleich_nan(r[2], l->bew_regeln[2]) && gleich_nan(dosis, l->bew_dosis) && strcmp(heute, l->bew_datum) == 0)
        return;
    l->bew_neu = false;
    memcpy(l->bew_regeln, r, sizeof r);
    l->bew_dosis = dosis;
    n_kopieren(l->bew_datum, sizeof l->bew_datum, heute);
    nrz_bewerten(k, heute);
}

void nl_bezug_json(const nl_bezug_t *b, n_json_t *j, bool kurve)
{
    nj_obj(j);
    nj_ki(j, "nr", b->nr);
    nj_ki(j, "start_ms", b->start_ms);
    nj_kz(j, "dauer_s", b->dauer_s);
    nj_ks(j, "klasse", nl_klasse_text(b->klasse));
    opt_zahl(j, "kaffee_start", b->kaffee_start);
    opt_zahl(j, "kaffee_min", b->kaffee_min);
    if (kurve) opt_zahl(j, "dampf_start", b->dampf_start);
    nj_ks(j, "bewertung", nl_bewertung_text(b->bewertung));
    nj_key(j, "erholung_s");
    if (b->erholung_s < 0) nj_null(j);
    else nj_int(j, b->erholung_s);
    nj_kb(j, "unter_soll", b->unter_soll);
    if (kurve) {
        nj_key(j, "kurve_kaffee");
        kurve_json(j, b->kurve, b->n_kurve);
    }
    nj_obj_ende(j);
}

const nl_bezug_t *nl_letzter_bezug(const nl_t *l)
{
    for (int i = 0; i < l->b_n; i++) {
        const nl_bezug_t *b = nl_bezug_nr(l, i);
        if (b->klasse != NLK_GESTE) return b;
    }
    return NULL;
}

void nl_letzter_bezug_json(const nl_t *l, n_json_t *j)
{
    const nl_bezug_t *b = nl_letzter_bezug(l);
    if (b) nl_bezug_json(b, j, false);
    else nj_null(j);
}

// Die letzten n Bezüge der Klasse „bezug“: Positionen im Ring, neueste zuerst; Anzahl zurück
static int bezuege_klasse_bezug(const nl_t *l, int n, int *pos)
{
    int m = 0;
    for (int i = 0; i < l->b_n && m < n; i++)
        if (nl_bezug_nr(l, i)->klasse == NLK_BEZUG) pos[m++] = i;
    return m;
}

void nl_letzte_bezuege_json(const nl_t *l, n_json_t *j)
{
    int pos[LETZTE_BEZUEGE];
    int m = bezuege_klasse_bezug(l, LETZTE_BEZUEGE, pos);
    if (!m) {
        nj_null(j);
        return;
    }
    nj_arr(j);
    for (int i = m - 1; i >= 0; i--) {  // älteste zuerst
        const nl_bezug_t *b = nl_bezug_nr(l, pos[i]);
        nj_obj(j);
        nj_kz(j, "dauer_s", b->dauer_s);
        nj_ks(j, "urteil", nl_bewertung_text(b->bewertung));
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
}

void nl_aufheizung_json(const nl_aufheizung_t *a, n_json_t *j, bool laufend)
{
    (void)laufend;
    nj_obj(j);
    nj_ki(j, "start_ms", a->start_ms);
    nj_ks(j, "art", a->kalt ? "kalt" : "warm");
    opt_zahl(j, "start_temp", a->start_temp);
    nj_key(j, "bis_z_s");
    if (a->bis_z_s < 0) nj_null(j);
    else nj_int(j, a->bis_z_s);
    nj_key(j, "bis_bereit_s");
    if (a->bis_bereit_s < 0) nj_null(j);
    else nj_int(j, a->bis_bereit_s);
    nj_kb(j, "abgebrochen", a->abgebrochen);
    nj_ki(j, "schritt_ms", 5000);
    nj_key(j, "kaffee");
    kurve_json(j, a->kaffee, a->n);
    nj_key(j, "dampf");
    kurve_json(j, a->dampf, a->n);
    nj_kz(j, "energie_wh", a->energie_wh);
    opt_zahl(j, "energie_bis_z_wh", a->energie_bis_z_wh);
    nj_obj_ende(j);
}

void nl_tageswerte_json(const nl_t *l, const char *datum, double dosis, n_json_t *j, const bool *ok)
{
    nl_tag_t leer;
    const nl_tag_t *t = nl_tag_suchen(l, datum);
    if (!t) {
        memset(&leer, 0, sizeof leer);
        t = &leer;
    }
    // ok[]: Bindung an Vertragswerte (TAGE_BINDUNG); false → null
    nj_obj(j);
    nj_ks(j, "datum", datum);
    nj_key(j, "bezuege");
    if (ok[0]) nj_int(j, t->bezuege); else nj_null(j);
    nj_key(j, "spuelen");
    if (ok[1]) nj_int(j, t->spuelen); else nj_null(j);
    nj_key(j, "reinigung");
    if (ok[2]) nj_int(j, t->reinigung); else nj_null(j);
    nj_key(j, "kaffee_g");
    if (ok[3] && !isnan(dosis)) nj_int(j, (int64_t)rint(t->bezuege * dosis)); else nj_null(j);   // Dosis nicht gesetzt: null
    nj_key(j, "laufzeit_min");
    if (ok[4]) nj_int(j, (int64_t)rint(t->laufzeit_s / 60.0)); else nj_null(j);
    nj_key(j, "bereit_min");
    if (ok[5]) nj_int(j, (int64_t)rint(t->bereit_s / 60.0)); else nj_null(j);
    nj_key(j, "aufheizungen");
    if (ok[6]) nj_int(j, t->aufheizungen); else nj_null(j);
    nj_key(j, "aufwaermzeit_min");
    if (ok[7] && t->aufheizungen) nj_rund(j, t->aufwaerm_summe_s / t->aufheizungen / 60.0, 1);
    else nj_null(j);
    nj_key(j, "energie_kwh");
    if (ok[8] && t->energie_bekannt) nj_rund(j, t->energie_wh / 1000.0, 2);
    else nj_null(j);
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Teile
// Restminuten fürs Display und die App, ohne Zappeln: fallend sofort, steigend erst, wenn die Schätzung 30 s lang
// mindestens 2 min höher liegt
void nl_noch_min(uint8_t *min, int64_t *hoch_seit_ms, int32_t rest_s, int64_t ms)
{
    const int roh = rest_s <= 60 ? 1 : rest_s > 99 * 60 ? 99 : (rest_s + 59) / 60;
    if (!*min || roh <= *min) {
        *min = (uint8_t)roh;
    } else if (roh >= *min + 2) {
        if (*hoch_seit_ms == INT64_MIN) {
            *hoch_seit_ms = ms;
            return;
        }
        if (ms - *hoch_seit_ms < 30000) return;
        *min = (uint8_t)roh;
    }
    *hoch_seit_ms = INT64_MIN;
}

static void bereit(nl_t *l, int64_t ms)
{
    l->phase = "bereit";
    l->durch_ms = 0;
    l->bereit_seit_ms = ms;
    l->gruppe_seit_ms = N_KEINE;
}

// Ein eingeschalteter Kessel liegt über seinem Soll und keiner darunter (nur eigene Software, die immer misst): Die Phase heißt
// „kuehlt“ und zählt weder als Aufheizen noch zum Durchwärmen. Danach geht es weiter wie vorher, wer bereit war, ist es wieder
#define KUEHLT_AB_K 3.0     // so weit über dem Soll beginnt es (Überschwingen beim Heizen bleibt darunter)
#define KUEHLT_BIS_K 1.0    // und bis hier: Die Hauptplatine meldet ab 1,5 K wieder „Bereit“

// Darunter heißt beim Aufheizen: unter Z. War er schon warm, zählt dieselbe Grenze wie beim Rückfall (Dampf ziehen ist kein
// Heizen auf ein neues Soll, sonst hieße die Maschine mit viel zu heißem Kaffeekessel „bereit“)
static bool kuehlt_ab(const nl_t *l, int n, const double *t, const double *z, double z_off, double rueckfall)
{
    const bool schon = gleich(l->phase, "kuehlt");
    bool darueber = false;
    for (int i = 0; i < n; i++) {
        if (t[i] < z[i] - (gleich(l->phase, "aufheizen") ? 0.0 : rueckfall)) return false;
        if (t[i] > z[i] - z_off + (schon ? KUEHLT_BIS_K : KUEHLT_AB_K)) darueber = true;
    }
    return darueber;
}

static void kuehlen(n_kern_t *k, int64_t ms, bool kuehlt, int n, const double *t, const double *z)
{
    nl_t *l = &k->l;
    const bool schon = gleich(l->phase, "kuehlt");
    nl_aufheizung_t *a = l->aufheizung;
    if (schon && a) {   // die Kühlzeit ist kein Aufheizen: Uhr und Proben der laufenden Aufheizung stehen
        a->start_ms += ms - l->kuehlt_ms;
        a->naechste_ms += ms - l->kuehlt_ms;
    }
    l->kuehlt_ms = ms;
    if (kuehlt == schon) return;
    if (kuehlt) {
        if (gleich(l->phase, "gruppe")) l->durch_ms = ms - l->gruppe_seit_ms;
        l->vor_kuehlen = l->phase;
        l->kuehlt_wh = a ? a->energie_wh : 0.0;
        l->phase = "kuehlt";
        l->bereit_seit_ms = l->gruppe_seit_ms = N_KEINE;
        return;
    }
    if (a) a->energie_wh = l->kuehlt_wh;
    l->phase = "aufheizen";
    if (!gleich(l->vor_kuehlen, "bereit")) return;
    const double grenze = nk_regel_zahl(k, "bereitschaft.rueckfall_k", 3);
    for (int i = 0; i < n; i++)
        if (t[i] < z[i] - grenze) {
            l->nach_rueckfall = true;
            return;
        }
    bereit(l, ms);
}
static bool steigung(const nl_t *l, int name, int64_t ms, double *st)
{
    if (!l->f_n) return false;
    const nl_probe_t *alt = NULL;
    for (int i = 0; i < l->f_n; i++) {
        const nl_probe_t *p = &l->fenster[(l->f_kopf + i) % NL_FENSTER];
        if (ms - p->ms <= 120000 && (p->hat & (1 << name))) {
            alt = p;
            break;
        }
    }
    if (!alt) return false;
    const nl_probe_t *neu = &l->fenster[(l->f_kopf + l->f_n - 1) % NL_FENSTER];
    double spanne = (double)(neu->ms - alt->ms) / 1000.0;
    if (spanne < 60 || !(neu->hat & (1 << name))) return false;
    *st = ((double)neu->t[name] - (double)alt->t[name]) / spanne;
    return true;
}

static void aufheizung_ende(n_kern_t *k, int64_t ms, bool abgebrochen)
{
    nl_t *l = &k->l;
    nl_aufheizung_t *a = l->aufheizung;
    l->aufheizung = NULL;
    if (!a) return;
    a->abgebrochen = abgebrochen;
    if (!abgebrochen && (a->bis_bereit_s < 0 ? 0 : a->bis_bereit_s) < 10) {
        free(a);  // kein echtes Aufheizen (Kessel waren schon warm)
        return;
    }
    a->energie_wh = n_runden(a->energie_wh, 1);
    if (!l->aufheizungen) l->aufheizungen = (nl_aufheizung_t *)calloc(NL_AUFHEIZUNGEN, sizeof(nl_aufheizung_t));
    if (l->aufheizungen) {
        uint16_t pos = (uint16_t)((l->a_kopf + l->a_n) % NL_AUFHEIZUNGEN);
        if (l->a_n < NL_AUFHEIZUNGEN) l->a_n++;
        else l->a_kopf = (uint16_t)((l->a_kopf + 1) % NL_AUFHEIZUNGEN);
        l->aufheizungen[pos] = *a;
        l->geaendert |= NL_GEAENDERT_AUFHEIZUNGEN;
    }
    char text[96], d[32];
    if (!abgebrochen) {
        nl_tag_t *t = tag(l, ms);
        t->aufheizungen++;
        t->aufwaerm_summe_s += a->bis_bereit_s;
        nz_dauer_text(a->bis_bereit_s, d, sizeof d);
        snprintf(text, sizeof text, "Bereit nach %s (%s)", d, a->kalt ? "kalt" : "warm");
        journal(k, "aufheizen", text);
    } else {
        journal(k, "aufheizen", "Aufheizen abgebrochen");
    }
    free(a);
}

static void reinigung(n_kern_t *k, int64_t ms)
{
    nl_t *l = &k->l;
    int n = 0;
    for (int i = 0; i < l->b_n; i++) {
        const nl_bezug_t *b = nl_bezug_nr(l, i);
        if (ms - b->start_ms <= 180000 && b->dauer_s >= 5.0 && b->dauer_s <= 15.0) n++;
    }
    if (n < 3) return;
    for (int i = 0; i < l->b_n; i++) {
        nl_bezug_t *b = (nl_bezug_t *)nl_bezug_nr(l, i);
        if (!(ms - b->start_ms <= 180000 && b->dauer_s >= 5.0 && b->dauer_s <= 15.0)) continue;
        if (b->klasse == NLK_REINIGUNG) continue;
        nl_tag_t *t = tag(l, b->start_ms);
        if (b->klasse == NLK_BEZUG) {
            t->bezuege--;
            l->gesamt--;
            nrz_bezug_umgedeutet(k, b->nr);   // Logbuch: Eintrag ohne Ergänzungen fällt weg
        } else if (b->klasse == NLK_SPUELEN) {
            t->spuelen--;
        }
        t->reinigung++;
        b->klasse = NLK_REINIGUNG;
        b->bewertung = NLB_KEINE;
    }
}

static void bezug_schritt(n_kern_t *k, int64_t ms, const n_wert_t *laeuft, const n_wert_t *dauer, bool h_tk, double tk,
                          bool h_td, double td, bool h_sk, double sk)
{
    nl_t *l = &k->l;
    double dz;
    bool h_dauer = zahl(dauer, &dz);
    const bool vorbrueht = k->rg && n_regel_vorbrueht(k->rg);
    if (ist_wahr(laeuft) && !l->bezug_aktiv) {
        l->erholung_nr = -1;
        l->bezug_aktiv = true;
        memset(&l->lauf, 0, sizeof l->lauf);
        l->lauf.start_ms = l->lauf_hebel_ms = ms;
        l->lauf_vorbrueht = l->lauf_je_vorbrueht = vorbrueht;
        if (l->reinigung_an) l->lauf.klasse = NLK_REINIGUNG;   // geführtes Rückspülen am Display
        l->lauf.kurve[0] = t10(h_tk, tk);
        l->lauf.n_kurve = 1;
        l->lauf.kaffee_start = l->lauf.kaffee_min = h_tk ? tk : NAN;
        l->lauf.dampf_start = h_td ? td : NAN;
        l->lauf.unter_soll = l->unter_soll[0];
        // Rezept und Kaffee-Soll beim Start: ein Wechsel während des Bezugs verfälscht nichts
        const nrz_rezept_t *rz = nrz_aktiv(k);
        l->lauf_rezept = rz ? rz->id : 0;
        l->lauf_soll = h_sk ? sk : NAN;
        l->lauf_vorbr = nrz_vorbr_jetzt(k);
        l->lauf_dauer_max = h_dauer ? dz : NAN;
        l->lauf_naechste_ms = ms + 1000;
        n_json_t j;
        nj_init(&j, 160);
        nj_obj(&j);
        nj_ks(&j, "phase", "start");
        nj_key(&j, "bezug");
        nj_obj(&j);
        nj_ki(&j, "start_ms", ms);
        opt_zahl(&j, "kaffee_start", l->lauf.kaffee_start);
        opt_zahl(&j, "dampf_start", l->lauf.dampf_start);
        nj_obj_ende(&j);
        nj_obj_ende(&j);
        nk_ereignis(k, "bezug", j.p);
        nj_frei(&j);
        return;
    }
    if (l->bezug_aktiv && ist_wahr(laeuft)) {
        nl_bezug_t *b = &l->lauf;
        l->lauf_vorbrueht = vorbrueht;
        if (vorbrueht) {   // Zeit und Kurve beginnen erst nach der Pause
            l->lauf_je_vorbrueht = true;
            b->start_ms = ms;
            b->kurve[0] = t10(h_tk, tk);
            b->n_kurve = 1;
            l->lauf_naechste_ms = ms + 1000;
        }
        while (ms >= l->lauf_naechste_ms && b->n_kurve < NL_KURVE) {
            b->kurve[b->n_kurve++] = t10(h_tk, tk);
            l->lauf_naechste_ms += 1000;
        }
        if (h_tk && (isnan(b->kaffee_min) || tk < b->kaffee_min)) b->kaffee_min = tk;
        if (l->unter_soll[0]) b->unter_soll = true;
        if (h_dauer) l->lauf_dauer_max = isnan(l->lauf_dauer_max) ? dz : fmax(l->lauf_dauer_max, dz);
        return;
    }
    if (l->bezug_aktiv && !ist_wahr(laeuft)) {
        nl_bezug_t b = l->lauf;
        l->bezug_aktiv = false;
        double d;
        if (l->lauf_je_vorbrueht && b.klasse == NLK_REINIGUNG) d = n_runden((double)(ms - l->lauf_hebel_ms) / 1000.0, 1);   // Rückspülen zählt ab Hebel
        else if (!isnan(l->lauf_dauer_max) && l->lauf_dauer_max > 0) d = l->lauf_dauer_max;
        else if (l->lauf_vorbrueht) d = 0;   // Hebel im Vorbrühen wieder unten: kein Shot
        else d = n_runden((double)(ms - b.start_ms) / 1000.0, 1);
        l->nr++;
        b.nr = l->nr;
        b.dauer_s = d;
        // Von der Anleitung gekennzeichnet; ganz kurz oder lang ist es kein Durchgang und zählt wie sonst
        if (b.klasse != NLK_REINIGUNG || d < 5.0 || d > 20.0) b.klasse = klasse_von(k, d);
        b.bewertung = b.klasse == NLK_BEZUG ? nl_bewertung_hand(nl_bewertung(k, nl_rezept_jetzt(k, l->lauf_rezept), d), nwk_vorzeitig(k)) : NLB_KEINE;
        if (b.klasse == NLK_BEZUG) {
            l->letzter_fest = false;
            if (nl_rezept_jetzt(k, l->lauf_rezept) != l->lauf_rezept) {   // Fenster von Hand: danach bewertet, so bleibt es
                l->letzter_da = true;
                l->letzter_rezept = 0;
                nl_letzter_festhalten(k);
            }
        }
        b.erholung_s = -1;
        if (!l->bezuege) l->bezuege = (nl_bezug_t *)calloc(NL_BEZUEGE, sizeof(nl_bezug_t));
        nl_bezug_t *e = NULL;
        if (l->bezuege) {
            uint16_t pos = (uint16_t)((l->b_kopf + l->b_n) % NL_BEZUEGE);
            if (l->b_n < NL_BEZUEGE) l->b_n++;
            else l->b_kopf = (uint16_t)((l->b_kopf + 1) % NL_BEZUEGE);
            l->bezuege[pos] = b;
            e = &l->bezuege[pos];
        }
        l->letztes_bezug_ende_ms = ms;
        // Erholung nur, wenn die Temperatur beim Bezug sichtbar unter das Soll fiel (sonst meldet die Maschine das Soll)
        l->erholung_nr = b.klasse != NLK_GESTE && b.unter_soll ? b.nr : -1;
        nl_tag_t *t = tag(l, b.start_ms);
        if (b.klasse == NLK_BEZUG) {
            t->bezuege++;
            l->gesamt++;
        } else if (b.klasse == NLK_SPUELEN) {
            t->spuelen++;
        } else if (b.klasse == NLK_WASSER) {
            t->wasser++;
        } else if (b.klasse == NLK_REINIGUNG) {
            t->reinigung++;
        }
        reinigung(k, ms);
        l->geaendert |= NL_GEAENDERT_BEZUEGE;
        const nl_bezug_t *x = e ? e : &b;
        // Logbuch: jeder Bezug (Klasse bezug, auch nach der Reinigungserkennung) mit Rezept und Soll vom Start
        if (x->klasse == NLK_BEZUG) {
            nrz_vorbr_merken(k, (uint32_t)x->nr, l->lauf_vorbr);
            nrz_bezug_fertig(k, x, l->lauf_rezept, l->lauf_soll);
        }
        l->bew_neu = true;
        n_json_t j;
        nj_init(&j, 1024);
        nj_obj(&j);
        nj_ks(&j, "phase", "ende");
        nj_key(&j, "bezug");
        nl_bezug_json(x, &j, true);
        nj_obj_ende(&j);
        nk_ereignis(k, "bezug", j.p);
        nj_frei(&j);
        if (x->klasse != NLK_GESTE) {
            static const char *const namen[] = {"geste", "Spülen", "Bezug", "Wasser", "Reinigung"};
            char text[64];
            snprintf(text, sizeof text, "%s %.0f s", namen[x->klasse], d);
            journal(k, "bezug", text);
        }
    }
}

static bool uhr_lesen(n_kern_t *k, struct tm *u)
{
    uint16_t mi, h, d, mo, j;
    if (!nr_wort(&k->roh, 0x1019, &mi) || !nr_wort(&k->roh, 0x101A, &h) || !nr_wort(&k->roh, 0x101B, &d) ||
        !nr_wort(&k->roh, 0x101C, &mo) || !nr_wort(&k->roh, 0x101D, &j))
        return false;
    int vmi = mi - 100, vh = h - 100, vd = d - 100, vmo = mo - 100, vj = j + 2000;
    if (vmi < 0 || vmi > 59 || vh < 0 || vh > 23 || !nz_datum_gueltig(vj, vmo, vd)) return false;
    memset(u, 0, sizeof *u);
    u->tm_year = vj - 1900;
    u->tm_mon = vmo - 1;
    u->tm_mday = vd;
    u->tm_hour = vh;
    u->tm_min = vmi;
    return true;
}

// n_logik.py _am_soll: true = Ist ist das bekannte Soll (die Maschine meldet dann das Soll, keine Messung),
// false = Ist < Soll, None = unbekannt. Ist > Soll ist nicht belegt: false, einmal je Kessel ins Journal.
static void am_soll_schritt(n_kern_t *k, int64_t ms, int i, bool h_ist, double ist, bool h_soll, double soll)
{
    nl_t *l = &k->l;
    const double vorher = l->soll_vorher[i];
    l->soll_vorher[i] = h_soll ? soll : NAN;
    const double wechsel = l->wechsel_ist[i];
    l->wechsel_ist[i] = NAN;
    int8_t wert = -1;
    bool ueber = false;
    if (h_ist && h_soll) {
        // Nach einem Sollwechsel kommt der neue Wert von VP 1011/1012 erst mit dem nächsten Takt der Maschine
        // (gemessen). Steht er noch auf dem alten Soll, ist offen, ob gemessen: None.
        const bool gewechselt = !isnan(vorher) && fabs(vorher - soll) >= 0.05;
        if (k->rg) {   // eigene Software misst immer, auch wenn der Wert genau das Soll trifft, und schwingt um das Soll
            wert = 0;
        } else if (fabs(ist - soll) < 0.05) {
            wert = 1;
        } else if ((gewechselt && fabs(ist - vorher) < 0.05) || (!isnan(wechsel) && fabs(ist - wechsel) < 0.05)) {
            wert = -1;
            l->wechsel_ist[i] = ist;
        } else {
            wert = 0;
            if (ist > soll) {
                ueber = true;
                if (!isnan(l->ueber_soll[i]) && l->ueber_soll[i] == soll && !l->ueber_gemeldet[i]) {
                    l->ueber_gemeldet[i] = true;
                    char t[80];
                    snprintf(t, sizeof t, "%s: Ist über Soll (%g > %g °C)", i == 0 ? "Kaffee" : "Dampf", ist, soll);
                    journal(k, "kessel", t);
                }
            }
        }
    }
    l->ueber_ist[i] = ueber ? ist : NAN;
    l->ueber_soll[i] = ueber ? soll : NAN;
    if (wert == 1 && l->am_soll[i] != 1) l->am_soll_seit_ms[i] = ms;
    else if (wert != 1) l->am_soll_seit_ms[i] = N_KEINE;
    l->am_soll[i] = wert;
    l->unter_soll[i] = wert == 0 && ist < soll;
}

// ------------------------------------------------------------------ Schritt
void nl_schritt(n_kern_t *k, int64_t ms, const n_wert_t *e, const char *verbindung, n_wert_t *aus)
{
    nl_t *l = &k->l;
    double dt = 0.0;
    if (l->letzt_ms != N_KEINE) dt = fmax(0.0, fmin(120.0, (double)(ms - l->letzt_ms) / 1000.0));
    l->letzt_ms = ms;
    double tk = 0, td = 0, sk = 0, sd = 0, fnr = 0;
    bool h_tk = zahl(&e[RP_W_KESSEL_KAFFEE_IST], &tk), h_td = zahl(&e[RP_W_KESSEL_DAMPF_IST], &td);
    bool h_sk = zahl(&e[RP_W_KESSEL_KAFFEE_SOLL], &sk), h_sd = zahl(&e[RP_W_KESSEL_DAMPF_SOLL], &sd);
    const n_wert_t *dampf_an = &e[RP_W_KESSEL_DAMPF_AN];
    const n_wert_t *laeuft = &e[RP_W_BEZUG_LAEUFT];
    bool h_fnr = zahl(&e[RP_W_FEHLER_NUMMER], &fnr);

    // 0. Am Soll
    am_soll_schritt(k, ms, 0, h_tk, tk, h_sk, sk);
    am_soll_schritt(k, ms, 1, h_td, td, h_sd, sd);

    // 1. Zustandsautomat, Schritte 1–6
    const char *basis = NULL;
    if (gleich(verbindung, "still")) basis = "aus";
    else if (gleich(verbindung, "start")) basis = "start";
    else if (h_fnr && fnr > 0) basis = "fehler";
    else if (ist_wahr(&e[RP_W_MASCHINE_STANDBY])) basis = "standby";
    else if (ist_wahr(&e[RP_W_ECO_AN])) basis = "eco";
    else if (ist_wahr(laeuft)) basis = "bezug";

    const char *vorher = l->zustand;
    bool laeuft_jetzt = !in(basis, NICHT_LAUFEND);
    bool ein_flanke = (vorher == NULL || in(vorher, AUS_ZUSTAENDE)) && !in(basis, AUS_ZUSTAENDE);

    double z_off = nk_regel_zahl(k, "bereitschaft.z_offset_k", -1);
    int n_kessel = 0;
    int kname[2];
    double kt[2], kz[2];
    if (h_tk && h_sk) {
        kname[n_kessel] = 0;
        kt[n_kessel] = tk;
        kz[n_kessel] = sk + z_off;
        n_kessel++;
    }
    // Ohne Kaffee-Soll (Einstieg mitten im Betrieb, nichts gemerkt) keine Bereitschaftsschätzung: kein Ersatzwert
    if (!ist_falsch(dampf_an) && h_td && h_sd) {
        kname[n_kessel] = 1;
        kt[n_kessel] = td;
        kz[n_kessel] = sd + z_off;
        n_kessel++;
    }

    double warm_ab = nk_regel_zahl(k, "bereitschaft.warm_ab_c", WARMSTART_AB_C);
    if (ein_flanke) {
        l->ein_flanke_ms = ms;
        l->warmstart = h_tk && tk > warm_ab;
        l->nach_rueckfall = false;
        l->durch_ms = 0;
        l->phase = "aufheizen";
        l->gruppe_seit_ms = l->bereit_seit_ms = N_KEINE;
        l->f_n = 0;
        bool unter = false;
        for (int i = 0; i < n_kessel; i++)
            if (kt[i] < kz[i]) unter = true;
        if (n_kessel && unter) {
            bool kalt = (!h_tk || tk <= warm_ab) && (!h_td || td <= warm_ab);
            if (!l->aufheizung) l->aufheizung = (nl_aufheizung_t *)malloc(sizeof(nl_aufheizung_t));
            nl_aufheizung_t *a = l->aufheizung;
            if (a) {
                memset(a, 0, offsetof(nl_aufheizung_t, kaffee));
                a->start_ms = ms;
                a->kalt = kalt;
                a->start_temp = h_tk ? tk : NAN;
                a->bis_z_s = a->bis_bereit_s = -1;
                a->kaffee[0] = t10(h_tk, tk);
                a->dampf[0] = t10(h_td, td);
                a->n = 1;
                a->naechste_ms = ms + 5000;
                a->energie_wh = 0.0;
                a->energie_bis_z_wh = NAN;
            }
        }
    }

    // 2. Bereitschaft
    if (!laeuft_jetzt) {
        l->phase = "aus";
        l->bereit_seit_ms = l->gruppe_seit_ms = N_KEINE;
        l->durch_ms = 0;
        l->f_n = 0;
    } else if (!n_kessel) {
        l->phase = NULL;
    } else {
        if (l->phase == NULL || gleich(l->phase, "aus")) l->phase = "aufheizen";
        // NL_FENSTER_ABSTAND_MS > 0: höchstens eine Probe je Abstand, damit das Fenster klein bleibt
        bool zu_dicht = NL_FENSTER_ABSTAND_MS > 0 && l->f_n &&
                        ms - l->fenster[(l->f_kopf + l->f_n - 1) % NL_FENSTER].ms < NL_FENSTER_ABSTAND_MS;
        if (l->fenster && !zu_dicht) {
            if (l->f_n == NL_FENSTER) {
                l->f_kopf = (uint16_t)((l->f_kopf + 1) % NL_FENSTER);
                l->f_n--;
            }
            nl_probe_t *p = &l->fenster[(l->f_kopf + l->f_n) % NL_FENSTER];
            memset(p, 0, sizeof *p);
            p->ms = ms;
            for (int i = 0; i < n_kessel; i++) {
                p->t[kname[i]] = (float)kt[i];
                p->hat |= (uint8_t)(1 << kname[i]);
            }
            l->f_n++;
            while (l->f_n && ms - l->fenster[l->f_kopf].ms > 130000) {
                l->f_kopf = (uint16_t)((l->f_kopf + 1) % NL_FENSTER);
                l->f_n--;
            }
        }
        bool alle_ueber = true;
        for (int i = 0; i < n_kessel; i++)
            if (kt[i] < kz[i]) alle_ueber = false;
        double n_min_s = nk_regel_zahl(k, "bereitschaft.n_min", 10) * 60.0;
        kuehlen(k, ms, k->rg && kuehlt_ab(l, n_kessel, kt, kz, z_off, nk_regel_zahl(k, "bereitschaft.rueckfall_k", 3)), n_kessel, kt, kz);
        double wartezeit_s = (l->warmstart || l->nach_rueckfall) ? 0.0 : n_min_s;
        if (gleich(l->phase, "aufheizen") && alle_ueber) {
            nl_aufheizung_t *a = l->aufheizung;
            if (a && a->bis_z_s < 0) {
                a->bis_z_s = (int32_t)rint((double)(ms - a->start_ms) / 1000.0);
                a->energie_bis_z_wh = n_runden(a->energie_wh, 1);
            }
            if (wartezeit_s <= 0) {
                bereit(l, ms);
            } else {
                l->phase = "gruppe";
                l->gruppe_seit_ms = ms - l->durch_ms;
            }
        }
        if (gleich(l->phase, "gruppe") &&
            (double)(ms - (l->gruppe_seit_ms != N_KEINE ? l->gruppe_seit_ms : ms)) >= wartezeit_s * 1000)
            bereit(l, ms);
        if (gleich(l->phase, "gruppe") || gleich(l->phase, "bereit")) {
            bool schutz = ist_wahr(laeuft) || l->bezug_aktiv ||
                          (l->letztes_bezug_ende_ms != N_KEINE && ms - l->letztes_bezug_ende_ms < 120000);
            double grenze = nk_regel_zahl(k, "bereitschaft.rueckfall_k", 3);
            bool darunter = false;
            for (int i = 0; i < n_kessel; i++)
                if (kt[i] < kz[i] - grenze) darunter = true;
            if (!schutz && darunter) {
                // Im Durchwärmen hält der Timer nur an; erst nach „bereit“ entfällt die Wartezeit
                if (gleich(l->phase, "gruppe")) l->durch_ms = ms - l->gruppe_seit_ms;
                else l->nach_rueckfall = true;
                l->phase = "aufheizen";
                l->bereit_seit_ms = l->gruppe_seit_ms = N_KEINE;
                char text[96];
                snprintf(text, sizeof text, "Rückfall auf „aufheizen“ (Kessel unter Z − %g °C)", grenze);
                journal(k, "zustand", text);
            }
        }
        // Restzeit und Fortschritt
        double vergangen = l->ein_flanke_ms != N_KEINE ? (double)(ms - l->ein_flanke_ms) / 1000.0 : 0.0;
        bool hat_rest = false;
        double rest = 0;
        // Anteil des Temperaturwegs, der noch fehlt (0…1), vom kältesten Kessel aus AUFHEIZ_BASIS_C gerechnet. Damit steht
        // nie „gleich bereit“ da, wenn ein Kessel weit unter dem Ziel liegt (Zeit seit dem Einschalten allein reicht nicht).
        double temp_rest = 0.0;
        for (int i = 0; i < n_kessel; i++)
            if (kt[i] < kz[i] && kz[i] > AUFHEIZ_BASIS_C)
                temp_rest = fmax(temp_rest, fmin(1.0, (kz[i] - kt[i]) / (kz[i] - AUFHEIZ_BASIS_C)));
        if (gleich(l->phase, "aufheizen")) {
            wartezeit_s = (l->warmstart || l->nach_rueckfall) ? 0.0 : n_min_s;
            wartezeit_s = fmax(0.0, wartezeit_s - (double)l->durch_ms / 1000.0);   // was vom Durchwärmen noch fehlt
            double rest_heiz = 0.0;
            bool brauchbar = true;
            for (int i = 0; i < n_kessel; i++) {
                if (kt[i] >= kz[i]) continue;
                double st;
                if (!steigung(l, kname[i], ms, &st) || st <= 0.005) {
                    brauchbar = false;
                    break;
                }
                rest_heiz = fmax(rest_heiz, (kz[i] - kt[i]) / st);
            }
            if (brauchbar) {
                rest = rest_heiz + wartezeit_s;
                hat_rest = true;
            } else {
                bool kalt = l->aufheizung ? l->aufheizung->kalt : !l->warmstart;
                int erw = nl_erwartet_s(l, kalt);
                if (erw >= 0) {
                    rest = fmax(fmax(fmax(60.0, erw - vergangen), erw * temp_rest), wartezeit_s);
                    hat_rest = true;
                }
            }
        } else if (gleich(l->phase, "gruppe")) {
            rest = fmax(0.0, wartezeit_s - (double)(ms - l->gruppe_seit_ms) / 1000.0);
            hat_rest = true;
        } else if (gleich(l->phase, "bereit")) {
            rest = 0.0;
            hat_rest = true;
        }
        l->bereit_um_ms = N_KEINE;
        l->teilung = NAN;
        if (!hat_rest) {
            l->rest_s = INT32_MIN;
            l->fortschritt = NAN;
        } else {
            l->rest_s = (int32_t)rint(rest);
            double summe = rest + vergangen;
            double f = summe <= 0 ? 1.0 : fmax(0.0, fmin(1.0, 1.0 - rest / summe));
            if (gleich(l->phase, "aufheizen")) f = fmin(f, 1.0 - temp_rest);   // nie weiter als die Temperatur
            l->fortschritt = n_runden(f, 3);
            if (gleich(l->phase, "aufheizen") || gleich(l->phase, "gruppe")) {
                // „Bereit gegen 6:43“: Uhr von N + Restzeit, auf die Minute gerundet
                l->bereit_um_ms = (ms + (int64_t)l->rest_s * 1000 + 30000) / 60000 * 60000;
                // Kesselabschnitt des zweiteiligen Balkens: alles außer der Wartezeit der Brühgruppe
                l->teilung = summe <= 0 ? 1.0 : n_runden(fmax(0.0, fmin(1.0, 1.0 - wartezeit_s / summe)), 3);
            }
        }
    }
    if (l->phase == NULL || gleich(l->phase, "aus")) {
        l->rest_s = INT32_MIN;
        l->fortschritt = NAN;
    }
    if (!gleich(l->phase, "aufheizen") && !gleich(l->phase, "gruppe")) {
        l->bereit_um_ms = N_KEINE;
        l->teilung = NAN;
    }

    if (!gleich(l->phase, "aufheizen")) {   // die nächste Aufheizung fängt neu an
        l->noch_min = 0;
        l->noch_hoch_ms = INT64_MIN;
    } else if (l->rest_s != INT32_MIN) {
        nl_noch_min(&l->noch_min, &l->noch_hoch_ms, l->rest_s, ms);
    }

    // 3. Zustandsautomat, Schritte 7–9
    const char *zustand;
    if (basis) zustand = basis;
    else if (gleich(l->phase, "bereit")) zustand = "bereit";
    // „kuehlt“ ist als Zustand weiter „aufheizen“: in Betrieb, noch nicht bereit. App und MQTT lesen dazu die Phase
    else if (gleich(l->phase, "aufheizen") || gleich(l->phase, "gruppe") || gleich(l->phase, "kuehlt")) zustand = "aufheizen";
    else zustand = "unbekannt";
    if (!gleich(zustand, vorher)) {
        l->zustand_seit_ms = ms;
        char text[80];
        snprintf(text, sizeof text, "Zustand %s → %s", vorher ? vorher : "–", zustand);
        journal(k, "zustand", text);
    }
    l->zustand = zustand;

    // 4. Aufheizung verfolgen
    nl_aufheizung_t *a = l->aufheizung;
    if (a) {
        while (ms >= a->naechste_ms && a->n < NL_AUFHEIZ_PROBEN) {
            a->kaffee[a->n] = t10(h_tk, tk);
            a->dampf[a->n] = t10(h_td, td);
            a->n++;
            a->naechste_ms += 5000;
        }
        if (gleich(l->phase, "bereit")) {
            a->bis_bereit_s = (int32_t)rint((double)(ms - a->start_ms) / 1000.0);
            aufheizung_ende(k, ms, false);
        } else if (in(zustand, AUS_ZUSTAENDE) || gleich(zustand, "fehler") || ms - a->start_ms > 7200000) {
            aufheizung_ende(k, ms, true);
        }
    }

    // 5. Bezüge
    bezug_schritt(k, ms, laeuft, &e[RP_W_BEZUG_DAUER_S], h_tk, tk, h_td, td, h_sk, sk);
    // 5a. Erholung nach dem Bezug: vom Bezugsende (Start + Dauer), bis der Kaffeekessel wieder ≥ Soll − 1 K hat
    if (l->erholung_nr >= 0) {
        nl_bezug_t *eb = l->b_n ? (nl_bezug_t *)nl_bezug_nr(l, 0) : NULL;
        if (!eb || eb->nr != l->erholung_nr) {
            l->erholung_nr = -1;
        } else {
            double ende_ms = (double)eb->start_ms + eb->dauer_s * 1000.0;
            if (!laeuft_jetzt || (double)ms - ende_ms > ERHOLUNG_MAX_MS) {
                l->erholung_nr = -1;
            } else if (h_tk && h_sk && tk >= sk - ERHOLT_UNTER_SOLL_K) {   // ohne Soll keine Erholung (kein Ersatzwert)
                eb->erholung_s = (int32_t)fmax(0.0, rint(((double)ms - ende_ms) / 1000.0));
                l->erholung_nr = -1;
                l->geaendert |= NL_GEAENDERT_BEZUEGE;
            }
        }
    }

    // 6. Leistung, Energie, Warmhalten, Heiztakt
    // Originalplatine (keine Strommessung): Stellgröße jeder Heizung × Heizleistung, dazu Pumpe und Grundlast. Die
    // Stellgrößen stehen nur im STATUS; hk ist leer, sobald der veraltet ist. p_heiz = nur die Heizungen (Aufheizung,
    // Warmhalten, „lohnt Standby“ rechnen damit, sonst verfälschten Pumpe und Grundlast das Wärmemodell).
    double p = NAN, p_heiz = NAN, dt_energie = dt, pz;
    const n_wert_t *hk = &e[RP_W_KESSEL_KAFFEE_HEIZT], *hd = &e[RP_W_KESSEL_DAMPF_HEIZT];
    if (zahl(&e[RP_W_NETZ_LEISTUNG_W], &pz)) {
        p = pz;
        p_heiz = p;
        l->leistung_herkunft = k->regel_wert[RP_W_NETZ_LEISTUNG_W] ? "abgeleitet" : "gemessen";   // Ersatzplatine: Strom × 230 V
    } else if (hk->art != NW_NULL && k->rg && n_regel_geraet(k->rg) == RR_G_ORIGINALPLATINE) {
        const rr_status_t *s = &k->rg->status;
        p_heiz = s->stell_kaffee / 100.0 * nk_regel_zahl(k, "heizung.kaffee_w", HEIZUNG_W) +
                 s->stell_dampf / 100.0 * nk_regel_zahl(k, "heizung.dampf_w", HEIZUNG_W);
        p = p_heiz + nk_regel_zahl(k, "energie.grundlast_w", GRUNDLAST_W) +
            (s->ausgaenge & 1u << RR_A_PUMPE ? nk_regel_zahl(k, "energie.pumpe_w", PUMPE_W) : 0.0);
        dt_energie = fmin(dt, ENERGIE_LUECKE_S);   // eine Lücke im Takt wird nicht hochgerechnet
        l->leistung_herkunft = "geschaetzt";
    } else if (hk->art != NW_NULL) {
        p = (wahrheit(hk) ? NENN_KAFFEE_W : 0.0) + (wahrheit(hd) ? NENN_DAMPF_W : 0.0);
        p_heiz = p;
        l->leistung_herkunft = "geschaetzt";
    } else {
        l->leistung_herkunft = NULL;
    }
    l->leistung_w = p;
    nl_tag_t *t = tag(l, ms);
    if (!isnan(p) && dt > 0) {
        const double wh = p * dt_energie / 3600.0;
        t->energie_wh += wh;
        t->energie_bekannt = true;
        l->energie_gesamt_wh += wh;
        if (ist_wahr(laeuft)) t->bezug_wh += (float)wh;
        else if (gleich(l->phase, "aufheizen") || gleich(l->phase, "gruppe")) t->auf_wh += (float)wh;
        if (l->aufheizung) l->aufheizung->energie_wh += p_heiz * dt_energie / 3600.0;
    }
    if (laeuft_jetzt && dt > 0) t->laufzeit_s += dt;
    if (gleich(l->phase, "bereit") && dt > 0) t->bereit_s += dt;
    int8_t heizt = hk->art == NW_NULL ? -1 : (int8_t)(wahrheit(hk) || wahrheit(hd));
    bool ruhig = gleich(zustand, "bereit") && !ist_wahr(laeuft) &&
                 (l->letztes_bezug_ende_ms == N_KEINE || ms - l->letztes_bezug_ende_ms >= 300000);
    if (ruhig && dt > 0) {
        bool flanke = heizt == 1 && l->heizt_vorher == 0;
        int64_t start = ms - (ms % 10000);
        nl_eimer_t *b = l->e_n ? &l->eimer[(l->e_kopf + l->e_n - 1) % NL_WARM_EIMER] : NULL;
        if (!b || b->start != start) {
            if (l->e_n == NL_WARM_EIMER) {
                l->e_kopf = (uint16_t)((l->e_kopf + 1) % NL_WARM_EIMER);
                l->e_n--;
            }
            b = &l->eimer[(l->e_kopf + l->e_n) % NL_WARM_EIMER];
            memset(b, 0, sizeof *b);
            b->start = start;
            l->e_n++;
        }
        b->dt += dt;
        if (!isnan(p_heiz)) {
            b->dt_p += dt;
            b->e += dt * p_heiz;
        }
        if (heizt >= 0) {
            b->dt_h += dt;
            if (heizt == 1) b->dt_h_an += dt;
            if (flanke) b->flanken++;
        }
    }
    while (l->e_n && ms - (l->eimer[l->e_kopf].start + 10000) > 7200000) {
        l->e_kopf = (uint16_t)((l->e_kopf + 1) % NL_WARM_EIMER);
        l->e_n--;
    }
    l->heizt_vorher = heizt;

    // 7. Fehler
    int32_t nr = h_fnr ? (int32_t)fnr : 0;
    const char *fehler_text = NULL;
    char text[256];
    char fehler_puffer[160];
    if (nr > 0 && l->fehler_vorher == 0) {
        l->fehler_seit_ms = ms;
        const nv_fehler_t *f = k->fehler_titel ? NULL : nv_fehler(&k->v, nr);
        const char *titel_regel = k->fehler_titel ? k->fehler_titel((int)nr) : NULL;   // Regelrechner: eigene Nummern
        const char *titel = titel_regel ? titel_regel : f ? f->titel : NULL;
        if (titel) snprintf(text, sizeof text, "Fehler %d: %s", (int)nr, titel);
        else snprintf(text, sizeof text, "Fehler Nr. %d (unbekannt)", (int)nr);
        journal(k, "fehler", text);
    }
    if (nr == 0 && l->fehler_vorher > 0) {
        snprintf(text, sizeof text, "Fehler %d behoben", (int)l->fehler_vorher);
        journal(k, "fehler", text);
        l->fehler_seit_ms = N_KEINE;
    }
    if (nr > 0) {
        const nv_fehler_t *f = k->fehler_titel ? NULL : nv_fehler(&k->v, nr);
        const char *titel_regel = k->fehler_titel ? k->fehler_titel((int)nr) : NULL;
        if (titel_regel) n_kopieren(fehler_puffer, sizeof fehler_puffer, titel_regel);
        else if (f && f->titel) n_kopieren(fehler_puffer, sizeof fehler_puffer, f->titel);
        else snprintf(fehler_puffer, sizeof fehler_puffer, "Fehler Nr. %d (unbekannt)", (int)nr);
        if (!titel_regel && !(f && f->titel)) n_kopieren(text, sizeof text, fehler_puffer);
        else if (f && f->tun && f->tun[0])
            snprintf(text, sizeof text, "Fehler %d: %s. %s", (int)nr, fehler_puffer, f->tun);
        else snprintf(text, sizeof text, "Fehler %d: %s", (int)nr, fehler_puffer);
        meldung(k, "fehler", "stoerung", text, ms);
        fehler_text = fehler_puffer;
    } else {
        meldung_weg(l, "fehler");
    }
    l->fehler_vorher = nr;

    // 8. Uhr der Maschine (VP 101D/101C/101B/101A/1019)
    struct tm u;
    bool hat_uhr = uhr_lesen(k, &u);
    if (hat_uhr && !gleich(verbindung, "still")) {
        uint16_t minute = 0;
        nr_wort(&k->roh, 0x1019, &minute);
        if (!l->uhr_minute_hat || minute != l->uhr_minute_vorher || !l->uhr_abw_hat) {
            l->uhr_minute_hat = true;
            l->uhr_minute_vorher = minute;
            struct tm jt;
            nz_lokal(ms, &jt);
            int64_t uhr_min = nz_tage_civil(u.tm_year + 1900, u.tm_mon + 1, u.tm_mday) * 1440 + u.tm_hour * 60 + u.tm_min;
            int64_t jetzt_min =
                nz_tage_civil(jt.tm_year + 1900, jt.tm_mon + 1, jt.tm_mday) * 1440 + jt.tm_hour * 60 + jt.tm_min;
            l->uhr_abw_s = (uhr_min - jetzt_min) * 60;
            l->uhr_abw_hat = true;
        }
    }
    if (l->uhr_abw_hat && llabs(l->uhr_abw_s) >= 120) {
        char d[32];
        nz_dauer_text((double)l->uhr_abw_s, d, sizeof d);
        snprintf(text, sizeof text, "Uhr der Maschine geht %s %s", d, l->uhr_abw_s > 0 ? "vor" : "nach");
        meldung(k, "uhr", "hinweis", text, ms);
    } else {
        meldung_weg(l, "uhr");
    }

    // 9. Ergebnis
    bewertungen_pruefen(k, ms);
    char heute[16];
    nz_datum(ms, heute, sizeof heute);
    const nl_tag_t *th = nl_tag_suchen(l, heute);
    int32_t z_heute = th ? th->bezuege : 0;
    // Woche: die 7 jüngsten Tage (nach Datum), davon die mit Abstand < 7 Tagen
    int idx[NL_TAGE], n_idx = 0;
    for (int i = 0; i < l->n_tage; i++) idx[n_idx++] = i;
    for (int i = 1; i < n_idx; i++) {  // Einfügesortierung nach Datum
        int x = idx[i], j2 = i - 1;
        while (j2 >= 0 && strcmp(l->tage[idx[j2]].datum, l->tage[x].datum) > 0) {
            idx[j2 + 1] = idx[j2];
            j2--;
        }
        idx[j2 + 1] = x;
    }
    int hj, hm, hd2;
    nz_datum_lesen(heute, &hj, &hm, &hd2);
    int64_t heute_tage = nz_tage_civil(hj, hm, hd2);
    int32_t woche = 0;
    for (int i = n_idx > 7 ? n_idx - 7 : 0; i < n_idx; i++) {
        int dj, dm, dd;
        if (!nz_datum_lesen(l->tage[idx[i]].datum, &dj, &dm, &dd)) continue;
        if (heute_tage - nz_tage_civil(dj, dm, dd) < 7) woche += l->tage[idx[i]].bezuege;
    }
    double wh, pulse, anteil;
    nl_warmhalten(l, &wh, &pulse, &anteil);

    for (int i = 0; i < RP_W_ANZAHL; i++) aus[i] = nw_null();
    aus[RP_W_MASCHINE_ZUSTAND] = nw_text(zustand);
    if (l->ein_flanke_ms != N_KEINE && !in(zustand, AUS_ZUSTAENDE))
        aus[RP_W_MASCHINE_LAUFZEIT_S] = nw_zahl((double)((ms - l->ein_flanke_ms) / 1000));
    if (hat_uhr) {
        char s[64];
        snprintf(s, sizeof s, "%04d-%02d-%02dT%02d:%02d:00", u.tm_year + 1900, u.tm_mon + 1, u.tm_mday, u.tm_hour,
                 u.tm_min);
        aus[RP_W_MASCHINE_UHR] = nw_text(s);
        if (l->uhr_abw_hat) aus[RP_W_MASCHINE_UHR_ABWEICHUNG_S] = nw_zahl((double)l->uhr_abw_s);
    }
    static const int AM_SOLL[2] = {RP_W_KESSEL_KAFFEE_AM_SOLL, RP_W_KESSEL_DAMPF_AM_SOLL};
    static const int AM_SOLL_SEIT[2] = {RP_W_KESSEL_KAFFEE_AM_SOLL_SEIT, RP_W_KESSEL_DAMPF_AM_SOLL_SEIT};
    for (int i = 0; i < 2; i++) {
        if (l->am_soll[i] >= 0) aus[AM_SOLL[i]] = nw_bool(l->am_soll[i] == 1);
        if (l->am_soll_seit_ms[i] != N_KEINE) {
            char s[24];
            nz_iso_lokal(l->am_soll_seit_ms[i], s, sizeof s);
            aus[AM_SOLL_SEIT[i]] = nw_text(s);
        }
    }
    if (l->phase) aus[RP_W_BEREITSCHAFT_PHASE] = nw_text(l->phase);
    if (l->rest_s != INT32_MIN) aus[RP_W_BEREITSCHAFT_REST_S] = nw_zahl(l->rest_s);
    if (l->noch_min && l->rest_s != INT32_MIN && gleich(l->phase, "aufheizen")) aus[RP_W_BEREITSCHAFT_NOCH_MIN] = nw_zahl(l->noch_min);
    if (!isnan(l->fortschritt)) aus[RP_W_BEREITSCHAFT_FORTSCHRITT] = nw_zahl(l->fortschritt);
    if (l->bereit_seit_ms != N_KEINE) {
        char s[24];
        nz_iso_lokal(l->bereit_seit_ms, s, sizeof s);
        aus[RP_W_BEREITSCHAFT_BEREIT_SEIT] = nw_text(s);
    }
    if (l->bereit_um_ms != N_KEINE) {
        char s[24];
        nz_iso_lokal(l->bereit_um_ms, s, sizeof s);
        aus[RP_W_BEREITSCHAFT_BEREIT_UM] = nw_text(s);
    }
    if (!isnan(l->teilung)) aus[RP_W_BEREITSCHAFT_TEILUNG] = nw_zahl(l->teilung);
    int ls = nl_letzte_s(l);
    if (ls >= 0) aus[RP_W_AUFHEIZEN_LETZTE_S] = nw_zahl(ls);
    int es = nl_erwartet_s(l, l->aufheizung ? l->aufheizung->kalt : true);
    if (es >= 0) aus[RP_W_AUFHEIZEN_ERWARTET_S] = nw_zahl(es);
    if (fehler_text) aus[RP_W_FEHLER_TEXT] = nw_text(fehler_text);
    if (nr > 0 && l->fehler_seit_ms != N_KEINE) {
        char s[24];
        nz_iso_lokal(l->fehler_seit_ms, s, sizeof s);
        aus[RP_W_FEHLER_SEIT] = nw_text(s);
    }
    aus[RP_W_BEZUG_HEUTE] = nw_zahl(z_heute);
    aus[RP_W_BEZUG_WOCHE] = nw_zahl(woche);
    aus[RP_W_BEZUG_GESAMT] = nw_zahl(l->gesamt);
    if (!isnan(l->g_heute)) aus[RP_W_BEZUG_KAFFEE_G_HEUTE] = nw_zahl(rint(l->g_heute));   // n_rezepte.c
    const nl_bezug_t *lb = nl_letzter_bezug(l);
    if (lb) {
        aus[RP_W_BEZUG_LETZTER].art = NW_OBJEKT;
        const char *urteil = nl_bewertung_text(lb->bewertung);
        if (urteil) aus[RP_W_BEZUG_LETZTER_URTEIL] = nw_text(urteil);
        if (lb->erholung_s >= 0) aus[RP_W_BEZUG_LETZTER_ERHOLUNG_S] = nw_zahl(lb->erholung_s);
    }
    {
        int pos[SCHNITT_BEZUEGE];
        int m = bezuege_klasse_bezug(l, SCHNITT_BEZUEGE, pos);
        if (m) {
            double summe = 0;
            for (int i = m - 1; i >= 0; i--) summe += nl_bezug_nr(l, pos[i])->dauer_s;  // älteste zuerst wie Python
            aus[RP_W_BEZUG_SCHNITT_S] = nw_zahl(n_runden(summe / m, 1));
            aus[RP_W_BEZUG_LETZTE].art = NW_OBJEKT;
        }
    }
    if (!isnan(wh)) aus[RP_W_NETZ_WARMHALTEN_W] = nw_zahl(n_runden(wh, 1));
}
