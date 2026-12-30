// Automationen von N (docs/schnittstellen.md §11): Wartungs-Erinnerungen, Boot-Schutz und die Anzeige
// von „Standby in Stufen“. Referenz: werkzeuge/simulator/wartung.py, bootschutz.py, leerlauf.py und die
// Teile von kern.py, die sie aufrufen. test/vergleich.py prüft die Gleichheit.
//
// Bewusste Abweichungen vom Simulator (firmware/n/LIESMICH.md):
// - Wartung rechnet erst, wenn die Uhr von N gültig ist (Netzzeit). Sonst läge der erste Anker in 1970
//   und „Filter fällig“ stünde dauerhaft im NVS. Bis dahin sind die Wartungswerte null.
// - Boot-Schutz zählt Laufzeit. Springt die Uhr beim ersten NTP, verschiebt n_kern_zeitsprung den Bezug.
// - Standby in Stufen rechnet wie leerlauf.py. Zusätzlich verschiebt n_kern_zeitsprung die Zeitpunkte (Ein-Flanke,
//   letzte Bedienung), sonst stünde nach dem ersten NTP-Sprung sofort „Standby“ an.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"

#define UHR_GUELTIG_MS 1704067200000LL   // 2024-01-01: davor hat N noch keine Netzzeit

// ------------------------------------------------------------------ Wartung (wartung.py)
static int64_t ortstag(int64_t ms, int *j, int *mo, int *t)
{
    struct tm tm;
    nz_lokal(ms, &tm);
    *j = tm.tm_year + 1900;
    *mo = tm.tm_mon + 1;
    *t = tm.tm_mday;
    return nz_tage_civil(*j, *mo, *t);
}

