// Den Chip nur ansehen. Eine eigene Übersetzungseinheit, die allein die Bitebene des Lesers einbindet: Darin gibt es keinen
// Befehl, der am Chip etwas schreibt, löscht oder startet, auch nicht über einen Umweg (test/quelltext.py prüft das).
// Benutzt vom ESP (firmware/n, platine/cnp/ansehen).
#pragma once

#include "lage_kern.h"

typedef struct {
    bdm_befund_t f;
    lo_ansicht_t a;
    // Nur am offenen Chip gelesen, sonst 0: Anfang des Programms und Resetvektor
    bool gelesen;
    uint8_t anfang[16], vektor[2];
} an_befund_t;

// true = Verbindung bewiesen und Lage bekannt. Danach hält der ESP BKGD wieder low, der Prozessor im Chip steht weiter.
bool an_ansehen(an_befund_t *z);
