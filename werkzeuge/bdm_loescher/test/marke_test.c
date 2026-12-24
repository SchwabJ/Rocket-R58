// Was macht die eigene Software (firmware/original/kern, unverändert) beim ersten Start aus dem EEPROM, das der Löscher
// schreibt? Aufruf: marke_test <Datei mit 256 Byte>. Ausgabe: Füllmarke, geplante Marke, Fehlerbits
#include <stdio.h>

#include "or_kern.h"
#include "or_intern.h"

static uint8_t ee[256];
uint8_t or_eeprom_lesen(uint8_t a) { return ee[a]; }
void or_mini_senden(uint8_t b) { (void)b; }

int main(int n, char **v)
{
    FILE *d = n == 2 ? fopen(v[1], "rb") : NULL;
    if (!d || fread(ee, 1, 256, d) != 256) return 2;
    fclose(d);
    or_init(1);
    printf("marke=%u soll=%u verriegelt=%lX aktiv=%lX ee_fehler=%u\n", or_marke_ist, or_marke_soll, (unsigned long)or_verriegelt,
           (unsigned long)or_aktiv, or_ee_fehler);
    return 0;
}
