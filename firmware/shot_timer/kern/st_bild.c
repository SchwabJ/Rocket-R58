#include "st_bild.h"
#include "st_schrift.h"

// Alles steht schon in st_schrift.c an seinem Platz in den 64 x 64 Punkten des Betrachters. Hier wird nur noch verschoben.
#define ZUSTAND_ZWEI 33u    // Abstand der Symbole im Entwurf: Kantenlänge 29 + 4 und 23 + 2
#define ZUSTAND_DREI 25u
#define REIHE_LUECKE 5u
#define REST_AB 20u         // Restzeit: die Ziffern von st_mittel, halb so groß, um so viel nach unten
#define GEWICHT_AB 43u       // Gewicht: ebenso die Ziffern von st_klein, unter der Zeit
#define GEWICHT_RECHTS 25u  // Mitte der Zahl, samt dem „g“ dahinter, in doppelter Größe
#define GRAMM_AB 45u        // Oberkante der Zeile des „g“
#define OHNE_REST 12u       // so viel tiefer steht die Stoppuhr ohne Zahl
#define WORT_MITTE 22u      // so viel höher steht ein Wort ohne Symbol

static uint8_t *ziel;
static uint8_t drehung;
static uint8_t halb;        // 0 = volle Größe, sonst halb so groß und um so viel nach unten
static int8_t dx, dy;
static const uint8_t maske[8] = {1, 2, 4, 8, 16, 32, 64, 128};

static void setze(uint8_t u, uint8_t v)
{
    if (halb) {   // je vier Punkte werden einer
        u >>= 1;
        v = (uint8_t)((v >> 1) + halb);
    }
    int8_t x = (int8_t)u, y = (int8_t)v;
    if (drehung & 1u) {
        x = y;
        y = (int8_t)u;
        if (drehung == 1u) x = (int8_t)(63 - x);
        else y = (int8_t)(63 - y);
    } else if (drehung) {
        x = (int8_t)(63 - x);
        y = (int8_t)(63 - y);
    }
    x = (int8_t)(x + dx + 8);
    y = (int8_t)(y + dy);
    if (x < 0 || x >= (int8_t)ST_BREITE || y < 0 || y > 63) return;
    ziel[(uint16_t)((uint8_t)y >> 3) * ST_BREITE + (uint8_t)x] |= maske[(uint8_t)y & 7u];
}

static void form(const st_form_t *f, uint8_t du, uint8_t dv)
{
    const uint8_t *p = f->bits;
    uint8_t v = (uint8_t)(f->y + dv), gleich = 0;
    const uint8_t n = f->bytes;
    for (uint8_t z = f->hoehe; z; z--, v++) {
        if (!gleich) gleich = *p++;
        uint8_t u = (uint8_t)(f->x + du);
        for (uint8_t i = 0; i < n; i++, u = (uint8_t)(u + 8u)) {
            uint8_t b = p[i];
            for (uint8_t k = u; b; k++) {
                if (b & 0x80u) setze(k, v);
                b = (uint8_t)(b << 1);
            }
        }
        if (!--gleich) p += n;
        st_atem();
    }
}

static uint8_t rechts;      // hinter der letzten Ziffer von zahl()
static void zahl(uint16_t w, const st_ziffern_t *satz)
{
    uint8_t ziffer[3], n = 0;
    if (w > 99u) satz = &st_klein;
    do {
        ziffer[n++] = (uint8_t)(w % 10u);
        w /= 10u;
    } while (w && n < 3u);
    uint8_t u = (uint8_t)(satz->mitte - (uint8_t)(n * satz->breite) / 2u);
    if (halb) u = (uint8_t)(u + GEWICHT_RECHTS);
    while (n) {
        form(&satz->ziffer[ziffer[--n]], u, 0);
        u = (uint8_t)(u + satz->breite);
    }
    rechts = u;
}

// M:SS oder MM:SS, alles in doppelter Größe gerechnet
static void restzeit(uint16_t s)
{
    static const uint16_t stelle[4] = {600, 60, 10, 1};
    uint8_t u = s < 600u ? 2u * 8u : 2u * 1u;
    halb = REST_AB;
    for (uint8_t i = 0; i < 4u; i++) {
        uint8_t z = 0;
        for (; s >= stelle[i]; s = (uint16_t)(s - stelle[i])) z++;
        if (!i && !z) continue;
        form(&st_mittel.ziffer[z], u, 0);
        u = (uint8_t)(u + 28u);
        if (i == 1u) {
            form(&st_doppelpunkt, u, 0);
            u = (uint8_t)(u + 12u);
        }
    }
    halb = 0;
}

static uint8_t sprache;

