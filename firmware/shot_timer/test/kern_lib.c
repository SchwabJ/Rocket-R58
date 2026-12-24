// Der Kern als Bibliothek für bilder.py und geraet_test.py: dieselben Quellen, die auch der Chip bekommt
#include "st_oled.h"
void st_atem(void) {}
bool st_i2c_anfang(uint8_t a) { (void)a; return false; }
bool st_i2c_byte(uint8_t b) { (void)b; return false; }
void st_i2c_ende(void) {}
void st_i2c_befreien(void) {}
