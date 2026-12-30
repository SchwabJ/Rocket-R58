// Daten über Neustarts (n_speicher.c) am Mac: Ring im Flash mit Umlauf, Stromausfall an jeder Stelle eines Satzes,
// Müll im Bereich, fremde und alte Versionen. Der Flash verhält sich wie NOR (löschen = 0xFF, schreiben löscht nur
// Bits). Inhalt (Bezüge, Tage, Verlauf) gegen den Simulator prüft vergleich.py („Neustart mit gespeicherten Daten“).
//
//   speicher_test <protokoll.json>     → letzte Zeile "speicher_test: N Prüfungen, 0 Fehler", Rückgabe 1 bei Fehlern
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "n_api_platine.h"
#include "n_intern.h"

#define GROESSE 0xDA000u              // wie der Bereich auf dem S3 (218 Sektoren)
#define START_MS 1765353600000LL     // 10.12.2025

static uint8_t flash[GROESSE];
static long rest = -1;               // Bytes bis zum Stromausfall, -1 = unbegrenzt
static int pruefungen, fehler;
static char *vertrag;
static size_t vertrag_len;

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

static bool lesen(void *c, uint32_t a, void *d, uint32_t n)
{
    (void)c;
    if (a + n > GROESSE) return false;
    memcpy(d, flash + a, n);
    return true;
}
static bool schreiben(void *c, uint32_t a, const void *d, uint32_t n)
{
    (void)c;
    if (a + n > GROESSE) return false;
    uint32_t m = n;
    if (rest >= 0 && (long)m > rest) m = (uint32_t)rest;
    for (uint32_t i = 0; i < m; i++) flash[a + i] &= ((const uint8_t *)d)[i];
    if (rest >= 0) rest -= m;
    return m == n;
}
static bool loeschen(void *c, uint32_t a)
{
    (void)c;
    if (a % 4096 || a + 4096 > GROESSE || rest == 0) return false;
    memset(flash + a, 0xFF, 4096);
    return true;
}

static void info(void *c, n_system_info_t *i)
{
    (void)c;
    memset(i, 0, sizeof *i);
    i->fw = "speicher_test";
    i->heap_frei = i->psram_frei = -1;
    i->ntp_letzte_ms = N_KEINE;
}

static n_kern_t *starten(int64_t ms)
{
    static n_plattform_t pf;
    pf.system_info = info;
    pf.speicher_groesse = GROESSE;
    pf.speicher_lesen = lesen;
    pf.speicher_schreiben = schreiben;
    pf.speicher_loeschen = loeschen;
    rest = -1;
    char f[200] = "";
    n_kern_t *k = n_kern_neu(vertrag, vertrag_len, "1a", &pf, ms, f, sizeof f);
    if (!k) {
        printf("Kern startet nicht: %s\n", f);
        exit(2);
    }
    return k;
}

// Testsätze: Typ 9, Inhalt = laufende Nummer (4 Byte) und Füllbytes, Länge aus der Nummer
static uint32_t satz_laenge(uint32_t nr) { return 4u + (nr * 37u) % 1500u; }

static bool satz(n_kern_t *k, int art, uint32_t nr)
{
    static uint8_t p[2048];
    uint32_t n = satz_laenge(nr);
    memcpy(p, &nr, 4);
    for (uint32_t i = 4; i < n; i++) p[i] = (uint8_t)(nr + i);
    return nsp_satz_schreiben(k, art, 9, 1, p, n);
}

typedef struct {
    uint32_t nr[4096];
    int n, kaputt;
} gelesen_t;

static void sammeln(n_kern_t *k, uint8_t typ, uint8_t ver, const uint8_t *p, uint32_t len, void *c)
{
    (void)k;
    gelesen_t *g = (gelesen_t *)c;
    uint32_t nr;
    if (typ != 9 || ver != 1 || len < 4) {
        g->kaputt++;
        return;
    }
    memcpy(&nr, p, 4);
    bool gut = len == satz_laenge(nr);
    for (uint32_t i = 4; gut && i < len; i++) gut = p[i] == (uint8_t)(nr + i);
    if (!gut) g->kaputt++;
    else if (g->n < 4096) g->nr[g->n++] = nr;
}

static gelesen_t *laden(n_kern_t *k, int art)
{
    static gelesen_t g;
    memset(&g, 0, sizeof g);
    nsp_bereich_laden(k, art, sammeln, &g);
    return &g;
}

// geladen = lückenlose Folge, die mit letzter endet und mindestens mindestens Sätze hat
static void folge_pruefen(const gelesen_t *g, uint32_t letzter, int mindestens, const char *was)
{
    PRUEFE(g->kaputt == 0, "%s: %d kaputte Sätze geliefert", was, g->kaputt);
    PRUEFE(g->n >= mindestens, "%s: nur %d Sätze (mindestens %d)", was, g->n, mindestens);
    PRUEFE(g->n > 0 && g->nr[g->n - 1] == letzter, "%s: letzter %u statt %u", was, g->n ? g->nr[g->n - 1] : 0,
           letzter);
    for (int i = 1; i < g->n; i++)
        if (g->nr[i] != g->nr[i - 1] + 1) {
            PRUEFE(false, "%s: Lücke nach %u", was, g->nr[i - 1]);
            break;
        }
}

static void umlauf(void)
{
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(START_MS);
    const int art = NSP_TAGE;                 // 16 Sektoren
    uint32_t nr = 0;
    // mehrere Umläufe, dazwischen Neustarts (danach geht es im angefangenen Sektor weiter)
    for (int runde = 0; runde < 12; runde++) {
        for (int i = 0; i < 37; i++) PRUEFE(satz(k, art, ++nr), "Satz %u nicht geschrieben", nr);
        n_kern_frei(k);
        k = starten(START_MS);
        gelesen_t *g = laden(k, art);
        // Kapazität: 15 volle Sektoren zu 4080 Byte, Sätze im Mittel ~770 Byte → mindestens 60
        folge_pruefen(g, nr, nr < 60 ? (int)nr : 60, "Umlauf");
    }
    printf("Umlauf: %u Sätze in 12 Runden mit Neustart, zuletzt %d im Ring (16 Sektoren)\n", nr, laden(k, art)->n);
    nsp_bereich_t *b = &k->sp.b[art];
    uint32_t loeschungen = b->loeschungen;
    PRUEFE(satz(k, art, ++nr), "Satz nach Neustart");
    PRUEFE(b->loeschungen <= loeschungen + 1, "nach Neustart neu gelöscht: %u", b->loeschungen - loeschungen);
    n_kern_frei(k);
}

static void stromausfall(void)
{
    // Abbruch an jeder Stelle des 6. Satzes (über eine Sektorgrenze), danach Neustart und ein weiterer Satz
    for (long schnitt = 0; schnitt < 1700; schnitt += 13) {
        memset(flash, 0xFF, sizeof flash);
        n_kern_t *k = starten(START_MS);
        const int art = NSP_BEZUEGE;
        for (uint32_t nr = 1; nr <= 5; nr++) satz(k, art, nr);
        rest = schnitt;
        bool ganz = satz(k, art, 6);
        n_kern_frei(k);
        k = starten(START_MS);
        gelesen_t *g = laden(k, art);
        folge_pruefen(g, ganz ? 6 : 5, ganz ? 6 : 5, "Stromausfall");
        satz(k, art, 7);
        n_kern_frei(k);
        k = starten(START_MS);
        g = laden(k, art);
        PRUEFE(g->kaputt == 0 && g->n >= 6 && g->nr[g->n - 1] == 7 && g->nr[4] == 5,
               "Stromausfall bei %ld: nach dem nächsten Satz %d Sätze, letzter %u", schnitt, g->n,
               g->n ? g->nr[g->n - 1] : 0);
        n_kern_frei(k);
    }
}

