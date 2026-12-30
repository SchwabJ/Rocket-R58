// „Shots“ (n_shots.c) am Mac: Listen, Blättern, leere Zeilen, Texte beider Schriften, Kürzen, Rückfrage, Speichern, Ziel-Tasten.
//   shots_test     → letzte Zeile "shots_test: N Prüfungen, 0 Fehler"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_shots.h"
#include "n_glyphen.h"

static int pruefungen, fehler;
#define PRUEFE(b, ...)                                                                                                \
    do {                                                                                                              \
        pruefungen++;                                                                                                 \
        if (!(b)) {                                                                                                   \
            fehler++;                                                                                                 \
            printf("FEHLER %s:%d: ", __FILE__, __LINE__);                                                             \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

static int n_rez, n_shot, speichern_st = 201, speichern_n, verwendet, standard_id, sterne_n, wert_was = -1, wert_richtung, wert_n;
static bool liste_kaputt, ist_aktiv = true, ist_standard = true, geht = true, ohne_rezept;
static uint8_t rez_ende = 1;
static uint16_t shot_dg = 361, shot_dosis = 180;
static uint8_t shot_hinweis;
static const char *name_1 = "Äthiopien";

static nsh_lage_t L;
static uint32_t rez_id;
static int liste(void *c, bool verlauf, int ab, nsh_zeile_t out[NSH_ZEILEN])
{
    (void)c;
    if (liste_kaputt) return -1;
    const int n = verlauf ? n_shot : n_rez + ohne_rezept;
    if (ohne_rezept && !verlauf) {                  // wie nrz_shots_liste: oben „Ohne Rezept“, solange keins aktiv ist
        for (int i = 0; i < NSH_ZEILEN && ab + i < n; i++) {
            memset(&out[i], 0, sizeof out[i]);
            out[i].id = ab + i ? (uint32_t)(ab + i) : NSH_OHNE_REZEPT;
            if (ab + i) snprintf(out[i].name, sizeof out[i].name, "Huila");
            else out[i].aktiv = true;
        }
        return n;
    }
    for (int i = 0; i < NSH_ZEILEN && ab + i < n; i++) {
        nsh_zeile_t *z = &out[i];
        memset(z, 0, sizeof *z);
        z->id = (uint32_t)(ab + i + 1);
        if (verlauf) {
            z->uhr = true, z->tag = 24, z->monat = 12, z->stunde = 23, z->minute = 40, z->dauer_s = 27, z->dg = ab + i == 0 ? 296 : 0;
            z->sterne = ab + i == 0 ? 4 : 0;
        } else {
            snprintf(z->name, sizeof z->name, "%s", ab + i == 0 ? name_1 : "Huila");
            z->aktiv = ab + i == 0, z->standard = ab + i == 1;
        }
    }
    return n;
}
static bool rezept(void *c, uint32_t id, nsh_rezept_t *r)
{
    (void)c;
    memset(r, 0, sizeof *r);
    rez_id = id;
    if (!id && ohne_rezept) {                       // was ohne Rezept gilt
        r->aktiv = true, r->kaffee = 94, r->von = 25, r->bis = 30, r->ausbeute = L.stellen.w[NSH_W_AUSBEUTE];
        return true;
    }
    if (!id) id = 1;                                // das aktive
    r->id = id;
    snprintf(r->name, sizeof r->name, "%s", id == 1 ? name_1 : "Huila");
    r->ende_art = rez_ende;
    r->kaffee = 93, r->vorbr = 2, r->vorbr_ms = 3500, r->pause_ms = 4500, r->von = 25, r->bis = 30, r->dosis = 180, r->ausbeute = 385;
    r->aktiv = id == 1 && ist_aktiv, r->standard = id == 1 && ist_standard;
    return true;
}
static bool shot(void *c, uint32_t nr, nsh_shot_t *s)
{
    (void)c;
    memset(s, 0, sizeof *s);
    s->uhr = true, s->tag = 1, s->monat = 2, s->stunde = 3, s->minute = 4, s->dauer_s = 27, s->kaffee = 93, s->sterne = 3, s->dg = shot_dg, s->dosis_dg = shot_dosis, s->hinweis = shot_hinweis;
    if (speichern_n) snprintf(s->gespeichert, sizeof s->gespeichert, "Shot 01.02 03:04");
    (void)nr;
    return true;
}
static bool verwenden(void *c, uint32_t id) { (void)c; if (geht) verwendet = (int)id, ist_aktiv = true; return geht; }
static bool standard(void *c, uint32_t id) { (void)c; if (geht) standard_id = (int)id, ist_standard = true; return geht; }
static bool bewerten(void *c, uint32_t nr, int n) { (void)c, (void)nr; sterne_n = n; return true; }
static int speichern(void *c, uint32_t nr) { (void)c, (void)nr; if (speichern_st < 300) speichern_n++; return speichern_st; }
static void wert(void *c, nsh_wert_t was, int richtung) { (void)c; wert_was = (int)was, wert_richtung = richtung, wert_n++; }

static int hand_n, gramm_n, ende_art = -1, ende_zeit, ende_richtung;
static void von_hand(void *c) { (void)c; hand_n++; }
static void gramm(void *c, int r) { (void)c; gramm_n += r; }
static void ende(void *c, int art) { (void)c; ende_art = art; }
static void ende_ziel(void *c, bool zeit, int r) { (void)c; ende_zeit = zeit, ende_richtung = r; }

static nsh_t S;
static int neu_st = 201, neu_n;
static uint32_t neu_wahl;
static char neu_wort[24];
static int neu(void *c, const char *wort, uint32_t *id)
{
    (void)c;
    neu_n++, neu_wahl = S.rezept;
    snprintf(neu_wort, sizeof neu_wort, "%s", wort);
    if (neu_st < 300) *id = 7;
    return neu_st;
}

static int loeschen_n;
static uint32_t loeschen_id;
static bool loeschen(void *c, uint32_t id) { (void)c; loeschen_n++, loeschen_id = id; return geht; }

static int dosis_n, nehmen_n, leer_n, leer_st, an_n;
static void dosis(void *c, int r) { (void)c; dosis_n += r; }
static void dosis_nehmen(void *c) { (void)c; nehmen_n++; }
static uint8_t dosis_leer(void *c) { (void)c; leer_n++; return (uint8_t)leer_st; }
static void dosis_an(void *c) { (void)c; an_n++; }

static const nsh_anbindung_t A = {NULL, liste, rezept, shot, verwenden, standard, bewerten, speichern, wert, von_hand, gramm, ende, ende_ziel, neu, loeschen,
                                  dosis, dosis_nehmen, dosis_leer, dosis_an};
static struct nsh_umgebung U = {&A, &L, 1000, 2};

// Was auf der Seite steht, aus den Paketen zurückgelesen: alle Zeichen zwischen den Höhen oben und unten und ab links, nach x.
// Springt die Schreibmarke, steht dort ein Leerzeichen. Bereich 0 Liste, 1 Rezept, 2 Shot
static int stil_zuletzt, rechts_zuletzt, links_zuletzt, pakete_zuletzt;
static const char *lies(int bereich, int oben, int unten, int links, int rechts)
{
    static const struct { nsh_block_t b; int n; } B[4] = {{NSH_B_LISTE, NSH_BL_LISTE}, {NSH_B_REZEPT, NSH_BL_REZEPT}, {NSH_B_SHOT, NSH_BL_SHOT},
                                                         {NSH_B_WERTE, NSH_BL_WERTE}};
    static char t[120];
    uint16_t w[2 + 30 * NSH_BL_LISTE] = {0};
    for (int i = 0; i < B[bereich].n; i++) nsh_werte(&S, &L, (nsh_block_t)(B[bereich].b + i), i ? &w[2 + 30 * i] : w);
    PRUEFE(w[0] == 0x1707 && w[1] == 10 * B[bereich].n, "Kopf %04x %u", w[0], w[1]);
    int n = 0, ende = 0, marke = 0;
    stil_zuletzt = -1, pakete_zuletzt = 0;
    for (int i = 0; i < w[1]; i++) {
        const int x = w[2 + 3 * i], y = w[3 + 3 * i], k = w[4 + 3 * i];
        if (!k) continue;
        pakete_zuletzt = i + 1;
        const int code = (k - 1) % 224 + 0x20;
        const nsh_glyphe_t *g = &NSH_GLYPHE[code - 0x20];
        PRUEFE(g->b && x + g->b <= 320 && y < 480, "Zeichen %02x bei %d, %d", code, x, y);
        if (y - g->dy < oben || y - g->dy > unten || x < links || x > rechts) continue;
        if (n && 8 * (x - g->dx) - marke > 20) t[n++] = ' ';      // ein Leerzeichen ist 36/8 px breit
        PRUEFE(!n || x >= ende, "überdeckt bei %d", x);
        if (!n) links_zuletzt = x;
        t[n++] = (char)code;
        stil_zuletzt = (k - 1) / 224;
        rechts_zuletzt = ende = x + g->b;
        marke = 8 * (x - g->dx) + g->vor8;
    }
    t[n] = 0;
    return t;
}
#define ZEILE(i) lies(0, 116 + 52 * (i), 167 + 52 * (i), 0, 222)
#define MARKE(i) lies(0, 116 + 52 * (i), 167 + 52 * (i), 223, 282)
#define STERN(i) lies(0, 116 + 52 * (i), 167 + 52 * (i), 283, 319)
#define BLATT() lies(0, 380, 433, 0, 319)
#define STATT_NEU() lies(0, 434, 479, 0, 319)     // was statt „Neues Rezept“ dasteht
#define NAME() lies(1, 60, 108, 0, 319)
#define WERT(i) lies(1, 112 + 33 * (i), 144 + 33 * (i), 0, 319)
#define STATUS() lies(1, 278, 311, 0, 319)
#define LOESCHEN() lies(1, 416, 479, 160, 319)    // was der ESP auf „Löschen“ schreibt
#define STELLEN(i) lies(3, 100 + 48 * (i), 143 + 48 * (i), 0, 319)      // Seite 99, Zeile i
#define SHOT(o, u) lies(2, o, u, 0, 319)
static uint16_t wort(nsh_block_t b, int i)
{
    uint16_t w[32] = {0};
    nsh_werte(&S, &L, b, w);
    return w[i];
}
// Kopien auf „Verwenden“ und „Als Standard“, −1 = die Taste des Seitenbilds
static void knoepfe(int zeile, int verwenden_, int standard_)
{
    const int z[2] = {verwenden_, standard_};
    uint16_t soll[NSH_WORTE_KNOEPFE] = {0};
    int n = 0;
    for (int i = 0; i < 2; i++) {
        if (z[i] < 0) continue;
        const uint16_t oben = (uint16_t)(52 * (L.sprache < 5 ? L.sprache : 2)), p[7] = {(uint16_t)(41 + z[i]), 0, oben, 319, (uint16_t)(oben + 51), 0, (uint16_t)(310 + 52 * i)};
        memcpy(soll + 2 + 7 * n++, p, sizeof p);
    }
    if (n) soll[0] = 0x0006, soll[1] = (uint16_t)n, soll[2 + 7 * n] = 0xFF00;
    for (int i = 0; i < NSH_WORTE_KNOEPFE; i++)
        PRUEFE(wort(NSH_B_KNOEPFE, i) == soll[i], "Zeile %d, Tasten, Wort %d: %u statt %u", zeile, i, wort(NSH_B_KNOEPFE, i), soll[i]);
}
#define KNOEPFE(...) knoepfe(__LINE__, __VA_ARGS__)
enum { KN_AKTIV, KN_WARTET, KN_STANDARD };
static uint8_t taste(uint16_t code)
{
    bool e;
    const uint8_t s = nsh_taste(&S, &U, code, &e);
    nsh_takt(&S, &U);
    PRUEFE(e, "Code %u gehört zu Shots", code);
    return s;
}

// ------------------------------------------------------------------ Bezug mit Waage (3) und „Ende des Bezugs“ (58)
// Alle Zeichen eines Blocks mit Schriftlinie y, mit ihren eigenen Größen; Stil 3 groß, 4 „s“ und „g“, 5 grüne Zahl
static int w_links, w_rechts, w_pakete;
static const char *x_lies(nsh_block_t ab, int bloecke, int stil, int y)
{
    static const struct { int ab, n; const char *z; const nsh_glyphe_t *g; } X[3] = {
        {NSH_GROSS_AB, sizeof NSH_GROSS_ZEICHEN - 1, NSH_GROSS_ZEICHEN, NSH_GROSS}, {NSH_EINHEIT_AB, sizeof NSH_EINHEIT_ZEICHEN - 1, NSH_EINHEIT_ZEICHEN, NSH_EINHEIT},
        {NSH_MARKE_AB, sizeof NSH_MARKE_ZEICHEN - 1, NSH_MARKE_ZEICHEN, NSH_MARKE}};
    static char t[64];
    uint16_t w[2 + 30 * NSH_BL_LISTE] = {0};
    int n = 0, marke = 0;
    for (int i = 0; i < bloecke; i++) nsh_werte(&S, &L, (nsh_block_t)(ab + i), i ? &w[2 + 30 * i] : w);
    PRUEFE((w[0] == 0x1707 && w[1] == (ab == NSH_B_ENDE ? 9 : 10 * bloecke)) || (!w[0] && !w[1]), "Kopf %04x %u", w[0], w[1]);
    w_links = w_rechts = -1, w_pakete = 0;
    for (int i = 0; i < 10 * bloecke; i++) {
        const int x = w[2 + 3 * i], yy = w[3 + 3 * i], k = w[4 + 3 * i];
        if (!k) continue;
        w_pakete++;
        int st = (k - 1) / 224;
        const nsh_glyphe_t *g;
        char z;
        if (k <= 3 * 224) g = &NSH_GLYPHE[(k - 1) % 224], z = (char)((k - 1) % 224 + 0x20);
        else {
            int q = k >= X[2].ab ? 2 : k >= X[1].ab ? 1 : 0;
            PRUEFE(k - X[q].ab < X[q].n, "Icon %d gibt es nicht", k);
            g = &X[q].g[k - X[q].ab], z = X[q].z[k - X[q].ab], st = 3 + q;
        }
        PRUEFE(x + g->b <= 320 && yy < 480, "Zeichen %c bei %d, %d", z, x, yy);
        if (st != stil || yy - g->dy != y) continue;
        if (n && 8 * (x - g->dx) - marke >= 20) t[n++] = ' ';
        if (!n) w_links = x;
        t[n++] = z, w_rechts = x + g->b, marke = 8 * (x - g->dx) + g->vor8;
    }
    t[n] = 0;
    return t;
}
static const char *w_lies(int stil, int y) { return x_lies(NSH_B_WAAGE_TEXT, NSH_BL_WAAGE, stil, y); }
#define D_LIES(stil, y) x_lies(NSH_B_SHOT, NSH_BL_SHOT, stil, y)      // Seite „Dosis“ benutzt die Pakete von „Shot“ mit
#define KOPIEN(...) kopien(__LINE__, sizeof (uint16_t[][7]){__VA_ARGS__} / 14, (uint16_t[][7]){__VA_ARGS__})
static void kopien(int zeile, size_t n, uint16_t p[][7])
{
    uint16_t w[NSH_WORTE_WAAGE] = {0}, soll[NSH_WORTE_WAAGE] = {0x0006, (uint16_t)n};
    nsh_werte(&S, &L, NSH_B_WAAGE, w);
    memcpy(soll + 2, p, n * 14);
    soll[2 + 7 * n] = 0xFF00;
    for (int i = 0; i < NSH_WORTE_WAAGE; i++) PRUEFE(w[i] == soll[i], "Zeile %d, Kopie, Wort %d: %u statt %u", zeile, i, w[i], soll[i]);
}
static void wie_ohne_waage(const char *was)
{
    for (int i = 0; i < NSH_WORTE_WAAGE; i++) PRUEFE(!wort(NSH_B_WAAGE, i), "%s: Kopie, Wort %d", was, i);
    PRUEFE(!w_lies(0, 0)[0] && !w_pakete, "%s: %d Zeichen", was, w_pakete);
}
static void w_taste(uint16_t code)
{
    bool e;
    PRUEFE(nsh_taste(&S, &U, code, &e) == 0 && e, "Code %u", code);
}

// Die Waage geht erst mit dem Hebel an: Die Fassung steht ab dem Hebel fest, das Gewicht kommt nach
static bool ende_zeile(int y, const char *soll) { return !strcmp(x_lies(NSH_B_ENDE, 1, NSH_TEXT, y), soll); }
static void strich(const char *was, const char *zeit)
{
    char soll[16];
    snprintf(soll, sizeof soll, "%s \x80", zeit);
    PRUEFE(!strcmp(w_lies(3, 143), soll) && !strcmp(w_lies(4, 143), "s g"), "%s: „%s“", was, w_lies(3, 143));
    KOPIEN({46, 0, 80, 319, 479, 0, 80}, {48, 0, 192, 151, 239, 0, 422}, {48, 152, 192, 319, 239, 152, 422});   // leeres Glas, Tasten
    PRUEFE(!strcmp(w_lies(NSH_GRAU, 173), "Ziel 25\x80" "30 s"), "%s: kein Verhältnis „%s“", was, w_lies(NSH_GRAU, 173));
}
static void test_waage_kommt_spaet(nsh_waage_t *w)
{
    const nsh_waage_t AUS = {.da = true, .art = 3, .ziel_dg = 300, .dosis_dg = 150, .tasten = true, .ende_s = 35, .netto_dg = 264};
    U.seite = 2, *w = AUS;
    nsh_takt(&S, &U);
    strich("Waage noch aus", "0");
    U.seite = 3;
    nsh_takt(&S, &U);
    w->bezug = true;
    nsh_takt(&S, &U);
    strich("ab dem Hebel", "0");
    hand_n = gramm_n = 0;
    w_taste(NSH_T_AUTOMATIK), w_taste(NSH_T_GRAMM + 1);
    PRUEFE(hand_n == 1 && gramm_n == 1, "Tasten schon vor dem ersten Wert: %d, %d", hand_n, gramm_n);
    w->zeit_s = 3, w->bereit = true;
    nsh_takt(&S, &U);
    strich("Waage an, noch kein Nullwert", "3");
    w->misst = true, w->netto_dg = 0;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "3 0,0"), "erster Wert „%s“", w_lies(3, 143));
    // Lange Funkpause oder Verbindung weg: Strich statt Gewicht, die Fassung bleibt
    w->netto_dg = 264, w->zeit_s = 20;
    w->misst = w->bereit = w->da = false;
    nsh_takt(&S, &U);
    strich("Funkpause", "20");
    w->misst = w->bereit = w->da = true;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "20 26,4"), "wieder da „%s“", w_lies(3, 143));
    // Nullwert endgültig weg: einmal auf die Fassung ohne Waage und dabei bleiben, auch nach dem Bezug
    w->misst = false, w->weg = true;
    nsh_takt(&S, &U);
    wie_ohne_waage("Nullwert weg");
    w_taste(NSH_T_AUTOMATIK), w_taste(NSH_T_GRAMM + 1);
    PRUEFE(hand_n == 1 && gramm_n == 1, "unsichtbare Tasten schalten nicht");
    w->weg = false, w->misst = true;
    nsh_takt(&S, &U);
    wie_ohne_waage("kein Zurück im selben Bezug");
    w->bezug = false;
    nsh_takt(&S, &U);
    wie_ohne_waage("auch danach nicht");
    // Der nächste Bezug entscheidet neu, auch wenn die Seite noch steht
    w->bezug = true, w->misst = w->bereit = false;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "20 \x80"), "nächster Bezug „%s“", w_lies(3, 143));
    // Beim Hebel nicht verbunden: Dieser Bezug bleibt ohne Waage, auch wenn sie noch kommt
    U.seite = 2, *w = AUS, w->da = false;
    nsh_takt(&S, &U);
    wie_ohne_waage("nicht verbunden");
    U.seite = 3, w->bezug = true;
    nsh_takt(&S, &U);
    w->da = w->bereit = w->misst = true;
    nsh_takt(&S, &U);
    wie_ohne_waage("kommt mitten im Bezug");
    U.seite = 2, w->bezug = false;
    nsh_takt(&S, &U);
    U.seite = 3;
}

