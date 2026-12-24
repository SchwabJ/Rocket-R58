// Host-Test: Geräte der Ersatzplatine (n_geraete.c): Stromgrenze nach Netzteilkurve, Farbe nach Zustand, Tonfolgen,
// Mitschnitt-Ringpuffer, Ausgabeschicht ohne Protokoll, Regeln aus dem echten Vertrag. Aufruf: geraete_test <protokoll.json>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_geraete.h"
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

static void test_strom(void)
{
    // Tabelle §27.7 (Grundlast 1,52 A): 60 → 1,28, 65 → 0,88, 70 → 0,48, 72 → 0,24, ≥ 74 → 0; ≤ 58 → 1,40
    PRUEFE(ng_licht_grenze_ma(40, 1520, 0) == 1400);
    PRUEFE(ng_licht_grenze_ma(58, 1520, 0) == 1400);
    PRUEFE(ng_licht_grenze_ma(60, 1520, 0) == 1280);
    PRUEFE(ng_licht_grenze_ma(65, 1520, 0) == 880);
    PRUEFE(ng_licht_grenze_ma(70, 1520, 0) == 480);
    PRUEFE(ng_licht_grenze_ma(72, 1520, 0) == 240);
    PRUEFE(ng_licht_grenze_ma(74, 1520, 0) == 0);
    PRUEFE(ng_licht_grenze_ma(80, 1520, 0) == 0);
    // §27.14 (Grundlast 1,70 A): ≤ 56 °C 1,4 A; 58 → 1,26; 60 → 1,10; 65 → 0,70; 70 → 0,30; 72 → 0,06; ab 72,5 aus
    PRUEFE(ng_licht_grenze_ma(56, 1700, 0) == 1400);
    PRUEFE(ng_licht_grenze_ma(58, 1700, 0) == 1260);
    PRUEFE(ng_licht_grenze_ma(60, 1700, 0) == 1100);
    PRUEFE(ng_licht_grenze_ma(65, 1700, 0) == 700);
    PRUEFE(ng_licht_grenze_ma(70, 1700, 0) == 300);
    PRUEFE(ng_licht_grenze_ma(72, 1700, 0) == 60);
    PRUEFE(ng_licht_grenze_ma(72.5f, 1700, 0) == 0);
    // Servo 0,5 A wird abgezogen: bei 70 °C und 1,52 A Grundlast 0,48 − 0,5 → 0
    PRUEFE(ng_licht_grenze_ma(70, 1520, 500) == 0);
    PRUEFE(ng_licht_grenze_ma(50, 1700, 500) == 1400);   // 4000 − 400 − 1700 − 500 = 1400
    PRUEFE(ng_licht_grenze_ma(58, 1700, 500) == 760);    // 2960 − 2200
    PRUEFE(ng_netzteil_ma(45) == 4000 && ng_netzteil_ma(70) == 2000 && ng_netzteil_ma(80) == 800);

    // Strom 25 LEDs Vollweiß = 1500 mA, Begrenzen auf 1400 und auf 300
    PRUEFE(ng_licht_strom_ma(255, 255, 255, 25) == 1500);
    PRUEFE(ng_licht_strom_ma(0, 0, 0, 25) == 0);
    for (int grenze = 0; grenze <= 1500; grenze += 7) {
        uint8_t r = 255, g = 255, b = 255;
        ng_licht_begrenzen(&r, &g, &b, 25, grenze);
        PRUEFE(ng_licht_strom_ma(r, g, b, 25) <= grenze);
    }
    uint8_t r = 255, g = 170, b = 80;
    PRUEFE(ng_licht_begrenzen(&r, &g, &b, 25, 300));
    PRUEFE(ng_licht_strom_ma(r, g, b, 25) <= 300 && ng_licht_strom_ma(r, g, b, 25) > 250);
    PRUEFE(g * 255 >= r * 170 - 255 && g * 255 <= r * 170 + 255);   // Farbverhältnis bleibt
    r = 255; g = 255; b = 255;
    PRUEFE(!ng_licht_begrenzen(&r, &g, &b, 25, 0) && r == 0 && g == 0 && b == 0);
}

