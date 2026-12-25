// Prüft Protokoll, Ablauf, Zeichnen und OLED-Treiber auf dem Rechner. Aufruf: kern_test
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "st_oled.h"
#include "st_protokoll.h"
#include "st_schrift.h"

static int fehler, pruefungen;
#define P(b) do { pruefungen++; if (!(b)) { fehler++; printf("FEHLER %s:%d: %s\n", __func__, __LINE__, #b); } } while (0)

// ------------------------------------------------------------------ Nachbau des Glases
static struct {
    uint8_t ram[8][132];
    uint8_t adresse, spalte, seite, spalten, teil, wartet, an, pumpe, kontrast;
    bool da, dran, steuer, daten;
    unsigned bytes, unbekannt, pumpe_vor_an;
} g;
static unsigned atem;
void st_atem(void) { atem++; }

static void befehl(uint8_t b)
{
    if (g.wartet) {
        const uint8_t w = g.wartet;
        g.wartet = 0;
        if (w == 0x81) g.kontrast = b;
        if (w == 0x8D) g.pumpe = b == 0x14;
        if (w == 0xAD) g.pumpe = b == 0x8B;
        return;
    }
    const bool sh = g.spalten == 132;
    if (b <= 0x0F) g.spalte = (g.spalte & 0xF0) | b;
    else if (b <= 0x1F) g.spalte = (uint8_t)((g.spalte & 0x0F) | b << 4);
    else if (b >= 0xB0 && b <= 0xB7) g.seite = b & 7;
    else if (b == 0xAE) g.an = 0;
    else if (b == 0xAF) { g.an = 1; if (!g.pumpe) g.pumpe_vor_an++; }
    else if (b == 0x81 || b == 0xA8 || b == 0xD3 || b == 0xD5 || b == 0xD9 || b == 0xDA || b == 0xDB) g.wartet = b;
    else if (b == (sh ? 0xAD : 0x8D) || (!sh && b == 0x20)) g.wartet = b;
    else if (b == 0x40 || b == 0xA1 || b == 0xC8 || b == 0xA4 || b == 0xA6 || (!sh && b == 0x2E)) {}
    else g.unbekannt++;
}
bool st_i2c_anfang(uint8_t a)
{
    P(!g.dran);
    g.dran = true;
    g.steuer = true;
    return g.da && a == g.adresse;
}
bool st_i2c_byte(uint8_t b)
{
    P(g.dran);
    if (!g.da) return false;
    g.bytes++;
    if (g.steuer) {
        P(b == 0x00 || b == 0x40);
        g.daten = b == 0x40;
        g.steuer = false;
    } else if (g.daten) {
        if (g.spalte < g.spalten) g.ram[g.seite][g.spalte] = b;
        g.spalte = g.spalte + 1 >= g.spalten ? 0 : g.spalte + 1;
    } else befehl(b);
    return true;
}
void st_i2c_ende(void) { g.dran = false; }
void st_i2c_befreien(void) { g.dran = false; }
static void glas(uint8_t spalten, uint8_t adresse)
{
    memset(&g, 0, sizeof g);
    memset(g.ram, 0x5A, sizeof g.ram);  // nach dem Einschalten steht Zufall im RAM
    g.spalten = spalten; g.adresse = adresse; g.da = true;
}

