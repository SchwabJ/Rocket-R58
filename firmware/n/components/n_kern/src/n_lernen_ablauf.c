// Siehe n_lernen_ablauf.h. Alles, was die Maschine verstellt, überlebt einen Neustart des ESP: Das gesenkte Soll steht mit dem richtigen
// zusammen im Speicher, bevor es hinausgeht, und wird danach zurückgestellt. Heizen darf weiter nur der Kern auf der Platine.
#include "n_lernen_ablauf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"
#include "n_lernen.h"

enum { P_KEINE, P_RUHE, P_VOR, P_TIEF, P_HOCH, P_RECHNEN, P_AUS, P_SETZEN, P_EIN, P_PRUEFEN };
enum { V_UNBEKANNT, V_RUHE, V_BETRIEB };
enum { ST_KEINE, ST_FERTIG, ST_ABGEBROCHEN, ST_N };
enum { G_KEIN, G_BENUTZER, G_HEBEL, G_AUS, G_FEHLER, G_VERBINDUNG, G_SOLL, G_RUHE, G_MESSUNG, G_SCHWINGT, G_SETZEN, G_N };
static const char *const GRUND[G_N] = {NULL, "Abgebrochen", "Hebel wurde bewegt", "Maschine wurde ausgeschaltet", "Die Maschine meldet einen Fehler",
                                       "Verbindung zur Hauptplatine unterbrochen", "Solltemperatur wurde geändert", "Temperatur wurde nicht ruhig",
                                       "Messung war nicht eindeutig", "Neue Werte schwingen, alte gelten wieder", "Werte ließen sich nicht eintragen"};
static const char *const NAME[2] = {"Kaffee", "Dampf"};
static const char *const ID[2] = {"kaffee", "dampf"};

#define RUHE_BAND 40                   // 0,01 K um das Soll …
#define RUHE_MS 40000                  // … so lange
#define RUHE_MAX_MS 1500000            // nach dem Einschalten heizt die Maschine erst auf
#define VOR_MS 15000
static const int16_t HUB[2] = {400, 300};   // 0,01 K nach unten, so am 23.12.2026 gemessen
#define HUB_MIN 200
#define TIEF_MS 20000                  // unten halten
#define TIEF_MAX_MS 330000             // Der Dampfkessel fällt nur 0,03 K/s
#define HOCH_MS 90000
#define PUNKTE_JE_TAKT 4               // des Rasters
#define SCHALT_MS 15000                // Ein, Aus und Eintragen dauern Sekunden
#define PRUEF_AB_MS 60000
#define PRUEF_MS 180000
#define PRUEF_MAX_MS 600000            // so lange nach dem Einschalten oder letzten Bezug muss die Maschine bereit geworden sein
#define SCHWINGT 150                   // 0,01 K von tief nach hoch, sobald das Soll einmal erreicht war
#define PRUEF_BAND 50                  // 0,01 K: so nah gilt es als erreicht. Der Weg dorthin ist kein Schwingen
#define STILL_MS 5000
#define HEIZFEHLER (0xFFu << RR_F_UEBERTEMP_KAFFEE)   // F04 bis F11: zu heiß, kein Anstieg, zu schnell, schaltet nicht ab
// Von selbst
#define PASSIV_AB 800                  // 0,01 K unter dem Soll, aus Standby oder ECO: vom Ruhen warm geblieben sagt zu wenig
#define PASSIV_AB_FREMD 2000           // Vorgeschichte unbekannt (Netzschalter ein, ESP startet mit): genug Aufheizen vor dem Fenster
#define PASSIV_FENSTER 1500            // ab hier zählt die Messung
#define PASSIV_VORLAUF 26              // Werte davor, länger als die längste Totzeit
#define PASSIV_NACH_MS 60000
#define RING 3
#define EINIG 1.3f                     // größter zu kleinstem Wert
#define ANDERS 0.25f
// Vorsteuerung
#define BEZUG_MIN_MS 15000             // kürzer ist Spülen
#define BEZUG_NACH_MS 60000
#define VOR_SCHRITT 10
#define VOR_AB_SOLL 9000                // 0,01 °C: darunter fließt heißes Wasser statt Espresso, daraus lernt die Vorsteuerung nichts
#define UEBER_MAX 150                  // 0,01 K, darüber zählt der Sturz nicht mehr
#define UEBER_REST 100                 // 0,01 K: So viel macht der Regler auch ohne Bezug
#define SPUELEN 600                    // 0,01 K: So tief fällt es nur ohne Kaffee, mehr Wasser als die Heizung je schafft

typedef struct {
    int16_t *t;
    uint8_t *u;
    int n;
    bool an;
    uint32_t letzt;                    // Laufzeit der Platine beim letzten Wert
    uint16_t summe;
    uint8_t anzahl;
} mess_t;

typedef struct n_lernen {
    int64_t uhr, ms_vor;               // läuft nur vorwärts, k->ms springt mit der ersten NTP-Zeit
    // ---- gesichert
    bool auto_aus;
    int16_t soll[2], tief[2];          // soll ≠ 0: gesenkt auf tief, muss zurück
    bool alt_da[2], neu_offen[2], m_da[2];
    int32_t alt[2][3], neu[2][3];
    nln_modell_t m[2], ring[2][RING];
    uint8_t ring_n[2], stand[2], grund[2];
    // ---- Lauf
    bool dirty;
    uint8_t phase, kessel, offen;      // offen = Kessel, die noch zu messen sind (Bits)
    uint8_t geaendert;                 // Kessel mit neuen Werten in diesem Lauf
    bool war_an, zurueck;
    int64_t seit, ruhig, unten, befehl_ab, schreib_ab, status_ab;
    int16_t lauf_soll;
    uint8_t fortschritt;
    int lo[2], hi[2];
    mess_t p[2];
    nln_rechner_t r;
    int32_t gesehen[2][3];
    bool gesehen_da[2];
    // ---- von selbst
    int64_t pruef_ab;                  // Beginn der Prüfung oder Ende des letzten Bezugs darin
    uint8_t zustand;
    uint8_t vorher;                    // V_…, woher ein Aufheizen kommt
    bool passiv;
    int64_t bereit_ab;
    uint8_t passiv_rechnen;            // Kessel + 1
    int64_t bezug_ab, nach_ab;
    int16_t bezug_tief, nach_hoch, bezug_soll;
} nla_t;

