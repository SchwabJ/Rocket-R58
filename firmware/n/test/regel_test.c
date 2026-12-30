// Host-Test der Regel-Verbindung (n_regel.c) gegen einen simulierten STM32.
// Prüft: HALLO beim Start und nach Verbindungsverlust, HERZ, Wiederholung 3 × nach 100 ms mit gleicher Folgenummer,
// Zuordnung von ANTWORT und EINST, doppelte und fremde Antworten, Einlesen aller Einstellungen, Ablehnungen, und auf der
// Originalplatine das Nachlesen dessen, was sich am Display des Mainboards ändern lässt, Durchreichen, Diagnose, Schalter
// „Kalender“, Lader und Taktübernahme.
#include <stdio.h>
#include <string.h>

#include "n_regel.h"

static int fehler, pruefungen;
#define PRUEFE(x)                                                                     \
    do {                                                                              \
        pruefungen++;                                                                 \
        if (!(x)) {                                                                   \
            fehler++;                                                                 \
            printf("FEHLER %s:%d: %s\n", __FILE__, __LINE__, #x);                     \
        }                                                                             \
    } while (0)

// ---- Mitschnitt dessen, was N sendet
typedef struct {
    uint8_t typ, folge;
    uint8_t nutz[RR_NUTZ_MAX];
    size_t n;
    int64_t ms;
} gesendet_t;
static gesendet_t g_aus[4096];
static int g_n;
static int64_t g_jetzt;
static rr_empfang_t g_emp;

static void senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    for (size_t i = 0; i < n; i++) {
        if (rr_empfang_byte(&g_emp, d[i]) && g_n < 4096) {
            gesendet_t *g = &g_aus[g_n++];
            g->typ = g_emp.typ;
            g->folge = g_emp.folge;
            g->n = g_emp.nutz_n;
            memcpy(g->nutz, g_emp.nutz, g_emp.nutz_n);
            g->ms = g_jetzt;
        }
    }
}

static int anzahl(uint8_t typ)
{
    int c = 0;
    for (int i = 0; i < g_n; i++)
        if (g_aus[i].typ == typ) c++;
    return c;
}

static const gesendet_t *letzte(uint8_t typ)
{
    for (int i = g_n - 1; i >= 0; i--)
        if (g_aus[i].typ == typ) return &g_aus[i];
    return NULL;
}

// ---- Rahmen vom "STM32"
static void vom_stm(n_regel_t *r, uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    size_t l = rr_rahmen_bauen(typ, folge, nutz, n, b);
    n_regel_rein(r, b, l, g_jetzt);
}

static int32_t g_wert[RR_E_ANZAHL];   // Einstellungen im „STM32“

static uint8_t g_zustand = RR_Z_STANDBY, g_eingaenge;
static void stm_status(n_regel_t *r, uint8_t flags)
{
    rr_status_t s;
    memset(&s, 0, sizeof s);
    s.laufzeit_ms = (uint32_t)g_jetzt;
    s.zustand = g_zustand;
    s.eingaenge = g_eingaenge;
    s.flags = flags;
    s.t_kaffee = 2100;
    s.t_dampf = 2200;
    s.t_ntc3 = RR_T_UNGUELTIG;
    s.t_platine = 2500;
    s.soll_kaffee = (int16_t)g_wert[RR_E_SOLL_KAFFEE];
    s.soll_dampf = g_wert[RR_E_DAMPF_AN] ? (int16_t)g_wert[RR_E_SOLL_DAMPF] : 0;
    uint8_t n[RR_NUTZ_MAX];
    vom_stm(r, RR_STATUS, 0, n, rr_pack_status(&s, n));
}

static uint16_t g_fw_stm = 0x0102;
static void stm_hallo_antwort(n_regel_t *r)
{
    rr_hallo_antwort_t h = {.fw_version = g_fw_stm, .bild_crc = 0xDEADBEEF, .reset_ursache = 1, .einst_version = 1, .protokoll = RR_VERSION};
    uint8_t n[32];
    vom_stm(r, RR_HALLO_ANTWORT, 0, n, rr_pack_hallo_antwort(&h, n));
}

static void stm_einst(n_regel_t *r, uint16_t k, int32_t wert, uint8_t erg)
{
    const rr_einst_info_t *i = rr_einst_info(k);
    rr_einst_wert_t w = {.schluessel = k, .wert = wert, .min = i->min, .max = i->max, .ergebnis = erg};
    uint8_t n[32];
    vom_stm(r, RR_EINST, 0, n, rr_pack_einst_wert(&w, n));
}

static void stm_antwort(n_regel_t *r, uint8_t typ, uint8_t folge, uint8_t erg)
{
    rr_antwort_t a = {.auf_typ = typ, .auf_folge = folge, .ergebnis = erg};
    uint8_t n[8];
    vom_stm(r, RR_ANTWORT, 0, n, rr_pack_antwort(&a, n));
}

// Ein Schritt von 10 ms; der "STM32" schickt alle 100 ms STATUS (wenn lebt) und beantwortet EINST_LESEN sofort
static bool g_lebt = true, g_antwortet_lesen = true;
static int g_gelesen_vom_stm;
static int g_verarbeitet;   // wie viele gesendete Rahmen der STM32 schon gesehen hat
static uint16_t g_lesefolge[1024];   // gelesene Schlüssel der Reihe nach
static int g_lese_n;
static int g_stumm_schreiben;   // so viele EINST_SCHREIBEN führt er aus, ohne zu antworten

static void tick(n_regel_t *r, int ms)
{
    for (int t = 0; t < ms; t += 10) {
        g_jetzt += 10;
        if (g_lebt && g_jetzt % 100 == 0) stm_status(r, RR_FL_VERBINDUNG);
        n_regel_schritt(r, g_jetzt);
        while (g_verarbeitet < g_n) {
            const gesendet_t *g = &g_aus[g_verarbeitet++];
            if (!g_lebt) continue;
            if (g->typ == RR_HALLO) {
                stm_antwort(r, RR_HALLO, g->folge, RR_OK);
                stm_hallo_antwort(r);
            } else if (g->typ == RR_EINST_LESEN && g_antwortet_lesen) {
                uint16_t k;
                rr_unpack_einst_lesen(g->nutz, g->n, &k);
                if (g_lese_n < 1024) g_lesefolge[g_lese_n++] = k;
                stm_einst(r, k, g_wert[k], RR_OK);
                g_gelesen_vom_stm++;
            } else if (g->typ == RR_EINST_SCHREIBEN && g_stumm_schreiben > 0) {
                uint16_t k;
                int32_t w;
                if (rr_unpack_einst_schreiben(g->nutz, g->n, &k, &w)) g_wert[k] = w;
                g_stumm_schreiben--;
            }
        }
    }
}

static void neu(n_regel_t *r)
{
    memset(g_aus, 0, sizeof g_aus);
    g_n = g_verarbeitet = 0;
    g_jetzt = 1000;
    g_lebt = true;
    g_antwortet_lesen = true;
    g_gelesen_vom_stm = g_lese_n = g_stumm_schreiben = 0;
    for (int k = 0; k < RR_E_ANZAHL; k++) g_wert[k] = rr_einst_info((uint16_t)k)->werk;
    rr_empfang_init(&g_emp);
    n_regel_init(r, senden, NULL, 0x0100, 200);
}

static n_regel_t R;

