// Zeilenprotokoll zwischen Mac und Schreiber, Rahmen wie beim Leser (../../bdm_leser/kern/bdm_dienst.h):
//   Anfrage:  :<nr> <startkennung> <BEFEHL> [Werte] *<CRC16>     Antwort:  =<nr> <startkennung> <ERGEBNIS> name=wert … *<CRC16>
// Eine wiederholte Anfrage bekommt die gemerkte Antwort. Kein Sektor wird dadurch zweimal geschrieben.
// Befehle: HALLO, LEITUNG, VERBINDEN, BLOCK <F|E> <Versatz hex> <Länge>, REGISTER, FREIGABE <Chipnummer>,
//   DATEN <Versatz hex> <Bytes hex>, SEKTOR <Adresse hex> <CRC der 512 Byte> <Versatz der letzten Phrase | ->,
//   EEPROM <Versatz hex> <Bytes hex>, ABSCHLUSS.
// Vom Mac kommen weder BDC- noch Flash-Befehlscodes. HALLO meldet version=S2, damit bdm_lesen.py und bdm_schreiben.py
// nicht mit dem falschen Programm arbeiten.
#pragma once

#include <stddef.h>

#include "schreiber_kern.h"

#define SB_ANFRAGE_MAX 320
#define SB_ANTWORT_MAX 900
#define SB_DATEN_MAX 128

typedef struct {
    sb_t kern;
    char kennung[9];
    const char *geraet;
    uint8_t gefuellt[SB_SEKTOR / 8];  // welche Bytes des Sektorpuffers angekommen sind
    char letzte_anfrage[SB_ANFRAGE_MAX];
    char antwort[SB_ANTWORT_MAX];
    char ablehnung[64];
} sb_dienst_t;

uint16_t sb_crc(const void *daten, size_t laenge);
void sb_dienst_start(sb_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel);
// zeile ohne Zeilenende. Gibt die fertige Antwort ohne Zeilenende zurück, NULL bei einer leeren oder fremden Zeile
const char *sb_dienst_zeile(sb_dienst_t *d, const char *zeile);
