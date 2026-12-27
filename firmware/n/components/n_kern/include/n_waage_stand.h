// Was die zweite Waage (n_waage_zwei.h) dem großen Display meldet und was es von ihr will. Eigene Datei, damit n_shots.h ohne den Kern auskommt
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { NWZ_S_KEINE = 0, NWZ_S_RUHT, NWZ_S_VERBINDET, NWZ_S_DA, NWZ_S_WEG, NWZ_S_AUS } nwz_lage_t;   // WEG: antwortet nicht, AUS: ausgeschaltet
typedef enum { NWZ_W_HALTEN = 0, NWZ_W_AN, NWZ_W_LEER, NWZ_W_AUS } nwz_wunsch_t;   // verbunden halten, einschalten, leeren Siebträger merken, fertig
typedef enum { NWZ_OK = 0, NWZ_UNRUHIG, NWZ_NICHTS_DRAUF } nwz_grund_t;
typedef struct {
    uint8_t lage;                     // nwz_lage_t
    bool wert, ruhig;                 // brutto_cg und netto_cg gelten; sie steht still
    int32_t brutto_cg, netto_cg, leer_cg;
} nwz_stand_t;
