/* Selbst geschriebenes Testprogramm mit bekannten Pins und Werten. Es bildet keine echte Software nach,
   sondern enthält je Fundstelle des Berichts genau einen Fall, dessen Ergebnis feststeht. */
#include <stdint.h>

#define R(a) (*(volatile uint8_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define EI __asm__("cli")
#define DI __asm__("sei")

#ifndef ANDERS
enum { VERSATZ = 1000, SOLL_KAFFEE = 96, SOLL_DAMPF = 124, FUELLZEIT_S = 120, ECO_S = 1800 };
#else       /* Gegenprobe: andere Werte und Pins, der Bericht darf die obigen dann nicht mehr nennen */
enum { VERSATZ = 700, SOLL_KAFFEE = 93, SOLL_DAMPF = 119, FUELLZEIT_S = 77, ECO_S = 2222 };
#endif

/* NTC gegen GND mit 3,3 kOhm nach VDD, 12 Bit, 0..150 Grad in Schritten von 5 (R25 = 50 kOhm, B = 3950) */
static const uint16_t ntc[31] = {
    4016, 3993, 3965, 3931, 3890, 3841, 3784, 3718, 3642, 3555, 3459, 3352, 3236, 3111, 2978,
    2839, 2695, 2548, 2399, 2251, 2104, 1961, 1822, 1689, 1562, 1442, 1329, 1224, 1126, 1035, 951};
static const uint8_t frage[7] = {0x5A, 0xA5, 0x06, 0x83, 0x10, 0x00, 0x03};
static const char kennung[] = "TESTGERAET 1.0";

static uint16_t soll_kaffee, soll_dampf, ist[2], sekunden, ruhe;
static uint8_t zustand, fehler, taste, blink;
static volatile uint8_t ms, empf[16], empf_n;
static uint8_t rahmen[40];

static void hund(void) {
    DI;
    R16(0x3032) = 0xA602;
    R16(0x3032) = 0xB480;
    EI;
}