static void test_start_und_lesen(void)
{
    n_regel_t *r = &R;
    neu(r);
    n_regel_schritt(r, g_jetzt);
    PRUEFE(anzahl(RR_HALLO) == 1);
    PRUEFE(!n_regel_verbunden(r));
    uint16_t v;
    PRUEFE(rr_unpack_hallo(letzte(RR_HALLO)->nutz, letzte(RR_HALLO)->n, &v) && v == 0x0100);
    tick(r, 3000);
    PRUEFE(r->stufe == NRG_BEREIT);
    PRUEFE(n_regel_bereit(r));
    PRUEFE(r->hallo_da && r->hallo.fw_version == 0x0102 && r->hallo.bild_crc == 0xDEADBEEF);
    PRUEFE(g_gelesen_vom_stm >= RR_E_ANZAHL && g_gelesen_vom_stm <= RR_E_ANZAHL + 3);   // danach liest N reihum eine je Sekunde nach
    {
        // Nachlesen: im Betrieb kommt etwa eine Einstellung je Sekunde, der Cache bleibt vollständig
        int g0 = g_gelesen_vom_stm;
        tick(r, 5000);
        PRUEFE(g_gelesen_vom_stm - g0 >= 4 && g_gelesen_vom_stm - g0 <= 6);
        PRUEFE(r->stufe == NRG_BEREIT && n_regel_bereit(r));
    }
    for (int k = 0; k < RR_E_ANZAHL; k++) {
        const nrg_einst_t *e = n_regel_einst(r, (uint16_t)k);
        PRUEFE(e && e->wert == rr_einst_info((uint16_t)k)->werk && e->max == rr_einst_info((uint16_t)k)->max);
    }
    PRUEFE(n_regel_einst(r, RR_E_ANZAHL) == NULL);
    PRUEFE(n_regel_verbunden(r));
    PRUEFE(r->status_da && r->status.t_kaffee == 2100);
    PRUEFE(n_regel_status_alter(r) >= 0 && n_regel_status_alter(r) <= 100);
    PRUEFE(anzahl(RR_HALLO) == 1);   // kein zweites HALLO, solange alles läuft
}

static void test_herz(void)
{
    n_regel_t *r = &R;
    // Abstand aller gesendeten Rahmen in der ruhigen Phase höchstens 200 ms
    int64_t vorher = g_jetzt;
    int n0 = g_n;
    tick(r, 2000);
    PRUEFE(g_n - n0 >= 9);
    int64_t letzt = vorher;
    int64_t max = 0;
    for (int i = n0; i < g_n; i++) {
        if (g_aus[i].ms - letzt > max) max = g_aus[i].ms - letzt;
        letzt = g_aus[i].ms;
    }
    PRUEFE(max <= RR_HERZ_MS);
    PRUEFE(letzte(RR_HERZ) != NULL);
}

static void test_befehl_antwort(void)
{
    n_regel_t *r = &R;
    uint32_t j = n_regel_befehl(r, RR_B_EIN, 0, 7);
    PRUEFE(j > 0);
    PRUEFE(n_regel_job(r, j)->stand == NRG_J_WARTET);
    int n0 = anzahl(RR_BEFEHL);
    tick(r, 10);
    PRUEFE(anzahl(RR_BEFEHL) == n0 + 1);
    const gesendet_t *g = letzte(RR_BEFEHL);
    uint8_t b;
    int32_t a;
    PRUEFE(rr_unpack_befehl(g->nutz, g->n, &b, &a) && b == RR_B_EIN);
    PRUEFE(n_regel_job(r, j)->stand == NRG_J_GESENDET);
    uint8_t folge = g->folge;
    // falsche Folgenummer: wird nicht zugeordnet
    stm_antwort(r, RR_BEFEHL, (uint8_t)(folge + 5), RR_OK);
    PRUEFE(n_regel_job(r, j)->stand == NRG_J_GESENDET);
    PRUEFE(r->doppelte == 1);
    stm_antwort(r, RR_BEFEHL, folge, RR_FALSCHER_ZUSTAND);
    PRUEFE(n_regel_job(r, j)->stand == NRG_J_FERTIG && n_regel_job(r, j)->ergebnis == RR_FALSCHER_ZUSTAND);
    // doppelte Antwort (zweite für denselben Auftrag) wird nur gezählt
    stm_antwort(r, RR_BEFEHL, folge, RR_OK);
    PRUEFE(n_regel_job(r, j)->ergebnis == RR_FALSCHER_ZUSTAND);
    PRUEFE(r->doppelte == 2);
    PRUEFE(n_regel_job(r, j)->absicht == 7);
    tick(r, 100);
    PRUEFE(anzahl(RR_BEFEHL) == n0 + 1);   // nicht erneut gesendet
}

static void test_wiederholung(void)
{
    n_regel_t *r = &R;
    uint32_t j = n_regel_befehl(r, RR_B_TARA, 0, 0);
    int n0 = anzahl(RR_BEFEHL);
    int64_t t0 = g_jetzt;
    // der STM32 antwortet auf BEFEHL nicht: alles ignorieren (STATUS läuft weiter)
    tick(r, 700);
    PRUEFE(anzahl(RR_BEFEHL) == n0 + 1 + RR_WIEDERHOLUNGEN);
    uint8_t f = 0;
    int c = 0;
    for (int i = 0; i < g_n; i++)
        if (g_aus[i].typ == RR_BEFEHL && g_aus[i].ms > t0) {
            if (c == 0) f = g_aus[i].folge;
            PRUEFE(g_aus[i].folge == f);   // gleiche Folgenummer bei jeder Wiederholung
            if (c > 0) PRUEFE(g_aus[i].ms - g_aus[i - 0].ms >= 0);
            c++;
        }
    PRUEFE(c == 1 + RR_WIEDERHOLUNGEN);
    PRUEFE(n_regel_job(r, j)->stand == NRG_J_FERTIG && n_regel_job(r, j)->ergebnis == NRG_E_ZEIT);
    PRUEFE(r->zeitueberschreitungen == 1);
    // Abstand der Wiederholungen mindestens 100 ms
    int64_t vorher = -1;
    for (int i = 0; i < g_n; i++)
        if (g_aus[i].typ == RR_BEFEHL && g_aus[i].ms > t0) {
            if (vorher >= 0) PRUEFE(g_aus[i].ms - vorher >= RR_WIEDERHOLEN_MS);
            vorher = g_aus[i].ms;
        }
    // Antwort kommt nach der zweiten Sendung: Auftrag erledigt, keine weiteren Sendungen
    uint32_t j2 = n_regel_befehl(r, RR_B_QUITTIEREN, 0, 0);
    n0 = anzahl(RR_BEFEHL);
    tick(r, 120);
    PRUEFE(anzahl(RR_BEFEHL) == n0 + 2);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    PRUEFE(n_regel_job(r, j2)->ergebnis == RR_OK);
    tick(r, 500);
    PRUEFE(anzahl(RR_BEFEHL) == n0 + 2);
}

static void test_reihenfolge_folge(void)
{
    n_regel_t *r = &R;
    // zwei Aufträge: erst nach der Antwort auf den ersten geht der zweite hinaus, Folgenummern verschieden
    uint32_t a = n_regel_befehl(r, RR_B_SPUELEN, 0, 0), b = n_regel_befehl(r, RR_B_ABBRUCH, 0, 0);
    int n0 = anzahl(RR_BEFEHL);
    tick(r, 50);
    PRUEFE(anzahl(RR_BEFEHL) == n0 + 1);
    uint8_t f1 = letzte(RR_BEFEHL)->folge;
    stm_antwort(r, RR_BEFEHL, f1, RR_OK);
    tick(r, 20);
    PRUEFE(anzahl(RR_BEFEHL) == n0 + 2);
    uint8_t f2 = letzte(RR_BEFEHL)->folge;
    PRUEFE(f1 != f2);
    stm_antwort(r, RR_BEFEHL, f2, RR_OK);
    PRUEFE(n_regel_job(r, a)->ergebnis == RR_OK && n_regel_job(r, b)->ergebnis == RR_OK);
    // Warteschlange voll: höchstens NRG_JOBS offene
    uint32_t id[NRG_JOBS + 2];
    int ok = 0;
    for (int i = 0; i < NRG_JOBS + 2; i++) {
        id[i] = n_regel_befehl(r, RR_B_TARA, 0, 0);
        if (id[i]) ok++;
    }
    PRUEFE(ok == NRG_JOBS);   // die zwei fertigen (a, b) wurden verdrängt, danach ist voll
    // aufräumen: alle ohne Antwort auslaufen lassen
    tick(r, 8 * 500);
    PRUEFE(n_regel_job(r, id[0]) == NULL || n_regel_job(r, id[0])->stand == NRG_J_FERTIG);
}

