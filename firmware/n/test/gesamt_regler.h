// Eigene Software der Originalplatine für den Gesamttest: der echte Regelkern (firmware/original/kern) am Zwei-Kessel-Modell
// samt EEPROM (firmware/original/test/sim.c). Eigene Übersetzungseinheit, weil Kern und Prüfstand kurze globale Namen haben.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void regler_neu(double t_kaffee, double t_dampf);    // Maschine mit diesem Wasser, Kennlinie belegt, erster Start
void regler_neustart(void);                          // Netz aus und wieder an: EEPROM und Kessel bleiben
void regler_rein(const uint8_t *d, size_t n);        // Bytes von N
size_t regler_takt(uint8_t *aus, size_t max);        // 10 ms, liefert die gesendeten Bytes
double regler_ist(int kessel);                       // was der Regler misst, °C (0 Kaffee, 1 Dampf)
double regler_soll(int kessel);                      // eingestellter Sollwert, °C
bool regler_standby(void);
bool regler_bereit(void);
bool regler_eco(void);                               // Einstellung ECO
bool regler_last(void);                              // irgendeine Last an
void regler_hebel(bool oben);
// Für die Einrichtung (api_platine_test.c)
void regler_neu_frisch(double t_kaffee, double t_dampf);   // wie ab Werk: ohne Freigabe
void regler_fuehler_tausch(bool getauscht);
void regler_heizung_defekt(int kessel, bool defekt);
void regler_kalt(int kessel, double t);                      // abgekühlt
// Kessel wie am 23.12.2026 an der Maschine gemessen: Heiztempo in K/s bei voller Leistung, Wärme kommt nach etwa verzug s an
void regler_kessel(int kessel, double tempo, double verzug, double halten);
void regler_durchfluss(double ml_s);
uint8_t regler_ausgaenge(void);                             // Stellglieder, OR_A_*
// Bedienen am Display des Mainboards: dieselben zwei Wege in den Kern, die auch sein Displayteil nimmt. Rückgabe rr_ergebnis_t
int regler_einst(uint16_t schluessel, int32_t wert);
int32_t regler_einst_lesen(uint16_t schluessel);
int regler_befehl(uint8_t befehl, int32_t arg);
bool regler_dampf_an(void);
void regler_fuehler_ab(bool ab);                     // Fühler des Kaffeekessels abgezogen
bool regler_stoerung(void);
const char *regler_sauber(void);                     // NULL = keine Invariante verletzt, sonst was

// ------------------------------------------------------------------ Neue Verdrahtung: Display an CN5, ESP an CN4 (gesamt_platine.c)
// Was in diesem Takt wirklich war: Ausgänge, wie sie an die Pins gehen, und die Maschine (Modell), dazu der Zustand des Kerns.
typedef struct {
    uint32_t ms;             // Laufzeit des Mainboards
    uint8_t aus;             // Bits 0 bis 7: Pumpe, EV.C, EV.R, EV.TAN, SSR Kaffee, SSR Dampf, Lampe, Triac
    bool hebel;
    uint8_t sonde;           // was der Kern in diesem Takt an der Kesselsonde misst, rr_sonde_t
    double wasser[2], fuehler[2], pegel, pegel_voll;
    int16_t t[2];            // gemessen, 0,01 °C, RR_T_UNGUELTIG = keine
    bool t_ok[2];
    uint8_t zustand;         // rr_zustand_t
    uint32_t verriegelt, aktiv;
    bool betrieb, bezug, start_fertig;
    uint16_t bezug_ds;
    int16_t soll[2];         // Einstellung, 0,01 °C
    int16_t bezug_max_s, pumpe_max_s, pumpe_fenster_s, fuellzeit_max_s;
    bool eco, dampf_an, kennlinie, tank;
    bool anzeige_lebt;       // der Kern hört das Display
    long ee_schreib;         // geschriebene Wörter im EEPROM
    uint8_t neustart;        // or_neustart_noetig()
    bool ende;               // Neustart oder Lader verlangt, der Kern bringt noch zu Ende (or_ende, höchstens 4 s)
    long wd_fehlt;           // Takte ohne Freigabe des Watchdogs
    const char *inv;         // verletzte Prüfung des Prüfstands (sim.c), NULL = keine
    long rahmen_falsch;
} gr_lage_t;
void regler_lage(gr_lage_t *l);

void regler_haken(void (*takt)(void));   // Gegenüber an CN5, wird in jedem Takt nach dem Kern gerufen
int regler_anz_holen(void);              // nächstes Byte des Kerns zum Display, -1 = keines
void regler_anz_geben(uint8_t b);        // Byte vom Display
void regler_stromlos(void);              // ein Takt ohne laufenden Kern: Ausgänge aus, die Maschine kühlt weiter
void regler_starten(uint8_t ursache);    // Start mit dieser Resetursache, Laufzeit bei 0. EEPROM und Kessel bleiben
// Ursache eines Fehlers in der Maschine herstellen oder beseitigen. art wählt die Spielart. false = auf dieser Platine nicht möglich
bool regler_ursache(int fehler, int art, bool an);
int regler_ursache_arten(int fehler);    // Zahl der Spielarten, 0 = nicht möglich
void regler_dampfhahn(bool offen);
void regler_pegel(double liter);
void regler_dampf(double g_s);                       // Dampfentnahme bei 122 °C
void regler_ventil_haengt(double ml_s);              // Füllventil schließt nicht: So viel läuft mit jeder Pumpe in den Dampfkessel, 0 = dicht
void regler_sonde_nass(bool an);                     // Kesselsonde meldet immer nass
void regler_wasser(double t_kaffee, double t_dampf, double pegel);   // Kessel sofort in diesen Stand
void regler_werkszustand(void);                                      // EEPROM leer, wie nach dem ersten Aufspielen (vor regler_starten)
void regler_vertauscht(bool fuehler, bool ssr);                      // CN1/CN2 bzw. CN7/CN8 falsch gesteckt. regler_neu() steckt richtig
void regler_ee_muell(void (*zufall)(uint8_t *p, int n));             // fremder Inhalt im EEPROM
void regler_waechter_aus(uint32_t maske);    // Gegenprobe: Wächter abgeschaltet (OR_WACHT)
void regler_waechter_aus2(uint32_t maske);
void regler_einlass_aus(bool an);            // Gegenprobe: Einlassventil fällt aus der Ansteuerung
void regler_programm(uint16_t version, uint32_t crc);