static void test_farbe(void)
{
    ng_licht_einst_t e = {.modus = 2, .r = 255, .g = 170, .b = 80, .helligkeit_prozent = 60, .bezug_plus = 30};
    ng_licht_lage_t l = {.zustand = RR_Z_BEREIT};
    uint8_t r, g, b;
    ng_licht_farbe(&e, &l, 0, &r, &g, &b);
    PRUEFE(r == 153 && g == 102 && b == 48);
    // bereit ruhig: zu jedem Zeitpunkt gleich
    for (int64_t t = 0; t < 6000; t += 130) {
        uint8_t r2, g2, b2;
        ng_licht_farbe(&e, &l, t, &r2, &g2, &b2);
        PRUEFE(r2 == r && g2 == g && b2 == b);
    }
    // Bezug heller (60 + 30 = 90 %)
    l.zustand = RR_Z_BEZUG;
    ng_licht_farbe(&e, &l, 0, &r, &g, &b);
    PRUEFE(r == 230 && g > 102);
    // Aufheizen pulsiert zwischen 20 und 100 % von 60 %
    l.zustand = RR_Z_AUFHEIZEN;
    int rmin = 999, rmax = -1;
    for (int64_t t = 0; t < 3000; t += 50) {
        ng_licht_farbe(&e, &l, t, &r, &g, &b);
        if (r < rmin) rmin = r;
        if (r > rmax) rmax = r;
    }
    PRUEFE(rmin < 40 && rmax > 140 && rmax <= 153);
    // Fehler: rot und blinkend, auch bei Nacht (Helligkeit 5 → mindestens 20 %), bei Helligkeit 0 aus
    l.zustand = RR_Z_FEHLER;
    l.fehler = true;
    int an = 0, aus_n = 0;
    for (int64_t t = 0; t < 1000; t += 50) {
        ng_licht_farbe(&e, &l, t, &r, &g, &b);
        if (r > 0) {
            an++;
            PRUEFE(g == 0 && b == 0);
        } else aus_n++;
    }
    PRUEFE(an > 0 && aus_n > 0);
    e.helligkeit_prozent = 5;
    ng_licht_farbe(&e, &l, 0, &r, &g, &b);
    PRUEFE(r == 51 && g == 0);
    e.helligkeit_prozent = 0;
    ng_licht_farbe(&e, &l, 0, &r, &g, &b);
    PRUEFE(r == 0 && g == 0 && b == 0);
    // Standby/dunkel, heiß, Modus aus: alles aus; Modus fest: Zustand egal
    e.helligkeit_prozent = 60;
    l.fehler = false;
    l.dunkel = true;
    ng_licht_farbe(&e, &l, 0, &r, &g, &b);
    PRUEFE(r == 0 && g == 0 && b == 0);
    l.dunkel = false;
    l.heiss = true;
    ng_licht_farbe(&e, &l, 0, &r, &g, &b);
    PRUEFE(r == 0 && g == 0 && b == 0);
    l.heiss = false;
    e.modus = 0;
    ng_licht_farbe(&e, &l, 0, &r, &g, &b);
    PRUEFE(r == 0 && g == 0 && b == 0);
    e.modus = 1;
    l.zustand = RR_Z_AUFHEIZEN;
    ng_licht_farbe(&e, &l, 777, &r, &g, &b);
    PRUEFE(r == 153 && g == 102 && b == 48);
    // Alle Zustände unterscheidbar: aufheizen (zeitlich verschieden), bereit (ruhig), Bezug (heller), Fehler (rot)
    e.modus = 2;
    uint8_t rb, gb, bb, rz, gz, bz;
    l.zustand = RR_Z_BEREIT;
    ng_licht_farbe(&e, &l, 0, &rb, &gb, &bb);
    l.zustand = RR_Z_BEZUG;
    ng_licht_farbe(&e, &l, 0, &rz, &gz, &bz);
    PRUEFE(rz > rb && gz > gb && bz > bb);
}

// ---------------------------------------------------------------- Kern mit echtem Vertrag, simulierter Regelrechner
static n_regel_t R;
static n_kern_t *K;

static void senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    (void)d;
    (void)n;
}

