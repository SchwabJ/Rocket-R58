// OLED 128 x 64 am I²C, SSD1306 oder SH1106. Beide verstehen das seitenweise Schreiben; sie unterscheiden sich in der Ladungspumpe
// und darin, dass der SH1106 132 Spalten hat und das Glas in der Mitte davon sitzt (Versatz 2).
#pragma once
#include "st_bild.h"

// Stellt die Hardware; im Test der Rechner. Jede Funktion kehrt nach begrenzter Zeit zurück, false = keine Antwort
bool st_i2c_anfang(uint8_t adresse);
bool st_i2c_byte(uint8_t b);
void st_i2c_ende(void);
void st_i2c_befreien(void);

typedef struct {
    uint8_t adresse;      // 0 = keins gefunden
    uint8_t sh1106;
    uint8_t kontrast;
    bool an;
    uint8_t alt[ST_FENSTER];  // steht so auf dem Glas
} st_oled_t;

bool st_oled_start(st_oled_t *o, uint8_t sh1106, uint8_t kontrast);  // sucht, stellt ein, löscht das ganze Glas, bleibt dunkel
bool st_oled_auffrischen(st_oled_t *o);                              // Einstellungen noch einmal, ohne Flackern
bool st_oled_an(st_oled_t *o, bool an);
bool st_oled_kontrast(st_oled_t *o, uint8_t kontrast);
bool st_oled_zeige(st_oled_t *o, const uint8_t neu[ST_FENSTER], bool alles);  // sendet nur, was sich änderte