static void test_einstellung_schreiben(void)
{
    n_regel_t *r = &R;
    const rr_einst_info_t *i = rr_einst_info(RR_E_SOLL_KAFFEE);
    uint32_t j = n_regel_einst_schreiben(r, RR_E_SOLL_KAFFEE, 9500, 3);
    PRUEFE(j > 0);
    PRUEFE(n_regel_einst_schreiben(r, RR_E_ANZAHL + 5, 1, 0) == 0);   // unbekannter Schlüssel
    tick(r, 10);
    const gesendet_t *g = letzte(RR_EINST_SCHREIBEN);
    uint16_t k;
    int32_t w;
    PRUEFE(g && rr_unpack_einst_schreiben(g->nutz, g->n, &k, &w) && k == RR_E_SOLL_KAFFEE && w == 9500);
    // Antwort für einen anderen Schlüssel: fremd
    uint32_t fremd0 = r->fremde;
    stm_einst(r, RR_E_SOLL_DAMPF, 1, RR_OK);
    PRUEFE(r->fremde == fremd0 + 1);
    PRUEFE(n_regel_job(r, j)->stand == NRG_J_GESENDET);
    stm_einst(r, RR_E_SOLL_KAFFEE, 9500, RR_OK);
    PRUEFE(n_regel_job(r, j)->ergebnis == RR_OK && n_regel_job(r, j)->wert == 9500);
    PRUEFE(n_regel_einst(r, RR_E_SOLL_KAFFEE)->wert == 9500);
    // Ablehnung: Cache bleibt
    uint32_t j2 = n_regel_einst_schreiben(r, RR_E_SOLL_KAFFEE, 20000, 0);
    tick(r, 10);
    stm_einst(r, RR_E_SOLL_KAFFEE, 9500, RR_GRENZE);
    PRUEFE(n_regel_job(r, j2)->ergebnis == RR_GRENZE);
    PRUEFE(n_regel_einst(r, RR_E_SOLL_KAFFEE)->wert == 9500);
    PRUEFE(n_regel_einst(r, RR_E_SOLL_KAFFEE)->min == i->min);
}

static void test_verlust(void)
{
    n_regel_t *r = &R;
    int h0 = anzahl(RR_HALLO);
    uint32_t v0 = r->verluste;
    g_lebt = false;
    tick(r, 1200);
    PRUEFE(!n_regel_verbunden(r));
    PRUEFE(r->verluste == v0 + 1);
    PRUEFE(r->stufe == NRG_HALLO);
    PRUEFE(anzahl(RR_HALLO) >= h0 + 1);
    int h1 = anzahl(RR_HALLO);
    // HALLO alle 500 ms, nicht öfter
    tick(r, 2000);
    int h2 = anzahl(RR_HALLO);
    PRUEFE(h2 - h1 >= 3 && h2 - h1 <= 5);
    PRUEFE(r->verluste == v0 + 1);   // nur einmal gezählt
    // Befehl ohne Verbindung scheitert sofort
    uint32_t j = n_regel_befehl(r, RR_B_EIN, 0, 0);
    tick(r, 10);
    PRUEFE(n_regel_job(r, j)->stand == NRG_J_FERTIG && n_regel_job(r, j)->ergebnis == NRG_E_ZEIT);
    // Verbindung kommt wieder: HALLO_ANTWORT, Einstellungen werden erneut gelesen
    int gel0 = g_gelesen_vom_stm;
    g_lebt = true;
    tick(r, 3500);
    PRUEFE(n_regel_verbunden(r));
    PRUEFE(r->stufe == NRG_BEREIT);
    PRUEFE(g_gelesen_vom_stm - gel0 >= RR_E_ANZAHL && g_gelesen_vom_stm - gel0 <= RR_E_ANZAHL + 4);
}

static void test_stm_neustart(void)
{
    n_regel_t *r = &R;
    // STM32 meldet ohne Flag VERBINDUNG (er sieht uns nicht): N stellt sich neu vor
    int h0 = anzahl(RR_HALLO);
    g_jetzt += 2000;   // über 1,5 s seit dem letzten HALLO
    n_regel_schritt(r, g_jetzt);
    stm_status(r, 0);
    PRUEFE(r->stufe == NRG_HALLO);
    tick(r, 3000);
    PRUEFE(anzahl(RR_HALLO) == h0 + 1 && r->stufe == NRG_BEREIT);
}

static void test_muell_und_luecken(void)
{
    n_regel_t *r = &R;
    // kaputte Rahmen, Rauschen: nichts passiert, Zähler steigen
    uint32_t gut0 = r->emp.gut;
    uint8_t m[40];
    for (int i = 0; i < 40; i++) m[i] = (uint8_t)(i * 37 + 11);
    n_regel_rein(r, m, sizeof m, g_jetzt);
    uint8_t b[RR_LEITUNG_MAX];
    uint8_t n[8];
    size_t l = rr_rahmen_bauen(RR_ANTWORT, 0, n, rr_pack_antwort(&(rr_antwort_t){RR_BEFEHL, 1, RR_OK}, n), b);
    b[2] ^= 0x55;   // CRC-Fehler
    n_regel_rein(r, b, l, g_jetzt);
    PRUEFE(r->emp.gut == gut0);
    // gültiger Rahmen in einzelnen Bytes
    stm_status(r, RR_FL_VERBINDUNG);
    PRUEFE(r->emp.gut >= gut0 + 1);
    // ruhe: nichts wird gesendet oder ausgewertet
    int n0 = g_n;
    n_regel_ruhe(r, true);
    tick(r, 500);
    PRUEFE(g_n == n0);
    n_regel_ruhe(r, false);
    PRUEFE(r->stufe == NRG_HALLO && !r->hallo_da);
    tick(r, 3500);
    PRUEFE(r->stufe == NRG_BEREIT && n_regel_bereit(r));
}

static void test_lesen_ausfall(void)
{
    n_regel_t *r = &R;
    // der STM32 beantwortet EINST_LESEN nicht: jeder Schlüssel wird 1 + 3 mal gefragt, dann übersprungen
    neu(r);
    g_antwortet_lesen = false;
    tick(r, 100);
    int n0 = anzahl(RR_EINST_LESEN);
    tick(r, 700);
    PRUEFE(anzahl(RR_EINST_LESEN) - n0 >= 4);
    PRUEFE(r->stufe == NRG_LESEN);
    PRUEFE(r->lese_index >= 1);
    tick(r, (RR_E_ANZAHL * 450));
    PRUEFE(r->stufe == NRG_BEREIT);
    PRUEFE(!n_regel_bereit(r));   // nichts gelesen
}

static int gelesen_seit(int ab, uint16_t k)
{
    int c = 0;
    for (int i = ab; i < g_lese_n; i++) c += g_lesefolge[i] == k;
    return c;
}

