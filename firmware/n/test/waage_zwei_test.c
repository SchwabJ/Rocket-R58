// Host-Test: zweite Waage für das Kaffeemehl (n_waage_zwei.c), dazu die Verbindungslogik n_waage_ws.c, wie main/waage_zwei.c sie nutzt
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "n_waage_zwei.h"

static int fehler, pruefungen;
#define PRUEFE(x, ...)                                          \
    do {                                                        \
        pruefungen++;                                           \
        if (!(x)) {                                             \
            fehler++;                                           \
            printf("FEHLER %s:%d: %s ", __FILE__, __LINE__, #x); \
            printf("" __VA_ARGS__);                             \
            printf("\n");                                       \
        }                                                       \
    } while (0)

static const nwk_maschine_t BEREIT = {.bekannt = true, .aus_nach_min = 2};

static void gewicht(nwz_t *z, int64_t ms, int32_t cg)
{
    const nww_meldung_t q = {.art = NWW_GEWICHT, .ms = ms, .probe = {.cg = cg, .ok = true}};
    nwz_meldung(z, &q);
}

static void wann(void)
{
    nwz_t z = {0};
    PRUEFE(!nwz_gebraucht(&z, 0, &BEREIT) && !nwz_gebraucht(&z, 1000, &BEREIT), "ohne offenes Blatt nie");
    nwz_wiegen(&z, 1000);
    PRUEFE(nwz_gebraucht(&z, 1000, &BEREIT) && nwz_gebraucht(&z, 1000 + NWZ_WIEGEN_MS - 1, &BEREIT));
    PRUEFE(!nwz_gebraucht(&z, 1000 + NWZ_WIEGEN_MS, &BEREIT), "Browser weg: läuft von selbst ab");
    nwz_wiegen(&z, 5000);
    PRUEFE(nwz_gebraucht(&z, 5000 + NWZ_WIEGEN_MS - 1, &BEREIT), "verlängert");
    nwk_maschine_t m = BEREIT;
    m.hebel = true;
    PRUEFE(!nwz_gebraucht(&z, 5000, &m), "Hebel hoch");
    m = BEREIT, m.bezug = true;
    PRUEFE(!nwz_gebraucht(&z, 5000, &m), "Bezug");
    m = BEREIT, m.misst = true;
    PRUEFE(!nwz_gebraucht(&z, 5000, &m), "tropft noch nach");
    m = BEREIT, m.standby = true;
    PRUEFE(!nwz_gebraucht(&z, 5000, &m), "Standby");
    m = BEREIT, m.bekannt = false;
    PRUEFE(!nwz_gebraucht(&z, 5000, &m), "Hauptplatine weg: Es könnte ein Bezug laufen");
}

static void werte(void)
{
    nwz_t z = {0};
    int32_t cg = -1;
    PRUEFE(!nwz_brutto(&z, 0, &cg) && !nwz_ruhig(&z, 0));
    // Siebträger wird abgestellt: schwankt, dann steht er
    static const int32_t AN[] = {0, 21000, 47800, 46100, 45130, 45020};
    int64_t t = 1000;
    for (size_t i = 0; i < sizeof AN / sizeof *AN; i++, t += 250) {
        gewicht(&z, t, AN[i]);
        PRUEFE(nwz_brutto(&z, t, &cg) && cg == AN[i]);
        PRUEFE(!nwz_ruhig(&z, t), "%d", (int)AN[i]);
    }
    for (int i = 0; i < 5; i++, t += 250) gewicht(&z, t, 45000 + 10 * (i & 1));
    PRUEFE(nwz_ruhig(&z, t - 250), "Zappeln um 0,1 g zählt als ruhig");
    PRUEFE(nwz_ruhig(&z, t) && !nwz_ruhig(&z, t + 3000) && !nwz_brutto(&z, t + 3000, &cg), "alte Werte zählen nicht");
    // Ein einzelner Wert reicht nie, auch wenn er lange her ist
    nwz_leeren(&z);
    PRUEFE(!nwz_brutto(&z, t, &cg));
    gewicht(&z, t, 45000);
    PRUEFE(!nwz_ruhig(&z, t) && !nwz_ruhig(&z, t + 1200));
    // Langsames Kriechen (jemand mahlt hinein) ist nicht ruhig
    nwz_leeren(&z);
    for (int i = 0; i < 40; i++, t += 100) gewicht(&z, t, 45000 + i * 5);
    PRUEFE(!nwz_ruhig(&z, t - 100), "0,5 g je Sekunde");
    // Dichte Werte (10 je Sekunde) füllen den Ring, die Sekunde passt trotzdem hinein
    for (int i = 0; i < 60; i++, t += 100) gewicht(&z, t, 46830);
    PRUEFE(nwz_ruhig(&z, t - 100));
    // Ausgeschaltet: kein Gewicht mehr, eingeschaltet geht es weiter
    const nww_meldung_t weg = {.art = NWW_GEWICHT, .ms = t, .probe = {.ok = false, .grund = NWG_G_AUS}};
    nwz_meldung(&z, &weg);
    PRUEFE(z.aus && !nwz_brutto(&z, t, &cg) && !nwz_ruhig(&z, t));
    gewicht(&z, t + 250, 100);
    PRUEFE(!z.aus && nwz_brutto(&z, t + 250, &cg) && cg == 100);
    // Tara verwirft alles davor
    const nww_meldung_t tara = {.art = NWW_TARA, .ms = t + 300};
    nwz_meldung(&z, &tara);
    PRUEFE(!nwz_brutto(&z, t + 300, &cg));
}

static void netto(void)
{
    nwz_t z = {0};
    PRUEFE(nwz_netto(&z, 1830) == 1830, "ohne Leergewicht: tariert oder im Becher gewogen");
    z.leer_cg = 45000;
    PRUEFE(nwz_netto(&z, 46830) == 1830 && nwz_netto(&z, 45000) == 0 && nwz_netto(&z, 44950) == -50);
    PRUEFE(nwz_netto(&z, 1830) == 1830, "Siebträger tariert, obwohl ein Leergewicht gespeichert ist");
    PRUEFE(nwz_netto(&z, 0) == 0 && nwz_netto(&z, -45000) == -45000);
    // Leergewicht von Hand: Siebträger 410 g, zusammen 428,5 g
    PRUEFE(nwz_leer_von_hand(410, &z.leer_cg) && z.leer_cg == 41000 && nwz_netto(&z, 42850) == 1850);
    PRUEFE(!nwz_leer_von_hand(20, &z.leer_cg) && !nwz_leer_von_hand(2000.1, &z.leer_cg) && !nwz_leer_von_hand(NAN, &z.leer_cg) && z.leer_cg == 41000);
}

// Der Hebel schaltet die zweite Waage nie: Sie bekommt nww_maschine() nicht. Was sie von selbst hört, sind Handschlag, Lebenszeichen und „info“
static uint32_t zufall(void) { return 7; }
static bool enthaelt(const nww_t *w, const char *t)
{
    // Nutzlast ist maskiert: jeden Rahmen auspacken
    for (uint16_t i = 0; i + 6 <= w->aus_n;) {
        const uint8_t n = w->aus[i + 1] & 0x7F, *k = &w->aus[i + 2];
        char s[126] = {0};
        for (uint8_t j = 0; j < n && i + 6 + j < w->aus_n; j++) s[j] = (char)(w->aus[i + 6 + j] ^ k[j % 4]);
        if (!strcmp(s, t)) return true;
        i = (uint16_t)(i + 6 + n);
    }
    return false;
}

static void rahmen_rein(nww_t *w, int64_t ms, const char *t)
{
    uint8_t r[130] = {0x81, (uint8_t)strlen(t)};
    memcpy(r + 2, t, strlen(t));
    PRUEFE(nww_rein(w, ms, r, strlen(t) + 2));
}

static void befehle(void)
{
    nww_t w;
    memset(&w, 0, sizeof w);
    nww_init(&w, zufall);
    nww_neue_waage(&w, NWW_FORM_UNBEKANNT);
    nww_verbunden(&w, 0, "192.0.2.7");
    nww_gesendet(&w, w.aus_n);
    w.offen = true;                   // der Handschlag selbst steckt in waage_ws_test.c
    int64_t t = 100;
    rahmen_rein(&w, t, "{\"grams\":451.2,\"ms\":10,\"nr\":1,\"ok\":true}");
    bool info = false;
    for (int i = 0; i < 600; i++, t += 250) {   // 2,5 min: länger als jede Frist nach dem Bezug
        char s[80];
        snprintf(s, sizeof s, "{\"grams\":451.2,\"ms\":%d,\"nr\":%d,\"ok\":true}", 260 + i * 250, 2 + i);
        rahmen_rein(&w, t, s);
        PRUEFE(nww_takt(&w, t));
        info = info || enthaelt(&w, "info");
        PRUEFE(!enthaelt(&w, "an") && !enthaelt(&w, "aus") && !enthaelt(&w, "tare"), "ungefragt geschaltet, %d", i);
        nww_gesendet(&w, w.aus_n);
        nww_meldung_t q;
        while (nww_meldung(&w, &q)) {}
    }
    PRUEFE(info, "der Aufbau des Tests erkennt Befehle");
    // „Einschalten“ in der App geht hinaus, danach folgt kein „aus“ von selbst
    w.wunsch = NWW_W_AN;
    PRUEFE(nww_takt(&w, t) && enthaelt(&w, "an"));
    nww_gesendet(&w, w.aus_n);
    for (int i = 0; i < 600; i++) {
        t += 250;
        char s[80];
        snprintf(s, sizeof s, "{\"grams\":0.0,\"ms\":%d,\"nr\":%d,\"ok\":true}", 200000 + i * 250, 700 + i);
        rahmen_rein(&w, t, s);
        PRUEFE(nww_takt(&w, t) && !enthaelt(&w, "aus"));
        nww_gesendet(&w, w.aus_n);
    }
}

int main(void)
{
    wann();
    werte();
    netto();
    befehle();
    printf("waage_zwei_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler != 0;
}