static void wort(uint8_t w, uint8_t dv)
{
    const uint8_t *p = st_worte[sprache][w];
    uint8_t u = *p++, z;
    const uint8_t v = (uint8_t)(*p++ + dv);
    do {
        z = *p++;
        const st_zeichen_t *c = &st_buchstaben[z & 0x7Fu];
        form(&c->f, u, v);
        u = (uint8_t)(u + c->breite);
    } while (!(z & ST_LETZTES));
}

static uint8_t wie_viele(uint8_t laeuft)
{
    uint8_t n = 0;
    for (; laeuft; laeuft = (uint8_t)(laeuft >> 1)) n = (uint8_t)(n + (laeuft & 1u));
    return n;
}

static void zustand(uint8_t laeuft, uint8_t w)
{
    const uint8_t n = wie_viele(laeuft);
    wort(w, n ? 0 : (uint8_t)-WORT_MITTE);
    uint8_t u = n == 3u ? (uint8_t)-ZUSTAND_DREI : 0;
    for (uint8_t s = 0; s < ST_SYMBOLE; s++, laeuft = (uint8_t)(laeuft >> 1)) {
        if (!(laeuft & 1u)) continue;
        form(&st_symbole[s][(uint8_t)(n - 1u)], u, 0);
        u = (uint8_t)(u + (n == 2u ? ZUSTAND_ZWEI : ZUSTAND_DREI));
    }
}

static void reihe(uint8_t laeuft)
{
    uint8_t breit = 0, u;
    for (uint8_t s = 0; s < ST_SYMBOLE; s++)
        if (laeuft >> s & 1u) breit = (uint8_t)(breit + st_reihe_breite[s] + REIHE_LUECKE);
    if (!breit) return;
    u = (uint8_t)(32u - (uint8_t)(breit - REIHE_LUECKE) / 2u);
    for (uint8_t s = 0; s < ST_SYMBOLE; s++) {
        if (!(laeuft >> s & 1u)) continue;
        // Einzeln steht es in der Mitte: um den Abstand von dort zu seinem Platz verschieben
        form(&st_reihe[s], (uint8_t)(u - (uint8_t)(32u - st_reihe_breite[s] / 2u)), 0);
        u = (uint8_t)(u + st_reihe_breite[s] + REIHE_LUECKE);
    }
}

void st_zeichne(const st_bild_t *b, uint8_t fenster[ST_FENSTER])
{
    uint8_t *p = fenster;
    for (uint8_t s = ST_SEITEN; s; s--) {
        for (uint8_t i = ST_BREITE; i; i--) *p++ = 0;
        st_atem();
    }
    ziel = fenster;
    drehung = b->drehung;
    sprache = b->sprache;
    // Verschoben wird erst nach dem Drehen: dx und dy sind Richtungen des Betrachters und müssen mitgedreht werden
    switch (b->drehung) {
    case 0: dx = b->dx; dy = b->dy; break;
    case 1: dx = (int8_t)-b->dy; dy = b->dx; break;
    case 2: dx = (int8_t)-b->dx; dy = (int8_t)-b->dy; break;
    default: dx = b->dy; dy = (int8_t)-b->dx; break;
    }
    switch (b->art) {
    case ST_ART_LOGO: form(&st_logo, 0, 0); break;
    case ST_ART_ZUSTAND: zustand(b->laeuft, b->wort); break;
    case ST_ART_BEREIT:
        form(&st_bereit, 0, b->laeuft ? (uint8_t)-8 : 0);   // rückt für die Reihe darunter hoch
        reihe(b->laeuft);
        break;
    case ST_ART_BEZUG:
        zahl(b->sekunden, &st_mittel);
        if (b->gewicht < ST_GEWICHT) reihe(b->laeuft);
        else {
            halb = GEWICHT_AB;
            zahl(b->gewicht - ST_GEWICHT, &st_klein);
            halb = 0;
            form(&st_buchstaben[ST_GRAMM].f, (uint8_t)(rechts / 2u + 1u), GRAMM_AB);
        }
        break;
    case ST_ART_ENDE: zahl(b->sekunden, &st_gross); break;
    case ST_ART_FEHLER:
        form(&st_warnung, 0, 0);
        wort(ST_W_FEHLER, 0);
        break;
    case ST_ART_KEINE_DATEN:
        wort(ST_W_KEINE, (uint8_t)-(WORT_MITTE + 8u));
        wort(ST_W_DATEN, (uint8_t)-(WORT_MITTE - 8u));
        break;
    case ST_ART_VORWAERMEN: {
        const bool bekannt = b->sekunden <= ST_REST_MAX;
        form(&st_stoppuhr, 0, bekannt ? 0 : OHNE_REST);
        if (bekannt) restzeit(b->sekunden);
        wort(ST_W_VORWAERMEN, 0);
        break;
    }
    default: break;
    }
}