// Originalplatine: Sollwerte, Dampfkessel und ECO lassen sich am Display des Mainboards ändern. N liest sie öfter nach, ohne
// dass insgesamt mehr auf der Leitung los ist, und merkt sich, was nicht von ihm kam.
static void test_mainboard_display(void)
{
    static const uint16_t BEDIENBAR[] = {RR_E_SOLL_KAFFEE, RR_E_SOLL_DAMPF, RR_E_DAMPF_AN, RR_E_ECO_AN};
    n_regel_t *r = &R;
    neu(r);
    r->geraet_vorgabe = RR_G_ORIGINALPLATINE;
    tick(r, 3000);
    PRUEFE(r->stufe == NRG_BEREIT && r->fremd == 0);
    int ab = g_lese_n;
    tick(r, 8000);
    for (int i = 0; i < 4; i++) PRUEFE(gelesen_seit(ab, BEDIENBAR[i]) >= 1);
    PRUEFE(g_lese_n - ab >= 7 && g_lese_n - ab <= 9);   // weiter ein Schlüssel je Sekunde
    tick(r, 2 * RR_E_ANZAHL * 1000);
    for (int k = 0; k < RR_E_ANZAHL; k++) PRUEFE(gelesen_seit(ab, (uint16_t)k) >= 1);   // die volle Runde läuft weiter
    PRUEFE(r->fremd == 0);

    // Sollwert am Display geändert: der STATUS verrät es, N liest sofort
    g_wert[RR_E_SOLL_KAFFEE] = 9500;
    tick(r, 300);
    PRUEFE(n_regel_einst(r, RR_E_SOLL_KAFFEE)->wert == 9500 && r->fremd == 1u << NRG_B_SOLL_KAFFEE);
    r->fremd = 0;
    g_wert[RR_E_DAMPF_AN] = 0;
    tick(r, 300);
    PRUEFE(n_regel_einst(r, RR_E_DAMPF_AN)->wert == 0 && r->fremd == 1u << NRG_B_DAMPF_AN);
    r->fremd = 0;
    // ECO steht in keinem STATUS: spätestens nach einer Runde über die vier
    g_wert[RR_E_ECO_AN] = !g_wert[RR_E_ECO_AN];
    tick(r, 8500);
    PRUEFE(n_regel_einst(r, RR_E_ECO_AN)->wert == g_wert[RR_E_ECO_AN] && r->fremd == 1u << NRG_B_ECO_AN);
    r->fremd = 0;

    // eigener Auftrag: nicht fremd, auch wenn alle Antworten verloren gehen und erst das Nachlesen den Wert zeigt
    uint32_t j = n_regel_einst_schreiben(r, RR_E_SOLL_KAFFEE, 9400, 0);
    g_stumm_schreiben = 4;
    tick(r, 600);
    PRUEFE(n_regel_job(r, j)->ergebnis == NRG_E_ZEIT && g_wert[RR_E_SOLL_KAFFEE] == 9400);
    tick(r, 300);
    PRUEFE(n_regel_einst(r, RR_E_SOLL_KAFFEE)->wert == 9400 && r->fremd == 0);
    // Gegenprobe: danach am Display ein anderer Wert
    g_wert[RR_E_SOLL_KAFFEE] = 9300;
    tick(r, 300);
    PRUEFE(r->fremd == 1u << NRG_B_SOLL_KAFFEE);
    r->fremd = 0;

    // während die Leitung weg war geändert: nach dem Neuverbinden bekannt und fremd
    g_lebt = false;
    tick(r, 4000);
    g_wert[RR_E_SOLL_DAMPF] = 12000;
    g_lebt = true;
    tick(r, 3000);
    PRUEFE(n_regel_einst(r, RR_E_SOLL_DAMPF)->wert == 12000 && r->fremd == 1u << NRG_B_SOLL_DAMPF);

    // Werkseinstellung: alle Einstellungen sofort neu, nicht erst mit der langsamen vollen Runde
    j = n_regel_befehl(r, RR_B_WERKSEINSTELLUNG, RR_WERK_MAGIE, 0);
    tick(r, 200);
    g_wert[RR_E_BEZUG_MAX_S]++;
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    PRUEFE(n_regel_job(r, j)->ergebnis == RR_OK);
    tick(r, 2500);
    PRUEFE(n_regel_einst(r, RR_E_BEZUG_MAX_S)->wert == g_wert[RR_E_BEZUG_MAX_S]);

    // Gegenprobe Ersatzplatine: reihum wie immer, nichts vorgezogen, nichts fremd
    neu(r);
    tick(r, 3000);
    PRUEFE(r->stufe == NRG_BEREIT);
    ab = g_lese_n;
    g_wert[RR_E_SOLL_KAFFEE] = 9500;
    tick(r, 20000);
    PRUEFE(g_lese_n - ab >= 19 && g_lese_n - ab <= 21);
    for (int i = ab + 1; i < g_lese_n; i++) PRUEFE(g_lesefolge[i] == (g_lesefolge[i - 1] + 1) % RR_E_ANZAHL);
    tick(r, RR_E_ANZAHL * 1000);
    PRUEFE(n_regel_einst(r, RR_E_SOLL_KAFFEE)->wert == 9500 && r->fremd == 0);
}

// ---- Originalplatine: Durchreichen, Diagnose, Schalter „Kalender“, Lader
static struct { uint8_t typ, nutz[RR_NUTZ_MAX]; size_t n; int64_t ms; } g_zus[64];
static int g_zus_n;
static int g_ctx[NRG_ZUSATZ + 1];

static void zusatz(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)
{
    if (ctx != &g_ctx[0] || g_zus_n >= 64) return;
    g_zus[g_zus_n].typ = typ;
    memcpy(g_zus[g_zus_n].nutz, nutz, n);
    g_zus[g_zus_n].n = n;
    g_zus[g_zus_n++].ms = ms;
}

static void original(n_regel_t *r)
{
    neu(r);
    g_zus_n = 0;
    r->geraet_vorgabe = RR_G_ORIGINALPLATINE;
    PRUEFE(n_regel_zusatz(r, zusatz, &g_ctx[0]));
    PRUEFE(n_regel_zusatz(r, zusatz, &g_ctx[0]));   // zweimal dieselbe: zählt einmal
    tick(r, 3000);
    PRUEFE(r->stufe == NRG_BEREIT);
}

static void vom_chip_anzeige(n_regel_t *r, uint8_t art, uint8_t seite, uint16_t taste)
{
    const rr_anzeige_t a = {.art = art, .seite = seite, .taste = taste};
    uint8_t n[16];
    vom_stm(r, RR_ANZEIGE, 0, n, rr_pack_anzeige(&a, n));
}

static void vom_chip_diag(n_regel_t *r, uint8_t eeprom)
{
    rr_diag_t d = {.srs = 0x82, .grund = 4, .eeprom = eeprom, .stapel_frei = 420, .lader = 1};
    uint8_t n[64];
    vom_stm(r, RR_DIAG, 0, n, rr_pack_diag(&d, n));
}

static void vom_lader(n_regel_t *r)
{
    rr_lader_antwort_t a = {.zustand = RR_LZ_LEER, .version = 1, .srs = 0x20, .anfang = 0x8000, .ende = 0xF800};
    uint8_t n[64];
    vom_stm(r, RR_LADER_ANTWORT, 0, n, rr_pack_lader_antwort(&a, n));
}

