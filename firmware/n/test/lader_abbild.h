// Künstliches rocket_app.bin für die Tests: Kopf und Sprungtabelle nach HAL_K_* in firmware/original/hal/hal_konst.h (Big Endian),
// dahinter Zufall. Kein Programm, nie auf einen Chip spielen.
#pragma once
#include <stdint.h>
#include <string.h>

#include "rr_protokoll.h"

static void lader_abbild_crc(uint8_t *d, size_t n)
{
    const uint32_t crc = rr_crc32(0, d + 8, n - 8);
    for (int i = 0; i < 4; i++) d[4 + i] = (uint8_t)(crc >> (24 - 8 * i));
}

static void lader_abbild_bauen(uint8_t *d, size_t n, uint16_t version, unsigned saat)
{
    const uint16_t kopf[4] = {(uint16_t)n, version, 0x8028, 1};    // Länge, Version, Start, Aufbau
    memcpy(d, "R58H", 4);
    for (int i = 0; i < 4; i++) {
        d[8 + 2 * i] = (uint8_t)(kopf[i] >> 8);
        d[9 + 2 * i] = (uint8_t)kopf[i];
    }
    for (int i = 0; i < 8; i++) {
        d[16 + 3 * i] = 0xCC;
        d[17 + 3 * i] = 0x80;
        d[18 + 3 * i] = (uint8_t)(0x28 + 4 * i);
    }
    for (size_t i = 40; i < n; i++) d[i] = (uint8_t)((saat = saat * 1103515245u + 12345u) >> 16);
    lader_abbild_crc(d, n);
}