// ------------------------------------------------------------------ Protokoll
static const st_rahmen_t muster = {ST_BEZUG, 274, ST_L_PUMPE | ST_L_KAFFEE, 80, 1, 1, -3, 2, 20};
static bool gleich(const st_rahmen_t *a, const st_rahmen_t *b)
{
    return a->lage == b->lage && a->dauer_ds == b->dauer_ds && a->laeuft == b->laeuft && a->helligkeit == b->helligkeit && a->drehung == b->drehung &&
           a->sh1106 == b->sh1106 && a->mitte_x == b->mitte_x && a->mitte_y == b->mitte_y && a->halten_s == b->halten_s;
}
static void protokoll(void)
{
    P(st_crc((const uint8_t *)"123456789", 9) == 0x29B1);  // veröffentlichter Prüfwert von CRC-16/CCITT-FALSE
    uint8_t z[ST_LAENGE];
    P(st_kodieren(&muster, z));
    const uint8_t soll[10] = {0xA5, 2, 3, 1, 18, 5, 80, 0x05, 0xD2, 20};
    P(memcmp(z, soll, 10) == 0);
    st_empfaenger_t e = {0};
    st_rahmen_t r = {0};
    int n = 0;
    for (unsigned i = 0; i < ST_LAENGE; i++) n += st_empfange(&e, z[i], &r);
    P(n == 1 && gleich(&r, &muster));
    // Jedes einzelne gekippte Bit fällt auf
    for (unsigned b = 0; b < ST_LAENGE * 8; b++) {
        uint8_t k[ST_LAENGE];
        memcpy(k, z, sizeof k);
        k[b / 8] ^= (uint8_t)(1u << b % 8);
        st_empfaenger_t e2 = {0};
        int m = 0;
        for (unsigned i = 0; i < ST_LAENGE; i++) m += st_empfange(&e2, k[i], &r);
        P(m == 0);
        // und der nächste heile Rahmen kommt an
        for (unsigned i = 0; i < ST_LAENGE; i++) m += st_empfange(&e2, z[i], &r);
        P(m == 1 && gleich(&r, &muster));
    }
    // Einstieg mitten im Rahmen, dazu Müll und falsche Kennungen
    for (unsigned ab = 1; ab < ST_LAENGE; ab++) {
        st_empfaenger_t e2 = {0};
        int m = 0;
        for (unsigned i = ab; i < ST_LAENGE; i++) m += st_empfange(&e2, z[i], &r);
        m += st_empfange(&e2, 0xA5, &r) + st_empfange(&e2, 0xA5, &r);
        for (unsigned i = 0; i < ST_LAENGE; i++) m += st_empfange(&e2, z[i], &r);
        P(m == 1);
    }
    // Zufall: 2 Mio. Byte ergeben keinen Rahmen, danach geht es weiter
    srand(1);
    st_empfaenger_t e3 = {0};
    int m = 0;
    for (long i = 0; i < 2000000; i++) m += st_empfange(&e3, (uint8_t)(rand() >> 7), &r);
    P(m == 0);
    for (int w = 0; w < 2; w++) for (unsigned i = 0; i < ST_LAENGE; i++) m += st_empfange(&e3, z[i], &r);
    P(m >= 1);
    // Sprache: eigener Rahmen, r bleibt unberührt. Version 4 und älter verwerfen ihn an der Lage und nehmen den nächsten Rahmen
    uint8_t s[ST_LAENGE];
    P(!st_kodieren_sprache(ST_SPRACHEN, s));
    for (uint8_t w = 0; w < ST_SPRACHEN; w++) {
        P(st_kodieren_sprache(w, s) && s[2] >= ST_LAGEN && s[1] == ST_VERSION);
        st_empfaenger_t e6 = {0};
        st_rahmen_t vor = r;
        uint8_t was = 0;
        for (unsigned i = 0; i < ST_LAENGE; i++) was |= st_empfange(&e6, s[i], &r);
        P(was == ST_KAM_SPRACHE && st_sprache(&e6) == w && !memcmp(&vor, &r, sizeof r));
        for (unsigned i = was = 0; i < ST_LAENGE; i++) was |= st_empfange(&e6, z[i], &r);
        P(was == ST_KAM_RAHMEN);
        for (unsigned b = 0; b < ST_LAENGE * 8; b++) {
            uint8_t k[ST_LAENGE];
            memcpy(k, s, sizeof k);
            k[b / 8] ^= (uint8_t)(1u << b % 8);
            st_empfaenger_t e7 = {0};
            for (unsigned i = was = 0; i < ST_LAENGE; i++) was |= st_empfange(&e7, k[i], &r);
            P(!was);
        }
    }
    s[3] = ST_SPRACHEN;
    s[10] = (uint8_t)(st_crc(s, 10) >> 8), s[11] = (uint8_t)st_crc(s, 10);
    st_empfaenger_t e8 = {0};
    for (unsigned i = 0; i < ST_LAENGE; i++) P(st_empfange(&e8, s[i], &r) == ST_NICHTS);
    // Werte außerhalb: weder gesendet noch angenommen, auch nicht mit richtiger CRC
    st_rahmen_t f = muster;
    f.lage = ST_LAGEN; P(!st_kodieren(&f, z)); f = muster;
    f.laeuft = 16; P(!st_kodieren(&f, z)); f = muster;
    f.helligkeit = 101; P(!st_kodieren(&f, z)); f = muster;
    f.drehung = 4; P(!st_kodieren(&f, z)); f = muster;
    f.sh1106 = 2; P(!st_kodieren(&f, z)); f = muster;
    f.mitte_x = 8; P(!st_kodieren(&f, z)); f = muster;
    f.mitte_y = -9; P(!st_kodieren(&f, z));
    const struct { uint8_t ort, wert; } schlecht[] = {{1, 1}, {2, ST_LAGEN}, {5, 16}, {6, 101}, {7, 0x08}, {7, 0x80}};
    for (unsigned s = 0; s < sizeof schlecht / sizeof *schlecht; s++) {
        st_kodieren(&muster, z);
        z[schlecht[s].ort] = schlecht[s].wert;
        const uint16_t c = st_crc(z, 10);
        z[10] = (uint8_t)(c >> 8); z[11] = (uint8_t)c;
        st_empfaenger_t e4 = {0};
        int k = 0;
        for (int w = 0; w < 10; w++) for (unsigned i = 0; i < ST_LAENGE; i++) k += st_empfange(&e4, z[i], &r);
        P(k == 0);
        // Danach fängt er sich von selbst, so auch eine ältere Anzeige, die eine neue Lage nicht kennt
        st_kodieren(&muster, z);
        for (unsigned i = 0; i < ST_LAENGE; i++) k += st_empfange(&e4, z[i], &r);
        P(k == 1 && gleich(&r, &muster));
    }
    // Befehl für diesen Chip erkannt, für einen anderen nicht
    uint8_t c[ST_LAENGE] = {ST_KENNUNG, ST_BEFEHL, ST_B_FRAGE, ST_TYP};
    for (int fremd = 0; fremd < 2; fremd++) {
        c[3] = (uint8_t)(ST_TYP + fremd);
        const uint16_t p = st_crc(c, 10);
        c[10] = (uint8_t)(p >> 8); c[11] = (uint8_t)p;
        st_empfaenger_t e5 = {0};
        uint8_t was = 0;
        for (unsigned i = 0; i < ST_LAENGE; i++) was |= st_empfange(&e5, c[i], &r);
        P(was == (fremd ? ST_NICHTS : ST_KAM_BEFEHL));
    }
}

