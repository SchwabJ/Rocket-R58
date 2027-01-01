// Innenleben des Kerns. Nur für die Dateien in n_kern/src.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "n_dgus.h"
#include "n_json.h"
#include "n_kern.h"
#include "n_shots.h"
#include "n_regel.h"
#include "n_vertrag.h"
#include "n_waage_akku.h"

#ifndef FW_N                 // auf dem ESP setzt CMakeLists.txt die echte Version
#define FW_N "n-0.0.0"
#endif
#define WARMSTART_AB_C 50.0   // über 50 °C beim Einschalten = vorgewärmt, kein Nachwärmen
#define GS_N 4
#define GS_RUHE_MS 30000            // erst speichern, wenn sich das Wort 30 s nicht geändert hat (NVS schonen)
extern const uint16_t GS_ADR[GS_N];
#define AUFHEIZ_BASIS_C 20.0          // Ausgangstemperatur für den Temperaturanteil der Restzeit (n_logik.py)
#define RAUM_C 21.0
#define ERHOLT_UNTER_SOLL_K 1.0     // bezug.letzter.erholung_s: Kaffeekessel wieder mindestens Soll − 1 K
#define ERHOLUNG_MAX_MS 1800000     // danach gilt die Erholung als nicht gemessen (null)
#define SCHNITT_BEZUEGE 20          // bezug.schnitt_s
#define LETZTE_BEZUEGE 5            // bezug.letzte
#define NENN_KAFFEE_W 1200.0
#define NENN_DAMPF_W 1400.0
// Originalplatine, Schätzwerte (gleich den Standards in protokoll.yaml). Heizleistung: Regeln heizung.*_w.
#define HEIZUNG_W 1400.0
#define PUMPE_W 150.0               // Schätzung: Pumpenmotor samt Ventil, Typenschild nicht erfasst
#define GRUNDLAST_W 3.0             // Schätzung: Netzteil (Myrra 47164, höchstens 5 W Ausgang), Platine, Displays, ESP
#define ENERGIE_LUECKE_S 5.0
#define LAUFEND_FENSTER_MS 60000
#define STILL_NACH_MS 3000          // Leitung live: 5–6 Rahmen/s, nach 3 s ohne Rahmen „still“

// ------------------------------------------------------------------ Rohabbild
#ifndef NR_PLAETZE   // Der kleine Bau (ESP32-C3) setzt beim Bauen weniger
#define NR_PLAETZE 512
#endif
#ifndef NR_PROTOKOLL   // Der kleine Bau (ESP32-C3) setzt beim Bauen weniger
#define NR_PROTOKOLL 400
#endif
typedef struct {
    bool belegt;
    uint16_t adr;
    uint16_t wort;
    uint32_t aenderungen;
    int64_t empfangen, geaendert;
} nr_eintrag_t;

typedef struct {
    int64_t ms;
    bool marke;
    uint16_t adr, alt, neu;
    char text[124];
} nr_prot_t;

typedef struct {
    nr_eintrag_t e[NR_PLAETZE];
    uint16_t n;
    uint32_t voll;
    nr_prot_t *prot;            // Ring NR_PROTOKOLL
    uint16_t prot_kopf, prot_n;
    uint32_t rahmen;
    int64_t letzter_rahmen_ms;
    bool taste_da;
    int taste_code, taste_seite;
    int64_t taste_ms;
} n_roh_t;

nr_eintrag_t *nr_finden(n_roh_t *r, uint16_t adr);
bool nr_wort(n_roh_t *r, uint16_t adr, uint16_t *w);
void nr_schreiben(n_roh_t *r, uint16_t adr, uint16_t wort, int64_t ms, bool protokollieren);
void nr_marke(n_roh_t *r, int64_t ms, const char *text);

// ------------------------------------------------------------------ Logik (n_logik.py)
// Größen; ein Gerät ohne PSRAM setzt kleinere Werte beim Bauen
#ifndef NL_FENSTER
#define NL_FENSTER 1024
#endif
#ifndef NL_FENSTER_ABSTAND_MS   // 0 = jede Probe ins Fenster
#define NL_FENSTER_ABSTAND_MS 0
#endif
#ifndef NL_AUFHEIZ_PROBEN
#define NL_AUFHEIZ_PROBEN 1440
#endif
#ifndef NL_AUFHEIZUNGEN
#define NL_AUFHEIZUNGEN 30
#endif
#ifndef NL_KURVE
#define NL_KURVE 300
#endif
// Ab dieser Dampf-Ist-Temperatur gilt der Dampfkessel als an, solange VP 1105 fehlt (n_kern.c, kodec.py)
#define DAMPF_AN_AB_C 100.0

#ifndef NL_BEZUEGE
#define NL_BEZUEGE 200
#endif
#ifndef NL_TAGE
#define NL_TAGE 40
#endif
#ifndef NL_WARM_EIMER
#define NL_WARM_EIMER 730            // 10-s-Eimer für 2 h
#endif
#define NL_MELDUNGEN 8
#define NL_KEIN_T INT16_MIN

typedef struct {
    int64_t ms;
    float t[2];                     // kaffee, dampf
    uint8_t hat;                    // Bit 0 kaffee, Bit 1 dampf
} nl_probe_t;

typedef struct {
    int64_t start_ms;
    bool kalt;
    double start_temp;              // NAN = None
    int32_t bis_z_s, bis_bereit_s;  // -1 = None
    bool abgebrochen;
    int64_t naechste_ms;
    double energie_wh;
    double energie_bis_z_wh;        // NAN = None
    uint16_t n;
    int16_t kaffee[NL_AUFHEIZ_PROBEN], dampf[NL_AUFHEIZ_PROBEN];  // 0,1 °C, NL_KEIN_T = None
} nl_aufheizung_t;

enum { NLK_GESTE, NLK_SPUELEN, NLK_BEZUG, NLK_WASSER, NLK_REINIGUNG };
enum { NLB_KEINE, NLB_KURZ, NLB_ZIEL, NLB_LANG, NLB_WARNUNG };

typedef struct {
    int32_t nr;
    int64_t start_ms;
    double dauer_s;
    uint8_t klasse, bewertung;
    int32_t erholung_s;             // -1 = None (noch nicht erholt oder nicht gemessen)
    double kaffee_start, kaffee_min, dampf_start;  // NAN = None
    bool unter_soll;                // mindestens ein Messpunkt unter dem Soll (sonst meldete die Maschine das Soll)
    uint16_t n_kurve;
    int16_t kurve[NL_KURVE];
} nl_bezug_t;

typedef struct {
    char datum[11];
    int32_t bezuege, spuelen, reinigung, wasser, aufheizungen;
    double laufzeit_s, bereit_s, aufwaerm_summe_s, energie_wh;
    bool energie_bekannt;
    float auf_wh, bezug_wh;         // Anteil Aufheizen und Bezüge; der Rest von energie_wh ist Warmhalten. NAN = nicht erfasst
} nl_tag_t;

typedef struct {
    int64_t start;                  // Eimerbeginn (ms, auf 10 s)
    double dt, dt_p, e, dt_h, dt_h_an;
    uint32_t flanken;
} nl_eimer_t;

typedef struct {
    char id[12];
    char stufe[12];
    char text[200];
    int64_t seit_ms;
} nl_meldung_t;

// Vorbrühen, wie es beim Bezugsstart galt: „Als Rezept speichern“ nimmt diese Werte, nicht die gerade eingestellten
typedef struct {
    uint32_t nr;                    // Bezug
    bool da, an;                    // da: die Hauptplatine kann vorbrühen und die Werte sind gelesen
    uint16_t ms, pause_ms;
} nrz_vorbr_t;
#define NRZ_VORBR_N 32              // so viele Bezüge zurück (nur im RAM)

