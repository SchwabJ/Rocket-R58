// REST für die Originalplatine mit eigener Software: Fehler, Diagnose, Service, Takt und Einrichtungsassistent.
// Beschreibung und Einhängepunkte: include/n_api_platine.h. Texte zu den Fehlern: n_fehler_hilfe.c.
//
// Wer was entscheidet: Schalten darf nur der Kern auf der Platine. Was er ablehnt, steht hier in verständlichen Worten. Eine Sperre
// kommt nur an zwei Stellen dazu: Eine laufende Heizung lässt sich nicht mit einem zweiten AN verlängern (ein Tastendruck, eine
// Laufzeit), und das Heizen gibt der Assistent erst nach bestandener Probe frei.
//
// Zeit: k->ms ist die Wanduhr und springt mit der ersten NTP-Zeit. Fristen laufen deshalb mit a->uhr, die nur vorwärts geht.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_api_flash.h"
#include "n_api_platine.h"
#include "n_display_roh.h"
#include "n_fehler_hilfe.h"
#include "n_intern.h"
#include "n_lernen_ablauf.h"
#include "n_mini.h"

// ------------------------------------------------------------------ Festlegungen
#define NPL_FEHLER 35                  // F01 bis F27 auf 1..27, 101 bis 107 auf 28..34
#define NPL_ESP 28                     // Platz von 101
#define NPL_VERLAUF 48                 // jüngste Einträge im Verlauf
#define NPL_UHR_OK_S 1577836800u       // ab 01.01.2020 gilt die Uhr als gestellt (wie n_diag.c)
#define NPL_EILIG_MS 30000             // Neues spätestens nach so langer Zeit sichern (wie n_diag.c) …
#define NPL_RUHIG_MS 600000            // … ein flatternder Fehler darf den Flash aber nicht verschleißen:
#define NPL_EILIG_JE_STUNDE 10         // danach nur noch alle 10 min

// Fehler, die nur der ESP sieht: so lange muss es anstehen
#define NPL_STILL_MS 10000             // 101: Ein Neustart der Platine auf Befehl dauert viel kürzer
#define NPL_LADER_MS 3000              // 102
#define NPL_ROCKET_MS 5000             // 103: so lange nach dem letzten Rahmen von Rockets Software
#define NPL_RICHTUNG_MS 5000           // 104: Die Platine meldet die Verbindung sofort, wenn sie den ESP hört (RR_FL_VERBINDUNG)
#define NPL_DISPLAY_MS 15000           // 105: Das Display startet nach dem Einschalten selbst erst
#define NPL_TAKT_PROMILLE 20           // 106: MC9S08PA60_DS.txt, Tabelle ICS, Zeile 11: höchstens ±2,0 % Abweichung vom Abgleich

// Service: Laufzeit je Befehl, die der Kern der Platine erlaubt. Ein neuer Befehl beginnt sie von vorn. Je Heizung sind es zusammen
// höchstens 10 s, danach 50 s Pause (RR_GRENZE)
#define NPL_REST_HEIZUNG_MS 2000       // Plan „Zuordnungsprobe“: sonst 2 s je Tastendruck
#define NPL_REST_MS 5000               // API-Datei, Beispiel service/ausgang

// Zuordnungsprobe. Die Schwellen stammen aus den Heizraten 0,33 K/s Kaffee und 0,16 K/s Dampf.
// Gemessen (test/probe_mitschnitt.h):
// Kaffee springt neben der Heizung nach 9 s um 11,9 K hoch und fällt wieder, Dampf kriecht über Minuten auf 2,7 K.
#define PROBE_HEIZ_MS 10000            // Plan: höchstens 10 s je Heizung
#define PROBE_NEU_MS 1000              // AN erneuern, der Kern schaltet sonst nach 2 s ab
#define PROBE_STEIGT_K 0.6             // gut ein Drittel von 1,6 K; eine Stufe des Wandlers sind kalt 0,1 K (12 Bit, 3,3 kΩ, 60 kΩ)
#define PROBE_RUHT_K 0.3               // darunter hat der Fühler nichts gemerkt
#define PROBE_NEBENBEI 0.25            // oder so viel weniger als der andere: Nachwärme vom letzten Heizen
#define PROBE_VERHAELTNIS 1.2          // Der Kaffeekessel ist kleiner und steigt doppelt so schnell. Ist es umgekehrt, sind BEIDE Paare
                                       // vertauscht, und das sähe sonst richtig aus
#define PROBE_MAX_C 90.0               // Plan: nur unter 90 °C
#define PROBE_GRUND_MS 30000           // Ruhewert und Abkühlen vorher messen
#define PROBE_DRIFT_K 0.15             // kleinere Änderung in 20 s ist Rauschen
#define PROBE_FAELLT_K 0.5             // je 10 s: So schnelles Abkühlen verdeckte den Anstieg
#define PROBE_UNRUHE_MS 180000         // steigt ein Fühler so lange von selbst, bricht die Probe ab
#define PROBE_NACH_MIN_MS 20000        // Nachlauf: Fühler und Kessel hinken der Heizung nach
#define PROBE_NACH_STILL_MS 15000      // so lange kein neuer Höchstwert = fertig
#define PROBE_NACH_MAX_MS 90000
#define PROBE_NEUER_HOECHSTWERT_K 0.05 // Anstieg seit dem letzten gezählten Höchstwert. Dampf kriecht mit 0,02 K/s
#define PROBE_HEIZ_MIN_MS 8000         // kürzer geheizt sagt nichts über die Heizung
#define PROBE_ANTWORT_MS 5000          // so lange auf die Bestätigung der Platine warten

// Freigabe
#define FREIGABE_MAX_MS 60000          // so lange gilt eine bestandene Probe, bis die Platine die Freigabe bestätigt
#define FREIGABE_FREMD_MS 3000         // so lange muss die Platine frei melden, bevor der ESP das ohne eigene Probe übernimmt

enum { VERLAUF_GEKOMMEN = 0, VERLAUF_GEGANGEN, VERLAUF_QUITTIERT };
static const char *const VERLAUF_ART[] = {"gekommen", "gegangen", "quittiert"};

// Ausgänge in der Schreibweise der API
#define NPL_AUSGAENGE 5
static const struct {
    const char *name, *text;
    uint8_t nr;                        // rr_ausgang_t
    bool heizung;
} AUSGANG[NPL_AUSGAENGE] = {
    {"ssr_kaffee", "Heizung Kaffee", RR_A_SSR_KAFFEE, true},   {"ssr_dampf", "Heizung Dampf", RR_A_SSR_DAMPF, true},
    {"pumpe", "Pumpe", RR_A_PUMPE, false},                     {"ventil_kessel", "Ventil Kessel", RR_A_FUELLVENTIL, false},
    {"ventil_netz", "Ventil Netz", RR_A_FESTWASSER, false},
};
#define A_PUMPE 2
#define A_VENTIL_KESSEL 3
#define GEPRUEFT_ALLE 0x1Cu            // Bits der Pumpe und der beiden Ventile. Die Heizungen prüft die Zuordnung
#define GEPRUEFT_VOLL 0x80u            // Ventil Kessel nur abgehakt: Bei vollem Kessel lässt die Platine das Füllen nicht zu
#define TROCKENFEHLER (1u << RR_F_TROCKEN_KAFFEE | 1u << RR_F_TROCKEN_DAMPF)
#define HEIZFEHLER (TROCKENFEHLER | 1u << RR_F_SSR_KLEBT_KAFFEE | 1u << RR_F_SSR_KLEBT_DAMPF)

enum { S_VERBINDUNG = 0, S_TAKT, S_DISPLAY, S_FUEHLER, S_WASSER, S_AUSGAENGE, S_ZUORDNUNG, S_HEIZEN, SCHRITTE };
static const char *const SCHRITT_ID[SCHRITTE] = {"verbindung", "takt", "display", "fuehler", "wasser", "ausgaenge", "zuordnung", "heizen"};
static const char *const SCHRITT_TITEL[SCHRITTE] = {
    "Verbindung zur Platine", "Takt abgleichen", "Display", "Temperaturfühler", "Tank, Sonde und Hebel", "Ausgänge", "Heizungen zuordnen",
    "Erstes Aufheizen"};
static bool pflicht(int s) { return s >= S_FUEHLER && s <= S_ZUORDNUNG; }   // nicht überspringbar, ohne sie keine Freigabe

enum { STAND_OFFEN = 0, STAND_FERTIG, STAND_UEBERSPRUNGEN, STAND_FEHLER, STAND_N };

// Ergebnis der Zuordnungsprobe (dauerhaft gespeichert: nur hinten anfügen)
enum {
    Z_KEINS = 0,
    Z_RICHTIG,
    Z_GEKREUZT,          // Kaffee heizt den Fühler Dampf und umgekehrt
    Z_BEIDE_PAARE,       // passt zueinander, aber die Heizraten sind vertauscht
    Z_KAFFEE_TOT,
    Z_DAMPF_TOT,
    Z_BEIDE_TOT,
    Z_GLEICHER_FUEHLER,  // beide Heizungen bewegen denselben Fühler
    Z_UNKLAR,
    Z_SONDE,
    Z_HEISS,
    Z_ABGEBROCHEN,
    Z_ABGELEHNT,         // die Platine hat Service oder Ausgang abgelehnt
    Z_VERBINDUNG,
    Z_UNRUHE,
    Z_FEHLER,            // während der Probe kam ein Fehler
    Z_VERDACHT,          // F08 bis F11 in der Probe: Die Wärme kam am falschen Fühler an, kein Defekt
    Z_N,
};

enum { J_LEER = 0, J_QUITTIEREN, J_SERVICE, J_AUSGANG, J_TAKT, J_NEU, J_INTERN };
#define NPL_JOBS NRG_JOBS

typedef struct {
    uint32_t id;
    uint8_t art, nr;                   // J_QUITTIEREN: Fehlernummer, J_AUSGANG: Platz in AUSGANG, J_NEU: Schritt
    bool an, verbucht;
} npl_job_t;

enum { P_AUS = 0, P_GRUND, P_SERVICE, P_HEIZT, P_NACH };

typedef struct {
    uint8_t phase, h;                  // h = 0 Kaffee, 1 Dampf
    int64_t ab, unruhe_ab;             // Beginn der Phase, Beginn des Wartens auf ruhige Werte
    int64_t heiz_ab, heiz_neu;         // erstes bestätigtes AN (-1 = noch keins), letztes AN
    int64_t max_uhr;                   // letzter neuer Höchstwert
    uint32_t job;
    double summe[3][2];                // Ruhemessung in drei Teilen zu 10 s
    int n[3];
    double tief[2];                    // tiefster Wert seit der Ruhemessung
    double hoch[2];                    // zuletzt gezählter Höchstwert
    double k[2][2];                    // Anstieg [Heizung][Fühler]
} npl_probe_t;

typedef struct {
    uint32_t zeit;                     // Unix-Zeit in s, 0 = Uhr war nicht gestellt
    uint32_t anzahl;
    int64_t uhr;                       // a->uhr dazu, -1 = aus einem früheren Lauf
} npl_zaehler_t;

typedef struct {
    uint32_t zeit;
    int64_t uhr;
    uint8_t nr, art;                   // nr = Platz 1..34
} npl_verlauf_t;

struct n_platine_api {
    // ---- dauerhaft
    npl_zaehler_t f[NPL_FEHLER];
    npl_verlauf_t v[NPL_VERLAUF];      // [0] = ältester
    uint8_t v_n;
    uint32_t f_aktiv, f_verriegelt;    // zuletzt gemeldet. Nach einem Neustart des ESP zählt ein stehender Fehler nicht noch einmal
    uint8_t esp;                       // Bit n: Fehler 101 + n steht an
    uint8_t f20_ursache, f20_grund;    // zum letzten F20
    bool eigen_gesehen;                // auf der Platine lief schon einmal unsere Software
    bool freigabe;                     // kennlinie_belegt ist gesetzt, und der Assistent weiß davon
    uint8_t stand[SCHRITTE];
    uint8_t geprueft;                  // Bit je Platz in AUSGANG, dazu GEPRUEFT_VOLL
    uint8_t z_ergebnis;
    int16_t z_k[2][2];                 // Anstieg in 0,1 K [Heizung][Fühler]
    // ---- Sichern
    bool belegt, dirty, eilig;
    int64_t gesichert, stunde_ab;      // a->uhr, -1 = noch nie
    uint8_t eilig_n;
    int64_t eil[NPL_FEHLER];           // a->uhr + 1 beim letzten eiligen Sichern je Fehler, 0 = nie
    // ---- flüchtig
    int64_t uhr, wand;                 // ms seit dem Start (nur vorwärts), letzte Wanduhr
    bool wand_da, uhr_gestellt;
    n_regel_t *rg;                     // hier angemeldet für RR_ANZEIGE
    int32_t seite;                     // Seite am Display, -1 = unbekannt
    uint32_t laufzeit_vor;
    bool laufzeit_da;
    uint8_t hebel_gesehen;             // Bit 0 unten, Bit 1 oben, während der Schritt „wasser“ dran ist
    bool sp_gestoert;                  // Einstellungen nicht gespeichert
    int64_t still_ab, lader_ab, richtung_ab, display_ab;   // seit wann, -1 = nicht
    uint32_t rocket_n;
    int64_t rocket_uhr;                // letzter Rahmen von Rockets Software, -1 = keiner
    int64_t info_ab;                   // nächste Abfrage von system_info
    bool board;                        // dieses Board hängt an der Originalplatine
    bool eigen_erzwungen;              // die Einstellung lässt nur unsere Software gelten
    npl_job_t job[NPL_JOBS];
    uint8_t job_i;
    int64_t an_bis[NPL_AUSGAENGE];     // AUS schicken, wenn abgelaufen; -1 = aus
    uint8_t aus_offen;                 // Bit je Platz: AUS noch nicht bestätigt
    bool service_aus_offen;
    bool svc_da, svc_an;               // letzte Bestätigung zum Service
    uint32_t svc_n;                    // STATUS-Zähler dabei
    int64_t aus_ab;                    // nächster Versuch
    bool freigabe_offen;               // Freigabe muss noch auf die Platine
    int64_t freigabe_ab, freigabe_bis;
    int64_t fremd_ab;                  // seit wann die Platine frei meldet, ohne dass der ESP davon weiß, -1 = nicht
    npl_probe_t p;
};

