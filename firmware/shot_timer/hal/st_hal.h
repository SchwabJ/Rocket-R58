// Hardware des Shot-Timers. Ohne Interrupts: st_atem() holt Zeichen ab und zählt die Zeit, jede längere Arbeit ruft es zwischendurch.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "st_oled.h"

void st_hal_start(void);
bool st_zeichen(uint8_t *b);       // nächstes empfangenes Zeichen
bool st_zehntel(void);             // true: wieder 0,1 s vergangen, genau einmal je Zehntel
void st_leerlauf(void);            // bis Zeichen oder Zeit da sind
void st_wdog(void);                // st_start.s
