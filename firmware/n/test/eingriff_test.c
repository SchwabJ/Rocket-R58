// Host-Test: Was die Hauptplatine von sich aus tut, steht im Journal und im Zustand (n_eingriff.c): Kontrollpause, Kontrollpuls,
// Startprobe, Höchstdauer eines Bezugs, Pumpenpause, abgelehnte Aufträge. Aufruf: eingriff_test <protokoll.json>
// Gefüttert wird der STATUS einer nachgebauten Hauptplatine, unter anderem mit dem echten Verlauf vom 24.12.2026.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "dampftest_messung.h"
#include "n_intern.h"

static int fehler, pruefungen;
#define PRUEFE(x)                                                                     \
    do {                                                                              \
        pruefungen++;                                                                 \
        if (!(x)) {                                                                   \
            fehler++;                                                                 \
            printf("FEHLER %s:%d: %s\n", __FILE__, __LINE__, #x);                     \
        }                                                                             \
    } while (0)

static char *g_vt;
static n_regel_t R;
static n_kern_t *K;
static int64_t g_mono, g_wand;
static rr_empfang_t g_emp;
static int32_t g_einst[RR_E_ANZAHL];
static rr_status_t g_st;
static uint16_t g_fw;
static bool g_lebt;

static void vom_stm(uint8_t typ, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    size_t l = rr_rahmen_bauen(typ, 0, nutz, n, b);
    n_regel_rein(&R, b, l, g_mono);
}

static void antwort(uint8_t typ, uint8_t folge, uint8_t erg)
{
    rr_antwort_t a = {typ, folge, erg};
    uint8_t n[8];
    vom_stm(RR_ANTWORT, n, rr_pack_antwort(&a, n));
}

static void stm(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    if (!g_lebt) return;
    if (typ == RR_HALLO) {
        antwort(RR_HALLO, folge, RR_OK);
        rr_hallo_antwort_t h = {.fw_version = g_fw, .einst_version = 1, .reset_ursache = 1, .protokoll = RR_VERSION, .geraet = RR_G_ORIGINALPLATINE};
        uint8_t b[32];
        vom_stm(RR_HALLO_ANTWORT, b, rr_pack_hallo_antwort(&h, b));
    } else if (typ == RR_EINST_LESEN) {
        uint16_t k;
        rr_unpack_einst_lesen(nutz, n, &k);
        const rr_einst_info_t *i = rr_einst_info(k);
        rr_einst_wert_t w = {k, g_einst[k], i->min, i->max, RR_OK};
        uint8_t b[32];
        vom_stm(RR_EINST, b, rr_pack_einst_wert(&w, b));
    } else if (typ == RR_BEFEHL) {
        uint8_t b;
        int32_t a;
        rr_unpack_befehl(nutz, n, &b, &a);
        antwort(RR_BEFEHL, folge, b == RR_B_SPUELEN || b == RR_B_ENTKALKEN ? RR_FALSCHER_ZUSTAND : RR_OK);
    }
}

static void senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    for (size_t i = 0; i < n; i++)
        if (rr_empfang_byte(&g_emp, d[i])) {
            uint8_t typ = g_emp.typ, folge = g_emp.folge, nutz[RR_NUTZ_MAX];
            size_t nn = g_emp.nutz_n;
            memcpy(nutz, g_emp.nutz, nn);
            stm(typ, folge, nutz, nn);
        }
}

static void tick(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        g_mono += 10;
        g_wand += 10;
        if (g_lebt && g_mono % 100 == 0) {
            rr_status_t s = g_st;
            s.laufzeit_ms = (uint32_t)g_mono;
            s.flags |= RR_FL_VERBINDUNG | RR_FL_KENNLINIE | RR_FL_SELBSTTEST_OK;
            uint8_t n[RR_NUTZ_MAX];
            vom_stm(RR_STATUS, n, rr_pack_status(&s, n));
        }
        n_regel_schritt(&R, g_mono);
        if (g_mono % 200 == 0) n_kern_schritt(K, g_wand);
    }
}

static void sek(int s) { tick(s * 1000); }

// Lage setzen: Temperaturen in °C, Stellgrößen in %, flag = RR_FL_STROMGRENZE
static void lage(double tk, double td, int sk, int sd, bool flag)
{
    g_st.t_kaffee = (int16_t)(tk * 100 + 0.5);
    g_st.t_dampf = (int16_t)(td * 100 + 0.5);
    g_st.stell_kaffee = (uint8_t)sk;
    g_st.stell_dampf = (uint8_t)sd;
    g_st.flags = flag ? RR_FL_STROMGRENZE : 0;
}