static void test_durchreichen(void)
{
    n_regel_t *r = &R;
    original(r);
    vom_chip_anzeige(r, RR_ANZ_TASTE, 9, 30);
    PRUEFE(g_zus_n == 1 && g_zus[0].typ == RR_ANZEIGE && g_zus[0].ms == g_jetzt);
    rr_anzeige_t a;
    PRUEFE(rr_unpack_anzeige(g_zus[0].nutz, g_zus[0].n, &a) && a.art == RR_ANZ_TASTE && a.seite == 9 && a.taste == 30);
    stm_antwort(r, RR_ANZ_SCHREIBEN, 7, RR_GRENZE);   // Ablehnung sieht nur der Empfänger
    PRUEFE(g_zus_n == 2 && g_zus[1].typ == RR_ANTWORT && r->doppelte == 0);
    const uint32_t fremd = r->fremde;
    vom_stm(r, RR_ANZEIGE, 0, (const uint8_t[]){1, 2}, 2);   // falsche Länge
    PRUEFE(g_zus_n == 2 && r->fremde == fremd + 1);

    // Hin: Schreiben ohne Auftrag, genau so auf der Leitung
    const uint16_t wort[3] = {1, 2, 0xABCD};
    uint8_t n[80];
    const size_t l = rr_pack_anz_schreiben(0x3000, wort, 3, n);
    int vorher = anzahl(RR_ANZ_SCHREIBEN);
    PRUEFE(n_regel_roh(r, RR_ANZ_SCHREIBEN, n, l));
    PRUEFE(anzahl(RR_ANZ_SCHREIBEN) == vorher + 1 && letzte(RR_ANZ_SCHREIBEN)->n == l && !memcmp(letzte(RR_ANZ_SCHREIBEN)->nutz, n, l));
    // Nicht mehr, als in den Sendepuffer passt; einen Takt später geht es weiter
    uint16_t voll[RR_ANZ_WORTE] = {0};
    const size_t lv = rr_pack_anz_schreiben(0x3000, voll, RR_ANZ_WORTE, n);
    int ging = 0;
    while (ging < 20 && n_regel_roh(r, RR_ANZ_SCHREIBEN, n, lv)) ging++;
    PRUEFE(ging >= 3 && ging <= 5);
    tick(r, 50);
    PRUEFE(n_regel_roh(r, RR_ANZ_SCHREIBEN, n, lv));
    PRUEFE(!n_regel_roh(r, RR_ANZ_SCHREIBEN, n, RR_NUTZ_MAX + 1));

    // BEFEHL darüber: Auftrag mit Wiederholung
    uint8_t b[8];
    vorher = anzahl(RR_BEFEHL);
    PRUEFE(n_regel_roh(r, RR_BEFEHL, b, rr_pack_befehl(RR_B_ANZEIGE_SEITE, 25, b)));
    PRUEFE(!n_regel_roh(r, RR_BEFEHL, b, 2));
    tick(r, 250);
    PRUEFE(anzahl(RR_BEFEHL) >= vorher + 2);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);

    // Bleibt nach dem Quellenwechsel angemeldet
    n_regel_neu_beginnen(r);
    tick(r, 3000);
    vom_chip_anzeige(r, RR_ANZ_DA, 2, 0);
    PRUEFE(g_zus_n == 3);

    // Keine Verbindung, keine Freigabe, andere Platine: nichts geht hinaus
    r->ohne_senden = true;
    PRUEFE(!n_regel_roh(r, RR_ANZ_SCHREIBEN, n, lv));
    r->ohne_senden = false;
    g_lebt = false;
    tick(r, 1500);
    vorher = anzahl(RR_ANZ_SCHREIBEN);
    PRUEFE(!n_regel_roh(r, RR_ANZ_SCHREIBEN, n, lv) && anzahl(RR_ANZ_SCHREIBEN) == vorher);
    neu(r);
    g_zus_n = 0;
    for (int i = 0; i <= NRG_ZUSATZ; i++) PRUEFE(n_regel_zusatz(r, zusatz, &g_ctx[i]) == (i < NRG_ZUSATZ));
    tick(r, 3000);
    PRUEFE(!n_regel_roh(r, RR_ANZ_SCHREIBEN, n, lv));
    vom_chip_anzeige(r, RR_ANZ_DA, 2, 0);
    vom_chip_diag(r, 0);
    vom_lader(r);
    PRUEFE(g_zus_n == 0 && n_regel_diag(r, NULL) == NULL && n_regel_lader(r, NULL) == NULL && n_regel_verbunden(r));
    PRUEFE(anzahl(RR_DIAG_LESEN) == 0);
}

static void test_diagnose(void)
{
    n_regel_t *r = &R;
    original(r);
    PRUEFE(n_regel_diag(r, NULL) == NULL && anzahl(RR_DIAG_LESEN) == 1);   // gleich nach dem Verbinden gefragt
    vom_chip_diag(r, 0);
    tick(r, 500);
    int64_t alter = -1;
    const rr_diag_t *d = n_regel_diag(r, &alter);
    PRUEFE(d && d->stapel_frei == 420 && d->srs == 0x82 && alter == 500);
    PRUEFE(g_zus_n == 1 && g_zus[0].typ == RR_DIAG);
    tick(r, 60000);
    PRUEFE(anzahl(RR_DIAG_LESEN) >= 6 && anzahl(RR_DIAG_LESEN) <= 8);
    // takt_korrektur verworfen (Bit 3): geht an die Taktmessung
    PRUEFE(!r->takt.korr_aus);
    vom_chip_diag(r, 8);
    PRUEFE(r->takt.korr_aus);
    vom_chip_diag(r, 7);
    PRUEFE(!r->takt.korr_aus);
    // Neue Meldung des Chips: die alte Diagnose gilt nicht mehr, sofort neu fragen
    const int vorher = anzahl(RR_DIAG_LESEN);
    stm_hallo_antwort(r);
    PRUEFE(n_regel_diag(r, NULL) == NULL);
    tick(r, 100);
    PRUEFE(anzahl(RR_DIAG_LESEN) == vorher + 1);
    // Software ohne Diagnose: einmal gefragt, dann Ruhe
    stm_antwort(r, RR_DIAG_LESEN, 1, RR_UNBEKANNT);
    tick(r, 60000);
    PRUEFE(anzahl(RR_DIAG_LESEN) == vorher + 1);
}

static int kalender_n(int ab, int32_t *arg)
{
    int c = 0;
    for (int i = ab; i < g_n; i++) {
        uint8_t b;
        int32_t a;
        if (g_aus[i].typ != RR_BEFEHL || !rr_unpack_befehl(g_aus[i].nutz, g_aus[i].n, &b, &a) || b != RR_B_ANZEIGE_KALENDER) continue;
        c++;
        if (arg) *arg = a;
    }
    return c;
}

static void test_kalender(void)
{
    n_regel_t *r = &R;
    original(r);
    PRUEFE(kalender_n(0, NULL) == 0);   // nicht gesetzt: nichts zu melden
    int ab = g_n;
    int32_t arg = -1;
    n_regel_kalender(r, true);
    tick(r, 50);
    PRUEFE(kalender_n(ab, &arg) == 1 && arg == 1);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    ab = g_n;
    n_regel_kalender(r, true);
    tick(r, 5000);
    PRUEFE(kalender_n(ab, NULL) == 0);
    // abgelehnt: nach zwei Sekunden noch einmal
    n_regel_kalender(r, false);
    tick(r, 50);
    PRUEFE(kalender_n(ab, &arg) == 1 && arg == 0);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_FALSCHER_ZUSTAND);
    tick(r, 10);
    ab = g_n;
    tick(r, 1500);
    PRUEFE(kalender_n(ab, NULL) == 0);
    tick(r, 700);
    PRUEFE(kalender_n(ab, NULL) >= 1);
    // während der Auftrag läuft geändert: der letzte Wunsch zählt
    n_regel_kalender(r, true);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    ab = g_n;
    tick(r, 100);
    PRUEFE(kalender_n(ab, &arg) == 1 && arg == 1);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    // Display neu da, Chip neu gestartet: jeweils noch einmal
    ab = g_n;
    vom_chip_anzeige(r, RR_ANZ_DA, 1, 0);
    tick(r, 50);
    PRUEFE(kalender_n(ab, &arg) == 1 && arg == 1);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    ab = g_n;
    stm_hallo_antwort(r);
    tick(r, 200);
    PRUEFE(kalender_n(ab, &arg) >= 1 && arg == 1);
    // unbekannt: Ruhe bis zur nächsten Meldung des Chips
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_UNBEKANNT);
    ab = g_n;
    tick(r, 10000);
    PRUEFE(kalender_n(ab, NULL) == 0);
}

