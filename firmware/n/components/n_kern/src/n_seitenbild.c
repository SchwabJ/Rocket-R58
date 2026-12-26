// Seitenbilder je Sprache auspacken und als JPEG kodieren. Beschreibung in n_seitenbild.h, Gegenstück ist firmware/dwin/seitenbild.py.
#include "n_seitenbild.h"

#include <string.h>

#define KOPF 20
#define EINTRAG 68

static uint16_t w16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t w32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

uint32_t nsb_crc(const uint8_t *b, size_t n)                         // CRC-32 wie zlib
{
    static const uint32_t T[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
                                   0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *b++;
        c = c >> 4 ^ T[c & 15];
        c = c >> 4 ^ T[c & 15];
    }
    return ~c;
}

static const uint8_t *eintrag(const uint8_t *d, int nr) { return d + KOPF + w16(d + 18) + (size_t)nr * EINTRAG; }

bool nsb_pruefen(const uint8_t *d, size_t n)
{
    if (!d || n < KOPF || memcmp(d, "RSB1", 4) || w32(d + 4) != n || nsb_crc(d + 12, n - 12) != w32(d + 8)) return false;
    if (!d[16] || d[16] > NSB_SEITEN_MAX || d[17] != NSB_SPRACHEN || (size_t)KOPF + w16(d + 18) + d[16] * (size_t)EINTRAG > n) return false;
    for (int i = 0; i < d[16]; i++) {
        const uint8_t *e = eintrag(d, i);
        const uint32_t farben = w16(e + 2);
        if (!farben || farben > NSB_FARBEN_MAX || w32(e + 4) > n - 2 * farben) return false;
        for (int s = 0; s < NSB_SPRACHEN; s++)
            if (w32(e + 8 + 4 * s) > n || !w32(e + 28 + 4 * s) || w32(e + 28 + 4 * s) > NSB_JPEG_MAX) return false;
    }
    return true;
}

uint32_t nsb_kennung(const uint8_t *d) { return w32(d + 12); }
int nsb_anzahl(const uint8_t *d) { return d[16]; }

nsb_seite_t nsb_seite(const uint8_t *d, int nr)
{
    const uint8_t *e = eintrag(d, nr);
    nsb_seite_t s = {.seite = e[0]};
    for (int i = 0; i < NSB_SPRACHEN; i++) {
        s.laenge[i] = w32(e + 28 + 4 * i);
        s.crc[i] = w32(e + 48 + 4 * i);
    }
    return s;
}

// ------------------------------------------------------------------ Auspacken: adaptiver binärer Bereichskodierer (wie LZMA)
typedef struct {
    const uint8_t *p, *ende;
    uint32_t bereich, wert;
    uint16_t *m;                         // Wahrscheinlichkeit für 0 in 1/2048
} rc_t;

static void rc_an(rc_t *r, const uint8_t *p, const uint8_t *ende)
{
    r->p = p;
    r->ende = ende;
    r->bereich = 0xFFFFFFFFu;
    r->wert = 0;
    for (int i = 0; i < 5; i++) r->wert = r->wert << 8 | (r->p < ende ? *r->p++ : 0);
}

static inline int rc_bit(rc_t *r, uint32_t ort)
{
    uint16_t *q = &r->m[ort];
    const uint32_t grenze = (r->bereich >> 11) * *q;
    int bit;
    if (r->wert < grenze) {
        r->bereich = grenze;
        *q = (uint16_t)(*q + ((2048 - *q) >> 4));
        bit = 0;
    } else {
        r->wert -= grenze;
        r->bereich -= grenze;
        *q = (uint16_t)(*q - (*q >> 4));
        bit = 1;
    }
    if (r->bereich < 1u << 24) {
        r->bereich <<= 8;
        r->wert = r->wert << 8 | (r->p < r->ende ? *r->p++ : 0);
    }
    return bit;
}

#define M_GLEICH 0u                      // 16: wie das Grundbild?
#define M_LINKS 16u                      // 32: wie der Bildpunkt links?
#define M_OBEN 48u                       // 32: wie der darüber?
#define M_FARBE 80u                      // 64 Klassen des linken Nachbarn × 512

