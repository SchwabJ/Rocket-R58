// Regelkern für die Originalplatine der Rocket R58 (MC9S08PA32A): öffentliche Schnittstelle für die HAL (Punkt O6).
// Ganzzahlig, ohne malloc, ohne printf. Übersetzt mit SDCC (-ms08) und clang. Beschreibung: ../LIESMICH.md
//
// Der Kern kennt keine Pins und kein Register. Alle Funktionen gehören in die Hauptschleife, KEINE darf aus einem Interrupt
// gerufen werden: SDCC legt Parameter und lokale Variablen auf feste Adressen (nicht wiedereintrittsfähig), und die
// 32-Bit-Rechenfunktionen der Bibliothek ebenso. Interrupts der HAL füllen nur eigene Ringpuffer.
#pragma once
#include <stdint.h>

#include "rr_protokoll.h"   // nur Konstanten; die Umsetzung für den S08 steht in or_protokoll.c

#define OR_FW_VERSION 0x0115   // Major << 8 | Minor, geht in HALLO_ANTWORT
#define OR_TAKT_MS 10          // or_takt() alle 10 ms

// ------------------------------------------------------------------ Eingänge: die HAL füllt or_ein vor jedem or_takt()
typedef struct {
    uint32_t jetzt_ms;        // laufende Millisekunden (darf überlaufen)
    uint16_t adc[2];          // Kaffee, Dampf: Summe aus 16 Wandlungen zu 12 Bit (0..65520), gemessen gegen VDDA = VREFH
    uint8_t sonde[2];         // Kessel, Tank: RR_S_TROCKEN, RR_S_NASS oder RR_S_UNBEKANNT (keine gültige Messung)
    uint16_t sonde_roh[2];    // Messwert der Sonde in 0,01 % des Vollausschlags, nur zur Anzeige (RR_U16_UNGUELTIG = keiner)
    uint8_t hebel;            // 1 = Bezugshebel oben. Polarität löst die HAL auf, entprellt wird im Kern.
} or_eingang_t;
extern or_eingang_t or_ein;
extern uint8_t or_tank_an;    // OR_TANK_*: wozu der Kern sonde[1] braucht. Bei 0 misst die HAL dort nicht
enum { OR_TANK_WASSER = 1, OR_TANK_LECK = 2 };

// ------------------------------------------------------------------ Ausgänge: Rückgabe von or_takt(), 1 = Last an
// Bits 0 bis 5 wie rr_ausgang_t. Pegel (LED low-aktiv) sind Sache der HAL.
#define OR_A_PUMPE 0x01u
#define OR_A_EV_C 0x02u        // Füllventil Dampfkessel
#define OR_A_EV_R 0x04u        // Festwasser-Einlass
#define OR_A_EV_TAN 0x08u      // Tankventil
#define OR_A_SSR_KAFFEE 0x10u
#define OR_A_SSR_DAMPF 0x20u
#define OR_A_LAMPE 0x40u       // Status-LED, keine Last: leuchtet auch im Standby und bei Fehlern. Nur auf Befehl (RR_B_ANZEIGE_LICHT)
#define OR_A_UNBELEGT 0x80u    // immer 0
#define OR_A_LASTEN 0x3Fu
extern uint8_t or_beide;       // 1 = beide Heizungen dürfen in diesem Takt zugleich an sein (heiz_summe_prozent über 100, Zustand, Zeitgrenze)

