// Regelkern des Regelrechners: Zustandsmaschine, Regelung, Wächter, Lastverteilung, Einrichtung.
// Plattformneutral: kein Registerzugriff. Die HAL (bzw. der Host-Test) ruft rk_takt() alle 10 ms mit den
// aufbereiteten Messwerten auf und schreibt die Sollausgänge auf die Pins. Entwurf §6 und §9.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "rk_einst.h"
#include "rk_pid.h"
#include "rr_protokoll.h"

#define RK_TAKT_MS 10
#define RK_EREIGNIS_MAX 16

// Netzseite: Bits in rk_eingang_t.netz_flanken (fallende Flanke am Optokoppler seit dem letzten Takt, pins.md)
#define RK_NETZ_SCHALTER 0x01u   // NETZSCHALTER (PF0): Originalschalter der Maschine
#define RK_NETZ_RUECK 0x02u      // HR_RUECK (PF1): L hinter dem Hauptrelais führt Spannung

// ------------------------------------------------------------------ Eingänge (alle 10 ms)
typedef struct {
    float r_ntc[3];             // Ohm (Kaffee, Dampf, NTC 3); < 0 kurz (< 1 %), ≥ 1e8 offen (> 98 %)
    float t_platine;            // °C aus dem Platinen-NTC (bekannte Kennlinie), < -100 = ungültig
    uint16_t sonde_hub[2];      // Hub Kessel/Tank in 0,01 %, RR_U16_UNGUELTIG = keine Messung
    bool sonde_neu;             // neues Sondenergebnis (alle 100 ms)
    uint16_t leck_roh;          // Lecksensor als ADC-Rohwert (16 Bit); der Kern bildet daraus mit leck_trocken die Promille
    uint16_t leck_promille;     // vom Kern berechnet (leck_roh relativ zu leck_trocken), die HAL setzt es nicht
    bool leck_neu;              // neue Leckmessung (alle 2 s)
    uint16_t druck_mv[3];       // Sensorspannung vor dem Teiler
    uint16_t v5_mv;             // 5-V-Sensorbezug
    uint16_t vdda_mv;
    uint16_t i_maschine_ma;     // Gesamtstrom der Maschine (U14, ohne Netzteil), Effektivwert im 20-ms-Fenster
    bool strom_ok;              // Stromsensor plausibel (Gleichanteil um V5/2); sonst gilt i_maschine_ma nicht
    uint16_t strom_mitte_mv;    // Gleichanteil am ADC-Pin von U14 (nur Anzeige)
    uint8_t netz_flanken;       // Bits RK_NETZ_*: fallende Flanke seit dem letzten Takt (Abtastung 1 kHz in der HAL)
    uint8_t netz_mehrere;       // Bits RK_NETZ_*: zwei oder mehr fallende Flanken seit dem letzten Takt
    uint16_t netz_flanke_ms[2]; // abgetastete ms von der letzten Flanke bis zum Lesen (0 Schalter, 1 Rücklesen; nur mit Bit)
    uint16_t netz_abtast_ms;    // so viele ms wurden seit dem letzten Takt abgetastet (0 = Abtastung stand, z. B. Flash)
    uint16_t frei_mv;           // 5V_FREI zurückgelesen
    bool hebel_roh;             // Rohpegel des Hebeleingangs (entprellt, high = true), ohne Polarität
    bool hebel;                 // vom Kern berechnet aus hebel_roh und hebel_oben_pegel (unbekannt = unten), die HAL setzt es nicht
    bool fuse_ext_fehler, fuse_licht_fehler;
    uint32_t fluss_impulse;
    int32_t waage_roh;          // INT32_MIN = keine Waage
    bool flash_aktiv;           // HAL schreibt gerade den Flash (F15 „fehlt“ ausblenden)
} rk_eingang_t;

