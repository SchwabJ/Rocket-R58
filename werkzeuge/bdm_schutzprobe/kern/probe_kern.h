// Schutzprobe am gesperrten MC9S08PA32A: Lassen sich FPROT und EEPROT über BDM lockern, nachdem sie verschärft wurden?
//. Der Kern ist der Leser, dazu kommt genau ein Schreibbefehl für vier
// feste Paare aus Adresse und Wert. Beide Register sind flüchtig, jeder Reset lädt sie neu [RM S. 113, 115]. Flash-Befehle
// kennt dieses Programm nicht. „RM“ = MC9S08PA60 Reference Manual Rev. 3.
#pragma once

#include "../../bdm_leser/kern/bdm_kern.h"

typedef enum {
    SP_OK = 0,       // Ablauf vollständig, die gelesenen Werte zählen
    SP_ZUSTAND,      // im jetzigen Zustand nicht erlaubt, nichts gesendet
    SP_CHIP,         // andere Chipnummer als beim Verbinden, nichts gesendet
    SP_LEITUNG,      // Bitebene gescheitert, Näheres in bdm
    SP_VORPRUEFUNG,  // nicht gesperrt oder FPROT, EEPROT, FCLKDIV, FSTAT stehen anders als erwartet
    SP_ZEUGE,        // das Register, das gerade nicht dran war, hat sich geändert: Der Chip hatte einen Reset
    SP_NACHBAR       // FCLKDIV, FSTAT oder ein Taktregister hat sich geändert: ein Schreibbefehl kam verfälscht an
} sp_ergebnis_t;

typedef enum {
    SP_Z_HALTEN = 0,  // BKGD low, wartet
    SP_Z_BEREIT,      // Vorprüfung bestanden, noch nichts geschrieben
    SP_Z_FERTIG,      // BKGD low
    SP_Z_FEHLER       // BKGD low. Was in den Registern steht, ist beim Ausschalten weg
} sp_zustand_t;

typedef struct {
    bdm_t b;
    sp_zustand_t zustand;
    bdm_ergebnis_t bdm;                      // Grund zu SP_LEITUNG
    uint8_t uuid[8], fprot, eeprot, ics[4];  // beim Verbinden gelesen
    uint8_t spmsc1, spmsc2, sopt1;           // nur gelesen, für W1 und W2
    uint8_t fprot_zu, fprot_auf, eeprot_zu, eeprot_auf;  // nach dem Verschärfen und nach dem Lockern
} sp_t;

void sp_start(sp_t *p, bool startpegel);
bdm_ergebnis_t sp_leitungstest(sp_t *p, bdm_leitung_t *l);
// Verbindung beweisen, Vorprüfung. Schreibt nichts
sp_ergebnis_t sp_verbinden(sp_t *p, bdm_befund_t *f);
// Verschärfen und lockern, einmal je Einschalten
sp_ergebnis_t sp_probe(sp_t *p, const uint8_t uuid[8]);
sp_ergebnis_t sp_ende(sp_t *p);
