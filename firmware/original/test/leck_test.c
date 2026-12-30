// Lecksensor und Tanksonde am selben Eingang (or_ein.sonde[1]): F14 bei Festwasser, F19 im Tankbetrieb, dazu das Abbild der Einstellung
#include "sim.h"

static int geprueft, fehler;
#define PRUEF(b) (geprueft++, (b) ? (void)0 : (fehler++, (void)printf("FEHLER Zeile %d: %s\n", __LINE__, #b)))
#define PRUEF_GL(a, b) do { long a_ = (long)(a), b_ = (long)(b); geprueft++; if (a_ != b_) { fehler++; printf("FEHLER Zeile %d: %s = %ld statt %ld\n", __LINE__, #a, a_, b_); } } while (0)

#define F14 (1u << RR_F_LECK)
#define F19 (1u << RR_F_WASSERMANGEL)
#define LASTEN (S.aus & OR_A_LASTEN)

static void start(int quelle, int leck, int tank)
{
    sim_neu(96, 123, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    if (quelle) ee_einst(RR_E_WASSERQUELLE, 1);
    if (leck) ee_einst(RR_E_LECK_AN, 1);
    S.tank = tank;
    sim_start(1);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 120));
    sim(3);
    PRUEF(!or_verriegelt && !S.inv);
}

// Nass: nach wenigen Sekunden alles aus und verriegelt, gleich was gerade läuft. Quittieren geht erst wieder trocken
static void test_leck(void)
{
    static const char *const was[] = {"Bereit", "Bezug", "Füllen", "Standby", "Aufheizen"};
    for (int art = 0; art < 5; art++) {
        printf("Lecksensor: nass in %s\n", was[art]);
        start(0, 1, RR_S_TROCKEN);
        if (art == 1) S.m.hebel = true;
        if (art == 2) S.sonde_zwang = RR_S_TROCKEN;
        if (art == 3) PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
        if (art == 4) PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9900), RR_OK);
        if (art == 2) PRUEF(SIM_BIS(S.aus & OR_A_EV_C, 10));
        else sim(5);
        PRUEF_GL(LASTEN != 0, art == 1 || art == 2 || art == 4);
        PRUEF(S.st.leck == RR_S_TROCKEN && S.st.sonde_tank == RR_S_AUS);
        S.tank = RR_S_NASS;
        sim(2);
        PRUEF(!or_verriegelt);
        PRUEF(SIM_BIS(verriegelt(RR_F_LECK), 3));
        sim(.3);
        PRUEF(!LASTEN && !or_bezug && !or_fuellt && or_zustand == RR_Z_FEHLER && S.st.leck == RR_S_NASS);
        PRUEF_GL(ereignisse(RR_EV_FEHLER), 1);
        PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_LECK), RR_URSACHE_BESTEHT);
        PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_URSACHE_BESTEHT);
        PRUEF_GL(befehl(RR_B_EIN, 0), RR_FEHLER_AKTIV);
        S.tank = RR_S_UNBEKANNT;                                 // ausgefallen ist nicht trocken
        sim(5);
        PRUEF(verriegelt(RR_F_LECK) && !LASTEN);
        PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_LECK), RR_URSACHE_BESTEHT);
        S.tank = RR_S_TROCKEN;
        sim(5);
        PRUEF(verriegelt(RR_F_LECK) && !LASTEN && S.st.leck == RR_S_TROCKEN);   // von selbst geht nichts wieder an
        S.m.hebel = false;
        S.sonde_zwang = -1;
        PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_LECK), RR_OK);
        sim(1);
        PRUEF(!or_verriegelt && or_zustand == RR_Z_STANDBY && !LASTEN);
        PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 120));
        PRUEF(!or_verriegelt && !S.inv && !S.rahmen_falsch);
    }
}

// Ein Spritzer, ein Aussetzer oder ein flackernder Eingang melden nichts, offen (trocken) und ausgefallen auch nicht
static void test_kein_leck(void)
{
    printf("Lecksensor: Spritzer, Flackern, Ausfall\n");
    start(0, 1, RR_S_TROCKEN);
    for (int n = 0; n < 20; n++) {
        S.tank = RR_S_NASS;
        sim(2);
        S.tank = RR_S_TROCKEN;
        sim(.6);
    }
    for (int n = 0; n < 200; n++) {
        S.tank = n & 1 ? RR_S_NASS : RR_S_TROCKEN;
        sim(.1);
    }
    S.tank = RR_S_UNBEKANNT;
    sim(30);
    PRUEF(!or_verriegelt && !(or_aktiv & (F14 | F19)) && or_zustand == RR_Z_BEREIT && S.st.leck == RR_S_UNBEKANNT);
    S.m.hebel = true;
    sim(5);
    PRUEF(or_bezug && (S.aus & OR_A_PUMPE));
    PRUEF(!S.inv);
}