static void status_setzen(int zustand, int t_platine_cgrad, bool netz_ein, int64_t ms)
{
    rr_status_t s;
    memset(&s, 0, sizeof s);
    s.zustand = (uint8_t)zustand;
    s.t_platine = (int16_t)t_platine_cgrad;
    s.netz = netz_ein ? RR_N_SCHALTER : 0;
    s.t_kaffee = s.t_dampf = s.t_ntc3 = RR_T_UNGUELTIG;
    s.waage_cg = INT32_MIN;
    uint8_t nutz[RR_NUTZ_MAX];
    uint8_t buf[RR_LEITUNG_MAX];
    size_t n = rr_pack_status(&s, nutz);
    size_t l = rr_rahmen_bauen(RR_STATUS, 0, nutz, n, buf);
    n_regel_rein(&R, buf, l, ms);
    n_regel_schritt(&R, ms);
}

static void test_kern(void)
{
    n_geraete_zuruecksetzen();
    int64_t ms = 100000;
    ng_aus_t a;
    // Ohne Status: Licht aus (Stromgrenze unbekannt)
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(a.licht_r == 0 && a.licht_g == 0 && a.licht_b == 0 && a.licht_neu);
    PRUEFE(a.mini_n == 0 && a.mini_baud == 115200 && a.mini_mitschnitt);

    // Regeln aus dem Vertrag (Standards): Zustand bereit bei 30 °C
    status_setzen(RR_Z_BEREIT, 3000, true, ms);
    K->l.phase = "bereit";   // durchgewärmt
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(a.licht_anzahl == 25);
    // Servo-Einstellung noch nicht gelesen: ungünstiger Fall, Grenze bei 30 °C trotzdem 1,4 A (4,0 − 1,7 − 0,5 = 1,8)
    PRUEFE(a.licht_r == 153 && a.licht_g == 102 && a.licht_b == 48);
    PRUEFE(ng_licht_strom_ma(a.licht_r, a.licht_g, a.licht_b, 25) <= 1400);
    // Beim Durchwärmen pulsiert das Licht wie beim Aufheizen, obwohl die Hauptplatine „Bereit“ meldet (Tiefpunkt bei 0 ms von 3 s)
    status_setzen(RR_Z_BEREIT, 3000, true, 102000);
    K->l.phase = "gruppe";
    n_geraete_schritt(K, 102000, true, &a);
    PRUEFE(a.licht_r > 0 && a.licht_r < 60);
    // Beim Abkühlen wird nicht geheizt: ruhig, obwohl die Hauptplatine „Aufheizen“ meldet
    status_setzen(RR_Z_AUFHEIZEN, 3000, true, 102000);
    K->l.phase = "kuehlt";
    n_geraete_schritt(K, 102000, true, &a);
    PRUEFE(a.licht_r == 153 && a.licht_g == 102 && a.licht_b == 48);
    K->l.phase = "bereit";
    ms = 102300;

    // Heiß: bei 70 °C mit Servo-Annahme (nicht gelesen) aus; bei 62 °C gedrosselt unter der Grenze
    ms += 300;
    status_setzen(RR_Z_BEREIT, 6200, true, ms);
    n_geraete_schritt(K, ms, true, &a);
    int grenze = ng_licht_grenze_ma(62, 1700, 500);   // 4000 − 80·17 = 2640 − 2200 = 440
    PRUEFE(grenze == 440);
    PRUEFE(ng_licht_strom_ma(a.licht_r, a.licht_g, a.licht_b, 25) <= grenze);
    PRUEFE(a.licht_r > 0);
    ms += 300;
    status_setzen(RR_Z_BEREIT, 7000, true, ms);
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(a.licht_r == 0 && a.licht_g == 0 && a.licht_b == 0);
    // Temperatur ungültig: aus
    ms += 300;
    status_setzen(RR_Z_BEREIT, RR_T_UNGUELTIG, true, ms);
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(a.licht_r == 0 && a.licht_g == 0 && a.licht_b == 0);
    // Standby und Netzschalter aus: aus
    ms += 300;
    status_setzen(RR_Z_STANDBY, 3000, true, ms);
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(a.licht_r == 0 && a.licht_g == 0 && a.licht_b == 0);
    ms += 300;
    status_setzen(RR_Z_BEREIT, 3000, false, ms);
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(a.licht_r == 0 && a.licht_g == 0 && a.licht_b == 0);
    // Status veraltet (> 3 s): aus
    ms += 300;
    status_setzen(RR_Z_BEREIT, 3000, true, ms);
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(a.licht_r > 0);
    ms += 10;
    n_regel_schritt(&R, ms + 4000);
    n_geraete_schritt(K, ms + 4000, true, &a);
    PRUEFE(a.licht_r == 0);
    ms += 5000;
    status_setzen(RR_Z_BEREIT, 3000, true, ms);
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(a.licht_r > 0);
}

