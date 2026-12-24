// Für welches Board ist ein ESP-Abbild? Zero und XIAO sitzen auf derselben Trägerplatine, haben aber andere Pins: Ein Abbild fürs falsche
// Board startet, erreicht aber weder Maschine noch Display. Die Kennung steht fest hinter der Beschreibung des ESP-IDF (web.c, ota()).
#pragma once
#include <stdbool.h>
#include <string.h>

#define NAB_VERSATZ 288      // Abbildkopf 24, Segmentkopf 8, esp_app_desc_t 256 (in web.c geprüft)
#define NAB_MARKE "R58BORD"

typedef struct {
    char marke[8];
    char board[56];          // N_BOARD_NAME
} nab_kennung_t;

// ohne_ok: Ältere Abbilder haben keine Kennung. Alle, die es davon an der Maschine gab, sind für den Zero.
static inline bool nab_passt(const nab_kennung_t *neu, const nab_kennung_t *eigen, bool ohne_ok)
{
    if (memcmp(neu->marke, NAB_MARKE, sizeof neu->marke)) return ohne_ok;
    return !memcmp(neu->board, eigen->board, sizeof neu->board);
}