// ------------------------------------------------------------------ „Dosis“ (59), vom Rezept aus
static bool knopf_da(void)            // „Übernehmen“ steht im Seitenbild; geht es gerade nicht, liegt leere Fläche darüber
{
    static const uint16_t LEER[NSH_WORTE_DOSIS_KNOPF] = {0x0006, 1, NSH_WAAGE_SEITE + 1, 0, 0, 319, 55, 0, 192, 0xFF00};
    if (!wort(NSH_B_DOSIS_KNOPF, 0)) return true;
    for (int i = 0; i < NSH_WORTE_DOSIS_KNOPF; i++) PRUEFE(wort(NSH_B_DOSIS_KNOPF, i) == LEER[i], "Knopf, Wort %d: %u", i, wort(NSH_B_DOSIS_KNOPF, i));
    return false;
}
static const char *d_status(void)
{
    static char t[64];
    snprintf(t, sizeof t, "%s", D_LIES(NSH_GRAU, 226));
    if (!t[0]) snprintf(t, sizeof t, "%s", D_LIES(NSH_GOLD, 226));
    return t;
}
// ------------------------------------------------------------------ Eigener Name der Waage unter der Tasse auf „Geräte“ (55)
// Zeichen beider Blöcke in der Reihenfolge der Pakete, ohne Leerzeichen (die haben keines)
static const char *geraet_name(void)
{
    static char t[24];
    uint16_t w[2 + 30 * NSH_BL_GERAET] = {0};
    for (int i = 0; i < NSH_BL_GERAET; i++) nsh_werte(&S, &L, (nsh_block_t)(NSH_B_GERAET_TEXT + i), i ? &w[2 + 30 * i] : w);
    int n = 0, ende = 0;
    for (int i = 0; i < 10 * NSH_BL_GERAET; i++) {
        const int x = w[2 + 3 * i], y = w[3 + 3 * i], k = w[4 + 3 * i];
        if (!k) continue;
        const nsh_glyphe_t *g = &NSH_GLYPHE[(k - 1) % 224];
        PRUEFE(w[0] == 0x1707 && w[1] == 10 * NSH_BL_GERAET && (k - 1) / 224 == NSH_TEXT && y - g->dy == 238 && x >= ende && x + g->b <= 243,
               "Zeichen %d bei %d, %d", (k - 1) % 224 + 0x20, x, y);
        ende = x + g->b;
        t[n++] = (char)((k - 1) % 224 + 0x20);
    }
    t[n] = 0;
    return t;
}
static bool geraet_leer(void)
{
    uint16_t w[2 + 30 * NSH_BL_GERAET] = {0}, deck[NSH_WORTE_NEU] = {0};
    for (int i = 0; i < NSH_BL_GERAET; i++) nsh_werte(&S, &L, (nsh_block_t)(NSH_B_GERAET_TEXT + i), i ? &w[2 + 30 * i] : w);
    nsh_werte(&S, &L, NSH_B_GERAET, deck);
    for (size_t i = 0; i < sizeof w / sizeof *w; i++) if (w[i]) return false;
    for (int i = 0; i < NSH_WORTE_NEU; i++) if (deck[i]) return false;
    return true;
}
static void test_geraet(void)
{
    const nsh_lage_t l_vorher = L;
    const uint8_t seite = U.seite;
    U.seite = 55;
    L.waage_name[0] = 0;
    nsh_takt(&S, &U);
    PRUEFE(geraet_leer(), "ohne eigenen Namen gilt der Text des Seitenbilds");
    snprintf(L.waage_name, sizeof L.waage_name, "%s", "Küchen Ösi");
    for (int sprache = 0; sprache < 5; sprache++) {
        L.sprache = (uint8_t)sprache;
        nsh_takt(&S, &U);
        PRUEFE(!strcmp(geraet_name(), "K\xfc" "chen\xd6si"), "Sprache %d: „%s“", sprache, geraet_name());
    }
    // Deckend: der feste Text darunter ist weg, der Schalter rechts und die Linie darunter bleiben
    const uint16_t soll[NSH_WORTE_NEU] = {0x0006, 1, NSH_WAAGE_SEITE + 1, 0, 0, 227, 27, 16, 219, 0xFF00};
    uint16_t deck[NSH_WORTE_NEU] = {0};
    nsh_werte(&S, &L, NSH_B_GERAET, deck);
    PRUEFE(!memcmp(deck, soll, sizeof soll), "Deckfläche %u %u %u", deck[0], deck[1], deck[2]);
    snprintf(L.waage_name, sizeof L.waage_name, "%s", "WWWWWWWWWWWWWWWW");
    nsh_takt(&S, &U);
    const char *t = geraet_name();
    PRUEFE(strlen(t) > 6 && !strcmp(t + strlen(t) - 3, "..."), "zu breit endet mit Punkten: „%s“", t);
    snprintf(L.waage_name, sizeof L.waage_name, "%s", "iiiiiiiiiiiiiiii");
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(geraet_name(), "iiiiiiiiiiiiiiii"), "16 schmale Zeichen ganz: „%s“", geraet_name());
    snprintf(L.waage_name, sizeof L.waage_name, "%s", "Ei");
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(geraet_name(), "Ei"), "kein Rest vom längeren: „%s“", geraet_name());
    L.waage_name[0] = 0;
    nsh_takt(&S, &U);
    PRUEFE(geraet_leer(), "gelöscht: wieder der Text des Seitenbilds");
    L = l_vorher;
    U.seite = seite;
}