static int fehler(n_json_t *aus, int status, const char *text, const char *code)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status;
}

static uint16_t kp_von(int i) { return i ? RR_E_D_KP : RR_E_K_KP; }
static uint16_t soll_von(int i) { return i ? RR_E_SOLL_DAMPF : RR_E_SOLL_KAFFEE; }
static int16_t t_von(const rr_status_t *s, int i) { return i ? s->t_dampf : s->t_kaffee; }
static bool einst(const n_kern_t *k, uint16_t s, int32_t *w)
{
    const nrg_einst_t *e = k->rg ? n_regel_einst(k->rg, s) : NULL;
    if (!e || !e->gueltig) return false;
    *w = e->wert;
    return true;
}
static bool pid_lesen(const n_kern_t *k, int i, int32_t w[3])
{
    for (int x = 0; x < 3; x++)
        if (!einst(k, (uint16_t)(kp_von(i) + x), &w[x])) return false;
    return true;
}
static bool frisch(const n_kern_t *k)
{
    if (!k->rg || !k->rg->status_da || !n_regel_verbunden(k->rg)) return false;
    const int64_t a = n_regel_status_alter(k->rg);
    return a >= 0 && a <= RR_VERBINDUNG_WEG_MS;
}
static bool passt(const n_kern_t *k) { return k->rg && !nrk_ersatz(k); }

// Steht der Wert auf der Platine? Sonst schreiben, höchstens einmal je Sekunde
static bool stelle(n_kern_t *k, nla_t *a, uint16_t s, int32_t w)
{
    int32_t ist;
    if (!einst(k, s, &ist)) return false;
    if (ist == w) return true;
    if (a->uhr >= a->schreib_ab && n_regel_einst_schreiben(k->rg, s, w, 0)) a->schreib_ab = a->uhr + 1000;
    return false;
}

static void phase(nla_t *a, int p)
{
    a->phase = (uint8_t)p;
    a->seit = a->uhr;
    a->ruhig = a->unten = -1;
    a->befehl_ab = 0;
}

// ------------------------------------------------------------------ Messwerte
static void mess_frei(nla_t *a)
{
    for (int i = 0; i < 2; i++) {
        free(a->p[i].t);
        free(a->p[i].u);
        memset(&a->p[i], 0, sizeof a->p[i]);
    }
    a->passiv = false;
    a->passiv_rechnen = 0;
}
static bool mess_neu(nla_t *a, int i, uint32_t laufzeit)
{
    mess_t *p = &a->p[i];
    if (!p->t) p->t = (int16_t *)malloc(NLN_MAX * sizeof *p->t);
    if (!p->u) p->u = (uint8_t *)malloc(NLN_MAX);
    if (!p->t || !p->u) return false;
    p->n = 0;
    p->summe = 0;
    p->anzahl = 0;
    p->letzt = laufzeit;
    p->an = true;
    return true;
}
// false = Lücke in der Messung oder voll
static bool mess_nehmen(mess_t *p, uint32_t laufzeit, int16_t t, uint8_t u)
{
    const uint32_t d = laufzeit - p->letzt;
    if (d > 2000 || p->n >= NLN_MAX) return false;
    p->summe = (uint16_t)(p->summe + u);
    p->anzahl++;
    if (d < NLN_TAKT_MS) return true;
    p->letzt += NLN_TAKT_MS;
    if (t == RR_T_UNGUELTIG && !p->n) return true;
    p->t[p->n] = t == RR_T_UNGUELTIG && p->n ? p->t[p->n - 1] : t;      // einzelner Aussetzer
    p->u[p->n++] = (uint8_t)(p->summe / p->anzahl);
    p->summe = 0;
    p->anzahl = 0;
    return true;
}

// ------------------------------------------------------------------ Ende eines Laufs
static void ende(n_kern_t *k, nla_t *a, int grund)
{
    char t[120];
    if (grund) {
        for (int i = 0; i < 2; i++)
            if (i == a->kessel || (a->offen >> i & 1)) {
                a->stand[i] = ST_ABGEBROCHEN;
                a->grund[i] = (uint8_t)grund;
            }
        snprintf(t, sizeof t, "Regler anlernen beendet: %s", GRUND[grund]);
        nk_journal(k, "regel", t);
    }
    a->offen = a->geaendert = 0;
    a->zurueck = false;
    phase(a, P_KEINE);
    mess_frei(a);
    a->dirty = true;                   // das Soll stellt soll_zurueck()
}

static void pruefen_neu(nla_t *a)
{
    a->seit = a->pruef_ab = a->uhr;
    a->lo[0] = a->lo[1] = INT16_MAX;
    a->hi[0] = a->hi[1] = INT16_MIN;
}

// Die Prüfung ist nicht bestanden: Die alten Werte gelten wieder, eingetragen wird im Standby
static void alte_zurueck(n_kern_t *k, nla_t *a, int grund)
{
    for (int x = 0; x < 2; x++)
        if (a->geaendert >> x & 1) {
            memcpy(a->neu[x], a->alt[x], sizeof a->neu[x]);
            a->neu_offen[x] = true;
            a->alt_da[x] = false;
            a->stand[x] = ST_ABGEBROCHEN;
            a->grund[x] = (uint8_t)grund;
        }
    nk_journal(k, "regel", GRUND[grund]);
    a->zurueck = a->dirty = true;
}

// Neue Werte vormerken. Die bisherigen bleiben für „Alte Werte zurück“
static bool vormerken(const n_kern_t *k, nla_t *a, int i, const int32_t neu[3])
{
    int32_t ist[3];
    if (!pid_lesen(k, i, ist)) return false;
    memcpy(a->alt[i], ist, sizeof ist);
    memcpy(a->neu[i], neu, sizeof ist);
    a->alt_da[i] = a->neu_offen[i] = a->dirty = true;
    return true;
}

