// HAL der Originalplatine (MC9S08PA32A) unter dem Regelkern: gemeinsame Schnittstelle der Module in diesem Ordner.
// Beschreibung, Freigabe und Inbetriebnahme: ../LIESMICH.md
#pragma once
#include <stdint.h>

#include "hal_konst.h"
#include "hal_pins.h"   // erzeugt aus pins.def
#include "hal_reg.h"
#include "or_kern.h"

// ---- hal_start.s
void hal_sicher(uint8_t grund);        // kehrt nie zurück: Lasten aus, Watchdog läuft ab
void hal_wdog_fuettern(void);
void hal_pause(uint16_t n);            // n x 8 Bustakte, n > 0
void hal_crc_stueck(void);
void hal_start(void);                  // nur als Adresse: Ziel des Resetvektors
extern const uint8_t hal_tafel[];      // Trimmwert, Ausgleich, Codeblöcke (HAL_T_*)

// ---- hal_isr.s
void hal_isr(void);                    // nur als Adresse: Ziel der benutzten Vektoren

// ---- hal_takt.c
void hal_takt_start(void);
void hal_takt_korrektur(void);         // nach or_init(): stellt takt_korrektur ein
void hal_takt_pruefen(void);
void hal_takt_sekunde(void);           // verwirft eine falsche Korrektur

// ---- hal_ausgang.c
void hal_ausgang(uint8_t a);           // OR_A_* vom Kern auf die Pins, dazu alle Richtungsregister

// ---- hal_zeit.c, hal_isr.s
extern volatile uint32_t hal_ms;       // zählt nur der Interrupt
extern volatile uint8_t hal_schlag;    // zweiter Zähler desselben Interrupts
void hal_zeit_start(void);
void hal_warte_takt(void);             // bis der nächste 10-ms-Takt fällig ist, setzt or_ein.jetzt_ms
void hal_zeit_pruefen(void);

// ---- hal_uart.c, hal_isr.s
// Ringe je Leitung: _s schreibt, _l liest. Ohne Zusatz = ESP (SCI1, CN4), mit anz_ = Display (SCI0, CN5), wie or_empfang() und
// or_anz_empfang() im Kern
extern volatile uint8_t hal_rx[256], hal_tx[256], hal_anz_rx[256], hal_anz_tx[256];
extern volatile uint8_t hal_rx_s, hal_rx_l, hal_tx_s, hal_tx_l, hal_uart_fehler;
extern volatile uint8_t hal_anz_rx_s, hal_anz_rx_l, hal_anz_tx_s, hal_anz_tx_l, hal_anz_fehler;
void hal_uart_start(void);
void hal_anz_start(void);              // eine SCI neu einstellen, die andere bleibt unberührt
void hal_esp_start(void);
void hal_uart_takt(void);
extern uint8_t hal_uart_gestoert;      // 1 = auf einer der Leitungen kam ein fehlerhaftes Zeichen, löscht hal_takt_sekunde()
uint8_t hal_uart_leer(void);           // 1 = auf beiden Leitungen ist auch das letzte Byte hinaus

// ---- hal_adc.c
void hal_adc_start(void);
extern __xdata uint16_t hal_adc_sonde;        // Chip 26, Summe aus 16 Wandlungen; HAL_ADC_KEINER = der ADC ist nicht vertrauenswürdig
extern __xdata uint16_t hal_adc_tank;         // ebenso Chip 25. HAL_ADC_KEINER auch, solange der Kern ihn nicht braucht (or_tank_an)
void hal_adc_takt(void);               // füllt or_ein.adc, hal_adc_sonde und hal_adc_tank

// ---- hal_sonde.c
void hal_sonde_start(void);
void hal_sonde_takt(void);             // füllt or_ein.sonde und or_ein.sonde_roh, braucht hal_adc_sonde und hal_adc_tank desselben Takts

// ---- hal_eingang.c
void hal_eingang_takt(void);           // füllt or_ein.hebel, or_ein.sonde, or_ein.sonde_roh

// ---- hal_eeprom.c
void hal_nvm_start(void);
void hal_eeprom_takt(void);

// ---- hal_wacht.c
extern uint16_t hal_crc_adr, hal_crc_bis;
uint8_t hal_ursache(void);             // Resetursache für or_init(), zählt Störungen
void hal_uebergabe_pruefen(void);      // Watchdog und SOPT1, wie der Lader sie hinterlassen muss
void hal_wacht_start(void);            // CRC-Baustein, eigener Code und Einsprünge, vor jeder Freigabe der Ausgänge
void hal_punkt(uint8_t n);             // Schritt n der Hauptschleife, n = 0 beginnt neu
void hal_wacht_takt(void);             // Takt, Zeit, Stapel, Flashschutz, ein Stück Prüfsumme
void hal_neustart(uint8_t n);          // Wert von or_neustart_noetig(), kehrt nie zurück

// ---- hal_diag.c: was RR_DIAG und HALLO_ANTWORT über den Chip melden (or_hd)
void hal_diag_start(void);
void hal_diag_takt(void);

// ---- hal_uhr.c (nur, wenn pins.def die Uhr freigibt)
void hal_uhr_takt(void);               // je Takt höchstens ein Byte, Auftrag aus or_uhr_auftrag

void haupt(void);
