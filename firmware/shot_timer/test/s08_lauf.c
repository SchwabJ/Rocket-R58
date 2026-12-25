// Läuft zweimal: auf dem Rechner und, mit SDCC übersetzt, in ucsim. Die Ausgabe muss Byte für Byte gleich sein.
#include "st_oled.h"
#include "st_schrift.h"

#ifdef __SDCC
volatile __xdata __at(0x7fff) uint8_t sif;  // Schnittstelle des Simulators: 'w' schreiben, 's' anhalten
static void aus(uint8_t b) { sif = 'w'; sif = b; }
#else
#include <stdio.h>
static void aus(uint8_t b) { putchar(b); }
#endif

void st_atem(void) {}
// Der Treiber schreibt hier statt auf den Bus in die Summe
static uint16_t summe;
static void dazu(uint8_t b) { summe = (uint16_t)((uint16_t)(summe << 1 | summe >> 15) ^ b); }
bool st_i2c_anfang(uint8_t a) { dazu(a); return a == 0x3D; }
bool st_i2c_byte(uint8_t b) { dazu(b); return true; }
void st_i2c_ende(void) { dazu(0xEE); }
void st_i2c_befreien(void) {}

static void wort(uint16_t w) { aus((uint8_t)(w >> 8)); aus((uint8_t)w); }

static uint8_t fenster[ST_FENSTER];
static st_logik_t l;
static st_oled_t o;
static st_empfaenger_t e;
static st_bild_t b;
static st_rahmen_t r, g;
static uint8_t z[ST_LAENGE];

static uint16_t fenstersumme(void)
{
    uint16_t s = 0;
    for (uint8_t i = 0; i < 8; i++) s = (uint16_t)(s * 31u + st_crc(&fenster[(uint16_t)i * ST_BREITE], ST_BREITE));
    return s;
}

static void lauf(void)
{
    uint16_t zufall = 1;
    st_logik_start(&l);
    aus((uint8_t)st_oled_start(&o, 1, 200));
    wort(summe);
    for (uint16_t n = 0; n < 260; n++) {
        // Lage, Zahl und Einstellungen wechseln, dazwischen fehlen Rahmen oder sind beschädigt
        zufall = (uint16_t)(zufall * 25173u + 13849u);
        r.lage = (uint8_t)((n / 13u) % ST_LAGEN);
        r.dauer_ds = r.lage == ST_BEZUG ? (uint16_t)(n * 37u) : (uint16_t)(zufall & 1023u);
        if (r.lage == ST_HEIZT && n % 3u) r.dauer_ds = n % 5u ? (uint16_t)(ST_REST | n * 23u) : 0xFFFFu;   // Vorwärmen, mit und ohne Restzeit
        r.laeuft = (uint8_t)(n * 7u) & ST_L_ALLE;
        if (st_vorwaermt(&r)) r.laeuft &= ST_L_KAFFEE | ST_L_DAMPF;
        r.helligkeit = (uint8_t)(n % 101u);
        r.drehung = (uint8_t)(n / 65u);
        r.sh1106 = 0;
        r.mitte_x = (int8_t)(n % 16u) - 8;
        r.mitte_y = (int8_t)((n / 3u) % 16u) - 8;
        r.halten_s = r.lage == ST_BEZUG && n & 1u ? (uint8_t)(ST_GEWICHT + (n * 5u) % 195u) : (uint8_t)(n % 3u);   // mit und ohne Gewicht
        aus((uint8_t)st_kodieren(&r, z));
        if ((zufall & 0x1C00u) == 0) z[zufall & 7u] ^= 0x10u;
        uint8_t da = 0;
        for (uint8_t i = 0; i < ST_LAENGE; i++) da = (uint8_t)(da + (st_empfange(&e, z[i], &g) == ST_KAM_RAHMEN));
        aus(da);
        if (da) st_logik_rahmen(&l, &g);
        for (uint8_t i = (uint8_t)(zufall >> 13); i; i--) st_logik_zehntel(&l);
        // zwischendurch eine andere Sprache
        if (n % 7u == 0) {
            aus((uint8_t)st_kodieren_sprache((uint8_t)(n % 6u), z));
            for (uint8_t i = 0; i < ST_LAENGE; i++)
                if (st_empfange(&e, z[i], &g) == ST_KAM_SPRACHE) l.sprache = st_sprache(&e);
        }
        st_logik_bild(&l, &b);
        aus(b.sprache);
        aus(b.art); aus(b.wort); aus(b.laeuft); wort(b.sekunden); aus(b.drehung); aus((uint8_t)b.dx); aus((uint8_t)b.dy); aus(b.gewicht);
        st_zeichne(&b, fenster);
        wort(fenstersumme());
        aus((uint8_t)st_oled_zeige(&o, fenster, (n & 31u) == 0));
        wort(summe);
    }
    // das letzte Bild ganz, damit ein Fehler sichtbar wird und nicht nur seine Summe
    for (uint16_t i = 0; i < ST_FENSTER; i++) aus(fenster[i]);
}

#ifdef __SDCC
void main(void)
{
    lauf();
    sif = 's';
    for (;;) {}
}
#else
int main(void) { lauf(); }
#endif