// Sensor aus: Der Eingang ändert nichts am Verhalten, Takt für Takt
static void test_aus(void)
{
    printf("Lecksensor aus: Der Eingang ist ohne Wirkung\n");
    static uint8_t spur[2][12000];
    for (int lauf = 0; lauf < 2; lauf++) {
        start(0, 0, RR_S_UNBEKANNT);
        for (int i = 0; i < 12000; i++) {
            if (lauf) S.tank = i / 700 % 3;
            S.m.hebel = i / 1500 % 3 == 1;
            sim_schritt();
            spur[lauf][i] = S.aus;
        }
        PRUEF(!or_verriegelt && S.st.leck == RR_S_AUS && S.st.sonde_tank == RR_S_AUS && !or_tank_an);
    }
    PRUEF(!memcmp(spur[0], spur[1], sizeof spur[0]));
}

// Tankbetrieb: der Eingang ist die Tanksonde, der Schalter des Lecksensors ohne Wirkung
static void test_tank(void)
{
    printf("Tankbetrieb: F19 statt F14\n");
    for (int leck = 0; leck < 2; leck++) {
        start(1, leck, RR_S_NASS);
        sim(20);
        PRUEF(!or_verriegelt && !(or_aktiv & F19) && S.st.sonde_tank == RR_S_NASS && S.st.leck == RR_S_AUS && or_tank_an);
        S.m.hebel = true;
        sim(5);
        PRUEF((S.aus & OR_A_PUMPE) && (S.aus & OR_A_EV_TAN));
        S.tank = RR_S_TROCKEN;
        sim(1);
        PRUEF(!(S.aus & (OR_A_PUMPE | OR_A_EV_TAN)) && (or_aktiv & F19) && !or_verriegelt && S.st.sonde_tank == RR_S_TROCKEN);
        S.m.hebel = false;
        sim(1);
        S.tank = RR_S_NASS;
        sim(1);
        PRUEF(!(or_aktiv & F19));
        S.tank = RR_S_UNBEKANNT;
        sim(4);
        PRUEF((or_aktiv & F19) && !or_verriegelt);
        PRUEF(!S.inv);
    }
}

// Umschalten: nur im Standby (die Wasserquelle auch in Betrieb). Die Zeit zählt danach neu, und ein nasser Tank wird beim Wechsel auf
// Festwasser erst nach der vollen Zeit zum Leck
static void test_umschalten(void)
{
    printf("Lecksensor: Umschalten und Speichern\n");
    start(0, 0, RR_S_NASS);
    PRUEF_GL(einst(RR_E_LECK_AN, 1), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    PRUEF_GL(einst(RR_E_LECK_AN, 2), RR_GRENZE);
    S.tank = RR_S_TROCKEN;
    PRUEF_GL(einst(RR_E_LECK_AN, 1), RR_OK);
    sim(80);
    PRUEF(or_tank_an && !or_verriegelt);
    sim_start(1);
    sim(5);
    PRUEF(einst_lesen(RR_E_LECK_AN) && S.ew.wert == 1);
    PRUEF_GL(einst(RR_E_WASSERQUELLE, 1), RR_OK);
    S.tank = RR_S_NASS;
    sim(20);
    PRUEF(!or_verriegelt && !(or_aktiv & F19));
    PRUEF_GL(einst(RR_E_WASSERQUELLE, 0), RR_OK);
    sim(2);
    PRUEF(!or_verriegelt);
    PRUEF(SIM_BIS(verriegelt(RR_F_LECK), 3));
    PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_URSACHE_BESTEHT);
    PRUEF_GL(einst(RR_E_LECK_AN, 0), RR_OK);                     // ein defekter Sensor sperrt die Maschine nicht für immer: Ausschalten ist der Ausweg
    sim(1);
    PRUEF(verriegelt(RR_F_LECK) && !LASTEN);                     // von selbst geht dadurch nichts an
    PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_OK);
    sim(1);
    PRUEF(or_zustand == RR_Z_STANDBY && !LASTEN);
    PRUEF_GL(einst(RR_E_LECK_AN, 1), RR_OK);                     // noch nass: wieder F14
    PRUEF(SIM_BIS(verriegelt(RR_F_LECK), 6));
    S.tank = RR_S_TROCKEN;
    sim(1);
    PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_OK);
    PRUEF_GL(befehl(RR_B_WERKSEINSTELLUNG, (int32_t)RR_WERK_MAGIE), RR_OK);
    sim(1);
    PRUEF(einst_lesen(RR_E_LECK_AN) && S.ew.wert == 0 && !or_tank_an);
    PRUEF(!S.inv);
}