static void test_dosis(void)
{
    const nsh_lage_t l_vorher = L;
    const nsh_t s_vorher = S;
    const uint8_t seite = U.seite;
    L.da = true, L.sprache = 2, L.stand++, U.seite = NSH_S_REZEPT, U.jetzt_ms += 10000;
    nsh_dosis_t *d = &L.dosis;
    *d = (nsh_dosis_t){.lage = NWZ_S_DA, .aktiv = true, .wert = true, .ruhig = true, .passt = true, .netto_dg = 185, .brutto_dg = 4285, .leer_dg = 4100, .dosis_dg = 180, .ziel_dg = 360};
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(D_LIES(3, 143), "18,5"), "schon auf „Rezept“ bereit: „%s“", D_LIES(3, 143));
    U.seite = NSH_S_DOSIS;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(D_LIES(3, 143), "18,5") && !strcmp(D_LIES(4, 143), "g"), "Gewicht „%s“", D_LIES(3, 143));
    PRUEFE(!strcmp(D_LIES(NSH_GRAU, 176), "428,5 \x80 410 g") && abs(w_links + w_rechts - 320) <= 4, "Rechnung „%s“", D_LIES(NSH_GRAU, 176));
    PRUEFE(knopf_da() && !d_status()[0], "bereit: „%s“", d_status());
    PRUEFE(!strcmp(D_LIES(NSH_TEXT, 322), "18 g") && !strcmp(D_LIES(NSH_GRAU, 284), "laut Rezept"), "eingestellt „%s“ „%s“", D_LIES(NSH_TEXT, 322), D_LIES(NSH_GRAU, 284));
    PRUEFE(!strcmp(D_LIES(NSH_TEXT, 370), "36 g") && !strcmp(D_LIES(NSH_GRAU, 370), "1 : 2,0"), "Ziel „%s“ „%s“", D_LIES(NSH_TEXT, 370), D_LIES(NSH_GRAU, 370));
    PRUEFE(!strcmp(D_LIES(NSH_GRAU, 450), "410 g"), "Siebträger „%s“", D_LIES(NSH_GRAU, 450));
    // Übernehmen: Dosis und Ziel folgen, golden heißt gewogen, und statt der Taste steht „Übernommen“
    w_taste(NSH_T_NEHMEN);
    PRUEFE(nehmen_n == 1, "übernehmen");
    d->gewogen = d->steht = true, d->dosis_dg = 185, d->ziel_dg = 370;
    nsh_takt(&S, &U);
    PRUEFE(!knopf_da() && !strcmp(d_status(), "\xDC" "bernommen") && !strcmp(D_LIES(NSH_GOLD, 322), "18,5 g") && !strcmp(D_LIES(NSH_GOLD, 284), "gewogen") &&
           !strcmp(D_LIES(NSH_TEXT, 370), "37 g") && D_LIES(NSH_GRAU, 176)[0], "gewogen: „%s“ „%s“", d_status(), D_LIES(NSH_GOLD, 322));
    w_taste(NSH_T_NEHMEN);
    PRUEFE(nehmen_n == 1, "ohne Taste geschieht nichts");
    // − und + stellen die Dosis für den nächsten Kaffee, nie das Rezept
    wert_n = 0, dosis_n = 0;
    w_taste(NSH_T_WERT + 1), w_taste(NSH_T_WERT + 1), w_taste(NSH_T_WERT);
    PRUEFE(dosis_n == 1 && !wert_n, "%d, Rezept %d", dosis_n, wert_n);
    // Was fehlt, steht an der Stelle der Taste
    static const struct { nsh_dosis_t d; const char *text; } F[] = {
        {{.lage = NWZ_S_KEINE, .aktiv = true}, "Keine zweite Waage"},
        {{.lage = NWZ_S_RUHT, .aktiv = true}, "Verbindet..."},
        {{.lage = NWZ_S_VERBINDET, .aktiv = true}, "Verbindet..."},
        {{.lage = NWZ_S_DA, .aktiv = true}, "Verbindet..."},
        {{.lage = NWZ_S_WEG, .aktiv = true}, "Waage nicht erreichbar"},
        {{.lage = NWZ_S_AUS, .aktiv = true}, "Waage aus: antippen"},
        {{.lage = NWZ_S_DA, .aktiv = true, .wert = true, .ruhig = true}, "Siebtr\xE4ger daraufstellen"},
        {{.lage = NWZ_S_DA, .aktiv = true, .wert = true, .ruhig = true, .brutto_dg = 4100, .leer_dg = 4100}, "Siebtr\xE4ger f\xFCllen"},
        {{.lage = NWZ_S_DA, .aktiv = true, .wert = true, .ruhig = true, .brutto_dg = 4285, .netto_dg = 4285}, "Siebtr\xE4ger leer wiegen"},
        {{.lage = NWZ_S_DA, .aktiv = true, .wert = true, .ruhig = true, .brutto_dg = 4400, .leer_dg = 4100, .netto_dg = 300}, "Passt nicht zum Rezept"},
        {{.lage = NWZ_S_DA, .aktiv = true, .wert = true, .passt = true, .brutto_dg = 4285, .leer_dg = 4100, .netto_dg = 185}, "Noch nicht ruhig"},
        {{.lage = NWZ_S_DA, .wert = true, .ruhig = true, .passt = true, .brutto_dg = 4285, .leer_dg = 4100, .netto_dg = 185}, "Erst Rezept verwenden"}};
    for (int sp = 0; sp < 5; sp++) {
        L.sprache = (uint8_t)sp;
        for (size_t i = 0; i < sizeof F / sizeof *F; i++) {
            *d = F[i].d, d->dosis_dg = 185, d->ziel_dg = 375;
            nsh_takt(&S, &U);
            const char *t = d_status();
            PRUEFE(!knopf_da() && t[0] && (sp != 2 || !strcmp(t, F[i].text)), "Sprache %d, %d: „%s“", sp, (int)i, t);
            const int st = D_LIES(NSH_GRAU, 226)[0] ? NSH_GRAU : NSH_GOLD;
            PRUEFE(D_LIES(st, 226)[0] && w_links >= 20 && w_rechts <= 300 && abs(w_links + w_rechts - 320) <= 5 && !(strlen(t) > 3 && strstr(t, "...") && i != 1 && i != 2 && i != 3),
                   "Sprache %d, %d: „%s“ %d–%d", sp, (int)i, t, w_links, w_rechts);
            PRUEFE(!strcmp(D_LIES(3, 143), d->wert ? D_LIES(3, 143) : "\x80") && D_LIES(4, 143)[0] == 'g', "großer Strich");
            const int vorher = nehmen_n;
            w_taste(NSH_T_NEHMEN);
            PRUEFE(nehmen_n == vorher, "gesperrt");
            PRUEFE(!strcmp(D_LIES(NSH_TEXT, 322), sp == 1 ? "18.5 g" : "18,5 g") && !strcmp(D_LIES(NSH_TEXT, 370), sp == 1 ? "37.5 g" : "37,5 g"), "Werte bleiben");
        }
    }
    L.sprache = 2;
    PRUEFE(!strcmp(D_LIES(NSH_GRAU, 450), "410 g"), "leer");
    d->leer_dg = 0, d->dosis_dg = d->ziel_dg = 0;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(D_LIES(NSH_GRAU, 450), "\x80") && !strcmp(D_LIES(NSH_TEXT, 322), "\x80") && !strcmp(D_LIES(NSH_TEXT, 370), "\x80"), "nichts bekannt: Striche");
    // Leeren Siebträger wiegen: Was dagegen spricht, steht kurz in Gold da
    *d = F[10].d;
    leer_st = 1, leer_n = 0;
    w_taste(NSH_T_LEER);
    nsh_takt(&S, &U);
    PRUEFE(leer_n == 1 && !strcmp(D_LIES(NSH_GOLD, 226), "Noch nicht ruhig"), "unruhig „%s“", d_status());
    leer_st = 2;
    w_taste(NSH_T_LEER);
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(D_LIES(NSH_GOLD, 226), "Nichts auf der Waage"), "leer „%s“", d_status());
    U.jetzt_ms += 3100;
    nsh_takt(&S, &U);
    PRUEFE(!D_LIES(NSH_GOLD, 226)[0], "die Meldung geht wieder");
    leer_st = 0;
    w_taste(NSH_T_LEER), w_taste(NSH_T_WAAGE_AN);
    PRUEFE(leer_n == 3 && an_n == 1, "%d %d", leer_n, an_n);
    // Seite „Shot“ bekommt ihre Zeichen zurück, und nur auf 59 gelten die Tasten
    U.seite = NSH_S_LISTE;
    taste(NSH_T_VERLAUF);
    PRUEFE(taste(NSH_T_ZEILE) == NSH_S_SHOT && !strncmp(SHOT(76, 115), "01.02. 03:04", 12), "Shot „%s“", SHOT(76, 115));
    U.seite = NSH_S_SHOT;
    nsh_takt(&S, &U);
    PRUEFE(!strncmp(SHOT(76, 115), "01.02. 03:04", 12), "Shot „%s“", SHOT(76, 115));
    const int vorher = nehmen_n + leer_n + an_n;
    w_taste(NSH_T_NEHMEN), w_taste(NSH_T_LEER), w_taste(NSH_T_WAAGE_AN);
    PRUEFE(nehmen_n + leer_n + an_n == vorher, "nur auf 59");
    // „Rezept“ (31) nennt das Verhältnis, nach dem es endet
    U.seite = NSH_S_REZEPT, rez_ende = 4, L.stand++;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(WERT(4), "Brew Ratio 1 : 2,1"), "Ende „%s“", WERT(4));
    rez_ende = 1;
    L = l_vorher, S = s_vorher, U.seite = seite;
}

