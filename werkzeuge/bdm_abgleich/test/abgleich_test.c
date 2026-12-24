// Kern und Dienst des Abgleichs gegen den nachgebildeten Chip. Maßstab ist immer der wahre Takt des Modells, nie die Meldung
// des Abgleichs. Aufruf: abgleich_test [-1] [Fall …]
#include "../kern/abgleich_kern.c"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "abgleich_dienst.h"

static int fehler, gesamt;
static const char *fall = "";
static bool nur_erster;  // für die Gegenproben: beim ersten Fehler aufhören
#define WAHR(x, ...)                                                       \
    do {                                                                   \
        gesamt++;                                                          \
        if (!(x)) {                                                        \
            fehler++;                                                      \
            if (fehler < 40) {                                             \
                printf("  FEHLER %s, Zeile %d: %s  ", fall, __LINE__, #x); \
                printf("" __VA_ARGS__);                                    \
                printf("\n");                                              \
            }                                                              \
            if (nur_erster) exit(1);                                       \
        }                                                                  \
    } while (0)

static ab_t a;
static bdm_befund_t f;
static ab_messung_t m;
static uint8_t rocket[32768];

static void anfang(double hz)
{
    sim_grundwerte();
    E.abgleich = true;
    E.takt_hz = hz;
    E.zittern = 0.0002;
    for (uint32_t i = 0; i < sizeof rocket; i++) rocket[i] = (uint8_t)(i * 7 ^ i >> 5 ^ 0x5A);
    memset(&rocket[0x7F70], 0xFF, 15);
    rocket[0x7F7F] = 0xFC;  // FSEC wie am echten Chip
    memcpy(sim_flash, rocket, sizeof rocket);
}

static ab_ergebnis_t verbinden(void)
{
    E.bruecke = true;
    sim_einschalten();
    ab_start(&a, false);
    E.bruecke = false;
    return ab_verbinden(&a, &f);
}

// Abweichung der gemeldeten Messung vom wahren Takt des Trimmwerts, der wirklich im Chip steht
static double daneben(void)
{
    return fabs(128.0 * BDM_TAKT_HZ * m.n / m.summe / sim_bustakt(sim_trimm()) - 1);
}

static bool unberuehrt(void) { return B.starts == 0 && memcmp(sim_flash, rocket, sizeof rocket) == 0; }

// ------------------------------------------------------------------ Fälle

static void fall_genau(void)
{
    double schlimmste = 0;
    for (double hz = 7.6e6; hz < 9.9e6; hz += 0.13e6)
        for (uint32_t phase = 1; phase <= 3; phase++) {
            anfang(hz);
            E.phase = phase;
            E.trimm_sprung = phase == 2 ? 0.01 : phase == 3 ? -0.01 : 0;
            E.fll_us = phase == 3 ? 700 : 400;
            WAHR(verbinden() == AB_OK && a.trimm == 256 && a.anfang == 256);
            for (uint32_t t = 256; t >= 208; t -= 6) {
                const ab_ergebnis_t e = ab_punkt(&a, t, 64, &m);
                if (e == AB_ZU_SCHNELL) break;
                WAHR(e == AB_OK && a.trimm == t && sim_trimm() == t && m.n == 64);
                WAHR(daneben() < 0.0006, "%.0f Hz, Trimmwert %u: %.4f %%", hz, t, daneben() * 100);
                if (daneben() > schlimmste) schlimmste = daneben();
            }
            WAHR(ab_ende(&a) == AB_OK && a.zustand == AB_Z_FERTIG && sim_trimm() == 256);
            sim_ruhe();
            WAHR(unberuehrt() && sim_verstoesse() == 0);
        }
    printf("  größter Messfehler %.3f %%\n", schlimmste * 100);
}

static void fall_liste(void)
{
    uint32_t erlaubt = 0;
    for (uint32_t adresse = 0; adresse < 0x10000; adresse++)
        for (uint32_t wert = 0; wert < 256; wert++)
            if (schreiben_erlaubt((uint16_t)adresse, (uint8_t)wert)) {
                erlaubt++;
                if (adresse != 0x303A && !(adresse == 0x303B && wert <= 1)) erlaubt += 1000;
            }
    WAHR(erlaubt == 258, "%u", erlaubt);
    anfang(8.456e6);
    WAHR(verbinden() == AB_OK && B.schreibbefehle == 0);
    uint8_t s;
    const uint32_t vorher = B.befehle;
    WAHR(schreibbefehl(&a.b, 0x3026, 0x80, &s) == BDM_VERBOTEN && schreibbefehl(&a.b, 0x303B, 0x20, &s) == BDM_VERBOTEN);
    WAHR(ab_punkt(&a, 512, 8, &m) == AB_VERBOTEN && ab_punkt(&a, 256, 0, &m) == AB_VERBOTEN && ab_punkt(&a, 256, 129, &m) == AB_VERBOTEN);
    WAHR(B.befehle == vorher && a.zustand == AB_Z_BEREIT);
    WAHR(ab_punkt(&a, 256, 128, &m) == AB_OK && B.schreibbefehle == 0);  // schon da: nichts zu schreiben
}

static void fall_zustand(void)
{
    anfang(8.456e6);
    E.bruecke = true;
    sim_einschalten();
    ab_start(&a, false);
    WAHR(ab_punkt(&a, 250, 8, &m) == AB_ZUSTAND && ab_ende(&a) == AB_ZUSTAND);
    WAHR(ab_verbinden(&a, &f) == AB_LEITUNG && a.bdm == BDM_LEITUNG_LOW && a.zustand == AB_Z_HALTEN);  // Brücke steckt noch
    E.bruecke = false;
    WAHR(ab_verbinden(&a, &f) == AB_OK && f.urteil == BDM_GESPERRT && memcmp(a.uuid, E.uuid, 8) == 0 && a.fprot == 0xFF && a.eeprot == 0x87);
    WAHR(ab_verbinden(&a, &f) == AB_ZUSTAND && a.zustand == AB_Z_BEREIT);
    WAHR(ab_punkt(&a, 240, 8, &m) == AB_OK && ab_ende(&a) == AB_OK);
    const uint32_t befehle = B.befehle;
    WAHR(ab_punkt(&a, 250, 8, &m) == AB_ZUSTAND && ab_ende(&a) == AB_ZUSTAND && ab_verbinden(&a, &f) == AB_ZUSTAND && B.befehle == befehle);
    sim_ruhe();
    WAHR(sim_pegel() == 0 && sim_verstoesse() == 0);
    ab_start(&a, true);  // der ESP hat neu gestartet, BKGD war dabei frei
    WAHR(ab_verbinden(&a, &f) == AB_ZUSTAND && ab_punkt(&a, 250, 8, &m) == AB_ZUSTAND);
    anfang(8.456e6);  // auch am offenen Chip
    rocket[0x7F7F] = sim_flash[0x7F7F] = 0xFE;
    WAHR(verbinden() == AB_OK && f.urteil == BDM_OFFEN && ab_punkt(&a, 230, 8, &m) == AB_OK && ab_ende(&a) == AB_OK && unberuehrt());
    anfang(8.456e6);  // ohne Brücke eingeschaltet: Die Originalsoftware läuft
    E.bruecke = false;
    sim_einschalten();
    ab_start(&a, false);
    WAHR(ab_verbinden(&a, &f) != AB_OK && B.schreibbefehle == 0 && a.zustand == AB_Z_FEHLER);
}

static void fall_startwert(void)
{
    static const uint8_t FALSCH[][4] = {{0x44, 0x20, 0x80, 0}, {0x00, 0x20, 0x80, 0}, {0x04, 0x00, 0x80, 0}, {0x04, 0x40, 0x80, 0}, {0x04, 0x20, 0x80, 0x80}, {0x04, 0x20, 0x80, 0x20}};
    for (uint32_t i = 0; i < sizeof FALSCH / sizeof FALSCH[0]; i++) {
        anfang(8.456e6);
        E.start_c1 = FALSCH[i][0];
        E.start_c2 = FALSCH[i][1];
        E.start_c3 = FALSCH[i][2];
        E.start_c4 = FALSCH[i][3];
        WAHR(verbinden() == AB_STARTWERT && a.zustand == AB_Z_FEHLER && B.schreibbefehle == 0, "%u", i);
    }
    anfang(8.456e6);  // ein anderer Trimmwert ist erlaubt und kommt am Ende zurück
    E.start_c3 = 0x93;
    E.start_c4 = 1;
    WAHR(verbinden() == AB_OK && a.trimm == 0x127 && ab_punkt(&a, 0x101, 16, &m) == AB_OK && daneben() < 0.001 && ab_ende(&a) == AB_OK && sim_trimm() == 0x127);
}

static void fall_schnell(void)
{
    for (double hz = 8.0e6; hz < 9.9e6; hz += 0.3e6) {
        anfang(hz);
        WAHR(verbinden() == AB_OK);
        WAHR(ab_punkt(&a, 0, 8, &m) == AB_ZU_SCHNELL && a.zustand == AB_Z_BEREIT);
        WAHR(B.dco_max > 19.9e6 && B.dco_max < 20.5e6, "%.0f", B.dco_max);  // höchstens ein Schritt darüber
        WAHR(sim_trimm() == a.trimm && 2 * sim_bustakt(sim_trimm()) < 20.05e6, "%u %u", sim_trimm(), a.trimm);
        const ab_ergebnis_t e = ab_punkt(&a, a.trimm, 128, &m);
        WAHR(e == AB_OK && daneben() < 0.0006, "%.0f Hz: %d, %.3f %%", hz, e, daneben() * 100);
        const ab_ergebnis_t z = ab_ende(&a);
        WAHR(z == AB_OK && sim_trimm() == 256, "%.0f Hz: %d", hz, z);
    }
    anfang(8.456e6);  // langsamer geht bis 4 MHz, das ist die Grenze der Bitebene
    E.trimm_schritt = 0.02;
    WAHR(verbinden() == AB_OK && ab_punkt(&a, 511, 8, &m) == AB_LEITUNG && a.bdm == BDM_TAKT_BEREICH && a.zustand == AB_Z_FEHLER);
}

static void fall_lock(void)
{
    anfang(8.456e6);
    E.kein_lock = true;
    WAHR(verbinden() == AB_OK && ab_punkt(&a, 250, 8, &m) == AB_KEIN_LOCK && a.zustand == AB_Z_FEHLER);
    anfang(8.456e6);  // rastet spät ein, aber noch
    E.fll_us = 1500;
    WAHR(verbinden() == AB_OK && ab_punkt(&a, 250, 64, &m) == AB_OK && daneben() < 0.001);
}

// Verbinden, zwei Punkte, Ende. Was als gut gemeldet wird, muss auch stimmen
static void ganz(bool verstoss_erlaubt, const char *was, uint32_t n, uint32_t k)
{
    ab_ergebnis_t e = verbinden();
    for (uint32_t t = 255; t >= 240 && e == AB_OK; t -= 15) {
        e = ab_punkt(&a, t, 16, &m);
        if (e == AB_OK) WAHR(sim_trimm() == t && daneben() < 0.0015, "%s %u/%u: Trimmwert %u statt %u, %.3f %%", was, n, k, sim_trimm(), t, daneben() * 100);
    }
    if (e == AB_OK) e = ab_ende(&a);
    if (e == AB_OK) WAHR(sim_trimm() == 256 && a.zustand == AB_Z_FERTIG, "%s %u/%u", was, n, k);
    else WAHR(a.zustand == AB_Z_FEHLER || (e == AB_LEITUNG && a.bdm == BDM_LEITUNG_LOW), "%s %u/%u: Ergebnis %d", was, n, k, e);
    sim_ruhe();
    WAHR(unberuehrt() && (verstoss_erlaubt || sim_verstoesse() == 0), "%s %u/%u: Verstoß", was, n, k);
}

static void fall_leitung(void)
{
    anfang(8.456e6);
    ganz(false, "ohne", 0, 0);
    const uint32_t befehle = B.befehle + B.syncs;
    uint32_t gut = 0;
    for (uint32_t n = 1; n <= befehle; n++)
        for (uint32_t k = 0; k < 3; k++) {
            anfang(8.456e6);
            E.stoer_befehl = n;
            E.stoer_flanke = 1 + (n * 5 + k * 13) % 40;
            E.stoer_anzahl = 1 + k * 2;
            E.stoer_dauer = k == 2 ? 40 : 12;
            ganz(false, "Störung", n, k);
            gut += a.zustand == AB_Z_FERTIG;
        }
    WAHR(gut * 10 > befehle * 3 * 7, "nur %u von %u gut", gut, befehle * 3);
    anfang(8.456e6);
    ganz(false, "ohne", 0, 0);
    const uint32_t syncs = B.syncs;
    gut = 0;
    for (uint32_t n = 1; n <= syncs; n++) {
        anfang(8.456e6);
        E.sync_falsch = n;
        ganz(false, "SYNC falsch", n, 0);
        gut += a.zustand == AB_Z_FERTIG;
    }
    WAHR(gut >= syncs - BDM_SYNC_ANZAHL && syncs > 40, "nur %u von %u gut", gut, syncs);  // beim Verbinden bricht er ab
    anfang(8.456e6);
    E.sync_falsch = 20;
    E.anzahl = 1000;
    E.zittern = 0.03;  // dauernd unruhig: nie als gut melden
    WAHR(verbinden() != AB_OK || (ab_punkt(&a, 250, 64, &m) == AB_LEITUNG && a.bdm == BDM_SYNC_SCHWANKT && a.zustand == AB_Z_FEHLER));
}

static void fall_kippen(void)
{
    anfang(8.456e6);
    ganz(false, "ohne", 0, 0);
    const uint32_t schreib = B.schreibbefehle;
    WAHR(schreib >= 10, "%u", schreib);
    uint32_t gut = 0;
    for (uint32_t n = 1; n <= schreib; n++)
        for (uint32_t bit = 0; bit < 24; bit++) {
            anfang(8.456e6);
            E.kipp_nr = n;
            if (bit < 8) E.kipp_wert = 1u << bit;
            else E.kipp_adresse = 1u << (bit - 8);
            ganz(true, "Kippen", n, bit);
            gut += a.zustand == AB_Z_FERTIG;
        }
    WAHR(gut * 10 > schreib * 24 * 8, "nur %u von %u gut", gut, schreib * 24);
    anfang(8.456e6);  // dauerhaft verdreht: nie als gut melden
    E.kipp_nr = 1;
    E.kipp_wert = 4;
    E.anzahl = 1000;
    WAHR(verbinden() == AB_OK && ab_punkt(&a, 250, 8, &m) == AB_RUECKLESEN && a.zustand == AB_Z_FEHLER);
}

static ab_dienst_t d;
static unsigned nr;

static const char *frage_mit(unsigned n, const char *kennung, const char *befehl)
{
    char text[200], zeile[220];
    snprintf(text, sizeof text, ":%u %s %s", n, kennung, befehl);
    snprintf(zeile, sizeof zeile, "%s*%04X", text, (unsigned)bdm_crc(text, strlen(text)));
    return ab_dienst_zeile(&d, zeile);
}

static bool frage(const char *befehl, const char *erwartet)
{
    const char *antwort = frage_mit(++nr, "0000ABCD", befehl);
    const bool gut = antwort && strstr(antwort, erwartet);
    if (!gut) printf("  %s → %s\n", befehl, antwort ? antwort : "nichts");
    return gut;
}

static void fall_dienst(void)
{
    anfang(8.456e6);
    sim_einschalten();
    ab_dienst_start(&d, 0xABCD, "mac=00 takt=160", false);
    WAHR(frage("HALLO", " 0000ABCD OK version=T1 zustand=HALTEN startpegel=0 mac=00 takt=160*"));
    WAHR(frage("PUNKT 250 8", " ZUSTAND bdm=OK trimm=0 ") && frage("ENDE", " ZUSTAND "));
    WAHR(frage("LEITUNG", " OK pulldown="));
    WAHR(frage("VERBINDEN", " LEITUNG bdm=LEITUNG_LOW "));
    E.bruecke = false;
    WAHR(frage("VERBINDEN", " OK bdm=OK urteil=GESPERRT ") && strstr(d.antwort, " ics=0420800050 fprot=FF eeprot=87 uuid=1122334455667788 trimm=256*"));
    WAHR(frage("PUNKT 250 128", " OK bdm=OK trimm=250 wiederholt=0 n=128 summe="));
    const uint32_t befehle = B.befehle;
    char gemerkt[BDM_ANTWORT_MAX];
    snprintf(gemerkt, sizeof gemerkt, "%s", d.antwort);
    WAHR(strcmp(frage_mit(nr, "0000ABCD", "PUNKT 250 128"), gemerkt) == 0 && B.befehle == befehle);
    static const char *const SCHLECHT[] = {"PUNKT 512 8", "PUNKT 250 129", "PUNKT 250 0", "PUNKT 250", "PUNKT 250 ", "PUNKT  250 8", "PUNKT -1 8",
                                           "PUNKT 250 8 1", "PUNKT 250x 8", "PUNKT 4294967546 8", "PUNKT 250 8x"};
    for (uint32_t i = 0; i < sizeof SCHLECHT / sizeof SCHLECHT[0]; i++) WAHR(frage(SCHLECHT[i], " VERBOTEN "));
    static const char *const FREMD[] = {"BLOCK F 0000 8", "REGISTER", "ABSCHLUSS", "LOESCHEN 1", "SEKTOR 8000", "SCHREIBEN 303A 80", "punkt 1 1", ""};
    for (uint32_t i = 0; i < sizeof FREMD / sizeof FREMD[0]; i++) WAHR(frage(FREMD[i], " UNBEKANNT*"));
    WAHR(B.befehle == befehle);
    WAHR(strstr(frage_mit(++nr, "0000ABCE", "ENDE"), " NEUSTART*") != NULL);
    WAHR(strstr(ab_dienst_zeile(&d, ":1 0000ABCD ENDE*0000"), " PRUEFSUMME*") != NULL && ab_dienst_zeile(&d, "ENDE") == NULL && ab_dienst_zeile(&d, "") == NULL);
    WAHR(sim_trimm() == 250 && frage("ENDE", " OK bdm=OK trimm=256 ") && sim_trimm() == 256);
    WAHR(frage("HALLO", " zustand=FERTIG ") && sim_verstoesse() == 0);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*f)(void); } FAELLE[] = {
        {"genau", fall_genau},     {"liste", fall_liste}, {"zustand", fall_zustand}, {"startwert", fall_startwert}, {"schnell", fall_schnell},
        {"lock", fall_lock}, {"leitung", fall_leitung}, {"kippen", fall_kippen}, {"dienst", fall_dienst},
    };
    int k = 1, faelle = 0;
    if (argc > 1 && strcmp(argv[1], "-1") == 0) {
        nur_erster = true;
        k = 2;
    }
    for (uint32_t i = 0; i < sizeof FAELLE / sizeof FAELLE[0]; i++) {
        bool dran = argc <= k;
        for (int j = k; j < argc; j++) dran |= strcmp(argv[j], FAELLE[i].name) == 0;
        if (!dran) continue;
        faelle++;
        fall = FAELLE[i].name;
        const int vorher = fehler;
        FAELLE[i].f();
        printf("%s %s\n", fehler == vorher ? "gut " : "ROT ", fall);
    }
    printf("%d Fälle, %d Prüfungen, %d Fehler\n", faelle, gesamt, fehler);
    return fehler || !faelle ? 1 : 0;
}