typedef struct n_platine_api npl_t;

// ------------------------------------------------------------------ Hilfen
static int platz(int nr) { return nr >= 1 && nr < NPL_ESP ? nr : nr >= 101 && nr < NFH_E_ENDE ? nr - 101 + NPL_ESP : 0; }
static int nummer(int i) { return i < NPL_ESP ? i : i - NPL_ESP + 101; }

static int fehler(n_json_t *aus, int status, const char *text, const char *code)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status;
}

// Zahl mit Komma, mit Vorzeichen auf Wunsch
static const char *komma(char *aus, size_t max, double v, int stellen, bool vorzeichen)
{
    snprintf(aus, max, vorzeichen ? "%+.*f" : "%.*f", stellen, v);
    for (char *p = aus; *p; p++)
        if (*p == '.') *p = ',';
    return aus;
}

static uint32_t jetzt_s(const n_kern_t *k)
{
    const int64_t s = k->ms / 1000;
    return s >= NPL_UHR_OK_S && s <= UINT32_MAX ? (uint32_t)s : 0;
}

static bool original(const n_kern_t *k) { return k->rg && n_regel_geraet(k->rg) == RR_G_ORIGINALPLATINE; }
static bool verbunden(const n_kern_t *k) { return original(k) && !k->rg->flash_ruhe && n_regel_verbunden(k->rg); }
// Der Lader spricht statt des Programms, auch während n_lader die Leitung hält
static bool im_lader(const n_kern_t *k) { return original(k) && n_regel_lage(k->rg) == NRG_L_LADER; }
static bool im_update(const n_kern_t *k) { return k->rg && n_regel_lage(k->rg) == NRG_L_UPDATE; }
// Verbunden und ein STATUS dieser Verbindung ist da
static const rr_status_t *status(const n_kern_t *k)
{
    if (!verbunden(k) || !k->rg->status_da) return NULL;
    const int64_t alter = n_regel_status_alter(k->rg);
    return alter >= 0 && alter <= RR_VERBINDUNG_WEG_MS ? &k->rg->status : NULL;
}
// Fehler, die Service und Einschalten sperren. F21 heißt nur „noch nicht eingerichtet“
static uint32_t gesperrt(const rr_status_t *s) { return s->fehler_verriegelt & ~(1u << RR_F_KEINE_KENNLINIE); }
static double grad(int16_t t) { return t == RR_T_UNGUELTIG ? NAN : t / 100.0; }

static void merken(npl_t *a, bool eilig)
{
    a->belegt = a->dirty = true;
    if (eilig) a->eilig = true;
}

// Den Oberflächen sagen, dass sie neu lesen sollen (SSE „platine“)
static void melden(n_kern_t *k, const char *was)
{
    char t[40];
    snprintf(t, sizeof t, "{\"was\":\"%s\"}", was);
    nk_ereignis(k, "platine", t);
}

// ------------------------------------------------------------------ Fehler: Zähler und Verlauf
static void verlauf_ablegen(n_kern_t *k, npl_t *a, int i, uint8_t art)
{
    if (a->v_n == NPL_VERLAUF) {
        memmove(&a->v[0], &a->v[1], sizeof a->v[0] * (NPL_VERLAUF - 1));
        a->v_n--;
    }
    a->v[a->v_n++] = (npl_verlauf_t){jetzt_s(k), a->uhr, (uint8_t)i, art};
}

// Derselbe Fehler drängt höchstens einmal je 10 min auf den Flash, gezählt wird im RAM weiter
static bool draengt(npl_t *a, int i)
{
    if (a->eil[i] && a->uhr + 1 - a->eil[i] < NPL_RUHIG_MS) return false;
    a->eil[i] = a->uhr + 1;
    return true;
}

static void kommt(n_kern_t *k, npl_t *a, int i)
{
    a->f[i].anzahl++;
    a->f[i].zeit = jetzt_s(k);
    a->f[i].uhr = a->uhr;
    verlauf_ablegen(k, a, i, VERLAUF_GEKOMMEN);
    merken(a, draengt(a, i));
    melden(k, "fehler");
}

static void geht(n_kern_t *k, npl_t *a, int i, uint8_t art)
{
    verlauf_ablegen(k, a, i, art);
    merken(a, draengt(a, i));
    melden(k, "fehler");
}

// Fehler, die nur der ESP sieht: an oder aus
static void esp_fehler(n_kern_t *k, npl_t *a, int nr, bool an)
{
    const uint8_t bit = (uint8_t)(1u << (nr - 101));
    if (((a->esp & bit) != 0) == an) return;
    a->esp ^= bit;
    char t[96];
    snprintf(t, sizeof t, an ? "%s" : "Behoben: %s", n_fehler_hilfe(nr)->name);
    nk_journal(k, "fehler", t);
    if (an) kommt(k, a, platz(nr));
    else geht(k, a, platz(nr), VERLAUF_GEGANGEN);
}

// Uhr zum ersten Mal gestellt: Zeiten aus diesem Lauf nachtragen
static void zeiten_nachtragen(n_kern_t *k, npl_t *a)
{
    const uint32_t jetzt = jetzt_s(k);
    for (int i = 1; i < NPL_FEHLER; i++)
        if (a->f[i].anzahl && !a->f[i].zeit && a->f[i].uhr >= 0) a->f[i].zeit = jetzt - (uint32_t)((a->uhr - a->f[i].uhr) / 1000);
    for (int i = 0; i < a->v_n; i++)
        if (!a->v[i].zeit && a->v[i].uhr >= 0) a->v[i].zeit = jetzt - (uint32_t)((a->uhr - a->v[i].uhr) / 1000);
    if (a->v_n) merken(a, false);
}

static bool esp_steht(const npl_t *a, int nr) { return (a->esp >> (nr - 101)) & 1u; }

// ------------------------------------------------------------------ Einrichtung: Stand
static int schritt_dran(const npl_t *a)   // erster, der noch nicht erledigt ist, SCHRITTE = alle
{
    for (int s = 0; s < SCHRITTE; s++)
        if (a->stand[s] != STAND_FERTIG && a->stand[s] != STAND_UEBERSPRUNGEN) return s;
    return SCHRITTE;
}

static void schritt_setzen(n_kern_t *k, npl_t *a, int s, uint8_t stand)
{
    a->stand[s] = stand;
    if (stand == STAND_OFFEN) {
        if (s == S_WASSER) a->hebel_gesehen = 0;
        if (s == S_AUSGAENGE) a->geprueft = 0;
        if (s == S_ZUORDNUNG) a->z_ergebnis = Z_KEINS;
    }
    merken(a, true);
    melden(k, "einrichtung");
}

// Freigabe ist weg: Ohne neue Probe gibt es keine neue. Sonst könnte jemand die Fühler umstecken und nur sie bestätigen
static void freigabe_verfallen(n_kern_t *k, npl_t *a)
{
    a->freigabe = a->freigabe_offen = false;
    schritt_setzen(k, a, S_ZUORDNUNG, STAND_OFFEN);
    schritt_setzen(k, a, S_HEIZEN, STAND_OFFEN);
}

// ------------------------------------------------------------------ STATUS (100 ms)
void npl_status(n_kern_t *k, const rr_status_t *s)
{
    npl_t *a = k->npl;
    if (!a || !original(k)) return;
    if (!a->eigen_gesehen) {
        a->eigen_gesehen = true;
        merken(a, true);
    }
    const bool neustart = a->laufzeit_da && ntk_neustart(a->laufzeit_vor, s->laufzeit_ms);
    a->laufzeit_da = true;
    a->laufzeit_vor = s->laufzeit_ms;
    const uint32_t vor = a->f_aktiv | a->f_verriegelt, alle = s->fehler_aktiv | s->fehler_verriegelt;
    const uint32_t quittiert = neustart ? 0 : a->f_verriegelt;
    const bool anders = a->f_aktiv != s->fehler_aktiv || a->f_verriegelt != s->fehler_verriegelt;
    a->f_aktiv = s->fehler_aktiv;
    a->f_verriegelt = s->fehler_verriegelt;
    if (anders) {
        merken(a, false);
        melden(k, "fehler");
    }
    for (int i = 1; i < NPL_ESP; i++) {
        const uint32_t bit = 1u << i;
        if ((alle & bit) && !(vor & bit)) kommt(k, a, i);
        else if (!(alle & bit) && (vor & bit)) geht(k, a, i, quittiert & bit ? VERLAUF_QUITTIERT : VERLAUF_GEGANGEN);
    }
    if (schritt_dran(a) == S_WASSER) a->hebel_gesehen |= (s->eingaenge >> RR_I_HEBEL) & 1u ? 2u : 1u;

    // Freigabe: Was auf der Platine steht, gilt. Solange „neu“ unterwegs ist, meldet sie noch den alten oder schon den neuen Stand
    const bool frei = (s->flags & RR_FL_KENNLINIE) != 0;
    for (int x = 0; x < NPL_JOBS; x++)
        if (a->job[x].art == J_NEU && a->job[x].id && !a->job[x].verbucht) return;
    if (a->freigabe_offen && neustart) {
        freigabe_verfallen(k, a);      // Die Probe galt der Platine, die eben noch lief
    } else if (frei && a->freigabe_offen) {
        a->freigabe = true;
        a->freigabe_offen = false;
        nk_journal(k, "platine", "Einrichtung bestanden, Heizen und Füllen sind freigegeben");
        merken(a, true);
        melden(k, "einrichtung");
    } else if (!frei && a->freigabe) {
        // Nicht von hier zurückgenommen: Werkseinstellung, verlorene Einstellungen (F22) oder ein Update. Nie von selbst neu freigeben,
        // alle vier Pflichtschritte sind neu zu bestehen
        for (int i = S_FUEHLER; i <= S_AUSGAENGE; i++) schritt_setzen(k, a, i, STAND_OFFEN);
        freigabe_verfallen(k, a);
        nk_journal(k, "platine", "Die Platine hat ihre Freigabe verloren: Einrichtung wiederholen, bis dahin heizt sie nicht");
    }
    // Umgekehrt: Der ESP ist neu oder hat seinen Speicher verloren, die Platine ist schon eingerichtet. Ab Werk ist sie es nie, den
    // Wert 1 schreibt nur ein bestandener Assistent
    if (!frei || a->freigabe) {
        a->fremd_ab = -1;
    } else if (a->fremd_ab < 0) {
        a->fremd_ab = a->uhr;
    } else if (a->uhr - a->fremd_ab >= FREIGABE_FREMD_MS && a->p.phase == P_AUS) {
        a->fremd_ab = -1;
        a->freigabe = true;
        for (int i = S_FUEHLER; i <= S_ZUORDNUNG; i++) schritt_setzen(k, a, i, STAND_FERTIG);
    }
}

static void zusatz(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)   // aus n_regel: Seite am Display
{
    (void)ms;
    npl_t *a = ((n_kern_t *)ctx)->npl;
    rr_anzeige_t x;
    if (!a || typ != RR_ANZEIGE || !rr_unpack_anzeige(nutz, n, &x)) return;
    a->seite = x.art == RR_ANZ_WEG ? -1 : x.seite;
}

// ------------------------------------------------------------------ Aufträge
static uint32_t job_merken(npl_t *a, uint32_t id, uint8_t art, int nr, bool an)
{
    if (!id) return 0;
    a->job[a->job_i] = (npl_job_t){id, art, (uint8_t)nr, an, false};
    a->job_i = (uint8_t)((a->job_i + 1) % NPL_JOBS);
    return id;
}

static uint32_t befehl(n_kern_t *k, uint8_t b, int32_t arg, uint8_t art, int nr, bool an)
{
    return job_merken(k->npl, n_regel_befehl(k->rg, b, arg, 0), art, nr, an);
}

static uint32_t ausgang_senden(n_kern_t *k, int i, bool an, uint8_t art)
{
    return befehl(k, RR_B_AUSGANG, ((int32_t)AUSGANG[i].nr << 8) | (an ? 1 : 0), art, i, an);
}

static int rest_ms(int i) { return AUSGANG[i].heizung ? NPL_REST_HEIZUNG_MS : NPL_REST_MS; }
static bool im_service(const rr_status_t *s) { return s && s->zustand == RR_Z_SERVICE; }