// Frischer Kern an einer Hauptplatine mit dieser Version, Maschine bereit
static void neu(uint16_t fw)
{
    if (K) n_kern_frei(K);
    g_fw = fw;
    g_lebt = true;
    g_wand = 1796805720000LL;
    g_mono = 1000;
    n_regel_init(&R, senden, NULL, 0x0100, 10);
    rr_empfang_init(&g_emp);
    memset(&g_st, 0, sizeof g_st);
    g_st.zustand = RR_Z_BEREIT;
    g_st.soll_kaffee = 9600;
    g_st.soll_dampf = 12300;
    g_st.t_ntc3 = g_st.t_platine = RR_T_UNGUELTIG;
    g_st.sonde_kessel = RR_S_NASS;
    g_st.waage_cg = INT32_MIN;
    g_st.strom_maschine_ma = RR_U16_UNGUELTIG;
    lage(96, 123, 10, 6, false);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = n_kern_regel_sendeweg(&R);
    char f[200] = "";
    K = n_kern_neu(g_vt, strlen(g_vt), "3", &pf, g_wand, f, sizeof f);
    if (!K) exit(2);
    n_kern_regel_anbinden(K, &R);
    sek(3);
}

// ---------------------------------------------------------------- Lesen
static int eintraege(const char *art)
{
    int n = 0;
    for (int i = 0; i < K->j_n; i++) n += strcmp(K->journal[(K->j_kopf + i) % NJ_JOURNAL].art, art) == 0;
    return n;
}

static bool steht(const char *teil)
{
    for (int i = 0; i < K->j_n; i++)
        if (strstr(K->journal[(K->j_kopf + i) % NJ_JOURNAL].text, teil)) return true;
    return false;
}

static void zeige(void)   // bei einem Fehlschlag: was wirklich im Journal steht
{
    for (int i = 0; i < K->j_n; i++) {
        const nj_eintrag_t *e = &K->journal[(K->j_kopf + i) % NJ_JOURNAL];
        if (!strcmp(e->art, "eingriff")) printf("  [%s] %lld %s\n", e->art, (long long)(e->ms - 1796805720000LL) / 1000, e->text);
    }
}

// regel.eingriffe.<a>.<b> im Zustand; -1 = fehlt
static int zahl(const char *a, const char *b)
{
    cJSON *z = cJSON_Parse(n_kern_zustand_web(K));
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "regel"), "eingriffe");
    o = cJSON_GetObjectItemCaseSensitive(o, a);
    if (b) o = cJSON_GetObjectItemCaseSensitive(o, b);
    const int v = cJSON_IsNumber(o) ? o->valueint : cJSON_IsBool(o) ? cJSON_IsTrue(o) : -1;
    cJSON_Delete(z);
    return v;
}
#define HINWEIS(kessel) zahl("pause", kessel)

// ---------------------------------------------------------------- Tests
static void test_dampftest(void)
{
    neu(0x0109);
    const int n = (int)(sizeof DAMPFTEST / sizeof DAMPFTEST[0]);
    for (int i = 0; i < n; i++) {
        const double tk = DAMPFTEST[i].tk / 100.0, td = DAMPFTEST[i].td / 100.0;
        const int sk = DAMPFTEST[i].sk, sd = DAMPFTEST[i].sd;
        g_st.zustand = DAMPFTEST[i].auf ? RR_Z_AUFHEIZEN : RR_Z_BEREIT;
        lage(tk, td, sk, sd, (sd == 0 && td < 122.5) || (100 - sk < 100 && sd >= 100 - sk && td < 122.5));
        sek(1);
        if (i == 170) PRUEFE(HINWEIS("dampf") == 0 && eintraege("eingriff") == 0);
        if (i == 190) PRUEFE(HINWEIS("dampf") == 1 && HINWEIS("kaffee") == 0 && eintraege("eingriff") == 0);
        if (i == 230) PRUEFE(HINWEIS("dampf") == 0 && eintraege("eingriff") == 1);
        if (i == 385) PRUEFE(HINWEIS("kaffee") == 1 && HINWEIS("dampf") == 0);
    }
    PRUEFE(eintraege("eingriff") == 2);
    PRUEFE(steht("Dampfheizung 41 s pausiert (Fühlerkontrolle), 119,0 → 115,2 °C"));
    PRUEFE(steht("Kaffeeheizung 28 s pausiert (Fühlerkontrolle), 95,9 → 95,3 °C"));
    PRUEFE(zahl("pausen", "dampf") == 1 && zahl("pausen", "kaffee") == 1);
    PRUEFE(zahl("pulse", "dampf") == 0 && zahl("pulse", "kaffee") == 0 && zahl("startproben", NULL) == 0);
    if (fehler) zeige();
}