typedef struct {
    int64_t letzt_ms;
    const char *zustand;            // NULL = None
    int64_t zustand_seit_ms, ein_flanke_ms;
    const char *phase;              // NULL = None
    int64_t gruppe_seit_ms, bereit_seit_ms;
    bool warmstart, nach_rueckfall;
    int64_t durch_ms;               // beim Rückfall im Durchwärmen: so lange lief der Timer schon
    const char *vor_kuehlen;        // Phase vor „kuehlt“: Danach geht es dort weiter
    int64_t kuehlt_ms;              // letzter Schritt in „kuehlt“
    double kuehlt_wh;               // Energie der laufenden Aufheizung beim Beginn des Kühlens
    uint8_t noch_min;               // ruhige Restminuten beim Aufheizen, 0 = keine
    int64_t noch_hoch_ms;           // seit wann die Schätzung deutlich höher liegt, INT64_MIN = nicht
    nl_probe_t *fenster;            // Ring NL_FENSTER
    uint16_t f_kopf, f_n;
    int32_t rest_s;                 // INT32_MIN = None
    double fortschritt;             // NAN = None
    int64_t bereit_um_ms;           // N_KEINE = None
    double teilung;                 // NAN = None
    // Bezüge
    bool bezug_aktiv;
    bool spuel_bereit;              // das Vorbrühen ist dafür aus, oder es geht nicht: „Hebel hoch“ darf erscheinen (n_spuelen.c)
    bool reinigung_an;              // geführtes Rückspülen: Bezüge zählen als Reinigung (n_anzeige_wartung.c)
    nl_bezug_t lauf;                // laufender Bezug
    int64_t lauf_naechste_ms;
    double lauf_dauer_max;          // NAN = None
    int64_t lauf_hebel_ms;          // Hebel oben; lauf.start_ms rückt beim Vorbrühen auf das Ende der Pause
    bool lauf_vorbrueht;            // beim letzten Blick noch im Vorbrühen
    bool lauf_je_vorbrueht;
    nl_bezug_t *bezuege;            // Ring NL_BEZUEGE (bei Bedarf angelegt)
    uint16_t b_kopf, b_n;
    int32_t nr, gesamt;
    int64_t letztes_bezug_ende_ms;
    int32_t erholung_nr;            // Nr. des Bezugs, dessen Erholung noch läuft; -1 = keiner
    // Aufheizungen
    nl_aufheizung_t *aufheizung;    // laufende (bei Bedarf angelegt)
    nl_aufheizung_t *aufheizungen;  // Ring NL_AUFHEIZUNGEN (bei Bedarf angelegt)
    uint16_t a_kopf, a_n;
    // Warmhalten
    nl_eimer_t eimer[NL_WARM_EIMER];
    uint16_t e_kopf, e_n;
    int8_t heizt_vorher;            // -1 = None
    // Fehler
    int32_t fehler_vorher;
    int64_t fehler_seit_ms;
    // Uhr
    bool uhr_minute_hat;
    int32_t uhr_minute_vorher;      // -1 = None
    bool uhr_abw_hat;
    int64_t uhr_abw_s;
    // Tage, Meldungen
    nl_tag_t tage[NL_TAGE];
    double energie_gesamt_wh;       // alles seit Einbau, für „total_increasing“ (MQTT); die Tage fallen aus dem Ring, er nicht
    uint8_t n_tage;
    nl_meldung_t meldungen[NL_MELDUNGEN];
    uint8_t n_meldungen;
    const char *leistung_herkunft;
    double leistung_w;              // NAN = None
    uint8_t geaendert;              // NL_GEAENDERT_*: seit dem letzten Sichern (n_speicher.c)
    // Am Soll, je Kessel [0] Kaffee, [1] Dampf
    int8_t am_soll[2];              // -1 = None, 0 = false, 1 = true
    int64_t am_soll_seit_ms[2];     // N_KEINE = None
    bool unter_soll[2];             // Ist < Soll: echte Messung
    double soll_vorher[2];          // NAN = None
    double ueber_ist[2], ueber_soll[2];   // letzter Schritt mit Ist > Soll; NAN = keiner
    bool ueber_gemeldet[2];
    double wechsel_ist[2];          // Ist auf dem alten Soll nach einem Sollwechsel; NAN = keiner
    double bew_regeln[3];           // Zielfenster, nach dem die gespeicherten Bezüge bewertet sind
    bool bew_neu;                   // neu bewerten (Start, Bezüge geladen, Rezepte oder Logbuch geändert)
    double bew_dosis;               // Regel shot.dosis_doppelt_g zur letzten Bewertung
    char bew_datum[16];             // Tag der letzten Gramm-Summe
    double g_heute;                 // Kaffee heute in g, NAN = nicht bekannt (n_rezepte.c)
    uint32_t lauf_rezept;           // beim Start des laufenden Bezugs aktives Rezept, 0 = keins
    uint32_t letzter_rezept;        // Rezept, nach dessen Ziel der letzte Shot bewertet ist (n_rezepte.c), 0 = keins
    bool letzter_da;                // es gibt einen Shot (Klasse bezug) im RAM
    // Ein angewendetes Rezept stellt die Regeln um: Der letzte Shot behält Fenster und Bewertung von vorher (n_rezepte.c)
    bool letzter_fest, fest_gilt;
    double fest_von, fest_bis, fest_warn;
    uint32_t fest_rezept;
    double lauf_soll;               // Kaffee-Soll beim Start des laufenden Bezugs, NAN = unbekannt
    nrz_vorbr_t lauf_vorbr;         // Vorbrühen beim Start
} nl_t;

#define NL_GEAENDERT_BEZUEGE 1      // Bezug beendet, umgedeutet (Reinigung) oder Erholung gemessen
#define NL_GEAENDERT_AUFHEIZUNGEN 2 // Aufheizung beendet

// ------------------------------------------------------------------ Absichten
#ifndef NA_ARCHIV   // Der kleine Bau (ESP32-C3) setzt beim Bauen weniger
#define NA_ARCHIV 200
#endif
enum { NA_AUSSTEHEND, NA_ERLEDIGT, NA_GESCHEITERT };
typedef struct {
    uint16_t id;
    uint8_t art;                    // RP_A_*
    n_wert_t wert;
    char quelle[16];
    uint8_t zustand;
    bool folge;                     // Tastenfolge im Sendeweg gestartet (abbrechen, wenn die Absicht vorher endet)
    int64_t seit_ms, frist_ms, ende_ms;
    char grund[200];
} na_eintrag_t;

// ------------------------------------------------------------------ Journal, Ereignisse
#ifndef NJ_JOURNAL   // Der kleine Bau (ESP32-C3) setzt beim Bauen weniger
#define NJ_JOURNAL 500
#endif
typedef struct {
    uint32_t id;
    int64_t ms;
    char art[12];
    char text[220];
} nj_eintrag_t;

#define NE_EREIGNISSE 64
typedef struct {
    char art[12];
    char *daten;
} ne_ereignis_t;

// ------------------------------------------------------------------ Verlauf (verlauf.py)
// ------------------------------------------------------------------ Daten über Neustarts (n_speicher.c)
// Sektoren je Art im Flash-Bereich der Plattform (pf.speicher_*), je 4096 Byte. Der kleine Bau (ESP32-C3) setzt
// kleinere Werte beim Bauen. Bemessung und Lebensdauer: firmware/n/LIESMICH.md, Abschnitt Daten über Neustarts.
#ifndef NSP_S_BEZUEGE
#define NSP_S_BEZUEGE 18
#endif
#ifndef NSP_S_AUFHEIZUNGEN
#define NSP_S_AUFHEIZUNGEN 45
#endif
#ifndef NSP_S_TAGE
#define NSP_S_TAGE 16
#endif
#ifndef NSP_S_VERLAUF
#define NSP_S_VERLAUF 104
#endif
// Rezepte und Logbuch (n_rezepte.c): je zwei gleich große Bänke, die Hälfte der Sektoren je Bank
#ifndef NSP_S_REZEPTE
#define NSP_S_REZEPTE 8
#endif
#ifndef NSP_S_LOGBUCH
#define NSP_S_LOGBUCH 24
#endif
#define NSP_ALTE_LISTEN 3               // Wertlisten früherer Stände, deren Verlauf noch gelesen wird
#define NSP_SEKTOR 4096u
#define NSP_UHR_AB_MS 1735689600000LL   // 1.1.2025: erst mit gestellter Uhr laden und sichern
#define NSP_TAGE_MS 300000              // Tageswerte alle 5 min (nur wenn geändert) und beim Tageswechsel
#define NSP_TAGE_RUHE_MS 3600000        // im Standby zählt nur die Grundlast: stündlich genügt
#define NSP_VERLAUF_MS 600000           // Verlauf (Minuten) alle 10 min
enum { NSP_BEZUEGE, NSP_AUFHEIZUNGEN, NSP_TAGE, NSP_VERLAUF, NSP_REZEPTE, NSP_LOGBUCH, NSP_ARTEN };
_Static_assert(NSP_S_REZEPTE >= 2 && NSP_S_REZEPTE % 2 == 0 && NSP_S_LOGBUCH >= 2 && NSP_S_LOGBUCH % 2 == 0,
               "Rezepte und Logbuch: gerade Sektorzahl (zwei Bänke)");