static void muell(void)
{
    // ganzer Bereich Zufall: nichts Gültiges, kein Absturz, danach normal
    srand(58);
    for (size_t i = 0; i < sizeof flash; i++) flash[i] = (uint8_t)rand();
    n_kern_t *k = starten(START_MS);
    PRUEFE(k->l.b_n == 0 && k->l.a_n == 0 && k->l.n_tage == 0, "Müll: Daten geladen");
    for (uint32_t nr = 1; nr <= 30; nr++) satz(k, NSP_VERLAUF, nr);
    n_kern_frei(k);
    k = starten(START_MS);
    folge_pruefen(laden(k, NSP_VERLAUF), 30, 30, "nach Müll");
    n_kern_frei(k);
    // Bitfehler mitten im Ring: der betroffene Satz fehlt, ab dem nächsten Sektor geht es weiter
    memset(flash, 0xFF, sizeof flash);
    k = starten(START_MS);
    for (uint32_t nr = 1; nr <= 40; nr++) satz(k, NSP_VERLAUF, nr);
    uint32_t adr = k->sp.b[NSP_VERLAUF].start + 2 * 4096 + 1000;
    flash[adr] ^= 0x10;
    n_kern_frei(k);
    k = starten(START_MS);
    gelesen_t *g = laden(k, NSP_VERLAUF);
    PRUEFE(g->kaputt == 0 && g->n >= 30 && g->n < 40 && g->nr[g->n - 1] == 40, "Bitfehler: %d Sätze, letzter %u", g->n,
           g->n ? g->nr[g->n - 1] : 0);
    PRUEFE(k->sp.b[NSP_VERLAUF].verworfen >= 1, "Bitfehler nicht gezählt");
    n_kern_frei(k);
}

static void versionen(void)
{
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(START_MS);
    // Bezug mit unbekannter Version und Tage mit falscher Länge: beides wird übersprungen, N startet leer
    uint8_t p[64] = {1, 0, 0, 0};
    nsp_satz_schreiben(k, NSP_BEZUEGE, 1, 99, p, sizeof p);
    nsp_satz_schreiben(k, NSP_TAGE, 3, 1, p, 5);
    n_kern_frei(k);
    k = starten(START_MS);
    PRUEFE(k->l.b_n == 0 && k->l.n_tage == 0, "alte Version geladen: %d Bezüge, %d Tage", k->l.b_n, k->l.n_tage);
    PRUEFE(k->sp.b[NSP_BEZUEGE].verworfen == 1 && k->sp.b[NSP_TAGE].verworfen == 1, "Versionen nicht verworfen");
    n_kern_frei(k);
    // Sektoren eines anderen Formats (Kennung NSP2) zählen als leer
    memset(flash, 0xFF, sizeof flash);
    k = starten(START_MS);
    for (uint32_t nr = 1; nr <= 3; nr++) satz(k, NSP_AUFHEIZUNGEN, nr);
    flash[k->sp.b[NSP_AUFHEIZUNGEN].start + 3] = '2';
    n_kern_frei(k);
    k = starten(START_MS);
    PRUEFE(laden(k, NSP_AUFHEIZUNGEN)->n == 0, "fremdes Format geladen");
    n_kern_frei(k);
    // Bezug der Version 1 (vor dem, ohne unter_soll): wird übernommen, unter_soll false, keine Erholung
    memset(flash, 0xFF, sizeof flash);
    k = starten(START_MS);
    uint8_t v1[64];
    uint32_t n = 0;
    const uint32_t nr = 7, erholung = 6;
    const int64_t start = START_MS - 60000;
    const double dauer = 10, temp = 97, nan_ = NAN;
    const uint16_t punkte = 2, t10 = 970;
    memcpy(v1 + n, &nr, 4), n += 4;
    memcpy(v1 + n, &start, 8), n += 8;
    memcpy(v1 + n, &dauer, 8), n += 8;
    v1[n++] = 1;   // Spülen
    v1[n++] = 0;
    memcpy(v1 + n, &erholung, 4), n += 4;
    memcpy(v1 + n, &temp, 8), n += 8;
    memcpy(v1 + n, &temp, 8), n += 8;
    memcpy(v1 + n, &nan_, 8), n += 8;
    memcpy(v1 + n, &punkte, 2), n += 2;
    memcpy(v1 + n, &t10, 2), n += 2;
    memcpy(v1 + n, &t10, 2), n += 2;
    nsp_satz_schreiben(k, NSP_BEZUEGE, 1, 1, v1, n);
    n_kern_frei(k);
    k = starten(START_MS);
    const nl_bezug_t *b = k->l.b_n ? nl_bezug_nr(&k->l, 0) : NULL;
    PRUEFE(b && b->nr == 7 && b->n_kurve == 2 && !b->unter_soll && b->erholung_s == -1,
           "Bezug Version 1: %s", b ? "falsch übernommen" : "nicht geladen");
    n_kern_frei(k);
}

static void ohne_uhr(void)
{
    // Uhr nicht gestellt (1970 nach Stromausfall): nichts laden, nichts schreiben
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(5000);
    PRUEFE(!k->sp.geladen, "ohne Uhr geladen");
    n_kern_schritt(k, 6000);
    n_kern_daten_sichern(k);
    bool leer = true;
    for (size_t i = 0; i < sizeof flash && leer; i++) leer = flash[i] == 0xFF;
    PRUEFE(leer, "ohne Uhr geschrieben");
    n_kern_schritt(k, START_MS);   // Uhr gestellt (ohne Zeitsprung-Meldung)
    PRUEFE(k->sp.geladen, "nach dem Stellen nicht geladen");
    n_kern_frei(k);
}

static void regel_grenzen(void)
{
    // Gespeicherte Regel außerhalb des Bereichs (z. B. nach geänderten Sollgrenzen): Standard, nicht der alte Wert
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(START_MS);
    n_kern_einstellungen_laden(k, "{\"regeln\":{\"leerlauf.abgesenkt_kaffee_c\":39,\"leerlauf.abgesenkt_dampf_c\":120}}");
    double kaffee = nk_regel_zahl(k, "leerlauf.abgesenkt_kaffee_c", -1), dampf = nk_regel_zahl(k, "leerlauf.abgesenkt_dampf_c", -1);
    PRUEFE(kaffee == 90, "Kaffee abgesenkt %g statt Standard 90", kaffee);
    PRUEFE(dampf == 120, "Dampf abgesenkt %g statt gespeichert 120", dampf);
    n_kern_frei(k);
}