// Der STATUS ist bis zu 100 ms alt: Bis zwei neue da sind, gilt, was die Platine eben bestätigt hat
static bool service_an(const n_kern_t *k, const npl_t *a)
{
    return a->svc_da && status(k) && k->rg->status_n - a->svc_n < 2 ? a->svc_an : im_service(status(k));
}

// Im Behälterbetrieb lehnt die Platine das Festwasserventil ab (or_service.c), das Tankventil läuft mit der Pumpe
static bool aus_behaelter(const n_kern_t *k)
{
    const nrg_einst_t *quelle = k->rg ? n_regel_einst(k->rg, RR_E_WASSERQUELLE) : NULL;
    return quelle && quelle->wert == 1;
}

// Füllen abgelehnt, weil die Sonde nass ist: Das Ventil lässt sich jetzt nicht prüfen
static bool kessel_voll(const n_kern_t *k, int i, const nrg_job_t *r)
{
    const rr_status_t *s = status(k);
    return r && r->ergebnis == RR_URSACHE_BESTEHT && i == A_VENTIL_KESSEL && s && s->sonde_kessel == RR_S_NASS && !(s->eingaenge >> RR_I_HEBEL & 1u);
}

// Fertige Aufträge einmal verbuchen, egal ob noch jemand auf die Antwort wartet
static void jobs_verbuchen(n_kern_t *k, npl_t *a)
{
    for (int x = 0; x < NPL_JOBS; x++) {
        npl_job_t *j = &a->job[x];
        if (!j->id || j->verbucht || !k->rg) continue;
        const nrg_job_t *r = n_regel_job(k->rg, j->id);
        if (r && r->stand != NRG_J_FERTIG) continue;
        j->verbucht = true;
        const bool ok = r && r->ergebnis == RR_OK;
        if (j->art == J_AUSGANG && j->an && (ok || kessel_voll(k, j->nr, r))) {
            // Das Kesselventil läuft oft schon beim Füllen im Schritt davor
            const int dran = schritt_dran(a);
            const uint8_t neu = (uint8_t)(1u << j->nr | (ok ? 0u : GEPRUEFT_VOLL));
            if (ok) a->an_bis[j->nr] = a->uhr + rest_ms(j->nr);
            if (!(a->geprueft >> j->nr & 1u) && (dran == S_AUSGAENGE || dran == S_WASSER)) {
                a->geprueft |= neu;
                merken(a, true);
                melden(k, "einrichtung");
            }
        } else if (j->art == J_AUSGANG && j->an && r && r->ergebnis == NRG_E_ZEIT) {
            a->aus_offen |= (uint8_t)(1u << j->nr);   // ob es ankam, ist unklar: sicherheitshalber aus
        } else if ((j->art == J_AUSGANG || j->art == J_INTERN) && !j->an && j->nr < NPL_AUSGAENGE && ok) {
            a->aus_offen &= (uint8_t)~(1u << j->nr);
            a->an_bis[j->nr] = -1;
        } else if (j->art == J_SERVICE && ok) {
            a->svc_da = true;
            a->svc_an = j->an;
            a->svc_n = k->rg->status_n;
            if (!j->an) a->service_aus_offen = false;
        } else if (j->art == J_NEU && ok) {
            schritt_setzen(k, a, j->nr, STAND_OFFEN);
            freigabe_verfallen(k, a);
            nk_journal(k, "platine", "Freigabe zurückgenommen, die Maschine heizt und füllt nicht");
        }
    }
}

static bool job_laeuft(const n_kern_t *k, uint32_t id, int *ergebnis)   // ergebnis: rr_ergebnis_t, NRG_E_*, -1 = läuft
{
    const nrg_job_t *r = id && k->rg ? n_regel_job(k->rg, id) : NULL;
    *ergebnis = !r ? NRG_E_ZEIT : r->stand == NRG_J_FERTIG ? r->ergebnis : -1;
    return *ergebnis < 0;
}

// AUS so lange wiederholen, bis es gilt. Fällt die Verbindung aus, schaltet die Platine selbst ab
static void aus_schritt(n_kern_t *k, npl_t *a)
{
    const rr_status_t *s = status(k);
    for (int i = 0; i < NPL_AUSGAENGE; i++)
        if (a->an_bis[i] >= 0 && a->uhr >= a->an_bis[i]) {
            a->an_bis[i] = -1;
            a->aus_offen |= (uint8_t)(1u << i);
        }
    if ((!a->aus_offen && !a->service_aus_offen) || !s || k->rg->ohne_senden || a->uhr < a->aus_ab) return;
    if (!im_service(s)) {              // außerhalb des Service gehören die Ausgänge der Regelung
        a->aus_offen = 0;
        a->service_aus_offen = false;
        return;
    }
    a->aus_ab = a->uhr + 400;          // ein Auftrag ist nach höchstens 3 × 100 ms entschieden (NRG_PROBEN)
    for (int i = 0; i < NPL_AUSGAENGE; i++)
        if (a->aus_offen >> i & 1u) ausgang_senden(k, i, false, J_INTERN);
    if (a->service_aus_offen) befehl(k, RR_B_SERVICE, 0, J_SERVICE, 0, false);
}

// ------------------------------------------------------------------ Zuordnungsprobe
static bool probe_laeuft(const npl_t *a) { return a->p.phase != P_AUS; }

static void probe_ende(n_kern_t *k, npl_t *a, uint8_t ergebnis)
{
    a->p.phase = P_AUS;
    a->aus_offen |= 0x3u;              // beide Heizungen, danach der Service
    a->service_aus_offen = true;
    a->aus_ab = 0;
    a->z_ergebnis = ergebnis;
    for (int h = 0; h < 2; h++)
        for (int f = 0; f < 2; f++) a->z_k[h][f] = (int16_t)lround(a->p.k[h][f] * 10);
    schritt_setzen(k, a, S_ZUORDNUNG, ergebnis == Z_RICHTIG ? STAND_FERTIG : ergebnis == Z_ABGEBROCHEN ? STAND_OFFEN : STAND_FEHLER);
    a->z_ergebnis = ergebnis;          // schritt_setzen löscht es bei „offen“
    if (ergebnis == Z_RICHTIG) {
        a->freigabe_offen = true;
        a->freigabe_ab = 0;
        a->freigabe_bis = a->uhr + FREIGABE_MAX_MS;
    }
    aus_schritt(k, a);
}

static uint8_t probe_bewerten(const double k[2][2])
{
    bool auf[2][2], ruhig[2][2];
    for (int h = 0; h < 2; h++)
        for (int f = 0; f < 2; f++) {
            auf[h][f] = k[h][f] >= PROBE_STEIGT_K;
            ruhig[h][f] = k[h][f] < PROBE_RUHT_K || k[h][f] < PROBE_NEBENBEI * k[h][!f];
        }
    const bool tot[2] = {ruhig[0][0] && ruhig[0][1], ruhig[1][0] && ruhig[1][1]};
    if (tot[0] && tot[1]) return Z_BEIDE_TOT;
    if (tot[0]) return Z_KAFFEE_TOT;
    if (tot[1]) return Z_DAMPF_TOT;
    if (auf[0][1] && ruhig[0][0] && auf[1][0] && ruhig[1][1]) return Z_GEKREUZT;
    if ((auf[0][0] && ruhig[0][1] && auf[1][0] && ruhig[1][1]) || (auf[0][1] && ruhig[0][0] && auf[1][1] && ruhig[1][0]))
        return Z_GLEICHER_FUEHLER;
    if (auf[0][0] && ruhig[0][1] && auf[1][1] && ruhig[1][0]) {
        if (k[0][0] >= PROBE_VERHAELTNIS * k[1][1]) return Z_RICHTIG;
        if (k[1][1] >= PROBE_VERHAELTNIS * k[0][0]) return Z_BEIDE_PAARE;
    }
    return Z_UNKLAR;
}

static void probe_ruhe(npl_t *a)       // Ruhemessung von vorn
{
    a->p.phase = P_GRUND;
    a->p.ab = a->uhr;
    memset(a->p.summe, 0, sizeof a->p.summe);
    memset(a->p.n, 0, sizeof a->p.n);
}

static void probe_schritt(n_kern_t *k, npl_t *a)
{
    npl_probe_t *p = &a->p;
    if (p->phase == P_AUS) return;
    const rr_status_t *s = status(k);
    if (!s) return probe_ende(k, a, Z_VERBINDUNG);
    const double t[2] = {grad(s->t_kaffee), grad(s->t_dampf)};
    // F08/F09 nur verriegelt: „aktiv“ heißt bis Software 1.2 schon „steigt gerade schnell“, und das ist neben der Heizung normal
    if ((s->fehler_verriegelt | (s->fehler_aktiv & ~TROCKENFEHLER)) & HEIZFEHLER) return probe_ende(k, a, Z_VERDACHT);
    if (gesperrt(s) || isnan(t[0]) || isnan(t[1])) return probe_ende(k, a, Z_FEHLER);
    if (s->zustand != RR_Z_STANDBY && s->zustand != RR_Z_SERVICE) return probe_ende(k, a, Z_ABGEBROCHEN);
    if (s->sonde_kessel != RR_S_NASS) return probe_ende(k, a, Z_SONDE);
    if (t[0] >= PROBE_MAX_C || t[1] >= PROBE_MAX_C) return probe_ende(k, a, Z_HEISS);
    const int64_t seit = a->uhr - p->ab;
    int e;
    switch (p->phase) {
    case P_GRUND: {
        if (seit < PROBE_GRUND_MS) {
            const int teil = (int)(seit / (PROBE_GRUND_MS / 3));
            for (int f = 0; f < 2; f++) p->summe[teil][f] += t[f];
            p->n[teil]++;
            return;
        }
        if (!p->n[0] || !p->n[1] || !p->n[2]) return probe_ruhe(a);
        bool unruhig = false;
        for (int f = 0; f < 2; f++) {
            const double m0 = p->summe[0][f] / p->n[0], m1 = p->summe[1][f] / p->n[1], m2 = p->summe[2][f] / p->n[2];
            const double d1 = m1 - m0, d2 = m2 - m1;
            p->tief[f] = m2;
            if (fabs(m2 - m0) < PROBE_DRIFT_K) continue;
            // Steigt noch, fällt schnell (das verdeckte den Anstieg) oder immer schneller (kurz nach dem Höchstwert)
            if (m2 > m0 || d2 < -PROBE_FAELLT_K || d2 < 1.3 * d1 - PROBE_NEUER_HOECHSTWERT_K) unruhig = true;
        }
        if (unruhig) {                 // Nachlauf der ersten Heizung oder eben noch geheizt: warten
            if (a->uhr - p->unruhe_ab >= PROBE_UNRUHE_MS) return probe_ende(k, a, Z_UNRUHE);
            return probe_ruhe(a);
        }
        p->phase = P_SERVICE;
        p->ab = a->uhr;
        p->heiz_ab = -1;
        p->hoch[0] = p->hoch[1] = 0;
        // Aus dem Service heraus lehnt die Platine SERVICE ab
        p->job = service_an(k, a) ? 0 : befehl(k, RR_B_SERVICE, 1, J_INTERN, NPL_AUSGAENGE, true);
        a->service_aus_offen = false;
        return;
    }
    case P_SERVICE:                    // warten auf Service, dann auf das erste AN
        if (seit >= PROBE_ANTWORT_MS) return probe_ende(k, a, Z_ABGELEHNT);
        if (!im_service(s)) {
            if (!job_laeuft(k, p->job, &e) && e != RR_OK) return probe_ende(k, a, Z_ABGELEHNT);
            return;
        }
        p->phase = P_HEIZT;
        p->ab = p->heiz_neu = a->uhr;
        p->job = ausgang_senden(k, p->h, true, J_INTERN);
        return;
    case P_HEIZT:
        if (!job_laeuft(k, p->job, &e)) {
            // RR_GRENZE mitten im Heizen: Die Platine zählt die 10 s selbst und war etwas früher fertig
            if (e != RR_OK && !(e == RR_GRENZE && p->heiz_ab >= 0)) return probe_ende(k, a, Z_ABGELEHNT);
            if (p->heiz_ab < 0) p->heiz_ab = p->heiz_neu;
            // Von der letzten Probe ist noch Heizzeit verbraucht
            if (e == RR_GRENZE && a->uhr - p->heiz_ab < PROBE_HEIZ_MIN_MS) return probe_ende(k, a, Z_ABGELEHNT);
        }
        if (seit >= PROBE_HEIZ_MS || e == RR_GRENZE) {
            a->aus_offen |= (uint8_t)(1u << p->h);
            a->service_aus_offen = true;
            a->aus_ab = 0;
            aus_schritt(k, a);
            p->phase = P_NACH;
            p->ab = p->max_uhr = a->uhr;
        } else if (e >= 0 && a->uhr - p->heiz_neu >= PROBE_NEU_MS && seit <= PROBE_HEIZ_MS - PROBE_NEU_MS) {
            p->heiz_neu = a->uhr;
            p->job = ausgang_senden(k, p->h, true, J_INTERN);
        }
        break;
    default: break;
    }
    // Anstieg über den tiefsten Wert seither. Abkühlen wird nicht herausgerechnet: Jede Vorhersage täuschte an der Maschine einen
    // Anstieg vor (1,0 K und 0,5 K, während der Kaffeekessel durchgehend fiel)
    for (int f = 0; f < 2; f++) {
        if (t[f] < p->tief[f]) p->tief[f] = t[f];
        const double d = t[f] - p->tief[f];
        if (d > p->hoch[f] + PROBE_NEUER_HOECHSTWERT_K) {
            p->hoch[f] = d;
            p->max_uhr = a->uhr;
        }
        if (d > p->k[p->h][f]) p->k[p->h][f] = d;
    }
    if (p->phase != P_NACH) return;
    const int64_t nach = a->uhr - p->ab;
    if (nach < PROBE_NACH_MAX_MS && (nach < PROBE_NACH_MIN_MS || a->uhr - p->max_uhr < PROBE_NACH_STILL_MS)) return;
    if (p->h == 0) {
        p->h = 1;
        p->unruhe_ab = a->uhr;
        return probe_ruhe(a);
    }
    probe_ende(k, a, probe_bewerten(p->k));
}

