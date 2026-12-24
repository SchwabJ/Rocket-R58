// Nachbau des Displays an CN5 für den Gesamttest (gesamt_platine.c): DWIN T5 mit einem echten Satz (firmware/dwin/rocket/B_T5_eigen).
//   13TouchFile.bin  welche Tasten es auf welcher Seite gibt, was sie schreiben und wohin das Display dabei selbst blättert
//   22_Config.bin    Anfangswerte der Variablen nach dem Einschalten
// Den VP-Speicher und die Antworten rechnet n_emul.c (geprüft in emul_test.c).
// Eine Taste lässt sich nur drücken, wenn sie auf der gezeigten Seite wirklich vorhanden ist.
// Dazu der eigene Zufall (gleiche Saat = gleicher Lauf, auch auf anderen Rechnern) und die Störungen einer Leitung.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gesamt_regler.h"
#include "n_dgus.h"
#include "n_emul.h"

// ------------------------------------------------------------------ Zufall (xorshift64*)
static uint64_t z_stand = 1;
static void z_saat(uint64_t s) { z_stand = s * 0x9E3779B97F4A7C15u + 0x1234567u; if (!z_stand) z_stand = 1; }
static uint32_t z_neu(void)
{
    z_stand ^= z_stand >> 12;
    z_stand ^= z_stand << 25;
    z_stand ^= z_stand >> 27;
    return (uint32_t)((z_stand * 0x2545F4914F6CDD1Du) >> 32);
}
static int z_bis(int a, int b) { return a + (int)(z_neu() % (uint32_t)(b - a + 1)); }   // a…b
static bool z_je_million(uint32_t n) { return n && z_neu() % 1000000u < n; }
static void z_fuellen(uint8_t *p, int n) { while (n-- > 0) *p++ = (uint8_t)z_neu(); }

// ------------------------------------------------------------------ Eine Richtung einer Leitung
typedef struct {
    bool ab;                                    // Ader offen: nichts kommt an
    uint32_t bit, fehlt, doppelt, muell, riss;  // je Million Bytes: Bit gekippt, Byte weg, doppelt, Müll davor, Rest des Stücks weg
} st_t;
static size_t st_durch(const st_t *s, const uint8_t *d, size_t n, uint8_t *aus, size_t max)
{
    size_t a = 0;
    if (s->ab) return 0;
    if (!(s->bit | s->fehlt | s->doppelt | s->muell | s->riss)) {
        const size_t k = n < max ? n : max;
        if (k) memcpy(aus, d, k);
        return k;
    }
    for (size_t i = 0; i < n; i++) {
        if (z_je_million(s->riss)) break;
        if (z_je_million(s->muell))
            for (int k = z_bis(1, 40); k > 0 && a < max; k--) aus[a++] = (uint8_t)z_neu();
        if (z_je_million(s->fehlt)) continue;
        uint8_t b = d[i];
        if (z_je_million(s->bit)) b ^= (uint8_t)(1u << (z_neu() & 7));
        if (a < max) aus[a++] = b;
        if (z_je_million(s->doppelt) && a < max) aus[a++] = b;
    }
    return a;
}

// ------------------------------------------------------------------ Satz
typedef struct {
    uint16_t seite;
    int folge;             // Seite, auf die das Display selbst wechselt, -1 = keine
    uint16_t vp;
    uint16_t wert;         // Tastencode; beim Verstellen die Schrittweite
    int richtung;          // 0 = Wert schreiben, sonst Verstellen um ±Schritt
    int min, max;
} da_taste_t;
#define DA_TASTEN_MAX 2048
#define DA_SEITEN 100      // Satz: Bilder 00 bis 99
static da_taste_t da_tasten[DA_TASTEN_MAX];
static int da_tasten_n;
static uint8_t da_grund[131076];
static bool da_bild[DA_SEITEN];