// Strom: Zähler und Aufteilung überstehen den Neustart; Daten von vorher (ohne Aufteilung) bleiben erhalten
static void strom(void)
{
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(START_MS);
    n_kern_schritt(k, START_MS);
    PRUEFE(k->l.n_tage == 1, "kein Tag");
    nl_tag_t *t = &k->l.tage[0];
    t->energie_wh = 1500, t->energie_bekannt = true, t->auf_wh = 900, t->bezug_wh = 100;
    k->l.energie_gesamt_wh = 4321;
    PRUEFE(n_kern_energie_gesichert_wh(k) == 0, "vor dem Sichern: %g", n_kern_energie_gesichert_wh(k));
    n_kern_daten_sichern(k);
    PRUEFE(n_kern_energie_gesichert_wh(k) == 4321, "gesichert: %g", n_kern_energie_gesichert_wh(k));
    k->l.energie_gesamt_wh = 4400;                       // seit dem Sichern: erst nach dem nächsten Sichern gemeldet
    PRUEFE(n_kern_energie_gesichert_wh(k) == 4321, "ungesichert gemeldet");
    n_kern_frei(k);
    k = starten(START_MS);
    t = &k->l.tage[0];
    PRUEFE(k->l.n_tage == 1 && t->energie_wh == 1500 && t->auf_wh == 900 && t->bezug_wh == 100, "Aufteilung nicht geladen");
    PRUEFE(k->l.energie_gesamt_wh == 4321 && n_kern_energie_gesichert_wh(k) == 4321, "Zähler: %g", k->l.energie_gesamt_wh);
    n_kern_frei(k);
    // Echter Kaltstart nach Stromausfall: Uhr auf 1970, erst später NTP (main.cpp ruft dann n_kern_zeitsprung)
    k = starten(5000);
    n_kern_schritt(k, 6000);
    n_kern_zeitsprung(k, 6200, START_MS);
    n_kern_schritt(k, START_MS);
    t = k->l.n_tage ? &k->l.tage[0] : NULL;
    PRUEFE(t && t->energie_wh >= 1500 && t->auf_wh >= 900, "Kaltstart: Tage nicht geladen");
    PRUEFE(k->l.energie_gesamt_wh >= 4321, "Kaltstart: Zähler %g", k->l.energie_gesamt_wh);
    n_kern_daten_sichern(k);
    n_kern_frei(k);
    k = starten(START_MS);
    PRUEFE(k->l.n_tage >= 1 && k->l.energie_gesamt_wh >= 4321, "Kaltstart und Neustart: Zähler %g", k->l.energie_gesamt_wh);
    n_kern_frei(k);
    // Tage wie bisher gespeichert, ohne Satz „Strom“: Tage da, Aufteilung unbekannt, Zähler bei 0
    memset(flash, 0xFF, sizeof flash);
    k = starten(START_MS);
    uint8_t p[128] = {0};
    uint32_t n = 8;
    p[n++] = 1;
    memcpy(p + n, "2026-12-09", 11), n += 11;
    n += 5 * 4 + 3 * 8;
    const double wh = 1360;
    memcpy(p + n, &wh, 8), n += 8;
    p[n++] = 1;
    nsp_satz_schreiben(k, NSP_TAGE, 3, 1, p, n);
    n_kern_frei(k);
    k = starten(START_MS);
    t = &k->l.tage[0];
    PRUEFE(k->l.n_tage == 1 && t->energie_wh == 1360 && t->energie_bekannt, "alte Tage verloren");
    PRUEFE(isnan(t->auf_wh) && isnan(t->bezug_wh), "Aufteilung für alte Tage erfunden");
    PRUEFE(k->l.energie_gesamt_wh == 0, "Zähler ohne Satz: %g", k->l.energie_gesamt_wh);
    n_kern_frei(k);
}

// ------------------------------------------------------------------ Alte Sätze (Format ändern heißt alten Satz lesen können)
static void u8(uint8_t *p, uint32_t *n, uint8_t v) { p[(*n)++] = v; }
static void roh(uint8_t *p, uint32_t *n, const void *d, uint32_t m) { memcpy(p + *n, d, m), *n += m; }
static void u16(uint8_t *p, uint32_t *n, uint16_t v) { roh(p, n, &v, 2); }
static void u32(uint8_t *p, uint32_t *n, uint32_t v) { roh(p, n, &v, 4); }
static void i64(uint8_t *p, uint32_t *n, int64_t v) { roh(p, n, &v, 8); }
static void f64(uint8_t *p, uint32_t *n, double v) { roh(p, n, &v, 8); }
static void f32(uint8_t *p, uint32_t *n, float v) { roh(p, n, &v, 4); }

// Tagessatz wie 0.1.x und 0.2.0 (tage_satz in 59684f9): nr, gesamt, Anzahl; je Tag Datum, 5 Zähler, 4 Summen, bekannt
typedef struct {
    const char *datum;
    int32_t bezuege, spuelen, reinigung, wasser, aufheizungen;
    double laufzeit_s, bereit_s, aufwaerm_s, wh;
} alt_tag_t;

static void tage_020(n_kern_t *k, int32_t nr, int32_t gesamt, const alt_tag_t *t, int anzahl)
{
    static uint8_t p[9 + 64 * NL_TAGE];
    uint32_t n = 0;
    u32(p, &n, (uint32_t)nr), u32(p, &n, (uint32_t)gesamt), u8(p, &n, (uint8_t)anzahl);
    for (int i = 0; i < anzahl; i++) {
        char d[11] = {0};
        memcpy(d, t[i].datum, 10);
        roh(p, &n, d, 11);
        u32(p, &n, (uint32_t)t[i].bezuege), u32(p, &n, (uint32_t)t[i].spuelen), u32(p, &n, (uint32_t)t[i].reinigung);
        u32(p, &n, (uint32_t)t[i].wasser), u32(p, &n, (uint32_t)t[i].aufheizungen);
        f64(p, &n, t[i].laufzeit_s), f64(p, &n, t[i].bereit_s), f64(p, &n, t[i].aufwaerm_s), f64(p, &n, t[i].wh);
        u8(p, &n, 1);
    }
    nsp_satz_schreiben(k, NSP_TAGE, 3, 1, p, n);
}

// Bezugssatz Version 2 ohne Kurve
static void bezug_020(n_kern_t *k, int32_t nr, int64_t start_ms, double dauer, int klasse)
{
    uint8_t p[64];
    uint32_t n = 0;
    u32(p, &n, (uint32_t)nr), i64(p, &n, start_ms), f64(p, &n, dauer);
    u8(p, &n, (uint8_t)klasse), u8(p, &n, 0), u32(p, &n, 0xFFFFFFFFu);
    f64(p, &n, 93), f64(p, &n, 92), f64(p, &n, 120);
    u8(p, &n, 0), u16(p, &n, 0);
    nsp_satz_schreiben(k, NSP_BEZUEGE, 1, 2, p, n);
}

static int64_t lokal(int tag, int h, int mi) { return nz_ms_aus_lokal(2026, 12, tag, h, mi, 0); }

static const nl_tag_t *am(n_kern_t *k, const char *d) { return nl_tag_suchen(&k->l, d); }

static void zaehler(n_kern_t *k, const char *d, int b, int s, int r, int w, const char *was)
{
    const nl_tag_t *t = am(k, d);
    PRUEFE(t && t->bezuege == b && t->spuelen == s && t->reinigung == r && t->wasser == w,
           "%s %s: %d/%d/%d/%d statt %d/%d/%d/%d", was, d, t ? t->bezuege : -1, t ? t->spuelen : -1,
           t ? t->reinigung : -1, t ? t->wasser : -1, b, s, r, w);
}

