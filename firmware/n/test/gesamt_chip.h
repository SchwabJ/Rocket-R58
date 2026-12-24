// Gesamttest: Schnittstelle zum nachgebauten Lader (gesamt_chip.c)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { GCHIP_LADER, GCHIP_PROGRAMM, GCHIP_AUS } gchip_lage_t;

void gchip_neu(void);                                   // Chip mit dem alten Programm
const uint8_t *gchip_abbild(size_t *n);                 // das neue Programm, das der ESP aufspielt
void gchip_einstieg(int64_t ms);
void gchip_strom(bool an, int64_t ms);
void gchip_rein(const uint8_t *d, size_t n);
gchip_lage_t gchip_takt(int64_t ms, void (*raus)(const uint8_t *d, size_t n));
void gchip_strom_weg_nach(int vorgaenge);               // Strom fällt beim so vielten Löschen oder Schreiben aus, 0 = nie
int gchip_vorgaenge(void);
int gchip_schreiben(void);
uint16_t gchip_version(void);
uint32_t gchip_crc(void);
