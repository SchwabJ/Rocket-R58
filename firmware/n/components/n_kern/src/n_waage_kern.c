// Waage im Kern (n_waage_kern.h): füttert den Rechenkern n_waage.c aus dem STATUS der Hauptplatine und von der Waage, schickt
// BEZUG_STOP, trägt das Ergebnis ins Logbuch nach und zeigt alles unter regel.waage und /api/v1/regel/waage.
//
// Ein Bezug endet von selbst nur über RR_B_BEZUG_STOP. Lehnt die Hauptplatine ab oder kommt der Befehl nicht an, wird er nicht
// wiederholt: Der Bezug läuft von Hand weiter, seine Höchstdauer überwacht die Hauptplatine.
#include "n_waage_kern.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_funk.h"
#include "n_geraete.h"
#include "n_intern.h"

#define ANTWORT_MS 2000              // so lange auf die Antwort zu BEZUG_STOP
#define SENDEN_MS 1000               // so lange versuchen, den Befehl einzureihen
#define EINTRAG_MS 5000              // so lange nach dem Wiegen auf den Eintrag im Logbuch warten (Spülen bekommt keinen)
#define KURVE_MS 500
#define DOSIS_ABWEICHUNG 0.30        // so weit darf das gewogene Kaffeemehl neben der eingestellten Menge liegen, darüber ist es ein Messfehler
#define DOSIS_MIN_G 5.0              // Grenzen, wenn keine Menge eingestellt ist
#define DOSIS_MAX_G 40.0
#define PLATINE 0x80000000u         // Kennung der Waage auf der Platine: Beim Wechsel der Quelle setzt n_waage.c neu an

typedef struct n_waage_kern {
    nwg_t g;
    nwk_netz_t netz;
    // Waage der Ersatzplatine
    uint32_t platine_start, platine_nr, platine_ms;
    bool platine_da;
    // Einstellungen, gelesen solange kein Bezug läuft
    nwg_wahl_t wahl;
    uint32_t rezept;
    uint8_t ziel_quelle;             // nwk_quelle_text()
    bool ende_rezept;                // Ende-Art kommt aus dem Rezept
    bool tropfen_ersetzt;            // „ab dem ersten Tropfen“ ohne Notgrenze: zählt wie die Anzeige
    double dosis_g;
    uint16_t gewogen_dg;             // Kaffeemehl für den nächsten Kaffee in 0,1 g, 0 = nicht gewogen
    bool dosis_gemessen;             // dosis_g ist die gewogene Menge
    int32_t ziel_hand_cg;            // für diesen Bezug gestellt, −1 = nicht
    bool von_hand;                   // „diesen Bezug von Hand beenden“
    // Bezug
    bool bezug, ziel_gemeldet, stopp_gesendet, stopp_abgelehnt, war_da;
    int64_t b_wand;                  // k->ms beim Hebel
    int64_t b_ms;
    bool senden;                     // BEZUG_STOP steht noch aus
    int64_t senden_ms, gesendet_ms;
    uint32_t job;
    // Logbuch
    int8_t neustart;
    int16_t rest_s;
    uint32_t eintrag_nr;             // Eintrag des laufenden oder austropfenden Bezugs
    nrz_wiegung_t w;                 // wird gerade gefüllt
    bool offen;                      // fertig wartet auf seinen Eintrag und auf das Schreiben
    int64_t offen_ms;
    nrz_wiegung_t fertig;
    int64_t kurve_t;
    int64_t spritz_ms;               // dann nachsehen, was nach „Hebel runter“ noch auf die Waage kam, 0 = nichts vor
    int32_t spritz_cg;               // Anzeige der Waage bei „Hebel runter“
    bool speichern;
    uint8_t art;                     // Ende des Bezugs, wie eingestellt (nwg_art_t). wahl.art ist, was n_waage.c davon sieht
    nfk_verzug_t verzug;             // der Funkwaage im laufenden Bezug
} nwk_t;

// ------------------------------------------------------------------ Wörter der Schnittstelle
static const char *wort(const char *const *t, int n, int i) { return i >= 0 && i < n ? t[i] : NULL; }
static const char *const ART[NWG_ART_ANZAHL] = {"aus", "gewicht", "zeit", "zuerst", "verhaeltnis"};
const char *nwk_art_text(int art) { return wort(ART, NWG_ART_ANZAHL, art); }
int nwk_art(const char *t)
{
    for (int i = 0; t && i < NWG_ART_ANZAHL; i++)
        if (!strcmp(t, ART[i])) return i;
    return -1;
}
const char *nwk_stopp_text(int s)
{
    static const char *const T[] = {NULL, "gewicht", "zeit", "notgrenze"};
    return wort(T, 4, s);
}
const char *nwk_hinweis_text(int h)
{
    // Schlüssel für die App (firmware/n/web/waage.js, HINWEIS). Unbekannte Werte liefern NULL
    static const char *const T[NWG_H_ANZAHL] = {NULL, "feiner", "groeber", "mehr_kaffee", "weniger_kaffee"};
    return wort(T, NWG_H_ANZAHL, h);
}
const char *nwk_grund_text(int g)
{
    static const char *const T[NWG_AUS_ANZAHL] = {NULL, "waage_weg", "tasse_weg", "stoss", "waage_neu", "abgelehnt", "waage_aus", "tariert", "lief_schon"};
    return wort(T, NWG_AUS_ANZAHL, g);
}