// ------------------------------------------------------------------ Ausgänge (alle 10 ms neu)
typedef struct {
    uint8_t bits;               // Bits rr_ausgang_t (ohne Lebenszeichen)
    bool lebenszeichen;         // Lebenszeichen darf takten (die Hauptschleife taktet nur bei frischem Wächterlauf)
    bool hauptrelais;           // Hauptrelais K6 ansteuern (PC12); die Spulen hängen zusätzlich an 5V_FREI
    bool status_led;
    // Steuerausgang Pumpe (PC8, J11 Pol 3) in ‰ (0..1000). -1 = kein Signal, Pin fest low: Modus „aus“, Standby, Fehler, ohne
    // Lastenfreigabe (Hauptrelais nicht bestätigt) und ungültige Servo-Grenzen. 0 = Signal mit 0 %-Wert (Modus 2: Mindestpuls).
    int16_t pumpe_pwm;
    bool speichern;             // Einstellungen jetzt speichern (nur gesetzt, wenn Pumpe und Ventile aus sind)
    bool bootloader;            // Marke setzen und Software-Reset (HAL)
    bool neustart;              // Software-Reset (HAL)
} rk_ausgang_t;

// ------------------------------------------------------------------ Start
typedef struct {
    bool bild_ok;               // CRC des Abbilds geprüft
    uint8_t reset_ursache;      // wie rr_hallo_antwort_t
    int einst_ergebnis;         // rk_einst_laden(): 0 ok, 1 keins, 2 ersetzt
} rk_start_t;

// ------------------------------------------------------------------ interner Zustand
typedef struct {
    float r_puffer[5];
    int r_n;
    float r_gefiltert;          // Ohm nach Median und IIR
    bool gueltig;
    uint32_t ungueltig_seit;
    float t;                    // °C, nur mit Kennlinie
    bool t_gueltig;
    float t_hist[21];           // alle 100 ms, für Anstiegsraten
    int hist_n, hist_pos;
} rk_fuehler_t;

typedef struct {
    rk_pid_t pid;
    float stell;                // 0..100 %
    int an_schritte;            // im aktuellen 1-s-Fenster
    bool ssr;                   // Ist im aktuellen 10-ms-Schritt
    uint32_t hoch_seit;         // Stellgröße ≥ 80 % seit (F06/F07)
    float hoch_t0;
    uint32_t schnell_seit;      // Anstieg zu schnell (F08/F09)
    uint32_t aus_seit;          // Stellgröße 0 seit (F10/F11)
    uint32_t steigt_seit;
} rk_kessel_t;

// Vorgabe eines Einrichtungsschritts bzw. der Selbstabstimmung für einen 100-ms-Lauf
typedef struct {
    bool aktiv[2];        // Kessel wird vom Schritt gesteuert
    float soll[2];        // °C, wenn regeln
    bool regeln[2];       // PID auf soll; sonst fester Wert stell[]
    float stell[2];       // %
    float grenze[2];      // höchste Stellgröße
    bool fuellen;         // Schritt braucht einen gefüllten Dampfkessel
    bool pumpe_hebel;     // Hebel darf die Pumpe schalten
    float tmax_dampf;     // Schutzgrenze für diesen Schritt (heißeste Kennlinie beim Sieden)
    float t_dampf_schutz; // Temperatur für den Schutz (heißeste Kennlinie), < -100 = normal
} rk_vorgabe_t;

