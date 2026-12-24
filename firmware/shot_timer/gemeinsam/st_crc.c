#include "st_crc.h"

// Halbbyteweise mit Tabelle: Bit für Bit wäre der OLED-Chip fast eine Zeichenlänge lang beschäftigt und verlöre Zeichen
static const uint16_t halbe[16] = {0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
                                   0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF};

uint16_t st_crc_weiter(uint16_t c, const uint8_t *daten, uint16_t n)
{
    while (n--) {
        const uint8_t b = *daten++;
        c = (uint16_t)(c << 4) ^ halbe[(uint8_t)(c >> 12) ^ b >> 4];
        c = (uint16_t)(c << 4) ^ halbe[(uint8_t)(c >> 12) ^ (b & 0x0Fu)];
    }
    return c;
}

uint16_t st_crc(const uint8_t *daten, uint16_t n) { return st_crc_weiter(ST_CRC_ANFANG, daten, n); }