typedef struct {
    uint32_t start;                 // Versatz im Bereich (Byte)
    uint16_t n;                     // Sektoren
    uint16_t sektor;                // aktueller Sektor (0 … n-1)
    uint32_t pos;                   // Schreibstelle im Nutzteil des aktuellen Sektors
    uint32_t folge;                 // Folgenummer des aktuellen Sektors (0 = noch keiner)
    bool offen;                     // aktueller Sektor nimmt noch Sätze auf
    uint32_t saetze, bytes, loeschungen, fehler;   // seit dem Start
    uint32_t geladen, verworfen;    // Sätze beim Laden
    int64_t letzt_ms;               // letzter geschriebener Satz, N_KEINE = keiner
} nsp_bereich_t;

typedef struct {
    bool aktiv, geladen;
    nsp_bereich_t b[NSP_ARTEN];
    uint32_t vertrag_kennung;       // Werte des Vertrags: die Liste, zu der heutige Verlaufssätze gehören
    uint32_t alte_kennung[NSP_ALTE_LISTEN];   // … und die Listen älterer Firmware (n_speicher.c, WERTE_SPAETER)
    uint32_t verlauf_veraltet;      // beim Laden übersprungene Verlaufssätze unbekannter Listen oder Versionen
    int64_t tage_ms, verlauf_ms;    // letzte Prüfung
    int64_t verlauf_bis;            // Minuten davor sind gesichert, N_KEINE = noch keine
    uint32_t tage_crc;              // zuletzt gesicherter Stand der Tageswerte
    uint32_t strom_crc;             // Satz „Strom“: Zähler und Aufteilung
    double energie_gesichert_wh;    // Stand des Zählers im Flash
    bool ruht;                      // Standby: Tage nur noch stündlich sichern
    int64_t minute;                 // für den Tageswechsel
    char datum[11];
} nsp_t;

// ------------------------------------------------------------------ Rezepte und Logbuch (n_rezepte.c)
// Grenzen: Anzahl je Art (RAM für den Rezept-Index, Rechenzeit) und Bytes je Bank (aus den Sektoren).
// Der kleine Bau (ESP32-C3) setzt kleinere Werte beim Bauen. Felder und API: docs/schnittstellen.md.
#ifndef NRZ_REZEPTE_MAX
#define NRZ_REZEPTE_MAX 20       // Speicherplätze
#endif
#define NRZ_REZEPTE_PLAETZE 32   // so viele liest er aus dem Flash: Bis 0.3.4 waren es 32, davon geht keins verloren
#define NRZ_SHOTS_ANZEIGE 10     // so viele Shots zeigt das große Display, die App alle
#ifndef NRZ_EINTRAEGE_MAX
#define NRZ_EINTRAEGE_MAX 500
#endif

typedef struct {                    // Rezept im RAM: Zahlen und Ort des Satzes; Texte liegen nur im Speicher
    uint32_t id, bestes;            // bestes: Bezugs-Nr., 0 = keins
    uint32_t off;                   // Satzanfang in der aktiven Bank
    uint16_t groesse;               // Satz samt Kopf und Füllung
    uint16_t dosis, ausbeute;       // 0,1 g, 0 = nicht gesetzt
    uint16_t von, bis;              // s, 0 = nicht gesetzt
    uint8_t kaffee, dampf;          // °C, 0 = nicht gesetzt
    uint8_t ende_art, ende_s;       // Bezug beenden: nwg_art_t + 1 und Bezugszeit in s, 0 = wie allgemein eingestellt
    uint8_t sieb;                   // Siebträger dazu (nbr_sieb_t.id), 0 = keiner genannt
} nrz_rezept_t;

// Wiegung zu einem Eintrag im Logbuch (eigener Satz neben dem Eintrag, n_rezepte.c)
#define NRZ_KURVE 120
typedef struct {
    uint32_t nr;                    // Bezug
    int32_t end_cg, stopp_cg;       // in der Tasse am Ende (INT32_MIN = nicht gewogen) und beim Stopp
    uint16_t ziel_dg, dosis_dg;     // 0,1 g, 0 = keins
    bool dosis_eingestellt;         // dosis_dg ist die Menge aus Rezept oder Regel, nicht gewogen
    uint8_t art, stopp, hinweis, grund;   // nwg_art_t, nwg_stopp_t, nwg_hinweis_t, nwg_aus_t
    bool gelernt, ungenau;
    int8_t neustart;                // die Waage war beim Hebel aus und startete neu: 0, 1, −1 = nicht genannt
    int16_t rest_s;                 // Zeit bis zur Selbstabschaltung laut Waage, −1 = nicht genannt. Nur eine Angabe
    uint16_t shot_ds, tropf_ds, hebel_ds;   // 0,1 s: Bezugszeit, Hebel bis erster Tropfen, Stopp bis Hebel unten; 0 = unbekannt
    uint16_t fluss_cgs;             // 0,01 g/s kurz vor dem Stopp
    uint16_t kurve_ms;              // Abstand der Punkte
    uint8_t kurve_n;
    int16_t kurve[NRZ_KURVE];       // 0,1 g ab dem Hebel, INT16_MIN = kein Wert
} nrz_wiegung_t;

typedef struct {                    // je Art (0 Rezepte, 1 Logbuch): aktive Bank und Schreibstelle
    bool bank_ok;                   // eine gültige Bank ist da
    bool umkopieren;                // nächstes Schreiben kopiert in die andere Bank (Satzfehler gefunden)
    uint8_t bank;
    uint32_t gen, pos;
    uint8_t *emu;                   // ohne Flash (Prüfstand): beide Bänke im RAM
} nrz_ablage_t;

// Rezept „anwenden“: stellt Sollwerte, Vorbrühen und Zielfenster um (n_rezepte.c). Teile in dieser Reihenfolge
enum { NRZ_T_KAFFEE, NRZ_T_DAMPF, NRZ_T_VORBRUEHEN, NRZ_T_ZIEL, NRZ_T_ANZAHL };
enum { NRZ_A_OHNE, NRZ_A_WARTET, NRZ_A_LAEUFT, NRZ_A_FERTIG };
enum { NRZ_L_KEIN, NRZ_L_OFFEN, NRZ_L_OK, NRZ_L_FEHLER };
typedef struct {
    uint32_t id;                    // Rezept, 0 = nichts anzuwenden
    uint8_t stand;                  // NRZ_A_*
    uint8_t lage[NRZ_T_ANZAHL];     // NRZ_L_*
    uint8_t schritt;                // Vorbrühen: 0 Zeiten geschrieben, 1 Schalter geschrieben
    bool abwarten;                  // ohne Anfrage (Standardrezept): auf die Hauptplatine warten statt sofort melden
    uint16_t absicht[2];            // Kaffee, Dampf
    uint32_t job[2];                // Vorbrühen
    int64_t frist_ms;
    int64_t fertig_ms;              // Uhr des Kerns
    char quelle[8];
    char grund[NRZ_T_ANZAHL][96];
} nrz_anw_t;

typedef struct {
    bool geladen, aus;              // aus: Speicher zu klein, Rezepte nicht verfügbar
    nrz_ablage_t a[2];
    uint32_t naechste_id, aktiv;    // aktiv: 0 = keins
    uint32_t standard;              // beim Einschalten wieder aktiv, 0 = keins
    uint32_t neu_nr;                // neuester Bezug im Logbuch seit dem Start, 0 = keiner
    int64_t neu_ms;                 // und wann (Uhr des Kerns)
    bool war_an;             // Maschine war zuletzt eingeschaltet (nach dem Start: noch nicht)
    bool gesehen;            // Zustand der Maschine seit dem Start des ESP schon einmal bekannt
    bool anw_schreibt;       // gerade stellt ein Rezept die Regeln: kein Handgriff
    bool ziel_hand;          // Zielfenster nach dem Anwenden von Hand geändert: gilt statt des Rezepts, bis neu angewendet wird
    nrz_anw_t anw;
    nrz_vorbr_t vorbr[NRZ_VORBR_N];
    uint8_t vorbr_kopf;
    nrz_rezept_t *r;                // NRZ_REZEPTE_PLAETZE Plätze (beim Laden angelegt)
    uint16_t n_r;
    uint32_t r_bytes;               // belegte Bytes der Rezepte (Meta + lebende Sätze)
    uint16_t n_e;                   // Einträge im Logbuch
    uint32_t e_bytes;
} nrz_t;