// ------------------------------------------------------------------ Leben
void nwk_neu(n_kern_t *k)
{
    nwk_t *x = (nwk_t *)calloc(1, sizeof *x);
    k->wk = x;
    if (!x) return;
    nwg_init(&x->g, NULL);
    x->dosis_g = NAN;
    x->ziel_hand_cg = -1;
    x->neustart = -1;
    x->rest_s = -1;
}

void nwk_frei(n_kern_t *k)
{
    free(k->wk);
    k->wk = NULL;
}

static void bezug_vergessen(nwk_t *x)
{
    x->bezug = x->senden = x->offen = false;
    x->job = 0;
    x->ziel_hand_cg = -1;
    x->von_hand = false;
}

void nwk_loesen(n_kern_t *k)
{
    nwk_t *x = k->wk;
    if (!x) return;
    nwg_getrennt(&x->g);
    bezug_vergessen(x);
}

// ------------------------------------------------------------------ Vom Treiber
void n_waage_netz(n_kern_t *k, const nwk_netz_t *n)
{
    if (k->wk) k->wk->netz = *n;
}

const char *n_waage_eigener_name(const n_kern_t *k) { return k->wk && k->wk->netz.eingerichtet ? k->wk->netz.eigen : ""; }

void n_waage_probe(n_kern_t *k, int64_t mono_ms, const nwg_probe_t *p)
{
    if (!k->wk) return;
    nwg_probe_t q = *p;
    q.start &= ~PLATINE;
    if (k->wk->g.phase != NWG_RUHE && k->wk->g.offen) nfk_verzug_wert(&k->wk->verzug, mono_ms, q.start, q.ms);
    nwg_probe(&k->wk->g, mono_ms, &q);
}

void n_waage_tara(n_kern_t *k, int64_t mono_ms, bool sprung)
{
    if (k->wk) (sprung ? nwg_tara_sprung : nwg_tara)(&k->wk->g, mono_ms);
}

void n_waage_an(n_kern_t *k, int neustart, int rest_s)
{
    if (!k->wk) return;
    k->wk->neustart = (int8_t)(neustart < 0 ? -1 : neustart > 0);
    k->wk->rest_s = (int16_t)(rest_s < 0 || rest_s > 32767 ? -1 : rest_s);
}

// Das Rezept entscheidet, ohne aktives die allgemeine Einstellung: Endet der Bezug (auch) nach Gewicht, schaltet der Hebel die Waage ein
bool nwk_beim_bezug(n_kern_t *k)
{
    const uint8_t art = nwk_ende_art(k, nrz_aktiv(k));
    return art == NWG_ART_GEWICHT || art == NWG_ART_ZUERST || art == NWG_ART_VERHAELTNIS;
}

nwk_stand_t nwk_stand(const n_kern_t *k)
{
    const nwk_t *x = k->wk;
    int32_t cg;
    if (!x || !k->rg || (!x->netz.eingerichtet && !x->platine_da)) return NWK_S_KEINE;
    if (x->netz.eingerichtet && !x->netz.verbunden) return NWK_S_GETRENNT;
    if (x->g.aus && x->g.da) return NWK_S_AUS;
    if (nwg_letzter(&x->g, k->rg->jetzt_ms, &cg)) return NWK_S_AN;
    return !x->netz.eingerichtet ? NWK_S_KEINE : x->netz.schlaeft ? NWK_S_AUS : NWK_S_STILL;
}

void n_waage_akku_setzen(n_kern_t *k, nwk_waage_t w, const nwz_akku_t *a)
{
    if (nwz_akku_warnung(a) && !nwz_akku_warnung(&k->akku[w])) k->akku_seit_ms[w] = k->ms;
    k->akku[w] = *a;
}

bool n_waage_akku_warnung(const n_kern_t *k, nwk_waage_t w)
{
    return nwz_akku_warnung(&k->akku[w]) && !strcmp(nk_regel_text(k, "waage.akku_warnung", "an"), "an");
}

bool n_waage_maschine(n_kern_t *k, nwk_maschine_t *m)
{
    memset(m, 0, sizeof *m);
    m->bekannt = n_kern_hebel(k, &m->standby, &m->hebel);
    m->bezug = m->bekannt && k->rg->status.zustand == RR_Z_BEZUG;
    m->misst = n_waage_bezug(k);
    m->ohne = !nwk_beim_bezug(k);
    m->ratio = nwk_ende_art(k, nrz_aktiv(k)) == NWG_ART_VERHAELTNIS;
    m->aus_nach_min = (uint8_t)nk_regel_zahl(k, "waage.aus_nach_min", 2);
    return m->bekannt;
}

bool n_waage_bezug(const n_kern_t *k) { return k->wk && (k->wk->bezug || k->wk->g.phase != NWG_RUHE); }

// ------------------------------------------------------------------ Einstellungen
uint8_t nwk_ende_art(const n_kern_t *k, const nrz_rezept_t *rz)
{
    const int art = rz && rz->ende_art ? rz->ende_art - 1 : nwk_art(nk_regel_text(k, "shot.ende_art", "aus"));
    return (uint8_t)(art < 0 ? NWG_ART_AUS : art);
}

int nwk_ende_s(n_kern_t *k, const nrz_rezept_t *rz)
{
    return rz && rz->ende_s ? rz->ende_s : rz && rz->bis ? rz->bis : (int)lround(nk_regel_zahl(k, "shot.ende_s", 35));
}

// Passt das gewogene Kaffeemehl zur eingestellten Menge? NAN = keine eingestellt
static bool dosis_passt(double g, double soll)
{
    return soll > 0 ? fabs(g - soll) <= soll * DOSIS_ABWEICHUNG : g >= DOSIS_MIN_G && g <= DOSIS_MAX_G;
}

