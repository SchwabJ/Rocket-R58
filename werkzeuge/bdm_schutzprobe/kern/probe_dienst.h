// Zeilenprotokoll zwischen Mac und Schutzprobe, Rahmen wie beim Leser (../../bdm_leser/kern/bdm_dienst.h).
// Befehle: HALLO, LEITUNG, VERBINDEN, PROBE <Chipnummer>, ENDE. Vom Mac kommen weder BDC-Codes noch Adressen noch Werte.
// HALLO meldet version=S1.
#pragma once

#include "../../bdm_leser/kern/bdm_dienst.h"
#include "probe_kern.h"

typedef struct {
    sp_t kern;
    char kennung[9];
    const char *geraet;
    char letzte_anfrage[BDM_ANFRAGE_MAX];
    char antwort[BDM_ANTWORT_MAX];
    char ablehnung[64];
} sp_dienst_t;

void sp_dienst_start(sp_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel);
// zeile ohne Zeilenende. Gibt die fertige Antwort ohne Zeilenende zurück, NULL bei einer leeren oder fremden Zeile
const char *sp_dienst_zeile(sp_dienst_t *d, const char *zeile);