// Dieses Abbild hat die Fassung 1.18 geschrieben: beide Kopien, die zweite mit Wassertank
static const char ABBILD_118[] =
    "52030500983a00002c01000060ea0000e02e0000c8000000409c00001c250c30010000005a00d00778000000000000001e00e803d0077800f00068011e000100"
    "c02b90334a01a0000000020064001cdf0100a00fb80ba6e4ffffffffffffffff"
    "52030600983a00002c01000060ea0000e02e0000c8000000409c00001c250c30010000005a00d00778000000000001001e00e803d0077800f00068011e000100"
    "c02b90334a01a000000002006400ffb50100a00fb80ba6e4ffffffffffffffff";
#define ALT 88                     // so viele Byte je Kopie kennt 1.19
static uint16_t wort(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void test_abbild(void)
{
    printf("Lecksensor im EEPROM: Abbilder von 1.18, 1.19 und 1.20\n");
    uint8_t alt[192];
    for (int i = 0; i < 192; i++) sscanf(ABBILD_118 + 2 * i, "%2hhx", &alt[i]);
    // Dahinter leer, Nullen, Reste, oder ein Abbild von 1.20 (Zweig bruehgruppe): Dort liegt an derselben Stelle „elektrische Brühgruppe“
    for (int rest = 0; rest < 5; rest++) {
        sim_neu(20, 20, 1.4);
        memcpy(S.ee, alt, 192);
        for (int k = 0; k < 192; k += 96) {
            uint16_t p = rest == 2 ? 0xFFFE : rest == 3 ? 0xFF5A : (uint16_t)~(wort(alt + k + 78) + wort(alt + k + 86) + 1);
            if (rest == 1) memset(S.ee + k + ALT, 0, 8);
            if (rest >= 2) S.ee[k + ALT] = 1, S.ee[k + ALT + 1] = 0, S.ee[k + ALT + 2] = (uint8_t)p, S.ee[k + ALT + 3] = (uint8_t)(p >> 8);
        }
        sim_start(1);
        sim(1);
        PRUEF(!or_verriegelt && or_einst_crc_ok());
        PRUEF(OR_W(SOLL_KAFFEE) == 9500 && OR_W(SOLL_DAMPF) == 12300 && OR_W(WASSERQUELLE) == 1 && OR_W(KENNLINIE_BELEGT) == 1);
        PRUEF(OR_W(VORBRUEHEN_AN) == 1 && OR_W(VORBRUEHEN_MS) == 4000 && OR_W(VORBRUEHEN_PAUSE) == 3000);
        PRUEF(einst_lesen(RR_E_LECK_AN) && S.ew.wert == 0);
    }
    // Rückweg: Die ersten 88 Byte sind dieselben wie bei 1.18, auch mit Lecksensor
    sim_neu(20, 20, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_SOLL_KAFFEE, 9500);
    ee_einst(RR_E_SOLL_DAMPF, 12300);
    ee_einst(RR_E_VORBRUEHEN_AN, 1);
    ee_einst(RR_E_VORBRUEHEN_MS, 4000);
    ee_einst(RR_E_WASSERQUELLE, 1);
    PRUEF(!memcmp(S.ee, alt, ALT) && !memcmp(S.ee + 96, alt + 96, ALT));
    ee_einst(RR_E_LECK_AN, 1);
    PRUEF(!memcmp(S.ee + 4, alt + 96 + 4, 74) && !memcmp(S.ee + 80, alt + 80, ALT - 80));
    sim_start(1);
    sim(1);
    PRUEF(einst_lesen(RR_E_LECK_AN) && S.ew.wert == 1);
    PRUEF(wort(S.ee + 90) != (uint16_t)~(wort(S.ee + 78) + wort(S.ee + 86) + 1));   // 1.20 liest daraus keine elektrische Brühgruppe
    // 1.19 speichert dazwischen: Kopf bis v_pruef neu, der Rest bleibt stehen. Dann ist der Sensor aus
    memcpy(S.ee, alt, ALT);
    S.ee[2] = 9;                                                 // jüngste Folge, CRC dazu
    uint16_t c = 0xFFFF;
    for (int i = 0; i < 78; i++) c = or_crc16(c, S.ee[i]);
    memcpy(S.ee + 78, &c, 2);
    sim_start(1);
    sim(1);
    PRUEF(!or_verriegelt && OR_W(WASSERQUELLE) == 0 && einst_lesen(RR_E_LECK_AN) && S.ew.wert == 0);
}

// Ein gekipptes Bit im RAM schaltet den Schutz nicht unbemerkt aus
static void test_kipp(void)
{
    start(0, 1, RR_S_TROCKEN);
    or_einst.w[OR_W_LECK_AN] = 0;
    PRUEF(SIM_BIS(verriegelt(RR_F_EINSTELLUNGEN), 15));
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    test_leck();
    test_kein_leck();
    test_aus();
    test_tank();
    test_umschalten();
    test_abbild();
    test_kipp();
    printf("Lecksensor: %d geprüft, %d Fehler\n", geprueft, fehler);
    return fehler != 0;
}