static double dosis_soll(n_kern_t *k)
{
    const nrz_rezept_t *rz = nrz_aktiv(k);
    return rz && rz->dosis ? rz->dosis / 10.0 : nk_regel_zahl(k, "shot.dosis_doppelt_g", NAN);
}

static void wahl_lesen(n_kern_t *k, nwk_t *x)
{
    const nrz_rezept_t *rz = nrz_aktiv(k);
    nwg_wahl_t w = {0};
    x->rezept = rz ? rz->id : 0;
    x->ziel_quelle = 0;
    const double g = nk_regel_zahl(k, "shot.ausbeute_g", NAN);
    if (rz && rz->ausbeute) {
        w.ziel_cg = (int32_t)rz->ausbeute * 10;
        x->ziel_quelle = 1;
    } else if (!isnan(g)) {
        w.ziel_cg = (int32_t)lround(g * 100.0);
        x->ziel_quelle = 2;
    }
    x->art = nwk_ende_art(k, rz);
    // Gemessen geht vor eingestellt. Bei Brew Ratio folgt das Ziel dem gewogenen Kaffeemehl, sonst steht es fest
    x->dosis_g = dosis_soll(k);
    x->dosis_gemessen = x->gewogen_dg && dosis_passt(x->gewogen_dg / 10.0, x->dosis_g);
    if (x->dosis_gemessen) {
        const double g_neu = x->gewogen_dg / 10.0;
        if (x->art == NWG_ART_VERHAELTNIS && w.ziel_cg && x->dosis_g > 0) {
            w.ziel_cg = 10 * (int32_t)lround(w.ziel_cg / 10.0 * g_neu / x->dosis_g);
            x->ziel_quelle = 4;
        }
        x->dosis_g = g_neu;
    }
    if (x->ziel_hand_cg >= 0) {
        w.ziel_cg = x->ziel_hand_cg;
        x->ziel_quelle = w.ziel_cg ? 3 : 0;
    }
    x->ende_rezept = rz && rz->ende_art;
    w.art = x->art == NWG_ART_VERHAELTNIS ? NWG_ART_GEWICHT : x->art;
    w.ziel_ms = (uint32_t)nwk_ende_s(k, rz) * 1000u;
    w.zeit_ersatz = x->art == NWG_ART_VERHAELTNIS;
    w.grenze_ms = (uint32_t)lround(nk_regel_zahl(k, "shot.ende_notgrenze_s", 0) * 1000.0);
    w.ab_tropfen = !strcmp(nk_regel_text(k, "shot.ende_ab", "hebel"), "tropfen");
    // Ohne Waage gibt es keinen ersten Tropfen. Ohne Notgrenze endete der Bezug dann nie von selbst
    x->tropfen_ersetzt = w.ab_tropfen && !w.grenze_ms;
    if (x->tropfen_ersetzt) w.ab_tropfen = false;
    const double von = rz && rz->von ? rz->von : nk_regel_zahl(k, "shot.ziel_von_s", NAN);
    w.schnell_ms = isnan(von) ? 0 : (uint32_t)lround(von * 1000.0);
    // Für die Empfehlung nach dem Bezug. Maßstab ist die Menge aus dem Rezept, nicht die gemessene, und sie
    // bleibt unangetastet, auch wenn x->dosis_g oben auf die gemessene Menge gesetzt wurde. Bei Brew Ratio
    // folgt nur das Ziel der gemessenen Menge, die Empfehlung vergleicht immer mit dem Rezept.
    // Spülen braucht kein Kaffeemehl und bekommt deshalb keine Dosis mit auf den Weg.
    const double soll_dosis = dosis_soll(k);
    w.dosis_ist_dg = k->l.reinigung_an ? 0 : x->gewogen_dg;
    w.dosis_soll_dg = (uint16_t)(soll_dosis > 0 && soll_dosis < 6500 ? lround(soll_dosis * 10.0) : 0);
    w.ohne_empfehlung = strcmp(nk_regel_text(k, "shot.empfehlung", "an"), "an") != 0;
    w.empf_dosis_prozent = (uint8_t)nk_regel_zahl(k, "shot.empfehlung_dosis_prozent", 0);
    w.empf_zeit_prozent = (uint8_t)nk_regel_zahl(k, "shot.empfehlung_zeit_prozent", 0);
    x->wahl = w;
    x->g.lernen_an = strcmp(nk_regel_text(k, "shot.ende_lernen", "an"), "an") == 0;
}

const char *nwk_quelle_text(int quelle)
{
    static const char *const T[] = {NULL, "rezept", "regel", "bezug", "dosis"};
    return quelle > 0 && quelle < 5 ? T[quelle] : NULL;
}

int32_t nwk_ziel(const n_kern_t *k, uint8_t *quelle)
{
    const nwk_t *x = k->wk;
    *quelle = x ? x->ziel_quelle : 0;
    return x ? x->wahl.ziel_cg : 0;
}

void nwk_ende(const n_kern_t *k, bool *stopp, bool *ziel)
{
    *stopp = k->wk && k->wk->stopp_gesendet && !k->wk->stopp_abgelehnt;
    *ziel = k->wk && k->wk->ziel_gemeldet;
}

