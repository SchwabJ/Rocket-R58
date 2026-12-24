// MC9S08PA16A über BKGD löschen, schreiben und vergleichen. „RM“ = MC9S08PA16RM Rev. 3
#pragma once
#include "bdm_kern.h"

#define PA16_FLASH 0xC000u
#define PA16_LAENGE 16384u

typedef struct {
    bdm_befund_t bdm;
    uint16_t sdid;
    uint8_t srs, fsec, fprot;
    uint32_t khz;           // Bustakt des Chips, aus dem SYNC
    const char *stelle;     // was gerade geschah, als es schiefging
    uint16_t adresse;
    int ergebnis;           // sb_ergebnis_t, 0 = gut
    uint8_t fstat;
} pa16_t;

void pa16_start(void);                             // BKGD low halten
bool pa16_verbinden(pa16_t *p);                    // gesperrter Chip: muss mit BKGD low eingeschaltet worden sein
bool pa16_schreiben(pa16_t *p, const uint8_t *bild, void (*meldung)(const char *was, unsigned prozent));
bool pa16_vergleichen(pa16_t *p, const uint8_t *bild);
void pa16_reset(bool hintergrund);                 // nur nach pa16_verbinden; false startet das Programm
