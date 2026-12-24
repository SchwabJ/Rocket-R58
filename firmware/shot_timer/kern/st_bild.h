// Zeichnet ein Bild in das Fenster in der Mitte des Glases. Der Rest des Glases bleibt immer schwarz: Er liegt hinter dem Gehäuse.
#pragma once
#include "st_logik.h"

#define ST_BREITE 80u    // Spalten des Fensters: 64 für das Bild, je 8 für die einstellbare Mitte
#define ST_SEITEN 8u     // je 8 Zeilen, wie im Controller
#define ST_FENSTER (ST_BREITE * ST_SEITEN)

// Wird je Zeile einer Ziffer gerufen: Der Chip holt darin wartende Zeichen der seriellen Leitung ab
void st_atem(void);
void st_zeichne(const st_bild_t *b, uint8_t fenster[ST_FENSTER]);