// Größe je Reihe; ein Gerät ohne PSRAM setzt kleinere Werte beim Bauen
#ifndef NVL_SEK
#define NVL_SEK 3600
#endif
#ifndef NVL_NUR_ANZEIGE
#define NVL_NUR_ANZEIGE 0   // 1 = nur die Reihen der Weboberfläche
#endif
#ifndef NVL_MIN
#define NVL_MIN 2880
#endif
typedef struct {
    int wert;                       // RP_W_*
    float *s, *m;                   // bei Bedarf angelegt; NAN = None
    double summe, gewicht;
} nvl_reihe_t;

typedef struct {
    nvl_reihe_t r[RP_W_ANZAHL];
    uint8_t n;
    int64_t s_letzt;                // N_KEINE = None
    int64_t m_akt;                  // N_KEINE = None
} nvl_t;

void nvl_init(nvl_t *v, const n_vertrag_t *vt);
void nvl_frei(nvl_t *v);
void nvl_leeren(nvl_t *v);
void nvl_eintragen(nvl_t *v, int64_t ms, const n_wert_t *werte, double gewicht);
float *nvl_minutenpuffer(nvl_reihe_t *r);   // Minutenpuffer, bei Bedarf angelegt (NAN); NULL = kein Speicher
bool nvl_abfrage(nvl_t *v, const char *bereich, const int *ids, int n_ids, const n_vertrag_t *vt, n_json_t *j);

// ------------------------------------------------------------------ Uhr (n_uhr.c)
typedef struct {
    bool da;
    uint16_t jahr;
    uint8_t monat, tag, stunde, minute;
    int64_t ms;                     // letzte Änderung
} n_uhr_entwurf_t;

// ------------------------------------------------------------------ Regeln, Pläne
typedef struct {
    double z;
    char t[24];
} n_regelwert_t;

#define NP_MAX 16
typedef struct {
    char id[24];
    char name[164];                 // bis 40 Zeichen UTF-8
    uint8_t tage;                   // Bit 1…7 (Mo…So)
    bool bereit_um;
    char zeit[6];
    char aus[6];                    // "" = None
    char modus[10];                 // bereit | abgesenkt | aus
    bool aktiv;
} np_plan_t;

// Wert plan.naechster (kern.py naechster_eintrag), je Schritt neu
typedef struct {
    bool da;
    bool ein;
    int64_t ms;
    char zeit[6];                   // HH:MM des Eintrags
    char bereit_um[6];              // "" = None
    char plan[24];
    char name[164];
} np_naechster_t;

#define NP_ERLEDIGT 32
typedef struct {                    // kern.py plan_erledigt: (plan, art, ms)
    int64_t ms;
    bool ein;
    char plan[24];
} np_erledigt_t;

// ------------------------------------------------------------------ Kern
// Automationen (n_auto.c): Stand und letztes Ergebnis je Wartungs-Eintrag des Vertrags
typedef struct {
    bool da;                        // Anker gesetzt (gespeichert)
    int64_t ms, gesamt;             // Anker; gesamt N_KEINE = None
    int64_t seit;                   // letztes Ergebnis; N_KEINE = None
    int8_t faellig;                 // -1 = None
    bool verwertbar;
    int intervall;
    char ab[40];                    // faellig_ab JJJJ-MM-TT, "" = None (Platz für die GCC-Formatprüfung)
} nau_wartung_t;

// Sicherer Modus (früher Boot-Schutz, §11.3), Texte wie absichten.py
#define NA_SENDEN_GRUND "Senden an die Maschine ist nicht freigegeben"   // n_plattform_t.ohne_senden, auch n_regel_api.c
#define NA_SICHER_GRUND \
    "Sicherer Modus nach Abstürzen: nur Anzeige und Tasten am Display (unter Admin oder am Gerät zurücksetzen)"
#define NA_SICHER_SOLLWERT_GRUND \
    "Sicherer Modus nach Abstürzen: Sollwerte ändern ist aus (unter Admin oder am Gerät zurücksetzen)"

// ------------------------------------------------------------------ Eingriffe der Hauptplatine (n_eingriff.c)
#define NEI_AUFTRAEGE 4
#define NEI_MELDUNGEN (4 + NEI_AUFTRAEGE)
typedef struct {                    // Stellgröße 0 an einem Kessel, Pause oder Puls
    bool laeuft, sicher, hatte_flag;
    uint8_t stell_vor;
    int16_t t_ab, t_tief, t_zuletzt, soll;
    int64_t ab_ms, bis_ms;
} nei_lauf_t;
typedef struct {
    bool laeuft, getan;
    int16_t t_ab, t_zuletzt;
    int64_t ab_ms;
} nei_probe_t;
typedef struct {
    nei_lauf_t lauf[2];             // 0 Kaffee, 1 Dampf
    nei_probe_t probe;
    uint32_t pausen[2], pulse[2], startproben, fehler_vor, auftrag[NEI_AUFTRAEGE];
    uint8_t zustand_vor;
    int64_t frisch_ms;
    bool gemeldet[NEI_MELDUNGEN];
    int64_t gemeldet_ms[NEI_MELDUNGEN];
    uint16_t unterdrueckt[NEI_MELDUNGEN];
} nei_t;
void nei_schritt(n_kern_t *k);
void nei_loesen(n_kern_t *k);
void nei_abgelehnt(n_kern_t *k, const nrg_job_t *j);
void nei_json(const n_kern_t *k, n_json_t *j);

#define NRK_ABGEBILDET 17           // Werte, die vom Regelrechner kommen (n_regel_kern.c, ABGEBILDET)