static void alte_tage(void)
{
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(lokal(24, 12, 0));
    const alt_tag_t t[2] = {{"2026-12-22", 3, 4, 1, 2, 5, 3600, 1800, 900, 1234},
                            {"2026-12-23", 2, 1, 0, 0, 1, 60, 30, 600, 500}};
    tage_020(k, 17, 40, t, 2);
    n_kern_frei(k);
    // Kaltstart: Uhr 1970, ein Takt, dann NTP (so gingen die Tage bis 0.2.0 verloren)
    k = starten(5000);
    n_kern_schritt(k, 6000);
    n_kern_zeitsprung(k, 6200, lokal(24, 12, 0));
    n_kern_schritt(k, lokal(24, 12, 0));
    zaehler(k, "2026-12-22", 3, 4, 1, 2, "Satz 0.2.0");
    zaehler(k, "2026-12-23", 2, 1, 0, 0, "Satz 0.2.0");
    const nl_tag_t *a = am(k, "2026-12-22");
    PRUEFE(a && a->aufheizungen == 5 && a->laufzeit_s == 3600 && a->bereit_s == 1800 && a->aufwaerm_summe_s == 900 &&
               a->energie_wh == 1234 && a->energie_bekannt && isnan(a->auf_wh) && isnan(a->bezug_wh),
           "Satz 0.2.0: Summen");
    PRUEFE(k->l.gesamt == 40 && k->l.nr == 17, "gesamt %d, nr %d", (int)k->l.gesamt, (int)k->l.nr);
    n_kern_frei(k);
}

// Wie an der Maschine: Der Tagessatz ist schon überschrieben (nur heute, alles 0), die Bezugsliste ist noch da
static void nachrechnen(void)
{
    memset(flash, 0xFF, sizeof flash);
    const int64_t jetzt = lokal(24, 11, 57);
    n_kern_t *k = starten(jetzt);
    bezug_020(k, 1, lokal(22, 23, 59), 25, NLK_BEZUG);       // kurz vor Mitternacht Ortszeit (UTC noch 22 Uhr)
    bezug_020(k, 2, lokal(23, 0, 1), 8, NLK_SPUELEN);        // kurz danach (UTC noch der 22.)
    bezug_020(k, 3, lokal(23, 21, 48), 13.7, NLK_BEZUG);
    bezug_020(k, 4, lokal(23, 21, 50), 9, NLK_REINIGUNG);
    bezug_020(k, 5, lokal(23, 21, 52), 2, NLK_GESTE);
    bezug_020(k, 6, lokal(24, 9, 8), 27.5, NLK_BEZUG);
    bezug_020(k, 7, lokal(24, 9, 10), 70, NLK_WASSER);
    const alt_tag_t t = {"2026-12-24", 0, 0, 0, 0, 1, 600, 0, 0, 300};
    tage_020(k, 7, 0, &t, 1);
    n_kern_frei(k);
    k = starten(jetzt);
    n_kern_schritt(k, jetzt);
    for (int lauf = 0; lauf < 2; lauf++) {
        const char *was = lauf ? "zweiter Neustart" : "nachgerechnet";
        zaehler(k, "2026-12-22", 1, 0, 0, 0, was);
        zaehler(k, "2026-12-23", 1, 1, 1, 0, was);
        zaehler(k, "2026-12-24", 1, 0, 0, 1, was);
        PRUEFE(k->l.gesamt == 3, "%s: gesamt %d statt 3", was, (int)k->l.gesamt);
        const n_wert_t *h = &k->wert[RP_W_BEZUG_HEUTE], *w = &k->wert[RP_W_BEZUG_WOCHE];
        PRUEFE(h->art == NW_ZAHL && h->z == 1 && w->art == NW_ZAHL && w->z == 3, "%s: heute %g, 7 Tage %g", was, h->z, w->z);
        const nl_tag_t *a = am(k, "2026-12-23"), *b = am(k, "2026-12-24");
        PRUEFE(a && !a->energie_bekannt && isnan(a->auf_wh) && isnan(a->bezug_wh), "%s: Strom für den 23. erfunden", was);
        PRUEFE(b && b->energie_wh >= 300 && b->laufzeit_s >= 600 && b->aufheizungen == 1, "%s: Rest von heute weg", was);
        if (lauf) break;
        n_kern_daten_sichern(k);
        n_kern_frei(k);
        k = starten(jetzt + 60000);
        n_kern_schritt(k, jetzt + 60000);
    }
    n_kern_frei(k);
    // Ohne gesichertes Nachrechnen (Stromausfall direkt nach dem Start) rechnet der nächste Start erneut
    k = starten(jetzt + 120000);
    n_kern_schritt(k, jetzt + 120000);
    zaehler(k, "2026-12-23", 1, 1, 1, 0, "dritter Neustart");
    n_kern_frei(k);
    // Höhere Zähler bleiben; volle Tagesliste: ein älterer Tag aus der Liste verdrängt keinen neueren
    memset(flash, 0xFF, sizeof flash);
    k = starten(jetzt);
    bezug_020(k, 1, nz_ms_aus_lokal(2026, 10, 1, 12, 0, 0), 25, NLK_BEZUG);
    bezug_020(k, 2, lokal(24, 9, 8), 27.5, NLK_BEZUG);
    static alt_tag_t voll[NL_TAGE];
    static char datum[NL_TAGE][11];
    for (int i = 0; i < NL_TAGE; i++) {   // 15.11. bis 24.12.
        nz_datum(lokal(24, 12, 0) - (int64_t)(NL_TAGE - 1 - i) * 86400000LL, datum[i], sizeof datum[i]);
        voll[i] = (alt_tag_t){datum[i], 5, 0, 0, 0, 0, 0, 0, 0, 0};
    }
    tage_020(k, 2, 500, voll, NL_TAGE);
    n_kern_frei(k);
    k = starten(jetzt);
    zaehler(k, "2026-12-24", 5, 0, 0, 0, "höherer Zähler");
    zaehler(k, datum[0], 5, 0, 0, 0, "volle Liste");
    PRUEFE(!am(k, "2026-10-01") && k->l.n_tage == NL_TAGE && k->l.gesamt == 500, "volle Liste: %d Tage, gesamt %d",
           k->l.n_tage, (int)k->l.gesamt);
    n_kern_frei(k);
}

static bool journal_hat(const n_kern_t *k, const char *teil)
{
    for (int i = 0; i < NJ_JOURNAL; i++)
        if (k->journal[i].id && strstr(k->journal[i].text, teil)) return true;
    return false;
}