static const char *zuordnung_text(const npl_t *a, char *t, size_t max)
{
    char x[2][16];
    switch (a->z_ergebnis) {
    case Z_RICHTIG:
        snprintf(t, max, "Kaffee %s °C, Dampf %s °C, richtig zugeordnet", komma(x[0], sizeof x[0], a->z_k[0][0] / 10.0, 1, true),
                 komma(x[1], sizeof x[1], a->z_k[1][1] / 10.0, 1, true));
        return t;
    case Z_GEKREUZT: return "Fühler oder Heizungen sind vertauscht. Netzstecker ziehen und entweder CN1 mit CN2 oder CN7 mit CN8 tauschen, nicht beides";
    case Z_BEIDE_PAARE: return "Vermutlich sind Fühler und Heizungen beide vertauscht. Netzstecker ziehen, CN1 mit CN2 und CN7 mit CN8 tauschen";
    case Z_KAFFEE_TOT: return "Heizung Kaffee ohne Wirkung. Stecker CN8, SSR und Sicherheitsthermostat prüfen";
    case Z_DAMPF_TOT: return "Heizung Dampf ohne Wirkung. Stecker CN7, SSR und Sicherheitsthermostat prüfen";
    case Z_BEIDE_TOT: return "Beide Heizungen ohne Wirkung. Stecker CN7 und CN8, SSR und Sicherheitsthermostate prüfen";
    case Z_GLEICHER_FUEHLER: return "Beide Heizungen wirken auf denselben Fühler. Stecker CN1, CN2, CN7 und CN8 und ihre Kabel prüfen";
    case Z_UNKLAR: return "Nicht eindeutig. Kessel abkühlen lassen und die Probe wiederholen";
    case Z_SONDE: return "Die Sonde im Dampfkessel ist trocken. Erst den Kessel füllen";
    case Z_HEISS: return "Zu heiß für die Probe. Unter 90 °C abkühlen lassen";
    case Z_ABGEBROCHEN: return "Abgebrochen";
    case Z_ABGELEHNT: return "Die Platine hat das Heizen abgelehnt. Eine Minute warten und wiederholen";
    case Z_VERBINDUNG: return "Verbindung zur Platine verloren";
    case Z_UNRUHE: return "Ein Kessel wird noch wärmer oder kühlt schnell ab. Eine Minute warten und wiederholen";
    case Z_FEHLER: return "Während der Probe kam ein Fehler. Erst den Fehler beheben";
    case Z_VERDACHT: return "Nicht bestanden, vermutlich sind Fühler oder Heizungen vertauscht. Netzstecker ziehen, CN1, CN2, CN7 und CN8 prüfen";
    default: return NULL;
    }
}

// ------------------------------------------------------------------ Einrichtung: automatische Prüfung je Schritt
// Lässt sich der Schritt jetzt abschließen? text = was die Daten sagen, sonst was fehlt
static bool schritt_pruefen(const n_kern_t *k, const npl_t *a, int s, char *t, size_t max)
{
    const rr_status_t *st = status(k);
    char x[2][16];
    t[0] = 0;
    if (!st) {
        const char *warum = "Keine Verbindung zur Platine";
        if (im_update(k)) warum = "Gerade läuft ein Update der Platine";
        else if (im_lader(k)) warum = "Die Platine wartet auf ihre Software";
        else if (esp_steht(a, NFH_E_FALSCHE_SOFTWARE)) warum = "Auf der Platine läuft andere Software";
        snprintf(t, max, "%s", warum);
        return false;
    }
    switch (s) {
    case S_VERBINDUNG:
        if (!k->rg->hallo_da || k->rg->hallo.protokoll != RR_VERSION || k->rg->diag_fremd) {
            snprintf(t, max, "%s", !k->rg->hallo_da ? "Die Platine stellt sich noch nicht vor" : "Die Software der Platine passt nicht zum ESP");
            return false;
        }
        if (!(st->flags & RR_FL_VERBINDUNG)) {
            snprintf(t, max, "%s", k->rg->ohne_senden ? "Der ESP darf noch nicht senden" : "Die Platine hört den ESP nicht");
            return false;
        }
        snprintf(t, max, "Eigene Software %u.%u meldet sich", (unsigned)(k->rg->hallo.fw_version >> 8), (unsigned)(k->rg->hallo.fw_version & 0xFF));
        return true;
    case S_TAKT: {
        ntk_ergebnis_t e;
        ntk_ergebnis(&k->rg->takt, &e);
        if (e.neustart_offen) {
            snprintf(t, max, "Korrektur gespeichert, Platine neu starten");
            return false;
        }
        if (e.guete != NTK_G_GUT) {
            const int rest = NTK_VERLAESSLICH_S - e.gemessen_s;
            if (rest > 0) snprintf(t, max, "Misst noch %d s", rest);
            else snprintf(t, max, "Misst noch, die Werte schwanken");
            return false;
        }
        komma(x[0], sizeof x[0], fabs(e.abweichung) / 10, 1, false);
        // Reicht die Einstellung nicht ganz, genügt es, solange der Chip in seinen eigenen Grenzen läuft
        const bool gut = (!e.noetig || (e.ausserhalb && e.vorschlag == e.korrektur)) && abs(e.abweichung_promille) < NPL_TAKT_PROMILLE;
        snprintf(t, max, gut ? "Abweichung %s %%" : "Abweichung %s %%, erst die Korrektur übernehmen", x[0]);
        return gut;
    }
    case S_DISPLAY: {
        const bool da = (st->flags & RR_FL_ANZEIGE) != 0;
        snprintf(t, max, da ? "Display antwortet" : "Display meldet sich nicht");
        return da;
    }
    case S_FUEHLER: {
        static const char *const NAME[2] = {"Kaffee", "Dampf"};
        const double g[2] = {grad(st->t_kaffee), grad(st->t_dampf)};
        const uint32_t f = st->fehler_aktiv | st->fehler_verriegelt;
        for (int i = 0; i < 2; i++) {
            if (isnan(g[i]) || (st->fehler_aktiv >> (RR_F_NTC_KAFFEE + i) & 1u)) {
                snprintf(t, max, "Fühler %s liefert keinen Wert", NAME[i]);
                return false;
            }
        }
        if (f & (1u << RR_F_NTC_KAFFEE | 1u << RR_F_NTC_DAMPF)) {
            snprintf(t, max, "Beide Fühler messen wieder. Erst den Fehler quittieren");
            return false;
        }
        snprintf(t, max, "Kaffee %s °C, Dampf %s °C", komma(x[0], sizeof x[0], g[0], 1, false), komma(x[1], sizeof x[1], g[1], 1, false));
        return true;
    }
    case S_WASSER: {
        if (st->sonde_kessel != RR_S_NASS) {
            // Der leere Kessel ist beim ersten Start der Normalfall. F12 heißt dann nur, dass er nicht von selbst voll wurde
            const bool f12 = (st->fehler_aktiv | st->fehler_verriegelt) >> RR_F_FUELLZEIT & 1u;
            snprintf(t, max, "%s", st->sonde_kessel != RR_S_TROCKEN ? "Die Sonde im Dampfkessel liefert keinen Wert"
                                   : f12 ? "Der Dampfkessel ist leer. F12 quittieren, dann im Service mit dem Kesselventil füllen"
                                         : "Der Dampfkessel ist leer. Im Service mit dem Kesselventil füllen");
            return false;
        }
        if (st->sonde_tank != RR_S_NASS && st->sonde_tank != RR_S_AUS) {
            snprintf(t, max, st->sonde_tank == RR_S_TROCKEN ? "Der Tank ist leer" : "Der Tankfühler liefert keinen Wert");
            return false;
        }
        const char *wasser = st->sonde_tank == RR_S_AUS ? "Festwasser" : "Tank voll";
        if (a->hebel_gesehen != 3 && a->stand[S_WASSER] != STAND_FERTIG) {
            snprintf(t, max, "Sonde nass, %s. Hebel einmal nach oben und wieder nach unten legen", wasser);
            return false;
        }
        if (st->eingaenge >> RR_I_HEBEL & 1u) {
            snprintf(t, max, "Sonde nass, %s. Hebel wieder nach unten legen", wasser);
            return false;
        }
        snprintf(t, max, "Sonde nass, %s, Hebel schaltet", wasser);
        return true;
    }
    case S_AUSGAENGE: {
        n_kopieren(t, max, "Noch schalten: ");
        const size_t anfang = strlen(t);
        const bool behaelter = aus_behaelter(k);
        for (int i = 0; i < NPL_AUSGAENGE; i++) {
            if (!(GEPRUEFT_ALLE >> i & 1u) || (a->geprueft >> i & 1u) || (behaelter && AUSGANG[i].nr == RR_A_FESTWASSER)) continue;
            if (strlen(t) > anfang) n_anhaengen(t, max, ", ");
            n_anhaengen(t, max, AUSGANG[i].text);
        }
        if (strlen(t) > anfang) return false;
        const bool voll = (a->geprueft & GEPRUEFT_VOLL) != 0;
        snprintf(t, max, "%s%s. Hebel hoch, Pumpe halten",
                 behaelter ? (voll ? "Pumpe geschaltet" : "Pumpe und Ventil Kessel geschaltet")
                           : (voll ? "Pumpe und Ventil Netz geschaltet" : "Pumpe und beide Ventile geschaltet"),
                 voll ? ". Ventil Kessel ungeprüft, der Kessel ist voll" : "");
        return true;
    }
    case S_ZUORDNUNG: {
        const char *z = zuordnung_text(a, t, max);
        if (z && z != t) snprintf(t, max, "%s", z);
        if (!z && a->stand[s] == STAND_FERTIG) snprintf(t, max, "Auf der Platine schon bestätigt");
        return a->stand[s] == STAND_FERTIG;
    }
    default: {                         // S_HEIZEN
        if (!(st->flags & RR_FL_KENNLINIE)) {
            snprintf(t, max, a->freigabe_offen ? "Freigabe wird geschrieben" : "Heizen ist noch nicht freigegeben");
            return false;
        }
        if (st->zustand == RR_Z_BEREIT || st->zustand == RR_Z_BEZUG) {
            snprintf(t, max, "Betriebsbereit");
            return true;
        }
        if (st->zustand == RR_Z_AUFHEIZEN || st->zustand == RR_Z_FUELLEN) {
            if (isnan(grad(st->t_kaffee)) || isnan(grad(st->t_dampf))) snprintf(t, max, "Heizt auf");
            else snprintf(t, max, "Kaffee %s °C, Dampf %s °C", komma(x[0], sizeof x[0], grad(st->t_kaffee), 1, false),
                          komma(x[1], sizeof x[1], grad(st->t_dampf), 1, false));
            return false;
        }
        snprintf(t, max, "Maschine einschalten und aufheizen lassen");
        return false;
    }
    }
}

// ------------------------------------------------------------------ Fehler, die nur der ESP sieht
static bool seit(npl_t *a, int64_t *ab, bool ist, int64_t dauer)   // steht ist schon so lange an?
{
    if (!ist) *ab = -1;
    else if (*ab < 0) *ab = a->uhr;
    return ist && a->uhr - *ab >= dauer;
}

// Fehler mit Anlaufzeit. Besteht die Ursache, aber noch nicht lang genug, bleibt er, wie er ist: Sonst zählte er nach jedem Neustart neu
static void esp_fehler_seit(n_kern_t *k, npl_t *a, int nr, int64_t *ab, bool ist, int64_t dauer)
{
    const bool lang = seit(a, ab, ist, dauer);
    if (lang || !ist) esp_fehler(k, a, nr, lang);
}

static void info_holen(n_kern_t *k, npl_t *a)
{
    if (!k->pf.system_info || a->uhr < a->info_ab) return;
    a->info_ab = a->uhr + 1000;
    n_system_info_t i;
    memset(&i, 0, sizeof i);
    k->pf.system_info(k->pf.ctx, &i);
    a->board = i.platine_wahl != NULL;
    a->eigen_erzwungen = i.platine_wahl && strcmp(i.platine_wahl, "eigen") == 0;
    if (i.platine_rahmen_original != a->rocket_n) {
        a->rocket_n = i.platine_rahmen_original;
        a->rocket_uhr = a->uhr;
    }
}

static bool board_da(const n_kern_t *k) { return original(k) || k->npl->board; }

