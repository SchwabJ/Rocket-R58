// Künstliches Abbild im Aufbau der Freigabe (firmware/original/hal/abbild.py): Kopf, etwas Code, Lader, Flash-Einstellungen,
// Vektoren, Füllmarke „voll“. Fast alles bleibt FF, damit ein Lauf am Chipmodell kurz ist. Nach loescher_kern.c einbinden.
#pragma once

static void bild_siegeln(uint8_t *flash)  // CRC-32 im Kopf nach einer Änderung am Programm
{
    const uint32_t c = crc32(&flash[8], 0x7800 - 8);
    for (int i = 0; i < 4; i++) flash[4 + i] = (uint8_t)(c >> (24 - 8 * i));
}

static void bild_bauen(uint8_t *flash, uint8_t *eeprom)
{
    memset(flash, 0xFF, 32768);
    static const uint8_t kopf[16] = {'R', '5', '8', 'H', 0, 0, 0, 0, 0x78, 0x00, 0x01, 0x00, 0x80, 0x28, 0x00, 0x01};
    memcpy(flash, kopf, sizeof kopf);
    for (uint32_t i = 16; i < 40; i += 3) {
        flash[i] = 0xCC;
        flash[i + 1] = 0x80;
        flash[i + 2] = 0x30;
    }
    for (uint32_t i = 40; i < 64; i++) flash[i] = (uint8_t)(i * 5 + 1);
    for (uint32_t i = 0x75F0; i < 0x7608; i++) flash[i] = (uint8_t)(i * 3);
    for (uint32_t i = 0x7800; i < 0x7818; i++) flash[i] = (uint8_t)(i * 7 + 2);  // Lader
    for (uint32_t i = 0x7DF8; i < 0x7E08; i++) flash[i] = (uint8_t)(i * 11);
    flash[0x7F7F] = 0xFE;
    flash[0x7FAC] = 0x66;
    flash[0x7FAD] = 0;
    flash[0x7FAE] = 1;
    for (uint32_t i = 0x7FB0; i < 0x7FFE; i += 2) flash[i] = 0x80;
    flash[0x7FFE] = 0xF8;
    flash[0x7FFF] = 0x00;
    bild_siegeln(flash);
    memset(eeprom, 0xFF, 256);
    for (uint32_t i = 0; i < 32; i++) {
        eeprom[192 + 2 * i] = (uint8_t)(16 + i);
        eeprom[193 + 2 * i] = (uint8_t)(~(16 + i) ^ 3);
    }
}

// Rockets gesperrter Chip, FSEC FC wie am echten
static void rocket_bauen(uint8_t *flash)
{
    for (uint32_t i = 0; i < 32768; i++) flash[i] = (uint8_t)(i * 7 ^ i >> 5 ^ 0x5A);
    memset(&flash[0x7F70], 0xFF, 15);
    flash[0x7F7F] = 0xFC;
}