// Normales: Lastverteilung, Überschwingen, steigende Temperatur im Bezug, Einzelwerte. Kein Eintrag, kein Hinweis
static void test_normales(void)
{
    neu(0x0109);
    g_st.zustand = RR_Z_BEZUG;
    lage(94, 121, 100, 0, true);          // Kaffee geht vor
    sek(40);
    PRUEFE(HINWEIS("dampf") == 0);
    lage(94, 121, 60, 40, true);
    sek(5);
    g_st.zustand = RR_Z_BEREIT;
    lage(96.5, 123.2, 0, 0, false);       // beide über dem Soll
    sek(30);
    lage(96, 123, 10, 6, false);
    sek(5);
    g_st.zustand = RR_Z_BEZUG;            // Kaffee setzt aus, weil die Temperatur im Bezug wieder steigt
    for (int i = 0; i < 15; i++) {
        lage(94.0 + 0.1 * i, 123, 0, 10, false);
        sek(1);
    }
    g_st.zustand = RR_Z_BEREIT;
    lage(96, 123, 10, 6, false);
    sek(5);
    lage(95.6, 122.6, 0, 0, false);       // ein einzelner Wert
    sek(1);
    lage(96, 123, 10, 6, false);
    sek(5);
    PRUEFE(eintraege("eingriff") == 0);
    PRUEFE(HINWEIS("dampf") == 0 && HINWEIS("kaffee") == 0);
    PRUEFE(zahl("pausen", "dampf") == 0 && zahl("pausen", "kaffee") == 0);
}

// Beginnt ein Bezug in der Dampfpause (Kaffee 100 %), bleibt es ein Eingriff
static void test_bezug_in_der_pause(void)
{
    neu(0x0109);
    lage(96, 119, 10, 0, true);
    sek(10);
    g_st.zustand = RR_Z_BEZUG;
    lage(94, 117, 100, 0, true);
    sek(10);
    lage(95, 116, 40, 0, true);
    sek(10);
    lage(96, 116, 10, 90, false);
    sek(3);
    PRUEFE(eintraege("eingriff") == 1 && zahl("pausen", "dampf") == 1);
    PRUEFE(steht("Dampfheizung 30 s pausiert"));
}

// Braucht der Kaffeekessel 100 %, zählt diese Zeit nicht als Pause, auch nicht beim Ende
static void test_verteilung_zaehlt_nicht(void)
{
    neu(0x010B);                          // kurzer Puls, gleich danach Bezug mit Kaffee 100 %
    int hinweis = 0;
    for (int s = 0; s < 48; s++) {
        if (s < 5) lage(96, 118, 10, 0, true);
        else if (s < 45) lage(95, 117, 100, 0, true);
        else lage(95, 117, 10, 60, false);
        g_st.zustand = s >= 5 && s < 45 ? RR_Z_BEZUG : RR_Z_BEREIT;
        sek(1);
        hinweis += HINWEIS("dampf");
    }
    PRUEFE(hinweis == 0);
    PRUEFE(eintraege("eingriff") == 0 && zahl("pulse", "dampf") == 1 && zahl("pausen", "dampf") == 0);
    if (fehler) zeige();

    neu(0x0109);                          // Pause, danach 40 s Lastverteilung
    lage(96, 118, 10, 0, true);
    sek(22);
    g_st.zustand = RR_Z_BEZUG;
    lage(95, 117, 100, 0, true);
    sek(40);
    lage(95, 117, 10, 60, false);
    sek(3);
    PRUEFE(eintraege("eingriff") == 1 && steht("Dampfheizung 22 s pausiert"));
    if (fehler) zeige();

    neu(0x010B);                          // erst gewöhnlich 0 % (Flag fehlt), dann die Pause: gezählt ab dem Flag
    lage(96, 123, 10, 6, false);
    sek(3);
    lage(96, 122.9, 10, 0, false);
    sek(30);
    lage(96, 120, 10, 0, true);
    sek(25);
    lage(96, 119, 10, 90, false);
    sek(3);
    PRUEFE(eintraege("eingriff") == 1 && steht("Dampfheizung 25 s pausiert (Fühlerkontrolle), 120,0 → 120,0 °C"));
    if (fehler) zeige();
}