static void esp_schritt(n_kern_t *k, npl_t *a)
{
    // Speicher: Einstellungen nicht gesichert oder ein Bereich des Datenspeichers meldet Fehler
    bool sp = a->sp_gestoert;
    for (int i = 0; i < NSP_ARTEN; i++) sp |= k->sp.b[i].fehler != 0;
    esp_fehler(k, a, NFH_E_SPEICHER, sp);
    if (im_update(k)) {                // Die Leitung gehört n_lader. Danach beginnt alles neu
        a->still_ab = a->lader_ab = a->richtung_ab = a->display_ab = -1;
        return;
    }
    const bool lader = im_lader(k);
    const rr_status_t *s = status(k);
    const bool rocket = !s && !lader && a->rocket_uhr >= 0 && a->uhr - a->rocket_uhr < NPL_ROCKET_MS;
    // Vor dem ersten Aufspielen läuft Rockets Software zu Recht, dann fehlt auch unsere nicht
    const bool erwartet = a->eigen_gesehen || a->eigen_erzwungen;
    const bool version = original(k) && n_regel_lage(k->rg) == NRG_L_VERSION;
    const bool passt_nicht = version || (s && ((k->rg->hallo_da && k->rg->hallo.protokoll != RR_VERSION) || k->rg->diag_fremd));
    // Ein Zustand, der sich gerade nicht beurteilen lässt, bleibt stehen, wie er ist
    esp_fehler_seit(k, a, NFH_E_LADER, &a->lader_ab, lader, NPL_LADER_MS);
    esp_fehler(k, a, NFH_E_FALSCHE_SOFTWARE, (rocket && erwartet) || passt_nicht);
    esp_fehler_seit(k, a, NFH_E_KEINE_VERBINDUNG, &a->still_ab, erwartet && !s && !lader && !rocket && !version, NPL_STILL_MS);
    if (!s) {
        a->richtung_ab = a->display_ab = -1;
        return;
    }
    esp_fehler_seit(k, a, NFH_E_EINE_RICHTUNG, &a->richtung_ab, !(s->flags & RR_FL_VERBINDUNG), NPL_RICHTUNG_MS);
    esp_fehler_seit(k, a, NFH_E_DISPLAY, &a->display_ab, !(s->flags & RR_FL_ANZEIGE) && !ndp_laeuft(k->display_roh), NPL_DISPLAY_MS);
    ntk_ergebnis_t e;
    ntk_ergebnis(&k->rg->takt, &e);
    const rr_diag_t *d = n_regel_diag(k->rg, NULL);
    const bool verworfen = e.verworfen || (d && (d->eeprom & 8u));   // rr_diag_t.eeprom Bit 3: läuft ohne die Korrektur
    if (verworfen || e.guete == NTK_G_GUT) esp_fehler(k, a, NFH_E_TAKT, verworfen || abs(e.abweichung_promille) >= NPL_TAKT_PROMILLE);
}

void npl_speicher_melden(n_kern_t *k, bool gestoert)
{
    if (!k) return;
    k->einst_fehler_ms = gestoert ? k->ms : N_KEINE;   // der Takt wiederholt (n_kern_schritt)
    if (k->npl) k->npl->sp_gestoert = gestoert;
}

// ------------------------------------------------------------------ Takt des Kerns (200 ms)
void npl_schritt(n_kern_t *k, int64_t ms)
{
    npl_t *a = k->npl;
    if (!a) return;
    // Sprünge der Wanduhr (NTP) zählen nicht. Der Kern läuft alle 200 ms, 2 s Lücke gibt es höchstens bei einem langen Flash-Zugriff
    const int64_t d = a->wand_da ? ms - a->wand : 0;
    a->uhr += d < 0 ? 0 : d > 2000 ? 200 : d;
    a->wand = ms;
    a->wand_da = true;
    if (!a->uhr_gestellt && jetzt_s(k)) {
        a->uhr_gestellt = true;
        zeiten_nachtragen(k, a);
    }
    if (a->rg != k->rg) {
        a->rg = k->rg;
        a->svc_da = false;
        a->seite = -1;
        a->laufzeit_da = false;
        if (original(k)) n_regel_zusatz(k->rg, zusatz, k);
    }
    info_holen(k, a);
    if (!board_da(k)) return;
    esp_schritt(k, a);
    const rr_status_t *s = status(k);
    // Grund zu F20 festhalten: Nach dem nächsten Ausschalten weiß ihn die Platine nicht mehr
    const rr_diag_t *dg = s ? n_regel_diag(k->rg, NULL) : NULL;
    if (dg && k->rg->hallo_da && ((s->fehler_aktiv | s->fehler_verriegelt) >> RR_F_NEUSTART & 1u) &&
        (a->f20_ursache != k->rg->hallo.reset_ursache || a->f20_grund != dg->grund)) {
        a->f20_ursache = k->rg->hallo.reset_ursache;
        a->f20_grund = dg->grund;
        merken(a, true);
    }
    jobs_verbuchen(k, a);
    probe_schritt(k, a);
    aus_schritt(k, a);
    if (a->freigabe_offen && a->uhr >= a->freigabe_bis) {
        freigabe_verfallen(k, a);
        nk_journal(k, "platine", "Die Platine hat die Freigabe nicht bestätigt: Heizungen neu zuordnen");
    }
    if (a->freigabe_offen && s && s->zustand == RR_Z_STANDBY && !k->rg->ohne_senden && a->uhr >= a->freigabe_ab) {
        a->freigabe_ab = a->uhr + 2000;
        job_merken(a, n_regel_einst_schreiben(k->rg, RR_E_KENNLINIE_BELEGT, 1, 0), J_INTERN, NPL_AUSGAENGE, true);
    }
}

// ------------------------------------------------------------------ Leben, Sichern
void npl_neu(n_kern_t *k)
{
    npl_t *a = (npl_t *)calloc(1, sizeof(npl_t));
    k->npl = a;
    if (!a) return;
    a->gesichert = a->stunde_ab = a->still_ab = a->lader_ab = a->richtung_ab = a->display_ab = a->rocket_uhr = a->fremd_ab = -1;
    a->seite = -1;
    for (int i = 0; i < NPL_AUSGAENGE; i++) a->an_bis[i] = -1;
}

void npl_frei(n_kern_t *k)
{
    free(k->npl);
    k->npl = NULL;
}

bool npl_ungesichert(const n_kern_t *k) { return k->npl && k->npl->dirty; }

bool npl_speichern_noetig(n_kern_t *k)
{
    npl_t *a = k->npl;
    if (!a || !a->dirty) return false;
    if (a->stunde_ab < 0 || a->uhr - a->stunde_ab >= 3600000) {
        a->stunde_ab = a->uhr;
        a->eilig_n = 0;
    }
    const bool eilig = a->eilig && a->eilig_n < NPL_EILIG_JE_STUNDE;
    if (a->gesichert >= 0 && a->uhr - a->gesichert < (eilig ? NPL_EILIG_MS : NPL_RUHIG_MS)) return false;
    if (a->eilig) a->eilig_n++;
    return true;
}

void npl_json_speichern(n_kern_t *k, n_json_t *j)
{
    npl_t *a = k->npl;
    if (!a || !a->belegt) return;
    a->dirty = a->eilig = false;
    a->gesichert = a->uhr;
    nj_key(j, "platine");
    nj_obj(j);
    nj_key(j, "zaehler");              // [Nummer, Zeit, Anzahl, …]
    nj_arr(j);
    for (int i = 1; i < NPL_FEHLER; i++) {
        if (!a->f[i].anzahl) continue;
        nj_int(j, nummer(i));
        nj_int(j, a->f[i].zeit);
        nj_int(j, a->f[i].anzahl);
    }
    nj_arr_ende(j);
    nj_key(j, "verlauf");              // [Zeit, Nummer, Art, …], ältester zuerst
    nj_arr(j);
    for (int i = 0; i < a->v_n; i++) {
        nj_int(j, a->v[i].zeit);
        nj_int(j, nummer(a->v[i].nr));
        nj_int(j, a->v[i].art);
    }
    nj_arr_ende(j);
    nj_ki(j, "aktiv", a->f_aktiv);
    nj_ki(j, "verriegelt", a->f_verriegelt);
    nj_ki(j, "esp", a->esp);
    nj_ki(j, "f20_ursache", a->f20_ursache);
    nj_ki(j, "f20_grund", a->f20_grund);
    nj_kb(j, "eigen_gesehen", a->eigen_gesehen);
    nj_kb(j, "freigabe", a->freigabe);
    nj_key(j, "schritte");
    nj_arr(j);
    for (int s = 0; s < SCHRITTE; s++) nj_int(j, a->stand[s]);
    nj_arr_ende(j);
    nj_ki(j, "geprueft", a->geprueft);
    nj_ki(j, "z_ergebnis", a->z_ergebnis);
    nj_key(j, "z_k");
    nj_arr(j);
    for (int i = 0; i < 4; i++) nj_int(j, a->z_k[i / 2][i % 2]);
    nj_arr_ende(j);
    nj_obj_ende(j);
}

static bool zahl(const cJSON *x, int64_t lo, int64_t hi, int64_t *aus)
{
    if (!cJSON_IsNumber(x) || x->valuedouble != (double)(int64_t)x->valuedouble || x->valuedouble < (double)lo || x->valuedouble > (double)hi) return false;
    *aus = (int64_t)x->valuedouble;
    return true;
}
static int64_t zahl_oder(const cJSON *o, const char *name, int64_t lo, int64_t hi, int64_t sonst)
{
    int64_t v;
    return zahl(cJSON_GetObjectItemCaseSensitive(o, name), lo, hi, &v) ? v : sonst;
}

void npl_laden(n_kern_t *k, const cJSON *dat)
{
    npl_t *a = k->npl;
    const cJSON *x = dat ? cJSON_GetObjectItemCaseSensitive(dat, "platine") : NULL;
    if (!a || !cJSON_IsObject(x)) return;
    a->belegt = true;
    const cJSON *l = cJSON_GetObjectItemCaseSensitive(x, "zaehler");
    for (const cJSON *c = cJSON_IsArray(l) ? l->child : NULL; c && c->next && c->next->next; c = c->next->next->next) {
        int64_t nr, zeit, n;
        if (!zahl(c, 1, 255, &nr) || !platz((int)nr) || !zahl(c->next, 0, UINT32_MAX, &zeit) || !zahl(c->next->next, 1, UINT32_MAX, &n)) continue;
        a->f[platz((int)nr)] = (npl_zaehler_t){(uint32_t)zeit, (uint32_t)n, -1};
    }
    l = cJSON_GetObjectItemCaseSensitive(x, "verlauf");
    for (const cJSON *c = cJSON_IsArray(l) ? l->child : NULL; c && c->next && c->next->next && a->v_n < NPL_VERLAUF; c = c->next->next->next) {
        int64_t nr, zeit, art;
        if (!zahl(c, 0, UINT32_MAX, &zeit) || !zahl(c->next, 1, 255, &nr) || !platz((int)nr) || !zahl(c->next->next, 0, VERLAUF_QUITTIERT, &art)) continue;
        a->v[a->v_n++] = (npl_verlauf_t){(uint32_t)zeit, -1, (uint8_t)platz((int)nr), (uint8_t)art};
    }
    a->f_aktiv = (uint32_t)zahl_oder(x, "aktiv", 0, UINT32_MAX, 0);
    a->f_verriegelt = (uint32_t)zahl_oder(x, "verriegelt", 0, UINT32_MAX, 0);
    a->esp = (uint8_t)zahl_oder(x, "esp", 0, 127, 0);
    a->f20_ursache = (uint8_t)zahl_oder(x, "f20_ursache", 0, 255, 0);
    a->f20_grund = (uint8_t)zahl_oder(x, "f20_grund", 0, 255, 0);
    a->eigen_gesehen = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(x, "eigen_gesehen"));
    a->freigabe = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(x, "freigabe"));
    l = cJSON_GetObjectItemCaseSensitive(x, "schritte");
    int64_t v;
    for (int s = 0; s < SCHRITTE; s++)
        if (zahl(cJSON_GetArrayItem(l, s), 0, STAND_N - 1, &v)) a->stand[s] = (uint8_t)v;
    a->geprueft = (uint8_t)zahl_oder(x, "geprueft", 0, 255, 0);
    a->z_ergebnis = (uint8_t)zahl_oder(x, "z_ergebnis", 0, Z_N - 1, Z_KEINS);
    l = cJSON_GetObjectItemCaseSensitive(x, "z_k");
    for (int i = 0; i < 4; i++)
        if (zahl(cJSON_GetArrayItem(l, i), INT16_MIN, INT16_MAX, &v)) a->z_k[i / 2][i % 2] = (int16_t)v;
    // Probe bestanden, aber die Freigabe kam vor dem Neustart nicht mehr auf die Platine: Sie wird nicht nachgeholt, sondern die Probe
    // wiederholt. Sonst wäre nicht zu unterscheiden, ob die Platine sie inzwischen verloren hat
    if (!a->freigabe && a->stand[S_ZUORDNUNG] == STAND_FERTIG) {
        a->stand[S_ZUORDNUNG] = STAND_OFFEN;
        a->z_ergebnis = Z_KEINS;
        a->dirty = true;
    }
}

// ------------------------------------------------------------------ GET platine/diagnose
static void jn_zahl(n_json_t *j, const char *name, bool da, int64_t v)
{
    if (da) nj_ki(j, name, v);
    else nj_kn(j, name);
}
static void jn_bool(n_json_t *j, const char *name, bool da, bool v)
{
    if (da) nj_kb(j, name, v);
    else nj_kn(j, name);
}