static void beginne(const n_kern_t *k, nla_t *a, int i)
{
    int32_t w = 0;
    einst(k, soll_von(i), &w);
    a->kessel = (uint8_t)i;
    a->lauf_soll = (int16_t)w;
    a->fortschritt = 0;
    phase(a, P_RUHE);
}

static void naechster(n_kern_t *k, nla_t *a)
{
    a->offen &= (uint8_t)~(1u << a->kessel);
    if (a->offen) {
        beginne(k, a, a->offen & 1 ? 0 : 1);
    } else if (a->geaendert) phase(a, P_AUS);
    else ende(k, a, G_KEIN);
}

static void gemessen(n_kern_t *k, nla_t *a)
{
    const int i = a->kessel;
    int32_t pid[3];
    a->p[i].an = false;
    if (nln_brauchbar(&a->r) && nln_regler(&a->r.m, pid) && vormerken(k, a, i, pid)) {
        char t[120];
        a->m[i] = a->r.m;
        a->m_da[i] = true;
        a->ring_n[i] = 0;
        a->geaendert |= (uint8_t)(1u << i);
        a->stand[i] = ST_FERTIG;
        a->grund[i] = G_KEIN;
        snprintf(t, sizeof t, "Regler %s angelernt: Kp %.1f, Ki %.2f, Kd %.0f", NAME[i], pid[0] / 1000.0, pid[1] / 1000.0, pid[2] / 1000.0);
        nk_journal(k, "regel", t);
    } else {
        a->stand[i] = ST_ABGEBROCHEN;
        a->grund[i] = G_MESSUNG;
    }
    a->dirty = true;
    naechster(k, a);
}

// ------------------------------------------------------------------ Von selbst lernen
static void passiv_ergebnis(n_kern_t *k, nla_t *a, int i)
{
    int32_t pid[3], ist[3];
    char t[120];
    if (!a->r.n) return;
    const bool gut = nln_brauchbar(&a->r);
    snprintf(t, sizeof t, "Aufheizen %s: %.2f °C/s, Verzug %.1f s, Halten %.1f %%, Abweichung %.2f °C%s", NAME[i], (double)a->r.m.tempo,
             (double)a->r.m.verzug, (double)a->r.m.halten, (double)a->r.m.fehler, gut ? "" : ", zählt nicht");
    nk_journal(k, "regel", t);
    if (!gut) return;
    if (a->ring_n[i] == RING) {
        memmove(&a->ring[i][0], &a->ring[i][1], (RING - 1) * sizeof a->ring[i][0]);
        a->ring_n[i]--;
    }
    a->ring[i][a->ring_n[i]++] = a->r.m;
    a->dirty = true;
    if (a->ring_n[i] < RING) return;
    nln_modell_t m = {0, 0, 0, 0};
    float t0 = INFINITY, t1 = 0, v0 = INFINITY, v1 = 0;
    for (int x = 0; x < RING; x++) {
        const nln_modell_t *q = &a->ring[i][x];
        m.tempo += q->tempo / RING;
        m.verzug += q->verzug / RING;
        m.halten += q->halten / RING;
        m.fehler = fmaxf(m.fehler, q->fehler);
        t0 = fminf(t0, q->tempo);
        t1 = fmaxf(t1, q->tempo);
        v0 = fminf(v0, q->verzug);
        v1 = fmaxf(v1, q->verzug);
    }
    if (t1 > t0 * EINIG || v1 > v0 * EINIG + 1 || a->neu_offen[i] || !nln_regler(&m, pid) || !pid_lesen(k, i, ist)) return;
    if (fabsf((float)pid[0] / (float)ist[0] - 1) < ANDERS && ist[1] > 0 && fabsf((float)pid[1] / (float)ist[1] - 1) < 2 * ANDERS) return;
    for (int x = 0; x < 3; x++) {      // ohne Prüflauf nur in kleinen Schritten, der Rest folgt nach den nächsten drei
        const int32_t hoch = ist[x] + ist[x] / 2, tief = ist[x] - ist[x] / 3;
        if (ist[x] > 0) pid[x] = pid[x] > hoch ? hoch : pid[x] < tief ? tief : pid[x];
    }
    if (!vormerken(k, a, i, pid)) return;
    a->m[i] = m;
    a->m_da[i] = true;
    a->ring_n[i] = 0;
    a->stand[i] = ST_FERTIG;
    a->grund[i] = G_KEIN;
    snprintf(t, sizeof t, "Regler %s nachgeführt, gilt ab dem nächsten Standby: Kp %.1f, Ki %.2f, Kd %.0f", NAME[i], pid[0] / 1000.0, pid[1] / 1000.0, pid[2] / 1000.0);
    nk_journal(k, "regel", t);
}