// ------------------------------------------------------------------ Ablauf
static st_logik_t l;
static st_bild_t b;
static st_rahmen_t lage(uint8_t was, uint16_t ds, uint8_t laeuft)
{
    return (st_rahmen_t){was, ds, laeuft, 80, 0, 0, 0, 0, 20};
}
static void sende(uint8_t was, uint16_t ds, uint8_t laeuft)
{
    const st_rahmen_t r = lage(was, ds, laeuft);
    st_logik_rahmen(&l, &r);
    st_logik_zehntel(&l);
    st_logik_bild(&l, &b);
}
static void warte(unsigned ds)
{
    while (ds--) st_logik_zehntel(&l);
    st_logik_bild(&l, &b);
}
static bool ist(uint8_t art, uint8_t wort, uint8_t laeuft) { return b.art == art && b.wort == wort && b.laeuft == laeuft; }
#define PU ST_L_PUMPE
#define FU ST_L_FUELLT
#define KA ST_L_KAFFEE
#define DA ST_L_DAMPF
static void ablauf(void)
{
    // Logo ab dem Einschalten, bis Daten kommen, und mindestens 2 s
    st_logik_start(&l);
    warte(0); P(b.art == ST_ART_LOGO);
    warte(ST_ERSTE_MELDUNG_DS - 1); P(b.art == ST_ART_LOGO);
    warte(1); P(b.art == ST_ART_KEINE_DATEN);
    st_logik_start(&l);
    warte(5); sende(ST_HEIZT, 0, KA); P(b.art == ST_ART_LOGO);
    for (int i = 0; i < 20; i++) sende(ST_HEIZT, 0, KA);
    P(ist(ST_ART_ZUSTAND, ST_W_HEIZT, KA));
    // Die Kessel wechseln sich alle 3 s ab: Beide Symbole stehen ruhig
    for (int i = 0; i < 300; i++) { sende(ST_HEIZT, 0, i / 30 % 2 ? KA : DA); if (i > 30) P(ist(ST_ART_ZUSTAND, ST_W_HEIZT, KA | DA)); }
    for (int i = 0; i < 51; i++) sende(ST_HEIZT, 0, DA);
    P(ist(ST_ART_ZUSTAND, ST_W_HEIZT, DA));
    for (int i = 0; i < 51; i++) sende(ST_BEREIT, 0, 0);
    P(ist(ST_ART_BEREIT, 0, 0));
    sende(ST_BEREIT, 0, KA); P(ist(ST_ART_BEREIT, 0, KA));
    sende(ST_BEREIT, 0, PU | FU); P(ist(ST_ART_ZUSTAND, ST_W_FUELLT, FU | KA));
    sende(ST_BEREIT, 0, PU); P(ist(ST_ART_ZUSTAND, ST_W_PUMPE, PU | KA));
    // Bezug: ganze Sekunden, abgerundet, nie rückwärts, das Füllventil hat dabei kein Symbol
    unsigned vor = 0;
    for (uint16_t t = 0; t <= 274; t++) {
        sende(ST_BEZUG, t, PU | FU | DA);
        P(b.art == ST_ART_BEZUG && b.sekunden == t / 10 && b.sekunden >= vor && !(b.laeuft & FU));
        vor = b.sekunden;
    }
    P(b.laeuft == (PU | DA));
    // Danach bleibt die Zeit 20 s stehen
    for (int i = 0; i < 199; i++) { sende(ST_BEREIT, 274, 0); P(b.art == ST_ART_ENDE && b.sekunden == 27); }
    sende(ST_BEREIT, 274, 0); sende(ST_BEREIT, 274, 0);
    P(ist(ST_ART_BEREIT, 0, 0));
    // Kam der letzte Rahmen des Bezugs nicht an, gilt die Dauer, die der Sender danach nennt
    sende(ST_BEZUG, 268, PU); sende(ST_BEREIT, 271, 0);
    P(b.art == ST_ART_ENDE && b.sekunden == 27);
    sende(ST_BEZUG, 1, PU); P(b.art == ST_ART_BEZUG && b.sekunden == 0);
    // Fehler und Aus gehen vor, nach dem Aus kommt wieder das Logo
    sende(ST_BEZUG, 50, PU); sende(ST_FEHLER, 50, 0); P(b.art == ST_ART_FEHLER);
    sende(ST_BEREIT, 50, 0); P(b.art == ST_ART_BEREIT);
    sende(ST_BEZUG, 50, PU); sende(ST_DUNKEL, 50, 0); P(b.art == ST_ART_AUS);
    sende(ST_HEIZT, 50, 0); P(b.art == ST_ART_LOGO);
    sende(ST_BEZUG, 5, PU); P(b.art == ST_ART_BEZUG);      // ein Bezug wartet nicht auf das Logo
    st_rahmen_t r = lage(ST_BEZUG, 100, PU); r.halten_s = 0; st_logik_rahmen(&l, &r);
    r.lage = ST_BEREIT; st_logik_rahmen(&l, &r); warte(20); P(b.art != ST_ART_ENDE);
    sende(ST_BEZUG, 65535, PU); P(b.sekunden == 999);
    st_logik_start(&l);
    for (int i = 0; i < 25; i++) sende(ST_BEREIT, 0, 0);
    sende(ST_HEIZT, 0, 0); P(ist(ST_ART_ZUSTAND, ST_W_HEIZT, 0));
    const uint8_t paare[][2] = {{ST_SPUELT, ST_W_SPUELT}, {ST_ENTKALKT, ST_W_ENTKALKT}, {ST_SERVICE, ST_W_SERVICE}};
    for (unsigned i = 0; i < 3; i++) { sende(paare[i][0], 0, PU); P(ist(ST_ART_ZUSTAND, paare[i][1], PU)); }

    // Vorbrühen: Wort mit Pumpe, in der Pause mit dem Tropfen. Keine alte Zeit, der Timer beginnt mit dem Bezug bei 0
    st_logik_start(&l);
    for (int i = 0; i < 25; i++) sende(ST_BEREIT, 0, 0);
    sende(ST_BEZUG, 270, PU); sende(ST_BEREIT, 270, 0); P(b.art == ST_ART_ENDE);
    sende(ST_VORBRUEHEN, 0, PU | KA); P(ist(ST_ART_ZUSTAND, ST_W_VORBRUEHEN, PU));
    sende(ST_VORBRUEHEN, 0, KA | DA); P(ist(ST_ART_ZUSTAND, ST_W_VORBRUEHEN, FU));
    sende(ST_BEZUG, 0, PU); P(b.art == ST_ART_BEZUG && b.sekunden == 0);
    sende(ST_BEZUG, 12, PU); P(b.art == ST_ART_BEZUG && b.sekunden == 1);
    // Hebel im Vorbrühen wieder unten: weder eine 0 noch die vorige Zeit bleibt stehen
    sende(ST_BEREIT, 12, 0); sende(ST_VORBRUEHEN, 0, PU); sende(ST_BEREIT, 0, 0); P(b.art == ST_ART_BEREIT);
    // Auch wenn der Rahmen zwischen Bezug und Vorbrühen verloren ging
    sende(ST_BEZUG, 270, PU); sende(ST_VORBRUEHEN, 0, PU); sende(ST_BEREIT, 0, 0); P(b.art == ST_ART_BEREIT);
    // Wie ein Bezug wartet es nicht auf das Logo
    sende(ST_DUNKEL, 0, 0); sende(ST_VORBRUEHEN, 0, PU); P(ist(ST_ART_ZUSTAND, ST_W_VORBRUEHEN, PU));
}
static uint16_t rest(unsigned s) { return (uint16_t)(ST_REST | s); }
static bool vorwaermen(unsigned s) { return ist(ST_ART_VORWAERMEN, ST_W_VORWAERMEN, 0) && b.sekunden == s; }
static void vorwaermzeit(void)
{
    // Der Rahmen gilt auch für Displays bis Version 5: bekannte Lage, alle Werte in ihrem Bereich. Nur die Dauer sagt mehr
    uint8_t z[ST_LAENGE];
    st_rahmen_t r = lage(ST_HEIZT, rest(338), KA | DA), aus = {0};
    P(st_kodieren(&r, z) && z[1] == 2 && z[2] == 1 && z[2] < 9 && z[5] <= 15 && z[6] <= 100 && !(z[7] & 0xF8) && z[3] == 0x81 && z[4] == 0x52);
    st_empfaenger_t e = {0};
    int n = 0;
    for (unsigned i = 0; i < ST_LAENGE; i++) n += st_empfange(&e, z[i], &aus) == ST_KAM_RAHMEN;
    P(n == 1 && gleich(&r, &aus));

    st_logik_start(&l);
    sende(ST_HEIZT, rest(338), 0); P(b.art == ST_ART_LOGO);
    for (int i = 0; i < 25; i++) sende(ST_HEIZT, 0, KA | DA);
    P(ist(ST_ART_ZUSTAND, ST_W_HEIZT, KA | DA));
    sende(ST_HEIZT, rest(600), KA); P(vorwaermen(600));
    // Ein Kessel heizt kurz nach: kein Wechsel, kein Symbol
    for (unsigned i = 0; i < 300; i++) { sende(ST_HEIZT, rest(599 - i / 10), i % 40 < 12 ? DA : i % 70 < 9 ? KA : 0); P(vorwaermen(599 - i / 10)); }
    sende(ST_HEIZT, rest(0), 0); P(vorwaermen(0));
    // Ohne Restzeit: keine Zahl, aber das Wort
    sende(ST_HEIZT, rest(ST_REST_UNBEKANNT), 0); P(b.art == ST_ART_VORWAERMEN && b.sekunden > ST_REST_MAX);
    // Rückfall: wieder „Heizt“, sofort und mit dem Symbol
    sende(ST_HEIZT, 0, KA); P(b.art == ST_ART_ZUSTAND && b.wort == ST_W_HEIZT && b.laeuft & KA);
    for (int i = 0; i < 60; i++) sende(ST_HEIZT, rest(100), 0);
    sende(ST_BEREIT, 0, 0); P(ist(ST_ART_BEREIT, 0, 0));
    // Alles andere geht vor
    sende(ST_HEIZT, rest(100), PU); P(ist(ST_ART_ZUSTAND, ST_W_PUMPE, PU));
    sende(ST_HEIZT, rest(100), PU | FU); P(ist(ST_ART_ZUSTAND, ST_W_FUELLT, FU));
    sende(ST_SPUELT, 0, PU); P(ist(ST_ART_ZUSTAND, ST_W_SPUELT, PU));
    sende(ST_FEHLER, 0, 0); P(b.art == ST_ART_FEHLER);
    sende(ST_VORBRUEHEN, 0, PU); P(ist(ST_ART_ZUSTAND, ST_W_VORBRUEHEN, PU));
    sende(ST_BEZUG, 270, PU); P(b.art == ST_ART_BEZUG && b.sekunden == 27);
    // Direkt danach bleibt die letzte Zeit stehen, eine Restzeit ist nie eine Bezugsdauer
    sende(ST_HEIZT, rest(90), 0); P(b.art == ST_ART_ENDE && b.sekunden == 27);
    for (int i = 0; i < 199; i++) sende(ST_HEIZT, rest(90), 0);
    P(vorwaermen(90));
    // Nur bei ST_HEIZT ist das Bit eine Restzeit
    sende(ST_SPUELT, rest(5), 0); P(ist(ST_ART_ZUSTAND, ST_W_SPUELT, 0));
    sende(ST_BEREIT, rest(5), 0); P(ist(ST_ART_BEREIT, 0, 0));
    // Ein älterer ESP nennt bei ST_HEIZT immer die Dauer des letzten Bezugs: „Heizt“ wie bisher
    sende(ST_HEIZT, 274, 0); P(ist(ST_ART_ZUSTAND, ST_W_HEIZT, 0));
    sende(ST_HEIZT, ST_REST - 1, 0); P(ist(ST_ART_ZUSTAND, ST_W_HEIZT, 0));
    // Leitung weg: Die Restzeit bleibt nicht stehen
    sende(ST_HEIZT, rest(90), 0); warte(ST_STILLE_DS); P(b.art == ST_ART_KEINE_DATEN);
}
static void gewicht(void)
{
    // Das Gewicht reist im Bezug statt der Haltezeit, die dort niemand braucht. Alles andere im Rahmen bleibt gleich: Version 6 nimmt ihn an
    uint8_t mit[ST_LAENGE], ohne[ST_LAENGE];
    st_rahmen_t r = lage(ST_BEZUG, 240, PU | KA);
    P(st_kodieren(&r, ohne));
    r.halten_s = ST_GEWICHT + 26;
    P(st_kodieren(&r, mit) && !memcmp(mit, ohne, 9) && mit[9] == 87);
    st_logik_start(&l);
    for (int i = 0; i < 25; i++) sende(ST_BEREIT, 0, 0);
    // Älterer ESP: Haltezeit 0..60 s, auch im Bezug. Nie als Gewicht zeigen
    for (unsigned s = 0; s <= 60; s++) {
        r.halten_s = (uint8_t)s;
        st_logik_rahmen(&l, &r); st_logik_bild(&l, &b);
        P(b.art == ST_ART_BEZUG && b.gewicht < ST_GEWICHT && b.laeuft == (PU | KA));
    }
    for (unsigned w = 0; w <= ST_GEWICHT_MAX; w++) {
        r.halten_s = (uint8_t)(ST_GEWICHT + w);
        st_logik_rahmen(&l, &r); st_logik_bild(&l, &b);
        P(b.art == ST_ART_BEZUG && b.sekunden == 24 && b.gewicht == ST_GEWICHT + w);
    }
    // Danach die Zeit wie heute, mit der richtigen Haltezeit
    for (int i = 0; i < 199; i++) { sende(ST_BEREIT, 274, 0); P(b.art == ST_ART_ENDE && b.sekunden == 27); }
    sende(ST_BEREIT, 274, 0); sende(ST_BEREIT, 274, 0);
    P(b.art == ST_ART_BEREIT);
    // Die Waage fällt mitten im Bezug aus: wieder die Symbole, die Zeit läuft weiter
    st_logik_rahmen(&l, &r); st_logik_bild(&l, &b); P(b.gewicht == ST_GEWICHT + ST_GEWICHT_MAX);
    sende(ST_BEZUG, 250, PU); P(b.art == ST_ART_BEZUG && b.sekunden == 25 && b.gewicht < ST_GEWICHT && b.laeuft & PU);
}
static void ausfall(void)
{
    // Leitung reißt mitten im Bezug: Die Uhr zählt nicht weiter und bleibt auch nicht mit einer alten Zeit stehen
    st_logik_start(&l);
    sende(ST_BEZUG, 100, PU);
    warte(ST_STILLE_DS - 2); P(b.art == ST_ART_BEZUG && b.sekunden == 10);
    warte(1); P(b.art == ST_ART_KEINE_DATEN);
    warte(ST_STILLE_DUNKEL_DS - ST_STILLE_DS - 1); P(b.art == ST_ART_KEINE_DATEN);
    warte(1); P(b.art == ST_ART_AUS);
    warte(200000); P(b.art == ST_ART_AUS);   // auch nach 5,5 Stunden kein Überlauf
    sende(ST_BEZUG, 312, PU); P(b.art == ST_ART_BEZUG && b.sekunden == 31);
    warte(40); P(b.art == ST_ART_KEINE_DATEN);
    sende(ST_BEREIT, 330, 0); P(ist(ST_ART_BEREIT, 0, 0));   // keine alte Zeit, kein altes Symbol
    st_logik_start(&l);
    warte(200000); P(b.art == ST_ART_AUS);
}
static void wandern(void)
{
    st_logik_start(&l);
    int xmin = 9, xmax = -9, ymin = 9, ymax = -9, wechsel = 0;
    st_bild_t alt = {0};
    for (int i = 0; i < 9 * (int)ST_WANDERN_DS; i++) {
        sende(ST_BEREIT, 0, 0);
        if (b.dx != alt.dx || b.dy != alt.dy) wechsel++;
        P(abs(b.dx - alt.dx) <= 1 && abs(b.dy - alt.dy) <= 1);
        alt = b;
        if (b.dx < xmin) xmin = b.dx;
        if (b.dx > xmax) xmax = b.dx;
        if (b.dy < ymin) ymin = b.dy;
        if (b.dy > ymax) ymax = b.dy;
    }
    P(xmin == -1 && xmax == 1 && ymin == -1 && ymax == 1 && wechsel >= 7 && wechsel <= 9);
    // Während eines Bezugs steht die Zahl still
    sende(ST_BEZUG, 0, PU);
    alt = b;
    for (unsigned i = 0; i < 2 * ST_WANDERN_DS; i++) { sende(ST_BEZUG, 10, PU); P(b.dx == alt.dx && b.dy == alt.dy); }
    // Verschiebung und Drehung aus dem Rahmen
    st_logik_start(&l);
    st_rahmen_t r = lage(ST_BEZUG, 10, PU); r.mitte_x = -8; r.mitte_y = 7; r.drehung = 3;
    st_logik_rahmen(&l, &r); st_logik_bild(&l, &b);
    P(b.dx == -8 && b.dy == 7 && b.drehung == 3);
}