static const char *grund_text(int ursache, int grund, char *t, size_t max)
{
    if (ursache == 3 && !n_fehler_hilfe_grund(grund)) {   // neuere Software auf der Platine: nicht verschweigen und nicht falsch deuten
        snprintf(t, max, "Unbekannter Grund %d", grund);
        return t;
    }
    const n_fehler_hilfe_t *h = n_fehler_hilfe_neustart(ursache, grund);
    return h ? h->name : NULL;
}

static int get_diagnose(const n_kern_t *k, n_json_t *j)
{
    static const char *const URSACHE[] = {"Unbekannt", "Eingeschaltet", "Reset-Taste oder Programmiergerät", "Watchdog oder Störung", "Neustart auf Befehl", "Unterspannung"};
    const npl_t *a = k->npl;
    const rr_status_t *s = status(k);
    const n_regel_t *r = original(k) ? k->rg : NULL;
    const rr_hallo_antwort_t *h = s && r->hallo_da ? &r->hallo : NULL;
    const rr_diag_t *d = s ? n_regel_diag(r, NULL) : NULL;
    const rr_roh_t *roh = s && r->roh_da ? &r->roh : NULL;
    char t[48];
    nj_obj(j);
    jn_zahl(j, "laufzeit_s", s, s ? s->laufzeit_ms / 1000 : 0);
    nj_key(j, "reset");
    nj_obj(j);
    jn_zahl(j, "ursache", h, h ? h->reset_ursache : 0);
    nj_ks(j, "text", h ? URSACHE[h->reset_ursache < 6 ? h->reset_ursache : 0] : NULL);
    jn_zahl(j, "grund", d, d ? d->grund : 0);
    nj_ks(j, "grund_text", d && h ? grund_text(h->reset_ursache, d->grund, t, sizeof t) : NULL);
    jn_zahl(j, "zahl", d, d ? d->abschaltungen : 0);
    nj_obj_ende(j);
    ntk_ergebnis_t e;
    memset(&e, 0, sizeof e);
    if (s) ntk_ergebnis(&r->takt, &e);
    nj_key(j, "takt");
    nj_obj(j);
    jn_zahl(j, "abweichung_promille", e.guete != NTK_G_KEINE, e.abweichung_promille);
    jn_zahl(j, "gemessen_s", s, e.gemessen_s);
    jn_zahl(j, "korrektur", e.korrektur_bekannt, e.korrektur);
    jn_zahl(j, "vorschlag", e.vorschlag_da, e.vorschlag);
    jn_bool(j, "neustart_noetig", s, e.neustart_offen);          // Korrektur gespeichert, wirkt erst nach dem Neustart
    nj_obj_ende(j);
    nj_key(j, "esp");
    nj_obj(j);
    nj_kb(j, "verbunden", s && (s->flags & RR_FL_VERBINDUNG));   // in beiden Richtungen
    jn_zahl(j, "rahmen", r, r ? r->emp.gut : 0);
    jn_zahl(j, "fehler", d, d ? d->fehler_esp : 0);              // was die Platine vom ESP nicht verstand
    jn_zahl(j, "crc", r, r ? r->emp.crc_fehler : 0);             // was der ESP von der Platine nicht verstand
    nj_obj_ende(j);
    const bool display = s && (s->flags & RR_FL_ANZEIGE);
    nj_key(j, "display");
    nj_obj(j);
    jn_bool(j, "verbunden", s, display);
    nj_kn(j, "rahmen");                                          // RR_DIAG zählt sie nicht
    jn_zahl(j, "fehler", d, d ? d->fehler_anzeige : 0);
    jn_zahl(j, "seite", display && a->seite >= 0, a->seite);
    nj_obj_ende(j);
    nj_key(j, "fuehler");
    nj_arr(j);
    for (int i = 0; i < 2; i++) {
        const double g = s ? grad(i ? s->t_dampf : s->t_kaffee) : NAN;
        const uint32_t ohm = roh ? roh->r_ntc[i] : 1;
        nj_obj(j);
        nj_ks(j, "name", i ? "dampf" : "kaffee");
        jn_zahl(j, "roh", roh && ohm != UINT32_MAX, ohm);        // Ohm
        nj_key(j, "grad");
        if (isnan(g)) nj_null(j);
        else nj_rund(j, g, 1);
        nj_ks(j, "text", !s ? NULL : roh && ohm == UINT32_MAX ? "offen, Stecker oder Kabel" : roh && ohm == 0 ? "Kurzschluss" : isnan(g) ? "kein Wert" : "in Ordnung");
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    static const char *const SONDE[] = {"trocken", "nass", "kein Wert", "aus"};
    static const char *const TANK[] = {"leer", "voll", "kein Wert", "Festwasser"};
    nj_key(j, "sonde");
    nj_obj(j);
    nj_ks(j, "zustand", s ? SONDE[s->sonde_kessel & 3] : NULL);
    nj_key(j, "roh");                                            // Hub in 0,01 %: Kessel, Tank
    nj_arr(j);
    for (int i = 0; i < 2; i++) {
        if (!roh || roh->sonde_hub[i] == RR_U16_UNGUELTIG) nj_null(j);
        else nj_int(j, roh->sonde_hub[i]);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
    jn_bool(j, "hebel", s, s && (s->eingaenge >> RR_I_HEBEL & 1u));
    nj_ks(j, "tank", s ? TANK[s->sonde_tank & 3] : NULL);
    nj_ks(j, "leck", s ? SONDE[s->leck & 3] : NULL);             // dieselbe Sonde bei Festwasser, ab 1.21
    nj_key(j, "ausgaenge");
    nj_obj(j);
    for (int i = 0; i < NPL_AUSGAENGE; i++) jn_bool(j, AUSGANG[i].name, s, s && (s->ausgaenge >> AUSGANG[i].nr & 1u));
    nj_obj_ende(j);
    nj_key(j, "speicher");
    nj_obj(j);
    jn_zahl(j, "stapel_frei", d, d ? d->stapel_frei : 0);
    jn_zahl(j, "takt_max_us", d, d ? d->takt_max_us : 0);
    nj_obj_ende(j);
    nj_obj_ende(j);
    return 200;
}

// ------------------------------------------------------------------ GET platine/fehler
static void texte_json(n_json_t *j, const char *name, const char *const *l)
{
    nj_key(j, name);
    nj_arr(j);
    for (; *l; l++) nj_str(j, *l);
    nj_arr_ende(j);
}

static void zeit_json(n_json_t *j, const char *name, uint32_t zeit) { jn_zahl(j, name, zeit != 0, zeit); }

static int get_fehler(const n_kern_t *k, n_json_t *j)
{
    static const char *const GRUND_FREMD_URSACHE[] = {"Die Software der Platine ist neuer als die des ESP.", NULL};
    static const char *const GRUND_FREMD_PRUEFEN[] = {"Die Software des ESP aktualisieren, dann steht hier der Grund im Klartext.", NULL};
    const npl_t *a = k->npl;
    size_t n;
    const n_fehler_hilfe_t *alle = n_fehler_hilfe_alle(&n);
    nj_obj(j);
    nj_key(j, "fehler");
    nj_arr(j);
    for (size_t x = 0; x < n; x++) {
        const n_fehler_hilfe_t *h = &alle[x], *g = h;
        const int i = h->gruppe == NFH_GRUND ? 0 : platz(h->nr);
        if (!i) continue;
        const bool aktiv = i < NPL_ESP ? a->f_aktiv >> i & 1u : esp_steht(a, h->nr);
        const bool verriegelt = i < NPL_ESP && (a->f_verriegelt >> i & 1u);
        if (!h->moeglich && !aktiv && !verriegelt && !a->f[i].anzahl) continue;   // gibt es hier nicht. Käme er doch, steht er da
        // F20 sagt nur „neu gestartet“. Weshalb, steht beim Grund
        bool fremd = false;
        if (h->nr == RR_F_NEUSTART && a->f20_ursache) {
            fremd = a->f20_ursache == 3 && !n_fehler_hilfe_grund(a->f20_grund);
            const n_fehler_hilfe_t *grund = n_fehler_hilfe_neustart(a->f20_ursache, a->f20_grund);
            if (grund && !fremd) g = grund;
        }
        nj_obj(j);
        nj_ki(j, "nr", h->nr);
        nj_ks(j, "name", h->name);
        if (fremd) {
            char t[120];
            snprintf(t, sizeof t, "Die Steuerung hat aus Sicherheit neu gestartet, den Grund %d kennt der ESP nicht.", a->f20_grund);
            nj_ks(j, "bedeutung", t);
        } else {
            nj_ks(j, "bedeutung", g->bedeutung);
        }
        nj_ks(j, "folge", h->folge);
        texte_json(j, "ursachen", fremd ? GRUND_FREMD_URSACHE : g->ursachen);
        texte_json(j, "pruefen", fremd ? GRUND_FREMD_PRUEFEN : g->pruefen);
        nj_ks(j, "zustand", aktiv ? "aktiv" : verriegelt ? "verriegelt" : "frei");
        zeit_json(j, "zuletzt", a->f[i].zeit);
        nj_ki(j, "anzahl", a->f[i].anzahl);
        nj_kb(j, "quittierbar", h->quittierbar);
        texte_json(j, "werte", g->werte);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_key(j, "verlauf");              // neuester zuerst
    nj_arr(j);
    for (int i = a->v_n - 1; i >= 0; i--) {
        nj_obj(j);
        zeit_json(j, "zeit", a->v[i].zeit);
        nj_ki(j, "nr", nummer(a->v[i].nr));
        nj_ks(j, "art", VERLAUF_ART[a->v[i].art]);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
    return 200;
}

// ------------------------------------------------------------------ Aufträge: annehmen, ablehnen, beantworten
static int angenommen(n_kern_t *k, n_json_t *aus, uint32_t id)
{
    if (!id) return fehler(aus, 503, "Gerade sind zu viele Aufträge unterwegs, gleich noch einmal", "voll");
    k->regel_job = id;
    nj_leeren(aus);
    nj_obj(aus);
    nj_ki(aus, "job", id);
    nj_obj_ende(aus);
    return 202;
}

// Kann gerade etwas zur Platine? 0 = ja
static int leitung_zu(const n_kern_t *k, n_json_t *aus)
{
    if (im_update(k)) return fehler(aus, 409, "Gerade läuft ein Update der Platine", "update");
    if (n_flash_cnp_am_zug(k)) return fehler(aus, 409, "Gerade läuft das Aufspielen über CNP. Bitte warten", "update");
    if (im_lader(k)) return fehler(aus, 409, "Die Platine wartet auf ihre Software", "lader");
    if (original(k) && k->rg->ohne_senden) return fehler(aus, 409, NA_SENDEN_GRUND, "sendefreigabe");
    if (!status(k)) return fehler(aus, 503, "Keine Verbindung zur Platine", "nicht_verbunden");
    return 0;
}

static void ein_fehler_text(const rr_status_t *s, char *t, size_t max)   // „F01 Temperaturfühler Kaffee defekt“
{
    snprintf(t, max, "Erst den Fehler beheben und quittieren");
    // F10/F11: Die Platine nimmt das Quittieren erst nach Netz-Aus/Ein an (or_waechter.c, or_klebt)
    for (int i = RR_F_SSR_KLEBT_KAFFEE; s && i <= RR_F_SSR_KLEBT_DAMPF; i++)
        if (gesperrt(s) >> i & 1u) {
            snprintf(t, max, "F%02d: Netzstecker ziehen. Quittieren geht erst danach, die Heizung schaltet nicht ab", i);
            return;
        }
    for (int i = 1; s && i < NPL_ESP; i++)
        if (gesperrt(s) >> i & 1u) {
            const n_fehler_hilfe_t *h = n_fehler_hilfe(i);
            // F06/F07: Der Kessel kann heiß sein. Quittieren geht erst nach 30 min am Strom (or_waechter.c, heiss_s)
            const bool warten = (i == RR_F_KEIN_ANSTIEG_KAFFEE || i == RR_F_KEIN_ANSTIEG_DAMPF) && s->fehler_aktiv >> i & 1u;
            snprintf(t, max, warten ? "F%02d %s: Maschine 30 Minuten am Strom abkühlen lassen, dann quittieren" : "Erst F%02d beheben und quittieren: %s", i, h ? h->name : rr_fehler_text((uint8_t)i));
            return;
        }
}

// RR_URSACHE_BESTEHT bei einem Ausgang: Was im Weg steht, zeigt der STATUS
static const char *ursache_text(const rr_status_t *s, int i)
{
    if (s && i != A_PUMPE && s->eingaenge >> RR_I_HEBEL & 1u) return "Der Hebel steht oben. Erst nach unten legen";
    if (s && AUSGANG[i].heizung) {
        const int16_t t = i ? s->t_dampf : s->t_kaffee;
        if (t == RR_T_UNGUELTIG) return "Der Fühler dieses Kessels liefert keinen Wert";
        if (grad(t) >= PROBE_MAX_C) return "Der Kessel ist über 90 °C. Erst abkühlen lassen";
        if (s->sonde_kessel != RR_S_NASS) return "Die Sonde im Dampfkessel ist nicht nass. Erst den Kessel füllen";
    }
    if (s && i == A_VENTIL_KESSEL && s->sonde_kessel == RR_S_NASS) return "Der Kessel ist voll. Das Ventil lässt sich jetzt nicht prüfen";
    if (s && s->sonde_tank == RR_S_TROCKEN) return "Der Tank ist leer";
    return "Fühler, Sonde, Tank oder Hebel lassen es gerade nicht zu";
}

// Ablehnung der Platine in Worten. i = Platz in AUSGANG, -1 = kein Ausgang
static int abgelehnt(const n_kern_t *k, n_json_t *aus, int e, int i)
{
    const rr_status_t *s = status(k);
    char t[160];
    switch (e) {
    case NRG_E_ZEIT: return fehler(aus, 503, "Die Platine hat nicht geantwortet", "keine_antwort");
    case NRG_E_LADER: return fehler(aus, 503, "Die Platine wartet auf ihre Software", "lader");
    case RR_FEHLER_AKTIV:
        ein_fehler_text(s, t, sizeof t);
        return fehler(aus, 409, t, "fehler_aktiv");
    case RR_FALSCHER_ZUSTAND:
        if (i < 0 && s && gesperrt(s)) {            // ohne Quittieren gibt es keinen Standby
            ein_fehler_text(s, t, sizeof t);
            return fehler(aus, 409, t, "fehler_aktiv");
        }
        return fehler(aus, 409, i >= 0 ? "Erst den Service einschalten" : "Geht nur im Standby", i >= 0 ? "kein_service" : "falscher_zustand");
    case RR_URSACHE_BESTEHT:
        if (i >= 0) return fehler(aus, 409, ursache_text(s, i), "ursache_besteht");
        break;
    case RR_GRENZE:
        if (i >= 0) return fehler(aus, 409, AUSGANG[i].heizung ? "Die Heizung lief schon 10 s. Eine Minute warten" : "Die Pumpe braucht eine Pause", "pause");
        break;
    case RR_ABGELEHNT:
        if (i >= 0) return fehler(aus, 409, i >= A_VENTIL_KESSEL ? "Ein anderer Ausgang läuft, oder das Ventil passt nicht zur eingestellten Wasserquelle"
                                                                 : "Ein anderer Ausgang läuft noch", "abgelehnt");
        break;
    case RR_UNBEKANNT: return fehler(aus, 409, "Die Software der Platine kennt das nicht, erst aktualisieren", "unbekannt");
    case RR_FLASH: return fehler(aus, 500, "Die Platine konnte es nicht speichern", "speicher");
    default: break;
    }
    return fehler(aus, 409, n_regel_ergebnis_text(e), "abgelehnt");
}

static int schritt_antwort(const npl_t *a, n_json_t *aus)
{
    const int s = schritt_dran(a);
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "schritt", s < SCHRITTE ? SCHRITT_ID[s] : NULL);
    nj_obj_ende(aus);
    return 200;
}

static int ausgang_antwort(n_json_t *aus, int i, bool an)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "ausgang", AUSGANG[i].name);
    nj_kb(aus, "an", an);
    nj_ki(aus, "rest_ms", an ? rest_ms(i) : 0);
    nj_obj_ende(aus);
    return 200;
}

static int service_antwort(n_json_t *aus, bool an)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_kb(aus, "an", an);
    nj_obj_ende(aus);
    return 200;
}

