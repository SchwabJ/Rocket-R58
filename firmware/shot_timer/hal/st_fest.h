// Feste Adressen, die Programm und Lader teilen. Die Merker liegen über dem Stapel, kein Start löscht sie.
#pragma once
#include "st_reg.h"

#define ST_PROGRAMM ((const uint8_t *)0xC000)
#define ST_M_GRUND ST_R(0x0838)       // ST_G_*, warum neu gestartet wurde
#define ST_M_GRUND_N ST_R(0x0839)     // derselbe Wert invertiert: Zufall im RAM gilt nicht
#define ST_M_ZAHL ST_R(0x083A)        // Abstürze in Folge
#define ST_M_ZAHL_N ST_R(0x083B)

#define ST_G_LADER 0x4Cu              // im Lader bleiben
#define ST_G_BESTAETIGEN 0x42u        // Das Programm antwortet auf Befehle: im Flash vermerken, dann starten
#define ST_G_NEUSTART 0x4Eu           // gewollt, zählt nicht als Absturz

void st_wdog(void);                   // st_start.s, lader.s
void st_neustart(uint8_t grund);      // st_leitung.s, kehrt nicht zurück
void st_sende(uint8_t b);             // st_leitung.s: ein Zeichen von Hand auf Pin 28, nur bei ausgeschaltetem Empfänger
void st_ruhe(void);                   // st_leitung.s: 2 ms
void st_antworte(uint8_t von, uint8_t ergebnis, uint8_t nummer, const uint8_t *pruefsumme_version);