struct n_kern {
    bool mahlen;                    // geführter Ablauf am Display: Jetzt wird gemahlen (n_brauen.h), für die Mühle
    n_vertrag_t v;
    nei_t eingriff;
    n_plattform_t pf;
    char stufe[8];
    int64_t ms;
    // Empfang
    n_roh_t roh;
    dgus_kanal_t kanal[2];
    uint32_t brueche[2];
    uint32_t roh_bytes[2];
    int64_t letzter_rahmen_md_ms;
    bool normaltakt;
    char verbindung[8];
    const char *verbindung_vorgabe;
    uint16_t rate_eimer[8];         // Rahmen M→D je Sekunde (Ring)
    int64_t rate_sekunde;
    // externe Quellen je Wert
    // (kompakt: nur Werte mit Quelle shelly/box bekommen einen Platz, ex_slot[i] = Platz oder 0xFF)
    n_wert_t *extern_wert;
    int64_t *extern_ms;
    uint8_t ex_slot[RP_W_ANZAHL];
    // Werte (Ergebnis je Schritt)
    n_wert_t mess[RP_W_ANZAHL];     // Messwert (ohne Statusprüfung)
    int64_t mess_ms[RP_W_ANZAHL];
    n_wert_t *mess_roh;            // nur für Werte mit Status hypothese (roh_slot[i] = Platz oder 0xFF)
    uint8_t roh_slot[RP_W_ANZAHL];
    bool mess_hat_roh[RP_W_ANZAHL];
    n_wert_t wert[RP_W_ANZAHL];     // zustand.werte[*].wert
    int64_t wert_ms[RP_W_ANZAHL];
    n_wert_t *wert_roh;             // nur hypothese
    bool wert_hat_roh[RP_W_ANZAHL];
    n_wert_t abgel[RP_W_ANZAHL];    // Ergebnis der Logik
    nl_t l;
    // Absichten
    na_eintrag_t *archiv;           // Ring NA_ARCHIV
    uint16_t a_kopf, a_n;
    uint16_t naechste_id;
    // Regeln, Pläne, Sperre
    n_regelwert_t regel[NV_MAX_REGELN];
    np_plan_t plan[NP_MAX];
    uint8_t n_plaene;
    bool plaene_aktiv;
    char abwesend_bis[40];          // "" = None
    bool sperre;
    np_erledigt_t plan_erledigt[NP_ERLEDIGT];
    uint8_t plan_erledigt_n;
    np_naechster_t plan_naechster;
    // Journal, Ereignisse
    nj_eintrag_t *journal;          // Ring NJ_JOURNAL
    uint16_t j_kopf, j_n;
    uint32_t journal_id;
    ne_ereignis_t ereignis[NE_EREIGNISSE];
    uint8_t e_kopf, e_n;
    uint32_t ereignisse_verworfen;
    // Verlauf
    nvl_t verlauf;
    // Daten über Neustarts
    nsp_t sp;
    nrz_t rz;
    // Ausgabe
    n_json_t zustand_web;
    uint32_t signatur;
    int64_t letzter_push_ms;
    bool neustart;
    // Matter
    uint16_t diskriminator;
    uint32_t passcode;
    bool kopplungsdaten;
    bool codes_frei;
    n_controller_t controller[N_MAX_CONTROLLER];
    uint8_t n_controller;
    uint8_t matter_muehle;          // nmu_matter
    uint32_t matter_gescheitert;   // n_kern_matter_gescheitert
    // Automationen (§11, n_auto.c)
    nau_wartung_t w[NV_MAX_WARTUNG];
    bool w_gerechnet, w_geaendert;
    int64_t w_meldung_ms;
    int64_t einst_fehler_ms;        // letzter gescheiterter Versuch, die Einstellungen zu speichern, N_KEINE = gesichert
    int64_t einst_offen_ms;          // erste noch nicht gespeicherte Änderung (n_absichten.c), N_KEINE = keine
    nwz_akku_t akku[NWK_WAAGEN];    // Akku je Waage (n_waage_kern.h)
    int64_t akku_seit_ms[NWK_WAAGEN];   // Beginn der Warnung, für ihre Meldung
    int64_t sperre_seit_ms;         // Beginn der Meldung „aus der Ferne gesperrt“, N_KEINE = nicht gesperrt
    int32_t bs_zaehler;
    bool bs_aktiv, bs_geaendert, bs_seit_jetzt;
    struct {                // Rückspülen ohne Vorbrühen (n_spuelen.c)
        int8_t merker;      // in den Einstellungen: auf diesen Wert zurückstellen, -1 = nichts zu tun
        int8_t sicher;      // von der Platine bestätigt, -1 = unbekannt
        int8_t job_wert;
        bool ohne;          // für diese Anleitung geht es nicht
        uint32_t job;
        int64_t ab_ms;      // frühestens dann der nächste Versuch (Zeit von n_regel, wie start_ms)
        int64_t start_ms;
    } sv;
    bool einst_nachholen;   // Einstellungen im nächsten Schritt speichern (nach dem Laden geändert)
    int64_t bs_seit_ms, bs_boot_ms;
    // Gemerkte Wörter VP 1101/1103/1104/1105 (Maschine schreibt sie nur beim Start und im Menü), siehe GS_ADR
    uint16_t gs_wort[4];
    bool gs_da[4];
    int64_t gs_geaendert_ms;        // N_KEINE = nichts zu speichern
    bool mess_gs[RP_W_ANZAHL];      // Messwert stammt aus dem gemerkten Wort (Herkunft „gespeichert“)
    bool mess_abg_dampf_an;         // kessel.dampf.an ersatzweise aus der Ist-Temperatur (Herkunft „abgeleitet“)
    bool ll_normal;                 // gemerkte normale Sollwerte (Standby in Stufen), gespeichert
    n_wert_t ll_kaffee, ll_dampf;
    bool ll_geaendert;              // ll_normal geändert: erst speichern, dann senden
    // Standby in Stufen, flüchtig (leerlauf.py Leerlauf)
    bool ll_lief, ll_lokal_neu;     // Maschine lief im letzten Schritt; lokale Bedienung seit dem letzten Schritt
    int64_t ll_ein_ms, ll_lokal_ms; // Ein-Flanke, letzte lokale Bedienung (N_KEINE = None)
    int64_t ll_warm_ms;             // Heizphase dieses Einschaltens vorbei, erst ab hier zählt der Leerlauf (N_KEINE = heizt noch)
    uint8_t ll_versucht;            // LL_V_* je Leerlauf-Abschnitt
    char ll_phase[12];              // "inaktiv" | "bereit" | "abgesenkt"
    const char *ll_ziel;            // NULL | "bereit" | "abgesenkt" | "standby"
    int32_t ll_rest_s;              // -1 = unbekannt (null)
    bool ll_bezug_alt, ll_bezug_alt_da;
    uint16_t ll_taste_alt;
    // Quelle „Regelrechner“ (Ersatzplatine, n_regel_kern.c); regel = NULL: Werte kommen von der Display-Leitung
    n_regel_t *rg;
    bool regel_wert[RP_W_ANZAHL];   // Wert kommt vom Regelrechner (Status wird belegt, Messwert aus nrk_messwerte)
    struct {
        rp_status_t status;
        const char *herkunft;
    } regel_alt[NRK_ABGEBILDET];    // Angaben des Vertrags vor dem Anbinden, für den Weg zurück zur Display-Leitung
    bool quelle_eigen;              // gespeichert: Gemerktes (Standby in Stufen) gehört zur eigenen Software der Originalplatine
    uint32_t regel_job;             // zuletzt von der REST-Schicht eingereihter Auftrag (0 = keiner)
    uint32_t regel_ereignis_gesehen, regel_hallo_gesehen;
    int64_t regel_zeit_ms;          // letzte BEFEHL ZEIT, N_KEINE = noch keine
    // BEFEHL ORTSZEIT für das Display am Mainboard (nur Originalplatine)
    int64_t regel_oz_ab_ms;         // nächster frühestens dann, N_KEINE = sofort
    long regel_oz_versatz_s;        // Ortszeit minus UTC beim letzten
    uint32_t regel_oz_job;          // Auftrag, dessen Antwort aussteht (0 = keiner)
    uint8_t regel_lage;             // nrg_lage_t, zuletzt im Logbuch
    int64_t regel_oz_ok_ms;         // zuletzt angenommen, N_KEINE = seit dem letzten Versuch nicht
    // Uhr (n_uhr.c): was die Plattform zuletzt bekommen hat, und der Entwurf beim Stellen von Hand
    bool uhr_manuell;
    uint8_t uhr_zone;               // Zeile der Zonentabelle + 1, 0 = noch keine gegeben
    n_uhr_entwurf_t uhr_entwurf;
    bool regel_oz_stumm;            // die Gegenstelle kennt den Befehl nicht: Ruhe bis zu ihrer nächsten HALLO_ANTWORT
    const char *(*fehler_titel)(int nr);   // Titel der Fehlernummer statt der Fehlertabelle des Protokolls (NULL = Tabelle)
    struct n_waage_kern *wk;        // Bezug nach Gewicht und Zeit beenden (n_waage_kern.c)
    struct n_diag *dg;              // Diagnose, Bezug mit Waage, Pflege nach Litern, Leck (n_diag.c)
    struct n_flash *fl;             // Software der Originalplatine (n_api_flash.c), gehört der Plattform; NULL = keine
    struct n_lernen *ln;            // selbstlernender Regler der Originalplatine (n_lernen_ablauf.c)
    struct nmi *mini;               // Sender für das kleine Display an CN9 (n_mini.c), gehört der Leitung; NULL = keiner
    struct ndp *display_roh;        // großes Display neu bespielen (n_display_roh.c), ebenso
    struct nspr *sprache;           // Sprache am großen Display nachziehen (n_sprache.c), ebenso
    struct n_platine_api *npl;      // Fehler, Service und Einrichtung der Originalplatine (n_api_platine.c)
    // Start
    int64_t start_ms;
};

// n_regel_kern.c (Quelle Regelrechner) und n_regel_api.c (REST)
bool nrk_ersatz(const n_kern_t *k);   // Regelrechner angebunden UND er sitzt auf der Ersatzplatine (Licht, Töne, Mini-Display,
                                      // Lecksensor, Strommessung, STM32-Update gibt es nur dort)
