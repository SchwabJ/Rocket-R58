// Zeilenprotokoll zwischen Mac und Leser, plattformneutral.
//   Anfrage:  :<nr> <startkennung> <BEFEHL> [Werte] *<CRC16>     Antwort:  =<nr> <startkennung> <ERGEBNIS> name=wert … *<CRC16>
// CRC-16/CCITT (Anfang FFFF) über alles vor dem „*“. Eine wiederholte Anfrage (gleiche Nummer, gleicher Text) bekommt die
// gemerkte Antwort, ohne den Chip noch einmal anzusprechen. Anfragen mit fremder Startkennung werden abgelehnt: Dann hat
// der ESP neu gestartet, und der Versuch gilt als gescheitert (§4.3).
// Befehle: HALLO, LEITUNG, VERBINDEN, BLOCK <F|E> <Versatz hex> <Länge>, REGISTER, ABSCHLUSS. Freie Adressen gibt es nicht.
#pragma once

#include <stddef.h>

#include "bdm_kern.h"

#define BDM_ANFRAGE_MAX 96
#define BDM_ANTWORT_MAX 900

typedef struct {
    bdm_t kern;
    char kennung[9];         // zufällig je Start, 8 Hexziffern
    const char *geraet;      // feste Angaben für HALLO, z. B. „mac=… pin=10 grund=…“
    char letzte_anfrage[BDM_ANFRAGE_MAX];
    char antwort[BDM_ANTWORT_MAX];
    char ablehnung[64];      // eigener Platz, damit die gemerkte Antwort eine gestörte Anfrage übersteht
} bdm_dienst_t;

uint16_t bdm_crc(const char *text, size_t laenge);
void bdm_dienst_start(bdm_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel);
// zeile ohne Zeilenende. Gibt die fertige Antwort ohne Zeilenende zurück, NULL bei einer leeren oder fremden Zeile
const char *bdm_dienst_zeile(bdm_dienst_t *d, const char *zeile);
