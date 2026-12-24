// Nachgebildeter MC9S08PA32A für den Schreiber: BKGD-Leitung auf Flankenebene (Verzögerungen statt Kurvenformen, die
// analoge Leitung prüft der Test des Lesers an derselben Bitebene), BDC mit den Befehlen E4, E1 und C1, Flash-Controller
// mit Laufzeiten, Schutz, Sperre und Fehlerbits. Die Regeln stehen hier noch einmal selbst nach RM Kap. 4, nicht aus dem
// Kern übernommen. Zeit in CPU-Takten des ESP (240 MHz).
#pragma once

#ifndef SIM_MHZ
#define SIM_MHZ 240  // ESP32-S3, der ESP32-C3 läuft mit 160
#endif

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    double takt_hz;                 // Bustakt = BDC-Takt
    double drift;                   // Faktor auf den Takt ab Befehl drift_ab
    uint32_t drift_ab;
    double anstieg;                 // CPU-Takte, bis die losgelassene Leitung über den Pull-up high ist
    uint32_t verzug_aus, verzug_ein, aufwand, phase;
    bool bruecke, ohne_spannung;
    double langsam;                 // Faktor auf die Dauer der Flash-Befehle
    bool schutz_loesbar;            // FPROT/EEPROT lassen sich über BDC lockern (im RM widersprüchlich)
    uint8_t uuid[8];
    // Störungen an der Leitung: Flanke f des n-ten Befehls (1 = erster), so viele Befehle hintereinander
    uint32_t stoer_befehl, stoer_flanke, stoer_anzahl, stoer_dauer;  // Dauer in BDC-Takten
    // Der Chip versteht beim n-ten Schreibbefehl etwas anderes, ohne dass es an der Leitung auffällt
    uint32_t kipp_nr, kipp_wert, kipp_adresse;
    // Flash-Fehler, gezählt nach gestarteten Befehlen der Art
    uint32_t prog_fehler, prog_still, prog_schwach, loesch_fehler, haengt, anzahl;   // anzahl: so viele hintereinander
    uint32_t daneben;               // das n-te Löschen trifft FE00 statt seines Ziels (im RM nicht vorgesehen, nur als Probe)
    // Ende: beim n-ten gestarteten Flash-Befehl, 0 = davor, 1 = mittendrin, 2 = gleich danach
    uint32_t strom_start, strom_phase, esp_start, esp_phase;
    uint32_t strom_befehl, esp_befehl;   // oder beim n-ten BDC-Befehl
    bool strom_ueberall;            // bei jedem gestarteten Befehl in einem Kindprozess ausschalten und sim_probe fragen
    // Nur für ../../bdm_loescher. Aus: Der Schreiber darf nie den ganzen Chip löschen, jeder Versuch ist ein Verstoß.
    // An: Befehl 08 wirkt wie im RM S. 99, dafür zählt Sektorlöschen (0A, 12) als fremder Befehl
    bool loeschbar;
    bool fsec_teils;                // Abbruch beim Löschen: FF7F halb gelöscht statt im schlechtesten Fall 0xFF
    bool fsec_still;                // nach dem Löschen offen, das Register FSEC zeigt es aber nicht (RM S. 99 lässt es offen)
    double vdd;                     // Spannung am Chip, für die Warnstufen in SPMSC1 [DS Tab. 4]
    double vdd_tief;                // so weit bricht sie beim Löschen ein, 0 = gar nicht
    uint32_t register_tot;          // dieses Register nimmt keinen Schreibzugriff an
    uint32_t reset_start;           // beim n-ten gestarteten Flash-Befehl geht der RESET-Pin mittendrin kurz auf low
    bool reset_hart;                // … und zwar so, dass ihn auch SOPT1 nicht abhält
    bool sperre_bleibt;             // Löschen meldet Erfolg, die Sperre fällt trotzdem nicht (im RM nicht vorgesehen, nur als Probe)
    // Nur für ../../bdm_abgleich. An: ICS_C3 und ICS_C4 sind beschreibbar, jeder andere Schreibzugriff zählt als Verstoß
    bool abgleich, kein_lock;
    uint8_t start_c1, start_c2, start_c3, start_c4;  // ICS_C1–C4 nach dem Einschalten im Hintergrundmodus: 04, 20, 80, 00 [RM S. 203, 216–218]
    double trimm_schritt;           // so viel länger wird die Periode je Stufe in C3, das Feinbit wirkt mit fein davon
    double fein, trimm_sprung;      // Zuschlag, solange Bit 4 in C3 steht: Die Kurve ist dort nicht mehr gleichmäßig
    double fll_us, zittern;         // Zeitkonstante der FLL, Streuung der SYNC-Antworten
    bool starr;                     // der Chip antwortet immer in derselben Phase zum ESP: alle SYNC-Antworten gleich lang
    uint32_t sync_falsch;           // diese SYNC-Antwort kommt 10 % zu lang an, „anzahl“ hintereinander
    uint16_t korrigiert;            // Beim Lesen dieser Adresse gleicht der Chip ein einzelnes Bit aus und setzt SFDIF [RM S. 112]
} sim_einstellung_t;