// Verlaufssätze (Version 2) von Firmware mit kürzerer Wertliste: Spalten sind Nummern in DEREN Liste
static void alter_verlauf(void)
{
    // Aus der Git-Geschichte von protokoll/protokoll.yaml: später eingefügte Werte, Kennung je Liste (03fac1a, 8f4a907,
    // 2fd2ba2, 6551da9)
    static const char *const SPAETER[] = {"maschine.leck", "maschine.gefahr", "bereitschaft.noch_min"};
    static const uint32_t KENNUNG[] = {0xC6874052u, 0x324FB736u, 0x38A9AE70u, 0x431C1DE5u};
    for (int g = 0; g <= 3; g++) {
        memset(flash, 0xFF, sizeof flash);
        n_kern_t *k = starten(START_MS);
        int alt_nr[RP_W_ANZAHL], na = 0;
        uint32_t h = 0;
        for (int i = 0; i < RP_W_ANZAHL; i++) {
            const char *id = k->v.werte[i].id;
            bool fehlt = false;
            for (int x = g; x < 3; x++) fehlt = fehlt || !strcmp(id, SPAETER[x]);
            alt_nr[i] = fehlt ? -1 : na++;
            if (fehlt) continue;
            uint8_t t = (uint8_t)k->v.werte[i].typ;
            h = nsp_crc32(nsp_crc32(h, id, strlen(id)), &t, 1);
        }
        PRUEFE(h == KENNUNG[g],
               "Liste %d: Kennung 0x%08X statt 0x%08X. Wertliste geändert? Format ändern heißt alten Satz lesen können: "
               "neuen Wert in WERTE_SPAETER (n_speicher.c) und hier eintragen", g, (unsigned)h, (unsigned)KENNUNG[g]);
        static uint8_t p[8192];
        uint32_t n = 0;
        const int64_t m0 = START_MS / 60000 - 100;
        u32(p, &n, KENNUNG[g]);
        uint16_t spalten = 0;
        for (int i = 0; i < k->verlauf.n; i++) spalten += alt_nr[k->verlauf.r[i].wert] >= 0;
        u16(p, &n, spalten);
        for (int i = 0; i < k->verlauf.n; i++)
            if (alt_nr[k->verlauf.r[i].wert] >= 0) u16(p, &n, (uint16_t)alt_nr[k->verlauf.r[i].wert]);
        i64(p, &n, m0), u16(p, &n, 1);
        for (int i = 0; i < k->verlauf.n; i++)
            if (alt_nr[k->verlauf.r[i].wert] >= 0) f32(p, &n, (float)k->verlauf.r[i].wert + 0.5f);
        nsp_satz_schreiben(k, NSP_VERLAUF, 4, 2, p, n);
        n_kern_frei(k);
        k = starten(START_MS);
        int falsch = 0;
        for (int i = 0; i < k->verlauf.n; i++) {
            const nvl_reihe_t *r = &k->verlauf.r[i];
            const float ist = r->m ? r->m[m0 % NVL_MIN] : NAN;
            if (alt_nr[r->wert] >= 0 ? !(ist == (float)r->wert + 0.5f) : !isnan(ist)) falsch++;
        }
        PRUEFE(!falsch && k->sp.b[NSP_VERLAUF].verworfen == 0, "Liste %d: %d Reihen falsch, %u verworfen", g, falsch,
               (unsigned)k->sp.b[NSP_VERLAUF].verworfen);
        n_kern_frei(k);
    }
    // Unbekannte Liste: übersprungen und gezählt, aber keine Meldung im Journal (kein Handlungsbedarf)
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(START_MS);
    uint8_t p[32] = {0};
    nsp_satz_schreiben(k, NSP_VERLAUF, 4, 2, p, sizeof p);
    nsp_satz_schreiben(k, NSP_VERLAUF, 4, 1, p, sizeof p);
    n_kern_frei(k);
    k = starten(START_MS);
    PRUEFE(k->sp.b[NSP_VERLAUF].verworfen == 2, "unbekannter Verlauf: %u", (unsigned)k->sp.b[NSP_VERLAUF].verworfen);
    PRUEFE(!journal_hat(k, "übersprungen"), "Journal meldet alten Verlauf");
    n_kern_frei(k);
    k = starten(START_MS);
    nsp_satz_schreiben(k, NSP_BEZUEGE, 1, 99, p, sizeof p);
    n_kern_frei(k);
    k = starten(START_MS);
    PRUEFE(journal_hat(k, "Gespeicherte Daten: 1 Sätze"), "Journal verschweigt unlesbaren Bezug");
    n_kern_frei(k);
}

// „Wartung erledigt“ vor dem Stellen der Uhr (Kaltstart): Der Anker wandert beim Zeitsprung mit, der Bezugsanker zählt
// erst ab dem geladenen Zähler
static void wartung_ohne_uhr(void)
{
    static const char *const REGELN = "{\"schema\":3,\"regeln\":{\"wartung.filter_monate\":6,\"wartung.entkalken_monate\":24,"
                                      "\"wartung.rueckspuelen_bezuege\":100}}";
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(START_MS);
    n_kern_schritt(k, START_MS);
    k->l.gesamt = 500;                                   // vorhandene Bezüge
    n_kern_daten_sichern(k);
    n_kern_frei(k);
    k = starten(5000);
    n_kern_einstellungen_laden(k, REGELN);
    n_kern_schritt(k, 6000);
    for (int i = 0; i < k->v.n_wartung; i++) nau_wartung_erledigt(k, k->v.wartung[i].art, 6000, "web");
    n_kern_zeitsprung(k, 6200, START_MS);
    n_kern_schritt(k, START_MS);
    PRUEFE(k->l.gesamt == 500, "Zähler nicht geladen: %lld", (long long)k->l.gesamt);
    PRUEFE(k->v.n_wartung == 3, "%d Wartungen", k->v.n_wartung);
    for (int i = 0; i < k->v.n_wartung; i++) {
        PRUEFE(k->w[i].seit == 0 && k->w[i].faellig == 0, "%s: seit %lld, fällig %d", k->v.wartung[i].art,
               (long long)k->w[i].seit, k->w[i].faellig);
        PRUEFE(k->w[i].ms >= START_MS - 1000, "%s: Anker %lld", k->v.wartung[i].art, (long long)k->w[i].ms);
    }
    n_kern_frei(k);
}

// Wasserhärte (wartung.haerte_dh): verkürzt nur den Abstand von „Entkalken“. Die eingestellten Monate bleiben,
// Rückspülen und Wasserfilter bleiben, wie sie sind
static int wartung_nr(const n_kern_t *k, const char *art)
{
    for (int i = 0; i < k->v.n_wartung; i++)
        if (!strcmp(k->v.wartung[i].art, art)) return i;
    return -1;
}

static int abstand(const n_kern_t *k, const char *art)
{
    const int i = wartung_nr(k, art);
    return i < 0 ? -99 : k->w[i].intervall;
}

static int64_t zeit(int j, int mo, int t)
{
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = j - 1900, tm.tm_mon = mo - 1, tm.tm_mday = t, tm.tm_hour = 12;
    return (int64_t)mktime(&tm) * 1000;
}