// ------------------------------------------------------------------ Zeichnen
static uint8_t f[ST_FENSTER];
static bool punkt(const uint8_t *w, int x, int y) { return w[(unsigned)(y / 8) * ST_BREITE + (unsigned)x] >> (y % 8) & 1; }
static int punkte(const uint8_t *w)
{
    int n = 0;
    for (unsigned i = 0; i < ST_FENSTER; i++) n += __builtin_popcount(w[i]);
    return n;
}
static double weite(const uint8_t *w)  // größter Abstand eines Punkts von der Mitte
{
    double m = 0;
    for (int y = 0; y < 64; y++) for (int x = 0; x < (int)ST_BREITE; x++) if (punkt(w, x, y)) m = fmax(m, hypot(x - 39.5, y - 31.5));
    return m;
}
static void zeichnen(void)
{
    st_bild_t z = {.art = ST_ART_AUS};
    memset(f, 0xFF, sizeof f);
    st_zeichne(&z, f); P(punkte(f) == 0);
    // Alles, was je gezeigt wird, liegt im runden Ausschnitt: Halbmesser 41 Pixel (gemessen aus dem Foto)
    double groesster = 0;
    static uint8_t vor[ST_FENSTER];
    for (int art = ST_ART_LOGO; art <= ST_ART_KEINE_DATEN; art++) for (int sek = 0; sek <= 999; sek++) for (int laeuft = 0; laeuft < 16; laeuft++) for (int wort = 0; wort < ST_WORTE; wort++) for (int sp = 0; sp < (int)ST_SPRACHEN; sp++) {
        const bool zeit = art == ST_ART_BEZUG || art == ST_ART_ENDE, zustand = art == ST_ART_ZUSTAND;
        if (laeuft == 15 || (!zeit && sek) || (!zustand && wort) || (sek > 9 && sek != 88 && sek != 888 && laeuft > 1)) continue;
        if (zeit && sp) continue;
        // Update, Keine und Daten stehen nie unter einem Symbol. Auf Deutsch passen sie auch dort
        if (zustand && sp != ST_DEUTSCH && laeuft && (wort == ST_W_UPDATE || wort == ST_W_KEINE || wort == ST_W_DATEN)) continue;
        z = (st_bild_t){.art = (uint8_t)art, .wort = (uint8_t)wort, .sprache = (uint8_t)sp, .laeuft = (uint8_t)laeuft, .sekunden = (uint16_t)sek};
        if (zeit) z.laeuft &= (uint8_t)~ST_L_FUELLT;
        st_zeichne(&z, f);
        const double w = weite(f);
        P(w <= 40.0);
        if (w > 40.0 && fehler < 20) printf("  art %d sek %d laeuft %d wort %d Sprache %d: %.1f\n", art, sek, laeuft, wort, sp, w);
        groesster = fmax(groesster, w);
        P(punkte(f) > 40);
        if (zeit && !laeuft) { P(memcmp(vor, f, sizeof f) != 0); memcpy(vor, f, sizeof f); }   // jede Zahl sieht anders aus
    }
    // Vorwärmen: jede Restzeit in jeder Sprache, dazu ohne Zahl. Wandern verschiebt um einen Punkt, dabei geht am Rand des Glases nichts verloren
    int ohne_zahl = 0;
    for (unsigned s = 0; s <= ST_REST_MAX + 1; s++) for (int sp = 0; sp < (int)ST_SPRACHEN; sp++) {
        if (sp && s % 599) continue;
        z = (st_bild_t){.art = ST_ART_VORWAERMEN, .wort = ST_W_VORWAERMEN, .sprache = (uint8_t)sp, .sekunden = (uint16_t)(s > ST_REST_MAX ? ST_REST_UNBEKANNT : s)};
        st_zeichne(&z, f);
        const double w = weite(f);
        P(w <= 40.0);
        if (w > 40.0 && fehler < 20) printf("  Vorwärmen %u s Sprache %d: %.1f\n", s, sp, w);
        groesster = fmax(groesster, w);
        if (!sp) { P(memcmp(vor, f, sizeof f) != 0); memcpy(vor, f, sizeof f); }
        const int alle = punkte(f);
        if (s > ST_REST_MAX) ohne_zahl = alle;
        else P(alle > 300);
        if (s > 3600) continue;
        for (int dreh = 0; dreh < 4; dreh++) for (int x = -1; x <= 1; x++) for (int y = -1; y <= 1; y++) {
            z.drehung = (uint8_t)dreh, z.dx = (int8_t)x, z.dy = (int8_t)y;
            if (s % 37 && s != 3600) continue;
            st_zeichne(&z, f);
            P(punkte(f) == alle);
        }
    }
    // Gewicht: jede Zahl bis zum Rand der Öffnung, mit jeder Stellenzahl der Zeit, auch gewandert und gedreht vollständig
    static const uint16_t zeiten[] = {0, 24, 88, 134};
    for (unsigned t = 0; t < 4; t++) for (unsigned w = 0; w <= ST_GEWICHT_MAX; w++) {
        z = (st_bild_t){.art = ST_ART_BEZUG, .laeuft = PU | KA, .sekunden = zeiten[t], .gewicht = (uint8_t)(ST_GEWICHT + w)};
        st_zeichne(&z, f);
        P(weite(f) <= 40.0);
        if (weite(f) > 40.0 && fehler < 20) printf("  Gewicht %u: %.1f\n", w, weite(f));
        P(memcmp(vor, f, sizeof f) != 0); memcpy(vor, f, sizeof f);
        const int alle = punkte(f);
        // Zeit wie ohne Waage, Zeile dazwischen frei, darunter nur das Gewicht
        z.gewicht = 20; z.laeuft = 0;
        static uint8_t nur_zeit[ST_FENSTER];
        st_zeichne(&z, nur_zeit);
        int unten = 0;
        for (int y = 0; y < 64; y++) for (int x = 0; x < (int)ST_BREITE; x++) {
            if (y < 46) P(punkt(f, x, y) == punkt(nur_zeit, x, y));
            else unten += punkt(f, x, y);
        }
        P(unten > 60 && unten + punkte(nur_zeit) == alle);
        z.gewicht = (uint8_t)(ST_GEWICHT + w);
        for (int dreh = 0; dreh < 4; dreh++) for (int x = -1; x <= 1; x++) for (int y = -1; y <= 1; y++) {
            z.drehung = (uint8_t)dreh, z.dx = (int8_t)x, z.dy = (int8_t)y;
            st_zeichne(&z, f);
            P(punkte(f) == alle);
        }
    }
    P(ohne_zahl > 200 && ohne_zahl < 500);   // Stoppuhr und Wort
    printf("  weitester Punkt %.1f px von der Mitte\n", groesster);
    // Drehen ist genau eine Drehung, Verschieben genau eine Verschiebung
    static uint8_t d[ST_FENSTER];
    z = (st_bild_t){.art = ST_ART_BEZUG, .laeuft = PU | KA, .sekunden = 27};
    st_zeichne(&z, f);
    for (int dreh = 1; dreh < 4; dreh++) {
        z.drehung = (uint8_t)dreh;
        st_zeichne(&z, d);
        P(punkte(d) == punkte(f));
        for (int y = 0; y < 64; y++) for (int x = 8; x < 72; x++) {
            const int u = x - 8, v = y;
            const int x2 = dreh == 1 ? 63 - v : dreh == 2 ? 63 - u : v, y2 = dreh == 1 ? u : dreh == 2 ? 63 - v : 63 - u;
            P(punkt(f, x, y) == punkt(d, x2 + 8, y2));
        }
    }
    z.drehung = 0; z.dx = 3; z.dy = -2;
    st_zeichne(&z, d);
    for (int y = 0; y < 62; y++) for (int x = 3; x < 80; x++) P(punkt(d, x, y) == punkt(f, x - 3, y + 2));
    // Mit größter Verschiebung nichts außerhalb des Speichers (ASan sieht zu)
    for (int dreh = 0; dreh < 4; dreh++) for (int x = -9; x <= 8; x++) for (int y = -9; y <= 8; y++) {
        z = (st_bild_t){ST_ART_BEZUG, 0, ST_DEUTSCH, PU | KA | DA, 888, (uint8_t)dreh, (int8_t)x, (int8_t)y, 0};
        st_zeichne(&z, d);
        P(punkte(d) > 300);
    }
    atem = 0;
    z = (st_bild_t){.art = ST_ART_BEZUG, .laeuft = PU | KA, .sekunden = 27};
    st_zeichne(&z, f); P(atem >= 80);
}