static void passiv_status(nla_t *a, const rr_status_t *s)
{
    const bool heizt = s->zustand == RR_Z_AUFHEIZEN || s->zustand == RR_Z_BEREIT;
    if (!a->passiv) {
        if (a->auto_aus || a->passiv_rechnen || s->zustand != RR_Z_AUFHEIZEN || a->zustand == RR_Z_AUFHEIZEN || a->vorher == V_BETRIEB) return;
        const int16_t ab = a->vorher == V_RUHE ? PASSIV_AB : PASSIV_AB_FREMD;
        for (int i = 0; i < 2; i++) {
            const int16_t t = t_von(s, i), soll = i ? s->soll_dampf : s->soll_kaffee;
            if (t != RR_T_UNGUELTIG && t <= soll - ab && mess_neu(a, i, s->laufzeit_ms)) a->passiv = true;
        }
        a->lo[0] = s->soll_kaffee;
        a->lo[1] = s->soll_dampf;
        a->bereit_ab = -1;
        return;
    }
    if (!heizt || s->eingaenge >> RR_I_HEBEL & 1u || s->fehler_verriegelt || s->soll_kaffee != a->lo[0] || s->soll_dampf != a->lo[1]) {
        mess_frei(a);
        return;
    }
    if (s->ausgaenge >> RR_A_PUMPE & 1u) a->p[1].an = false;   // kaltes Wasser im Dampfkessel
    for (int i = 0; i < 2; i++) {
        mess_t *p = &a->p[i];
        if (!p->an) continue;
        const int16_t t = t_von(s, i);
        if (!mess_nehmen(p, s->laufzeit_ms, t, i ? s->stell_dampf : s->stell_kaffee)) p->an = false;
        if (p->n > PASSIV_VORLAUF && t != RR_T_UNGUELTIG && t < a->lo[i] - PASSIV_FENSTER) {
            memmove(p->t, p->t + 1, (size_t)(p->n - 1) * sizeof *p->t);
            memmove(p->u, p->u + 1, (size_t)(p->n - 1));
            p->n--;
        }
    }
    if (s->zustand != RR_Z_BEREIT) a->bereit_ab = -1;
    else if (a->bereit_ab < 0) a->bereit_ab = a->uhr;
    else if (a->uhr - a->bereit_ab >= PASSIV_NACH_MS) {
        a->passiv = false;
        a->passiv_rechnen = 1;
        a->r.t = NULL;
    }
}

// Zu viel Vorsteuerung schießt nach dem Bezug über, zu wenig lässt die Temperatur fallen. Ein Rest Überschwingen kommt vom Regler
// selbst (1 K auch ohne Bezug gemessen). Darüber geht es nie weiter hinauf und ab UEBER_MAX immer zurück, auch bei tiefem Sturz: Am
// 24.12.2026 fiel die Temperatur um 7 K und stieg danach 2,4 K zu hoch, mehr Heizung hätte nur das zweite verstärkt. Beim Spülen
// ohne Kaffee hülfe mehr Vorsteuerung nicht, sie würde nur den nächsten richtigen Bezug verderben.
static void bezug_status(n_kern_t *k, nla_t *a, const rr_status_t *s)
{
    if (s->t_kaffee == RR_T_UNGUELTIG) return;
    if (s->zustand == RR_Z_BEZUG) {
        if (a->zustand != RR_Z_BEZUG) {
            a->bezug_ab = a->uhr;
            a->bezug_tief = s->t_kaffee;
            a->bezug_soll = s->soll_kaffee;
        }
        a->nach_ab = -1;
        if (n_regel_vorbrueht(k->rg)) a->bezug_ab = a->uhr;   // die Mindestdauer zählt wie die Zeit ab dem Ende der Pause
    } else if (a->zustand == RR_Z_BEZUG) {
        const bool zaehlt = s->zustand == RR_Z_BEREIT || s->zustand == RR_Z_AUFHEIZEN;
        a->nach_ab = zaehlt && a->bezug_ab >= 0 && a->uhr - a->bezug_ab >= BEZUG_MIN_MS ? a->uhr : -1;
        a->nach_hoch = s->t_kaffee;
        a->bezug_ab = -1;
    }
    if (a->bezug_ab >= 0 || a->nach_ab >= 0) {
        if (s->t_kaffee < a->bezug_tief) a->bezug_tief = s->t_kaffee;
        if (s->t_kaffee > a->nach_hoch) a->nach_hoch = s->t_kaffee;
    }
    if (a->nach_ab < 0) return;
    if (s->zustand != RR_Z_BEREIT && s->zustand != RR_Z_AUFHEIZEN) a->nach_ab = -1;
    else if (a->uhr - a->nach_ab >= BEZUG_NACH_MS) {
        a->nach_ab = -1;
        int32_t vor;
        // Soll seit dem Bezug geändert: Abstand zum neuen Soll ist kein Über- oder Unterschwingen
        if (a->auto_aus || a->phase || s->soll_kaffee != a->bezug_soll || s->soll_kaffee < VOR_AB_SOLL || !einst(k, RR_E_VORSTEUER_PROZENT, &vor)) return;
        const int ueber = a->nach_hoch - s->soll_kaffee, unter = s->soll_kaffee - a->bezug_tief;
        int32_t neu = vor;
        if (ueber > UEBER_MAX || (ueber > UEBER_REST && ueber > unter / 2)) neu = vor - VOR_SCHRITT;
        else if (ueber <= UEBER_REST && unter > 150 && unter <= SPUELEN) neu = vor + VOR_SCHRITT;
        neu = neu < 0 ? 0 : neu > 100 ? 100 : neu;
        if (neu == vor || !n_regel_einst_schreiben(k->rg, RR_E_VORSTEUER_PROZENT, neu, 0)) return;
        char t[120];
        snprintf(t, sizeof t, "Vorsteuerung %d → %d %% (Bezug: %.1f °C tief, danach %.1f °C darüber)", (int)vor, (int)neu, unter / 100.0, ueber / 100.0);
        nk_journal(k, "regel", t);
    }
}

