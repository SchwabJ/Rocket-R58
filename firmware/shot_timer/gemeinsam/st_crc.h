// CRC-16/CCITT-FALSE. Benutzen Programm, Lader und ESP.
#pragma once
#include <stdint.h>

#define ST_CRC_ANFANG 0xFFFFu
uint16_t st_crc_weiter(uint16_t c, const uint8_t *daten, uint16_t n);
uint16_t st_crc(const uint8_t *daten, uint16_t n);