// Standby, Fehler und eine verstummte Hauptplatine beenden die Pause: je genau ein Eintrag
static void test_ende(void)
{
    for (int fall = 0; fall < 3; fall++) {
        neu(0x0109);
        lage(96, 118, 10, 0, true);
        sek(12);
        PRUEFE(HINWEIS("dampf") == 1);
        if (fall == 0) {
            g_st.zustand = RR_Z_STANDBY;
            lage(96, 117, 0, 0, false);
        } else if (fall == 1) {
            g_st.zustand = RR_Z_FEHLER;
            g_st.fehler_verriegelt = 1u << RR_F_KEIN_ANSTIEG_DAMPF;
            lage(96, 89, 0, 0, true);
        } else {
            g_lebt = false;
        }
        sek(30);
        PRUEFE(eintraege("eingriff") == 1);
        PRUEFE(HINWEIS("dampf") == 0);
        PRUEFE(steht(fall == 2 ? "118,0 → 118,0 °C, Verbindung verloren" : "Dampfheizung 12 s pausiert (Fühlerkontrolle), 118,0 → 118,0 °C"));
        if (fehler) zeige();
    }
}

static void test_startprobe(void)
{
    neu(0x0109);
    g_st.zustand = RR_Z_STANDBY;
    lage(20, 20, 0, 0, false);
    sek(3);
    g_st.zustand = RR_Z_AUFHEIZEN;
    for (int i = 0; i < 60; i++) {
        lage(20 + i * 0.5, 20 + i * 0.005, 100, 0, false);
        sek(1);
    }
    PRUEFE(eintraege("eingriff") == 0);
    lage(50, 20.3, 50, 50, false);
    sek(5);
    PRUEFE(eintraege("eingriff") == 1 && zahl("startproben", NULL) == 1);
    PRUEFE(steht("Startprobe 60 s: Zuerst heizte nur der Kaffeekessel"));
    PRUEFE(zahl("pausen", "dampf") == 0 && zahl("pausen", "kaffee") == 0);
    lage(60, 30, 100, 0, false);          // später im selben Aufheizen: keine zweite
    sek(20);
    lage(60, 30, 50, 50, false);
    sek(5);
    PRUEFE(eintraege("eingriff") == 1);
    if (fehler) zeige();
}

// Ab 1.11: kurze Pulse nur zählen, erst eine längere Pause zeigen und eintragen
static void test_pulse(void)
{
    neu(0x010B);
    lage(92, 110, 60, 60, false);         // beide heizen zugleich
    sek(3);
    lage(92, 110, 60, 0, false);          // Dampfpuls ohne Flag
    sek(5);
    PRUEFE(HINWEIS("dampf") == 0);
    lage(92, 110, 60, 60, false);
    sek(3);
    lage(92, 110, 60, 0, true);           // und mit
    sek(15);
    PRUEFE(HINWEIS("dampf") == 0);
    lage(96, 123, 10, 6, false);
    sek(3);
    for (int i = 0; i < 8; i++) {         // Kaffeepuls beim Halten
        lage(95.95 - i * 0.02, 123, 0, 6, false);
        sek(1);
    }
    lage(95.8, 123, 12, 6, false);
    sek(3);
    PRUEFE(eintraege("eingriff") == 0);
    PRUEFE(zahl("pulse", "dampf") == 2 && zahl("pulse", "kaffee") == 1);
    PRUEFE(zahl("pausen", "dampf") == 0 && zahl("pausen", "kaffee") == 0);
    lage(96, 119, 100, 0, false);         // Lastverteilung ist kein Puls, auch ohne Flag
    g_st.zustand = RR_Z_BEZUG;
    sek(10);
    lage(96, 119, 10, 60, false);
    g_st.zustand = RR_Z_BEREIT;
    sek(3);
    PRUEFE(zahl("pulse", "dampf") == 2);
    lage(96, 118, 10, 0, true);           // lange Pause
    sek(15);
    PRUEFE(HINWEIS("dampf") == 0);
    sek(15);
    PRUEFE(HINWEIS("dampf") == 1);
    lage(96, 116, 10, 100, false);
    sek(3);
    PRUEFE(eintraege("eingriff") == 1 && zahl("pausen", "dampf") == 1 && zahl("pulse", "dampf") == 2);
    if (fehler) zeige();
}