static void wartung_haerte(void)
{
    static const struct {
        int haerte, monate, wirksam;
    } FAELLE[] = {{0, 12, 12}, {8, 12, 12}, {9, 12, 9}, {14, 12, 9}, {15, 12, 6}, {21, 12, 6}, {22, 12, 4}, {40, 12, 4},
                  {14, 13, 10}, {21, 13, 7}, {22, 13, 4}, {40, 1, 1}, {40, 2, 1}, {22, 0, 0}};
    for (size_t i = 0; i < sizeof FAELLE / sizeof FAELLE[0]; i++) {
        memset(flash, 0xFF, sizeof flash);
        n_kern_t *k = starten(START_MS);
        char s[160];
        snprintf(s, sizeof s, "{\"schema\":3,\"regeln\":{\"wartung.entkalken_monate\":%d,\"wartung.haerte_dh\":%d,"
                              "\"wartung.filter_monate\":6,\"wartung.rueckspuelen_bezuege\":50}}",
                 FAELLE[i].monate, FAELLE[i].haerte);
        n_kern_einstellungen_laden(k, s);
        n_kern_schritt(k, START_MS);
        PRUEFE(abstand(k, "entkalken") == FAELLE[i].wirksam, "%d °dH, %d Monate: wirksam %d", FAELLE[i].haerte,
               FAELLE[i].monate, abstand(k, "entkalken"));
        PRUEFE(nk_regel_zahl(k, "wartung.entkalken_monate", -1) == FAELLE[i].monate, "eingestellt verändert");
        PRUEFE(abstand(k, "filter") == 6 && abstand(k, "rueckspuelen") == 50, "andere Wartungen mitgezogen");
        n_kern_frei(k);
    }
    // Nicht gesetzt: kein Abstand, die Härte ändert daran nichts
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(START_MS);
    n_kern_einstellungen_laden(k, "{\"schema\":3,\"regeln\":{\"wartung.entkalken_monate\":null,\"wartung.haerte_dh\":22}}");
    n_kern_schritt(k, START_MS);
    PRUEFE(abstand(k, "entkalken") == -1, "nicht gesetzt: %d", abstand(k, "entkalken"));
    n_kern_frei(k);
    // „Fällig ab“ rückt vor: Anker 10.12.2025, 12 Monate, 22 °dH → 4 Monate
    memset(flash, 0xFF, sizeof flash);
    k = starten(START_MS);
    n_kern_einstellungen_laden(k, "{\"schema\":3,\"regeln\":{\"wartung.entkalken_monate\":12,\"wartung.haerte_dh\":22}}");
    n_kern_schritt(k, START_MS);
    const int e = wartung_nr(k, "entkalken");
    PRUEFE(e >= 0 && !strcmp(k->w[e].ab, "2026-04-10"), "fällig ab %s", e >= 0 ? k->w[e].ab : "?");
    PRUEFE(e >= 0 && k->w[e].faellig == 0, "vorher schon fällig");
    n_kern_schritt(k, zeit(2026, 4, 10));
    PRUEFE(e >= 0 && k->w[e].faellig == 1, "am 10.04. noch nicht fällig gemeldet");
    n_kern_frei(k);
}

// Fernsperre: Die Meldung behält ihren Beginn, sonst gilt der Zustand in jedem Takt als neu und geht alle 200 ms hinaus
static int pushes(n_kern_t *k, int64_t ab)
{
    int n = 0;
    for (int64_t t = ab; t < ab + 20000; t += 200) {
        n_kern_schritt(k, t);
        n += n_kern_push_faellig(k, t);
    }
    return n;
}

static long long sperre_seit(n_kern_t *k)
{
    const char *m = strstr(n_kern_zustand_web(k), "Bedienung aus der Ferne gesperrt\",\"seit_ms\":");
    return m ? atoll(strchr(m, ':') + 1) : -1;
}

static void sperre_ruhig(void)
{
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(5000);
    (void)pushes(k, 5000);
    const int ohne = pushes(k, 25000);
    k->sperre = true;
    (void)pushes(k, 45000);
    const int mit = pushes(k, 65000);
    PRUEFE(mit == ohne, "Pushes in 20 s: %d mit Sperre, %d ohne", mit, ohne);
    PRUEFE(sperre_seit(k) == 45000, "Beginn %lld", sperre_seit(k));
    n_kern_zeitsprung(k, 85000, START_MS);
    n_kern_schritt(k, START_MS);
    PRUEFE(sperre_seit(k) == START_MS - 40000, "Beginn nach dem Zeitsprung %lld", sperre_seit(k));
    k->sperre = false;
    n_kern_schritt(k, START_MS + 200);
    k->sperre = true;
    n_kern_schritt(k, START_MS + 400);
    PRUEFE(sperre_seit(k) == START_MS + 400, "neue Sperre beginnt neu: %lld", sperre_seit(k));
    n_kern_frei(k);
}

// Vor einem Neustart ist alles gesichert: „Matter zurücksetzen“ (die Plattform startet neu) und admin/neustart
static int g_einst_n;
static double g_bei_matter_wh;
static int g_bei_matter_einst;
static void einst_merken(void *c, const char *json)
{
    (void)c, (void)json;
    g_einst_n++;
}
static n_kern_t *g_matter_kern;
static int matter_weg(void *c)
{
    (void)c;
    g_bei_matter_wh = n_kern_energie_gesichert_wh(g_matter_kern);
    g_bei_matter_einst = g_einst_n;
    return 1;
}

static void sichern_vor_neustart(void)
{
    static const struct {
        const char *pfad, *koerper;
    } WEGE[] = {{"/api/v1/matter", "{\"aktion\":\"zuruecksetzen\"}"}, {"/api/v1/admin/neustart", "{}"}};
    for (int i = 0; i < 2; i++) {
        memset(flash, 0xFF, sizeof flash);
        n_kern_t *k = g_matter_kern = starten(START_MS);
        k->pf.einstellungen_speichern = einst_merken;
        k->pf.matter_zuruecksetzen = matter_weg;
        n_kern_schritt(k, START_MS);
        k->l.energie_gesamt_wh = 4321;
        ndg_wartung_erledigt(k, "entkalken");            // Diagnosezähler noch nicht gesichert
        g_einst_n = g_bei_matter_einst = 0;
        g_bei_matter_wh = -1;
        n_json_t j;
        nj_init(&j, 256);
        const int st = n_kern_api(k, "POST", WEGE[i].pfad, NULL, WEGE[i].koerper, strlen(WEGE[i].koerper), "web", &j);
        PRUEFE(st == 200, "%s: %d %s", WEGE[i].pfad, st, j.p);
        nj_frei(&j);
        const bool matter = i == 0;
        PRUEFE((matter ? g_bei_matter_wh : n_kern_energie_gesichert_wh(k)) == 4321, "%s: Zähler nicht gesichert", WEGE[i].pfad);
        PRUEFE((matter ? g_bei_matter_einst : g_einst_n) > 0, "%s: Diagnose nicht gesichert", WEGE[i].pfad);
        n_kern_frei(k);
    }
}

// Uhr von Hand (n_uhr.c): Sie darf auch rückwärts und um ein Jahr springen. Gespeichertes bleibt, und es wird weiter gesichert.
static void uhr_springt(void)
{
    memset(flash, 0xFF, sizeof flash);
    const int64_t jetzt = lokal(24, 11, 57), tag = 86400000LL;
    n_kern_t *k = starten(jetzt);
    bezug_020(k, 1, lokal(23, 21, 48), 13.7, NLK_BEZUG);
    bezug_020(k, 2, lokal(24, 9, 8), 27.5, NLK_BEZUG);
    const alt_tag_t t = {"2026-12-24", 0, 0, 0, 0, 1, 600, 0, 0, 300};
    tage_020(k, 2, 0, &t, 1);
    n_kern_frei(k);
    k = starten(jetzt);
    n_kern_schritt(k, jetzt);
    const int64_t wege[] = {jetzt - tag, jetzt + 365 * tag, jetzt - 30 * tag, jetzt};
    int64_t alt = jetzt;
    for (size_t i = 0; i < sizeof wege / sizeof *wege; i++) {
        n_kern_zeitsprung(k, alt, wege[i]);
        for (int s = 0; s < 5; s++) n_kern_schritt(k, wege[i] + s * 61000);
        alt = wege[i] + 4 * 61000;
        PRUEFE(k->sp.geladen && k->l.b_n == 2, "Sprung %zu: %d Bezüge statt 2", i, k->l.b_n);
        PRUEFE(k->l.gesamt == 2, "Sprung %zu: gesamt %d statt 2", i, (int)k->l.gesamt);
    }
    n_kern_daten_sichern(k);
    n_kern_frei(k);
    k = starten(alt + 1000);
    n_kern_schritt(k, alt + 1000);
    PRUEFE(k->l.b_n == 2 && k->l.gesamt == 2, "nach Neustart: %d Bezüge, gesamt %d", k->l.b_n, (int)k->l.gesamt);
    n_kern_frei(k);
}