// ------------------------------------------------------------------ Kurve
static void kurve(nwk_t *x, int64_t ms)
{
    nrz_wiegung_t *w = &x->w;
    if (x->g.phase == NWG_RUHE || !x->g.offen || ms < x->kurve_t) return;
    if (w->kurve_n == NRZ_KURVE) {   // langer Bezug: jeder zweite Punkt, dafür doppelter Abstand
        for (int i = 0; i < NRZ_KURVE / 2; i++) w->kurve[i] = w->kurve[2 * i];
        w->kurve_n = NRZ_KURVE / 2;
        w->kurve_ms = (uint16_t)(w->kurve_ms * 2);
        x->kurve_t += w->kurve_ms / 2;
        if (ms < x->kurve_t) return;
    }
    int32_t cg;
    const bool da = nwg_netto(&x->g, &cg) && nwg_frisch(&x->g, ms) && cg > -300000 && cg < 300000;
    w->kurve[w->kurve_n++] = da ? (int16_t)(cg / 10) : INT16_MIN;
    x->kurve_t += w->kurve_ms;
}

static uint16_t ds(uint32_t ms) { return (uint16_t)(ms / 100 > 65535 ? 65535 : ms / 100); }

static void ergebnis(nwk_t *x, int64_t ms)
{
    const nwg_erg_t *e = &x->g.erg;
    nrz_wiegung_t *w = &x->w;
    w->end_cg = e->gewogen ? e->end_cg : INT32_MIN;
    w->stopp_cg = e->stopp_cg;
    w->ziel_dg = (uint16_t)(e->ziel_cg / 10);
    w->stopp = (uint8_t)e->stopp;
    w->hinweis = (uint8_t)e->hinweis;
    w->grund = (uint8_t)e->grund;
    w->gelernt = e->gelernt;
    w->ungenau = e->ungenau;
    w->shot_ds = ds(e->shot_ms);
    w->tropf_ds = ds(e->tropf_ms);
    w->hebel_ds = ds(e->hebel_ms);
    w->fluss_cgs = (uint16_t)(e->fluss > 0 && e->fluss < 600 ? e->fluss * 100.0f : 0);
    w->neustart = x->neustart;
    w->rest_s = x->rest_s;
    // Ohne Waage und ohne Stopp gibt es nichts nachzutragen
    x->offen = e->gewogen || e->stopp != NWG_S_KEINER || x->war_da;
    x->offen_ms = ms;
    x->fertig = *w;
    x->fertig.nr = x->eintrag_nr;
    if (e->gelernt) x->speichern = true;
}

// ------------------------------------------------------------------ Takt
static void beenden(n_kern_t *k, nwk_t *x, int64_t ms)
{
    x->senden = true;
    x->senden_ms = ms;
    const nwg_erg_t *e = &x->g.erg;
    char t[160];
    if (e->stopp == NWG_S_GEWICHT)
        snprintf(t, sizeof t, "Bezug beendet: %.1f g in der Tasse, mit dem Nachtropfen %.1f g erwartet, Ziel %.1f g", e->stopp_cg / 100.0,
                 e->stopp_cg / 100.0 + (double)nwg_nachlauf(&x->g, e->fluss, x->rezept), x->wahl.ziel_cg / 100.0);
    else if (e->stopp == NWG_S_ZEIT) snprintf(t, sizeof t, "Bezug nach %.1f s beendet, wie eingestellt", e->shot_ms / 1000.0);
    else snprintf(t, sizeof t, "Bezug nach %.1f s an der Notgrenze beendet", e->dauer_ms / 1000.0);
    nk_journal(k, "bezug", t);
    if (e->stopp == NWG_S_GEWICHT && !x->ziel_gemeldet) {
        x->ziel_gemeldet = true;
        n_geraete_signal(k, NG_SIG_ZIEL_ERREICHT);
    }
}

static void gescheitert(n_kern_t *k, nwk_t *x, const char *warum)
{
    x->senden = false;
    x->job = 0;
    x->stopp_abgelehnt = true;
    nwg_abgelehnt(&x->g);
    char t[160];
    snprintf(t, sizeof t, "Bezug ließ sich nicht beenden (%s), bitte den Hebel umlegen", warum);
    nk_journal(k, "bezug", t);
}

static void stopp_schritt(n_kern_t *k, nwk_t *x, int64_t ms)
{
    if (x->senden) {
        if (!x->bezug) {             // inzwischen von Hand beendet
            x->senden = false;
        } else if ((x->job = n_regel_befehl(k->rg, RR_B_BEZUG_STOP, 0, 0)) != 0) {
            x->senden = false;
            x->stopp_gesendet = true;
            x->gesendet_ms = ms;
        } else if (ms - x->senden_ms >= SENDEN_MS) {
            gescheitert(k, x, "keine Verbindung zur Hauptplatine");
        }
        return;
    }
    if (!x->job) return;
    const nrg_job_t *j = n_regel_job(k->rg, x->job);
    if (!x->bezug) x->job = 0;       // beendet, gleich wodurch
    else if (j && j->stand == NRG_J_FERTIG && j->ergebnis != RR_OK) gescheitert(k, x, n_regel_ergebnis_text(j->ergebnis));
    else if (ms - x->gesendet_ms >= ANTWORT_MS) gescheitert(k, x, "keine Antwort der Hauptplatine");
}

