// Nachgebildeter MC9S08PA32A, gesperrt, für die Schutzprobe. Aus ../../bdm_schreiber/test/pa32_modell.h gekürzt, dafür mit
// getrenntem Verhalten von FPROT und EEPROT und mit Ausfällen an jedem BDC-Befehl. Zeit in CPU-Takten des ESP.
#pragma once

#ifndef SIM_MHZ
#define SIM_MHZ 160  // ESP32-C3
#endif

#include <stdbool.h>
#include <stdint.h>

typedef enum { SIM_LOESBAR, SIM_FEST, SIM_IGNORIERT } sim_schutz_t;           // wie das Register auf BDC-Schreiben reagiert
typedef enum { SIM_STROM_WEG, SIM_RESET, SIM_WACKLER } sim_ausfall_t;  // Wackler: Einschaltreset, während BKGD low ist

typedef struct {
    double takt_hz;
    double anstieg;
    uint32_t verzug_aus, verzug_ein, aufwand, phase;
    bool bruecke;
    uint8_t uuid[8], fsec, fprot, eeprot, fclkdiv;  // nach dem Reset
    sim_schutz_t art_fprot, art_eeprot;
    uint32_t stoer_befehl, stoer_flanke, stoer_anzahl, stoer_dauer;  // Störung an der Leitung, Dauer in BDC-Takten
    uint32_t kipp_nr, kipp_wert, kipp_adresse, anzahl;  // der n-te Schreibbefehl kommt unbemerkt verfälscht an
    uint32_t ausfall_befehl;                            // beim n-ten BDC-Befehl
    sim_ausfall_t ausfall;
} sim_einstellung_t;

typedef struct {
    uint32_t fremd_geschrieben, starts, verbotener_befehl, verbotene_adresse, gegeneinander, zu_frueh, high_ohne_spannung, ohne_sperre, chip_lief;
    uint32_t befehle, schreibbefehle, syncs, abbrueche, letztes_bit;  // Zähler
} sim_bericht_t;

extern sim_einstellung_t E;
extern sim_bericht_t B;

void sim_grundwerte(void);
void sim_einschalten(void);  // mit Brücke in den Hintergrundmodus
void sim_ruhe(void);
uint32_t sim_verstoesse(void);
uint8_t sim_register(uint16_t adresse);

uint32_t sim_takt(void);
void sim_warte_bis(uint32_t t);
void sim_pin(int treiber);
uint32_t sim_pegel(void);
void sim_pause_us(uint32_t us);
void sim_pull(int richtung);
uint32_t sim_sperren(void);
void sim_freigeben(uint32_t alt);