static void test_maschine(void)
{
    static const struct {
        int zustand, erwartet;
    } F[] = {{RR_Z_STANDBY, NG_M_STANDBY},   {RR_Z_AUFHEIZEN, NG_M_AUFHEIZEN}, {RR_Z_FUELLEN, NG_M_AUFHEIZEN},
             {RR_Z_BEREIT, NG_M_BEREIT},     {RR_Z_ECO, NG_M_BEREIT},          {RR_Z_BEZUG, NG_M_BEZUG},
             {RR_Z_SPUELEN, NG_M_BEZUG},     {RR_Z_FEHLER, NG_M_FEHLER},       {RR_Z_EINRICHTUNG, NG_M_EINRICHTUNG},
             {RR_Z_START, NG_M_EINRICHTUNG}};
    int64_t ms = 700000;
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++, ms += 100) {
        status_setzen(F[i].zustand, 3000, true, ms);
        K->l.phase = "bereit";
        PRUEFE(n_geraete_maschine(K) == F[i].erwartet);
    }
    // „Bereit“ der Hauptplatine allein reicht nicht: Beim Durchwärmen heizt die Maschine noch auf
    status_setzen(RR_Z_BEREIT, 3000, true, ms);
    K->l.phase = "gruppe";
    PRUEFE(n_geraete_maschine(K) == NG_M_AUFHEIZEN);
    // aufheizen, bereit, Bezug, Fehler, Standby sind fünf verschiedene Werte
    PRUEFE(NG_M_AUFHEIZEN != NG_M_BEREIT && NG_M_BEREIT != NG_M_BEZUG && NG_M_BEZUG != NG_M_FEHLER && NG_M_FEHLER != NG_M_STANDBY);
}

static void test_summer(void)
{
    n_geraete_zuruecksetzen();
    int64_t ms = 500000;
    status_setzen(RR_Z_BEREIT, 3000, true, ms);
    ng_aus_t a;
    n_geraete_schritt(K, ms, true, &a);
    PRUEFE(!a.ton_an);
    // Standard: Lautstärke Tag 30 % → 150 ‰; Bereit = Ton 100, Pause 100, Ton 100
    n_geraete_signal(K, NG_SIG_BEREIT);
    int an_ms = 0, gesamt_ms = 0, wechsel = 0;
    bool alt = false;
    for (int t = 0; t < 1000; t += 20, ms += 20) {
        n_geraete_schritt(K, ms, false, &a);
        if (a.ton_an) {
            PRUEFE(a.ton_duty_promille == 150);
            an_ms += 20;
        }
        if (a.ton_an != alt) wechsel++;
        alt = a.ton_an;
        gesamt_ms += 20;
    }
    PRUEFE(an_ms >= 180 && an_ms <= 220 && wechsel == 4);
    PRUEFE(gesamt_ms == 1000 && !a.ton_an);
    // Fehler verdrängt ein laufendes Signal niedrigerer Priorität; Taste fällt hinter laufenden Tönen weg
    n_geraete_signal(K, NG_SIG_ERINNERUNG);
    n_geraete_schritt(K, ms, false, &a);
    PRUEFE(a.ton_an);
    n_geraete_signal(K, NG_SIG_TASTE);       // verworfen
    n_geraete_signal(K, NG_SIG_FEHLER);
    ms += 20;
    n_geraete_schritt(K, ms, false, &a);
    PRUEFE(a.ton_an);
    int dauer = 0;
    for (int t = 0; t < 3000; t += 20, ms += 20) {
        n_geraete_schritt(K, ms, false, &a);
        if (a.ton_an) dauer += 20;
    }
    PRUEFE(dauer >= 1100 && dauer <= 1300);   // 4 × 300 ms (ein Schritt war schon gezählt)
    // Ungültige Arten und Regel aus: nichts
    n_geraete_signal(K, 0);
    n_geraete_signal(K, 99);
    n_geraete_schritt(K, ms, false, &a);
    PRUEFE(!a.ton_an);
    n_geraete_signal(K, NG_SIG_TASTE);       // Standard aus
    n_geraete_schritt(K, ms, false, &a);
    PRUEFE(!a.ton_an);
    // Tonfolgen sind kurz genug und enden mit 0, jede Art hat Priorität
    for (int art = 1; art < NG_SIG_ANZAHL; art++) {
        const uint16_t *f = ng_tonfolge(art);
        PRUEFE(f != NULL && ng_signal_prioritaet(art) > 0);
        int i = 0, summe = 0;
        while (f[i]) summe += f[i++];
        PRUEFE((i % 2) == 1 && summe < 2500);   // endet mit einem Ton, nie mit einer Pause
    }
    PRUEFE(ng_tonfolge(0) == NULL && ng_signal_prioritaet(0) == 0 && NG_TON_HZ == 2700);
}

