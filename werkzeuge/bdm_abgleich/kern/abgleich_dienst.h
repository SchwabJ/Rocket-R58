// Zeilenprotokoll zwischen Mac und Abgleich, Rahmen wie beim Leser (../../bdm_leser/kern/bdm_dienst.h).
// Befehle: HALLO, LEITUNG, VERBINDEN, PUNKT <Trimmwert 0–511> <Messungen 1–128>, ENDE. Vom Mac kommen weder BDC-Codes noch
// Adressen. HALLO meldet version=T1.
#pragma once

#include "../../bdm_leser/kern/bdm_dienst.h"
#include "abgleich_kern.h"

typedef struct {
    ab_t kern;
    char kennung[9];
    const char *geraet;
    char letzte_anfrage[BDM_ANFRAGE_MAX];
    char antwort[BDM_ANTWORT_MAX];
    char ablehnung[64];
} ab_dienst_t;

void ab_dienst_start(ab_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel);
// zeile ohne Zeilenende. Gibt die fertige Antwort ohne Zeilenende zurück, NULL bei einer leeren oder fremden Zeile
const char *ab_dienst_zeile(ab_dienst_t *d, const char *zeile);