void nrk_messwerte(n_kern_t *k);
const char *nrk_verbindung(const n_kern_t *k);
void nrk_schritt(n_kern_t *k, int64_t ms);
bool nrk_sendeweg(void *ctx, const n_sendeauftrag_t *a);
void nrk_json(n_kern_t *k, n_json_t *j);
void nrk_status_roh_json(const n_regel_t *r, n_json_t *j);
void nrk_roh_json(const n_regel_t *r, n_json_t *j);
const char *nrk_ausgang_name(int i);
// pfad ohne /api/v1/; -1 = kein Pfad der Regel-Verbindung
struct cJSON;
int nrg_api(n_kern_t *k, const char *pfad, bool get, bool post, bool put, const char *quelle, const struct cJSON *b,
            n_json_t *aus);
// Software der Originalplatine (n_api_flash.c): -1 = fremder Pfad
int nfl_api(n_kern_t *k, const char *pfad, bool get, bool post, bool put, const char *quelle, const struct cJSON *b,
            n_json_t *aus);

// n_diag.c (Ersatzplatine: Bezug mit Waage, Pflege nach Litern, Leck, Diagnose)
void ndg_neu(n_kern_t *k);
void ndg_frei(n_kern_t *k);
void ndg_anbinden(n_kern_t *k);
void ndg_loesen(n_kern_t *k);         // Regelrechner weg: alles Flüchtige aus seinem STATUS vergessen, Zähler bleiben
void ndg_status(void *ctx, const rr_status_t *s, int64_t ms);   // Rückruf von n_regel (alle 100 ms)
void ndg_schritt(n_kern_t *k, int64_t ms);
bool ndg_speichern_noetig(n_kern_t *k);
void ndg_sichern(n_kern_t *k);
void ndg_json_speichern(n_kern_t *k, n_json_t *j);   // in ein offenes Objekt der Einstellungen
struct cJSON;
void ndg_laden(n_kern_t *k, const struct cJSON *dat);
void ndg_s3_start(n_kern_t *k, bool unerwartet);
void ndg_wartung_erledigt(n_kern_t *k, const char *art);
void ndg_meldungen_json(n_kern_t *k, n_json_t *j, int rang);
void nk_meldungen_json(n_kern_t *k, n_json_t *j);   // Array aller Meldungen in der Reihenfolge des Zustands
bool ndg_leck(const n_kern_t *k);
bool ndg_energie(const n_kern_t *k, int64_t *leistung_mw, int64_t *energie_mwh);   // Matter: Leistung mW, Energie mWh
void ndg_waage_json(n_kern_t *k, n_json_t *j);
int ndg_api(n_kern_t *k, const char *p, bool get, bool post, const struct cJSON *b, n_json_t *aus);

// n_waage_kern.c (Bezug nach Gewicht und Zeit beenden)
void nwk_neu(n_kern_t *k);
void nwk_frei(n_kern_t *k);
void nwk_loesen(n_kern_t *k);
void nwk_status(n_kern_t *k, const rr_status_t *s, int64_t ms);
bool nwk_vorzeitig(const n_kern_t *k);   // nrz_vorzeitig für den eben beendeten Bezug, solange seine Wiegung noch nicht im Logbuch steht
void nwk_schritt(n_kern_t *k, int64_t ms);
void nwk_eintrag(n_kern_t *k, uint32_t nr);          // der Bezug steht jetzt im Logbuch
void nwk_json(n_kern_t *k, n_json_t *j);             // in ein offenes Objekt
bool nwk_letzter(const n_kern_t *k, int64_t start_ms, int32_t *netto_cg);   // Gewicht zum Bezug von start_ms (k->ms beim Hebel)
int32_t nwk_ziel(const n_kern_t *k, uint8_t *quelle);   // 0 = keins
const char *nwk_quelle_text(int quelle);             // rezept, regel, bezug (von Hand für diesen), dosis (aus dem gewogenen Kaffeemehl), NULL = keins
void nwk_ende(const n_kern_t *k, bool *stopp, bool *ziel_erreicht);   // zum laufenden Bezug
typedef struct {                                     // für die Displays, zum laufenden oder eben beendeten Bezug
    bool misst;                                      // sonst gilt netto_cg nicht: keine Waage, Nullwert verloren, Tasse weg
    bool bereit;                                     // die Waage meldet sich, ihr Nullwert gilt noch oder kommt noch
    bool da;                                         // verbunden, vielleicht noch aus. Wählt nur die Fassung im Bezug, sagt nichts über Werte
    bool null_weg;                                   // der Nullwert dieses Bezugs ist endgültig verloren: Es kommt kein Gewicht mehr
    int32_t netto_cg, ziel_cg;                       // ziel_cg 0 = keins
    double dosis_g;                                  // NAN = unbekannt
    bool dosis_gewogen;                              // sonst die des Rezepts bzw. der Regel
    uint8_t art;                                     // nwg_art_t
    bool von_hand;                                   // dieser Bezug endet von Hand
    uint8_t hinweis;                                 // nwg_hinweis_t zum beendeten Bezug
} nwk_anzeige_t;
void nwk_anzeige(const n_kern_t *k, nwk_anzeige_t *a);
void nwk_von_hand(n_kern_t *k);                      // umschalten, nur im laufenden Bezug
void nwk_ziel_schritt(n_kern_t *k, int gramm);       // Ziel des laufenden Bezugs, auf ganze Gramm
int nwk_api(n_kern_t *k, const struct cJSON *b, n_json_t *aus);
bool nwk_speichern_noetig(n_kern_t *k);
void nwk_json_speichern(n_kern_t *k, n_json_t *j);
void nwk_laden(n_kern_t *k, const struct cJSON *dat);
const char *nwk_art_text(int art);                   // aus, gewicht, zeit, zuerst
uint8_t nwk_ende_art(const n_kern_t *k, const nrz_rezept_t *rz);   // Womit der Bezug endet: das Rezept geht vor, sonst shot.ende_art
int nwk_ende_s(n_kern_t *k, const nrz_rezept_t *rz); // Zeitgrenze: Das Rezept geht vor, sonst sein „bis“, sonst shot.ende_s
bool nwk_beim_bezug(n_kern_t *k);                     // der Bezug endet (auch) nach Gewicht: Der Hebel schaltet die Waage ein
typedef enum { NWK_S_KEINE = 0, NWK_S_AUS, NWK_S_AN, NWK_S_GETRENNT, NWK_S_STILL } nwk_stand_t;   // STILL: verbunden, aber gerade ohne Werte
nwk_stand_t nwk_stand(const n_kern_t *k);
int nwk_art(const char *text);                       // −1 = unbekannt
const char *nwk_stopp_text(int stopp);               // NULL = von Hand
const char *nwk_hinweis_text(int hinweis);           // feiner, groeber, NULL
const char *nwk_grund_text(int grund);               // NULL = keiner

// n_kern.c
void nk_messwerte_vergessen(n_kern_t *k);   // Quellenwechsel: Rohabbild der Leitung und alle Messwerte leeren
void nk_neu_bauen(n_kern_t *k);     // Zustand sofort neu bauen (nach einer Absicht)
void nk_regeln_json(const n_kern_t *k, n_json_t *j);
void nk_regel_json(const n_kern_t *k, n_json_t *j, const char *id);   // ein Regelwert, null = unbekannt
void nk_plaene_kern_json(const n_kern_t *k, n_json_t *j, bool offen);  // offen: in ein offenes Objekt
void nk_journal(n_kern_t *k, const char *art, const char *text);
bool nk_regel_text_setzen(n_kern_t *k, const char *id, const char *wert);   // ohne Prüfung, ohne Speichern
void nuhr_anwenden(n_kern_t *k);                    // Quelle und Zone an die Plattform
void nuhr_schritt(n_kern_t *k, int64_t ms);
void nuhr_zeitsprung(n_kern_t *k, int64_t d);
int nuhr_api(n_kern_t *k, bool post, const struct cJSON *b, n_json_t *aus);
void nk_ereignis(n_kern_t *k, const char *art, const char *json);
bool nk_einstellungen_speichern(n_kern_t *k);   // wahr = steht jetzt im Flash
// n_spuelen.c
void nsv_anbinden(n_kern_t *k);
void nsv_reinigung(n_kern_t *k, bool an);
void nsv_schritt(n_kern_t *k);
double nk_regel_zahl(const n_kern_t *k, const char *id, double standard);
static inline bool nk_kuehlt(const n_kern_t *k) { return k->l.phase && !strcmp(k->l.phase, "kuehlt"); }
// Ganze Maschine bereit: Beide Kessel am Soll und das Durchwärmen um (Phase aus n_logik.c). Unbekannt ist nicht bereit.
// RR_Z_BEREIT der Hauptplatine heißt nur, dass die Kessel knapp am Soll sind
static inline bool nk_durchgewaermt(const n_kern_t *k) { return k->l.phase && !strcmp(k->l.phase, "bereit"); }
const char *nk_regel_text(const n_kern_t *k, const char *id, const char *standard);
bool nk_nacht(const n_kern_t *k, bool zeit_gueltig);   // anzeige.nacht_von/bis (n_geraete.c)
#define UHR_GESTELLT 1700000000000LL   // davor kennt der ESP die Uhrzeit nicht (n_mini.c, n_anzeige_kern.c)
void nk_werte_json(n_kern_t *k, n_json_t *j);
void nk_wert_json(n_kern_t *k, n_json_t *j, const n_wert_t *w, int wid);
const char *nk_zustand_text(n_kern_t *k);