// ------------------------------------------------------------------ Ablauf
// Reihenfolge in der HAL: Watchdog einstellen, Lasten aus, or_init(), dann die Schleife:
//   or_ein füllen; Pins = or_takt(); empfangene Bytes in or_empfang() bzw. or_anz_empfang(); or_senden() und
//   or_anz_senden() in die Sendepuffer;
//   höchstens ein or_eeprom_auftrag(); Watchdog nur bei or_wdog_frei() bedienen; or_neustart_noetig() prüfen.
void or_init(uint8_t reset_ursache);      // 1 Netz, 2 Pin, 3 Watchdog, 4 Software, 5 Unterspannung (wie rr_hallo_antwort_t)
uint8_t or_takt(void);                    // alle 10 ms, liefert OR_A_*
// Zwei Leitungen, beide 115200 8N1: Das Display hängt direkt am Mainboard, der ESP hat seine eigene.
void or_empfang(uint8_t b);               // ein Byte vom ESP: SCI1, CN4 (rr_protokoll)
int16_t or_senden(void);                  // nächstes Byte für den ESP, -1 = nichts zu senden
void or_anz_empfang(uint8_t b);           // ein Byte vom Display: SCI0, CN5 (DGUS)
int16_t or_anz_senden(void);              // nächstes Byte für das Display, -1 = nichts zu senden
uint8_t or_wdog_frei(void);               // 1 = Programmablauf seit dem letzten Aufruf vollständig (einmalig)
uint8_t or_neustart_noetig(void);         // 1 = Befehl NEUSTART, 2 = Befehl BOOTLOADER: Watchdog auslaufen lassen, Merker HAL_G_NEUSTART bzw. HAL_G_LADER

// Was nur die HAL weiß. Sie füllt es vor or_init() und hält es laufend nach, der Kern packt es in RR_DIAG und HALLO_ANTWORT. Er ändert
// darin nur drei Felder: Prüfsummenfehler zählt er zu fehler_esp und fehler_anzeige, takt_max_us setzt er nach der Abfrage auf 0.
typedef struct {
    uint8_t srs, grund, abschaltungen;    // wie rr_diag_t; grund ist auch die Erklärung zu F20
    uint16_t fehler_esp, fehler_anzeige;  // Fehler der UART (Rahmen, Rauschen, Überlauf) und der Prüfsumme, bleibt bei 65535 stehen
    uint16_t takt_max_us;                 // längste Hauptschleife; der Kern setzt sie nach jeder Abfrage auf 0
    uint16_t stapel_frei;
    uint8_t icstrm, ftrim, lader, fsec, fprot;
    uint8_t korrektur_aus;                // 1 = takt_korrektur verworfen, weil auf keiner Leitung ein gültiger Rahmen ankam
    uint8_t uuid[8];
    uint16_t prog_version;                // aus dem Kopf des Programms, 0 = ohne Kopf gebaut (dann gilt OR_FW_VERSION)
    uint32_t prog_crc;                    // geht als bild_crc in HALLO_ANTWORT
} or_hal_daten_t;
extern or_hal_daten_t or_hd;
// Einstellung takt_korrektur in 0,1 %, gültig nach or_init(), 0 ohne gültige Einstellungen. Größer 0: Der Chip soll um so viel schneller
// laufen. Die HAL liest sie einmal nach or_init() und stellt danach den Takt.
int8_t or_takt_korrektur(void);
extern uint8_t or_rahmen_esp, or_rahmen_anz;   // gültige Rahmen je Leitung, läuft über: Daran erkennt die HAL eine falsche Korrektur

// EEPROM (256 Byte, Schreibeinheit 2 Byte). Der Kern verlangt höchstens ein Wort auf einmal und nur, wenn alle Lasten aus sind.
#define OR_EE_GROESSE 256
extern uint8_t or_ee_adr;                 // Adresse 0..254, gerade
extern uint8_t or_ee_daten[2];
// Uhrenbaustein (Knopfzelle): ein Register je Auftrag
#define OR_U_SCHREIBEN 0x08u
#define OR_U_LESEN 0x0Cu
extern uint8_t or_uhr_auftrag;            // 0 = nichts, sonst OR_U_*
extern uint8_t or_uhr_schritt;            // zählt die HAL, der Kern setzt ihn auf 0
extern uint8_t or_uhr_reg, or_uhr_byte;
void or_uhr_fertig(uint8_t ok);

uint8_t or_eeprom_auftrag(void);          // 1 = or_ee_daten nach or_ee_adr schreiben, prüfen, dann or_eeprom_fertig()
void or_eeprom_fertig(uint8_t ok);        // ok = 1, wenn das Zurücklesen stimmt
extern uint8_t or_eeprom_lesen(uint8_t adr);   // stellt die HAL bereit, nur aus or_init() gerufen
extern void or_mini_senden(uint8_t b);         // stellt die HAL bereit: ein Byte an den Shot-Timer (SCI2, CN9)