// Geführter Kaffee: immer eine Anweisung, darunter was gilt. Die Bilder und großen Ziffern sind Ausschnitte der Quellseiten
static uint16_t br_bild(int i) { return S.br_bild[i]; }
// Immer vier Ausschnitte: Zehntel, Einer, Zehner (unter 10 g die leere Zelle), Komma. Jede Stelle bleibt an ihrem Platz
static const char *br_zahl(void)
{
    static char t[8];
    static const int PLATZ[4][2] = {{179, 241}, {96, 158}, {34, 96}, {158, 179}}, STELLE[4] = {3, 1, 0, 2};
    const int k = wort(NSH_B_BRAU_ZAHL, 1);
    if (wort(NSH_B_BRAU_ZAHL, 2) == NSH_WAAGE_SEITE + 2) return "";       // dort stehen − und +
    PRUEFE((!k || k == 4) && wort(NSH_B_BRAU_ZAHL, 0) == (k ? NSH_G_KOPIE : 0) && wort(NSH_B_BRAU_ZAHL, 2 + 7 * k) == (k ? 0xFF00 : 0), "%d Ziffern", k);
    char u[5] = "";
    for (int i = 0; i < k; i++) {
        uint16_t p[7];
        for (int j = 0; j < 7; j++) p[j] = wort(NSH_B_BRAU_ZAHL, 2 + 7 * i + j);
        const int z = p[1] / NSH_BRAU_ZAHL_B + NSH_BRAU_ZAHL_JE * (p[2] / NSH_BRAU_ZAHL_H);
        PRUEFE(p[0] == NSH_BRAU_ZAHL && z < 13 && p[3] - p[1] + 1 == (z < 12 ? NSH_BRAU_ZIFFER[z].b : 62) && p[5] >= PLATZ[i][0] && p[5] + p[3] - p[1] < PLATZ[i][1] &&
               p[6] >= 64 && p[6] + p[4] - p[2] < 210, "Ziffer %d: %d–%d nach %d, %d", z, p[1], p[3], p[5], p[6]);
        PRUEFE(z < 12 || i == 2, "leer ist nur der Zehner");
        u[STELLE[i]] = (NSH_BRAU_ZEICHEN " ")[z];
    }
    strcpy(t, u[0] == ' ' ? u + 1 : u);
    return t;
}
// − und + mittig über „Weiter“, unter ihnen die Tasten 187 (x 20–127) und 188 (192–299) der Liste, y 380–427
static bool br_wahl(bool zahl)
{
    uint16_t p[7];
    for (int j = 0; j < 7; j++) p[j] = zahl ? br_bild(16 + j) : wort(NSH_B_BRAU_ZAHL, 2 + j);
    return p[0] == NSH_WAAGE_SEITE + 2 && p[1] == 156 && p[2] == 0 && p[3] == 299 && p[4] == 43 && p[5] == 88 && p[6] == 374;
}
#define BR(stil, y) x_lies(NSH_B_LISTE, NSH_BL_BRAU, stil, y)
static void test_brauen(void)
{
    const nsh_lage_t l_vorher = L;
    const nsh_t s_vorher = S;
    const uint8_t seite = U.seite;
    L.da = true, L.sprache = 2, U.seite = NSH_S_LISTE;
    nsh_takt(&S, &U);
    PRUEFE(!wort(NSH_B_BRAU_ZAHL, 0) && ZEILE(0)[0], "ohne Ablauf steht die Liste da");
    nsh_brauen_t *x = &L.brauen;
    static const struct { uint8_t stand; int8_t zu; const char *klein; int seite, oben; } F[] = {
        {NBR_WAAGE, 0, "Bitte leer lassen", NSH_BRAU_BILD, 0}, {NBR_LEER, 0, "Leeren Siebtr\xE4ger", NSH_SPUEL_SEITE, 320},
        {NBR_MAHLEN, 0, "Danach wieder auflegen", NSH_BRAU_BILD, 160}, {NBR_WIEGEN, 0, "", 0, 0}, {NBR_WIEGEN, -1, "Etwas nachmahlen", 0, 0},
        {NBR_WIEGEN, 1, "Etwas herausnehmen", 0, 0}, {NBR_FEHLT, 0, "Menge aus dem Rezept", NSH_BRAU_BILD, 0}, {NBR_HEBEL, 0, "Tampern und einspannen", NSH_SPUEL_SEITE, 0}};
    uint16_t texte[5][8];
    for (int sp = 0; sp < 5; sp++) {
        L.sprache = (uint8_t)sp;
        for (int i = 0; i < 8; i++) {
            *x = (nsh_brauen_t){.stand = F[i].stand, .zu = F[i].zu, .soll_dg = 180, .raus_dg = 360, .netto_dg = 121, .name = "Doppelauslauf 58", .frei = F[i].stand != NBR_HEBEL && (F[i].stand != NBR_WIEGEN || F[i].zu)};
            nsh_brauen(&S, &L, true);
            const char *k = BR(NSH_GRAU, 224);
            PRUEFE(!strcmp(k, sp == 2 ? F[i].klein : k) && !k[0] == !F[i].klein[0] && !strstr(k, "...") && (!k[0] || (w_links >= 20 && w_rechts <= 300 && abs(w_links + w_rechts - 320) <= 5)), "%d, %d: „%s“", sp, i, k);
            const bool zahl = F[i].stand == NBR_WIEGEN, knopf = x->frei;
            PRUEFE(br_bild(0) == NSH_G_KOPIE && br_bild(1) == (zahl ? 2 + 2 * knopf : 3 + knopf) && br_bild(2) == NSH_BRAU_SEITE && br_bild(6) == 479, "%d, %d: %d Kopien", sp, i, br_bild(1));
            PRUEFE(zahl || (br_bild(9) == F[i].seite && br_bild(11) == F[i].oben && br_bild(15) == 56), "Bild %d", i);
            const int t = zahl ? 9 : 16;
            PRUEFE(br_bild(t + 4) - br_bild(t + 2) == 39 && br_bild(t + 6) == 239, "Streifen %d", i);
            texte[sp][i] = (uint16_t)(1000 * (br_bild(t) - 48) / 2 + br_bild(t + 2));
            for (int j = 0; j < sp * 8 + i; j++) PRUEFE(texte[j / 8][j % 8] != texte[sp][i], "Streifen %d wie %d", sp * 8 + i, j);
            PRUEFE(!knopf || (br_bild(23) == NSH_SPUEL_KNOPF && br_bild(25) == 48 * (2 * sp + 1) && br_bild(29) == 424), "„Weiter“");
            PRUEFE(!strcmp(br_zahl(), zahl ? sp == 1 ? "12.1" : "12,1" : "") && !strcmp(BR(4, 176), zahl ? "g" : ""), "Zahl „%s“", br_zahl());
            PRUEFE(!strcmp(BR(NSH_GRAU, 330), "18 g") && w_rechts <= 300 && !strcmp(BR(NSH_GRAU, 368), "36 g"), "Rezept „%s“", BR(NSH_GRAU, 330));
            PRUEFE(!strstr(BR(NSH_TEXT, 330), "Doppel") == zahl && (!zahl || !strstr(BR(NSH_TEXT, 330), "...")) && w_links >= 19 && w_rechts < 255 && BR(NSH_TEXT, 368)[0], "„%s“ bis %d", BR(NSH_TEXT, 330), w_rechts);
            PRUEFE(w_pakete < 10 * NSH_BL_BRAU, "%d Zeichen", w_pakete);
            const char *m = BR(NSH_GRAU, 404);        // zwischen − (88–123) und + (196–231)
            PRUEFE(!m[0] == !knopf && !strstr(m, "...") && (!knopf || (w_links > 125 && w_rechts < 195)), "Mitte „%s“ %d–%d", m, w_links, w_rechts);
            PRUEFE(!knopf || br_wahl(zahl), "− und +");
            // Akku der Waage fast leer: eine Zeile ganz unten, die Anweisung bleibt. Wo „Weiter“ steht, gibt es sie nicht
            PRUEFE(!BR(NSH_GOLD, 452)[0], "ohne Warnung nichts");
            char vorher[64];
            strcpy(vorher, BR(NSH_GRAU, 224));
            strcpy(x->name, "iiiiiiiiiiiiiiii");
            for (int welche = NSH_AKKU_SIEB; welche <= NSH_AKKU_TASSE; welche++) {
            x->akku = (uint8_t)welche;
            nsh_brauen(&S, &L, true);
            const char *a = BR(NSH_GOLD, 452);
            PRUEFE(!a[0] == knopf && !strstr(a, "...") && (knopf || (w_links >= 20 && w_rechts <= 300 && abs(w_links + w_rechts - 320) <= 5)), "%d, %d: „%s“ %d–%d", sp, i, a, w_links, w_rechts);
            PRUEFE(sp != 2 || knopf || !strcmp(a, welche == NSH_AKKU_SIEB ? "Akku der Waage fast leer" : "Akku unter der Tasse fast leer"), "„%s“", a);
            PRUEFE(!strcmp(BR(NSH_GRAU, 224), vorher) && w_pakete < 10 * NSH_BL_BRAU, "%d Zeichen", w_pakete);
            }
        }
    }
    // Oben die Menge des Rezepts, das Ziel läuft mit, sobald es passen kann. Gewogen kommt der nächste Schritt dazu, die Zahl bleibt
    L.sprache = 2;
    *x = (nsh_brauen_t){.stand = NBR_WIEGEN, .soll_dg = 180, .raus_dg = 360, .netto_dg = 175, .passt = true};
    nsh_brauen(&S, &L, true);
    PRUEFE(!strcmp(br_zahl(), "17,5") && !strcmp(BR(NSH_GRAU, 330), "18 g") && !strcmp(BR(NSH_GOLD, 368), "35 g") && !strcmp(BR(NSH_TEXT, 330), "Kaffee laut Rezept") && !BR(NSH_GRAU, 224)[0], "„%s“", BR(NSH_GOLD, 368));
    x->gewogen = true, x->dosis_dg = 175, x->ziel_dg = 350;
    nsh_brauen(&S, &L, true);
    PRUEFE(!strcmp(br_zahl(), "17,5") && !strcmp(BR(NSH_GOLD, 368), "35 g") && !strcmp(BR(NSH_GRAU, 224), "Tampern und einspannen"), "„%s“", BR(NSH_GRAU, 224));
    x->zu = 1, x->passt = false, x->netto_dg = 250;
    nsh_brauen(&S, &L, true);
    PRUEFE(!strcmp(BR(NSH_GRAU, 224), "Etwas herausnehmen"), "„%s“", BR(NSH_GRAU, 224));
    x->zu = 0, x->netto_dg = 98;
    nsh_brauen(&S, &L, true);
    PRUEFE(!strcmp(br_zahl(), "9,8"), "„%s“", br_zahl());
    x->stand = NBR_HEBEL, x->netto_dg = 0, strcpy(x->name, "Bodenlos");
    nsh_brauen(&S, &L, true);
    PRUEFE(!strcmp(BR(NSH_GOLD, 330), "17,5 g") && !strcmp(BR(NSH_GOLD, 368), "35 g") && !strcmp(BR(NSH_TEXT, 330), "Kaffee \xB7 Bodenlos"), "„%s“", BR(NSH_TEXT, 330));
    x->stand = NBR_WIEGEN, x->gewogen = false, x->netto_dg = 1234;
    nsh_brauen(&S, &L, true);
    PRUEFE(!strcmp(br_zahl(), "99,9"), "„%s“", br_zahl());
    // Von Hand eingestellt: golden wie gewogen, auch wenn daneben ein unpassendes Gewicht steht
    for (int zahl = 0; zahl < 2; zahl++) {
        *x = (nsh_brauen_t){.stand = zahl ? NBR_WIEGEN : NBR_MAHLEN, .zu = zahl ? -1 : 0, .frei = true, .hand = true, .soll_dg = 180, .raus_dg = 360, .netto_dg = 98, .dosis_dg = 175, .ziel_dg = 350};
        nsh_brauen(&S, &L, true);
        PRUEFE(!strcmp(BR(NSH_GOLD, 330), "17,5 g") && !strcmp(BR(NSH_GOLD, 368), "35 g") && !strcmp(BR(NSH_TEXT, 330), "Kaffee"), "%d „%s“", zahl, BR(NSH_TEXT, 330));
    }
    *x = (nsh_brauen_t){.stand = NBR_WIEGEN, .soll_dg = 180, .raus_dg = 360, .netto_dg = 1234};
    nsh_brauen(&S, &L, true);
    // Zu Ende: Das Letzte bleibt, bis die Seite wechselt. Danach ist alles wie vorher
    *x = (nsh_brauen_t){0};
    nsh_brauen(&S, &L, true);
    PRUEFE(!strcmp(br_zahl(), "99,9"), "bleibt stehen");
    nsh_brauen(&S, &L, false);
    PRUEFE(!wort(NSH_B_BRAU_ZAHL, 0) && !wort(NSH_B_BRAU_ZAHL, 1) && ZEILE(0)[0], "die Liste steht wieder da");
    // „Ein/Aus“ und „Start“ unten auf der Hauptseite, mit und ohne „Shots“ in der Leiste
    for (int sp = 0; sp < 5; sp++) {
        for (int mit = 0; mit < 2; mit++) {
            L.sprache = (uint8_t)sp, L.taste = mit, L.gesenkt = false, x->start = true;
            const int p = 2 + 7 * mit;
            PRUEFE(wort(NSH_B_LEISTE, 0) == NSH_G_KOPIE && wort(NSH_B_LEISTE, 1) == 1 + mit && wort(NSH_B_LEISTE, p) == (sp < 2 ? NSH_BRAU_BILD : NSH_BRAU_ZAHL) && wort(NSH_B_LEISTE, p + 1) == 20 &&
                       wort(NSH_B_LEISTE, p + 2) == (sp < 2 ? 320 + 56 * sp : 288 + 56 * (sp - 2)) && wort(NSH_B_LEISTE, p + 5) == 20 && wort(NSH_B_LEISTE, p + 6) == 348 && wort(NSH_B_LEISTE, p + 7) == 0xFF00, "Start, Sprache %d", sp);
            x->start = false;
            PRUEFE(wort(NSH_B_LEISTE, 1) == mit, "noch nicht");
        }
    }
    L = l_vorher, S = s_vorher, U.seite = seite;
}