// n_logik.c
// Daten über Neustarts (n_speicher.c)
void nsp_init(n_kern_t *k);
void nsp_laden(n_kern_t *k);        // einmal, sobald die Uhr gestellt ist
void nsp_schritt(n_kern_t *k);      // je Takt nach dem Verlauf: Ereignisse und fällige Sicherungen
void nsp_sichern(n_kern_t *k);      // alles Offene jetzt (geplanter Neustart, Update, Uhrsprung)
void nsp_json(const n_kern_t *k, n_json_t *j);
// Rezepte und Logbuch
struct cJSON;
void nrz_laden(n_kern_t *k);        // einmal, beim ersten Bedarf (nie im Start-Task: liest den Flash)
void nrz_frei(n_kern_t *k);
int nrz_api(n_kern_t *k, const char *pfad, bool get, bool post, bool put, const char *query, const struct cJSON *b,
            const char *quelle, n_json_t *aus);         // pfad ohne /api/v1/; -1 = kein Pfad der Rezepte
const nrz_rezept_t *nrz_aktiv(n_kern_t *k);
// Von Hand weit vor dem Zielgewicht beendet, etwa ein Ristretto: Die Zeit sagt dann nichts über das Ziel (nl_bewertung_hand).
// Unter 2 g stand keine Tasse auf der Waage
static inline bool nrz_vorzeitig(uint8_t stopp, int32_t end_cg, int32_t ziel_cg)
{
    return !stopp && ziel_cg > 0 && end_cg >= 200 && end_cg * 5 < ziel_cg * 4;
}
// Rezept aktiv setzen und alles umstellen, was darin steht (API, Standardrezept, später das Display). Läuft ein Bezug,
// geschieht es danach. Ergebnis in k->rz.anw (je Teil), weiter geführt von nrz_schritt. Rückgabe 200, 404, 500 oder 503
int nrz_anwenden(n_kern_t *k, uint32_t id, const char *quelle);
void nrz_schritt(n_kern_t *k);      // je Takt: Aufgeschobenes nachholen, Antworten prüfen, Standardrezept beim Einschalten
const nrz_rezept_t *nrz_rezept(const n_kern_t *k, uint32_t id);
void nrz_bezug_fertig(n_kern_t *k, const nl_bezug_t *b, uint32_t rezept, double kaffee_soll);
nrz_vorbr_t nrz_vorbr_jetzt(const n_kern_t *k);      // was gerade eingestellt ist
void nrz_vorbr_merken(n_kern_t *k, uint32_t nr, nrz_vorbr_t v);
// Rezept aus einem Logbuch-Eintrag („Als Rezept speichern“, App und großes Display). Rückgabe 201 angelegt, 200 schon
// gespeichert (id = vorhandenes), 404, 409 voll, 500, 503
int nrz_aus_eintrag(n_kern_t *k, uint32_t nr, uint32_t *id);
// „Shots“ am großen Display (n_shots.h)
uint32_t nrz_shots_stand(const n_kern_t *k);
int nrz_shots_liste(n_kern_t *k, bool verlauf, int ab, nsh_zeile_t out[NSH_ZEILEN]);
bool nrz_shots_rezept(n_kern_t *k, uint32_t id, nsh_rezept_t *aus);
int nrz_freie_nummer(n_kern_t *k, const char *wort);   // kleinste Zahl N ab 1, zu der noch kein Rezept „wort N“ heißt; 0 = nicht lesbar
bool nrz_shots_shot(n_kern_t *k, uint32_t nr, nsh_shot_t *aus);
bool nrz_shots_standard(n_kern_t *k, uint32_t id);
bool nrz_shots_bewerten(n_kern_t *k, uint32_t nr, int sterne);
bool nrz_wiegung(n_kern_t *k, const nrz_wiegung_t *w);   // nachtragen, sobald ausgetropft ist. false = kein Eintrag oder kein Platz
void nrz_bezug_umgedeutet(n_kern_t *k, int32_t nr);   // Reinigung: Eintrag ohne Ergänzungen fällt weg
void nrz_bewerten(n_kern_t *k, const char *heute);   // Bewertung der Bezüge im RAM und Gramm heute (nl_t.g_heute)
// Shot-Ziel: die eine Quelle für Bewertung, Zustand („shot_ziel“, damit Web und Display D) und das DWIN
typedef struct {
    double von, bis;                // s
    double warn;                    // „zu lang ab“ in s, INFINITY = nicht gesetzt oder nicht hinter bis
    uint32_t rezept;                // Rezept, von dem das Ziel stammt, 0 = Regeln shot.*
} nl_ziel_t;
bool nl_ziel(const n_kern_t *k, uint32_t rezept, nl_ziel_t *z);       // Ziel des Rezepts, sonst die Regeln; false = keins
void nl_ziel_json(const n_kern_t *k, n_json_t *j);                    // Block „shot_ziel“: jetzt und letzter
long nl_sekunden(double dauer_s);     // ganze Sekunden, wie Bezugsseite und kleines Display sie zeigen
uint8_t nl_bewertung(const n_kern_t *k, uint32_t rezept, double dauer_s);
// Mit nrz_vorzeitig: keine Bewertung statt „zu kurz“ oder „im Ziel“. „Zu lang“ bleibt, das war er auch ohne den Rest
static inline uint8_t nl_bewertung_hand(uint8_t b, bool vorzeitig) { return vorzeitig && (b == NLB_KURZ || b == NLB_ZIEL) ? NLB_KEINE : b; }
uint32_t nl_rezept_jetzt(const n_kern_t *k, uint32_t rezept);   // 0, wenn das Fenster von Hand über das aktive Rezept ging
void nl_letzter_festhalten(n_kern_t *k);
// Die drei Regeln des Ziels in ihrer Reihenfolge: von < bis < „zu lang ab“. nl_ziel_passt vergleicht nur gesetzte (nicht NAN)
#define NL_ZIEL_WERTE 3
extern const char *const NL_ZIEL_ID[NL_ZIEL_WERTE];
extern const char *const NL_ZIEL_NAME[NL_ZIEL_WERTE];
bool nl_ziel_passt(const double w[NL_ZIEL_WERTE]);
// Ein Schritt ± am Feld (0 von, 1 bis, 2 „zu lang ab“) mit Mitziehen der Nachbarn, dieselbe Regel wie web/ziel.js (Fälle:
// test/ziel_faelle.json). true: w enthält die neuen Werte, *mit die mitgezogenen Felder als Bits. false: gesperrt, w bleibt,
// *grenze = Feld an seiner Grenze, -1 = das Feld ist nicht gesetzt.
bool nl_ziel_schritt(double w[NL_ZIEL_WERTE], int feld, int richtung, const double bereich[NL_ZIEL_WERTE][2], uint8_t *mit,
                     int *grenze);
int nk_q_zahl(const char *query, const char *name, int standard, int lo, int hi);
bool nk_q_holen(const char *query, const char *name, char *aus, size_t max);
uint32_t nsp_crc32(uint32_t crc, const void *d, size_t n);
typedef void (*nsp_satz_fn)(n_kern_t *k, uint8_t typ, uint8_t version, const uint8_t *p, uint32_t len, void *ctx);
bool nsp_satz_schreiben(n_kern_t *k, int art, uint8_t typ, uint8_t version, const uint8_t *p, uint32_t len);
int nsp_bereich_laden(n_kern_t *k, int art, nsp_satz_fn f, void *ctx);   // Anzahl gültiger Sätze

