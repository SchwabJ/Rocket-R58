// Geräte der Ersatzplatine: Unterbodenlicht (X20, WS2812), Summer (BZ1), Mini-Display (Original-OLED an CN9).
// Plattformunabhängig (läuft auch am Mac im Host-Test). Die Hardware steckt in main/geraete.c.
//
// Aufruf: Alles unter der Kern-Sperre (np_sperren), auch n_geraete_signal, n_geraete_mini_rein und
// n_geraete_mitschnitt_json. Zustand liegt in Modul-Variablen (eine Platine, ein Satz Geräte); n_geraete_zuruecksetzen()
// setzt ihn für Tests zurück.
//
// Regeln (protokoll.yaml, Präfix licht., summer., mini.; Nacht = anzeige.nacht_von/bis):
//   Quellen der festen Werte: Stromgrenze (Kurve IRM-20-5, Q1c) und §27.14 (Grundlast 1,70 A), Summer
//   Datenblatt XHXDZ-8530-5V (Q35: 2700 Hz bei Vo-p = 1/2 duty), WS2812-Strom 60 mA je LED bei Vollweiß (§27.6, Vorgabe).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_json.h"
#include "n_kern.h"

#ifdef __cplusplus
extern "C" {
#endif

// ------------------------------------------------------------------ Signale (für den Summer)
// Feste Zahlen: Wer n_geraete_signal ruft, kompiliert gegen diese Werte.
enum {
    NG_SIG_BEREIT = 1,        // Maschine ist bereit
    NG_SIG_ZIEL_ERREICHT = 2, // Bezug: Zielgewicht erreicht
    NG_SIG_BEZUG_ENDE = 3,    // Bezug beendet
    NG_SIG_FEHLER = 4,        // Fehler
    NG_SIG_ERINNERUNG = 5,    // Erinnerung (Wartung, Hinweis)
    NG_SIG_TASTE = 6,         // Tastenklick
};
#define NG_SIG_ANZAHL 7       // Arten 1…6, 0 ungültig

// Meldet ein Ereignis an den Summer. Wirkt nur über die Regeln summer.* (Modus, Lautstärke, Nachtruhe, Ton je Art).
// Nicht blockierend: legt die Art in eine kleine Warteschlange, die n_geraete_schritt abspielt. Ungültige Arten ignoriert.
void n_geraete_signal(n_kern_t *k, int art);

// ------------------------------------------------------------------ Maschinenzustand (für die Zustands-LED vorn)
enum {
    NG_M_KEINE = 0,        // kein frischer STATUS vom Regelrechner
    NG_M_STANDBY,          // Standby (Licht aus)
    NG_M_AUFHEIZEN,        // Aufheizen oder Füllen
    NG_M_BEREIT,           // bereit (auch ECO)
    NG_M_BEZUG,            // Bezug, Spülen, Entkalken
    NG_M_FEHLER,           // Fehler (Zustand Fehler oder Fehlernummer > 0)
    NG_M_EINRICHTUNG,      // Start, Selbsttest, Einrichtung, Service
};
// Gröbster Zustand der Maschine aus dem STATUS (unter der Kern-Sperre)
int n_geraete_maschine(const n_kern_t *k);

// ------------------------------------------------------------------ Takt und Ausgabe
#define NG_MINI_AUS_MAX 64

typedef struct {
    // Unterboden: eine Farbe für alle anzahl LEDs (0…255 je Kanal, nach Stromgrenze und Helligkeit schon eingerechnet)
    uint8_t licht_r, licht_g, licht_b;
    uint8_t licht_anzahl;       // LEDs mit dieser Farbe (1…25); die übrigen Pixel des 25er-Streifens bleiben schwarz
    bool licht_neu;             // Farbe oder Anzahl hat sich seit dem letzten Aufruf geändert: Streifen neu senden
    // Summer: Ton an/aus und Tastgrad in Promille der Periode (0…500, 500 = 1/2 duty = Höchstpegel); Frequenz fest
    bool ton_an;
    uint16_t ton_duty_promille;
    // Mini-Display
    uint32_t mini_baud;         // gewünschte Baudrate (Regel mini.baud)
    bool mini_mitschnitt;       // Regel mini.mitschnitt
    size_t mini_n;              // zu sendende Bytes (nur mit gewähltem Protokoll, sonst immer 0)
    uint8_t mini_bytes[NG_MINI_AUS_MAX];
} ng_aus_t;

#define NG_TON_HZ 2700u         // Resonanzfrequenz BZ1 (Datenblatt XHXDZ-8530-5V, Q35)

// Alle 20 ms (Regeln werden nur alle 250 ms neu gelesen). ms = Laufzeit in ms (monoton), zeit_gueltig = Uhr per NTP
// gestellt (sonst gilt Tag). Füllt *aus komplett. Ohne Regelrechner-Status (Kern ohne n_regel) bleibt alles aus.
void n_geraete_schritt(n_kern_t *k, int64_t ms, bool zeit_gueltig, ng_aus_t *aus);

// Für Tests: Zustand der Geräte zurücksetzen
void n_geraete_zuruecksetzen(void);

// Zustand der Geräte als JSON-Objekt (Strom, Grenze, Temperatur, Mitschnitt-Zähler) für /api/v1/system o. ä.
void n_geraete_status_json(n_kern_t *k, n_json_t *j);

// ------------------------------------------------------------------ Mini-Display: Mitschnitt
// Empfangene Bytes des Original-OLEDs (UART2, GPIO16 RX) mit Zeitstempel in einem Ringpuffer (feste Größe, kein Heap).
// Das Protokoll ist unbekannt: das ist nur zum Aufzeichnen.
#define NG_MITSCHNITT_DATEN 24      // Bytes je Eintrag
#define NG_MITSCHNITT_EINTRAEGE 128

// Die UART-Aufgabe ruft das mit jedem gelesenen Block (unter der Kern-Sperre). t_ms = Laufzeit in ms.
void n_geraete_mini_rein(int64_t t_ms, const uint8_t *daten, size_t n);
// Fehlerereignisse der UART: 0 Rahmenfehler, 1 Paritätsfehler, 2 Break, 3 Überlauf (FIFO oder Puffer)
void n_geraete_mini_fehler(int art);
void n_geraete_mitschnitt_loeschen(void);

// Für die REST-Schnittstelle (Kern-API ruft das unter der Sperre, z. B. GET /api/v1/mini/mitschnitt?ab=<nr>&max=<n>):
// schreibt ein JSON-Objekt
//   {"baud": n, "protokoll": "keins", "unbelegt": true, "bytes_gesamt": n, "eintraege_gesamt": n, "verloren": n,
//    "fehler": {"rahmen": n, "paritaet": n, "break": n, "ueberlauf": n}, "naechste": nr,
//    "eintraege": [{"nr": n, "ms": t, "hex": "0A1B…"}, …]}
// Einträge mit nr >= ab (ab = 0: ab dem ältesten noch vorhandenen), höchstens max (0 = 64). „naechste“ = ab für den nächsten Aufruf.
void n_geraete_mitschnitt_json(n_kern_t *k, n_json_t *j, uint32_t ab, uint32_t max);

// ------------------------------------------------------------------ Mini-Display: Ausgabeschicht
// Austauschbares Protokoll. Heute gibt es keins (Protokoll unbekannt): nichts wird gesendet. Ein Protokoll trägt sich in
// die Tabelle in n_geraete.c ein und wird mit der Regel mini.protokoll (Wert = name, zusätzlich in protokoll.yaml unter
// werte) gewählt.
typedef struct {
    bool dunkel;                // Standby oder Netzschalter aus
    bool nacht;
    int zustand;                // rr_zustand_t des Regelrechners
    bool bezug_laeuft;
    float bezug_dauer_s;
    int helligkeit_prozent;     // mini.helligkeit_tag bzw. _nacht
} ng_mini_lage_t;

typedef struct {
    const char *name;
    // Schreibt die Bytes für diese Lage nach aus (höchstens max), Rückgabe Länge; 0 = nichts zu senden
    size_t (*kodieren)(const ng_mini_lage_t *lage, uint8_t *aus, size_t max);
} ng_mini_protokoll_t;

// p == NULL: nichts senden (kein Protokoll gewählt). Sonst höchstens max Bytes von p->kodieren.
size_t ng_mini_ausgabe(const ng_mini_protokoll_t *p, const ng_mini_lage_t *lage, uint8_t *aus, size_t max);

// ------------------------------------------------------------------ Reine Rechnungen (auch für Tests)
// Netzteil IRM-20-5: verfügbarer Strom in mA bei t °C (Kurve Q1c: 4,0 A bis 45 °C, −0,08 A/K bis 70 °C, −0,12 A/K danach)
int ng_netzteil_ma(float t_c);
// Grenze Unterboden in mA: min(1400; I_PS(t) − grundlast_ma − servo_ma), nie unter 0
int ng_licht_grenze_ma(float t_c, int grundlast_ma, int servo_ma);
// Geschätzter Strom eines Streifens: anzahl × (r+g+b)/255 × 20 mA (60 mA je LED bei Vollweiß)
int ng_licht_strom_ma(uint8_t r, uint8_t g, uint8_t b, int anzahl);
// Skaliert (r,g,b) so weit herunter, dass ng_licht_strom_ma ≤ grenze_ma. Rückgabe false, wenn dabei alles auf 0 fällt.
bool ng_licht_begrenzen(uint8_t *r, uint8_t *g, uint8_t *b, int anzahl, int grenze_ma);

typedef struct {
    int modus;                  // 0 aus, 1 fest, 2 zustand
    uint8_t r, g, b;
    int helligkeit_prozent;     // Tag oder Nacht schon gewählt
    int bezug_plus;
} ng_licht_einst_t;

typedef struct {
    int zustand;                // rr_zustand_t
    bool fehler;                // Fehler aktiv (verriegelt oder Zustand Fehler)
    bool dunkel;                // Standby oder Netzschalter aus
    bool heiss;                 // F16 oder Temperatur unbekannt: Licht aus
} ng_licht_lage_t;

// Farbe ohne Stromgrenze für den Zeitpunkt ms (Pulsieren, Blinken)
void ng_licht_farbe(const ng_licht_einst_t *e, const ng_licht_lage_t *l, int64_t ms, uint8_t *r, uint8_t *g, uint8_t *b);

// Tonfolgen (nur Rhythmus, die Frequenz ist fest): Dauer abwechselnd Ton, Pause, Ton, … in ms, Ende mit 0
const uint16_t *ng_tonfolge(int art);
int ng_signal_prioritaet(int art);   // höher = wichtiger (Fehler 4 … Taste 1), 0 = ungültig

#ifdef __cplusplus
}
#endif