typedef struct {
    // Verstöße des Schreibers, jeder macht einen Test rot
    uint32_t verbotener_befehl, verbotene_adresse, verbotenes_register, gegeneinander, zu_frueh, high_ohne_spannung, ohne_sperre;
    uint32_t letzter_sektor;        // Flash-Befehl mit einer Adresse ab FE00
    uint32_t massenloeschen, einmalfeld, flash_befehl_fremd, doppelt_programmiert, takt_zu_hoch, takt_zu_niedrig;
    uint32_t lesen_im_betrieb, schreiben_im_betrieb, geschrieben_gesperrt, chip_lief;
    // Zähler
    uint32_t befehle, schreibbefehle, starts, loeschungen, programmierungen, abbrueche, syncs;
    uint32_t zugriffsfehler;        // ACCERR oder FPVIOL
    uint32_t eeprom;                // gestartete EEPROM-Befehle
    uint32_t kipp_fe00;             // so oft machte ein gekipptes Bit aus einer geladenen Adresse eine ab FE00
    uint32_t resets;                // Reset bei anliegender Spannung: Der Chip läuft danach, statt im Hintergrundmodus zu stehen
    uint32_t vorprobe_im_fenster;   // Spannungs- oder Pin-Register geschrieben, seit gelöscht wurde
    uint32_t alles;                 // loeschbar: ausgeführte Befehle 08
    uint32_t sync_zu_frueh;         // abgleich: SYNC keine 2 ms nach dem Verstellen, die FLL ist noch unterwegs [DS Tab. 12]
    double dco_max;                 // abgleich: höchster eingestellter DCO-Takt in Hz
    uint32_t proben, proben_schlecht;  // strom_ueberall: so oft ausgeschaltet, so oft war der Chip danach nicht in Ordnung
    uint32_t proben_verloren;       // davon getrennt: so oft ließ er sich danach nicht mehr löschen
} sim_bericht_t;

// Zellen, deren Löschen oder Programmieren abgebrochen wurde (Inhalt nicht garantiert [RM S. 79]), je 4 Byte Flash und je
// 2 Byte EEPROM: 1 = liest von Mal zu Mal anders und meldet Doppelbitfehler, 2 = liest unauffällig, ist aber zu schwach,
// 3 = liest richtig und meldet dabei Doppelbitfehler
extern uint8_t sim_schwach[32768 / 4], sim_schwach_ee[128];
extern uint8_t sim_flash[32768], sim_eeprom[256];
extern sim_einstellung_t E;
extern sim_bericht_t B;

void sim_grundwerte(void);
void sim_einschalten(void);          // Reset beim Einschalten, Register aus dem Flash. Mit Brücke in den Hintergrundmodus
void sim_wuerfel(uint32_t saat);   // andere Zufallsfolge
void sim_ausschalten(void);
bool sim_datei(const char *name, bool sichern);  // Flash, EEPROM und angefangene Zellen über Programmläufe hinweg
void sim_esp_weg(void);              // der ESP lässt den Pin los, der Chip bleibt an
void sim_ruhe(void);                 // was der Chip noch vorhat, zu Ende spielen
uint32_t sim_verstoesse(void);
double sim_zeit_us(void);
uint8_t sim_register(uint16_t adresse);
double sim_bustakt(uint32_t trimm);  // abgleich: wahrer Bustakt in Hz für C3 << 1 | Feinbit, eingeschwungen
uint32_t sim_trimm(void);            // abgleich: was gerade im Chip steht

// Wird aufgerufen, wenn der Strom oder der ESP mitten im Lauf ausfällt. Kehrt nicht zurück (longjmp).
extern void (*sim_ausfall)(bool strom);
// strom_ueberall: läuft im Kindprozess, nachdem der Strom weg war. true = Chip offen und unversehrt
extern bool (*sim_probe)(void);
extern bool sim_verloren;            // setzt sim_probe, wenn der Chip nicht mehr löschbar ist. Zählt nie als in Ordnung

uint32_t sim_takt(void);
void sim_warte_bis(uint32_t t);
void sim_pin(int treiber);           // 0 = low, 1 = high, -1 = frei
uint32_t sim_pegel(void);
void sim_pause_us(uint32_t us);
void sim_pull(int richtung);
uint32_t sim_sperren(void);
void sim_freigeben(uint32_t alt);