// „Neues Rezept“ unter der Liste („Da fehlt der Neu-Button“). Die Taste steht im Seitenbild, wo es sie nicht gibt,
// liegt leere Fläche darüber
static void neu_taste(const char *was, bool da)
{
    static const uint16_t LEER[NSH_WORTE_NEU] = {0x0006, 1, NSH_WAAGE_SEITE + 1, 0, 0, 319, 45, 0, 434, 0xFF00};
    for (int i = 0; i < NSH_WORTE_NEU; i++) PRUEFE(wort(NSH_B_NEU, i) == (da ? 0 : LEER[i]), "%s: Wort %d ist %u", was, i, wort(NSH_B_NEU, i));
}
static void test_neu(void)
{
    const nsh_lage_t l_vorher = L;
    const nsh_t s_vorher = S;
    const int rez_vorher = n_rez, shot_vorher = n_shot;
    const uint8_t seite = U.seite;
    L.da = true, L.sprache = 2, L.voll = false, L.stand++, n_rez = 7, n_shot = 7, U.seite = NSH_S_LISTE;
    taste(NSH_T_REZEPTE);
    neu_taste("Rezepte", true);
    PRUEFE(!STATT_NEU()[0], "Rezepte „%s“", STATT_NEU());
    S.rezept = 2;                           // zuletzt angesehen: Das neue beginnt trotzdem mit dem, was gerade gilt
    PRUEFE(taste(NSH_T_NEU) == NSH_S_REZEPT && neu_n == 1 && !neu_wahl, "Neu: %d-mal, Wahl %u", neu_n, neu_wahl);
    PRUEFE(S.rezept == 7 && S.gezeigt == 7 && !strcmp(neu_wort, "Rezept"), "öffnet %u, zeigt %u, „%s“", S.rezept, S.gezeigt, neu_wort);
    U.seite = NSH_S_REZEPT;
    PRUEFE(!taste(NSH_T_NEU) && neu_n == 1, "gilt nur auf der Liste");
    U.seite = NSH_S_LISTE, taste(NSH_T_VERLAUF);
    neu_taste("Verlauf", false);
    PRUEFE(!taste(NSH_T_NEU) && neu_n == 1 && !STATT_NEU()[0], "im Verlauf gibt es sie nicht");
    // Alle Plätze belegt: Es steht da, warum die Taste fehlt
    L.voll = true;
    taste(NSH_T_REZEPTE);
    neu_taste("voll", false);
    PRUEFE(!strcmp(STATT_NEU(), "Speicher voll") && stil_zuletzt == NSH_GRAU, "voll „%s“", STATT_NEU());
    PRUEFE(!taste(NSH_T_NEU) && neu_n == 1, "voll: Tipp tut nichts");
    L.voll = false;
    nsh_takt(&S, &U);
    neu_taste("wieder Platz", true);
    // Es ging schief: Die Liste bleibt, es steht da, und der nächste Tipp versucht es noch einmal
    static const struct { int st; const char *text; } NEIN[] = {{409, "Speicher voll"}, {500, "Ging nicht"}};
    for (int i = 0; i < 2; i++) {
        neu_st = NEIN[i].st, neu_n = 0;
        PRUEFE(!taste(NSH_T_NEU) && !strcmp(STATT_NEU(), NEIN[i].text) && stil_zuletzt == NSH_GOLD, "%d „%s“", neu_st, STATT_NEU());
        neu_taste("ging nicht", false);
        PRUEFE(!taste(NSH_T_NEU) && neu_n == 2, "noch einmal: %d", neu_n);
        taste(NSH_T_REZEPTE);
        neu_taste("nächste Taste", true);
    }
    neu_st = 201;
    // Ein Fehler von „Rezept“ oder „Shot“ gehört nicht auf die Liste
    geht = false, U.seite = NSH_S_REZEPT, taste(NSH_T_VERWENDEN), geht = true;
    U.seite = NSH_S_LISTE, nsh_takt(&S, &U);
    neu_taste("Fehler von Seite 31", true);
    // Volle Seiten mit langen Namen: Die Meldung bleibt ganz, mittig zwischen den Rändern
    static const char *const VOLL[5] = {"Memoria piena", "Memory full", "Speicher voll", "M\xE9moire pleine", "Minnet \xE4r fullt"},
                      *const WORT[5] = {"Ricetta", "Recipe", "Rezept", "Recette", "Recept"};
    const char *const name = name_1;
    name_1 = "MMMMMMMMMMMMMMMM";
    for (int sp = 0; sp < 5; sp++) {
        L.sprache = (uint8_t)sp, L.voll = true, taste(NSH_T_REZEPTE);
        PRUEFE(!strcmp(STATT_NEU(), VOLL[sp]) && abs(links_zuletzt + rechts_zuletzt - 320) <= 3, "Sprache %d „%s“ %d–%d", sp, STATT_NEU(), links_zuletzt, rechts_zuletzt);
        L.voll = false, taste(NSH_T_REZEPTE), taste(NSH_T_NEU);
        PRUEFE(!strcmp(neu_wort, WORT[sp]), "Sprache %d: „%s“", sp, neu_wort);
    }
    name_1 = name;
    L = l_vorher, S = s_vorher, n_rez = rez_vorher, n_shot = shot_vorher, U.seite = seite;
}

static void test_waage(void)
{
    const nsh_lage_t l_vorher = L;
    const nsh_t s_vorher = S;
    const uint8_t seite = U.seite;
    nsh_waage_t *w = &L.waage;
    L.sprache = 2, L.ziel_von = 25, L.ziel_bis = 30, L.fahrenheit = false;
    *w = (nsh_waage_t){.art = 3, .ziel_dg = 300, .dosis_dg = 150, .zeit_s = 27, .netto_dg = 296, .misst = true, .tasten = true, .ende_s = 35};
    // Ohne Waage: nichts, auch im Bezug. Das Ergebnis des vorigen Bezugs steht noch in der Lage und gehört nicht hierher
    U.seite = 2;
    nsh_takt(&S, &U);
    wie_ohne_waage("Hauptseite ohne Waage");
    w->misst = false, w->bezug = true, U.seite = 3;
    nsh_takt(&S, &U);
    wie_ohne_waage("Bezug ohne Waage");
    // Bereit auf der Hauptseite: Der Bezug beginnt mit 0 s und 0,0 g, nicht mit dem vorigen Ergebnis
    w->misst = w->bereit = w->da = true, w->bezug = false, U.seite = 2;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "0 0,0") && !strcmp(w_lies(4, 143), "s g"), "bereit „%s“", w_lies(3, 143));
    KOPIEN({46, 0, 80, 319, 479, 0, 80}, {48, 0, 192, 151, 239, 0, 422}, {48, 152, 192, 319, 239, 152, 422});
    U.seite = 3;                            // die Seite ist schneller als der Zustand
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "0 0,0"), "noch kein Bezug „%s“", w_lies(3, 143));
    // Im Bezug: Entwurf „24 s, 26,4 g, 1 : 1,8, Ziel 30“
    w->bezug = true, w->zeit_s = 24, w->netto_dg = 264;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "24 26,4") && w_links >= 20 && w_links <= 23, "Bezug „%s“ ab %d", w_lies(3, 143), w_links);
    PRUEFE(!strcmp(w_lies(4, 143), "s g") && w_rechts <= 300 && w_rechts >= 297, "Einheiten „%s“ bis %d", w_lies(4, 143), w_rechts);
    PRUEFE(!strcmp(w_lies(NSH_GRAU, 173), "1 : 1,8Ziel 25\x80" "30 s"), "darunter „%s“", w_lies(NSH_GRAU, 173));
    PRUEFE(!strcmp(w_lies(5, 245), "30") && !strcmp(w_lies(NSH_TEXT, 452), "30 g"), "Ziel „%s“", w_lies(NSH_TEXT, 452));
    KOPIEN({46, 0, 80, 319, 479, 0, 80}, {47, 50, 258, 269, 401, 50, 258}, {48, 0, 192, 151, 239, 0, 422}, {48, 152, 192, 319, 239, 152, 422});
    // Am Ziel reicht die Füllung genau an die Linie, weit darüber bis zum Rand und nicht weiter
    w->netto_dg = 300;
    nsh_takt(&S, &U);
    PRUEFE(wort(NSH_B_WAAGE, 11) == NSH_GLAS_LINIE, "am Ziel ab %d", wort(NSH_B_WAAGE, 11));
    w->netto_dg = 1234;
    nsh_takt(&S, &U);
    PRUEFE(wort(NSH_B_WAAGE, 11) == NSH_GLAS_Y + 2 && !strcmp(w_lies(3, 143), "24 123"), "voll ab %d, „%s“", wort(NSH_B_WAAGE, 11), w_lies(3, 143));
    // Breiteste Werte: Zeit und Gewicht berühren sich nicht
    w->zeit_s = 100, w->netto_dg = 888;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "100 88,8"), "breit „%s“", w_lies(3, 143));
    // Tasten: nur mit einer Hauptplatine, die sie weitergibt
    hand_n = gramm_n = 0;
    w_taste(NSH_T_AUTOMATIK), w_taste(NSH_T_GRAMM), w_taste(NSH_T_GRAMM + 1), w_taste(NSH_T_GRAMM + 1);
    PRUEFE(hand_n == 1 && gramm_n == 1, "Tasten: %d, %d", hand_n, gramm_n);
    w->hand = true, w->zeit_s = 24, w->netto_dg = 264;
    nsh_takt(&S, &U);
    KOPIEN({46, 0, 80, 319, 479, 0, 80}, {47, 50, 258, 269, 401, 50, 258}, {48, 0, 240, 151, 287, 0, 422}, {48, 152, 240, 319, 287, 152, 422});
    w->hand = false, w->tasten = false;
    nsh_takt(&S, &U);
    KOPIEN({46, 0, 80, 319, 479, 0, 80}, {47, 50, 258, 269, 401, 50, 258});
    PRUEFE(!w_lies(NSH_TEXT, 452)[0], "ohne Tasten keine Zahl dazwischen");
    w_taste(NSH_T_AUTOMATIK), w_taste(NSH_T_GRAMM);
    PRUEFE(hand_n == 1 && gramm_n == 1, "unsichtbare Tasten schalten nicht");
    // „Aus“: keine „Automatik“, aber ein Ziel, das man noch stellen kann
    w->tasten = true, w->art = 0;
    nsh_takt(&S, &U);
    KOPIEN({46, 0, 80, 319, 479, 0, 80}, {47, 50, 258, 269, 401, 50, 258}, {48, 152, 192, 319, 239, 152, 422});
    w_taste(NSH_T_AUTOMATIK);
    PRUEFE(hand_n == 1, "keine Taste „Automatik“ zu sehen");
    // Ohne Zielgewicht bleibt das Glas nach Zeit, darüber nur Platz für beide Werte
    w->art = 2, w->ziel_dg = 0, w->dosis_dg = 0;
    nsh_takt(&S, &U);
    KOPIEN({47, 0, 0, 319, 142, 0, 80}, {48, 0, 192, 151, 239, 0, 422});
    PRUEFE(!strcmp(w_lies(NSH_GRAU, 173), "Ziel 25\x80" "30 s") && !w_lies(5, 245)[0] && !w_lies(NSH_TEXT, 452)[0], "ohne Ziel „%s“", w_lies(NSH_GRAU, 173));
    w_taste(NSH_T_GRAMM + 1);
    PRUEFE(gramm_n == 1, "kein Ziel, nichts zu stellen");
    // Nach dem Bezug bleibt das Ergebnis samt dem Ziel stehen, mit dem er lief, auch wenn die Waage inzwischen aus ist
    w->art = 3, w->ziel_dg = 285, w->dosis_dg = 150, w->hand = true;
    nsh_takt(&S, &U);
    w->bezug = w->hand = w->bereit = false, w->ziel_dg = 300, w->netto_dg = 291;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "24 29,1") && !strcmp(w_lies(5, 245), "28,5") && !strcmp(w_lies(NSH_TEXT, 452), "28,5 g"), "Ergebnis „%s“", w_lies(5, 245));
    PRUEFE(wort(NSH_B_WAAGE, 18) == 240, "„Automatik“ bleibt aus");
    // Die grüne Zahl neben dem Glas: 8 px Luft zum Rand, auch bei der breitesten, und nie im Glas
    for (int dg = 50; dg <= 5000; dg++) {
        L.waage = (nsh_waage_t){.da = true, .bereit = true, .ziel_dg = (uint16_t)dg};
        U.seite = 2;
        nsh_takt(&S, &U);
        PRUEFE(w_lies(5, 245)[0] && w_rechts <= 312 && w_links >= NSH_GLAS_X + NSH_GLAS_B + 2, "%d dg: grüne Zahl %d bis %d", dg, w_links, w_rechts);
    }
    U.seite = 3;
    *w = (nsh_waage_t){.da = true, .bereit = true, .misst = true, .bezug = true, .art = 3, .ziel_dg = 285, .dosis_dg = 150, .hand = true, .zeit_s = 24, .netto_dg = 291, .tasten = true, .ende_s = 35};
    nsh_takt(&S, &U);
    w->bezug = false;
    nsh_takt(&S, &U);
    w_taste(NSH_T_AUTOMATIK);
    PRUEFE(hand_n == 1, "nach dem Bezug schaltet nichts mehr");
    // Was beim nächsten Kaffee zu ändern ist, steht danach an der Stelle des Zeitziels. Ganz, in jeder Sprache, und nie im Bezug
    static const char *const H[4][5] = {{"Macina pi\xF9 fine", "Grind finer", "Feiner mahlen", "Moudre plus fin", "Mal finare"},
                                        {"Macina pi\xF9 grosso", "Grind coarser", "Gr\xF6" "ber mahlen", "Moudre plus gros", "Mal gr\xF6vre"},
                                        {"Pi\xF9 caff\xE8", "More coffee", "Mehr Kaffeemehl", "Plus de caf\xE9", "Mer kaffe"},
                                        {"Meno caff\xE8", "Less coffee", "Weniger Kaffeemehl", "Moins de caf\xE9", "Mindre kaffe"}};
    for (uint8_t h = 1; h <= 4; h++) {
        for (uint8_t sp = 0; sp < 5; sp++) {
            L.sprache = sp, w->hinweis = h, w->ziel_dg = 385, w->netto_dg = 391;
            nsh_takt(&S, &U);
            PRUEFE(!strcmp(w_lies(NSH_GOLD, 173), H[h - 1][sp]), "Hinweis %u, Sprache %u „%s“", h, sp, w_lies(NSH_GOLD, 173));
            PRUEFE(strlen(w_lies(NSH_GRAU, 173)) == 7, "nur das Verhältnis daneben „%s“", w_lies(NSH_GRAU, 173));
        }
    }
    w->bezug = true, L.sprache = 2;
    nsh_takt(&S, &U);
    PRUEFE(!w_lies(NSH_GOLD, 173)[0] && strstr(w_lies(NSH_GRAU, 173), "Ziel"), "im Bezug gilt der alte Hinweis nicht");
    w->bezug = false, w->hinweis = 0;
    nsh_takt(&S, &U);
    PRUEFE(!w_lies(NSH_GOLD, 173)[0] && strstr(w_lies(NSH_GRAU, 173), "Ziel"), "nichts zu ändern");
    test_waage_kommt_spaet(w);
    *w = (nsh_waage_t){.da = true, .bereit = true, .misst = true, .bezug = true, .art = 3, .ziel_dg = 285, .dosis_dg = 150, .zeit_s = 24, .netto_dg = 291, .tasten = true, .ende_s = 35};
    for (uint8_t sp = 0; sp < 7; sp++) {
        static const char *const Z[5] = {"1 : 1,9Obiettivo 25\x80" "30 s", "1 : 1.9Target 25\x80" "30 s", "1 : 1,9Ziel 25\x80" "30 s", "1 : 1,9Cible 25\x80" "30 s",
                                         "1 : 1,9M\xE5l 25\x80" "30 s"};
        L.sprache = sp;
        nsh_takt(&S, &U);
        PRUEFE(!strcmp(w_lies(NSH_GRAU, 173), Z[sp < 5 ? sp : 2]), "Sprache %u „%s“", sp, w_lies(NSH_GRAU, 173));
        PRUEFE(wort(NSH_B_WAAGE, 18) == 96u * (sp < 5 ? sp : 2u), "Sprache %u: Streifen ab %u", sp, wort(NSH_B_WAAGE, 18));
        PRUEFE(!strcmp(w_lies(3, 143), sp == 1 ? "24 29.1" : "24 29,1"), "Sprache %u „%s“", sp, w_lies(3, 143));
    }
    L.sprache = 0, L.ziel_von = 40, L.ziel_bis = 60, w->ziel_dg = 5000, w->netto_dg = 9999, w->dosis_dg = 80, w->zeit_s = 2000;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(w_lies(3, 143), "999 1000") && !strcmp(w_lies(5, 245), "500") && !strcmp(w_lies(NSH_TEXT, 452), "500 g"), "unsinnig groß „%s“", w_lies(3, 143));
    L.sprache = 2;
    // Seite 58
    U.seite = 58;
    *w = (nsh_waage_t){.ende_s = 35};
    nsh_takt(&S, &U);
    PRUEFE(wort(NSH_B_ENDE, 0) == 0x1707 && wort(NSH_B_ENDE, 1) == 9 && wort(NSH_B_ENDE, 29) == 1, "aus");
    PRUEFE(wort(NSH_B_ENDE, 4) == 1 + 0x80 - 0x20, "kein Zielgewicht: Strich");
    w->ende_art = 3, w->ende_dg = 285, w->ende_s = 180;
    nsh_takt(&S, &U);
    PRUEFE(wort(NSH_B_ENDE, 29) == 4 && wort(NSH_B_ENDE, 4) == 1 + '2' - 0x20 && wort(NSH_B_ENDE, 28), "neun Zeichen");
    for (int i = 0; i < 4; i++) {
        w_taste((uint16_t)(NSH_T_ENDE + i));
        PRUEFE(ende_art == i, "Art %d", ende_art);
        w_taste((uint16_t)(NSH_T_ENDE_ZIEL + i));
        PRUEFE(ende_zeit == i / 2 && ende_richtung == (i % 2 ? 1 : -1), "Ziel %d %d", ende_zeit, ende_richtung);
    }
    // Brew Ratio: Die obere Zeile heißt dann so und stellt das Verhältnis, sonst „Gewicht“ in Gramm
    PRUEFE(!strcmp(x_lies(NSH_B_ENDE_WORT, 1, NSH_TEXT, 388), "Gewicht") && w_links >= 20 && w_links <= 22, "Zeile „%s“ ab %d", x_lies(NSH_B_ENDE_WORT, 1, NSH_TEXT, 388), w_links);
    w->ende_art = 4, w->ende_dg = 389, w->ende_dosis_dg = 185, w->ende_s = 180;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(x_lies(NSH_B_ENDE_WORT, 1, NSH_TEXT, 388), "Brew Ratio") && w_rechts < 156, "Zeile „%s“ bis %d", x_lies(NSH_B_ENDE_WORT, 1, NSH_TEXT, 388), w_rechts);
    PRUEFE(ende_zeile(388, "1 : 2,1") && ende_zeile(440, "180 s") && wort(NSH_B_ENDE, 29) == 5, "Verhältnis");
    w->ende_dosis_dg = 195;
    nsh_takt(&S, &U);
    PRUEFE(ende_zeile(388, "1 : 2,0"), "eine andere Dosis zählt sofort");
    w->ende_dosis_dg = 0;
    nsh_takt(&S, &U);
    PRUEFE(ende_zeile(388, "\x80"), "ohne Dosis kein Verhältnis");
    U.seite = 2, ende_art = -1;
    w_taste(NSH_T_ENDE);
    PRUEFE(ende_art == -1, "nur auf Seite 58");
    L = l_vorher, S = s_vorher, U.seite = seite;
}