typedef struct {
    uint8_t zustand;
    uint8_t zustand_vor_bezug;
    uint32_t zustand_seit;
    rk_einst_t einst;
    rk_fuehler_t ntc[3];
    rk_kessel_t kessel[2];      // 0 Kaffee, 1 Dampf
    uint32_t jetzt;
    uint32_t takt;              // Anzahl 10-ms-Läufe
    int fenster_pos;

    // Selbsttest
    int st_phase;
    uint32_t st_seit;
    bool selbsttest_ok;
    bool bild_ok;

    // Fehler
    uint32_t fehler_aktiv, fehler_verriegelt;
    uint32_t f15_seit;
    uint32_t flash_ende;
    bool lebenszeichen;
    uint32_t lz_wechsel;

    // Wasser
    uint8_t sonde[2];
    uint8_t sonde_letzt[2];
    int sonde_gleich[2];
    uint32_t sonde_zeit[2];
    uint8_t leck;
    bool fuellt;
    uint32_t fuell_start, fuell_dauer_ms;
    uint32_t trocken_seit;
    uint32_t nass_seit;
    bool je_gefuellt;

    // Bezug, Pumpe
    bool hebel_alt;
    bool bezug;
    uint32_t bezug_start, bezug_ms;
    uint32_t fluss_start;
    int32_t waage_tara;
    bool bezug_gesperrt;        // Höchstdauer erreicht, bis Hebel unten
    uint16_t pumpe_eimer[180];  // Pumpenlauf je 10 s im Schonungsfenster (in 10 ms)
    int eimer_pos;
    uint32_t eimer_zeit;
    bool pumpe_pause;
    uint32_t letzte_aktivitaet;
    bool bezug_stopp;           // BEZUG_STOP erhalten: bezug_ms steht, Pumpe bleibt bis Hebel unten aus
    float pwm_ist;              // Steuerwert der Pumpe in % nach der Rampe
    bool pwm_pi;                // Druckregelung läuft (Sensor gültig, Hauptphase des Bezugs)
    rk_pid_t pwm_pid;           // PI auf den Solldruck (kd = 0), Ausgang %
    int16_t pwm_pm;             // zuletzt ausgegebener Wert in ‰, -1 = kein Signal

    // Abläufe
    int ablauf_zyklus;
    bool ablauf_an;
    uint32_t ablauf_seit;
    uint8_t service_aus;        // manuelle Ausgänge (Bits)
    uint32_t service_seit[RR_A_ANZAHL];

    // Strom
    float grundlast_ma;
    uint32_t ueber_seit;
    bool stromgrenze;
    bool dampf_gebremst;      // Dampf-PID durch den Kaffeekessel begrenzt und an der Grenze
    uint32_t schutz_seit;     // Einrichtung: geschätzte Dampftemperatur über der Schutzgrenze seit
    uint16_t i_vorher;
    int lern_kessel;            // -1 keiner, sonst Kessel, der gerade allein zugeschaltet hat
    int lern_takte;
    uint32_t klebt_seit;

    // Netzseite: Netzschalter, Hauptrelais, Rücklesen
    uint16_t netz_alter[2];     // abgetastete ms seit der letzten bestätigten Flanke (Kette ≥ 3; 0 Schalter, 1 Rücklesen)
    uint16_t netz_anker[2];     // abgetastete ms seit der Ankerflanke der Kette (letzte angenommene Flanke)
    uint8_t netz_kette[2];      // Flanken im Netzrhythmus in Folge (0 = keine Kette, höchstens NETZ_KETTE)
    uint8_t netz_frueh[2];      // zu frühe Flanken seit der Ankerflanke (eine zählt nicht, die zweite beginnt die Kette neu)
    uint8_t netz_neu;           // Bits RK_NETZ_*: in diesem Takt eine Flanke angenommen (Kette weiter oder neu)
    bool netz_stand_vorher;     // im letzten Takt nicht abgetastet: die erste Flanke danach hat keine gültige Lage
    uint32_t netz_abtast_zeit;  // zuletzt abgetastet (Zeitstempel)
    bool schalter;              // Netzschalter ein (entprellt)
    bool schalter_start;        // Einschalten erkannt, Start steht aus (wird im Standby ausgeführt)
    bool schalter_kein_start;   // nach einem Neustart ohne Netz-Einschalten: Schalter „schon ein“ ist kein Einschalten
    bool hr_ist;                // Rücklesen: Spannung hinter dem Hauptrelais
    uint8_t hr_phase;           // RK_HR_*
    uint32_t hr_seit;           // Phase seit
    uint32_t hr_aus_seit;       // Hauptrelais nicht mehr angesteuert seit (0 = noch nie)
    uint32_t hr_weg_seit;       // Rücklesen fehlt bei angezogenem Hauptrelais seit
    uint8_t hr_zieh_kette;      // Flanken im Rhythmus am Rücklesen, alle in der Phase RK_HR_ZIEHT gekommen
    bool hr_klebt_aktiv;        // F27: Spannung hinter dem nicht angesteuerten Hauptrelais
    uint32_t strom_ohne_hr_seit;   // F17: Strom bei offenem Hauptrelais seit

    // Verbindung
    uint32_t letzter_rahmen;
    bool verbindung;

    // Einrichtung
    uint8_t es_schritt;
    int es_phase;
    uint32_t es_seit;
    bool kalt_ok;
    float r_kalt[2], t_kalt;
    float r_hist[7];            // Siedeplateau: R je 10 s über 60 s
    int r_hist_n;
    uint32_t r_hist_zeit;
    float es_mess[4];
    int es_n;
    bool vorlaeufig;            // Kennlinie aus dem Sieden, Manometer steht aus
    // Selbstabstimmung
    int at_kessel;              // -1 aus
    bool at_hoch;
    int at_umschalt;
    uint32_t at_zeit[8];
    float at_min, at_max;
    float at_amp_summe, at_per_summe;
    int at_messungen;

    // Speichern, HAL-Aufträge
    bool speichern_angefordert;
    bool ausgang_neustart, ausgang_bootloader;

    // Merker der Läufe
    rk_vorgabe_t vorgabe;
    bool fuellt_offen;          // Füllventil soll offen sein (aus dem letzten 100-ms-Lauf)
    uint32_t leck_zeit;
    bool leck_meldung;          // Meldung "Leck nicht scharf" wurde gesendet
    bool hebel_unten_da, hebel_unten_roh;   // Anschlusseinrichtung: Rohpegel bei "Hebel ist unten"
    uint32_t sonde_unbek_seit;
    float ruhe_ma;              // Ruhestrom bei Heizungen, Pumpe und Ventilen aus (SSR-klebt-Erkennung)

    // Ereignisse
    rr_ereignis_t ereignis[RK_EREIGNIS_MAX];
    int ev_lesen, ev_schreiben;

    // für Status
    rk_eingang_t ein;
    uint8_t ausgaenge;
    uint16_t bezug_ml10;
    int32_t waage_cg;
} rk_kern_t;

