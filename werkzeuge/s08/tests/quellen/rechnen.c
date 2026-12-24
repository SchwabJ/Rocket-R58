/* Rechenprobe für den Nachbau: 8/16/32 Bit, Gleitkomma, Division, Schieben, switch, Tabellen.
   Ergebnis liegt danach in ergebnis[], fertig = 0xA5. */
#include <stdint.h>
#include <stdlib.h>
#include <math.h>

volatile uint32_t ergebnis[24];
volatile uint8_t fertig;
static const int16_t tabelle[8] = {-300, -20, 0, 7, 99, 1000, 12345, 32767};
static uint8_t puffer[40];

static uint16_t crc16(const uint8_t *p, uint8_t n) {
    uint16_t c = 0xFFFF;
    while (n--) {
        uint8_t i;
        c ^= *p++;
        for (i = 0; i < 8; i++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
    }
    return c;
}

static int16_t wahl(uint8_t w, int16_t v) {
    switch (w) {
        case 0: return v + 3;
        case 1: return v - 700;
        case 2: return v * 5;
        case 3: return v / 3;
        case 4: return v % 7;
        case 5: return v << 2;
        case 6: return v >> 1;
        case 7: return -v;
        default: return 0;
    }
}

void main(void) {
    uint8_t i;
    volatile float f = 1.5f;
    volatile int32_t l = -123456L;
    volatile uint32_t u = 3000000000UL;
    for (i = 0; i < 40; i++) puffer[i] = (uint8_t)(i * 37 + (i >> 1));
    ergebnis[0] = crc16(puffer, 40);
    for (i = 0; i < 9; i++) ergebnis[1] += (uint16_t)wahl(i, tabelle[i & 7]);
    ergebnis[2] = (uint32_t)(l / 77);
    ergebnis[3] = (uint32_t)(l % 77);
    ergebnis[4] = u / 1234;
    ergebnis[5] = u % 1234;
    ergebnis[6] = u >> 5;
    ergebnis[7] = (uint32_t)(l >> 3);
    ergebnis[8] = (uint32_t)l * 1003;
    for (i = 0; i < 12; i++) f = f * 1.37f - 0.25f;
    ergebnis[9] = (uint32_t)f;
    f = 3950.0f * (1.0f / 298.15f - 1.0f / 373.15f);
    ergebnis[10] = (uint32_t)(expf(f) * 1000.0f);
    ergebnis[11] = (uint32_t)(logf(12.5f) * 1000.0f);
    ergebnis[12] = (uint32_t)(sqrtf(2.0f) * 10000.0f);
    ergebnis[13] = (uint8_t)(puffer[3] * puffer[4]) + (uint16_t)puffer[5] * puffer[6];
    ergebnis[14] = puffer[39] / puffer[2] + (puffer[38] % puffer[1]);
    fertig = 0xA5;
    for (;;) ;
}