static uint16_t da_w(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

static size_t da_datei(const char *satz, const char *name, uint8_t *p, size_t max)
{
    char pfad[600];
    snprintf(pfad, sizeof pfad, "%s/DWIN_SET/%s", satz, name);
    FILE *f = fopen(pfad, "rb");
    if (!f) return 0;
    const size_t n = fread(p, 1, max, f);
    fclose(f);
    return n;
}

static bool da_satz_laden(const char *satz)
{
    static uint8_t t[DA_TASTEN_MAX * 32 + 2];
    const size_t n = da_datei(satz, "13TouchFile.bin", t, sizeof t);
    if (da_datei(satz, "22_Config.bin", da_grund, sizeof da_grund) != sizeof da_grund || n < 34) return false;
    for (size_t i = 0; i + 32 <= n && !(t[i] == 0xFF && t[i + 1] == 0xFF); i += 32) {
        const uint8_t *e = t + i;
        da_taste_t *k = &da_tasten[da_tasten_n++];
        k->seite = da_w(e) & 0x3FF;
        k->folge = da_w(e + 10) == 0xFF00 ? -1 : da_w(e + 10);
        k->vp = da_w(e + 17);
        if (e[15] == 0x05) k->wert = da_w(e + 20);          // Tastencode zurückgeben
        else if (e[15] == 0x02) {                           // Schrittweise verstellen (DGUS-Leitfaden V4.3 §7.4)
            k->richtung = e[20] ? 1 : -1;
            k->wert = da_w(e + 22);
            k->min = (int16_t)da_w(e + 24);
            k->max = (int16_t)da_w(e + 26);
        } else return false;
        if (k->seite < DA_SEITEN) da_bild[k->seite] = true;
    }
    da_bild[0] = da_bild[3] = da_bild[8] = da_bild[88] = true;   // Startbild, Bezug, „kopiert“ und „Update“ haben keine Taste
    return da_tasten_n > 0;
}

// ------------------------------------------------------------------ Das Display
static struct {
    ne_t *e;
    dgus_parser_t z;
    bool strom;               // angesteckt und gestartet
    uint16_t seite;           // was es zeigt
    st_t rein, raus;          // Kern → Display, Display → Kern
    int antwort_takte;        // so viele Takte braucht eine Antwort
    uint8_t aus[1024];
    uint16_t aus_n;
    int aus_in;
    int64_t ms;
    long rahmen, tasten, seitenwechsel;
    long falsch;              // Regelverletzungen des Kerns auf der Leitung
    char falsch_text[120];
    bool luegt;               // meldet falsche Seiten: Der Kern darf sie zurückschicken, ohne dass das ein Verstoß ist
    bool esp_vps;             // der ESP schreibt durch den Kern (RR_ANZ_SCHREIBEN), seine VPs sind erlaubt
} DA;

static void da_beanstanden(const char *t, unsigned a, unsigned b)
{
    if (!DA.falsch++) snprintf(DA.falsch_text, sizeof DA.falsch_text, "%s (%04X, %u)", t, a, b);
}

// Erlaubte Adressen: was der Kern selbst schreibt, dazu die Bereiche des ESP
static bool da_vp_erlaubt(uint16_t v)
{
    if (v == 0x0082 || v == 0x0083 || v == 0x0084 || v == 0x0085 || (v >= 0x1000 && v <= 0x1002) || (v >= 0x1010 && v <= 0x101E) ||
        (v >= 0x1100 && v <= 0x1106) || (v >= 0x1200 && v <= 0x1204))
        return true;
    return DA.esp_vps && ((v >= 0x1107 && v <= 0x1123) || (v >= 0x3000 && v <= 0x3FFF));
}

static uint16_t da_crc(const uint8_t *p, size_t n)   // CRC-16/Modbus, eigene Rechnung
{
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1);
    }
    return c;
}

static void da_rahmen(void *ctx, dgus_art_t art, const uint8_t *f, uint16_t n)
{
    (void)ctx;
    if (art != DGUS_ART_RAHMEN || n < 8) return;
    // Die Prüfsumme ist im Display fest eingeschaltet. n_emul.c nähme auch Rahmen ohne an
    if (da_crc(f + 3, (size_t)n - 5) != (uint16_t)(f[n - 2] | f[n - 1] << 8)) return;
    DA.rahmen++;
    const uint16_t v = da_w(f + 4);
    if (DA.aus_n) da_beanstanden("zweiter Rahmen vor der Antwort", v, DA.aus_n);
    if (f[3] == 0x82) {
        for (uint16_t i = 0; i < (n - 8) / 2; i++)
            if (!da_vp_erlaubt((uint16_t)(v + i))) da_beanstanden("Kern schreibt fremde Variable", (unsigned)(v + i), da_w(f + 6 + 2 * i));
    }
    const uint32_t w = DA.e->z.seitenwechsel;
    uint8_t a[DGUS_MAX];
    const uint16_t an = ne_rahmen(DA.e, f, n, DA.ms, a, sizeof a);
    if (DA.e->z.seitenwechsel != w) {
        if (DA.e->seite >= DA_SEITEN || !da_bild[DA.e->seite]) DA.luegt ? (void)0 : da_beanstanden("Kern wählt eine Seite, die der Satz nicht hat", 0x0084, DA.e->seite);
        else DA.seite = DA.e->seite;
        DA.seitenwechsel++;
    }
    if (an && DA.aus_n + an <= sizeof DA.aus) {
        memcpy(DA.aus + DA.aus_n, a, an);
        DA.aus_n = (uint16_t)(DA.aus_n + an);
        DA.aus_in = DA.antwort_takte;
    }
}