void rk_init(rk_kern_t *k, const rk_start_t *start, const rk_einst_t *einst);
void rk_takt(rk_kern_t *k, uint32_t jetzt_ms, const rk_eingang_t *ein, rk_ausgang_t *aus);

// Protokollseite (aufgerufen vom Dienst, siehe rk_dienst.h)
uint8_t rk_befehl(rk_kern_t *k, uint8_t befehl, int32_t arg);
uint8_t rk_einst_schreiben(rk_kern_t *k, uint16_t schluessel, int32_t wert);
void rk_rahmen_gesehen(rk_kern_t *k);
void rk_status(const rk_kern_t *k, rr_status_t *s);
void rk_roh(const rk_kern_t *k, rr_roh_t *r);
bool rk_ereignis_holen(rk_kern_t *k, rr_ereignis_t *e);
void rk_gespeichert(rk_kern_t *k, bool ok);   // HAL meldet das Ergebnis des Speicherns

// Phasen des Hauptrelais (rk_kern_t.hr_phase)
enum { RK_HR_AUS = 0, RK_HR_ZIEHT = 1, RK_HR_AN = 2, RK_HR_NACHLAUF = 3 };

// Hilfen (auch für Tests)
bool rk_kennlinie_belegt(const rk_kern_t *k);
bool rk_fehler(const rk_kern_t *k, int nr);   // aktiv oder verriegelt