static void test_mitschnitt(void)
{
    n_geraete_zuruecksetzen();
    n_json_t j;
    uint8_t d[100];
    for (int i = 0; i < 100; i++) d[i] = (uint8_t)i;
    n_geraete_mini_rein(1234, d, 5);
    n_geraete_mini_fehler(0);
    n_geraete_mini_fehler(3);
    n_geraete_mini_fehler(9);   // ungültig
    nj_init(&j, 512);
    n_geraete_mitschnitt_json(K, &j, 0, 0);
    PRUEFE(!j.fehler && strstr(j.p, "\"hex\":\"0001020304\"") && strstr(j.p, "\"ms\":1234") && strstr(j.p, "\"nr\":1"));
    PRUEFE(strstr(j.p, "\"bytes_gesamt\":5") && strstr(j.p, "\"naechste\":2") && strstr(j.p, "\"unbelegt\":true"));
    PRUEFE(strstr(j.p, "\"rahmen\":1") && strstr(j.p, "\"ueberlauf\":1") && strstr(j.p, "\"protokoll\":\"keins\""));
    nj_frei(&j);
    // 100 Bytes werden zu 5 Einträgen (4 × 24 + 4); Ring läuft über
    n_geraete_mini_rein(2000, d, 100);
    for (int i = 0; i < 300; i++) n_geraete_mini_rein(3000 + i, d, 3);
    nj_init(&j, 8192);
    n_geraete_mitschnitt_json(K, &j, 0, 64);
    PRUEFE(!j.fehler);
    // 1 + 5 + 300 = 306 Einträge, 128 im Ring: der älteste ist Nr. 179, verloren 178
    PRUEFE(strstr(j.p, "\"eintraege_gesamt\":306") && strstr(j.p, "\"verloren\":178"));
    PRUEFE(strstr(j.p, "\"nr\":179,") && !strstr(j.p, "\"nr\":178,") && strstr(j.p, "\"nr\":242,") && !strstr(j.p, "\"nr\":243,"));
    PRUEFE(strstr(j.p, "\"naechste\":243"));
    nj_frei(&j);
    nj_init(&j, 8192);
    n_geraete_mitschnitt_json(K, &j, 300, 64);
    PRUEFE(strstr(j.p, "\"nr\":306,") && strstr(j.p, "\"naechste\":307") && strstr(j.p, "\"ms\":3299"));
    nj_frei(&j);
    nj_init(&j, 512);
    n_geraete_mitschnitt_json(K, &j, 307, 64);
    PRUEFE(strstr(j.p, "\"eintraege\":[]") && strstr(j.p, "\"naechste\":307"));
    nj_frei(&j);
    n_geraete_mitschnitt_loeschen();
    nj_init(&j, 512);
    n_geraete_mitschnitt_json(K, &j, 0, 0);
    PRUEFE(strstr(j.p, "\"eintraege\":[]") && strstr(j.p, "\"bytes_gesamt\":0") && strstr(j.p, "\"naechste\":1"));
    nj_frei(&j);
}

static size_t probe_kodieren(const ng_mini_lage_t *l, uint8_t *aus, size_t max)
{
    (void)l;
    for (size_t i = 0; i < max; i++) aus[i] = 0xA5;
    return max + 10;   // meldet zu viel: wird begrenzt
}

