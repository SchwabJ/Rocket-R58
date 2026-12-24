#include "st_oled.h"

#define BEFEHLE 0x00u   // Steuerbyte: nur Befehle folgen [SSD1306 S. 20]
#define DATEN 0x40u     // nur Bilddaten folgen
#define ERSTE_SPALTE 24u

// Alle Werte sind nach dem Einschalten beschrieben, nichts hängt vom Zustand davor ab. 0xA1 und 0xC8: übliche Lage des Glases, gedreht
// wird im Bild. 0xD9 und 0xDB sind die Grundwerte der Datenblätter.
static const uint8_t gemeinsam[] = {0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0xA1, 0xC8, 0xDA, 0x12, 0xD9, 0x22, 0xA4, 0xA6};
static const uint8_t nur_ssd[] = {0x8D, 0x14, 0x20, 0x02, 0xDB, 0x20, 0x2E};  // Pumpe an, seitenweise, kein Rollen
static const uint8_t nur_sh[] = {0xAD, 0x8B, 0xDB, 0x35};                     // Pumpe an

static bool anfang(const st_oled_t *o, uint8_t steuer)
{
    return o->adresse && st_i2c_anfang(o->adresse) && st_i2c_byte(steuer);
}

static bool folge(const uint8_t *p, uint8_t n)
{
    for (; n; n--)
        if (!st_i2c_byte(*p++)) return false;
    return true;
}

static bool befehle(const st_oled_t *o, uint8_t a, uint8_t b, uint8_t n)
{
    const bool gut = anfang(o, BEFEHLE) && st_i2c_byte(a) && (n < 2u || st_i2c_byte(b));
    st_i2c_ende();
    return gut;
}

static bool einstellen(const st_oled_t *o)
{
    const bool gut = anfang(o, BEFEHLE) && folge(gemeinsam, sizeof gemeinsam) &&
                     (o->sh1106 ? folge(nur_sh, sizeof nur_sh) : folge(nur_ssd, sizeof nur_ssd)) && st_i2c_byte(0x81) && st_i2c_byte(o->kontrast);
    st_i2c_ende();
    return gut;
}

static bool stelle(const st_oled_t *o, uint8_t seite, uint8_t spalte)
{
    const bool gut = anfang(o, BEFEHLE) && st_i2c_byte((uint8_t)(0xB0u | seite)) && st_i2c_byte(spalte & 0x0Fu) &&
                     st_i2c_byte((uint8_t)(0x10u | spalte >> 4));
    st_i2c_ende();
    return gut;
}

bool st_oled_start(st_oled_t *o, uint8_t sh1106, uint8_t kontrast)
{
    o->sh1106 = sh1106;
    o->kontrast = kontrast;
    o->an = false;
    uint8_t *a = o->alt;
    for (uint8_t s = ST_SEITEN; s; s--) {
        for (uint8_t i = ST_BREITE; i; i--) *a++ = 0;
        st_atem();
    }
    for (o->adresse = 0x3Cu; o->adresse < 0x3Eu; o->adresse++) {
        if (!befehle(o, 0xAE, 0, 1)) continue;
        bool gut = einstellen(o);
        // Alle 132 Spalten. Der SSD1306 hat nur 128 und fängt danach wieder vorn an, das schadet nicht
        for (uint8_t s = 0; gut && s < ST_SEITEN; s++) {
            gut = stelle(o, s, 0) && anfang(o, DATEN);
            for (uint8_t x = 132; gut && x; x--) gut = st_i2c_byte(0);
            st_i2c_ende();
        }
        if (gut) return true;
        break;
    }
    o->adresse = 0;
    return false;
}

bool st_oled_auffrischen(st_oled_t *o) { return einstellen(o) && befehle(o, o->an ? 0xAF : 0xAE, 0, 1); }

bool st_oled_an(st_oled_t *o, bool an)
{
    o->an = an;
    return befehle(o, an ? 0xAF : 0xAE, 0, 1);
}

bool st_oled_kontrast(st_oled_t *o, uint8_t kontrast)
{
    o->kontrast = kontrast;
    return befehle(o, 0x81, kontrast, 2);
}

bool st_oled_zeige(st_oled_t *o, const uint8_t neu[ST_FENSTER], bool alles)
{
    const uint8_t *n = neu;
    uint8_t *a = o->alt;
    for (uint8_t s = 0; s < ST_SEITEN; s++, n += ST_BREITE, a += ST_BREITE) {
        uint8_t von = 0, bis = ST_BREITE;
        st_atem();
        if (!alles) {
            while (von < ST_BREITE && n[von] == a[von]) von++;
            if (von == ST_BREITE) continue;
            while (n[bis - 1u] == a[bis - 1u]) bis--;
        }
        bool gut = stelle(o, s, (uint8_t)(ERSTE_SPALTE + von + (o->sh1106 ? 2u : 0u))) && anfang(o, DATEN);
        for (uint8_t x = von; gut && x < bis; x++) {
            gut = st_i2c_byte(n[x]);
            if (gut) a[x] = n[x];
        }
        st_i2c_ende();
        if (!gut) return false;
    }
    return true;
}