// ------------------------------------------------------------------ STATUS
void nla_status(n_kern_t *k, const rr_status_t *s)
{
    nla_t *a = k->ln;
    if (!a || !passt(k)) return;
    a->status_ab = a->uhr;
    const int i = a->kessel;
    if (a->phase == P_KEINE) passiv_status(a, s);
    bezug_status(k, a, s);
    a->zustand = s->zustand;
    if (s->zustand == RR_Z_STANDBY || s->zustand == RR_Z_ECO) a->vorher = V_RUHE;
    else if (s->zustand != RR_Z_START && s->zustand != RR_Z_FUELLEN) a->vorher = V_BETRIEB;
    if (a->phase >= P_RUHE && a->phase <= P_RECHNEN) {
        int32_t soll;
        const bool hebel = s->eingaenge >> RR_I_HEBEL & 1u;
        const int g = s->fehler_verriegelt                                            ? G_FEHLER
                      : hebel                                                         ? G_HEBEL
                      : s->zustand != RR_Z_AUFHEIZEN && s->zustand != RR_Z_BEREIT &&
                              !(s->zustand == RR_Z_FUELLEN && a->phase == P_RUHE)      ? G_AUS
                      : einst(k, soll_von(i), &soll) && soll != a->lauf_soll && soll != a->tief[i] ? G_SOLL
                                                                                      : G_KEIN;
        if (g) return ende(k, a, g);
    }
    const int16_t t = t_von(s, i);
    if (a->phase >= P_VOR && a->phase <= P_HOCH && !mess_nehmen(&a->p[i], s->laufzeit_ms, t, i ? s->stell_dampf : s->stell_kaffee))
        return ende(k, a, G_VERBINDUNG);
    switch (a->phase) {
    case P_RUHE: {
        const bool ruhig = s->zustand == RR_Z_BEREIT && t != RR_T_UNGUELTIG && abs(t - a->lauf_soll) <= RUHE_BAND;
        if (!ruhig) a->ruhig = -1;
        else if (a->ruhig < 0) a->ruhig = a->uhr;
        else if (a->uhr - a->ruhig >= RUHE_MS) {
            if (!mess_neu(a, i, s->laufzeit_ms)) return ende(k, a, G_MESSUNG);
            phase(a, P_VOR);
        }
        if (a->phase == P_RUHE && a->uhr - a->seit > RUHE_MAX_MS) ende(k, a, G_RUHE);
        break;
    }
    case P_VOR:
        if (a->uhr - a->seit < VOR_MS) break;
        a->soll[i] = a->lauf_soll;     // erst sichern (nla_schritt), dann senken
        a->dirty = true;
        phase(a, P_TIEF);
        break;
    case P_TIEF:
        if (a->unten < 0 && t != RR_T_UNGUELTIG && t <= a->tief[i] + 30) a->unten = a->uhr;
        if ((a->unten >= 0 && a->uhr - a->unten >= TIEF_MS) || a->uhr - a->seit >= TIEF_MAX_MS) phase(a, P_HOCH);
        break;
    case P_HOCH:
        if (a->uhr - a->seit < HOCH_MS) break;
        nln_rechnen_start(&a->r, a->p[i].t, a->p[i].u, a->p[i].n);
        phase(a, P_RECHNEN);
        break;
    case P_PRUEFEN: {
        // Bezug und Füllen bringen kaltes Wasser: danach von vorn
        if (s->eingaenge >> RR_I_HEBEL & 1u || s->zustand == RR_Z_BEZUG || s->zustand == RR_Z_FUELLEN || s->zustand == RR_Z_START) {
            pruefen_neu(a);
            break;
        }
        if (s->fehler_verriegelt & HEIZFEHLER) {       // vielleicht von den neuen Werten. Die Maschine ist schon aus
            alte_zurueck(k, a, G_FEHLER);
            return ende(k, a, G_KEIN);
        }
        if (s->zustand != RR_Z_AUFHEIZEN && s->zustand != RR_Z_BEREIT) return ende(k, a, G_KEIN);
        const int64_t d = a->uhr - a->seit;
        if (s->zustand != RR_Z_BEREIT && d < PRUEF_AB_MS) a->seit = a->uhr;    // heizt noch auf
        if (d < PRUEF_AB_MS) {
            if (a->uhr - a->pruef_ab > PRUEF_MAX_MS) {   // wird nicht bereit: Er schwingt weit oder erreicht das Soll nicht
                alte_zurueck(k, a, G_RUHE);
                phase(a, P_AUS);
            }
            break;
        }
        bool schwingt = false;
        for (int x = 0; x < 2; x++) {
            const int16_t y = t_von(s, x);
            const int ab = abs(y - (x ? s->soll_dampf : s->soll_kaffee));
            if (!(a->geaendert >> x & 1) || y == RR_T_UNGUELTIG || (a->hi[x] < a->lo[x] && ab > PRUEF_BAND)) continue;
            if (y < a->lo[x]) a->lo[x] = y;
            if (y > a->hi[x]) a->hi[x] = y;
            schwingt |= a->hi[x] - a->lo[x] > SCHWINGT;
        }
        if (schwingt) {
            alte_zurueck(k, a, G_SCHWINGT);
            phase(a, P_AUS);
        } else if (d >= PRUEF_MS) ende(k, a, G_KEIN);
        break;
    }
    default: break;
    }
}

// ------------------------------------------------------------------ Takt
// Das Soll geht zurück, sobald nicht mehr unten gemessen wird: nach der Messung, nach jedem Abbruch und nach einem Neustart des ESP
static void soll_stellen(n_kern_t *k, nla_t *a)
{
    for (int i = 0; i < 2; i++) {
        int32_t ist;
        if (!a->soll[i] || !einst(k, soll_von(i), &ist)) continue;
        if (a->phase == P_TIEF && a->kessel == i) {
            if (ist == a->soll[i]) stelle(k, a, soll_von(i), a->tief[i]);      // ein von Hand gewähltes Soll bleibt stehen
            continue;
        }
        if (ist == a->tief[i]) stelle(k, a, soll_von(i), a->soll[i]);
        else if (a->uhr >= a->schreib_ab) {                 // zurück, oder jemand hat selbst einen Wert gewählt: der gilt
            a->soll[i] = 0;
            a->dirty = true;
        }
    }
}

static void werte_stellen(n_kern_t *k, nla_t *a, const rr_status_t *s)
{
    for (int i = 0; i < 2; i++) {
        int32_t ist[3];
        if (!pid_lesen(k, i, ist)) continue;
        if (a->neu_offen[i] && s->zustand == RR_Z_STANDBY) {
            bool alle = true;
            for (int x = 0; x < 3 && alle; x++) alle = stelle(k, a, (uint16_t)(kp_von(i) + x), a->neu[i][x]);
            if (alle) {
                a->neu_offen[i] = false;
                a->dirty = true;
            }
        } else if (a->gesehen_da[i] && memcmp(ist, a->gesehen[i], sizeof ist) != 0) {     // von Hand geändert: gilt, neu beginnen
            a->neu_offen[i] = false;
            a->ring_n[i] = 0;
            a->dirty = true;
        }
        memcpy(a->gesehen[i], ist, sizeof ist);
        a->gesehen_da[i] = true;
        if (a->neu_offen[i] && s->zustand == RR_Z_STANDBY) return;      // ein Kessel nach dem anderen
    }
}