void nl_init(nl_t *l);
void nl_frei(nl_t *l);
void nl_neu_beginnen(nl_t *l);
void nl_quelle_gewechselt(nl_t *l);   // Laufendes vergessen; Bezüge, Aufheizungen, Tage und Zähler bleiben
void nl_schritt(n_kern_t *k, int64_t ms, const n_wert_t *eingang, const char *verbindung, n_wert_t *aus);
void nl_noch_min(uint8_t *min, int64_t *hoch_seit_ms, int32_t rest_s, int64_t ms);
int nl_erwartet_s(const nl_t *l, bool kalt);    // < 0 = None
int nl_letzte_s(const nl_t *l);
void nl_warmhalten(const nl_t *l, double *w, double *pulse, double *anteil);  // NAN = None
void nl_tageswerte_json(const nl_t *l, const char *datum, double dosis, n_json_t *j, const bool *bindung_ok);
const nl_tag_t *nl_tag_suchen(const nl_t *l, const char *datum);
void nl_tage_nachrechnen(nl_t *l, int64_t jetzt_ms);   // Tageszähler mindestens wie in der Bezugsliste
void nl_bezug_json(const nl_bezug_t *b, n_json_t *j, bool kurve);
void nl_letzter_bezug_json(const nl_t *l, n_json_t *j);
void nl_letzte_bezuege_json(const nl_t *l, n_json_t *j);   // Wert bezug.letzte
const nl_bezug_t *nl_letzter_bezug(const nl_t *l);         // neuester außer Geste, NULL = keiner
void nl_aufheizung_json(const nl_aufheizung_t *a, n_json_t *j, bool laufend);
const nl_bezug_t *nl_bezug_nr(const nl_t *l, int i);           // 0 = neuester
const nl_aufheizung_t *nl_aufheizung_nr(const nl_t *l, int i); // 0 = neueste
const char *nl_klasse_text(uint8_t k);
const char *nl_bewertung_text(uint8_t b);

// n_absichten.c
bool na_grundsaetzlich(n_kern_t *k, int art, const char *quelle, char *grund, size_t max);
int na_weg_bauen(const n_kern_t *k, const nv_absicht_t *a, const n_wert_t *wert, n_weg_t *w);
bool na_verfuegbarkeit(n_kern_t *k, int art, const char *quelle, const char *zustand, char *grund, size_t max);
bool na_fern_ein_erlaubt(n_kern_t *k, const char *quelle, char *grund, size_t max);
bool na_wert_pruefen(const nv_absicht_t *a, const n_wert_t *wert, bool fehlt, char *grund, size_t max);
// Was die Maschine gerade annimmt: Bereich der Absicht, enger durch Rockets Tasten oder durch die Grenzen, die die Hauptplatine meldet
bool na_bereich(const n_kern_t *k, int art, double *lo, double *hi);
bool na_grenze_pruefen(const n_kern_t *k, int art, const n_wert_t *wert, char *grund, size_t max);
na_eintrag_t *na_neu(n_kern_t *k, int64_t ms, int art, const n_wert_t *wert, const char *quelle);
void na_pruefen(n_kern_t *k, int64_t ms);
bool na_scheitern(n_kern_t *k, uint16_t id, const char *grund);   // wie n_kern_absicht_scheitern, mitten im Schritt
void na_alle_scheitern(n_kern_t *k, const char *grund);   // alle ausstehenden Absichten beenden (Tastenfolgen brechen ab)
void na_laufend_json(n_kern_t *k, int64_t ms, n_json_t *j);
void na_eintrag_json(const n_kern_t *k, const na_eintrag_t *e, n_json_t *j);
const na_eintrag_t *na_finden(const n_kern_t *k, long id);
void na_sicht_json(n_kern_t *k, const char *quelle, n_json_t *j);

// n_matter.c
bool nm_lage(n_kern_t *k, const nv_endpunkt_t *e, char *grund, size_t max);
void nm_info_json(n_kern_t *k, n_json_t *j);
void nm_kurz_json(n_kern_t *k, n_json_t *j);

// n_zeit.c
void nz_lokal(int64_t ms, struct tm *tm);
void nz_iso_lokal(int64_t ms, char *aus, size_t max);
void nz_iso_zone(int64_t ms, char *aus, size_t max);
long nz_versatz_s(int64_t ms);                    // Ortszeit minus UTC, samt Sommerzeit
void nz_datum(int64_t ms, char *aus, size_t max);
int64_t nz_ms_aus_lokal(int j, int mo, int t, int h, int mi, int s);
int64_t nz_tage_civil(int j, int mo, int t);       // Tage seit 1970-01-01 (naiv)
bool nz_datum_gueltig(int j, int mo, int t);
bool nz_iso_lesen(const char *s, int64_t *ms);     // wie datetime.fromisoformat
bool nz_datum_lesen(const char *s, int *j, int *mo, int *t);
void nz_dauer_text(double s, char *aus, size_t max);

// n_api.c
struct cJSON;
// kern.py absicht(): 202 angenommen (eintrag), sonst 400/409/503 mit Grund und Code
int nk_absicht(n_kern_t *k, const char *art, const n_wert_t *wert, const char *quelle, char *grund, size_t gmax,
               const char **code, const na_eintrag_t **eintrag);
bool np_plaene_pruefen(const struct cJSON *liste, np_plan_t *aus, uint8_t *anzahl, char *fehler, size_t fmax);
void np_plaene_ausfuehren(n_kern_t *k, int64_t ms);
const char *np_fenster_jetzt(n_kern_t *k, int64_t ms);   // NULL | "bereit" | "abgesenkt"
void np_naechster_rechnen(n_kern_t *k, int64_t ms);      // k->plan_naechster (Wert plan.naechster)
void np_naechster_json(const n_kern_t *k, n_json_t *j);

// n_auto.c (Wartung, Boot-Schutz, Standby in Stufen)
void nau_werte(n_kern_t *k, int64_t ms, n_wert_t *abgel);
void nau_meldungen_json(n_kern_t *k, n_json_t *j, int rang);
bool nau_speichern_noetig(n_kern_t *k);
void nau_daten_json(n_kern_t *k, n_json_t *j);
void nau_laden(n_kern_t *k, const struct cJSON *d);
void nau_zeitsprung(n_kern_t *k, int64_t d);
void nau_wartung_erledigt(n_kern_t *k, const char *art, int64_t ms, const char *quelle);
void nau_wartung_json(n_kern_t *k, n_json_t *j);
int nau_monate_voll(int64_t von_ms, int64_t bis_ms);   // volle Kalendermonate, gleiche Rechnung wie „fällig“
void nau_bootschutz_zuruecksetzen(n_kern_t *k, const char *quelle);
void nau_bootschutz_json(n_kern_t *k, n_json_t *j);
bool nau_frei(n_kern_t *k, char *grund, size_t max);
void nau_leerlauf_schritt(n_kern_t *k, int64_t ms);   // nach np_plaene_ausfuehren (kern.py _automatik)
void nau_lokal_erkennen(n_kern_t *k);                 // nach zusammensetzen (kern.py _lokal_erkennen)
void nau_leerlauf_neustart(n_kern_t *k);
void nau_normal_vergessen(n_kern_t *k);               // gemerkte normale Sollwerte weg (gehören zur anderen Software)
void nau_lokal_melden(n_kern_t *k);                   // lokale Bedienung (Absicht der Quelle lokal, Berührung am eigenen Display)
bool nau_gesenkt(const n_kern_t *k);                  // Absenkung wirkt gerade: „Ein“ weckt daraus (kern.py)
void nau_beruehrt(n_kern_t *k);                       // Tipp am großen Display: weckt aus der Absenkung, sonst zählt die Frist neu
void nau_normal_setzen(n_kern_t *k, int kessel, double soll);   // am Mainboard-Display gewählter Sollwert (0 Kaffee, 1 Dampf)
void nau_leerlauf_json(n_kern_t *k, n_json_t *j);

// Hilfen
size_t n_utf8_kuerzen(char *s, size_t zeichen);    // kürzt auf höchstens n Zeichen (nicht Bytes)
void n_kopieren(char *ziel, size_t max, const char *quelle);
void n_anhaengen(char *ziel, size_t max, const char *teil);