// Verlauf: Nach einem Sprung zurück liegt Gespeichertes in der Zukunft. Es darf das Aufzeichnen nicht anhalten.
static void uhr_zurueck_verlauf(void)
{
    memset(flash, 0xFF, sizeof flash);
    const int64_t jetzt = lokal(24, 12, 0), tag = 86400000LL;
    n_kern_t *k = starten(jetzt);
    n_kern_schritt(k, jetzt);
    static n_wert_t w[RP_W_ANZAHL];
    for (int i = 0; i < RP_W_ANZAHL; i++) w[i] = (n_wert_t){.art = NW_ZAHL, .z = 93};
    for (int m = 0; m < 30; m++) nvl_eintragen(&k->verlauf, jetzt + m * 60000LL, w, 1);
    const int64_t dann = jetzt + 30 * 60000LL, neu = dann - tag;
    k->ms = dann;
    n_kern_zeitsprung(k, dann, neu);
    n_kern_schritt(k, neu);
    PRUEFE(k->verlauf.m_akt == N_KEINE || k->verlauf.m_akt <= neu / 60000, "Verlauf steht in der Zukunft: Minute %lld statt %lld",
           (long long)k->verlauf.m_akt, (long long)(neu / 60000));
    for (int m = 1; m <= 3; m++) nvl_eintragen(&k->verlauf, neu + m * 60000LL, w, 1);
    PRUEFE(k->verlauf.m_akt == (neu + 3 * 60000LL) / 60000, "Verlauf zeichnet nach dem Sprung nicht auf");
    n_kern_frei(k);
}

// Falsches Jahr von Hand gestellt und wieder berichtigt: Verlauf und Shots davor und danach bleiben, auch nach Neustart
static void shot(n_kern_t *k, int64_t ms)
{
    static n_wert_t ein[RP_W_ANZAHL], aus[RP_W_ANZAHL];
    for (int i = 0; i <= 27; i++) {
        memset(ein, 0, sizeof ein);
        ein[RP_W_BEZUG_LAEUFT] = (n_wert_t){.art = NW_BOOL, .b = i < 27};
        ein[RP_W_BEZUG_DAUER_S] = (n_wert_t){.art = NW_ZAHL, .z = i < 27 ? i + 1 : 27};
        nl_schritt(k, ms + i * 1000, ein, "ok", aus);
    }
    k->ms = ms + 28000;
}

static void minuten(n_kern_t *k, int64_t ab, int n, double wert)
{
    static n_wert_t w[RP_W_ANZAHL];
    for (int i = 0; i < RP_W_ANZAHL; i++) w[i] = (n_wert_t){.art = NW_ZAHL, .z = wert};
    for (int m = 0; m <= n; m++) nvl_eintragen(&k->verlauf, ab + m * 60000LL, w, 1);   // n abgeschlossene Minuten
    k->ms = ab + n * 60000LL;
}

static int belegt(const n_kern_t *k, int64_t ab, int n, double wert)
{
    int da = 0;
    for (int m = 0; m < n; m++)
        if (k->verlauf.r[0].m && k->verlauf.r[0].m[(ab / 60000 + m) % NVL_MIN] == (float)wert) da++;
    return da;
}

static void uhr_falsches_jahr(void)
{
    memset(flash, 0xFF, sizeof flash);
    const int64_t jetzt = lokal(24, 12, 0), jahr = 365 * 86400000LL;
    n_kern_t *k = starten(jetzt);
    n_kern_schritt(k, jetzt);
    shot(k, jetzt + 60000);
    minuten(k, jetzt + 120000, 30, 93);
    n_kern_daten_sichern(k);
    const int64_t falsch = jetzt + jahr;
    n_kern_zeitsprung(k, k->ms, falsch);
    n_kern_schritt(k, falsch);
    shot(k, falsch + 60000);
    minuten(k, falsch + 120000, 5, 88);
    n_kern_daten_sichern(k);
    const int64_t richtig = jetzt + 3600000;
    n_kern_zeitsprung(k, k->ms, richtig);
    n_kern_schritt(k, richtig);
    PRUEFE(belegt(k, jetzt + 120000, 30, 93) == 30, "zurück: Verlauf davor %d von 30 Minuten", belegt(k, jetzt + 120000, 30, 93));
    shot(k, richtig + 60000);
    minuten(k, richtig + 120000, 10, 95);
    n_kern_daten_sichern(k);
    n_kern_frei(k);
    k = starten(richtig + 960000);
    n_kern_schritt(k, richtig + 960000);
    PRUEFE(belegt(k, jetzt + 120000, 30, 93) == 30, "nach Neustart: Verlauf davor %d von 30 Minuten", belegt(k, jetzt + 120000, 30, 93));
    PRUEFE(belegt(k, richtig + 120000, 10, 95) == 10, "nach Neustart: Verlauf danach %d von 10 Minuten", belegt(k, richtig + 120000, 10, 95));
    PRUEFE(k->l.b_n == 3 && k->l.gesamt == 3, "nach Neustart: %d Bezüge, gesamt %d statt 3", k->l.b_n, (int)k->l.gesamt);
    const nl_tag_t *h = am(k, "2026-12-24");
    PRUEFE(h && h->bezuege == 2, "nach Neustart: heute %d Bezüge statt 2", h ? h->bezuege : -1);
    n_kern_frei(k);
}

// Einstellungen nicht gespeichert: höchstens einmal je Minute wiederholen, bis es klappt, dann Ruhe
static bool g_einst_kaputt;
static void einst_wackelt(void *c, const char *json)
{
    (void)c, (void)json;
    g_einst_n++;
    npl_speicher_melden(g_matter_kern, g_einst_kaputt);   // wie main/geraet.c
}

static int versuche(n_kern_t *k, int64_t *t, int sekunden)
{
    g_einst_n = 0;
    for (int i = 0; i < sekunden * 5; i++) n_kern_schritt(k, *t += 200);
    return g_einst_n;
}