// Helligkeit und Status-LED (RR_B_ANZEIGE_LICHT): nur ab fw_version 0x0109, bei Änderung und nach jedem Verbinden
static int licht_n(int ab, int32_t *arg)
{
    int c = 0;
    for (int i = ab; i < g_n; i++) {
        uint8_t b;
        int32_t a;
        if (g_aus[i].typ != RR_BEFEHL || !rr_unpack_befehl(g_aus[i].nutz, g_aus[i].n, &b, &a) || b != RR_B_ANZEIGE_LICHT) continue;
        c++;
        if (arg) *arg = a;
    }
    return c;
}

static void test_licht(void)
{
    n_regel_t *r = &R;
    g_fw_stm = 0x0108;
    original(r);
    n_regel_licht(r, 0x093F);
    tick(r, 5000);
    vom_chip_anzeige(r, RR_ANZ_DA, 1, 0);
    tick(r, 1000);
    PRUEFE(licht_n(0, NULL) == 0);   // ältere Software bekommt ihn nie
    g_fw_stm = 0x0109;
    original(r);
    PRUEFE(licht_n(0, NULL) == 0);   // noch nicht gesetzt
    int ab = g_n;
    int32_t arg = -1;
    n_regel_licht(r, 0x10093F);
    tick(r, 50);
    PRUEFE(licht_n(ab, &arg) == 1 && arg == 0x10093F);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    ab = g_n;
    n_regel_licht(r, 0x10093F);
    tick(r, 5000);
    PRUEFE(licht_n(ab, NULL) == 0);
    n_regel_licht(r, 0x10193F);
    tick(r, 50);
    PRUEFE(licht_n(ab, &arg) == 1 && arg == 0x10193F);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_FALSCHER_ZUSTAND);
    tick(r, 10);
    ab = g_n;
    tick(r, 1500);
    PRUEFE(licht_n(ab, NULL) == 0);
    tick(r, 700);
    PRUEFE(licht_n(ab, NULL) >= 1);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    tick(r, 100);
    ab = g_n;
    vom_chip_anzeige(r, RR_ANZ_DA, 1, 0);
    tick(r, 50);
    PRUEFE(licht_n(ab, &arg) == 1 && arg == 0x10193F);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    ab = g_n;
    stm_hallo_antwort(r);
    tick(r, 200);
    PRUEFE(licht_n(ab, &arg) >= 1 && arg == 0x10193F);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_UNBEKANNT);
    ab = g_n;
    tick(r, 10000);
    PRUEFE(licht_n(ab, NULL) == 0);
    // Ersatzplatine: nie
    neu(r);
    tick(r, 3000);
    n_regel_licht(r, 0x093F);
    tick(r, 1000);
    PRUEFE(licht_n(0, NULL) == 0);
    g_fw_stm = 0x0102;
}

// Abdunkeln (RR_B_ANZEIGE_SCHONER): wie das Licht, nur ab fw_version 0x0115
static int schoner_n(int ab, int32_t *arg)
{
    int c = 0;
    for (int i = ab; i < g_n; i++) {
        uint8_t b;
        int32_t a;
        if (g_aus[i].typ != RR_BEFEHL || !rr_unpack_befehl(g_aus[i].nutz, g_aus[i].n, &b, &a) || b != RR_B_ANZEIGE_SCHONER) continue;
        c++;
        if (arg) *arg = a;
    }
    return c;
}

static void test_schoner(void)
{
    n_regel_t *r = &R;
    const int32_t ZEHN = 600 | 25 << 16;
    g_fw_stm = 0x0114;
    original(r);
    n_regel_schoner(r, ZEHN);
    tick(r, 5000);
    vom_chip_anzeige(r, RR_ANZ_DA, 1, 0);
    tick(r, 1000);
    PRUEFE(schoner_n(0, NULL) == 0);   // ältere Software bekommt ihn nie
    g_fw_stm = 0x0115;
    original(r);
    PRUEFE(schoner_n(0, NULL) == 0);   // noch nicht gesetzt
    int ab = g_n;
    int32_t arg = -1;
    n_regel_schoner(r, ZEHN);
    tick(r, 50);
    PRUEFE(schoner_n(ab, &arg) == 1 && arg == ZEHN);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    ab = g_n;
    n_regel_schoner(r, ZEHN);
    tick(r, 5000);
    PRUEFE(schoner_n(ab, NULL) == 0);
    n_regel_schoner(r, RR_SCHONER_AUS);
    tick(r, 50);
    PRUEFE(schoner_n(ab, &arg) == 1 && arg == RR_SCHONER_AUS);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_FALSCHER_ZUSTAND);
    tick(r, 10);
    ab = g_n;
    tick(r, 1500);
    PRUEFE(schoner_n(ab, NULL) == 0);
    tick(r, 700);
    PRUEFE(schoner_n(ab, NULL) >= 1);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    tick(r, 100);
    ab = g_n;
    vom_chip_anzeige(r, RR_ANZ_DA, 1, 0);   // Display neu
    tick(r, 50);
    PRUEFE(schoner_n(ab, &arg) == 1 && arg == RR_SCHONER_AUS);
    stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
    ab = g_n;
    stm_hallo_antwort(r);                   // Platine neu
    tick(r, 200);
    PRUEFE(schoner_n(ab, &arg) >= 1 && arg == RR_SCHONER_AUS);
    // Ersatzplatine: nie
    neu(r);
    tick(r, 3000);
    n_regel_schoner(r, ZEHN);
    tick(r, 1000);
    PRUEFE(schoner_n(0, NULL) == 0);
    g_fw_stm = 0x0102;
}

static void test_lader(void)
{
    n_regel_t *r = &R;
    original(r);
    vom_chip_diag(r, 0);
    g_zus_n = 0;
    const uint32_t im_flug = n_regel_befehl(r, RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE, 0);
    const uint32_t wartet = n_regel_einst_schreiben(r, RR_E_SOLL_KAFFEE, 9400, 0);
    tick(r, 20);
    PRUEFE(n_regel_job(r, im_flug)->stand == NRG_J_GESENDET && n_regel_job(r, wartet)->stand == NRG_J_WARTET);
    g_lebt = false;
    vom_lader(r);
    PRUEFE(n_regel_lader(r, NULL) && !n_regel_verbunden(r) && n_regel_diag(r, NULL) == NULL && g_zus_n == 1);
    PRUEFE(n_regel_job(r, im_flug)->ergebnis == NRG_E_LADER && n_regel_job(r, wartet)->ergebnis == NRG_E_LADER);
    // Er meldet sich alle 500 ms, N schweigt, neue Aufträge scheitern gleich
    const int vorher = g_n;
    for (int i = 0; i < 20; i++) {
        tick(r, 500);
        vom_lader(r);
    }
    PRUEFE(g_n == vorher);
    const uint32_t j = n_regel_befehl(r, RR_B_EIN, 0, 0);
    PRUEFE(n_regel_job(r, j)->stand == NRG_J_FERTIG && n_regel_job(r, j)->ergebnis == NRG_E_LADER);
    PRUEFE(!n_regel_roh(r, RR_ANZ_SCHREIBEN, (const uint8_t[]){0, 0x30, 1, 0}, 4));
    int64_t alter = -1;
    tick(r, 300);
    PRUEFE(n_regel_lader(r, &alter) && n_regel_lader(r, NULL)->version == 1 && alter == 300);
    // Programm läuft wieder: neu vorstellen, alles neu lesen
    g_lebt = true;
    const int hallos = anzahl(RR_HALLO);
    tick(r, 3000);
    PRUEFE(n_regel_lader(r, NULL) == NULL && n_regel_verbunden(r) && r->stufe == NRG_BEREIT && anzahl(RR_HALLO) == hallos + 1);
    // Lader verstummt: Das ist dann „nichts zu hören“, nicht „im Lader“
    vom_lader(r);
    g_lebt = false;
    tick(r, 1400);
    PRUEFE(n_regel_lader(r, NULL) != NULL);
    tick(r, 300);
    PRUEFE(n_regel_lader(r, NULL) == NULL && !n_regel_verbunden(r));
}