static void auto_aus_melden(n_kern_t *k, const nwk_t *x)
{
    static const char *const T[NWG_AUS_ANZAHL] = {
        [NWG_AUS_WAAGE_WEG] = "Waage nicht zu hören",
        [NWG_AUS_TASSE_WEG] = "Tasse weggenommen",
        [NWG_AUS_STOSS] = "Gewicht auf der Waage verändert",
        [NWG_AUS_NEUSTART] = "Waage neu gestartet",
        [NWG_AUS_ABGESCHALTET] = "Waage ging aus",
        [NWG_AUS_TARA] = "Waage tariert",
    };
    const nwg_aus_t g = x->g.grund;
    if (!T[g] || (g == NWG_AUS_WAAGE_WEG && !x->war_da)) return;   // ohne Waage in Betrieb ist das keine Meldung wert
    const bool zeit = x->wahl.art == NWG_ART_ZUERST || x->wahl.grenze_ms;
    char t[160];
    snprintf(t, sizeof t, "%s. %s", T[g], g == NWG_AUS_WAAGE_WEG && !x->g.null_weg ? "Das Gewicht zählt erst wieder, wenn sie da ist"
                                         : zeit                                      ? "Dieser Bezug endet nur noch nach Zeit"
                                                                                     : "Dieser Bezug endet von Hand");
    nk_journal(k, "bezug", t);
}

// Wie gut die Werte ankamen. Ab 1,6 s Pause rechnet der Bezug ohne Waage weiter (n_waage.c, RECHNE_MS)
static void verzug_melden(n_kern_t *k, nwk_t *x)
{
    int p, h;
    if (nfk_verzug(&x->verzug, &p, &h)) {
        char t[160];
        snprintf(t, sizeof t, "Waage: %u Werte, Verzug meist bis %d ms, höchstens %d ms, längste Pause %d ms", (unsigned)x->verzug.n, p, h, (int)x->verzug.pause_ms);
        nk_journal(k, "waage", t);
    }
    nfk_verzug_neu(&x->verzug);
}

// Beleg im Journal: Das Wasser aus der Brühgruppe trifft den Träger und zählt nicht
static void spritzer_melden(n_kern_t *k, nwk_t *x, int64_t ms)
{
    if (!x->spritz_ms || ms < x->spritz_ms) return;
    x->spritz_ms = 0;
    const int32_t mehr = x->g.letzt_cg - x->spritz_cg;
    if (x->g.phase != NWG_RUHE || !nwg_frisch(&x->g, ms) || mehr < -100 || mehr > 3000) return;   // Tasse schon weg
    char t[160];
    snprintf(t, sizeof t, "Gewogen bis „Hebel runter“: %.1f g. Danach kamen %.1f g Wasser und Tropfen dazu, sie zählen nicht", x->g.erg.end_cg / 100.0,
             mehr / 100.0);
    nk_journal(k, "waage", t);
}

void nwk_status(n_kern_t *k, const rr_status_t *s, int64_t ms)
{
    nwk_t *x = k->wk;
    if (!x) return;
    // Waage der Ersatzplatine, wenn keine Funkwaage eingerichtet ist
    x->platine_da = s->waage_cg != INT32_MIN;
    if (x->platine_da && !x->netz.eingerichtet) {
        if (!x->platine_nr || s->laufzeit_ms < x->platine_ms) x->platine_start++;
        x->platine_ms = s->laufzeit_ms;
        nwg_probe(&x->g, ms, &(nwg_probe_t){.start = x->platine_start | PLATINE, .nr = ++x->platine_nr, .ms = (uint32_t)ms, .cg = s->waage_cg, .ok = true});
    }
    const bool bezug = s->zustand == RR_Z_BEZUG;
    if (s->zustand == RR_Z_STANDBY) x->gewogen_dg = 0;   // liegt bis morgen nicht im Sieb
    if (bezug && !x->bezug) {
        x->bezug = true;
        x->ziel_gemeldet = x->stopp_gesendet = x->stopp_abgelehnt = false;
        x->b_wand = k->ms;
        x->b_ms = ms;
        x->job = 0;
        x->senden = false;
    } else if (!bezug && x->bezug) {
        x->bezug = false;
        x->ziel_hand_cg = -1;        // galt nur für diesen Bezug
        // Das gewogene Kaffeemehl ist verbraucht. Spülen und Rückspülen brauchen keins
        if (!k->l.reinigung_an && ms - x->b_ms >= lround(nk_regel_zahl(k, "bezugsklassen.spuelen_bis_s", 8) * 1000.0)) x->gewogen_dg = 0;
        x->von_hand = false;
    }
    const nwg_lage_t l = {.bezug = bezug,
                          .hebel = s->eingaenge >> RR_I_HEBEL & 1u,
                          .pumpe = s->ausgaenge >> RR_A_PUMPE & 1u,
                          .automatik = !x->von_hand && !k->l.reinigung_an,
                          .shot_ms = s->bezug_ds * 100u,
                          .rezept = x->rezept,
                          .wahl = x->wahl};
    const bool lief = x->g.phase != NWG_RUHE && x->g.offen;
    const uint32_t e = nwg_takt(&x->g, ms, &l);
    if (!lief && x->g.offen) {       // Hebel gerade oben
        memset(&x->w, 0, sizeof x->w);
        x->w.kurve_ms = KURVE_MS;
        x->w.art = l.automatik ? x->art : NWG_ART_AUS;
        x->w.dosis_dg = (uint16_t)(!isnan(x->dosis_g) && x->dosis_g > 0 && x->dosis_g < 6500 ? lround(x->dosis_g * 10.0) : 0);
        x->w.dosis_eingestellt = x->w.dosis_dg && !x->dosis_gemessen;
        x->kurve_t = ms;
        x->eintrag_nr = 0;
        x->war_da = nwg_frisch(&x->g, ms) || x->netz.verbunden;
        nfk_verzug_neu(&x->verzug);
    }
    if (nwg_frisch(&x->g, ms)) x->war_da = true;
    kurve(x, ms);
    if (e & NWG_E_AUTO_AUS) auto_aus_melden(k, x);
    if (e & NWG_E_STOPP) beenden(k, x, ms);
    if (e & NWG_E_FERTIG) {
        ergebnis(x, ms);
        verzug_melden(k, x);
        x->spritz_ms = x->g.erg.bis_hebel ? ms + 3000 : 0;
        x->spritz_cg = x->g.null_cg + x->g.erg.end_cg;
    }
    spritzer_melden(k, x, ms);
    int32_t cg;
    if (bezug && !x->ziel_gemeldet && x->wahl.ziel_cg > 0 && nwg_netto(&x->g, &cg) && cg >= x->wahl.ziel_cg) {
        x->ziel_gemeldet = true;
        char t[80];
        snprintf(t, sizeof t, "Zielgewicht erreicht: %.1f g von %.1f g", cg / 100.0, x->wahl.ziel_cg / 100.0);
        nk_journal(k, "bezug", t);
        n_geraete_signal(k, NG_SIG_ZIEL_ERREICHT);
    }
    stopp_schritt(k, x, ms);
}

