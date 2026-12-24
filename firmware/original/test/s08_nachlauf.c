// Nachlauf im S08-Simulator (ucsim, HCS08): spielt die Eingaben der Spur (or_test.c, spur_schreiben) in den mit SDCC
// übersetzten Kern und schreibt dessen Ausgaben heraus. test/s08_vergleich.py vergleicht sie Byte für Byte mit dem Host.
// So fallen Fehler auf, die nur mit 16-Bit-int, anderer Bytefolge oder festen Parameteradressen entstehen.
#include "hd_werte.h"

volatile __xdata __at(0x7fff) uint8_t sif;    // Schnittstelle des Simulators: 'r' lesen, 'w' schreiben, 's' anhalten
volatile __xdata __at(0x7ffe) uint8_t marke;  // Haltepunkte der Zeitmessung

static uint8_t ee[256];                       // zuerst leer wie in der Spur
uint8_t or_eeprom_lesen(uint8_t adr) { return ee[adr]; }
void or_mini_senden(uint8_t b) { (void)b; }

// RAM mit Muster füllen (der Chip startet mit beliebigem Inhalt), der Stapel liegt darüber
static void ram_fuellen(void) __naked
{
    __asm
    ldhx #0x0040
00001$:
    lda #0xA5
    sta ,x
    aix #1
    cphx #0x1000
    bne 00001$
    rts
    __endasm;
}

static uint8_t roh(void)
{
    sif = 'r';
    return sif;
}
// ucsim liefert für ein Byte 0xFF aus der Datei eine 0. Die Spur schreibt darum 0xFE und 0xFF als 0xFE, 0/1.
static uint8_t lies(void)
{
    uint8_t b = roh();
    return b == 0xFE ? (uint8_t)(0xFE + roh()) : b;
}
static void schreib(uint8_t b)
{
    sif = 'w';
    sif = b;
}

static uint8_t tx[256], ax[255];         // im Roh-Modus kommen bis zu 255 Byte je Takt fürs Display

void main(void)
{
    static uint8_t i, n, t, a, w, m;
    static uint32_t takte;
    static int16_t b;
    __xdata uint8_t *p;
    ram_fuellen();
    hd_werte();
    i = 0;
    do ee[i] = 0xFF;
    while (++i);
    takte = lies();
    takte |= (uint16_t)lies() << 8;
    takte |= (uint32_t)lies() << 16;
    for (i = 0; i < 4; i++) or_ein.jetzt_ms = (or_ein.jetzt_ms >> 8) | ((uint32_t)lies() << 24);
    or_init(lies());
    while (takte--) {
        for (i = 0; i < 4; i++) or_ein.jetzt_ms = (or_ein.jetzt_ms >> 8) | ((uint32_t)lies() << 24);
        for (i = 0; i < 2; i++) {
            or_ein.adc[i] = lies();
            or_ein.adc[i] |= (uint16_t)lies() << 8;
        }
        or_ein.sonde[0] = lies();
        or_ein.sonde[1] = lies();
        or_ein.sonde_roh[0] = lies();
        or_ein.sonde_roh[0] |= (uint16_t)lies() << 8;
        or_ein.sonde_roh[1] = 0xFFFF;
        or_ein.hebel = lies();
        if (or_ein.hebel & 0x80) {            // Netz war aus
            or_ein.hebel &= 0x7F;
            or_init(1);
        }
        n = lies();
        for (i = 0; i < n; i++) tx[i] = lies();
        m = lies();
        for (i = 0; i < m; i++) ax[i] = lies();
        marke = 1;                            // ab hier zählt die Rechenzeit eines Takts
        for (i = 0; i < n; i++) or_empfang(tx[i]);
        for (i = 0; i < m; i++) or_anz_empfang(ax[i]);
        a = or_takt();
        w = or_wdog_frei();
        t = 0;
        while (t < 255 && (b = or_senden()) >= 0) tx[t++] = (uint8_t)b;
        m = 0;
        while (m < sizeof(ax) && (b = or_anz_senden()) >= 0) ax[m++] = (uint8_t)b;
        marke = 2;
        schreib(a);
        schreib(w);
        schreib(t);
        for (i = 0; i < t; i++) schreib(tx[i]);
        schreib(m);
        for (i = 0; i < m; i++) schreib(ax[i]);
        if (or_eeprom_auftrag()) {
            ee[or_ee_adr] = or_ee_daten[0];
            ee[(uint8_t)(or_ee_adr + 1)] = or_ee_daten[1];
            or_eeprom_fertig(1);
        }
    }
    // Tiefster Stand des Stapels: erste veränderte Stelle unter 0x1000 (32 unberührte Byte in Folge beenden die Suche)
    p = (__xdata uint8_t *)0x1000;
    n = 0;
    b = 0x1000;
    while (n < 32) {
        p--;
        if (*p == 0xA5) n++;
        else {
            n = 0;
            b = (int16_t)(uint16_t)p;
        }
    }
    schreib((uint8_t)b);
    schreib((uint8_t)((uint16_t)b >> 8));
    sif = 's';
    for (;;) {}
}