// ------------------------------------------------------------------ OLED
static bool glas_zeigt(const uint8_t *w, int versatz)
{
    for (int s = 0; s < 8; s++) for (int x = 0; x < 128; x++) {
        const uint8_t ist = g.ram[s][x + versatz];
        const uint8_t soll = x >= 24 && x < 104 ? w[s * (int)ST_BREITE + x - 24] : 0;
        if (ist != soll) return false;
    }
    return true;
}
static void oled(void)
{
    static st_oled_t o;
    static uint8_t w[ST_FENSTER];
    for (int sh = 0; sh < 2; sh++) for (int a = 0x3C; a <= 0x3D; a++) {
        glas(sh ? 132 : 128, (uint8_t)a);
        memset(&o, 0xEE, sizeof o);
        P(st_oled_start(&o, (uint8_t)sh, 200));
        P(o.adresse == a && g.unbekannt == 0 && g.kontrast == 200 && !g.an && g.pumpe);
        memset(w, 0, sizeof w);
        P(glas_zeigt(w, sh ? 2 : 0));       // auch der Zufall am Rand ist weg
        st_bild_t z = {.art = ST_ART_BEZUG, .sekunden = 26};
        st_zeichne(&z, w);
        P(st_oled_zeige(&o, w, false) && glas_zeigt(w, sh ? 2 : 0));
        P(st_oled_an(&o, true) && g.an && g.pumpe_vor_an == 0);
        z.sekunden = 27;
        st_zeichne(&z, w);
        g.bytes = 0;
        P(st_oled_zeige(&o, w, false) && glas_zeigt(w, sh ? 2 : 0));
        P(g.bytes < 300);                   // nur die eine Ziffer
        g.bytes = 0;
        P(st_oled_zeige(&o, w, false) && g.bytes == 0);
        // Störung im RAM des Glases: das vollständige Bild räumt sie weg
        g.ram[3][60] ^= 0xFF;
        P(st_oled_zeige(&o, w, true) && glas_zeigt(w, sh ? 2 : 0));
        P(st_oled_kontrast(&o, 10) && g.kontrast == 10);
        g.kontrast = 0;
        P(st_oled_auffrischen(&o) && g.kontrast == 10 && g.an && g.unbekannt == 0);
        P(glas_zeigt(w, sh ? 2 : 0));
        P(st_oled_an(&o, false) && !g.an);
        P(st_oled_auffrischen(&o) && !g.an);
        // Glas weg: Jede Funktion meldet es, keine hängt
        g.da = false;
        w[5] ^= 1;
        P(!st_oled_zeige(&o, w, false) && !g.dran);
        P(!st_oled_an(&o, true) && !st_oled_kontrast(&o, 1) && !st_oled_auffrischen(&o));
        P(!st_oled_start(&o, (uint8_t)sh, 1) && o.adresse == 0 && !g.dran);
    }
}

int main(void)
{
    static const struct { const char *name; void (*f)(void); } alle[] = {
        {"Protokoll", protokoll}, {"Ablauf", ablauf}, {"Vorwärmen", vorwaermzeit}, {"Gewicht", gewicht}, {"Ausfall der Daten", ausfall}, {"Wandern", wandern}, {"Zeichnen", zeichnen}, {"OLED", oled}};
    int schlecht = 0;
    for (unsigned i = 0; i < sizeof alle / sizeof *alle; i++) {
        const int v = fehler;
        alle[i].f();
        schlecht += fehler > v;
        printf("%s  %s\n", fehler > v ? "ROT " : "gut ", alle[i].name);
    }
    printf("%d Prüfungen, %d Fehler, %d von %zu Gruppen rot\n", pruefungen, fehler, schlecht, sizeof alle / sizeof *alle);
    return fehler != 0;
}