static uint16_t crc16(const uint8_t *p, uint8_t n) {
    uint16_t c = 0xFFFF;
    while (n--) {
        uint8_t i;
        c ^= *p++;
        for (i = 0; i < 8; i++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
    }
    return c;
}

static void sende(uint8_t b) {
    while (!(R(0x3084) & 0x80)) hund();
    R(0x3087) = b;
}

static void dgus_schreibe(uint16_t vp, uint16_t w) {
    uint8_t i;
    uint16_t c;
    rahmen[0] = 0x5A;
    rahmen[1] = 0xA5;
    rahmen[2] = 7;
    rahmen[3] = 0x82;
    rahmen[4] = vp >> 8;
    rahmen[5] = (uint8_t)vp;
    rahmen[6] = w >> 8;
    rahmen[7] = (uint8_t)w;
    c = crc16(rahmen + 3, 5);
    rahmen[8] = (uint8_t)c;
    rahmen[9] = c >> 8;
    for (i = 0; i < 10; i++) sende(rahmen[i]);
}

static void dgus_frage(void) {
    uint8_t i;
    uint16_t c = crc16(frage + 3, 4);
    for (i = 0; i < 7; i++) sende(frage[i]);
    sende((uint8_t)c);
    sende(c >> 8);
}

static uint16_t adc(uint8_t kanal) {
    R(0x10) = kanal;
    while (!(R(0x10) & 0x80)) hund();
    return R16(0x14);
}

static uint16_t grad(uint16_t w) {
    uint8_t i;
    for (i = 0; i < 31; i++)
        if (w >= ntc[i]) break;
    return i * 5;
}

static uint8_t i2c_byte(uint8_t b) {
    R(0x3074) = b;
    while (!(R(0x3073) & 2)) hund();
    R(0x3073) = 2;
    return R(0x3073) & 1;
}

static void uhr_zeiger(uint8_t reg) {
    R(0x3072) = 0xB0;                      /* IICEN, MST, TX */
    i2c_byte(0xD0);
    i2c_byte(reg);
    R(0x3072) = 0x80;
}

static void eeprom_schreibe(uint8_t adr, uint8_t w) {
    R(0x3022) = 0; R(0x302A) = 0x12; R(0x302B) = 0;
    R(0x3022) = 1; R(0x302A) = 0x31; R(0x302B) = adr;
    R(0x3026) = 0x80;
    while (!(R(0x3026) & 0x80)) hund();
    R(0x3022) = 0; R(0x302A) = 0x11; R(0x302B) = 0;
    R(0x3022) = 1; R(0x302A) = 0x31; R(0x302B) = adr;
    R(0x3022) = 2; R(0x302A) = 0; R(0x302B) = w;
    R(0x3026) = 0x80;
    while (!(R(0x3026) & 0x80)) hund();
}

void takt(void) __interrupt(19) {          /* MTIM0 */
    uint8_t s = R(0x18);
    R(0x18) = 0x40;
    if (++ms == 250) { ms = 0; blink++; if (!(blink & 3)) { sekunden++; ruhe++; } }
    (void)s;
}

void empfang(void) __interrupt(24) {       /* SCI0 Empfang */
    uint8_t s = R(0x3084), b = R(0x3087);
    if (empf_n < 16) empf[empf_n++] = b;
    (void)s;
}

static void einrichten(void) {
    DI;
    R16(0x3032) = 0xC520;
    R16(0x3032) = 0xD928;
    R16(0x3034) = 1000;
    R(0x3031) = 0x01;
    R(0x3030) = 0xA0;
    R(0x3004) = 0x0C;
    R(0x3038) = 0x04;
    R(0x3039) = 0x00;
    R(0x01) |= 0x20;                       /* PTB5 zuerst high, dann Ausgang */
    R(0x30B1) |= 0x20;
    R(0x03) = 0;
    R(0x30B3) = 0x3F;                      /* PTD0..5 Ausgang */
    R(0x30B9) |= 0xC0;                     /* PTB6, PTB7 Eingang */
    R(0x30F1) |= 0x40;                     /* PTB6 Pull-up */
#ifndef ANDERS
    R(0x30BC) |= 0x01;                     /* PTE0 Eingang: Widerspruch zu pins.md */
#else
    R(0x30B4) |= 0x01;                     /* PTE0 Ausgang wie in pins.md */
#endif
    R(0x30B2) |= 0x04;                     /* PTC2 Ausgang: neu */
    R(0x30AC) = 0x03;                      /* ADP0, ADP1 analog */
    R(0x12) = 0x18;                        /* 12 Bit, lange Abtastung */
    R(0x3080) = 0; R(0x3081) = 9;          /* SCI0 */
    R(0x3083) = 0x2C;
    R(0x3090) = 0; R(0x3091) = 109;        /* SCI2 */
    R(0x3093) = 0x08;
    R(0x3071) = 0x1F;                      /* I2C: Teiler 240 */
    R(0x19) = 0x07; R(0x1B) = 130;         /* MTIM0: /128, 131 Schritte */
    R(0x18) = 0x40;
    R(0x3020) = 0x10;
    soll_kaffee = R(0x3100);
    soll_dampf = R(0x3101);
    if (soll_kaffee == 0xFF) {
        soll_kaffee = SOLL_KAFFEE;
        soll_dampf = SOLL_DAMPF;
        eeprom_schreibe(0, SOLL_KAFFEE);
        eeprom_schreibe(1, SOLL_DAMPF);
    }
    EI;
}

static void regeln(void) {
    if (ist[0] < soll_dampf) R(0x03) |= 0x20; else R(0x03) &= ~0x20;
    if (ist[1] < soll_kaffee) R(0x03) |= 0x10; else R(0x03) &= ~0x10;
    if (!(R(0x01) & 0x40)) { R(0x03) |= 0x01; R(0x01) &= ~0x20; }     /* Hebel: Pumpe und Triac */
    else { R(0x03) &= ~0x01; R(0x01) |= 0x20; }
    if (sekunden > FUELLZEIT_S) { fehler = 1; R(0x03) &= ~0x02; }
    if (ruhe >= ECO_S) zustand = 4;
    if (R(0x04) & 0x01) R(0x02) ^= 0x04;
}

static void bediene(void) {
    switch (taste) {
        case 1: zustand = 5; break;
        case 2: zustand = 7; break;
        case 3: soll_kaffee++; break;
        case 4: soll_kaffee--; break;
        case 5: soll_dampf++; break;
        case 6: soll_dampf--; break;
        case 7: blink = 0; break;
        case 8: fehler = 0; break;
        default: break;
    }
}

void main(void) {
    uint8_t i;
    einrichten();
    uhr_zeiger(0);
    for (i = 0; kennung[i]; i++) { while (!(R(0x3094) & 0x80)) ; R(0x3097) = kennung[i]; }
    for (;;) {
        hund();
        ist[0] = grad(adc(0));
        ist[1] = grad(adc(1));
        regeln();
        dgus_schreibe(0x1011, VERSATZ + ist[1]);
        dgus_schreibe(0x1012, VERSATZ + ist[0]);
        dgus_schreibe(0x1103, soll_kaffee);
        if (fehler) dgus_schreibe(0x1015, fehler);
        dgus_frage();
        if (empf_n >= 9) { taste = empf[8]; empf_n = 0; bediene(); }
    }
}