static int monatstage(int j, int mo)
{
    static const int n[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (mo == 2 && ((j % 4 == 0 && j % 100 != 0) || j % 400 == 0)) ? 29 : n[mo - 1];
}

// monate_addieren: der 31. wird im kürzeren Monat zum Monatsletzten
static void monate_addieren(int *j, int *mo, int *t, int n)
{
    int m = *mo - 1 + n;
    int q = m >= 0 ? m / 12 : -((-m + 11) / 12);   // Python //
    int jahr = *j + q, monat = m - 12 * q + 1;
    int mt = monatstage(jahr, monat);
    *j = jahr;
    *mo = monat;
    if (*t > mt) *t = mt;
}

int nau_monate_voll(int64_t von_ms, int64_t bis_ms)
{
    int j, mo, t, hj, hmo, ht;
    ortstag(von_ms, &j, &mo, &t);
    const int64_t heute = ortstag(bis_ms, &hj, &hmo, &ht);
    const int n = (hj - j) * 12 + hmo - mo;
    if (n <= 0) return 0;
    monate_addieren(&j, &mo, &t, n);
    return nz_tage_civil(j, mo, t) > heute ? n - 1 : n;
}

static void setzen(n_kern_t *k, n_wert_t *aus, int wid, n_wert_t w)
{
    if (aus) aus[wid] = w;
    else if (nv_verwertbar_status(k->v.werte[wid].status)) k->wert[wid] = w;   // _werte_nachtragen
}

// Wirksamer Abstand in Monaten: hartes Wasser verkürzt ihn. 0 bis 8 °dH unverändert, 9 bis 14 drei Viertel,
// 15 bis 21 die Hälfte, ab 22 ein Drittel; kaufmännisch auf ganze Monate, mindestens 1. NAN = nicht gesetzt
static int wirksamer_abstand(int n, double haerte)
{
    if (n <= 0 || isnan(haerte) || haerte <= 8) return n;
    const int h = (int)haerte;
    const int m = h <= 14 ? (3 * n + 2) / 4 : h <= 21 ? (n + 1) / 2 : (2 * n + 3) / 6;
    return m < 1 ? 1 : m;
}

// Wartung.schritt. aus = abgeleitete Werte; NULL = gleich in zustand.werte nachtragen (nach einer Absicht)
static void wartung_schritt(n_kern_t *k, int64_t ms, bool hat_g, int64_t g, n_wert_t *aus)
{
    int hj, hmo, ht;
    int64_t heute = ortstag(ms, &hj, &hmo, &ht);
    bool gesamt_faellig = false;
    for (int i = 0; i < k->v.n_wartung; i++) {
        const nv_wartung_t *e = &k->v.wartung[i];
        nau_wartung_t *s = &k->w[i];
        // Regel nicht gesetzt (NAN): Intervall null, fällig unbekannt; „seit“ zählt weiter
        const double r = nk_regel_zahl(k, e->regel, NAN);
        const bool gesetzt = !isnan(r);
        int n = gesetzt ? (int)r : 0;
        // Nur „Entkalken“ zählt die Wasserhärte; die eingestellte Regel selbst bleibt unverändert
        if (!strcmp(e->art, "entkalken") && n > 0) n = wirksamer_abstand(n, nk_regel_zahl(k, "wartung.haerte_dh", 0));
        if (!s->da) {
            s->da = true;
            s->ms = ms;
            s->gesamt = hat_g ? g : N_KEINE;
            k->w_geaendert = true;
        }
        s->seit = N_KEINE;
        s->faellig = -1;
        s->ab[0] = 0;
        s->intervall = gesetzt ? n : -1;
        if (e->bezuege) {
            if (hat_g) {
                if (s->gesamt == N_KEINE || g < s->gesamt) {   // erster Wert bzw. Zähler lief zurück: neu ankern
                    s->gesamt = g;
                    k->w_geaendert = true;
                }
                s->seit = g - s->gesamt;
                s->faellig = gesetzt ? n > 0 && s->seit >= n : -1;
            }
        } else {
            int lj, lmo, lt;
            int64_t letzte = ortstag(s->ms, &lj, &lmo, &lt);
            s->seit = heute - letzte > 0 ? heute - letzte : 0;   // Replay kann vor dem Anker liegen
            if (!gesetzt) {
                s->faellig = -1;
            } else if (n > 0) {
                monate_addieren(&lj, &lmo, &lt, n);
                snprintf(s->ab, sizeof s->ab, "%04d-%02d-%02d", lj, lmo, lt);
                s->faellig = heute >= nz_tage_civil(lj, lmo, lt);
            } else {
                s->faellig = 0;
            }
        }
        setzen(k, aus, e->seit, s->seit == N_KEINE ? nw_null() : nw_zahl((double)s->seit));
        setzen(k, aus, e->faellig, s->faellig < 0 ? nw_null() : nw_bool(s->faellig == 1));
        s->verwertbar = nv_verwertbar_status(k->v.werte[e->seit].status);
        if (s->verwertbar && s->faellig == 1) gesamt_faellig = true;
    }
    setzen(k, aus, RP_W_WARTUNG_FAELLIG, nw_bool(gesamt_faellig));
    k->w_gerechnet = true;
}

static bool wartung_meldung(const n_kern_t *k, char *aus, size_t max)
{
    aus[0] = 0;
    if (!k->w_gerechnet) return false;
    for (int i = 0; i < k->v.n_wartung; i++) {
        const nau_wartung_t *s = &k->w[i];
        if (!(s->verwertbar && s->faellig == 1)) continue;
        char teil[160];
        if (k->v.wartung[i].bezuege)
            snprintf(teil, sizeof teil, "%s (%lld Bezüge)", k->v.wartung[i].label, (long long)s->seit);
        else
            snprintf(teil, sizeof teil, "%s (seit %lld Tagen)", k->v.wartung[i].label, (long long)s->seit);
        n_anhaengen(aus, max, aus[0] ? ", " : "Wartung fällig: ");
        n_anhaengen(aus, max, teil);
    }
    return aus[0] != 0;
}

static bool bezug_gesamt(const n_wert_t *w, int64_t *g)
{
    if (w->art != NW_ZAHL || w->z != (double)(int64_t)w->z) return false;   // isinstance(g, int)
    *g = (int64_t)w->z;
    return true;
}

void nau_wartung_erledigt(n_kern_t *k, const char *art, int64_t ms, const char *quelle)
{
    int64_t g = 0;
    bool hat_g = bezug_gesamt(&k->wert[RP_W_BEZUG_GESAMT], &g);
    const char *label = art;
    for (int i = 0; i < k->v.n_wartung; i++) {
        if (strcmp(k->v.wartung[i].art, art) != 0) continue;
        k->w[i].da = true;
        k->w[i].ms = ms;
        // Ohne gestellte Uhr ist auch der Zähler noch nicht geladen: nach dem Laden nachtragen (wartung_schritt)
        k->w[i].gesamt = hat_g && ms >= UHR_GUELTIG_MS ? g : N_KEINE;
        k->w_geaendert = true;
        label = k->v.wartung[i].label;
    }
    ndg_wartung_erledigt(k, art);
    if (ms >= UHR_GUELTIG_MS) wartung_schritt(k, ms, hat_g, g, NULL);
    char text[200];
    snprintf(text, sizeof text, "Wartung erledigt: %s (von %s)", label, quelle);
    nk_journal(k, "wartung", text);
}

void nau_wartung_json(n_kern_t *k, n_json_t *j)
{
    char m[400];
    bool faellig = false;
    for (int i = 0; k->w_gerechnet && i < k->v.n_wartung; i++)
        if (k->w[i].verwertbar && k->w[i].faellig == 1) faellig = true;
    nj_obj(j);
    nj_kb(j, "faellig", faellig);
    nj_ks(j, "meldung", wartung_meldung(k, m, sizeof m) ? m : NULL);
    nj_key(j, "wartungen");
    nj_arr(j);
    for (int i = 0; k->w_gerechnet && i < k->v.n_wartung; i++) {
        const nv_wartung_t *e = &k->v.wartung[i];
        const nau_wartung_t *s = &k->w[i];
        nj_obj(j);
        nj_ks(j, "art", e->art);
        nj_ks(j, "label", e->label);
        nj_ks(j, "grundlage", e->bezuege ? "bezuege" : "monate");
        nj_ks(j, "regel", e->regel);
        if (s->intervall < 0) nj_kn(j, "intervall");
        else nj_ki(j, "intervall", s->intervall);
        if (s->seit == N_KEINE) nj_kn(j, "seit");
        else nj_ki(j, "seit", s->seit);
        if (s->faellig < 0) nj_kn(j, "faellig");
        else nj_kb(j, "faellig", s->faellig == 1);
        nj_ks(j, "faellig_ab", s->ab[0] ? s->ab : NULL);
        nj_ki(j, "letzte_ms", s->ms);
        nj_kb(j, "verwertbar", s->verwertbar);
        nj_ks(j, "text", e->text);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Sicherer Modus, früher Boot-Schutz (bootschutz.py)
static int bs_grenze(const n_kern_t *k) { return (int)nk_regel_zahl(k, "sicherheit.bootschutz_neustarts", 3); }
static int64_t bs_fenster(const n_kern_t *k)
{
    return (int64_t)nk_regel_zahl(k, "sicherheit.bootschutz_fenster_min", 10) * 60000;
}

bool n_kern_bootschutz_start(n_kern_t *k, int64_t ms, bool unerwartet, const char *anlass)
{
    k->bs_boot_ms = ms;
    ndg_s3_start(k, unerwartet);
    nau_leerlauf_neustart(k);   // flüchtiger Zustand weg, die gemerkten Sollwerte bleiben
    if (!unerwartet) return false;
    k->bs_zaehler++;
    k->bs_geaendert = true;
    bool griff = false;
    char text[240];
    snprintf(text, sizeof text, "Unerwarteter Neustart des ESP (%s), %d in Folge", anlass ? anlass : "?", (int)k->bs_zaehler);
    nk_journal(k, "system", text);
    if (!k->bs_aktiv && k->bs_zaehler >= bs_grenze(k)) {
        k->bs_aktiv = true;
        k->bs_seit_ms = ms;
        k->bs_seit_jetzt = true;
        griff = true;
        nk_journal(k, "system", "Sicherer Modus greift: nur Anzeige und Tasten am Display, Web und Matter nur lesend");
    }
    nk_einstellungen_speichern(k);   // sofort: stürzt N wieder ab, muss der Zähler schon im NVS stehen
    return griff;
}

bool n_kern_bootschutz_aktiv(const n_kern_t *k) { return k->bs_aktiv; }

void nau_bootschutz_zuruecksetzen(n_kern_t *k, const char *quelle)
{
    bool war = k->bs_aktiv;
    k->bs_zaehler = 0;
    k->bs_aktiv = false;
    k->bs_seit_ms = N_KEINE;
    k->bs_seit_jetzt = false;
    k->bs_geaendert = true;
    setzen(k, NULL, RP_W_BOOTSCHUTZ_AKTIV, nw_bool(false));
    setzen(k, NULL, RP_W_BOOTSCHUTZ_NEUSTARTS, nw_zahl(0));
    char text[160];
    snprintf(text, sizeof text, "%s (von %s)", war ? "Sicherer Modus beendet" : "Neustart-Zähler gelöscht", quelle);
    nk_journal(k, "system", text);
}

void nau_bootschutz_json(n_kern_t *k, n_json_t *j)
{
    int64_t fenster = bs_fenster(k), lauf = k->ms - k->bs_boot_ms;
    nj_obj(j);
    nj_kb(j, "aktiv", k->bs_aktiv);
    nj_ki(j, "neustarts", k->bs_zaehler);
    nj_ki(j, "grenze", bs_grenze(k));
    nj_ki(j, "fenster_min", fenster / 60000);
    nj_kms(j, "seit_ms", k->bs_seit_ms);
    nj_ki(j, "laufzeit_s", lauf > 0 ? lauf / 1000 : 0);
    if (k->bs_zaehler) nj_ki(j, "stabil_in_s", fenster - lauf > 0 ? (fenster - lauf) / 1000 : 0);
    else nj_kn(j, "stabil_in_s");
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Standby in Stufen (leerlauf.py)
// kern.py _automatik_frei
bool nau_frei(n_kern_t *k, char *grund, size_t max)
{
    if (k->pf.ohne_senden) {
        n_kopieren(grund, max, NA_SENDEN_GRUND);
        return false;
    }
    if (k->bs_aktiv) {
        n_kopieren(grund, max, NA_SICHER_GRUND);
        return false;
    }
    static const int arten[] = {RP_A_SOLL_KAFFEE, RP_A_STANDBY};
    for (size_t i = 0; i < sizeof arten / sizeof arten[0]; i++) {
        char g[240];   // „Weg noch unbekannt: <Lücke>“ ungekürzt wie im Simulator
        if (!na_grundsaetzlich(k, arten[i], "system", g, sizeof g)) {
            snprintf(grund, max, "%s: %s", k->v.absichten[arten[i]].label, g);
            return false;
        }
    }
    if (k->sperre) {
        n_kopieren(grund, max, "gesperrt");
        return false;
    }
    grund[0] = 0;
    return true;
}

static void normal_json(const n_kern_t *k, n_json_t *j)
{
    if (!k->ll_normal) {
        nj_null(j);
        return;
    }
    nj_obj(j);
    nj_key(j, "kaffee");
    if (k->ll_kaffee.art == NW_ZAHL) nj_zahl(j, k->ll_kaffee.z);
    else nj_null(j);
    nj_key(j, "dampf");
    if (k->ll_dampf.art == NW_ZAHL) nj_zahl(j, k->ll_dampf.z);
    else nj_null(j);
    nj_obj_ende(j);
}

void nau_leerlauf_json(n_kern_t *k, n_json_t *j)
{
    char grund[280];
    bool frei = nau_frei(k, grund, sizeof grund);
    nj_obj(j);
    nj_kb(j, "verfuegbar", frei);
    nj_ks(j, "grund", frei ? NULL : grund);
    nj_ks(j, "phase", k->ll_phase);
    nj_ks(j, "ziel", k->ll_ziel);
    if (k->ll_rest_s >= 0) nj_ki(j, "rest_s", k->ll_rest_s);
    else nj_kn(j, "rest_s");
    nj_key(j, "normal");
    normal_json(k, j);
    nj_ks(j, "fenster", np_fenster_jetzt(k, k->ms));
    static const char *const regeln[][2] = {{"absenken_nach_min", "leerlauf.absenken_nach_min"},
                                            {"standby_nach_min", "leerlauf.standby_nach_min"},
                                            {"abgesenkt_kaffee_c", "leerlauf.abgesenkt_kaffee_c"},
                                            {"abgesenkt_dampf_c", "leerlauf.abgesenkt_dampf_c"}};
    for (size_t i = 0; i < sizeof regeln / sizeof regeln[0]; i++) {
        nj_key(j, regeln[i][0]);
        nk_regel_json(k, j, regeln[i][1]);
    }
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Standby in Stufen: Schritt
#define LL_V_STANDBY 1
#define LL_V_ABSENKEN 2
#define LL_V_WIEDER 4
#define LL_HEIZEN_MAX_MS (45 * 60000LL)   // wird sie nie „durchgewärmt“ (Fühler, Software von Rocket), zählt der Leerlauf ab hier trotzdem

void nau_leerlauf_neustart(n_kern_t *k)
{
    k->ll_lief = false;
    k->ll_ein_ms = k->ll_lokal_ms = k->ll_warm_ms = N_KEINE;
    k->ll_versucht = 0;
    n_kopieren(k->ll_phase, sizeof k->ll_phase, "inaktiv");
    k->ll_ziel = NULL;
    k->ll_rest_s = -1;
    k->ll_lokal_neu = false;
}

void nau_normal_vergessen(n_kern_t *k)
{
    k->ll_normal = false;
    k->ll_kaffee = k->ll_dampf = nw_null();
    k->ll_bezug_alt_da = false;
    k->ll_taste_alt = 0;
    k->ll_geaendert = true;   // speichern, sonst kämen die alten Sollwerte nach einem Neustart zurück
}

void nau_lokal_melden(n_kern_t *k) { k->ll_lokal_neu = true; }

// Während abgesenkt ist, am Display des Mainboards einen Sollwert gewählt: Der ist ab jetzt der normale dieses Kessels. Sonst
// schriebe „wiederherstellen“ den alten zurück.
void nau_normal_setzen(n_kern_t *k, int kessel, double soll)
{
    if (!k->ll_normal) return;
    *(kessel ? &k->ll_dampf : &k->ll_kaffee) = nw_zahl(soll);
    k->ll_geaendert = true;
}

// kern.py _lokal_erkennen: Bezug beginnt, Taste am Original (VP 0x1000 ≠ 0, neu). Eingespeiste Tasten zählen nicht, die
// kommen nie als Wert in VP 0x1000 an. Berührungen am eigenen Display und lokale Absichten melden nau_lokal_melden.
void nau_lokal_erkennen(n_kern_t *k)
{
    const n_wert_t *b = &k->wert[RP_W_BEZUG_LAEUFT];
    if (b->art == NW_BOOL) {
        if (b->b && k->ll_bezug_alt_da && !k->ll_bezug_alt) k->ll_lokal_neu = true;
        k->ll_bezug_alt = b->b;
        k->ll_bezug_alt_da = true;
    } else {
        k->ll_bezug_alt_da = false;
    }
    uint16_t t = 0;
    if (!nr_wort(&k->roh, 0x1000, &t)) t = 0;
    if (t && t != k->ll_taste_alt) k->ll_lokal_neu = true;
    k->ll_taste_alt = t;
}

static bool ll_zahl(const n_wert_t *w) { return w->art == NW_ZAHL; }

// Auf das, was die Maschine annimmt: Ein abgesenktes Soll unter der Grenze der Hauptplatine wird die Grenze, ein gemerktes darüber ebenso
static double ll_klemme(const n_kern_t *k, int art, double c)
{
    double lo, hi;
    return na_bereich(k, art, &lo, &hi) ? fmin(fmax(c, lo), hi) : c;
}

// Beobachtete Sollwerte unter den gemerkten normalen?
static bool ll_gesenkt(const n_kern_t *k)
{
    if (!k->ll_normal) return false;
    const n_wert_t *sk = &k->wert[RP_W_KESSEL_KAFFEE_SOLL], *sd = &k->wert[RP_W_KESSEL_DAMPF_SOLL];
    return (ll_zahl(sk) && ll_zahl(&k->ll_kaffee) && sk->z < ll_klemme(k, RP_A_SOLL_KAFFEE, k->ll_kaffee.z)) ||
           (ll_zahl(sd) && ll_zahl(&k->ll_dampf) && sd->z < ll_klemme(k, RP_A_SOLL_DAMPF, k->ll_dampf.z));
}

typedef struct {
    int art;           // RP_A_*
    bool mit_wert;
    int wert;
    const char *quelle;
    char anlass[48];
} ll_auftrag_t;

static void ll_ausfuehren(n_kern_t *k, const ll_auftrag_t *a)
{
    const char *label = k->v.absichten[a->art].label;
    char was[96];
    if (a->mit_wert) snprintf(was, sizeof was, "%s %d", label, a->wert);
    else snprintf(was, sizeof was, "%s", label);
    char grund[160], text[320];   // Journaltext ist ohnehin kürzer; klein halten (Stapel der takt-Aufgabe)
    const char *code = NULL;
    const n_wert_t w = nw_zahl(a->wert);
    const int st = nk_absicht(k, k->v.absichten[a->art].art, a->mit_wert ? &w : NULL, a->quelle, grund, sizeof grund, &code, NULL);
    if (st == 202) snprintf(text, sizeof text, "Leerlauf: %s (%s)", was, a->anlass);
    else snprintf(text, sizeof text, "Leerlauf: %s nicht möglich: %s", was, grund);
    nk_journal(k, "leerlauf", text);
}

bool nau_gesenkt(const n_kern_t *k) { return k->ll_lief && ll_gesenkt(k); }

void nau_beruehrt(n_kern_t *k)
{
    char grund[120];
    const char *code;
    // „Ein“ geht bis zur Hauptplatine: Auch ihr Standby zählt dann von vorn. Lehnt der Kern es ab (Sperre), zählt nur der Tipp
    if (!nau_gesenkt(k) || nk_absicht(k, "ein", NULL, "lokal", grund, sizeof grund, &code, NULL) != 202) nau_lokal_melden(k);
}

void nau_leerlauf_schritt(n_kern_t *k, int64_t ms)
{
    char grund[8];   // der Grund interessiert hier nicht (nur frei ja/nein), abgeschnitten reicht
    const bool frei = nau_frei(k, grund, sizeof grund);
    const bool lokal = k->ll_lokal_neu;
    k->ll_lokal_neu = false;
    const char *zs = nk_zustand_text(k);
    const bool laeuft = zs && (!strcmp(zs, "aufheizen") || !strcmp(zs, "bereit") || !strcmp(zs, "bezug"));
    if (laeuft && !k->ll_lief) {   // Ein-Flanke: neuer Abschnitt
        k->ll_ein_ms = ms;
        k->ll_warm_ms = N_KEINE;
        k->ll_versucht = 0;
    }
    k->ll_lief = laeuft;
    if (laeuft && k->ll_warm_ms == N_KEINE && (nk_durchgewaermt(k) || ms - k->ll_ein_ms >= LL_HEIZEN_MAX_MS)) k->ll_warm_ms = ms;
    if (lokal) {
        k->ll_lokal_ms = ms;
        k->ll_versucht = 0;
    }
    // 0 = aus (Standard). Absenken wirkt nur, wenn Standby aus ist oder später kommt.
    int64_t ab = (int64_t)nk_regel_zahl(k, "leerlauf.absenken_nach_min", 0) * 60000;
    const int64_t sb = (int64_t)nk_regel_zahl(k, "leerlauf.standby_nach_min", 0) * 60000;
    if (sb && ab >= sb) ab = 0;
    const char *fenster = np_fenster_jetzt(k, ms);
    const bool fenster_abg = fenster && !strcmp(fenster, "abgesenkt");
    if (!ab && !fenster_abg && k->ll_normal) {
        // Absenken aus: gemerkte „normale“ Sollwerte vergessen (auch die aus einem gescheiterten Versuch), sonst
        // schickt der Zweig „wiederherstellen“ bei der nächsten lokalen Bedienung von selbst Tasten
        k->ll_normal = false;
        k->ll_geaendert = true;
    }
    const bool gesenkt = ll_gesenkt(k);
    k->ll_ziel = NULL;
    k->ll_rest_s = -1;
    if (!frei || !laeuft) {
        n_kopieren(k->ll_phase, sizeof k->ll_phase, "inaktiv");
        return;
    }
    const n_wert_t *soll_k = &k->wert[RP_W_KESSEL_KAFFEE_SOLL], *soll_d = &k->wert[RP_W_KESSEL_DAMPF_SOLL];
    const int64_t ein = (k->ll_ein_ms == N_KEINE || k->ll_ein_ms == 0) ? ms : k->ll_ein_ms;
    const int64_t lok = k->ll_lokal_ms == N_KEINE ? 0 : k->ll_lokal_ms;
    const int64_t basis = ein > lok ? ein : lok;
    const int64_t ruhe = k->ll_warm_ms == N_KEINE ? 0 : ms - (basis > k->ll_warm_ms ? basis : k->ll_warm_ms);
    const char *ziel;
    int64_t rest = -1;   // < 0 = None
    bool rest_da = false;
    if (fenster && !strcmp(fenster, "bereit")) {
        ziel = "bereit";
    } else if (fenster && !strcmp(fenster, "abgesenkt")) {
        const bool kuerzlich = k->ll_lokal_ms != N_KEINE && k->ll_lokal_ms >= (k->ll_ein_ms == N_KEINE ? 0 : k->ll_ein_ms) &&
                               (ab == 0 || ms - k->ll_lokal_ms < ab);
        ziel = kuerzlich ? "bereit" : "abgesenkt";
        if (kuerzlich && ab) {
            rest = ab - (ms - k->ll_lokal_ms);
            rest_da = true;
        }
    } else if (sb && ruhe >= sb) {
        ziel = "standby";
        rest = 0;
        rest_da = true;
    } else if (ab && ruhe >= ab) {
        ziel = "abgesenkt";
        rest = sb - ruhe;
        rest_da = sb != 0;
    } else {
        ziel = "bereit";
        rest = (ab ? ab : sb) - ruhe;
        rest_da = (ab || sb);
    }
    k->ll_ziel = ziel;
    if (rest_da) {
        const long r = (long)nearbyint((double)rest / 1000.0);
        k->ll_rest_s = r > 0 ? (int32_t)r : 0;
    }

    ll_auftrag_t auf[2];
    int n = 0;
    if (!strcmp(ziel, "standby") && !(k->ll_versucht & LL_V_STANDBY)) {
        k->ll_versucht |= LL_V_STANDBY;
        auf[n] = (ll_auftrag_t){.art = RP_A_STANDBY, .quelle = "system"};
        snprintf(auf[n].anlass, sizeof auf[n].anlass, "Leerlauf %d min", (int)(sb / 60000));
        n++;
    } else if (!strcmp(ziel, "abgesenkt") && !gesenkt && !(k->ll_versucht & LL_V_ABSENKEN) && ll_zahl(soll_k)) {
        k->ll_versucht |= LL_V_ABSENKEN;
        if (!k->ll_normal) {
            k->ll_normal = true;
            k->ll_kaffee = *soll_k;
            k->ll_dampf = ll_zahl(soll_d) ? *soll_d : nw_null();
            k->ll_geaendert = true;   // erst speichern, dann senden
        }
        const char *quelle = fenster_abg ? "zeitplan" : "system";
        char anlass[48];
        if (fenster_abg) snprintf(anlass, sizeof anlass, "Zeitfenster abgesenkt");
        else snprintf(anlass, sizeof anlass, "Leerlauf %d min", (int)(ab / 60000));
        const struct {
            int art;
            const n_wert_t *ist, *norm;
            const char *regel;
        } l[2] = {{RP_A_SOLL_KAFFEE, soll_k, &k->ll_kaffee, "leerlauf.abgesenkt_kaffee_c"},
                  {RP_A_SOLL_DAMPF, soll_d, &k->ll_dampf, "leerlauf.abgesenkt_dampf_c"}};
        for (int i = 0; i < 2; i++) {
            const double r = nk_regel_zahl(k, l[i].regel, NAN);
            if (!ll_zahl(l[i].ist) || !ll_zahl(l[i].norm) || isnan(r)) continue;
            const int norm = (int)l[i].norm->z, reg = (int)r;
            const int ziel_c = (int)ll_klemme(k, l[i].art, norm < reg ? norm : reg);
            if (ziel_c < l[i].ist->z) {
                auf[n] = (ll_auftrag_t){.art = l[i].art, .mit_wert = true, .wert = ziel_c, .quelle = quelle};
                n_kopieren(auf[n].anlass, sizeof auf[n].anlass, anlass);
                n++;
            }
        }
    } else if (!strcmp(ziel, "bereit") && gesenkt && !(k->ll_versucht & LL_V_WIEDER)) {
        k->ll_versucht |= LL_V_WIEDER;
        const char *anlass = (k->ll_lokal_ms != N_KEINE && k->ll_lokal_ms >= basis) ? "lokale Bedienung" : "Ein bzw. Zeitfenster";
        const struct {
            int art;
            const n_wert_t *ist, *norm;
        } l[2] = {{RP_A_SOLL_KAFFEE, soll_k, &k->ll_kaffee}, {RP_A_SOLL_DAMPF, soll_d, &k->ll_dampf}};
        for (int i = 0; i < 2; i++) {
            if (!ll_zahl(l[i].ist) || !ll_zahl(l[i].norm)) continue;
            const int norm = (int)ll_klemme(k, l[i].art, l[i].norm->z);
            if (l[i].ist->z < norm) {
                auf[n] = (ll_auftrag_t){.art = l[i].art, .mit_wert = true, .wert = norm, .quelle = "system"};
                n_kopieren(auf[n].anlass, sizeof auf[n].anlass, anlass);
                n++;
            }
        }
    } else if (!strcmp(ziel, "bereit") && !gesenkt && k->ll_normal) {
        k->ll_normal = false;   // wiederhergestellt (beobachtet) oder nie abgesenkt
        k->ll_geaendert = true;
    }
    n_kopieren(k->ll_phase, sizeof k->ll_phase, gesenkt ? "abgesenkt" : "bereit");

    if (nau_speichern_noetig(k)) nk_einstellungen_speichern(k);   // gemerkte Sollwerte liegen sicher, bevor gesendet wird
    for (int i = 0; i < n; i++) ll_ausfuehren(k, &auf[i]);
}

// ------------------------------------------------------------------ Schritt, Meldungen, Speicher
// kern.py _automationen_werte
void nau_werte(n_kern_t *k, int64_t ms, n_wert_t *abgel)
{
    if (ms >= UHR_GUELTIG_MS && k->v.n_wartung) {
        int64_t g = 0;
        bool hat_g = nv_verwertbar_status(k->v.werte[RP_W_BEZUG_GESAMT].status) &&
                     bezug_gesamt(&abgel[RP_W_BEZUG_GESAMT], &g);
        wartung_schritt(k, ms, hat_g, g, abgel);
    } else {
        for (int i = 0; i < k->v.n_wartung; i++) abgel[k->v.wartung[i].seit] = abgel[k->v.wartung[i].faellig] = nw_null();
        abgel[RP_W_WARTUNG_FAELLIG] = nw_null();
    }
    if (k->bs_zaehler && ms - k->bs_boot_ms >= bs_fenster(k)) {   // stabil gelaufen: Zählung neu
        k->bs_zaehler = 0;
        k->bs_geaendert = true;
    }
    abgel[RP_W_BOOTSCHUTZ_AKTIV] = nw_bool(k->bs_aktiv);
    abgel[RP_W_BOOTSCHUTZ_NEUSTARTS] = nw_zahl(k->bs_zaehler);
    abgel[RP_W_LEERLAUF_PHASE] = nw_text(k->ll_phase);
    abgel[RP_W_LEERLAUF_REST_S] = k->ll_rest_s >= 0 ? nw_zahl(k->ll_rest_s) : nw_null();
}

void nau_meldungen_json(n_kern_t *k, n_json_t *j, int rang)
{
    if (rang == 1 && k->bs_aktiv) {
        int n = k->bs_zaehler > bs_grenze(k) ? (int)k->bs_zaehler : bs_grenze(k);
        char text[320];
        snprintf(text, sizeof text,
                 "Sicherer Modus: ESP ist %d-mal in Folge unerwartet neu gestartet. Nur Anzeige und Tasten am Display; "
                 "Automationen, Zeitpläne, Fern-Ein und Sollwerte aus, Web und Matter nur lesend. Zurücksetzen unter Admin.",
                 n);
        nj_obj(j);
        nj_ks(j, "id", "bootschutz");
        nj_ks(j, "stufe", "warnung");
        nj_kms(j, "seit_ms", k->bs_seit_ms);
        nj_ks(j, "text", text);
        nj_obj_ende(j);
    }
    if (rang == 2) {
        char text[400];
        if (wartung_meldung(k, text, sizeof text)) {
            if (k->w_meldung_ms == N_KEINE) k->w_meldung_ms = k->ms;
            nj_obj(j);
            nj_ks(j, "id", "wartung");
            nj_ks(j, "stufe", "hinweis");
            nj_ks(j, "text", text);
            nj_ki(j, "seit_ms", k->w_meldung_ms);
            nj_obj_ende(j);
        } else {
            k->w_meldung_ms = N_KEINE;
        }
    }
}

bool nau_speichern_noetig(n_kern_t *k)
{
    return k->w_geaendert || k->bs_geaendert || k->ll_geaendert ||
           (k->gs_geaendert_ms != N_KEINE && k->ms - k->gs_geaendert_ms >= GS_RUHE_MS);
}

// In ein offenes Objekt der Einstellungen: "wartung", "leerlauf", "bootschutz"
void nau_daten_json(n_kern_t *k, n_json_t *j)
{
    k->w_geaendert = k->bs_geaendert = k->ll_geaendert = false;
    k->gs_geaendert_ms = N_KEINE;
    nj_key(j, "wartung");
    nj_obj(j);
    for (int i = 0; i < k->v.n_wartung; i++) {
        if (!k->w[i].da) continue;
        nj_key(j, k->v.wartung[i].art);
        nj_obj(j);
        nj_ki(j, "ms", k->w[i].ms);
        if (k->w[i].gesamt == N_KEINE) nj_kn(j, "gesamt");
        else nj_ki(j, "gesamt", k->w[i].gesamt);
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
    nj_key(j, "leerlauf");
    nj_obj(j);
    nj_key(j, "normal");
    normal_json(k, j);
    nj_obj_ende(j);
    nj_key(j, "gespeichert");   // letzte Wörter VP 1101/1103/1104/1105, nach einem Neustart bis zur Meldung der Maschine
    nj_obj(j);
    for (int i = 0; i < GS_N; i++) {
        if (!k->gs_da[i]) continue;
        char adr[8];
        snprintf(adr, sizeof adr, "%04X", GS_ADR[i]);
        nj_ki(j, adr, k->gs_wort[i]);
    }
    nj_obj_ende(j);
    if (k->quelle_eigen) nj_kb(j, "quelle_eigen", true);   // nur Trägerplatine mit eigener Software auf der Originalplatine
    nj_key(j, "bootschutz");
    nj_obj(j);
    nj_ki(j, "zaehler", k->bs_zaehler);
    nj_kb(j, "aktiv", k->bs_aktiv);
    nj_kms(j, "seit_ms", k->bs_seit_ms);
    nj_obj_ende(j);
}

static bool ganz(const cJSON *x) { return cJSON_IsNumber(x) && x->valuedouble == (double)(int64_t)x->valuedouble; }

void nau_laden(n_kern_t *k, const cJSON *d)
{
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(d, "wartung");
    for (int i = 0; cJSON_IsObject(w) && i < k->v.n_wartung; i++) {
        const cJSON *s = cJSON_GetObjectItemCaseSensitive(w, k->v.wartung[i].art);
        const cJSON *ms = cJSON_GetObjectItemCaseSensitive(s, "ms"), *g = cJSON_GetObjectItemCaseSensitive(s, "gesamt");
        if (!cJSON_IsObject(s) || !ganz(ms)) continue;
        k->w[i].da = true;
        k->w[i].ms = (int64_t)ms->valuedouble;
        k->w[i].gesamt = ganz(g) ? (int64_t)g->valuedouble : N_KEINE;
    }
    const cJSON *l = cJSON_GetObjectItemCaseSensitive(d, "leerlauf");
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(l, "normal");
    if (cJSON_IsObject(l) && cJSON_IsObject(n)) {
        const cJSON *kf = cJSON_GetObjectItemCaseSensitive(n, "kaffee"), *dp = cJSON_GetObjectItemCaseSensitive(n, "dampf");
        k->ll_normal = true;
        k->ll_kaffee = cJSON_IsNumber(kf) ? nw_zahl(kf->valuedouble) : nw_null();
        k->ll_dampf = cJSON_IsNumber(dp) ? nw_zahl(dp->valuedouble) : nw_null();
    }
    const cJSON *gs = cJSON_GetObjectItemCaseSensitive(d, "gespeichert");
    for (int i = 0; cJSON_IsObject(gs) && i < GS_N; i++) {
        char adr[8];
        snprintf(adr, sizeof adr, "%04X", GS_ADR[i]);
        const cJSON *x = cJSON_GetObjectItemCaseSensitive(gs, adr);
        if (cJSON_IsNumber(x) && x->valuedouble >= 0 && x->valuedouble <= 0xFFFF && x->valuedouble == (int)x->valuedouble) {
            k->gs_da[i] = true;
            k->gs_wort[i] = (uint16_t)x->valuedouble;
        }
    }
    k->quelle_eigen = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(d, "quelle_eigen"));
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(d, "bootschutz");
    if (cJSON_IsObject(b)) {
        const cJSON *z = cJSON_GetObjectItemCaseSensitive(b, "zaehler"), *a = cJSON_GetObjectItemCaseSensitive(b, "aktiv");
        const cJSON *s = cJSON_GetObjectItemCaseSensitive(b, "seit_ms");
        int64_t zz = cJSON_IsNumber(z) ? (int64_t)z->valuedouble : 0;
        k->bs_zaehler = (int32_t)(zz > 0 ? zz : 0);
        k->bs_aktiv = cJSON_IsTrue(a) || (cJSON_IsNumber(a) && a->valuedouble != 0);
        k->bs_seit_ms = cJSON_IsNumber(s) ? (int64_t)s->valuedouble : N_KEINE;
    }
}

void nau_zeitsprung(n_kern_t *k, int64_t d)
{
    k->bs_boot_ms += d;
    if (k->ll_ein_ms != N_KEINE) k->ll_ein_ms += d;
    if (k->ll_lokal_ms != N_KEINE) k->ll_lokal_ms += d;
    if (k->ll_warm_ms != N_KEINE) k->ll_warm_ms += d;
    if (k->bs_seit_jetzt && k->bs_seit_ms != N_KEINE) k->bs_seit_ms += d;
    for (int i = 0; i < k->v.n_wartung; i++) {   // „erledigt“ vor dem Stellen der Uhr: sonst läge der Anker 1970
        if (!k->w[i].da || k->w[i].ms >= UHR_GUELTIG_MS) continue;
        k->w[i].ms += d;
        k->w_geaendert = true;
    }
}