int main(void)
{
    L = (nsh_lage_t){.da = true, .stand = 1, .shot_nr = 3, .shot_alter_s = 5, .ziel_von = 25, .ziel_bis = 30, .sprache = 2, .taste = true};
    n_rez = 7, n_shot = 2;
    nsh_takt(&S, &U);
    // Leiste: deckende Kopie des deutschen Streifens (Copy & Paste, T5L-Leitfaden §7.22.8)
    static const uint16_t LEISTE_DE[NSH_WORTE_LEISTE] = {0x0006, 1, 40, 0, 128, 319, 191, 0, 416, 0xFF00};
    for (int i = 0; i < NSH_WORTE_LEISTE; i++) PRUEFE(wort(NSH_B_LEISTE, i) == LEISTE_DE[i], "Leiste, Wort %d: %u", i, wort(NSH_B_LEISTE, i));
    for (uint8_t s = 0; s < 7; s++) {
        L.sprache = s;
        const unsigned oben = s < 5 ? 64u * s : 128u;
        PRUEFE(wort(NSH_B_LEISTE, 4) == oben && wort(NSH_B_LEISTE, 6) == oben + 63, "Leiste, Sprache %u", s);
    }
    // Abgesenkt stehen „Ein/Aus“ und „Aufwärmen“ nebeneinander wie sonst „Ein/Aus“ und „Start“, die Leiste bleibt
    L.gesenkt = true;
    for (uint8_t s = 0; s < 5; s++) {
        L.sprache = s, L.taste = s & 1;
        const int p = 2 + 7 * L.taste;
        PRUEFE(wort(NSH_B_LEISTE, 0) == 6 && wort(NSH_B_LEISTE, 1) == 1 + L.taste && wort(NSH_B_LEISTE, p) == NSH_GESENKT_SEITE && wort(NSH_B_LEISTE, p + 1) == 20 &&
                   wort(NSH_B_LEISTE, p + 2) == 56u * s && wort(NSH_B_LEISTE, p + 5) == 20 && wort(NSH_B_LEISTE, p + 6) == 348 && wort(NSH_B_LEISTE, p + 7) == 0xFF00, "abgesenkt, Sprache %u", s);
        PRUEFE(!L.taste || wort(NSH_B_LEISTE, 2) == NSH_LEISTE_SEITE, "abgesenkt: Leiste, Sprache %u", s);
    }
    L.taste = true;
    L.gesenkt = false;
    L.sprache = 2;
    // nach neuem Shot: Verlauf
    PRUEFE(taste(NSH_T_LEISTE) == NSH_S_LISTE && S.verlauf, "Verlauf nach neuem Shot");
    PRUEFE(!strcmp(lies(0, 116, 167, 0, 206), "24.12. 23:40 27 s 30 g"), "Zeile „%s“", lies(0, 116, 167, 0, 206));
    PRUEFE(!strcmp(lies(0, 168, 219, 0, 319), "24.12. 23:40 27 s"), "ohne Waage „%s“", lies(0, 168, 219, 0, 319));
    PRUEFE(!strcmp(lies(0, 116, 167, 207, 319), "\x86") && stil_zuletzt == NSH_GOLD, "vier Sterne in der Spalte „%s“", lies(0, 116, 167, 207, 319));
    PRUEFE(rechts_zuletzt == 300, "Sterne enden rechts bei %d", rechts_zuletzt);
    PRUEFE(!BLATT()[0] && !wort(NSH_B_SCHALTER, 1), "eine Seite: kein Blättern „%s“", BLATT());
    PRUEFE(wort(NSH_B_SCHALTER, 0) == 2, "Umschalter %u", wort(NSH_B_SCHALTER, 0));
    U.seite = NSH_S_LISTE;
    nsh_takt(&S, &U);
    U.seite = 2;
    nsh_takt(&S, &U);
    PRUEFE(!S.verlauf, "angesehen: wieder Rezepte");
    // Das Menü hat zwei Zeilen: „Shots“ öffnet immer den Verlauf, „Rezepte“ immer die Übersicht der Rezepte („Man
    // springt gleich ins aktive Rezept“), auch mit einem frischen Shot. Bis die Seite steht, meldet die Hauptplatine noch das Menü
    PRUEFE((U.seite = 4, taste(NSH_T_MENUE) == NSH_S_LISTE) && S.verlauf, "Menü „Shots“: Verlauf");
    L.shot_nr = 4, L.shot_alter_s = 60;
    PRUEFE(taste(NSH_T_MENUE_REZEPTE) == NSH_S_LISTE && !S.verlauf, "Menü „Rezepte“: Übersicht");
    for (int i = 0; i < 3; i++) U.jetzt_ms += 100, nsh_takt(&S, &U);
    PRUEFE(!S.verlauf && !strcmp(MARKE(0), "Aktiv"), "bleibt, solange das Menü noch steht");
    U.seite = NSH_S_LISTE;
    nsh_takt(&S, &U);
    PRUEFE(!S.verlauf, "Übersicht steht");
    U.seite = 2;
    nsh_takt(&S, &U);
    PRUEFE(S.verlauf, "auf der Hauptseite wartet wieder der neue Shot");
    PRUEFE(taste(NSH_T_MENUE_REZEPTE) == 0 && S.verlauf, "gilt nur im Menü");
    S.gesehen = 4;
    U.seite = NSH_S_LISTE, taste(NSH_T_REZEPTE);
    PRUEFE(!strncmp(ZEILE(0), "\xC4thiopien", 9), "Umlaut in Latin-1 „%s“", ZEILE(0));
    PRUEFE(!strcmp(MARKE(0), "Aktiv") && !STERN(0)[0], "Marke aktiv „%s“", MARKE(0));
    PRUEFE(!strcmp(ZEILE(1), "Huila") && !strcmp(STERN(1), "\x81"), "Standard: eigene Spalte „%s“", STERN(1));
    PRUEFE(!strcmp(BLATT(), "1 / 2") && wort(NSH_B_SCHALTER, 1) == 2, "Blatt 1 von 2");
    taste(NSH_T_WEITER_BLATT);
    PRUEFE(S.blatt == 1 && S.zeile[1] == 7 && !S.zeile[2], "zweite Seite");
    PRUEFE(taste(NSH_T_ZEILE + 3) == 0, "leere Zeile öffnet nichts");
    taste(NSH_T_WEITER_BLATT);
    PRUEFE(S.blatt == 1, "nicht über das Ende");
    taste(NSH_T_ZURUECK_BLATT);
    PRUEFE(S.blatt == 0, "zurück");

    PRUEFE(taste(NSH_T_ZEILE) == NSH_S_REZEPT && S.rezept == 1, "Rezept öffnen");
    U.seite = NSH_S_REZEPT;
    PRUEFE(!strcmp(WERT(0), "93 \xB0" "C"), "Temperatur „%s“", WERT(0));
    PRUEFE(!strcmp(WERT(1), "3,5 s + 4,5 s"), "Vorbrühen „%s“", WERT(1));
    PRUEFE(!strcmp(WERT(2), "25\x80" "30 s"), "Bezugszeit „%s“", WERT(2));
    PRUEFE(!strcmp(WERT(3), "18 / 38,5 g"), "Menge „%s“", WERT(3));
    // Womit der Bezug endet, mit den Wörtern der Seite 58 („… nicht auswählen, ob mit oder ohne Brew by Weight“)
    PRUEFE(!strcmp(WERT(4), "Gewicht"), "Ende „%s“", WERT(4));
    static const char *const ENDE_DE[] = {"Von Hand", "Gewicht", "Zeit", "Gewicht / Zeit"};
    for (int i = 3; i >= 0; i--) {
        rez_ende = (uint8_t)i, L.stand++;
        nsh_takt(&S, &U);
        PRUEFE(!strcmp(WERT(4), ENDE_DE[i]), "Ende %d „%s“", i, WERT(4));
    }
    rez_ende = 1, L.stand++;
    nsh_takt(&S, &U);
    // Der Zustand steht auf der Taste, die man drückt („Es wird nur doof angezeigt“): „✓ Aktiv“ und „✓ Standard“ als
    // deckende Kopien, darüber keine wechselnde Zeile. Nur was schiefging, steht als Text da
    KNOEPFE(KN_AKTIV, KN_STANDARD);
    PRUEFE(!STATUS()[0], "keine Statuszeile „%s“", STATUS());
    ist_aktiv = ist_standard = false, L.stand++;
    nsh_takt(&S, &U);
    KNOEPFE(-1, -1);
    ist_standard = true, L.stand++;
    nsh_takt(&S, &U);
    KNOEPFE(-1, KN_STANDARD);           // eine Kopie: kein leeres Paket davor
    ist_standard = false, L.stand++;
    nsh_takt(&S, &U);
    // Sofort beim Tippen, nicht erst, wenn alle Teile gestellt sind
    taste(NSH_T_VERWENDEN);
    PRUEFE(verwendet == 1, "Verwenden");
    KNOEPFE(KN_AKTIV, -1);
    L.anw_id = 1;
    static const nsh_anw_t GUT[] = {NSH_A_LAEUFT, NSH_A_OK};
    for (int i = 0; i < 2; i++) {
        L.anw = GUT[i];
        nsh_takt(&S, &U);
        KNOEPFE(KN_AKTIV, -1);
        PRUEFE(!STATUS()[0], "läuft oder fertig: keine Zeile „%s“", STATUS());
    }
    L.anw = NSH_A_WARTET;                   // im Bezug getippt: gilt erst danach, und so steht es auch da
    nsh_takt(&S, &U);
    KNOEPFE(KN_WARTET, -1);
    // Nicht gestellt: Die Taste heißt wieder „Verwenden“, bis es klappt, und darüber steht, was war
    L.anw = NSH_A_FEHLER;
    nsh_takt(&S, &U);
    KNOEPFE(-1, -1);
    PRUEFE(!strcmp(STATUS(), "Fehlgeschlagen"), "Fehler „%s“", STATUS());
    U.jetzt_ms += 3600000;
    nsh_takt(&S, &U);
    KNOEPFE(-1, -1);
    PRUEFE(!strcmp(STATUS(), "Fehlgeschlagen"), "Fehler steht weiter „%s“", STATUS());
    L.anw_id = 2;                           // der Fehler eines anderen Rezepts geht dieses nichts an
    nsh_takt(&S, &U);
    KNOEPFE(KN_AKTIV, -1);
    PRUEFE(!STATUS()[0], "fremder Fehler „%s“", STATUS());
    L.anw_id = 1, L.anw = NSH_A_OK;
    nsh_takt(&S, &U);
    geht = false;
    ist_aktiv = false, taste(NSH_T_VERWENDEN);
    KNOEPFE(-1, -1);
    PRUEFE(!strcmp(STATUS(), "Ging nicht"), "Verwenden abgelehnt „%s“", STATUS());
    taste(NSH_T_STANDARD);
    KNOEPFE(-1, -1);
    PRUEFE(!strcmp(STATUS(), "Ging nicht"), "Standard abgelehnt „%s“", STATUS());
    geht = true;
    taste(NSH_T_STANDARD);
    PRUEFE(standard_id == 1 && !STATUS()[0], "Standard „%s“", STATUS());
    KNOEPFE(-1, KN_STANDARD);
    taste(NSH_T_VERWENDEN);
    verwendet = 0;
    taste(NSH_T_VERWENDEN);                 // noch einmal tippen stellt noch einmal (App: „Erneut verwenden“)
    PRUEFE(verwendet == 1, "erneut verwenden");
    KNOEPFE(KN_AKTIV, KN_STANDARD);
    // Löschen fragt auf der Taste selbst nach: Der erste Tipp macht „Wirklich?“ daraus, der zweite löscht und führt zurück zur Liste
    const uint8_t seite_vorher = U.seite;
    U.seite = NSH_S_REZEPT, nsh_takt(&S, &U);
    PRUEFE(!LOESCHEN()[0] && !taste(NSH_T_LOESCHEN) && !loeschen_n, "der erste Tipp löscht nichts");
    PRUEFE(!strcmp(LOESCHEN(), "Wirklich?") && stil_zuletzt == NSH_GOLD, "„%s“", LOESCHEN());
    PRUEFE(abs(links_zuletzt + rechts_zuletzt - 2 * 232) <= 3, "nicht mittig: %d–%d", links_zuletzt, rechts_zuletzt);
    static const uint16_t FRAGE[8] = {NSH_WAAGE_SEITE + 1, 0, 0, 107, 27, 178, 425, 0xFF00};
    PRUEFE(wort(NSH_B_KNOEPFE, 1) == 3, "%u Kopien", wort(NSH_B_KNOEPFE, 1));
    for (int i = 0; i < 8; i++) PRUEFE(wort(NSH_B_KNOEPFE, 16 + i) == FRAGE[i], "„Löschen“ zugedeckt: Wort %d %u", i, wort(NSH_B_KNOEPFE, 16 + i));
    for (int i = 0; i < 8; i++) {
        U.jetzt_ms += 300;
        PRUEFE(!taste(NSH_T_LOESCHEN) && !loeschen_n && LOESCHEN()[0], "schnelles Tippen löscht nicht, Tipp %d", i + 2);
    }
    U.jetzt_ms += 4900, nsh_takt(&S, &U);
    PRUEFE(LOESCHEN()[0], "steht 5 s");
    U.jetzt_ms += 200, nsh_takt(&S, &U);
    PRUEFE(!LOESCHEN()[0] && wort(NSH_B_KNOEPFE, 1) == 2, "danach wieder „Löschen“");
    taste(NSH_T_LOESCHEN), taste(NSH_T_STANDARD);
    PRUEFE(!LOESCHEN()[0], "eine andere Taste nimmt die Frage zurück");
    taste(NSH_T_LOESCHEN), U.seite = NSH_S_ZIEL, nsh_takt(&S, &U), U.seite = NSH_S_REZEPT, nsh_takt(&S, &U);
    PRUEFE(!LOESCHEN()[0], "eine andere Seite auch");
    geht = false, taste(NSH_T_LOESCHEN), U.jetzt_ms += 900;
    PRUEFE(!taste(NSH_T_LOESCHEN) && loeschen_n == 1 && !strcmp(STATUS(), "Ging nicht") && !LOESCHEN()[0], "nicht gelöscht: „%s“ „%s“", STATUS(), LOESCHEN());
    geht = true, taste(NSH_T_LOESCHEN), U.jetzt_ms += 900;
    PRUEFE(taste(NSH_T_LOESCHEN) == NSH_S_LISTE && loeschen_n == 2 && loeschen_id == 1 && !S.rezept, "gelöscht: %d-mal, Rezept %u", loeschen_n, loeschen_id);
    U.seite = seite_vorher, nsh_takt(&S, &U);
    // je Sprache der eigene Streifen, ohne Rezepte nichts
    for (uint8_t sp = 0; sp < 7; sp++) {
        L.sprache = sp;
        nsh_takt(&S, &U);
        PRUEFE(wort(NSH_B_KNOEPFE, 4) == 52u * (sp < 5 ? sp : 2u) && wort(NSH_B_KNOEPFE, 6) == wort(NSH_B_KNOEPFE, 4) + 51, "Tasten, Sprache %u", sp);
    }
    L.sprache = 2, L.da = false;
    nsh_takt(&S, &U);
    KNOEPFE(-1, -1);
    L.da = true;
    nsh_takt(&S, &U);

    L.fahrenheit = true;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(WERT(0), "199 \xB0" "F"), "Fahrenheit „%s“", WERT(0));
    L.fahrenheit = false;
    L.sprache = 1;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(WERT(3), "18 / 38.5 g"), "englischer Punkt");
    L.sprache = 2;

    PRUEFE(!strcmp(NAME(), "\xC4thiopien") && stil_zuletzt == NSH_TEXT && links_zuletzt == 20 + NSH_GLYPHE[0xC4 - 0x20].dx, "Name „%s“", NAME());
    S.verlauf = true, S.gueltig = false, U.seite = NSH_S_LISTE;

    // Shot-Seite: bewerten, speichern, voll
    nsh_takt(&S, &U);
    PRUEFE(taste(NSH_T_ZEILE + 1) == NSH_S_SHOT && S.shot == 2, "Shot öffnen");
    U.seite = NSH_S_SHOT;
    PRUEFE(!strcmp(SHOT(76, 115), "01.02. 03:04 1 : 2,0") && !strcmp(SHOT(116, 165), "27 s \xB7 93 \xB0" "C 36,1 g") && rechts_zuletzt >= 282 && rechts_zuletzt <= 284, "Kopf „%s“",
           SHOT(116, 165));
    PRUEFE(wort(NSH_B_STERNE, 0) == 1 && wort(NSH_B_STERNE, 2) == 1 && wort(NSH_B_STERNE, 3) == 2, "Sterne als Icons");
    taste(NSH_T_STERN + 4);
    PRUEFE(sterne_n == 5, "bewerten");
    PRUEFE(!SHOT(415, 479)[0], "noch nicht gespeichert");
    taste(NSH_T_SPEICHERN);
    PRUEFE(!strcmp(SHOT(415, 479), "Shot 01.02 03:04"), "gespeichert „%s“", SHOT(415, 479));
    PRUEFE(!strcmp(SHOT(360, 414), "Gespeichert als"), "Überschrift „%s“", SHOT(360, 414));
    PRUEFE(pakete_zuletzt <= 60, "%d Pakete", pakete_zuletzt);
    shot_dg = 0, L.stand++;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(SHOT(76, 115), "01.02. 03:04") && !strcmp(SHOT(116, 165), "27 s \xB7 93 \xB0" "C"), "ohne Waage „%s“", SHOT(116, 165));
    shot_dg = 361, shot_dosis = 0, L.stand++;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(SHOT(76, 115), "01.02. 03:04") && !strcmp(SHOT(116, 165), "27 s \xB7 93 \xB0" "C 36,1 g"), "ohne Dosis „%s“", SHOT(76, 115));
    shot_dosis = 180, L.stand++;
    // Der gespeicherte Name geht vor, sonst steht unter den Sternen, was beim nächsten Kaffee zu ändern ist
    shot_hinweis = 4, speichern_n = 0, L.stand++;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(SHOT(270, 290), "Weniger Kaffeemehl") && stil_zuletzt == NSH_GOLD && pakete_zuletzt <= 60, "Hinweis „%s“", SHOT(270, 290));
    PRUEFE(abs(links_zuletzt + rechts_zuletzt - 320) <= 2 && !strcmp(SHOT(76, 115), "01.02. 03:04 1 : 2,0"), "mittig %d bis %d", links_zuletzt, rechts_zuletzt);
    shot_hinweis = 0, L.stand++;
    nsh_takt(&S, &U);
    PRUEFE(!SHOT(270, 290)[0], "kein Hinweis");
    test_waage();
    speichern_st = 409, speichern_n = 0;
    taste(NSH_T_SPEICHERN);
    PRUEFE(!strcmp(SHOT(415, 479), "Speicher voll"), "voll „%s“", SHOT(415, 479));

    // 16 breite Zeichen und beide Marken: gekürzt wird der Name, die Marke bleibt
    name_1 = "WWWWWWWWWWWWWWWW";
    n_rez = 2;
    L.stand++, U.seite = 2;
    nsh_takt(&S, &U);
    PRUEFE(strstr(ZEILE(0), "...") && !strcmp(MARKE(0), "Aktiv"), "lang „%s“", ZEILE(0));

    // leere Listen
    n_rez = n_shot = 0;
    L.stand++, U.seite = 2;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(ZEILE(0), "Noch keine Rezepte"), "leer „%s“", ZEILE(0));
    PRUEFE(taste(NSH_T_ZEILE) == 0, "leere Liste öffnet nichts");

    // Lesen scheitert: nichts behaupten, nach kurzer Pause noch einmal
    liste_kaputt = true;
    L.stand++;
    nsh_takt(&S, &U);
    PRUEFE(!ZEILE(0)[0], "Lesefehler zeigt „%s“", ZEILE(0));
    liste_kaputt = false;
    U.jetzt_ms += 100;
    nsh_takt(&S, &U);
    PRUEFE(!ZEILE(0)[0], "zu früh neu versucht");
    U.jetzt_ms += 1000;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(ZEILE(0), "Noch keine Rezepte"), "nach dem Fehler „%s“", ZEILE(0));

    // Taste aus, Sprache für die Leiste
    L.taste = false;
    for (int i = 0; i < NSH_WORTE_LEISTE; i++) PRUEFE(!wort(NSH_B_LEISTE, i), "Taste aus, Wort %d", i);
    PRUEFE((U.seite = 2, taste(NSH_T_LEISTE) == 0), "Taste aus");
    L.taste = true, L.da = false;
    for (int i = 0; i < NSH_WORTE_LEISTE; i++) PRUEFE(!wort(NSH_B_LEISTE, i), "keine Rezepte, Wort %d", i);
    L.taste = false, L.da = true;

    // Shot-Ziel
    L.ziel_von = 10, L.ziel_bis = 60;
    // Linien, Band und Marken liegen nur für von 15–27 und bis 28–45 im Satz. Liegt eines außerhalb, verschwinden beide
    // (100 = kein Element), die Zahlen stimmen weiter
    PRUEFE(wort(NSH_B_ZIEL, 0) == 100 && wort(NSH_B_ZIEL, 1) == 100, "Ziel 10–60: keine Linie");
    PRUEFE(wort(NSH_B_ZIEL, 2) == 2 && wort(NSH_B_ZIEL, 3) == 1 && wort(NSH_B_ZIEL, 4) == 7 && wort(NSH_B_ZIEL, 5) == 1, "Ziffern 10 und 60");
    L.ziel_von = 28, L.ziel_bis = 33;
    PRUEFE(wort(NSH_B_ZIEL, 0) == 100 && wort(NSH_B_ZIEL, 1) == 100, "Ziel 28–33: nie nur eine Linie");
    L.ziel_von = 20, L.ziel_bis = 46;
    PRUEFE(wort(NSH_B_ZIEL, 0) == 100 && wort(NSH_B_ZIEL, 1) == 100, "Ziel 20–46: nie nur eine Linie");
    L.ziel_von = 15, L.ziel_bis = 45;
    PRUEFE(wort(NSH_B_ZIEL, 0) == (uint16_t)-10 && wort(NSH_B_ZIEL, 1) == 15, "Ziel 15–45");
    L.ziel_von = 27, L.ziel_bis = 28;
    PRUEFE(wort(NSH_B_ZIEL, 0) == 2 && wort(NSH_B_ZIEL, 1) == (uint16_t)-2, "Ziel 27–28");
    L.ziel_von = L.ziel_bis = 0;
    PRUEFE(wort(NSH_B_ZIEL, 0) == 0 && wort(NSH_B_ZIEL, 1) == 0, "Ziel unbekannt = 25–30");
    PRUEFE(wort(NSH_B_ZIEL, 2) == 3 && wort(NSH_B_ZIEL, 3) == 6 && wort(NSH_B_ZIEL, 4) == 4 && wort(NSH_B_ZIEL, 5) == 1, "Ziffern 25 und 30");

    // Seite 99 „Rezept“: − und + je Zeile, auch wenn die Hauptplatine noch das Menü meldet; im Bezug gehören die Codes niemandem
    for (int seite = 4; seite < 100; seite += 95)
        for (int i = 0; i < 2 * NSH_W_ANZAHL; i++) {
            U.seite = (uint8_t)seite, wert_was = -1;
            PRUEFE(!taste((uint16_t)(NSH_T_WERT + i)) && wert_was == i / 2 && wert_richtung == (i % 2 ? 1 : -1), "Seite %d, Taste %d: %d %d", seite, i, wert_was, wert_richtung);
        }
    wert_n = 0, U.seite = NSH_S_BEZUG;
    for (int i = 0; i < 2 * NSH_W_ANZAHL; i++) taste((uint16_t)(NSH_T_WERT + i));
    PRUEFE(!wert_n, "%d Tasten wirken im Bezug", wert_n);
    U.seite = NSH_S_ZIEL;
    L.stellen = (nsh_stellen_t){{182, 380, 23, 28, 96, 3500, 5000}, 1, "Kaffee-Crema", false}, L.sprache = 2, L.fahrenheit = false;
    static const char *const SOLL[NSH_W_ANZAHL] = {"18,2 g", "38 g", "23 s", "28 s", ("96 \xB0" "C"), "3,5 s", "5 s"};
    nsh_takt(&S, &U);
    for (int i = 0; i < NSH_W_ANZAHL; i++) PRUEFE(!strcmp(STELLEN(i), SOLL[i]), "Zeile %d „%s“", i, STELLEN(i));
    PRUEFE(!strcmp(STELLEN(7), "Gewicht") && rechts_zuletzt <= 276, "letzte Zeile: Ende „%s“ bis %d", STELLEN(7), rechts_zuletzt);
    L.stellen.ende_art = 2;                 // nur das Ende geändert: Die Seite rechnet neu
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(STELLEN(7), "Zeit"), "Ende geändert „%s“", STELLEN(7));
    // Das Rezept wurde gelöscht, während man es bearbeitet: Nichts steht da, was für ein anderes gälte
    L.stellen = (nsh_stellen_t){.weg = true};
    nsh_takt(&S, &U);
    for (int i = 0; i < NSH_W_ANZAHL + 1; i++) PRUEFE(!strcmp(STELLEN(i), "\x80"), "gelöscht, Zeile %d „%s“", i, STELLEN(i));
    PRUEFE(!lies(3, 60, 99, 0, 319)[0], "gelöscht, Name „%s“", lies(3, 60, 99, 0, 319));
    L.stellen = (nsh_stellen_t){{182, 380, 23, 28, 96, 3500, 5000}, 1, "Kaffee-Crema", false};
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(lies(3, 60, 99, 0, 319), "Kaffee-Crema") && stil_zuletzt == 1, "Name „%s“", lies(3, 60, 99, 0, 319));
    static const char *const OHNE[5] = {"Senza ricetta", "No recipe", "Ohne Rezept", "Sans recette", "Utan recept"}, *const AUS[5] = {"Spenta", "Off", "Aus", "Arr\xEAt", "Av"};
    for (int sp = 0; sp < 10; sp++) {
        // Die breitesten Werte passen zwischen − (bis 191) und + (ab 264), in jeder Sprache und Einheit
        L.sprache = (uint8_t)(sp % 5), L.fahrenheit = sp > 4;
        L.stellen = (nsh_stellen_t){{288, 2000, 60, 60, 100, 8000, 9500}, 3, "MMMMMMMMMMMMMMMMMMMMMMMM", false};
        nsh_takt(&S, &U);
        for (int i = 0; i < NSH_W_ANZAHL; i++) {
            const char *t = STELLEN(i);
            PRUEFE(strlen(t) >= 3 && !strstr(t, "..") && links_zuletzt >= 193 && rechts_zuletzt <= 262, "Sprache %d, Zeile %d „%s“ %d–%d", sp, i, t, links_zuletzt, rechts_zuletzt);
        }
        PRUEFE(!strncmp(lies(3, 60, 99, 0, 319), "MMMMMMM", 7), "langer Name „%s“", lies(3, 60, 99, 0, 319));
        static const char *const BEIDES[5] = {"Peso / Tempo", "Weight / Time", "Gewicht / Zeit", "Poids / Temps", "Vikt / Tid"};
        PRUEFE(!strcmp(STELLEN(7), BEIDES[sp % 5]), "Sprache %d, Ende „%s“", sp, STELLEN(7));
        L.stellen = (nsh_stellen_t){.w = {0, 0, 25, 30, 0, 0, 5000}};
        nsh_takt(&S, &U);
        PRUEFE(!strcmp(STELLEN(NSH_W_VORBR), AUS[sp % 5]) && !strcmp(lies(3, 60, 99, 0, 319), OHNE[sp % 5]), "ohne: „%s“", STELLEN(NSH_W_VORBR));
        for (int i = 0; i < NSH_W_ANZAHL; i++)
            if (i != NSH_W_VON && i != NSH_W_BIS && i != NSH_W_VORBR) PRUEFE(!strcmp(STELLEN(i), "\x80"), "Zeile %d ohne Wert „%s“", i, STELLEN(i));
    }
    L.sprache = 2, L.fahrenheit = false;

    // Volle Liste, breiteste Texte in jeder Sprache: alles passt in die Pakete, nichts ragt über den Rand
    name_1 = "MMMMMMMMMMMMMMMM";
    n_rez = 60, n_shot = 60;
    for (int sp = 0; sp < 5; sp++) {
        L.sprache = (uint8_t)sp;
        L.anw_id = 1, L.anw = NSH_A_FEHLER, L.stand++, rez_ende = 3;
        S.rezept = 1, S.verlauf = false, U.seite = NSH_S_REZEPT;
        nsh_takt(&S, &U);
        PRUEFE(STATUS()[0] && !strstr(STATUS(), "..") && pakete_zuletzt <= 10 * NSH_BL_REZEPT, "Fehler, Sprache %d „%s“", sp, STATUS());
        S.meldung = 3, L.stand++;
        nsh_takt(&S, &U);
        PRUEFE(strlen(STATUS()) > 4 && !strstr(STATUS(), "..") && pakete_zuletzt <= 10 * NSH_BL_REZEPT, "Ging nicht, Sprache %d „%s“", sp, STATUS());
        S.meldung = 0;
        L.anw = NSH_A_KEINS, L.fahrenheit = sp == 1, L.stand++, taste(NSH_T_LOESCHEN);
        PRUEFE(strlen(LOESCHEN()) >= 4 && !strstr(LOESCHEN(), "..") && links_zuletzt >= 178 && rechts_zuletzt <= 286 && pakete_zuletzt <= 10 * NSH_BL_REZEPT, "Löschen, Sprache %d „%s“", sp, LOESCHEN());
        L.fahrenheit = false, S.frage_ms = 0;
    }
    // Kein Rezept aktiv: Oben steht „Ohne Rezept“ und öffnet, was dann gilt. Zu verwenden oder zum Standard zu machen gibt es dort nichts
    L.sprache = 2, L.anw_id = 0, L.anw = NSH_A_KEINS, L.stand++, ohne_rezept = true, n_rez = 2, rez_ende = 1;
    U.seite = NSH_S_LISTE, taste(NSH_T_REZEPTE);
    PRUEFE(!strcmp(ZEILE(0), "Ohne Rezept") && !strcmp(MARKE(0), "Aktiv"), "Ohne Rezept „%s“ „%s“", ZEILE(0), MARKE(0));
    PRUEFE(!strcmp(ZEILE(1), "Huila") && taste(NSH_T_ZEILE + 1) == NSH_S_REZEPT && S.rezept == 1, "danach die Rezepte");
    PRUEFE(taste(NSH_T_ZEILE) == NSH_S_REZEPT && !S.rezept && !rez_id, "öffnet die allgemeinen Werte");
    U.seite = NSH_S_REZEPT;
    PRUEFE(!strcmp(NAME(), "Ohne Rezept") && stil_zuletzt == NSH_GRAU && !strcmp(WERT(0), "94 \xB0" "C"), "Seite „%s“ „%s“", NAME(), WERT(0));
    static const uint16_t LEER[24] = {0x0006, 3, 41, 0, 104, 319, 155, 0, 310, NSH_WAAGE_SEITE + 1, 0, 0, 319, 51, 0, 362, NSH_WAAGE_SEITE + 1, 0, 0, 159, 47, 160, 416, 0xFF00};
    for (int i = 0; i < 24; i++) PRUEFE(wort(NSH_B_KNOEPFE, i) == LEER[i], "✓ Aktiv, „Als Standard“ und „Löschen“ zugedeckt: Wort %d %u", i, wort(NSH_B_KNOEPFE, i));
    loeschen_n = 0, taste(NSH_T_LOESCHEN), U.jetzt_ms += 1000, taste(NSH_T_LOESCHEN);
    PRUEFE(!loeschen_n && !LOESCHEN()[0], "ohne Rezept gibt es nichts zu löschen");
    verwendet = standard_id = 0;
    taste(NSH_T_VERWENDEN), taste(NSH_T_STANDARD);
    PRUEFE(!verwendet && !standard_id && !STATUS()[0], "Tasten ohne Rezept tun nichts");
    L.stellen.w[NSH_W_AUSBEUTE] = 420;      // auf 99 geändert: Zurück auf 31 steht der neue Wert, ohne dass sich an den Rezepten etwas tat
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(WERT(3), "\x80 / 42 g"), "nach dem Bearbeiten „%s“", WERT(3));
    // Neustart des ESP, während 31 steht: Er weiß nicht mehr, welches gewählt war, und zeigt das aktive. Die Tasten gelten diesem
    ohne_rezept = false, ist_aktiv = ist_standard = false, name_1 = "Crema", L.stand++;
    nsh_takt(&S, &U);
    PRUEFE(!strcmp(NAME(), "Crema"), "das aktive „%s“", NAME());
    taste(NSH_T_VERWENDEN), taste(NSH_T_STANDARD);
    PRUEFE(verwendet == 1 && standard_id == 1, "gelten dem gezeigten: %d %d", verwendet, standard_id);

    test_neu();
    test_dosis();
    test_geraet();
    test_brauen();

    // Was nicht mehr da ist, steht als Null im Speicher: Icon 0 ist unsichtbar
    PRUEFE(!NSH_GLYPHE[0xAD - 0x20].b, "weiches Trennzeichen hat kein Bild");

    printf("shots_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