// x: Farbnummern, mit grund steht darin schon das Grundbild und wird an Ort und Stelle zur Sprache
static void auspacken(rc_t *r, uint16_t *x, int bits, bool grund)
{
    uint8_t zeile[NSB_BREITE + 2];       // gleich wie der Grund, letzte Zeile ab Spalte
    memset(zeile, 1, sizeof zeile);
    uint8_t g1 = 1, g2 = 1;
    for (uint32_t i = 0; i < NSB_BREITE * NSB_HOEHE; i++) {
        const uint32_t s = i % NSB_BREITE;
        const uint16_t w = i ? x[i - 1] : 0, n = i >= NSB_BREITE ? x[i - NSB_BREITE] : 0;
        if (grund) {
            const uint32_t k = g1 | (uint32_t)zeile[s] << 1 | (uint32_t)zeile[s + 1] << 2 | (uint32_t)g2 << 3;
            const uint8_t g = (uint8_t)rc_bit(r, M_GLEICH + k);
            zeile[s] = g;
            if (!s) zeile[NSB_BREITE] = g;   // rechts neben dem Rand steht, was in der nächsten Zeile ganz links steht
            g2 = g1;
            g1 = g;
            if (g) continue;
        }
        const uint16_t nw = i > NSB_BREITE ? x[i - NSB_BREITE - 1] : 0, no = i >= NSB_BREITE ? x[i - NSB_BREITE + 1] : 0, ww = i > 1 ? x[i - 2] : 0;
        const uint32_t k = (uint32_t)(w == n) | (uint32_t)(n == nw) << 1 | (uint32_t)(n == no) << 2 | (uint32_t)(w == ww) << 3 | (uint32_t)(w == nw) << 4;
        if (rc_bit(r, M_LINKS + k)) {
            x[i] = w;
            continue;
        }
        if (n != w && rc_bit(r, M_OBEN + k)) {
            x[i] = n;
            continue;
        }
        uint32_t t = 1;
        for (int b = bits; b-- > 0;) t = t << 1 | (uint32_t)rc_bit(r, M_FARBE + (uint32_t)(w >> 3) * NSB_FARBEN_MAX + t);
        x[i] = (uint16_t)(t & ((1u << bits) - 1));
    }
}

// ------------------------------------------------------------------ JPEG wie libjpeg: jccolor, jcsample (h2v2), jfdctint, jcdctmgr, jchuff
typedef struct {
    uint8_t *p, *ende;
    uint32_t puffer;
    int n;
    const uint8_t *quant[2];             // Zickzack-Reihenfolge, aus dem Kopf der Datei
    struct { uint16_t code[256]; uint8_t len[256]; } huff[2][2];   // [DC, AC][Helligkeit, Farbe]
    int dc[3];
    uint8_t y[NSB_FARBEN_MAX], cb[NSB_FARBEN_MAX], cr[NSB_FARBEN_MAX];
} jp_t;