static void schalten(n_kern_t *k, nla_t *a, uint8_t befehl)
{
    if (a->uhr < a->befehl_ab) return;
    if (n_regel_befehl(k->rg, befehl, 0, 0)) a->befehl_ab = a->uhr + 3000;
}

void nla_schritt(n_kern_t *k, int64_t ms)
{
    nla_t *a = k->ln;
    if (!a) return;
    const int64_t d = ms - a->ms_vor;
    a->ms_vor = ms;
    if (d > 0) a->uhr += d > 1000 ? 1000 : d;
    if (!passt(k)) return;
    if (a->dirty) {
        a->dirty = false;
        nk_einstellungen_speichern(k);
    }
    if (a->phase == P_RECHNEN || a->passiv_rechnen) {
        bool fertig = false;
        if (a->passiv_rechnen) {
            mess_t *p = &a->p[a->passiv_rechnen - 1];
            if (!a->r.t) nln_rechnen_start(&a->r, p->t, p->u, p->an ? p->n : 0);
        }
        for (int i = 0; i < PUNKTE_JE_TAKT && !fertig; i++) fertig = nln_rechnen(&a->r);
        if (fertig && a->phase == P_RECHNEN) gemessen(k, a);
        else if (fertig) {
            passiv_ergebnis(k, a, a->passiv_rechnen - 1);
            a->r.t = NULL;
            if (++a->passiv_rechnen > 2) mess_frei(a);
        }
    }
    if (!frisch(k)) {
        if (a->phase && a->uhr - a->status_ab > STILL_MS) ende(k, a, G_VERBINDUNG);
        if (a->passiv && a->uhr - a->status_ab > STILL_MS) mess_frei(a);
        return;
    }
    const rr_status_t *s = &k->rg->status;
    soll_stellen(k, a);
    werte_stellen(k, a, s);
    const bool spaet = a->uhr - a->seit > SCHALT_MS;
    switch (a->phase) {
    case P_AUS:
        if (s->zustand == RR_Z_STANDBY) {
            a->war_an = a->befehl_ab > 0;       // sonst hat gerade jemand selbst ausgeschaltet
            phase(a, P_SETZEN);
        } else if (spaet) ende(k, a, G_SETZEN);
        else schalten(k, a, RR_B_STANDBY);
        break;
    case P_SETZEN:
        if ((a->neu_offen[0] || a->neu_offen[1]) && !spaet) break;
        if (spaet)
            for (int i = 0; i < 2; i++)
                if (a->geaendert >> i & 1) {
                    a->stand[i] = ST_ABGEBROCHEN;
                    a->grund[i] = G_SETZEN;
                }
        if (a->war_an) phase(a, P_EIN);
        else ende(k, a, G_KEIN);
        break;
    case P_EIN:
        if (s->zustand != RR_Z_STANDBY) {
            if (a->zurueck) {
                ende(k, a, G_KEIN);
                break;
            }
            phase(a, P_PRUEFEN);
            pruefen_neu(a);
        } else if (spaet) ende(k, a, G_KEIN);
        else schalten(k, a, RR_B_EIN);
        break;
    default: break;
    }
}

// ------------------------------------------------------------------ Leben und Sichern
void nla_neu(n_kern_t *k)
{
    nla_t *a = k->ln = (nla_t *)calloc(1, sizeof(nla_t));
    if (a) a->ruhig = a->unten = a->bereit_ab = a->bezug_ab = a->nach_ab = -1;
}
void nla_frei(n_kern_t *k)
{
    if (k->ln) mess_frei(k->ln);
    free(k->ln);
    k->ln = NULL;
}

const nln_modell_t *nla_modell(const n_kern_t *k, int kessel)
{
    const nla_t *a = k->ln;
    return a && a->m_da[kessel] && a->m[kessel].tempo > 0 ? &a->m[kessel] : NULL;
}

static void drei(n_json_t *j, const char *name, bool da, const int32_t w[3])
{
    if (!da) return nj_kn(j, name);
    nj_key(j, name);
    nj_arr(j);
    for (int x = 0; x < 3; x++) nj_int(j, w[x]);
    nj_arr_ende(j);
}
static void modell_sichern(n_json_t *j, const nln_modell_t *m)     // × 1000
{
    nj_int(j, lroundf(m->tempo * 1000));
    nj_int(j, lroundf(m->verzug * 1000));
    nj_int(j, lroundf(m->halten * 1000));
    nj_int(j, lroundf(m->fehler * 1000));
}

