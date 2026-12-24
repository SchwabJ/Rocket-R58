// Gesamttest, Update über CN4: Solange die Platine im Lader ist, spricht statt des Regelkerns der nachgebaute Chip aus lader_chip.h
// (C-Nachbau des Laders; den echten lader.s prüft nur firmware/original/test/hal). Eigene Übersetzungseinheit, weil lader_chip.h
// seine eigene Anlage mitbringt: Von ihr laufen hier nur der Chip und seine beiden Leitungen.
#include "gesamt_chip.h"
#include "lader_abbild.h"
#include "lader_chip.h"

static welt_t W;
static uint8_t NEU[2000], ALT[2000];

void gchip_neu(void)
{
    memset(&W, 0, sizeof W);
    lader_abbild_bauen(ALT, sizeof ALT, 0x0100, 1);
    lader_abbild_bauen(NEU, sizeof NEU, 0x0207, 2);
    memset(W.c.flash, 0xFF, sizeof W.c.flash);
    memcpy(W.c.flash, ALT, sizeof ALT);
    W.baud = 115200;
    W.erlaubt = true;
}
const uint8_t *gchip_abbild(size_t *n)
{
    *n = sizeof NEU;
    return NEU;
}
void gchip_einstieg(int64_t ms)   // der Kern hat BOOTLOADER angenommen: Merker gesetzt, Watchdog läuft ab
{
    W.ms = ms;
    W.zum_chip.n = W.zum_esp.n = 0;
    W.c.merker = true;
    neustart(&W, false);
}
void gchip_strom(bool an, int64_t ms)
{
    W.ms = ms;
    strom(&W, an);
}
void gchip_rein(const uint8_t *d, size_t n)   // Ankunft rechnet ab der Zeit des letzten gchip_takt()
{
    while (n) {
        const size_t k = n > 128 ? 128 : n;
        leiten(&W, &W.zum_chip, 0, d, k);
        d += k;
        n -= k;
    }
}
gchip_lage_t gchip_takt(int64_t ms, void (*raus)(const uint8_t *d, size_t n))
{
    while (W.ms < ms) {
        W.ms++;
        chip_takt(&W);
        const paket_t *p;
        while ((p = angekommen(&W, &W.zum_esp))) raus(p->d, p->n);
        if (W.c.lage == AUS) return GCHIP_AUS;
        if (W.c.lage == PROGRAMM) return GCHIP_PROGRAMM;
    }
    return GCHIP_LADER;
}
void gchip_strom_weg_nach(int vorgaenge) { W.c.strom_weg_bei = vorgaenge ? W.c.vorgang + vorgaenge : 0; }
int gchip_vorgaenge(void) { return W.c.vorgang; }
int gchip_schreiben(void) { return W.c.schreiben; }
uint16_t gchip_version(void) { return b16(W.c.flash + 10); }
uint32_t gchip_crc(void) { return b32(W.c.flash + 4); }