void nwk_schritt(n_kern_t *k, int64_t ms)
{
    nwk_t *x = k->wk;
    if (!x) return;
    // Während des Bezugs gilt der Stand vom Beginn
    if (!x->bezug) wahl_lesen(k, x);
    if (!x->offen) return;
    if (x->fertig.nr) {
        x->offen = false;
        (void)nrz_wiegung(k, &x->fertig);
    } else if (ms - x->offen_ms >= EINTRAG_MS) {
        x->offen = false;
    }
}

void nwk_eintrag(n_kern_t *k, uint32_t nr)
{
    nwk_t *x = k->wk;
    if (!x) return;
    if (x->offen && !x->fertig.nr) x->fertig.nr = nr;
    else x->eintrag_nr = nr;
}

bool nwk_vorzeitig(const n_kern_t *k)
{
    const nwk_t *x = k->wk;
    int32_t cg;
    if (!x || x->bezug) return false;
    if (x->offen) return nrz_vorzeitig(x->fertig.stopp, x->fertig.end_cg, x->fertig.ziel_dg * 10);
    return x->g.phase != NWG_RUHE && x->g.offen && nwg_netto(&x->g, &cg) && nrz_vorzeitig((uint8_t)x->g.erg.stopp, cg, x->wahl.ziel_cg);
}

bool nwk_letzter(const n_kern_t *k, int64_t start_ms, int32_t *cg)
{
    const nwk_t *x = k->wk;
    *cg = INT32_MIN;
    if (!x || x->b_wand != start_ms) return false;
    if (x->g.phase != NWG_RUHE && x->g.offen) return nwg_netto(&x->g, cg);
    if (!x->g.erg.gewogen) return true;
    *cg = x->g.erg.end_cg;
    return true;
}

// ------------------------------------------------------------------ Displays
void nwk_anzeige(const n_kern_t *k, nwk_anzeige_t *a)
{
    const nwk_t *x = k->wk;
    *a = (nwk_anzeige_t){.dosis_g = NAN};
    if (!x || !k->rg) return;
    const nwg_t *g = &x->g;
    if (g->phase != NWG_RUHE && g->offen) {
        a->misst = nwg_netto(g, &a->netto_cg) && nwg_frisch(g, k->rg->jetzt_ms);
    } else if (g->erg.gewogen) {     // ausgetropft: Das Ergebnis bleibt, auch wenn die Tasse schon weg ist
        a->misst = true;
        a->netto_cg = g->erg.end_cg;
        a->hinweis = (uint8_t)g->erg.hinweis;
    }
    a->bereit = nwg_frisch(g, k->rg->jetzt_ms) && (g->phase == NWG_RUHE || !g->null_weg);
    a->da = nwg_frisch(g, k->rg->jetzt_ms) || (x->netz.eingerichtet && x->netz.verbunden);
    a->null_weg = g->phase != NWG_RUHE && g->null_weg;
    a->ziel_cg = x->wahl.ziel_cg;
    a->dosis_g = x->dosis_g > 0 ? x->dosis_g : NAN;
    a->dosis_gewogen = x->dosis_gemessen;
    a->art = x->wahl.art;
    a->von_hand = x->von_hand;
}

uint8_t nwk_sieb(n_kern_t *k, uint16_t *soll_dg)
{
    const nrz_rezept_t *rz = nrz_aktiv(k);
    const double g = dosis_soll(k);
    *soll_dg = (uint16_t)(g > 0 && g < 6500 ? lround(g * 10.0) : 0);
    return rz ? rz->sieb : 0;
}

bool nwk_dosis_passt(n_kern_t *k, double g) { return dosis_passt(g, dosis_soll(k)); }

const char *nwk_dosis(n_kern_t *k, double g)
{
    nwk_t *x = k->wk;
    if (!x) return "Kein Speicher";
    if (n_waage_bezug(k)) return "Nicht während eines Bezugs";
    if (!isnan(g) && !nwk_dosis_passt(k, g)) return "Passt nicht zur eingestellten Kaffeemenge";
    x->gewogen_dg = (uint16_t)(isnan(g) ? 0 : lround(g * 10.0));
    wahl_lesen(k, x);
    return NULL;
}

void nwk_von_hand(n_kern_t *k)
{
    if (k->wk && k->wk->bezug) k->wk->von_hand = !k->wk->von_hand;
}