static void test_takt_uebernehmen(void)
{
    n_regel_t *r = &R;
    original(r);
    PRUEFE(n_regel_takt_uebernehmen(r, 0) == 0);   // noch nichts gemessen
    PRUEFE(r->takt.korr_da && r->takt.korr == 0);  // Einstellung kam mit dem Einlesen
    // Chip läuft 1 % zu langsam. N darf davon nichts von selbst schreiben
    rr_status_t s;
    memset(&s, 0, sizeof s);
    s.zustand = RR_Z_STANDBY;
    s.flags = RR_FL_VERBINDUNG;
    s.soll_kaffee = (int16_t)g_wert[RR_E_SOLL_KAFFEE];
    s.soll_dampf = (int16_t)g_wert[RR_E_SOLL_DAMPF];
    ntk_neu(&r->takt);
    int geschrieben = 0;
    const int64_t anfang = g_jetzt;
    g_lebt = false;
    for (int i = 0; i < 2000; i++) {
        tick(r, 100);
        s.laufzeit_ms = (uint32_t)(anfang + (g_jetzt - anfang) * 990 / 1000);
        uint8_t n[RR_NUTZ_MAX];
        vom_stm(r, RR_STATUS, 0, n, rr_pack_status(&s, n));
        geschrieben += anzahl(RR_EINST_SCHREIBEN);
        g_n = g_verarbeitet = 0;
    }
    PRUEFE(geschrieben == 0);
    ntk_ergebnis_t e;
    ntk_ergebnis(&r->takt, &e);
    PRUEFE(e.vorschlag_da && e.vorschlag == 10);
    PRUEFE(n_regel_takt_uebernehmen(r, 0) != 0);
    for (int i = 0; i < 50 && !letzte(RR_EINST_SCHREIBEN); i++) tick(r, 10);
    uint16_t k = 0;
    int32_t w = 0;
    const gesendet_t *g = letzte(RR_EINST_SCHREIBEN);
    PRUEFE(g && rr_unpack_einst_schreiben(g->nutz, g->n, &k, &w) && k == RR_E_TAKT_KORREKTUR && w == 10);
    stm_einst(r, RR_E_TAKT_KORREKTUR, 10, RR_OK);
    ntk_ergebnis(&r->takt, &e);
    PRUEFE(e.neustart_offen && !e.vorschlag_da);
    // Quellenwechsel: vergisst nicht, dass der Neustart noch aussteht
    n_regel_neu_beginnen(r);
    ntk_ergebnis(&r->takt, &e);
    PRUEFE(e.neustart_offen);
}

static void hook(void *ctx, const rr_status_t *s, int64_t ms)
{
    (void)s;
    (void)ms;
    ++*(int *)ctx;
}

// n_regel_neu_beginnen: Was von außen gesetzt ist oder weiterzählt, bleibt. Was von der Gegenstelle kam, ist weg
static void test_neu_beginnen(void)
{
    n_regel_t *r = &R;
    static int gerufen;
    original(r);
    r->status_hook = hook;
    r->status_hook_ctx = &gerufen;
    r->ohne_senden = false;
    r->abbild_da = true;
    r->abbild_groesse = 1234;
    r->abbild_crc = 0xABCD;
    n_regel_kalender(r, true);
    n_regel_at_merken(r, 1);
    const rr_ereignis_t ev = {.art = RR_EV_FUELLEN, .a = 5000};
    uint8_t n[RR_NUTZ_MAX];
    vom_stm(r, RR_EREIGNIS, 0, n, rr_pack_ereignis(&ev, n));
    const uint32_t job = n_regel_befehl(r, RR_B_EIN, 0, 0), hallos = r->hallo_antworten, ereignisse = r->ereignis_n;
    const uint8_t folge = r->folge;
    PRUEFE(hallos > 0 && ereignisse > 0);
    n_regel_ruhe(r, true);
    n_regel_neu_beginnen(r);
    PRUEFE(r->senden && r->s3_version && r->geraet_vorgabe == RR_G_ORIGINALPLATINE && !r->ohne_senden && r->folge == folge);
    PRUEFE(r->status_hook == hook && r->status_hook_ctx == &gerufen);
    PRUEFE(r->abbild_da && r->abbild_groesse == 1234 && r->abbild_crc == 0xABCD && r->kalender_soll == 1);
    PRUEFE(r->at_stand[1] == NRG_AT_LAEUFT && r->at_alt_da[1]);
    PRUEFE(r->hallo_antworten == hallos && r->ereignis_n == ereignisse && n_regel_ereignis(r, ereignisse)->e.a == 5000);
    PRUEFE(!r->flash_ruhe && !r->hallo_da && !r->status_da && !n_regel_einst(r, RR_E_SOLL_KAFFEE) && r->gelesen == 0);
    PRUEFE(!n_regel_job(r, job) && n_regel_befehl(r, RR_B_EIN, 0, 0) == job + 1);
    const int vor = gerufen;
    tick(r, 3000);
    PRUEFE(gerufen > vor && r->stufe == NRG_BEREIT && r->hallo_antworten == hallos + 1);
}

static void test_ruhe(void)
{
    n_regel_t *r = &R;
    original(r);
    const uint32_t a = n_regel_befehl(r, RR_B_EIN, 0, 0), b = n_regel_befehl(r, RR_B_EIN, 0, 0);
    n_regel_ruhe(r, true);
    const uint32_t c = n_regel_befehl(r, RR_B_EIN, 0, 0);
    PRUEFE(n_regel_job(r, a)->ergebnis == NRG_E_ZEIT && n_regel_job(r, b)->ergebnis == NRG_E_ZEIT && n_regel_job(r, c)->ergebnis == NRG_E_ZEIT);
    PRUEFE(n_regel_lage(r) == NRG_L_UPDATE);
    n_regel_ruhe(r, false);
    const int ab = g_n;
    tick(r, 5000);
    for (int i = ab; i < g_n; i++) PRUEFE(g_aus[i].typ != RR_BEFEHL);
    PRUEFE(r->stufe == NRG_BEREIT);
}

static void test_lage(void)
{
    n_regel_t *r = &R;
    neu(r);
    r->geraet_vorgabe = RR_G_ORIGINALPLATINE;
    g_lebt = false;
    PRUEFE(n_regel_lage(r) == NRG_L_STILL);
    // STATUS kommt, HALLO bleibt ohne Antwort
    rr_status_t s;
    memset(&s, 0, sizeof s);
    uint8_t n[RR_NUTZ_MAX];
    for (int i = 0; i < 40; i++) {
        tick(r, 100);
        vom_stm(r, RR_STATUS, 0, n, rr_pack_status(&s, n));
        if (i == 5) PRUEFE(n_regel_lage(r) == NRG_L_OK);   // noch zu früh für ein Urteil
    }
    PRUEFE(n_regel_lage(r) == NRG_L_EINSEITIG);
    r->ohne_senden = true;                                 // N darf nicht senden: dann ist das kein Fehler der Leitung
    PRUEFE(n_regel_lage(r) == NRG_L_OK);
    r->ohne_senden = false;
    stm_hallo_antwort(r);
    PRUEFE(n_regel_lage(r) == NRG_L_OK);
    // Andere Protokollversion
    tick(r, 3000);
    PRUEFE(n_regel_lage(r) == NRG_L_STILL);
    uint8_t roh[RR_LEITUNG_MAX], ein[RR_INHALT_MAX] = {RR_VERSION + 1, RR_STATUS, 0};
    const uint16_t crc = rr_crc16(ein, 3);
    ein[3] = (uint8_t)crc;
    ein[4] = (uint8_t)(crc >> 8);
    size_t l = rr_cobs_kodieren(ein, 5, roh);
    roh[l++] = 0;
    n_regel_rein(r, roh, l, g_jetzt);
    PRUEFE(n_regel_lage(r) == NRG_L_VERSION && !strcmp(n_regel_lage_text(n_regel_lage(r)), "version"));
    tick(r, 3000);
    PRUEFE(n_regel_lage(r) == NRG_L_STILL);
    vom_lader(r);
    PRUEFE(n_regel_lage(r) == NRG_L_LADER);
}