static void test_mini(void)
{
    uint8_t puf[8] = {0};
    ng_mini_lage_t l = {0};
    // Kein Protokoll: nie ein Byte
    PRUEFE(ng_mini_ausgabe(NULL, &l, puf, sizeof puf) == 0 && puf[0] == 0);
    const ng_mini_protokoll_t leer = {"leer", NULL};
    PRUEFE(ng_mini_ausgabe(&leer, &l, puf, sizeof puf) == 0);
    // Austauschbar: ein Probe-Protokoll liefert Bytes, begrenzt auf den Puffer
    const ng_mini_protokoll_t probe = {"probe", probe_kodieren};
    PRUEFE(ng_mini_ausgabe(&probe, &l, puf, sizeof puf) == sizeof puf && puf[7] == 0xA5);
    // Im Kern: mini.protokoll = keins → mini_n bleibt 0, auch nach vielen Schritten
    n_geraete_zuruecksetzen();
    ng_aus_t a;
    int64_t ms = 900000;
    for (int i = 0; i < 100; i++, ms += 20) {
        status_setzen(RR_Z_BEREIT, 3000, true, ms);
        n_geraete_schritt(K, ms, true, &a);
        PRUEFE(a.mini_n == 0);
    }
}

static void test_regeln(void)
{
    // Alle neuen Regeln gibt es im Vertrag mit Grenzen und Standardwerten
    static const struct {
        const char *id;
        double standard;
        double lo, hi;
    } ZAHL[] = {{"licht.rot", 255, 0, 255},          {"licht.gruen", 170, 0, 255},      {"licht.blau", 80, 0, 255},
                {"licht.helligkeit_tag", 60, 1, 100}, {"licht.helligkeit_nacht", 10, 0, 100}, {"licht.bezug_plus", 30, 0, 100},
                {"licht.anzahl", 25, 1, 25},          {"summer.lautstaerke", 30, 0, 100}, {"summer.lautstaerke_nacht", 0, 0, 100},
                {"mini.baud", 115200, 1200, 921600},  {"mini.helligkeit_tag", 100, 0, 100}, {"mini.helligkeit_nacht", 30, 0, 100}};
    for (size_t i = 0; i < sizeof ZAHL / sizeof ZAHL[0]; i++) {
        int idx = -1;
        for (int n = 0; n < K->v.n_regeln; n++)
            if (strcmp(K->v.regeln[n].id, ZAHL[i].id) == 0) idx = n;
        PRUEFE(idx >= 0);
        if (idx < 0) continue;
        const nv_regel_t *r = &K->v.regeln[idx];
        PRUEFE(r->art == NR_ZAHL && r->hat_bereich && r->lo == ZAHL[i].lo && r->hi == ZAHL[i].hi && r->standard_z == ZAHL[i].standard);
    }
    static const char *const TEXT[] = {"licht.modus",    "summer.modus",      "summer.bereit",    "summer.ziel_erreicht", "summer.bezug_ende",
                                       "summer.fehler",  "summer.erinnerung", "summer.taste",     "mini.protokoll",       "mini.mitschnitt"};
    for (size_t i = 0; i < sizeof TEXT / sizeof TEXT[0]; i++) {
        int idx = -1;
        for (int n = 0; n < K->v.n_regeln; n++)
            if (strcmp(K->v.regeln[n].id, TEXT[i]) == 0) idx = n;
        PRUEFE(idx >= 0 && K->v.regeln[idx].art == NR_TEXT);
    }
    PRUEFE(strcmp(nk_regel_text(K, "mini.protokoll", "x"), "keins") == 0);
    PRUEFE(strcmp(nk_regel_text(K, "summer.taste", "x"), "aus") == 0);
    PRUEFE(strcmp(nk_regel_text(K, "licht.modus", "x"), "zustand") == 0);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    char *vt = datei(argv[1]);
    if (!vt) return 2;
    n_regel_init(&R, senden, NULL, 0x0100, 10);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    char f[200] = "";
    K = n_kern_neu(vt, strlen(vt), "3", &pf, 1796805720000LL, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        return 2;
    }
    n_kern_regel_anbinden(K, &R);
    test_strom();
    test_farbe();
    test_kern();
    test_maschine();
    test_summer();
    test_mitschnitt();
    test_mini();
    test_regeln();
    printf("geraete_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    n_kern_frei(K);
    free(vt);
    return fehler ? 1 : 0;
}