static const uint8_t ZICKZACK[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                                     41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                                     30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

static void jp_byte(jp_t *j, uint8_t b)
{
    if (j->p < j->ende) *j->p = b;
    j->p++;
}

static void jp_bits(jp_t *j, uint32_t code, int len)
{
    j->puffer = j->puffer << len | code;
    j->n += len;
    while (j->n >= 8) {
        const uint8_t b = (uint8_t)(j->puffer >> (j->n - 8));
        jp_byte(j, b);
        if (b == 0xFF) jp_byte(j, 0);
        j->n -= 8;
    }
    j->puffer &= (1u << j->n) - 1;
}

static bool jp_kopf(jp_t *j, const uint8_t *k, size_t n)               // Tabellen aus dem Kopf holen
{
    size_t i = 2;
    int da = 0;
    while (i + 4 <= n && k[i] == 0xFF) {
        const size_t l = (size_t)k[i + 2] << 8 | k[i + 3];
        const uint8_t *p = k + i + 4, *e = k + i + 2 + l;
        if (e > k + n) return false;
        if (k[i + 1] == 0xDB)
            for (; p + 65 <= e; p += 65, da++) {
                if (p[0] > 1) return false;
                j->quant[p[0]] = p + 1;
            }
        if (k[i + 1] == 0xC4)
            while (p + 17 <= e) {
                const int art = p[0] >> 4, nr = p[0] & 15;
                if (art > 1 || nr > 1) return false;
                const uint8_t *w = p + 17;
                uint32_t code = 0;
                for (int len = 1; len <= 16; len++, code <<= 1)
                    for (int c = 0; c < p[len]; c++) {
                        j->huff[art][nr].code[*w] = (uint16_t)code++;
                        j->huff[art][nr].len[*w++] = (uint8_t)len;
                    }
                p = w;
                da++;
            }
        i += 2 + l;
    }
    return da == 6 && i == n;
}

#define F(x) ((int32_t)((x) * 8192 + 0.5))
#define RUND(x, n) (((x) + (1 << ((n) - 1))) >> (n))

static void fdct(int32_t *d)                                         // jfdctint.c: CONST_BITS 13, PASS1_BITS 2
{
    for (int lauf = 0; lauf < 2; lauf++) {
        const int s = lauf ? 8 : 1, weiter = lauf ? 1 : 8, r = lauf ? 13 + 2 : 13 - 2;
        for (int i = 0; i < 8; i++) {
            int32_t *p = d + i * weiter;
            const int32_t t0 = p[0] + p[7 * s], t7 = p[0] - p[7 * s], t1 = p[s] + p[6 * s], t6 = p[s] - p[6 * s];
            const int32_t t2 = p[2 * s] + p[5 * s], t5 = p[2 * s] - p[5 * s], t3 = p[3 * s] + p[4 * s], t4 = p[3 * s] - p[4 * s];
            const int32_t t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
            p[0] = lauf ? RUND(t10 + t11, 2) : (t10 + t11) * 4;
            p[4 * s] = lauf ? RUND(t10 - t11, 2) : (t10 - t11) * 4;
            int32_t z1 = (t12 + t13) * F(0.541196100);
            p[2 * s] = RUND(z1 + t13 * F(0.765366865), r);
            p[6 * s] = RUND(z1 - t12 * F(1.847759065), r);
            z1 = t4 + t7;
            int32_t z2 = t5 + t6, z3 = t4 + t6, z4 = t5 + t7;
            const int32_t z5 = (z3 + z4) * F(1.175875602);
            z1 *= -F(0.899976223);
            z2 *= -F(2.562915447);
            z3 = z3 * -F(1.961570560) + z5;
            z4 = z4 * -F(0.390180644) + z5;
            p[7 * s] = RUND(t4 * F(0.298631336) + z1 + z3, r);
            p[5 * s] = RUND(t5 * F(2.053119869) + z2 + z4, r);
            p[3 * s] = RUND(t6 * F(3.072711026) + z2 + z3, r);
            p[s] = RUND(t7 * F(1.501321110) + z1 + z4, r);
        }
    }
}

static int stellen(int v)                                            // so viele Bit braucht der Betrag
{
    int n = 0;
    for (v = v < 0 ? -v : v; v; v >>= 1) n++;
    return n;
}

// Das Display verliest seltene Symbole (Nullen davor, Bit des Werts), danach ist der Rest des Bildes verschoben und bunt. Benutzt werden nur
// die, die am Glas belegt sind: je Zahl der Nullen ein Bit je Länge, [0] Helligkeit, [1] Farbe. Aus werkzeuge/display_update/jpeg_symbole.py
static const uint16_t BELEGT[2][16] = {
    {0x7FF, 0x7FE, 0x1FE, 0x7FE, 0x0FE, 0x3FE, 0x0BE, 0x0FE, 0x03E, 0x0FE, 0x0FE, 0x03E, 0x006, 0x01E, 0x014, 0x000},
    {0x0FF, 0x0FE, 0x03E, 0x07E, 0x01E, 0x03E, 0x01E, 0x006, 0x006, 0x01E, 0x00E, 0x00E, 0x006, 0x00E, 0x01E, 0x003}};
static bool belegt(int t, int leer, int n) { return BELEGT[t][leer] >> n & 1; }

// Teilt die Reihe vor jedem anderen Symbol mit einer 1, so weit hinten wie möglich. Muss Byte für Byte jpeg_symbole.entschaerfen() entsprechen
static void umgehen(int32_t *z, int t)
{
    for (int i = 1, leer = 0; i < 64; i++) {
        if (!z[i]) {
            leer++;
            continue;
        }
        int ort = i, r = leer, n = stellen(z[i]);
        if (leer > 15 && !belegt(t, 15, 0)) {                         // F0: sechzehn Nullen ohne Wert
            ort = i - leer + 15;
            r = 15;
            n = 0;
        } else {
            r = leer & 15;
        }
        leer = 0;
        if (belegt(t, r, n)) continue;
        for (int v = 1; v <= r; v++)
            if (belegt(t, r - v, 1) && (!n || belegt(t, v - 1, n))) {
                z[ort - v] = 1;
                i = 0;                                               // noch einmal von vorn
                break;
            }
    }
}

static void block(jp_t *j, int32_t *d, int teil)
{
    const int t = teil > 0;
    fdct(d);
    int32_t z[64];
    for (int i = 0; i < 64; i++) {
        const int32_t q = j->quant[t][i] * 8, v = d[ZICKZACK[i]];
        z[i] = v < 0 ? -((-v + (q >> 1)) / q) : (v + (q >> 1)) / q;
    }
    umgehen(z, t);
    const int unter = z[0] - j->dc[teil];
    j->dc[teil] = z[0];
    int n = stellen(unter);
    jp_bits(j, j->huff[0][t].code[n], j->huff[0][t].len[n]);
    if (n) jp_bits(j, (uint32_t)(unter < 0 ? unter - 1 : unter) & ((1u << n) - 1), n);
    int leer = 0;
    for (int i = 1; i < 64; i++) {
        if (!z[i]) {
            leer++;
            continue;
        }
        for (; leer > 15; leer -= 16) jp_bits(j, j->huff[1][t].code[0xF0], j->huff[1][t].len[0xF0]);
        n = stellen(z[i]);
        const int s = leer << 4 | n;
        jp_bits(j, j->huff[1][t].code[s], j->huff[1][t].len[s]);
        jp_bits(j, (uint32_t)(z[i] < 0 ? z[i] - 1 : z[i]) & ((1u << n) - 1), n);
        leer = 0;
    }
    if (leer) jp_bits(j, j->huff[1][t].code[0], j->huff[1][t].len[0]);
}

static void farben_rechnen(jp_t *j, const uint8_t *f, int n)          // RGB565 in der Mitte der Stufe wie display_update.jpeg(), dann jccolor.c
{
#define G(x) ((int32_t)((x) * 65536 + 0.5))
    for (int i = 0; i < n; i++) {
        const uint16_t c = w16(f + 2 * i);
        const int32_t r = c >> 11 << 3 | 4, g = (c >> 5 & 63) << 2 | 2, b = (c & 31) << 3 | 4;
        j->y[i] = (uint8_t)((G(0.29900) * r + G(0.58700) * g + G(0.11400) * b + 32768) >> 16);
        j->cb[i] = (uint8_t)((-G(0.16874) * r - G(0.33126) * g + G(0.50000) * b + (128 << 16) + 32767) >> 16);
        j->cr[i] = (uint8_t)((G(0.50000) * r - G(0.41869) * g - G(0.08131) * b + (128 << 16) + 32767) >> 16);
    }
#undef G
}

static void kodieren(jp_t *j, const uint16_t *x)
{
    int32_t d[64];
    for (int my = 0; my < NSB_HOEHE; my += 16)
        for (int mx = 0; mx < NSB_BREITE; mx += 16) {
            const uint16_t *m = x + my * NSB_BREITE + mx;
            for (int b = 0; b < 4; b++) {
                const uint16_t *o = m + (b >> 1) * 8 * NSB_BREITE + (b & 1) * 8;
                for (int i = 0; i < 64; i++) d[i] = j->y[o[(i >> 3) * NSB_BREITE + (i & 7)]] - 128;
                block(j, d, 0);
            }
            for (int t = 1; t < 3; t++) {
                const uint8_t *f = t == 1 ? j->cb : j->cr;
                for (int i = 0; i < 64; i++) {                       // Mittel aus vier, gerundet abwechselnd mit 1 und 2
                    const uint16_t *o = m + (i >> 3) * 2 * NSB_BREITE + (i & 7) * 2;
                    d[i] = ((f[o[0]] + f[o[1]] + f[o[NSB_BREITE]] + f[o[NSB_BREITE + 1]] + 1 + (i & 1)) >> 2) - 128;
                }
                block(j, d, t);
            }
        }
    if (j->n) jp_bits(j, (1u << (8 - j->n)) - 1, 8 - j->n);
    jp_byte(j, 0xFF);
    jp_byte(j, 0xD9);
}

bool nsb_bauen(const uint8_t *d, int nr, int sprache, void *arbeit, uint8_t *aus)
{
    if (nr < 0 || nr >= nsb_anzahl(d) || sprache < 0 || sprache >= NSB_SPRACHEN) return false;
    const uint8_t *e = eintrag(d, nr), *ende = d + w32(d + 4), *farben = d + w32(e + 4);
    const int n = w16(e + 2);
    const uint32_t laenge = w32(e + 28 + 4 * sprache);
    int bits = 0;
    while (n > 1 << bits) bits++;
    uint16_t *x = arbeit;
    rc_t r = {.m = x + NSB_BREITE * NSB_HOEHE};
    for (uint32_t i = 0; i < NSB_MODELL; i++) r.m[i] = 1024;
    rc_an(&r, farben + 2 * n, ende);
    auspacken(&r, x, bits, false);
    rc_an(&r, d + w32(e + 8 + 4 * sprache), ende);
    auspacken(&r, x, bits, true);
    for (uint32_t i = 0; i < NSB_BREITE * NSB_HOEHE; i++)
        if (x[i] >= n) return false;

    jp_t *j = (jp_t *)(void *)r.m;       // das Modell ist fertig, sein Platz reicht für die Tabellen
    _Static_assert(sizeof(jp_t) <= NSB_MODELL * 2u, "Tabellen passen in das Modell");
    memset(j, 0, sizeof *j);
    const uint8_t *kopf = d + KOPF;
    const size_t kopf_n = w16(d + 18);
    if (kopf_n > laenge || !jp_kopf(j, kopf, kopf_n)) return false;
    memcpy(aus, kopf, kopf_n);
    j->p = aus + kopf_n;
    j->ende = aus + laenge;
    farben_rechnen(j, farben, n);
    kodieren(j, x);
    return j->p == j->ende && nsb_crc(aus, laenge) == w32(e + 48 + 4 * sprache);
}
