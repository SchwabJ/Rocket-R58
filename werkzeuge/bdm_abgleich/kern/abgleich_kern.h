// Taktabgleich (H1) des MC9S08PA32A über BDM, auch am gesperrten Chip. Der Kern ist der Leser, dazu kommt genau ein
// Schreibbefehl für zwei Register: ICS_C3 und das Feinbit in ICS_C4. Beide sind flüchtig, nach dem Ausschalten gilt wieder
// der alte Wert. Flash-Befehle, Register des Flash-Controllers und einen Programmstart kennt dieses Programm nicht.
// „RM“ = MC9S08PA60 Reference Manual Rev. 3, „DS“ = Datenblatt Rev. 4.
//
// Trimmwert als eine Zahl: ICS_C3 << 1 | Feinbit, 0–511. Größer heißt langsamer [RM S. 218].
#pragma once

#include "../../bdm_leser/kern/bdm_kern.h"

#define AB_TRIMM_MAX 511u
#define AB_MESSUNGEN_MAX 128u

typedef enum {
    AB_OK = 0,
    AB_VERBOTEN,     // Wert außerhalb der Grenzen, nichts gesendet
    AB_ZUSTAND,      // im jetzigen Zustand nicht erlaubt
    AB_LEITUNG,      // Bitebene gescheitert, Näheres in bdm
    AB_STARTWERT,    // die Taktregister stehen nicht wie nach dem Einschalten: Die Rechnung mit Teiler 2 gälte nicht
    AB_RUECKLESEN,   // im Register steht wiederholt etwas anderes als geschrieben
    AB_KEIN_LOCK,    // die FLL rastet nicht ein
    AB_ZU_SCHNELL    // über 10 MHz Bustakt, das wären über 20 MHz DCO [DS Tab. 12]. Der vorige Wert steht wieder im Chip
} ab_ergebnis_t;

typedef enum {
    AB_Z_HALTEN = 0,  // BKGD low, wartet
    AB_Z_BEREIT,      // verbunden, Abgleich erlaubt
    AB_Z_FERTIG,      // Anfangswert zurückgeschrieben, BKGD low
    AB_Z_FEHLER       // BKGD low. Was in den beiden Registern steht, ist beim Ausschalten weg
} ab_zustand_t;

typedef struct {
    bdm_t b;
    ab_zustand_t zustand;
    bdm_ergebnis_t bdm;            // Grund zu AB_LEITUNG
    uint16_t trimm, anfang;        // jetzt im Chip, beim Verbinden vorgefunden
    uint8_t ics[5];                // ICS_C1–C4 und ICS_S beim Verbinden
    uint8_t uuid[8], fprot, eeprot;  // nur gelesen: Chipnummer und Schutz, den der Löscher wissen muss
} ab_t;

typedef struct {
    uint32_t summe, min, max, n;   // CPU-Takte für 128 Bustakte, über n SYNC-Antworten
} ab_messung_t;

void ab_start(ab_t *a, bool startpegel);
bdm_ergebnis_t ab_leitungstest(ab_t *a, bdm_leitung_t *l);
// Wie der Leser: Verbindung beweisen, Sperre auswerten. Danach Chipnummer, Schutz und Taktregister, alles nur gelesen
ab_ergebnis_t ab_verbinden(ab_t *a, bdm_befund_t *f);
// In kleinen Schritten auf den Trimmwert, dann n-mal SYNC messen. Den Bereich und die 10 MHz überwacht der Kern
ab_ergebnis_t ab_punkt(ab_t *a, uint32_t trimm, uint32_t n, ab_messung_t *m);
// Anfangswert zurück, Flash-Controller unberührt?, BKGD low
ab_ergebnis_t ab_ende(ab_t *a);
