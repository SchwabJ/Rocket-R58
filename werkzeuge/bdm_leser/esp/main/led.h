// Zustand an der LED des Zero (WS2812 an GPIO21). Farbe und Blinken unterscheiden sich, falls Rot und Grün vertauscht sind.
#pragma once

typedef enum { LED_WARTET, LED_LIEST, LED_FERTIG, LED_GESPERRT, LED_FEHLER } led_zustand_t;

void led_start(void);
void led_zeigen(led_zustand_t zustand);