void nwk_ziel_schritt(n_kern_t *k, int gramm)
{
    nwk_t *x = k->wk;
    if (!x || !x->bezug || x->wahl.ziel_cg <= 0) return;
    const int32_t alt = x->wahl.ziel_cg, ganz = alt / 100 * 100;
    int32_t neu = gramm < 0 && ganz != alt ? ganz + (gramm + 1) * 100 : ganz + gramm * 100;
    if (neu < 500) neu = 500;
    if (neu > 50000) neu = 50000;
    x->ziel_hand_cg = x->wahl.ziel_cg = neu;
    x->ziel_quelle = 3;
}

// ------------------------------------------------------------------ JSON
static void gramm(n_json_t *j, const char *name, bool da, double g)
{
    nj_key(j, name);
    if (da) nj_rund(j, g, 2);
    else nj_null(j);
}

// Felder unter regel.waage, dazu die älteren aus n_diag.c
void nwk_json(n_kern_t *k, n_json_t *j)
{
    const nwk_t *x = k->wk;
    if (!x || !k->rg) return;
    const int64_t ms = k->rg->jetzt_ms;
    const nwg_t *g = &x->g;
    int32_t cg, netto;
    const bool da = nwg_letzter(g, ms, &cg), misst = nwg_netto(g, &netto);
    const bool dosis = !isnan(x->dosis_g) && x->dosis_g > 0;
    nj_ks(j, "quelle", x->netz.eingerichtet ? "funk" : x->platine_da ? "platine" : NULL);
    static const char *const STAND[] = {NULL, "aus", "an", "getrennt", "still"};
    nj_ks(j, "stand", STAND[nwk_stand(k)]);
    nj_kb(j, "da", da);
    nj_kb(j, "beim_bezug", nwk_beim_bezug(k));
    gramm(j, "gewicht_g", da, cg / 100.0);
    nj_kb(j, "bezug", x->bezug);
    gramm(j, "netto_g", misst && (x->bezug || g->offen), netto / 100.0);
    gramm(j, "ziel_g", x->wahl.ziel_cg > 0, x->wahl.ziel_cg / 100.0);
    nj_ks(j, "ziel_quelle", nwk_quelle_text(x->ziel_quelle));
    nj_key(j, "dosis_g");
    if (dosis) nj_rund(j, x->dosis_g, 1);
    else nj_null(j);
    nj_kb(j, "dosis_gemessen", x->dosis_gemessen);
    gramm(j, "verhaeltnis", misst && g->offen && dosis, dosis ? netto / 100.0 / x->dosis_g : 0);
    gramm(j, "ziel_verhaeltnis", x->wahl.ziel_cg > 0 && dosis, dosis ? x->wahl.ziel_cg / 100.0 / x->dosis_g : 0);
    nj_key(j, "fluss_gs");
    if (x->bezug && g->phase == NWG_BEZUG && misst) nj_rund(j, (double)g->fluss, 1);
    else nj_null(j);
    nj_key(j, "stopp_in_s");
    if (x->bezug && g->auto_an && g->rest_ms) nj_rund(j, g->rest_ms / 1000.0, 1);
    else nj_null(j);
    nj_key(j, "ende");
    nj_obj(j);
    nj_ks(j, "art", nwk_art_text(x->art));
    nj_ks(j, "quelle", x->ende_rezept ? "rezept" : "regel");
    nj_ki(j, "zeit_s", x->wahl.ziel_ms / 1000);
    nj_ks(j, "ab", x->wahl.ab_tropfen ? "tropfen" : "hebel");
    nj_kb(j, "tropfen_braucht_notgrenze", x->tropfen_ersetzt);
    if (x->wahl.grenze_ms) nj_ki(j, "notgrenze_s", x->wahl.grenze_ms / 1000);
    else nj_kn(j, "notgrenze_s");
    nj_obj_ende(j);
    nj_kb(j, "beenden", x->wahl.art != NWG_ART_AUS && !x->von_hand);
    nj_kb(j, "von_hand", x->von_hand);
    nj_ks(j, "gewicht_zaehlt_nicht", x->bezug ? nwk_grund_text(g->grund) : NULL);
    nj_key(j, "vorlauf_g");          // so viel läuft nach dem Stopp noch nach, geschätzt aus den gelernten Werten
    nj_rund(j, (double)nwg_nachlauf(g, x->bezug && g->fluss > 0.1f ? g->fluss : 1.5f, x->rezept), 1);
    nj_ki(j, "gelernt_aus", g->lern.bezuege);
    nj_kb(j, "stopp_gesendet", x->bezug && x->stopp_gesendet);
    nj_kb(j, "stopp_abgelehnt", x->bezug && x->stopp_abgelehnt);
    nj_kb(j, "ziel_erreicht", x->bezug && x->ziel_gemeldet);
}

static int antwort(n_json_t *aus, const char *fehler)
{
    nj_obj(aus);
    nj_kb(aus, "ok", !fehler);
    if (fehler) nj_ks(aus, "fehler", fehler);
    nj_obj_ende(aus);
    return fehler ? 400 : 200;
}