static void einstellungen_wiederholen(void)
{
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = g_matter_kern = starten(START_MS);
    k->pf.einstellungen_speichern = einst_wackelt;
    int64_t t = START_MS;
    g_einst_kaputt = false;
    (void)versuche(k, &t, 30);
    g_einst_kaputt = true;
    nk_einstellungen_speichern(k);
    PRUEFE(versuche(k, &t, 59) == 0, "vor Ablauf der Minute wiederholt: %d", g_einst_n);
    PRUEFE(versuche(k, &t, 2) == 1, "nach einer Minute nicht wiederholt: %d", g_einst_n);
    const int n = versuche(k, &t, 600);
    PRUEFE(n >= 9 && n <= 10, "in 10 min %d Versuche", n);
    n_kern_zeitsprung(k, t, t + 86400000LL);             // Uhr gestellt: der Abstand bleibt
    t += 86400000LL;
    PRUEFE(versuche(k, &t, 61) <= 2 && g_einst_n >= 1, "nach dem Zeitsprung vor: %d", g_einst_n);
    n_kern_zeitsprung(k, t, t - 3600000LL);
    t -= 3600000LL;
    PRUEFE(versuche(k, &t, 61) <= 2 && g_einst_n >= 1, "nach dem Zeitsprung zurück: %d", g_einst_n);
    g_einst_kaputt = false;
    PRUEFE(versuche(k, &t, 61) == 1, "letzter Versuch: %d", g_einst_n);
    PRUEFE(versuche(k, &t, 600) == 0, "nach dem Erfolg weiter geschrieben: %d", g_einst_n);
    n_kern_frei(k);
    // Auch eilige Diagnosezähler ändern den Abstand nicht
    k = g_matter_kern = starten(START_MS);
    k->pf.einstellungen_speichern = einst_wackelt;
    t = START_MS;
    g_einst_kaputt = false;
    (void)versuche(k, &t, 30);
    g_einst_kaputt = true;
    nk_einstellungen_speichern(k);
    ndg_wartung_erledigt(k, "filter");
    const int mit_diag = versuche(k, &t, 600);
    PRUEFE(mit_diag <= 10, "mit Diagnose in 10 min %d Versuche", mit_diag);
    n_kern_frei(k);
}

static char *datei(const char *pfad, size_t *len)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *p = malloc((size_t)n + 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) {
        p[n] = 0;
        *len = (size_t)n;
    }
    return p;
}

// Regeln mit Nachkommastellen (Vertrag „nachkomma“): 18,3 g geht, bleibt über den Neustart, mehr Stellen werden abgelehnt
static char g_einst[8192];
static void einst_behalten(void *c, const char *json)
{
    (void)c;
    n_kopieren(g_einst, sizeof g_einst, json);
}

static int regel_put(n_kern_t *k, const char *koerper, char *aus, size_t max)
{
    n_json_t j;
    nj_init(&j, 512);
    int st = n_kern_api(k, "PUT", "/api/v1/regeln", NULL, koerper, strlen(koerper), "web", &j);
    n_kopieren(aus, max, j.p ? j.p : "");
    nj_frei(&j);
    return st;
}

static void komma(void)
{
    memset(flash, 0xFF, sizeof flash);
    n_kern_t *k = starten(START_MS);
    k->pf.einstellungen_speichern = einst_behalten;
    static char aus[16384];
    int st = regel_put(k, "{\"shot.dosis_doppelt_g\":18.3,\"shot.ausbeute_g\":36.5,\"energie.preis_ct_kwh\":29.95}",
                       aus, sizeof aus);
    PRUEFE(st == 200, "Kommawerte: %d %s", st, aus);
    PRUEFE(strstr(aus, "\"shot.dosis_doppelt_g\":18.3,") != NULL, "Ausgabe ohne 18.3: %s", aus);
    static const char *const ZUVIEL[] = {"{\"shot.dosis_doppelt_g\":18.34}", "{\"energie.preis_ct_kwh\":29.955}"};
    for (int i = 0; i < 2; i++) {
        st = regel_put(k, ZUVIEL[i], aus, sizeof aus);
        PRUEFE(st == 400 && strstr(aus, "Nachkommastelle"), "%s: %d %s", ZUVIEL[i], st, aus);
    }
    st = regel_put(k, "{\"shot.dosis_doppelt_g\":11.9}", aus, sizeof aus);
    PRUEFE(st == 400, "unter dem Bereich: %d", st);
    st = regel_put(k, "{\"bereitschaft.n_min\":10.5}", aus, sizeof aus);
    PRUEFE(st == 400 && strstr(aus, "ganze Zahl"), "ganzzahlige Regel: %d %s", st, aus);
    // Gramm: je Tag mit der genauen Dosis gerechnet, erst das Ergebnis gerundet (3 × 18,3 = 54,9 → 55)
    n_kern_schritt(k, START_MS);
    k->l.tage[0].bezuege = 3;
    n_json_t j;
    nj_init(&j, 512);
    const bool ok[9] = {true, true, true, true, true, true, true, true, true};
    nl_tageswerte_json(&k->l, k->l.tage[0].datum, nk_regel_zahl(k, "shot.dosis_doppelt_g", NAN), &j, ok);
    PRUEFE(strstr(j.p, "\"kaffee_g\":55,") != NULL, "Gramm: %s", j.p);
    nj_frei(&j);
    n_kern_frei(k);
    k = starten(START_MS);
    n_kern_einstellungen_laden(k, g_einst);
    PRUEFE(nk_regel_zahl(k, "shot.dosis_doppelt_g", 0) == 18.3 && nk_regel_zahl(k, "energie.preis_ct_kwh", 0) == 29.95,
           "nach Neustart: %g g, %g ct", nk_regel_zahl(k, "shot.dosis_doppelt_g", 0),
           nk_regel_zahl(k, "energie.preis_ct_kwh", 0));
    n_kern_frei(k);
    // Einstellungen bis 0.3.7: bei_ziel_beenden wird zu „nach Gewicht“, ab Werk und ausgeschaltet bleibt es aus
    static const struct {
        const char *regeln, *art;
    } ALT[] = {{"{}", "aus"},
               {"{\"shot.bei_ziel_beenden\":0,\"shot.vorlauf_g\":2}", "aus"},
               {"{\"shot.bei_ziel_beenden\":1,\"shot.vorlauf_g\":2,\"shot.ausbeute_g\":36}", "gewicht"},
               {"{\"shot.bei_ziel_beenden\":1,\"shot.ende_art\":\"zeit\"}", "zeit"}};
    for (int i = 0; i < 4; i++) {
        k = starten(START_MS);
        char t[200];
        snprintf(t, sizeof t, "{\"schema\":2,\"regeln\":%s}", ALT[i].regeln);
        n_kern_einstellungen_laden(k, t);
        PRUEFE(!strcmp(nk_regel_text(k, "shot.ende_art", "?"), ALT[i].art), "%s: %s", ALT[i].regeln, nk_regel_text(k, "shot.ende_art", "?"));
        PRUEFE(i != 2 || nk_regel_zahl(k, "shot.ausbeute_g", 0) == 36, "Ziel verloren");
        n_kern_frei(k);
    }
}

int main(int argc, char **argv)
{
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);   // wie auf dem ESP (main.cpp): Tagesgrenzen in Ortszeit
    tzset();
    if (argc < 2 || !(vertrag = datei(argv[1], &vertrag_len))) {
        printf("Aufruf: speicher_test <protokoll.json>\n");
        return 2;
    }
    umlauf();
    stromausfall();
    muell();
    versionen();
    ohne_uhr();
    regel_grenzen();
    strom();
    alte_tage();
    nachrechnen();
    uhr_springt();
    uhr_zurueck_verlauf();
    uhr_falsches_jahr();
    alter_verlauf();
    komma();
    wartung_ohne_uhr();
    wartung_haerte();
    sperre_ruhig();
    sichern_vor_neustart();
    einstellungen_wiederholen();
    free(vertrag);
    printf("speicher_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