// aktiv = was laut Platine noch ansteht, esp = Bit n: Fehler 101 + n
static int quittiert_antwort(n_json_t *aus, bool quittiert, uint32_t aktiv, uint32_t esp)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_kb(aus, "quittiert", quittiert);
    nj_key(aus, "noch_aktiv");
    nj_arr(aus);
    for (int i = 1; i < NPL_ESP; i++)
        if (aktiv >> i & 1u) nj_int(aus, i);
    for (int nr = 101; nr < NFH_E_ENDE; nr++)
        if (esp >> (nr - 101) & 1u) nj_int(aus, nr);
    nj_arr_ende(aus);
    nj_obj_ende(aus);
    return 200;
}

int npl_job_antwort(n_kern_t *k, uint32_t id, n_json_t *aus)
{
    npl_t *a = k->npl;
    if (!a || !id) return -1;
    const npl_job_t *j = NULL;
    for (int x = 0; x < NPL_JOBS; x++)
        if (a->job[x].id == id) j = &a->job[x];
    const nrg_job_t *r = j && k->rg ? n_regel_job(k->rg, id) : NULL;
    if (!r || j->art == J_INTERN) return -1;
    if (r->stand != NRG_J_FERTIG) return 0;
    jobs_verbuchen(k, a);
    const int e = r->ergebnis;
    switch (j->art) {
    case J_QUITTIEREN:
        if (e != RR_OK && e != RR_URSACHE_BESTEHT) return abgelehnt(k, aus, e, -1);
        if (j->nr) return quittiert_antwort(aus, e == RR_OK, e == RR_OK ? 0 : 1u << j->nr, 0);
        return quittiert_antwort(aus, e == RR_OK, a->f_aktiv, a->esp);
    case J_SERVICE:
        // FALSCHER_ZUSTAND auf ein AUS: Die Platine ist nicht im Service, dort gehört uns kein Ausgang
        // Bei verriegeltem Fehler antwortet die Platine FEHLER_AKTIV: Dann läuft auch im Service nichts (or_service.c)
        if (e == RR_OK || (!j->an && (e == RR_FALSCHER_ZUSTAND || e == RR_FEHLER_AKTIV))) return service_antwort(aus, j->an);
        return abgelehnt(k, aus, e, -1);
    case J_AUSGANG:
        if (e == RR_OK || (!j->an && e == RR_FALSCHER_ZUSTAND)) return ausgang_antwort(aus, j->nr, j->an);
        return abgelehnt(k, aus, e, j->nr);
    case J_TAKT:
        if (e != RR_OK) return abgelehnt(k, aus, e, -1);
        nj_leeren(aus);
        nj_obj(aus);
        nj_ki(aus, "korrektur", r->wert);
        nj_kb(aus, "neustart_noetig", true);
        nj_obj_ende(aus);
        return 200;
    default:                           // J_NEU
        return e == RR_OK ? schritt_antwort(a, aus) : abgelehnt(k, aus, e, -1);
    }
}

// ------------------------------------------------------------------ POST
static const cJSON *feld(const cJSON *b, const char *name) { return cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, name) : NULL; }
static bool ist_text(const cJSON *x, const char *t) { return cJSON_IsString(x) && strcmp(x->valuestring, t) == 0; }

static int post_quittieren(n_kern_t *k, npl_t *a, const cJSON *b, n_json_t *aus)
{
    int64_t nr;
    if (!zahl(feld(b, "nr"), 0, 255, &nr) || (nr && !platz((int)nr))) return fehler(aus, 400, "nr: Nummer des Fehlers, 0 = alle", "nr");
    if (nr >= 101) {                   // verschwindet von selbst, sobald die Ursache weg ist
        const bool steht = esp_steht(a, (int)nr);
        return quittiert_antwort(aus, !steht, 0, steht ? 1u << (nr - 101) : 0);
    }
    const int zu = leitung_zu(k, aus);
    if (zu) return zu;
    return angenommen(k, aus, befehl(k, RR_B_QUITTIEREN, (int32_t)nr, J_QUITTIEREN, (int)nr, false));
}

// Gemeinsame Hürden für alles, was einen Ausgang einschalten kann. 0 = frei
static int einschalten_gesperrt(n_kern_t *k, const npl_t *a, const char *quelle, n_json_t *aus)
{
    char t[160];
    if (!na_fern_ein_erlaubt(k, quelle, t, sizeof t)) return fehler(aus, 403, t, "fern_ein");
    if (probe_laeuft(a)) return fehler(aus, 409, "Die Probe der Heizungen läuft", "probe");
    const int zu = leitung_zu(k, aus);
    if (zu) return zu;
    // Fehler und Zustand prüft die Platine selbst (abgelehnt): Der STATUS hier kann alt sein
    return 0;
}

static int post_service(n_kern_t *k, npl_t *a, const cJSON *b, const char *quelle, n_json_t *aus)
{
    const cJSON *an = feld(b, "an");
    if (!cJSON_IsBool(an)) return fehler(aus, 400, "an: true oder false", "an");
    if (cJSON_IsTrue(an)) {
        const int zu = einschalten_gesperrt(k, a, quelle, aus);
        if (zu) return zu;
        a->service_aus_offen = false;
        if (service_an(k, a)) return service_antwort(aus, true);        // noch einmal SERVICE lehnt die Platine ab
        return angenommen(k, aus, befehl(k, RR_B_SERVICE, 1, J_SERVICE, 0, true));
    }
    if (probe_laeuft(a)) probe_ende(k, a, Z_ABGEBROCHEN);
    // AUS geht immer raus: Der STATUS kann alt sein
    a->service_aus_offen = true;       // bis die Platine es bestätigt
    const int zu = leitung_zu(k, aus);
    if (zu) return zu;
    a->aus_ab = a->uhr + 400;
    return angenommen(k, aus, befehl(k, RR_B_SERVICE, 0, J_SERVICE, 0, false));
}

static int post_ausgang(n_kern_t *k, npl_t *a, const cJSON *b, const char *quelle, n_json_t *aus)
{
    const cJSON *an = feld(b, "an"), *name = feld(b, "ausgang");
    int i = 0;
    while (i < NPL_AUSGAENGE && !ist_text(name, AUSGANG[i].name)) i++;
    if (i == NPL_AUSGAENGE) return fehler(aus, 400, "ausgang: ssr_kaffee, ssr_dampf, pumpe, ventil_kessel oder ventil_netz", "ausgang");
    if (!cJSON_IsBool(an)) return fehler(aus, 400, "an: true oder false", "an");
    if (cJSON_IsTrue(an)) {
        const int zu = einschalten_gesperrt(k, a, quelle, aus);
        if (zu) return zu;
        // Ohne Service lehnt die Platine selbst ab (abgelehnt), der STATUS hier kann alt sein
        if (AUSGANG[i].heizung && a->an_bis[i] >= 0) return fehler(aus, 409, "Die Heizung läuft noch, erst loslassen", "laeuft");
        a->aus_offen &= (uint8_t)~(1u << i);
        return angenommen(k, aus, ausgang_senden(k, i, true, J_AUSGANG));
    }
    if (probe_laeuft(a) && AUSGANG[i].heizung) probe_ende(k, a, Z_ABGEBROCHEN);
    a->aus_offen |= (uint8_t)(1u << i);
    const int zu = leitung_zu(k, aus);
    if (zu) return zu;
    a->aus_ab = a->uhr + 400;
    return angenommen(k, aus, ausgang_senden(k, i, false, J_AUSGANG));
}

static int post_takt(n_kern_t *k, npl_t *a, const cJSON *b, n_json_t *aus)
{
    if (!cJSON_IsTrue(feld(b, "uebernehmen"))) return fehler(aus, 400, "uebernehmen: true", "uebernehmen");
    const int zu = leitung_zu(k, aus);
    if (zu) return zu;
    ntk_ergebnis_t e;
    ntk_ergebnis(&k->rg->takt, &e);
    if (e.neustart_offen) return fehler(aus, 409, "Die Korrektur ist gespeichert und wirkt nach einem Neustart der Platine", "neustart");
    if (!e.vorschlag_da) {
        char t[96];
        const int rest = NTK_VERLAESSLICH_S - e.gemessen_s;
        if (rest > 0) snprintf(t, sizeof t, "Noch nicht genau genug gemessen, noch %d s", rest);
        else snprintf(t, sizeof t, "Noch nicht genau genug gemessen, die Werte schwanken");
        return fehler(aus, 409, t, "messung");
    }
    if (!e.noetig || e.vorschlag == e.korrektur) return fehler(aus, 409, "Der Takt stimmt, es gibt nichts zu korrigieren", "nicht_noetig");
    if (status(k)->zustand != RR_Z_STANDBY) return fehler(aus, 409, "Erst die Maschine in den Standby schalten", "nicht_standby");
    return angenommen(k, aus, job_merken(a, n_regel_takt_uebernehmen(k->rg, 0), J_TAKT, 0, false));
}

// ------------------------------------------------------------------ Einrichtung
static const char *probe_text(const npl_t *a, char *t, size_t max)
{
    static const char *const NAME[2] = {"Kaffee", "Dampf"};
    const npl_probe_t *p = &a->p;
    const int rest = (int)((PROBE_HEIZ_MS - (a->uhr - p->ab) + 999) / 1000);
    if (p->phase == P_GRUND) snprintf(t, max, "Heizung %s: misst die Ruhewerte", NAME[p->h]);
    else if (p->phase == P_NACH) snprintf(t, max, "Heizung %s: wartet, bis die Wärme am Fühler ankommt", NAME[p->h]);
    else snprintf(t, max, "Heizung %s: heizt noch %d s", NAME[p->h], p->phase == P_SERVICE ? PROBE_HEIZ_MS / 1000 : rest < 0 ? 0 : rest);
    return t;
}