void nla_json_speichern(n_kern_t *k, n_json_t *j)
{
    const nla_t *a = k->ln;
    if (!a || !passt(k)) return;
    nj_key(j, "lernen");
    nj_obj(j);
    nj_kb(j, "auto", !a->auto_aus);
    nj_key(j, "kessel");
    nj_arr(j);
    for (int i = 0; i < 2; i++) {
        nj_obj(j);
        nj_ki(j, "soll", a->soll[i]);
        nj_ki(j, "tief", a->tief[i]);
        nj_ki(j, "stand", a->stand[i]);
        nj_ki(j, "grund", a->grund[i]);
        drei(j, "alt", a->alt_da[i], a->alt[i]);
        drei(j, "neu", a->neu_offen[i], a->neu[i]);
        nj_key(j, "modell");
        nj_arr(j);
        if (a->m_da[i]) modell_sichern(j, &a->m[i]);
        nj_arr_ende(j);
        nj_key(j, "ring");
        nj_arr(j);
        for (int x = 0; x < a->ring_n[i]; x++) modell_sichern(j, &a->ring[i][x]);
        nj_arr_ende(j);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
}

static bool ganz(const cJSON *x, double lo, double hi, int32_t *aus)
{
    if (!cJSON_IsNumber(x) || !(x->valuedouble >= lo && x->valuedouble <= hi)) return false;
    *aus = (int32_t)x->valuedouble;
    return true;
}
static bool drei_laden(const cJSON *o, const char *name, int i, int32_t w[3])
{
    const cJSON *l = cJSON_GetObjectItemCaseSensitive(o, name);
    int32_t v[3];
    for (int x = 0; x < 3; x++) {
        const rr_einst_info_t *e = rr_einst_info((uint16_t)(kp_von(i) + x));
        if (!e || !ganz(cJSON_GetArrayItem(l, x), e->min, e->max, &v[x])) return false;
    }
    memcpy(w, v, sizeof v);
    return true;
}
static bool modell_laden(const cJSON *l, int ab, nln_modell_t *m)
{
    int32_t v[4];
    for (int x = 0; x < 4; x++)
        if (!ganz(cJSON_GetArrayItem(l, ab + x), 0, 1000000, &v[x])) return false;
    *m = (nln_modell_t){(float)v[0] / 1000, (float)v[1] / 1000, (float)v[2] / 1000, (float)v[3] / 1000};
    return true;
}

void nla_laden(n_kern_t *k, const cJSON *dat)
{
    nla_t *a = k->ln;
    const cJSON *x = dat ? cJSON_GetObjectItemCaseSensitive(dat, "lernen") : NULL, *l;
    if (!a || !cJSON_IsObject(x)) return;
    a->auto_aus = cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(x, "auto"));
    l = cJSON_GetObjectItemCaseSensitive(x, "kessel");
    for (int i = 0; i < 2; i++) {
        const cJSON *o = cJSON_GetArrayItem(l, i);
        const rr_einst_info_t *e = rr_einst_info(soll_von(i));
        int32_t s, t;
        if (!cJSON_IsObject(o)) continue;
        if (ganz(cJSON_GetObjectItemCaseSensitive(o, "soll"), e->min, e->max, &s) && ganz(cJSON_GetObjectItemCaseSensitive(o, "tief"), e->min, s, &t)) {
            a->soll[i] = (int16_t)s;
            a->tief[i] = (int16_t)t;
        }
        if (ganz(cJSON_GetObjectItemCaseSensitive(o, "stand"), 0, ST_N - 1, &s)) a->stand[i] = (uint8_t)s;
        if (ganz(cJSON_GetObjectItemCaseSensitive(o, "grund"), 0, G_N - 1, &s)) a->grund[i] = (uint8_t)s;
        a->alt_da[i] = drei_laden(o, "alt", i, a->alt[i]);
        a->neu_offen[i] = drei_laden(o, "neu", i, a->neu[i]);
        a->m_da[i] = modell_laden(cJSON_GetObjectItemCaseSensitive(o, "modell"), 0, &a->m[i]);
        while (a->ring_n[i] < RING && modell_laden(cJSON_GetObjectItemCaseSensitive(o, "ring"), a->ring_n[i] * 4, &a->ring[i][a->ring_n[i]])) a->ring_n[i]++;
    }
}

// ------------------------------------------------------------------ REST
static int prozent(nla_t *a)           // je Kessel, geht nie zurück. Geschätzt aus den Phasen eines Kessels, Dauer wie gemessen
{
    static const int AB[] = {0, 0, 10, 15, 60, 90, 92, 93, 94, 95}, BIS[] = {0, 10, 15, 60, 90, 92, 93, 94, 95, 100};
    static const int32_t DAUER[] = {1, RUHE_MS, VOR_MS, 150000, HOCH_MS, 15000, 5000, 5000, 5000, PRUEF_MS};
    const int64_t d = a->phase == P_RUHE ? (a->ruhig < 0 ? 0 : a->uhr - a->ruhig) : a->uhr - a->seit;
    const int p = a->phase;
    const int x = AB[p] + (int)((BIS[p] - AB[p]) * (d > DAUER[p] ? DAUER[p] : d) / DAUER[p]);
    if (x > a->fortschritt) a->fortschritt = (uint8_t)x;
    return a->fortschritt;
}

