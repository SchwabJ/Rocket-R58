// Zeilenprotokoll zwischen Mac und Löscher, Rahmen wie beim Schreiber (../../bdm_schreiber/kern/schreiber_dienst.h).
// Befehle: HALLO, LEITUNG, VERBINDEN, DATEN <Versatz hex> <Bytes hex>, ABBILD <CRC>, LOESCHEN <Chipnummer> <CRC des Abbilds>,
//   FLASH <Adresse hex>, EEPROM, VERGLEICH <Teil dezimal>, EINSTIEG, BLOCK <F|E> <Versatz hex> <Länge>, ABSCHLUSS.
// Vom Mac kommen weder BDC- noch Flash-Befehlscodes. HALLO meldet version=L1.
#pragma once

#include "../../bdm_schreiber/kern/schreiber_dienst.h"
#include "loescher_kern.h"

typedef struct {
    lo_t kern;
    lo_puffer_t puffer;
    char kennung[9];
    const char *geraet;
    char letzte_anfrage[SB_ANFRAGE_MAX];
    char antwort[SB_ANTWORT_MAX];
    char ablehnung[64];
} lo_dienst_t;

void lo_dienst_start(lo_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel);
// zeile ohne Zeilenende. Gibt die fertige Antwort ohne Zeilenende zurück, NULL bei einer leeren oder fremden Zeile
const char *lo_dienst_zeile(lo_dienst_t *d, const char *zeile);