static void test_uebrige(void)
{
    neu(0x0109);
    g_st.fehler_aktiv = 1u << RR_F_WASSERMANGEL;
    sek(2);
    PRUEFE(eintraege("eingriff") == 1 && steht("Tank leer: Pumpe gesperrt"));
    for (int i = 0; i < 20; i++) {        // wackelt: nicht fluten
        g_st.fehler_aktiv = 0;
        sek(1);
        g_st.fehler_aktiv = 1u << RR_F_WASSERMANGEL;
        sek(1);
    }
    PRUEFE(eintraege("eingriff") == 1);
    g_st.fehler_aktiv = 0;
    sek(601);
    g_st.fehler_aktiv = 1u << RR_F_WASSERMANGEL;
    sek(2);
    PRUEFE(eintraege("eingriff") == 2 && steht("20 × seit dem letzten Eintrag"));
    g_st.fehler_aktiv = 1u << RR_F_PUMPE_PAUSE;
    sek(2);
    PRUEFE(steht("Pumpenpause zur Schonung: Pumpe gesperrt"));
    // Höchstdauer: Der Bezug endet, der Hebel steht noch oben
    g_st.fehler_aktiv = 0;
    g_st.zustand = RR_Z_BEZUG;
    g_st.eingaenge = 1u << RR_I_HEBEL;
    g_st.bezug_ds = (uint16_t)(g_einst[RR_E_BEZUG_MAX_S] * 10);
    sek(2);
    g_st.zustand = RR_Z_BEREIT;
    g_st.fehler_aktiv = 1u << RR_F_PUMPE_PAUSE;
    sek(2);
    PRUEFE(steht("von der Hauptplatine beendet (Höchstdauer), Hebel noch oben"));
    PRUEFE(steht("Hebel steht oben ohne Bezug: Pumpe gesperrt"));
    // Mit Vorbrühen zählt bezug_ds erst ab dem Ende der Pause, die Höchstdauer läuft auf der Hauptplatine ab Hebel
    for (int an = 0; an < 2; an++) {
        g_einst[RR_E_VORBRUEHEN_AN] = an;
        g_einst[RR_E_VORBRUEHEN_MS] = 2000;
        g_einst[RR_E_VORBRUEHEN_PAUSE] = 3000;
        neu(0x010B);
        g_st.zustand = RR_Z_BEZUG;
        g_st.eingaenge = 1u << RR_I_HEBEL;
        g_st.bezug_ds = (uint16_t)(g_einst[RR_E_BEZUG_MAX_S] * 10 - 50);
        sek(2);
        g_st.zustand = RR_Z_BEREIT;
        sek(2);
        PRUEFE(steht("(Höchstdauer), Hebel noch oben") == (an == 1));
    }
    g_einst[RR_E_VORBRUEHEN_AN] = 0;
    // Ein abgelehnter Auftrag ohne Absicht bleibt nicht still, Wiederholungen nur einmal
    const int vor = eintraege("eingriff");
    for (int i = 0; i < 3; i++) {
        n_regel_befehl(&R, RR_B_SPUELEN, 0, 0);
        sek(2);
    }
    PRUEFE(eintraege("eingriff") == vor + 1 && steht("Befehl „Rückspülen“ abgelehnt (falscher Zustand)"));
    n_regel_befehl(&R, RR_B_ENTKALKEN, 0, 0);      // ein anderer Auftrag geht darin nicht unter
    sek(2);
    PRUEFE(eintraege("eingriff") == vor + 2 && steht("Befehl „Entkalken“ abgelehnt"));
    if (fehler) zeige();
}

static char *datei(const char *pfad)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *p = calloc((size_t)n + 1, 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    return p;
}

int main(int argc, char **argv)
{
    if (argc < 2 || !(g_vt = datei(argv[1]))) return 2;
    for (int i = 0; i < RR_E_ANZAHL; i++) g_einst[i] = rr_einst_info((uint16_t)i)->werk;
    test_dampftest();
    test_normales();
    test_bezug_in_der_pause();
    test_verteilung_zaehlt_nicht();
    test_ende();
    test_startprobe();
    test_pulse();
    test_uebrige();
    printf("eingriff_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    n_kern_frei(K);
    free(g_vt);
    return fehler ? 1 : 0;
}