// Werte fürs Vorbrühen gehen nie mitten im Bezug hinaus (die Pumpe stoppte, die Shot-Zeit begänne neu). Danach
// gewinnt der zuletzt gewünschte Wert, alles andere läuft weiter
static int geschrieben(uint16_t schluessel, int32_t *wert)
{
    int c = 0;
    for (int i = 0; i < g_n; i++) {
        uint16_t k;
        int32_t w;
        if (g_aus[i].typ == RR_EINST_SCHREIBEN && rr_unpack_einst_schreiben(g_aus[i].nutz, g_aus[i].n, &k, &w) && k == schluessel) {
            c++;
            if (wert) *wert = w;
        }
    }
    return c;
}

static void test_vorbruehen_im_bezug(void)
{
    n_regel_t *r = &R;
    neu(r);
    tick(r, 3000);
    g_zustand = RR_Z_BEZUG;
    tick(r, 300);
    g_n = g_verarbeitet = 0;
    uint32_t erster = n_regel_einst_schreiben(r, RR_E_VORBRUEHEN_MS, 3000, 0);
    for (int i = 0; i < 2 * NRG_JOBS; i++) n_regel_einst_schreiben(r, RR_E_VORBRUEHEN_MS, 3000 + i, 0);
    n_regel_einst_schreiben(r, RR_E_VORBRUEHEN_AN, 1, 0);
    n_regel_einst_schreiben(r, RR_E_VORBRUEHEN_PAUSE, 4000, 0);
    const uint32_t letzter = n_regel_einst_schreiben(r, RR_E_VORBRUEHEN_MS, 5000, 0);
    PRUEFE(erster && letzter == erster);                     // ein Auftrag je Wert, die Schlange läuft nicht voll
    PRUEFE(n_regel_befehl(r, RR_B_STANDBY, 0, 0) != 0);
    tick(r, 1000);
    PRUEFE(geschrieben(RR_E_VORBRUEHEN_MS, NULL) == 0 && geschrieben(RR_E_VORBRUEHEN_AN, NULL) == 0 &&
           geschrieben(RR_E_VORBRUEHEN_PAUSE, NULL) == 0);
    PRUEFE(anzahl(RR_BEFEHL) >= 1);                          // anderes wartet nicht mit
    tick(r, 1000);
    g_n = g_verarbeitet = 0;
    g_zustand = RR_Z_BEREIT;
    int32_t ms = 0;
    for (int t = 0; t < 300 && !geschrieben(RR_E_VORBRUEHEN_MS, &ms); t++) {
        tick(r, 10);
        const gesendet_t *g = letzte(RR_EINST_SCHREIBEN);
        if (g) stm_antwort(r, RR_EINST_SCHREIBEN, g->folge, RR_OK);
    }
    for (int t = 0; t < 100; t++) {
        tick(r, 10);
        const gesendet_t *g = letzte(RR_EINST_SCHREIBEN);
        if (g) stm_antwort(r, RR_EINST_SCHREIBEN, g->folge, RR_OK);
    }
    PRUEFE(geschrieben(RR_E_VORBRUEHEN_MS, &ms) >= 1 && ms == 5000);
    PRUEFE(geschrieben(RR_E_VORBRUEHEN_AN, NULL) >= 1 && geschrieben(RR_E_VORBRUEHEN_PAUSE, NULL) >= 1);

    // Unterwegs, die Antwort fehlt, und der Bezug beginnt: keine Wiederholung mitten hinein
    tick(r, 3000);                    // die Schlange ist leer
    g_n = g_verarbeitet = 0;
    g_stumm_schreiben = 1;
    n_regel_einst_schreiben(r, RR_E_VORBRUEHEN_PAUSE, 6000, 0);
    tick(r, 30);
    PRUEFE(geschrieben(RR_E_VORBRUEHEN_PAUSE, NULL) == 1);
    g_zustand = RR_Z_BEZUG;
    stm_status(r, RR_FL_VERBINDUNG);
    tick(r, 1000);
    PRUEFE(geschrieben(RR_E_VORBRUEHEN_PAUSE, NULL) == 1);
    g_zustand = RR_Z_STANDBY;
    for (int t = 0; t < 30 && geschrieben(RR_E_VORBRUEHEN_PAUSE, NULL) < 2; t++) tick(r, 10);   // bis der STATUS da ist
    int32_t pause = 0;
    PRUEFE(geschrieben(RR_E_VORBRUEHEN_PAUSE, &pause) == 2 && pause == 6000);
}

// STANDBY und EIN direkt hintereinander bei Hebel oben: EIN erst, wenn nach dem STANDBY ein neuer STATUS da war,
// spätestens nach der Frist
static int befehle(uint8_t welcher)
{
    int c = 0;
    for (int i = 0; i < g_n; i++) {
        uint8_t b;
        int32_t a;
        if (g_aus[i].typ == RR_BEFEHL && rr_unpack_befehl(g_aus[i].nutz, g_aus[i].n, &b, &a) && b == welcher) c++;
    }
    return c;
}

static void test_ein_nach_standby(void)
{
    n_regel_t *r = &R;
    for (int fall = 0; fall < 3; fall++) {   // 0: Hebel oben, STATUS kommt; 1: Hebel oben, kein STATUS; 2: Hebel unten
        neu(r);
        g_zustand = RR_Z_BEREIT;
        g_eingaenge = fall < 2 ? 1u << RR_I_HEBEL : 0;
        tick(r, 3000);
        while (g_jetzt % 100 != 10) tick(r, 10);   // gleich nach einem STATUS
        g_n = g_verarbeitet = 0;
        n_regel_befehl(r, RR_B_STANDBY, 0, 0);
        n_regel_befehl(r, RR_B_EIN, 0, 0);
        tick(r, 10);
        PRUEFE(befehle(RR_B_STANDBY) == 1);
        stm_antwort(r, RR_BEFEHL, letzte(RR_BEFEHL)->folge, RR_OK);
        g_lebt = fall != 1;
        tick(r, 30);                               // noch kein neuer STATUS
        PRUEFE(befehle(RR_B_EIN) == (fall == 2));
        if (fall == 0) {
            tick(r, 100);
            PRUEFE(befehle(RR_B_EIN) == 1);
        } else if (fall == 1) {
            r->letzter_rahmen_ms = g_jetzt + 100000;   // verbunden bleiben, nur ohne STATUS
            tick(r, 500);
            PRUEFE(befehle(RR_B_EIN) == 0);
            tick(r, NRG_EIN_FRIST_MS);
            PRUEFE(befehle(RR_B_EIN) >= 1);
        }
    }
    g_zustand = RR_Z_STANDBY;
    g_eingaenge = 0;
}

int main(void)
{
    test_start_und_lesen();
    test_herz();
    test_befehl_antwort();
    test_wiederholung();
    test_reihenfolge_folge();
    test_einstellung_schreiben();
    test_verlust();
    test_stm_neustart();
    test_muell_und_luecken();
    test_lesen_ausfall();
    test_mainboard_display();
    test_durchreichen();
    test_diagnose();
    test_kalender();
    test_licht();
    test_schoner();
    test_lader();
    test_takt_uebernehmen();
    test_neu_beginnen();
    test_ruhe();
    test_lage();
    test_vorbruehen_im_bezug();
    test_ein_nach_standby();
    printf("regel_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