static void da_takt(void)   // Haken des Reglers, nach jedem Takt des Kerns
{
    uint8_t b[256], c[600];
    size_t n = 0;
    int x;
    DA.ms += 10;
    while (n < 115 && (x = regler_anz_holen()) >= 0) b[n++] = (uint8_t)x;   // 115200 Baud: 115 Byte je 10 ms
    if (!DA.strom) {
        DA.aus_n = 0;
        return;
    }
    n = st_durch(&DA.rein, b, n, c, sizeof c);
    for (size_t i = 0; i < n; i++) dgus_parser_rein(&DA.z, c[i], (uint32_t)(DA.ms * 1000));
    dgus_parser_ruhe(&DA.z, (uint32_t)(DA.ms * 1000) + 5000, 3000);
    if (!DA.aus_n || --DA.aus_in > 0) return;
    n = st_durch(&DA.raus, DA.aus, DA.aus_n, c, sizeof c);
    DA.aus_n = 0;
    for (size_t i = 0; i < n; i++) regler_anz_geben(c[i]);
}

static void da_ohne_kern(void)      // das Mainboard steht oder ist aus: Es kommt nichts, eine offene Antwort verfällt
{
    DA.ms += 10;
    DA.aus_n = 0;
}

static void da_einschalten(void)   // Strom an: Seite 0, Variablen aus 22_Config.bin
{
    if (!DA.e) DA.e = ne_neu();
    ne_neu_beginnen(DA.e);
    dgus_parser_init(&DA.z, da_rahmen, NULL);
    for (uint32_t v = 0; v < 0x10000; v++) {
        const uint16_t w = da_w(da_grund + 2 * v);
        if (w) ne_wort_setzen(DA.e, (uint16_t)v, w);
    }
    DA.strom = true;
    DA.seite = 0;
    DA.aus_n = 0;
    if (!DA.antwort_takte) DA.antwort_takte = 1;
}
static void da_ausschalten(void) { DA.strom = false; }
static void da_unsinn(int n)   // Display schickt Zufallsbytes
{
    while (n-- > 0) regler_anz_geben((uint8_t)z_neu());
}
// Gültiger Rahmen mit beliebigem Inhalt vom Display: falsche Seite, falsche Taste, falsche Länge
static void da_falscher_rahmen(void)
{
    uint8_t f[40] = {0x5A, 0xA5};
    const int nutz = z_bis(0, 3) ? 10 : z_bis(3, 30);
    f[3] = z_bis(0, 5) ? 0x83 : (uint8_t)z_neu();
    f[4] = z_bis(0, 5) ? 0x10 : (uint8_t)z_neu();
    f[5] = z_bis(0, 5) ? 0 : (uint8_t)z_neu();
    f[6] = z_bis(0, 5) ? 3 : (uint8_t)z_neu();
    for (int i = 7; i < 3 + nutz; i++) f[i] = (i & 1) && z_bis(0, 4) ? 0 : (uint8_t)z_neu();
    const uint16_t c = da_crc(f + 3, (size_t)nutz);
    f[2] = (uint8_t)(nutz + 2);
    f[3 + nutz] = (uint8_t)c;
    f[4 + nutz] = (uint8_t)(c >> 8);
    for (int i = 0; i < 5 + nutz; i++) regler_anz_geben(f[i]);
}

static uint16_t da_vp(uint16_t v) { return ne_wort(DA.e, v); }

static void da_druecken(const da_taste_t *k)
{
    int w = k->wert;
    if (k->richtung) {
        w = (int16_t)da_vp(k->vp) + k->richtung * k->wert;
        if (w < k->min) w = k->min;
        if (w > k->max) w = k->max;
    }
    ne_wort_setzen(DA.e, k->vp, (uint16_t)w);
    if (k->folge >= 0) DA.seite = (uint16_t)k->folge;
    DA.tasten++;
}
static const da_taste_t *da_suchen(uint16_t vp, uint16_t wert)
{
    for (int i = 0; i < da_tasten_n; i++)
        if (da_tasten[i].seite == DA.seite && da_tasten[i].vp == vp && da_tasten[i].wert == wert && !da_tasten[i].richtung) return &da_tasten[i];
    return NULL;
}
static bool da_schreiben(uint16_t vp, uint16_t wert)   // eine Taste, die diesen Wert schreibt. false = gibt es auf der Seite nicht
{
    const da_taste_t *k = DA.strom ? da_suchen(vp, wert) : NULL;
    if (k) da_druecken(k);
    return k != NULL;
}
static bool da_taste(uint16_t code) { return da_schreiben(0x1000, code); }
static bool da_blaettern(uint16_t seite) { return da_schreiben(0x1001, seite); }
static const da_taste_t *da_zufallstaste(void)   // irgendeine Taste der gezeigten Seite, NULL = keine
{
    int n = 0;
    for (int i = 0; i < da_tasten_n; i++) n += da_tasten[i].seite == DA.seite;
    if (!DA.strom || !n) return NULL;
    int w = z_bis(1, n);
    for (int i = 0; i < da_tasten_n; i++)
        if (da_tasten[i].seite == DA.seite && !--w) return &da_tasten[i];
    return NULL;
}
