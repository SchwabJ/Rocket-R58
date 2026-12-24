// Nachgebildeter MC9S08PA32A am BKGD-Draht, auf Bitebene: eigener Takt mit freier Phasenlage, Leitung mit Anstiegszeit,
// Treiber beider Seiten. Die Zeitfenster stehen hier noch einmal selbst (RM S. 608–613), nicht aus dem Kern übernommen.
// Zeit in CPU-Takten des ESP: 240 MHz am S3 (Vorgabe), 160 MHz am C3 (-DSIM_MHZ=160).
#pragma once

#ifndef SIM_MHZ
#define SIM_MHZ 240
#endif

#include <stdbool.h>
#include <stdint.h>

#define SIM_FLIPS 4

typedef enum { SIM_CHIP, SIM_LEER_OFFEN, SIM_KEIN_CHIP_HIGH, SIM_KEIN_CHIP_LOW, SIM_KURZSCHLUSS_33 } sim_art_t;

typedef struct {
    uint16_t adresse;   // 0 = unbenutzt
    uint8_t maske;      // gekippte Datenbits
    uint32_t ab, bis;   // beim wievielten Lesen dieser Adresse (1 = erstes)
} sim_flip_t;

typedef struct {
    sim_art_t art;
    double takt_hz;             // BDC-Takt des Chips
    double drift;               // Faktor auf den Takt, sobald der Chip drift_ab Befehle ausgeführt hat
    uint32_t drift_ab;
    double sync_wackeln;        // Takt springt bei jeder zweiten SYNC-Antwort um diesen Anteil
    double pf;                  // Leitungskapazität
    double pullup_kohm;         // Pull-up des Chips
    double extern_kohm;         // zusätzlicher Pull-up, 0 = keiner
    double serie_ohm;           // Widerstand zwischen ESP und Leitung
    double schwelle_chip;       // Umschaltpunkt des Chip-Eingangs, Anteil von VDD
    double schwelle_esp;
    uint32_t verzug_aus, verzug_ein;  // Laufzeit der ESP-Pins in CPU-Takten
    uint32_t aufwand;           // CPU-Takte je Zugriff auf Pin oder Takt (Befehle drumherum, memw, Bus)
    uint32_t phase;             // Startwert für die Streuung
    bool ohne_spannung;         // Draht 3V3 fehlt
    bool bruecke;               // BKGD noch an GND
    bool laeuft;                // normaler Start statt Hintergrundmodus
    uint8_t fsec;               // Register und Flash-Byte
    int nvfsec;                 // Flash-Byte abweichend vom Register, -1 = gleich
    uint8_t fstat, fclkdiv, ferstat, srs, sdidl, status;
    uint32_t reset_ab;          // Chip setzt sich beim n-ten Befehl zurück und läuft normal an, 0 = nie
    bool reset_danach;          // erst am Ende dieses Befehls statt nach dem Befehlsbyte
    // Störungen, gezählt ab sim_stoerung_scharf(): Nummer des Befehls (1 = nächster), 0 = keine
    uint32_t halt_befehl, halt_aufruf, halt_takte;     // CPU steht vor dem n-ten Zugriff auf Takt oder Pin
    uint32_t low_befehl, low_flanke;                   // Leitung nach der n-ten Flanke für 12 BDC-Takte auf low gezogen
    uint32_t stoer_oft;                                // für so viele Befehle hintereinander
    sim_flip_t flip[SIM_FLIPS];
} sim_einstellung_t;

typedef struct {
    // Fehler des Lesers. Jeder davon macht einen Test rot.
    bool verbotener_befehl;
    uint8_t verbotener_code;
    bool verbotene_adresse;
    uint32_t e0_verworfen;       // 0xE0 (READ_BYTE, liest nur) statt 0xE1, ohne Adresse abgebrochen
    uint32_t gegeneinander;      // Host und Chip treiben gleichzeitig verschieden
    bool high_ohne_spannung;
    bool high_gegen_bruecke;
    bool lesen_zu_frueh;         // Pause d fehlt
    bool ohne_sperre;            // high getrieben, ohne dass Unterbrechungen gesperrt waren
    uint32_t sperre_us;          // längste Unterbrechungssperre
    // Zähler
    uint32_t befehle, status_befehle, lese_befehle, syncs, abbrueche, register_flash, speicher;
    uint32_t chip_starts;        // normale Starts des Chips
} sim_bericht_t;

extern uint8_t sim_flash[32768], sim_eeprom[256];

void sim_grundwerte(sim_einstellung_t *e);
void sim_start(const sim_einstellung_t *e);
const sim_bericht_t *sim_bericht(void);
void sim_bruecke_ziehen(void);
sim_einstellung_t *sim_einstellung(void);  // während des Laufs änderbar
void sim_zaehler_null(void);
void sim_stoerung_scharf(void);
uint32_t sim_aufrufe(void);       // Zugriffe im letzten Befehl
bool sim_ist_low_gehalten(void);  // treibt der Host gerade low?
bool sim_fehlerfrei(void);        // keiner der Leserfehler oben
bool sim_harmlos(void);           // wie oben, aber 0xE0 ohne Adresse und Gegeneinandertreiben sind geduldet (nur gezählt)

// Schnittstelle für test/bdm_port.h
uint32_t sim_takt(void);
void sim_warte_bis(uint32_t t);
void sim_pin(int treiber);        // 0 = low, 1 = high, -1 = frei
uint32_t sim_pegel(void);
void sim_pause_us(uint32_t us);
void sim_pull(int richtung);
uint32_t sim_sperren(void);
void sim_freigeben(uint32_t alt);