static int get_einrichtung(const n_kern_t *k, n_json_t *j)
{
    const npl_t *a = k->npl;
    const rr_status_t *st = status(k);
    const int dran = schritt_dran(a);
    char t[240];
    nj_obj(j);
    nj_kb(j, "fertig", dran == SCHRITTE);
    nj_ks(j, "schritt", dran < SCHRITTE ? SCHRITT_ID[dran] : NULL);
    nj_key(j, "schritte");
    nj_arr(j);
    for (int s = 0; s < SCHRITTE; s++) {
        const char *stand = "offen", *text = NULL;
        const bool probe = s == S_ZUORDNUNG && probe_laeuft(a);
        if (probe) {
            stand = "laeuft";
            text = probe_text(a, t, sizeof t);
        } else if (a->stand[s] == STAND_FERTIG) {
            // Was sich gerade nicht bestätigen lässt (keine Verbindung, Hebel oben), ändert nichts am bestandenen Schritt
            stand = "fertig";
            text = schritt_pruefen(k, a, s, t, sizeof t) ? t : "Bestätigt";
        } else if (a->stand[s] == STAND_UEBERSPRUNGEN) {
            text = "Übersprungen";
        } else if (s == dran || a->stand[s] == STAND_FEHLER) {
            schritt_pruefen(k, a, s, t, sizeof t);
            text = t[0] ? t : NULL;
            if (a->stand[s] == STAND_FEHLER) stand = "fehler";
            else if (st && s == S_TAKT && !strncmp(t, "Misst", 5)) stand = "laeuft";
            else if (st && s == S_HEIZEN && (st->zustand == RR_Z_AUFHEIZEN || st->zustand == RR_Z_FUELLEN)) stand = "laeuft";
        }
        nj_obj(j);
        nj_ks(j, "id", SCHRITT_ID[s]);
        nj_ks(j, "titel", SCHRITT_TITEL[s]);
        nj_ks(j, "stand", stand);
        nj_ks(j, "text", text);
        if (s == S_AUSGAENGE) {                      // danach hakt die Seite ab, auch nach dem Neuladen
            nj_key(j, "geprueft");
            nj_obj(j);
            for (int i = 0; i < NPL_AUSGAENGE; i++)
                if (GEPRUEFT_ALLE >> i & 1u)
                    nj_ks(j, AUSGANG[i].name, aus_behaelter(k) && AUSGANG[i].nr == RR_A_FESTWASSER ? NULL
                                              : !(a->geprueft >> i & 1u) ? "offen"
                                              : i == A_VENTIL_KESSEL && (a->geprueft & GEPRUEFT_VOLL) ? "voll" : "geprueft");
            nj_obj_ende(j);
        }
        const bool gemessen = a->z_ergebnis >= Z_RICHTIG && a->z_ergebnis <= Z_UNKLAR;
        if (s == S_ZUORDNUNG && (probe || (gemessen && (a->stand[s] == STAND_FERTIG || a->stand[s] == STAND_FEHLER)))) {
            const int h = probe ? a->p.h : 1;
            nj_key(j, "werte");
            nj_obj(j);
            nj_ks(j, "heizung", h ? "dampf" : "kaffee");
            for (int f = 0; f < 2; f++) {
                nj_key(j, f ? "dampf_k" : "kaffee_k");
                nj_rund(j, probe ? a->p.k[h][f] : a->z_k[h][f] / 10.0, 1);
            }
            if (!probe) {                           // fertig: beide Messungen, sonst fehlte nach dem Neuladen die Kaffeeheizung
                nj_key(j, "beide");
                nj_obj(j);
                for (int hz = 0; hz < 2; hz++) {
                    nj_key(j, hz ? "dampf" : "kaffee");
                    nj_obj(j);
                    for (int f = 0; f < 2; f++) {
                        nj_key(j, f ? "dampf_k" : "kaffee_k");
                        nj_rund(j, a->z_k[hz][f] / 10.0, 1);
                    }
                    nj_obj_ende(j);
                }
                nj_obj_ende(j);
            }
            nj_obj_ende(j);
        }
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
    return 200;
}

static int probe_starten(n_kern_t *k, npl_t *a, const char *quelle, n_json_t *aus)
{
    char t[96];
    for (int s = S_FUEHLER; s < S_ZUORDNUNG; s++)
        if (a->stand[s] != STAND_FERTIG) {
            snprintf(t, sizeof t, "Erst „%s“ abschließen", SCHRITT_TITEL[s]);
            return fehler(aus, 409, t, "reihenfolge");
        }
    if (a->stand[S_ZUORDNUNG] == STAND_FERTIG) return fehler(aus, 409, "Schon bestanden. Zum Wiederholen erst zurücksetzen", "fertig");
    const int zu = einschalten_gesperrt(k, a, quelle, aus);
    if (zu) return zu;
    const rr_status_t *s = status(k);
    if (gesperrt(s)) {
        ein_fehler_text(s, t, sizeof t);
        return fehler(aus, 409, t, "fehler_aktiv");
    }
    if (s->zustand != RR_Z_STANDBY && s->zustand != RR_Z_SERVICE) return fehler(aus, 409, "Erst die Maschine in den Standby schalten", "nicht_standby");
    // Nur was wir selbst eingeschaltet haben UND die Platine noch zeigt: der STATUS kann das eben Abgeschaltete noch melden
    for (int i = 0; i < NPL_AUSGAENGE; i++)
        if (a->an_bis[i] >= 0 && (s->ausgaenge >> AUSGANG[i].nr & 1u)) return fehler(aus, 409, "Erst alle Ausgänge ausschalten", "ausgang_an");
    a->z_ergebnis = s->sonde_kessel != RR_S_NASS                                                             ? Z_SONDE
                    : grad(s->t_kaffee) >= PROBE_MAX_C || grad(s->t_dampf) >= PROBE_MAX_C                    ? Z_HEISS
                    : s->t_kaffee == RR_T_UNGUELTIG || s->t_dampf == RR_T_UNGUELTIG                          ? Z_FEHLER
                                                                                                             : Z_KEINS;
    if (a->z_ergebnis) {
        const uint8_t e = a->z_ergebnis;
        schritt_setzen(k, a, S_ZUORDNUNG, STAND_FEHLER);
        return fehler(aus, 409, zuordnung_text(a, t, sizeof t), e == Z_SONDE ? "sonde" : e == Z_HEISS ? "heiss" : "fuehler");
    }
    memset(&a->p, 0, sizeof a->p);
    a->p.unruhe_ab = a->uhr;
    a->p.heiz_ab = -1;
    probe_ruhe(a);
    schritt_setzen(k, a, S_ZUORDNUNG, STAND_OFFEN);
    return schritt_antwort(a, aus);
}

static int post_einrichtung(n_kern_t *k, npl_t *a, const cJSON *b, const char *quelle, n_json_t *aus)
{
    const cJSON *e = feld(b, "ergebnis");
    char t[240];
    int s = 0;
    while (s < SCHRITTE && !ist_text(feld(b, "schritt"), SCHRITT_ID[s])) s++;
    if (s == SCHRITTE) return fehler(aus, 400, "schritt unbekannt", "schritt");
    if (ist_text(e, "starten")) {
        if (s != S_ZUORDNUNG) return fehler(aus, 400, "starten gibt es nur bei „Heizungen zuordnen“", "ergebnis");
        return probe_starten(k, a, quelle, aus);
    }
    if (ist_text(e, "ueberspringen")) {
        if (pflicht(s)) return fehler(aus, 409, "Dieser Schritt lässt sich nicht überspringen", "pflicht");
        if (a->stand[s] != STAND_FERTIG) schritt_setzen(k, a, s, STAND_UEBERSPRUNGEN);
        return schritt_antwort(a, aus);
    }
    if (ist_text(e, "neu")) {
        if (!pflicht(s)) {
            schritt_setzen(k, a, s, STAND_OFFEN);
            return schritt_antwort(a, aus);
        }
        if (probe_laeuft(a)) probe_ende(k, a, Z_ABGEBROCHEN);
        const rr_status_t *st = status(k);
        if (a->freigabe || a->freigabe_offen || (st && (st->flags & RR_FL_KENNLINIE))) {   // erst die Freigabe weg, dann der Schritt
            const int zu = leitung_zu(k, aus);
            if (zu) return zu;
            a->freigabe_offen = false;
            return angenommen(k, aus, job_merken(a, n_regel_einst_schreiben(k->rg, RR_E_KENNLINIE_BELEGT, 0, 0), J_NEU, s, false));
        }
        schritt_setzen(k, a, s, STAND_OFFEN);
        freigabe_verfallen(k, a);
        return schritt_antwort(a, aus);
    }
    if (!ist_text(e, "fertig")) return fehler(aus, 400, "ergebnis: starten, fertig, ueberspringen oder neu", "ergebnis");
    if (a->stand[s] == STAND_FERTIG) return schritt_antwort(a, aus);
    if (s == S_ZUORDNUNG) return fehler(aus, 409, probe_laeuft(a) ? "Die Probe läuft noch" : "Erst die Probe starten", "probe");
    for (int v = S_FUEHLER; (pflicht(s) || s == S_HEIZEN) && v < s; v++)
        if (a->stand[v] != STAND_FERTIG) {
            snprintf(t, sizeof t, "Erst „%s“ abschließen", SCHRITT_TITEL[v]);
            return fehler(aus, 409, t, "reihenfolge");
        }
    // Der Client bittet nur darum, geprüft wird hier
    if (!schritt_pruefen(k, a, s, t, sizeof t)) return fehler(aus, 409, t, "nicht_bestanden");
    // H11: Für den Kaffeekessel gibt es keinen Fühler. Dass er voll ist, kann nur ein Mensch sehen
    if (s == S_AUSGAENGE && !cJSON_IsTrue(feld(b, "wasser_kommt")))
        return fehler(aus, 409, "Hebel hoch, Pumpe halten und bestätigen, dass Wasser aus der Brühgruppe kommt", "wasser_kommt");
    // N4: Klebt das Pumpenrelais oder leitet der Triac, läuft die Pumpe weiter. Die Platine misst das nicht, man hört es
    if (s == S_AUSGAENGE && !cJSON_IsTrue(feld(b, "pumpe_still")))
        return fehler(aus, 409, "Pumpe loslassen und bestätigen, dass sie verstummt. Läuft sie weiter: Netzstecker ziehen, das Relais klebt", "pumpe_still");
    if (s == S_VERBINDUNG && (status(k)->fehler_verriegelt >> RR_F_EINSTELLUNGEN & 1u)) {
        // Beim ersten Start ist der Speicher der Platine leer, das meldet sie als F22. Der Assistent beginnt genau deshalb von vorn
        befehl(k, RR_B_QUITTIEREN, RR_F_EINSTELLUNGEN, J_INTERN, NPL_AUSGAENGE, true);
        nk_journal(k, "platine", "Einrichtung: F22 vom ersten Start quittiert");
    }
    schritt_setzen(k, a, s, STAND_FERTIG);
    return schritt_antwort(a, aus);
}

// ------------------------------------------------------------------ Zugang
bool npl_nur_aus(const char *pfad, const cJSON *b)
{
    return (strcmp(pfad, "platine/service") == 0 || strcmp(pfad, "platine/service/ausgang") == 0) && cJSON_IsFalse(feld(b, "an"));
}

int npl_api(n_kern_t *k, const char *pfad, bool get, bool post, const char *quelle, const cJSON *b, n_json_t *aus)
{
    static const char *const WEG[] = {"diagnose", "fehler", "fehler/quittieren", "service", "service/ausgang", "takt", "einrichtung", "lernen", "mini"};
    enum { W_DIAGNOSE, W_FEHLER, W_QUITTIEREN, W_SERVICE, W_AUSGANG, W_TAKT, W_EINRICHTUNG, W_LERNEN, W_MINI, WEGE };
    if (strncmp(pfad, "platine/", 8) != 0) return -1;
    int w = 0;
    while (w < WEGE && strcmp(pfad + 8, WEG[w]) != 0) w++;
    if (w == WEGE) return -1;
    npl_t *a = k->npl;
    if (!a) return fehler(aus, 503, "Kein Speicher", "speicher");
    a->info_ab = 0;                    // gleich nach dem Start weiß der Takt noch nicht, welches Board das ist
    info_holen(k, a);
    if (!board_da(k)) return fehler(aus, 404, "Dieser ESP hängt nicht an der Originalplatine", "keine_platine");
    if (get && w == W_DIAGNOSE) return get_diagnose(k, aus);
    if (get && w == W_FEHLER) return get_fehler(k, aus);
    if (get && w == W_EINRICHTUNG) return get_einrichtung(k, aus);
    if (get && w == W_LERNEN) return nla_get(k, aus);
    if (get && w == W_MINI) return nmi_get(k->mini, aus);
    if (!post || w == W_DIAGNOSE || w == W_FEHLER) return fehler(aus, 405, "Methode nicht erlaubt", "methode");
    if (k->sperre && strcmp(quelle, "lokal") != 0 && !npl_nur_aus(pfad, b)) return fehler(aus, 423, "gesperrt", "gesperrt");
    switch (w) {
    case W_QUITTIEREN: return post_quittieren(k, a, b, aus);
    case W_SERVICE: return post_service(k, a, b, quelle, aus);
    case W_AUSGANG: return post_ausgang(k, a, b, quelle, aus);
    case W_TAKT: return post_takt(k, a, b, aus);
    case W_LERNEN: return nla_post(k, quelle, b, aus);
    case W_MINI: return nmi_post(k->mini, b, aus);
    default: return post_einrichtung(k, a, b, quelle, aus);
    }
}
