// Was sich an einem Chip ansehen lässt, ohne etwas zu schreiben: Sperre, Schutz, Chipnummer. Eine Quelle für den Löscher
// (loescher_kern.c) und für das reine Ansehen (ansehen_kern.c).
#pragma once

#include "../../bdm_leser/kern/bdm_kern.h"

typedef enum {
    LO_UNBEKANNT = 0,
    LO_GESPERRT,       // Normalfall vor dem ersten Löschen
    LO_RESETFEHLER,    // gesperrt, und der Chip meldet einen Fehler beim Reset: ganz geschützt [RM S. 78]
    LO_OFFEN,          // offen, auch nach dem nächsten Einschalten
    LO_OFFEN_BIS_AUS   // offen, aber FF7F fehlt: ohne Strom wieder gesperrt
} lo_lage_t;

typedef struct {
    lo_lage_t lage;
    bool warm;                   // FCLKDIV ist gesetzt: seit dem letzten Schreiben gab es keinen Reset
    uint8_t fsec, fprot, eeprot;
    uint8_t uuid[8];
} lo_ansicht_t;