int nla_get(n_kern_t *k, n_json_t *j)
{
    static const char *const SCHRITT[] = {NULL, "ruhe", "messen", "messen", "messen", "rechnen", "eintragen", "eintragen", "eintragen", "pruefen"};
    static const char *const STAND[ST_N] = {"keine", "fertig", "abgebrochen"};
    nla_t *a = k->ln;
    if (!a) return fehler(j, 503, "Kein Speicher", "speicher");
    nj_leeren(j);
    nj_obj(j);
    nj_kb(j, "auto", !a->auto_aus);
    nj_key(j, "laeuft");
    if (a->phase) {
        nj_obj(j);
        nj_ks(j, "kessel", ID[a->kessel]);
        nj_ks(j, "schritt", SCHRITT[a->phase]);
        nj_ki(j, "prozent", prozent(a));
        nj_obj_ende(j);
    } else nj_null(j);
    nj_key(j, "kessel");
    nj_arr(j);
    for (int i = 0; i < 2; i++) {
        nj_obj(j);
        nj_ks(j, "id", ID[i]);
        nj_ks(j, "stand", STAND[a->stand[i]]);
        nj_ks(j, "grund", GRUND[a->grund[i]]);
        nj_key(j, "modell");
        if (a->m_da[i]) {
            nj_obj(j);
            nj_key(j, "tempo");
            nj_rund(j, (double)a->m[i].tempo, 2);
            nj_key(j, "verzug_s");
            nj_rund(j, (double)a->m[i].verzug, 1);
            nj_key(j, "halten_prozent");
            nj_rund(j, (double)a->m[i].halten, 1);
            nj_obj_ende(j);
        } else nj_null(j);
        drei(j, "alt", a->alt_da[i], a->alt[i]);
        drei(j, "wartet", a->neu_offen[i], a->neu[i]);
        nj_ki(j, "aufheizen_gelernt", a->ring_n[i]);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
    return 200;
}

static int kessel_von(const cJSON *x)  // Bits, 0 = falsch
{
    if (!cJSON_IsString(x)) return 0;
    if (strcmp(x->valuestring, "beide") == 0) return 3;
    return strcmp(x->valuestring, ID[0]) == 0 ? 1 : strcmp(x->valuestring, ID[1]) == 0 ? 2 : 0;
}

static int starten(n_kern_t *k, nla_t *a, int kessel, const char *quelle, n_json_t *aus)
{
    char t[120];
    if (!na_fern_ein_erlaubt(k, quelle, t, sizeof t)) return fehler(aus, 403, t, "fern_ein");
    const rr_status_t *s = &k->rg->status;
    if (s->fehler_verriegelt) return fehler(aus, 409, "Erst den Fehler beheben und quittieren", "fehler_aktiv");
    if (s->eingaenge >> RR_I_HEBEL & 1u) return fehler(aus, 409, "Der Hebel steht oben. Erst nach unten legen", "hebel");
    if (s->zustand != RR_Z_AUFHEIZEN && s->zustand != RR_Z_BEREIT && s->zustand != RR_Z_FUELLEN) return fehler(aus, 409, "Erst die Maschine einschalten", "nicht_ein");
    int32_t dampf_an;
    if (kessel & 2 && (!einst(k, RR_E_DAMPF_AN, &dampf_an) || !dampf_an)) return fehler(aus, 409, "Der Dampfkessel ist ausgeschaltet", "dampf_aus");
    int16_t tief[2] = {0, 0};
    for (int i = 0; i < 2; i++) {
        int32_t w;
        const nrg_einst_t *e = n_regel_einst(k->rg, soll_von(i));   // die Grenze, die diese Platine meldet
        if (!(kessel >> i & 1)) continue;
        if (!einst(k, soll_von(i), &w) || a->soll[i]) return fehler(aus, 409, "Einstellungen noch nicht gelesen, gleich noch einmal", "liest");
        tief[i] = (int16_t)(w - HUB[i] < e->min ? e->min : w - HUB[i]);
        if (w - tief[i] < HUB_MIN) {
            snprintf(t, sizeof t, "%s: Solltemperatur zum Anlernen mindestens auf %d °C stellen", NAME[i], (int)((e->min + HUB_MIN) / 100));
            return fehler(aus, 409, t, "soll_tief");
        }
    }
    mess_frei(a);
    for (int i = 0; i < 2; i++)
        if (kessel >> i & 1) a->tief[i] = tief[i];
    a->offen = (uint8_t)kessel;
    a->geaendert = 0;
    a->zurueck = false;
    beginne(k, a, kessel & 1 ? 0 : 1);
    nk_journal(k, "regel", "Regler anlernen gestartet");
    return nla_get(k, aus);
}

int nla_post(n_kern_t *k, const char *quelle, const cJSON *b, n_json_t *aus)
{
    nla_t *a = k->ln;
    const cJSON *x = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "aktion") : NULL;
    const char *was = cJSON_IsString(x) ? x->valuestring : "";
    if (!a) return fehler(aus, 503, "Kein Speicher", "speicher");
    if (strcmp(was, "abbrechen") == 0) {
        if (a->phase >= P_AUS && a->phase <= P_EIN) return fehler(aus, 409, "Die Werte werden gerade eingetragen, das dauert nur Sekunden", "traegt_ein");
        if (a->phase == P_PRUEFEN) ende(k, a, G_KEIN);
        else if (a->phase) ende(k, a, G_BENUTZER);
        return nla_get(k, aus);
    }
    if (strcmp(was, "auto") == 0) {
        const cJSON *an = cJSON_GetObjectItemCaseSensitive(b, "an");
        if (!cJSON_IsBool(an)) return fehler(aus, 400, "an: true oder false", "an");
        a->auto_aus = !cJSON_IsTrue(an);
        if (a->auto_aus && a->phase == P_KEINE) mess_frei(a);
        a->dirty = true;
        return nla_get(k, aus);
    }
    const bool start = strcmp(was, "starten") == 0;
    if (!start && strcmp(was, "zurueck") != 0) return fehler(aus, 400, "aktion: starten, abbrechen, zurueck oder auto", "aktion");
    const int kessel = kessel_von(cJSON_GetObjectItemCaseSensitive(b, "kessel"));
    if (!kessel) return fehler(aus, 400, "kessel: kaffee, dampf oder beide", "kessel");
    if (a->phase) return fehler(aus, 409, "Das Anlernen läuft schon", "laeuft");
    if (!frisch(k)) return fehler(aus, 503, "Keine Verbindung zur Hauptplatine", "nicht_verbunden");
    if (k->rg->ohne_senden) return fehler(aus, 409, "Der ESP darf nicht an die Hauptplatine senden", "sendefreigabe");
    if (start) return starten(k, a, kessel, quelle, aus);
    char t[120];
    if (!na_fern_ein_erlaubt(k, quelle, t, sizeof t)) return fehler(aus, 403, t, "fern_ein");
    if (k->rg->status.eingaenge >> RR_I_HEBEL & 1u) return fehler(aus, 409, "Der Hebel steht oben. Erst nach unten legen", "hebel");
    for (int i = 0; i < 2; i++) {
        int32_t alt[3];
        if (!(kessel >> i & 1)) continue;
        if (!a->alt_da[i]) return fehler(aus, 409, "Es gibt keine älteren Werte", "keine_alten");
        memcpy(alt, a->alt[i], sizeof alt);
        if (a->neu_offen[i]) a->neu_offen[i] = false;              // noch nicht eingetragen
        else if (vormerken(k, a, i, alt)) a->geaendert |= (uint8_t)(1u << i);
        a->alt_da[i] = false;
        a->stand[i] = ST_KEINE;
        a->m_da[i] = false;
        a->ring_n[i] = 0;
        a->kessel = (uint8_t)i;
    }
    a->dirty = true;
    if (a->geaendert) {
        mess_frei(a);
        a->fortschritt = 0;
        a->zurueck = true;
        phase(a, P_AUS);
    }
    return nla_get(k, aus);
}