// POST regel/waage: {"aktion":"von_hand","an":true|false} · {"aktion":"ziel","ziel_g":38.0|null} · {"aktion":"dosis","g":18.3|null} · {"aktion":"lernen_loeschen"}
int nwk_api(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    nwk_t *x = k->wk;
    if (!x) return -1;
    const cJSON *a = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "aktion") : NULL;
    const char *akt = cJSON_IsString(a) ? a->valuestring : "";
    if (!strcmp(akt, "von_hand")) {
        const cJSON *an = cJSON_GetObjectItemCaseSensitive(b, "an");
        if (!cJSON_IsBool(an)) return antwort(aus, "an: true oder false");
        x->von_hand = cJSON_IsTrue(an);
        return antwort(aus, NULL);
    }
    if (!strcmp(akt, "ziel")) {
        const cJSON *z = cJSON_GetObjectItemCaseSensitive(b, "ziel_g");
        if (cJSON_IsNumber(z) && z->valuedouble >= 5 && z->valuedouble <= 500) x->ziel_hand_cg = (int32_t)lround(z->valuedouble * 100.0);
        else if (cJSON_IsNull(z)) x->ziel_hand_cg = -1;
        else return antwort(aus, "ziel_g: 5 bis 500 oder null");
        if (x->ziel_hand_cg >= 0) {
            x->wahl.ziel_cg = x->ziel_hand_cg;
            x->ziel_quelle = 3;
        } else {
            const nwg_wahl_t vor = x->wahl;
            wahl_lesen(k, x);
            const int32_t ziel = x->wahl.ziel_cg;
            if (x->bezug) x->wahl = vor;   // sonst bleibt alles wie beim Beginn des Bezugs
            x->wahl.ziel_cg = ziel;
        }
        return antwort(aus, NULL);
    }
    if (!strcmp(akt, "dosis")) {     // gewogenes Kaffeemehl für den nächsten Kaffee
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(b, "g");
        if (!cJSON_IsNull(g) && !cJSON_IsNumber(g)) return antwort(aus, "g: Gramm oder null");
        return antwort(aus, nwk_dosis(k, cJSON_IsNumber(g) ? g->valuedouble : NAN));
    }
    if (!strcmp(akt, "lernen_loeschen")) {
        if (n_waage_bezug(k)) return antwort(aus, "Nicht während eines Bezugs");
        nwg_lern_werk(&x->g.lern);
        x->speichern = true;
        nk_journal(k, "bezug", "Gelerntes Nachtropfen gelöscht");
        return antwort(aus, NULL);
    }
    return antwort(aus, "aktion: von_hand, ziel, dosis oder lernen_loeschen");
}

// ------------------------------------------------------------------ Gelerntes über Neustarts
bool nwk_speichern_noetig(n_kern_t *k) { return k->wk && k->wk->speichern && !k->wk->bezug; }

void nwk_json_speichern(n_kern_t *k, n_json_t *j)
{
    nwk_t *x = k->wk;
    if (!x) return;
    x->speichern = false;
    const nwg_lern_t *l = &x->g.lern;
    if (!l->bezuege) return;
    const float f[5] = {l->v_s, l->rest_g, l->p00, l->p01, l->p11};
    nj_key(j, "waage");
    nj_obj(j);
    nj_ki(j, "fassung", NWG_LERN_FASSUNG);
    nj_ki(j, "bezuege", l->bezuege);
    nj_key(j, "werte");              // in Milliardsteln: Die Zahlen kommen genauso zurück
    nj_arr(j);
    for (int i = 0; i < 5; i++) nj_int(j, llround((double)f[i] * 1e9));
    nj_arr_ende(j);
    nj_key(j, "rezepte");            // Kennung, zuletzt, Milligramm, …
    nj_arr(j);
    for (int i = 0; i < NWG_REZEPTE; i++) {
        if (!l->rezept[i].id) continue;
        nj_int(j, l->rezept[i].id);
        nj_int(j, l->rezept[i].zuletzt);
        nj_int(j, lroundf(l->rezept[i].g * 1000.0f));
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
}

static double feld(const cJSON *a, int i)
{
    const cJSON *x = cJSON_GetArrayItem(a, i);
    return cJSON_IsNumber(x) ? x->valuedouble : NAN;
}

static uint32_t ganz_ab_null(double d) { return d >= 0 && d <= 4294967295.0 ? (uint32_t)d : 0; }

void nwk_laden(n_kern_t *k, const cJSON *dat)
{
    nwk_t *x = k->wk;
    const cJSON *w = x && dat ? cJSON_GetObjectItemCaseSensitive(dat, "waage") : NULL;
    if (!cJSON_IsObject(w)) return;
    const cJSON *fa = cJSON_GetObjectItemCaseSensitive(w, "fassung"), *n = cJSON_GetObjectItemCaseSensitive(w, "bezuege"),
                *f = cJSON_GetObjectItemCaseSensitive(w, "werte"), *r = cJSON_GetObjectItemCaseSensitive(w, "rezepte");
    if (!cJSON_IsNumber(fa) || fa->valuedouble != NWG_LERN_FASSUNG || !cJSON_IsNumber(n)) return;
    nwg_lern_t l = {.bezuege = ganz_ab_null(n->valuedouble)};
    float *const ziel[5] = {&l.v_s, &l.rest_g, &l.p00, &l.p01, &l.p11};
    for (int i = 0; i < 5; i++) *ziel[i] = (float)(feld(f, i) / 1e9);
    for (int i = 0; i < NWG_REZEPTE && 3 * i + 2 < cJSON_GetArraySize(r); i++) {
        l.rezept[i].id = ganz_ab_null(feld(r, 3 * i));
        l.rezept[i].zuletzt = ganz_ab_null(feld(r, 3 * i + 1));
        l.rezept[i].g = (float)(feld(r, 3 * i + 2) / 1000.0);
    }
    if (l.bezuege && nwg_lern_gueltig(&l)) x->g.lern = l;   // ohne Bezug steht dort nur der Startwert einer älteren Fassung
}
