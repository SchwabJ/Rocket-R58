// Prüfungen der Anzeige am Mainboard (kern/or_anzeige.c), eingebunden von or_test.c. Gegenüber ist die Display-Emulation des ESP
// (n_emul.c). Berührungen kommen wie vom Satz rocket/B_T5: Eine Taste schreibt entweder einen Code
// nach VP 1000, oder das Display wechselt die Seite selbst und schreibt sie nach VP 1001.
#include <time.h>
#include "n_dgus.h"
#include "../../n/components/n_kern/src/n_emul.c"

static struct {
    ne_t *e;
    dgus_parser_t p;
    bool da;                      // angesteckt und gestartet
    uint16_t seite;               // was das Display zeigt
    uint8_t ant[64];
    uint16_t ant_n;
    int ant_takte;                // Antwort kommt nach so vielen Takten
    int verlust;                  // so viele von 1000 Rahmen gehen verloren, je Richtung
    long rahmen, tasten, sprache_n, fremd;
    uint32_t werte_zeit, werte_luecke;    // längster Abstand zweier Werterahmen des Kerns
} D;

static bool vp_erlaubt(uint16_t v)
{
    return v == 0x0082 || v == 0x0083 || v == 0x0084 || v == 0x0085 || (v >= 0x1000 && v <= 0x1002) || (v >= 0x1010 && v <= 0x101E) ||
           (v >= 0x1100 && v <= 0x1123) || (v >= 0x1200 && v <= 0x1204) || (v >= 0x3000 && v <= 0x3FFF);
}

static void anz_rahmen(void *ctx, dgus_art_t art, const uint8_t *f, uint16_t n)
{
    (void)ctx;
    if (art != DGUS_ART_RAHMEN) {
        D.fremd++;
        return;
    }
    D.rahmen++;
    if (D.ant_n) D.fremd++;                               // nie ein zweiter Rahmen, bevor die Antwort da ist
    if (rand() % 1000 < D.verlust) return;
    if (f[3] == 0x82) {
        uint16_t v = (uint16_t)(f[4] << 8 | f[5]), k = (uint16_t)((n - 8) / 2);
        for (uint16_t i = 0; i < k; i++)
            if (!vp_erlaubt((uint16_t)(v + i))) D.fremd++;
        if (v == 0x1100) D.sprache_n++;
        if (v == 0x1010) {
            if (D.werte_zeit && S.jetzt - D.werte_zeit > D.werte_luecke) D.werte_luecke = S.jetzt - D.werte_zeit;
            D.werte_zeit = S.jetzt;
        }
    }
    uint32_t w = D.e->z.seitenwechsel;
    D.ant_n = ne_rahmen(D.e, f, n, S.jetzt, D.ant, sizeof(D.ant));
    if (!D.ant_n) D.fremd++;                              // falsche Prüfsumme oder unbekannter Befehl
    if (D.e->z.seitenwechsel != w) D.seite = D.e->seite;
    D.ant_takte = 2;
    if (rand() % 1000 < D.verlust) D.ant_n = 0;
}

static void anz_geben(uint8_t b)                          // ein Byte vom Kern
{
    if (D.da) dgus_parser_rein(&D.p, b, S.jetzt * 1000);
}
static uint16_t anz_holen(uint8_t *p)                      // was in diesem Takt beim Kern ankommt
{
    uint16_t n = D.ant_n;
    if (!D.da || !n || --D.ant_takte > 0) return 0;
    memcpy(p, D.ant, n);
    D.ant_n = 0;
    return n;
}
static void anz_schritt(void)
{
    uint8_t p[sizeof(D.ant)];
    int16_t b;
    for (int i = 0; i < 115 && (b = or_anz_senden()) >= 0; i++) anz_geben((uint8_t)b);
    uint16_t n = anz_holen(p);
    for (uint16_t i = 0; i < n; i++) or_anz_empfang(p[i]);
}

static void anz_einschalten(void)                         // Display bekommt Strom: alles vergessen, Seite 0
{
    if (!D.e) D.e = ne_neu();
    ne_neu_beginnen(D.e);
    dgus_parser_init(&D.p, anz_rahmen, NULL);
    D.da = true;
    D.seite = 0;
    D.ant_n = 0;
}
static uint16_t vp(uint16_t v) { return ne_wort(D.e, v); }
static void taste(uint16_t code)
{
    ne_wort_setzen(D.e, 0x1000, code);
    D.tasten++;
}
static void blaettern(uint16_t seite)
{
    ne_wort_setzen(D.e, 0x1001, seite);
    D.seite = seite;
}
static bool auf(uint16_t seite) { return SIM_BIS(D.seite == seite && vp(0x1001) == seite && vp(0x1000) == 0, 1.5); }
static bool tippen(uint16_t code, uint16_t seite)          // Taste, dann diese Seite und quittiert
{
    taste(code);
    sim(0.3);                                              // so lange darf es bis zur Reaktion höchstens dauern
    return D.seite == seite && vp(0x1001) == seite && vp(0x1000) == 0;
}
static void anz_neu(double k, double d)
{
    sim_neu(k, d, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    if (D.e) ne_frei(D.e);
    memset(&D, 0, sizeof(D));
    sim_anzeige = anz_schritt;
    anz_einschalten();
}
#define ANZ_SAUBER() do { SAUBER(); PRUEF_GL(D.fremd, 0); PRUEF_GL(D.e->z.crc_fehler + D.e->z.unbekannt + D.e->z.tabelle_voll, 0); } while (0)

static void anz_start(void)
{
    printf("Anzeige: Start, Werte, Standby\n");
    anz_neu(93, 122);
    D.da = false;                                          // das Display braucht länger zum Starten als der Kern
    sim_start(1);
    sim(2.5);
    PRUEF(!or_anzeige_lebt && or_betrieb());
    anz_einschalten();
    PRUEF(auf(2));
    sim(1);
    PRUEF(or_anzeige_lebt);
    PRUEF_GL(vp(0x0082), 0x3F00);
    PRUEF_GL(vp(0x1100), 2);                               // Deutsch
    PRUEF_GL(vp(0x1101), 0);                               // ECO
    PRUEF_GL(vp(0x1103), 93);
    PRUEF_GL(vp(0x1104), 122);
    PRUEF_GL(vp(0x1105), 1);
    PRUEF_GL(vp(0x1106), 1);                               // Wassernetz
    PRUEF_GL(vp(0x1010), 0);
    PRUEF(abs(vp(0x1011) - 1093) <= 1 && abs(vp(0x1012) - 1122) <= 1);
    PRUEF(vp(0x1019) == 99 && vp(0x101A) == 99);           // Uhr unbekannt: Strich
    PRUEF_GL(vp(0x1015), 0);
    // Standby und Aufwecken
    PRUEF(tippen(10, 1));
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    PRUEF_GL(vp(0x0082), 0x0A00);
    PRUEF(tippen(11, 2));
    PRUEF(or_betrieb());
    PRUEF_GL(vp(0x0082), 0x3F00);
    // Standby und Ein vom ESP: das Display geht mit
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    PRUEF(auf(1));
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(auf(2));
    PRUEF_GL(D.sprache_n, 1);                              // danach gehört VP 1100 dem Display
    ANZ_SAUBER();
}

// Anteil der Zeit, in der die Status-LED an ist, und die Zahl der Wechsel, über s Sekunden
static double led_an(double s, int *wechsel)
{
    int an = 0, n = (int)(s * 100), vor = !!(or_aus & OR_A_LAMPE);
    *wechsel = 0;
    for (int i = 0; i < n; i++) {
        sim(0.01);
        const int j = !!(or_aus & OR_A_LAMPE);
        an += j;
        *wechsel += j != vor;
        vor = j;
    }
    return (double)an / n;
}
static int licht(int an, int aus, int led) { return befehl(RR_B_ANZEIGE_LICHT, an | aus << 8 | led << 16); }

static void anz_licht(void)
{
    printf("Anzeige: Helligkeit und Status-LED vom ESP\n");
    int w;
    anz_neu(93, 122);
    sim_start(1);
    PRUEF(auf(2));
    sim(1);
    // Ohne den ESP wie bisher: volle Helligkeit, die LED aus
    PRUEF_GL(vp(0x0082), 0x3F00);
    PRUEF(led_an(5, &w) == 0);
    // Wirkt sofort, auf der Seite, die gerade steht
    PRUEF_GL(licht(40, 5, RR_LED_AN), RR_OK);
    sim(0.3);
    PRUEF_GL(vp(0x0082), 40 << 8);
    PRUEF(led_an(5, &w) == 1);
    PRUEF(tippen(10, 1));
    PRUEF_GL(vp(0x0082), 5 << 8);
    PRUEF(or_zustand == RR_Z_STANDBY && led_an(1, &w) == 1 && !(or_aus & OR_A_LASTEN));
    PRUEF_GL(licht(40, 7, RR_LED_RUHIG), RR_OK);
    sim(0.3);
    PRUEF_GL(vp(0x0082), 7 << 8);
    PRUEF(fabs(led_an(40.96, &w) - 0.125) < 0.01 && w == 20);          // alle 4 s eine halbe Sekunde
    PRUEF(tippen(11, 2));
    PRUEF_GL(vp(0x0082), 40 << 8);                                     // die Wahl übersteht den Standby
    PRUEF_GL(licht(40, 7, RR_LED_BLINKT), RR_OK);
    PRUEF(fabs(led_an(20.48, &w) - 0.5) < 0.01 && w == 20);
    PRUEF_GL(licht(40, 7, RR_LED_SCHNELL), RR_OK);
    PRUEF(fabs(led_an(20.48, &w) - 0.5) < 0.01 && w == 40);
    // Unsinn ändert nichts: Ein dunkles Display sähe kaputt aus
    PRUEF_GL(licht(0, 7, RR_LED_AUS), RR_GRENZE);
    PRUEF_GL(licht(40, 0, RR_LED_AUS), RR_GRENZE);
    PRUEF_GL(licht(64, 7, RR_LED_AUS), RR_GRENZE);
    PRUEF_GL(licht(40, 64, RR_LED_AUS), RR_GRENZE);
    sim(0.3);
    PRUEF(vp(0x0082) == 40 << 8 && led_an(2.05, &w) > 0.4);
    // Ein neu gestartetes Display bekommt die Wahl wieder
    anz_einschalten();
    PRUEF(SIM_BIS(vp(0x0082) == 40 << 8, 5));
    // Bei einem Fehler sind alle Lasten aus, die LED zeigt ihn weiter
    PRUEF_GL(licht(40, 7, RR_LED_AN), RR_OK);
    or_fehler(RR_F_UEBERTEMP_KAFFEE, 1);
    sim(0.5);
    PRUEF(or_verriegelt && led_an(1, &w) == 1 && !(or_aus & OR_A_LASTEN));
    ANZ_SAUBER();
}

static int anz_zaehlen(uint8_t art, int seite, int code);
// Abdunkeln (RR_B_ANZEIGE_SCHONER): Frist und Stufe kommen vom ESP, gezählt wird hier
static int schoner(int s, int stufe) { return befehl(RR_B_ANZEIGE_SCHONER, s | stufe << 16); }
static int hell(void) { return vp(0x0082) >> 8; }
static bool dunkel_werden(void)                            // von der letzten Bedienung an: 60 s hell, dann bis Stufe 20
{
    sim(57);
    const bool vorher = hell() == 40;
    return SIM_BIS(hell() < 40, 5) && vorher && hell() == 39 && SIM_BIS(hell() == 20, 25) && (sim(5), hell() == 20);
}
static void schoner_neu(void)
{
    anz_neu(93, 122);
    sim_start(1);
    PRUEF(auf(2));
    sim(1);
    PRUEF_GL(licht(40, 5, RR_LED_AUS), RR_OK);
}
static void anz_schoner(void)
{
    printf("Anzeige: Abdunkeln nach Stillstand\n");
    // Ohne den ESP wie bisher: nie dunkler
    schoner_neu();
    sim(200);
    PRUEF_GL(hell(), 40);
    // Unsinn ändert nichts
    PRUEF_GL(schoner(60, 0), RR_GRENZE);
    PRUEF_GL(schoner(60, 64), RR_GRENZE);
    PRUEF_GL(schoner(59, 20), RR_GRENZE);
    PRUEF_GL(schoner(3601, 20), RR_GRENZE);
    PRUEF_GL(schoner(60, 20 | 1 << 8), RR_GRENZE);
    PRUEF_GL(befehl(RR_B_ANZEIGE_SCHONER, -1), RR_GRENZE);
    sim(80);
    PRUEF_GL(hell(), 40);
    // Die Frist zählt ab der letzten Bedienung, der Befehl selbst ist keine. Weich: je Sekunde eine Stufe
    PRUEF_GL(schoner(60, 20), RR_OK);
    sim(3);
    PRUEF(hell() < 40 && hell() > 30);
    PRUEF(tippen(1, 5) && tippen(47, 2));
    PRUEF(dunkel_werden());
    // Schickt der neu gestartete ESP dasselbe noch einmal, bleibt es dunkel
    PRUEF_GL(schoner(60, 20), RR_OK);
    sim(2);
    PRUEF_GL(hell(), 20);
    // Ein anderer Zustand der LED macht nicht hell, eine neue Helligkeit im Betrieb erst mit der Berührung
    PRUEF_GL(licht(40, 5, RR_LED_AN), RR_OK);
    sim(2);
    PRUEF_GL(hell(), 20);
    // Die erste Berührung weckt nur: Taste 1 führt nicht zum Sollwert, „Ein/Aus“ schaltet nicht aus
    for (int k = 0; k < 3; k++) {
        static const uint16_t T[] = {1, 10, 104};          // Kern, Kern, ESP
        const int n = anz_zaehlen(RR_ANZ_TASTE, -1, -1);
        taste(T[k]);
        sim(0.4);
        PRUEF(hell() == 40 && D.seite == 2 && vp(0x1000) == 0 && or_betrieb());
        PRUEF_GL(anz_zaehlen(RR_ANZ_TASTE, -1, -1), n);
        PRUEF(dunkel_werden());
    }
    // Auch ein Seitenwechsel, den das Display selbst macht, weckt nur
    blaettern(4);
    PRUEF(auf(2) && (sim(0.2), hell() == 40));
    PRUEF(tippen(1, 5));                                   // hell: die nächste gilt
    // Von der Einstellseite geht es nach 60 s zurück, dabei zählt die letzte Bedienung
    PRUEF(SIM_BIS(D.seite == 2, 62));
    PRUEF(SIM_BIS(hell() < 40, 3));
    // Halb dunkel: Die Taste gilt sofort
    sim(5);
    PRUEF(hell() < 40 && hell() > 25);
    PRUEF(tippen(1, 5) && hell() == 40);
    PRUEF(tippen(47, 2));
    // Nachts ist es schon so dunkel: Dann ist nichts mehr zu wecken, die nächste Berührung gilt
    PRUEF(dunkel_werden());
    PRUEF_GL(licht(20, 5, RR_LED_AUS), RR_OK);
    sim(2);
    PRUEF_GL(hell(), 20);
    PRUEF(tippen(1, 5) && tippen(47, 2));
    PRUEF_GL(licht(40, 5, RR_LED_AUS), RR_OK);
    // Hebel: sofort hell, im Bezug und solange er steht nie dunkel, danach zählt die Frist neu
    PRUEF(dunkel_werden());
    S.m.hebel = true;
    sim(0.5);
    PRUEF(or_zustand == RR_Z_BEZUG && hell() == 40);
    sim(70);
    PRUEF_GL(hell(), 40);
    S.m.hebel = false;
    PRUEF(SIM_BIS(D.seite == 2, 10) && hell() == 40);
    PRUEF(dunkel_werden());
    // Eine Seite des ESP macht hell und bleibt es
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 26), RR_OK);
    PRUEF(auf(26) && (sim(0.2), hell() == 40));
    sim(65);                                               // 60 s später holt der Kern die Hauptseite zurück
    PRUEF(D.seite == 2);
    PRUEF(tippen(1, 5) && tippen(47, 2));
    PRUEF(dunkel_werden());
    // Abschalten hebt sofort auf. Eine Stufe, die nicht dunkler ist, tut nichts, und die erste Berührung gilt dann
    PRUEF_GL(schoner(60, RR_LICHT_VOLL), RR_OK);
    sim(0.3);
    PRUEF_GL(hell(), 40);
    sim(90);
    PRUEF_GL(hell(), 40);
    PRUEF_GL(schoner(60, 40), RR_OK);
    sim(90);
    PRUEF_GL(hell(), 40);
    PRUEF(tippen(1, 5) && tippen(47, 2));
    // Standby: seine eigene Helligkeit, daran ändert die Frist nichts
    PRUEF_GL(schoner(60, 3), RR_OK);
    PRUEF(tippen(10, 1));
    sim(100);
    PRUEF_GL(hell(), 5);
    PRUEF(tippen(11, 2) && hell() == 40);
    // Ein neu gestartetes Display zeigt weiter, was gilt
    PRUEF_GL(schoner(60, 20), RR_OK);
    PRUEF(dunkel_werden());
    anz_einschalten();
    PRUEF(SIM_BIS(hell() != 0, 5) && hell() == 20);
    // Fehler
    schoner_neu();
    PRUEF_GL(schoner(60, 20), RR_OK);
    PRUEF(dunkel_werden());
    or_fehler(RR_F_UEBERTEMP_KAFFEE, 1);
    sim(0.4);
    PRUEF(D.seite == 60 + RR_F_UEBERTEMP_KAFFEE && hell() == 40);
    sim(100);
    PRUEF_GL(hell(), 40);
    // Verlassen meldet er sich nach 60 s wieder, auch wenn der ESP inzwischen neu gestartet ist und den Befehl schickt
    blaettern(2);
    PRUEF(auf(2));
    sim(40);
    PRUEF_GL(schoner(60, 20), RR_OK);
    PRUEF(SIM_BIS(D.seite == 60 + RR_F_UEBERTEMP_KAFFEE, 21));
    ANZ_SAUBER();
    // Hinweis (F19 am Tank): sofort hell. Weggetippt steht er weiter an, also auch dann nicht dunkel
    schoner_neu();
    PRUEF_GL(einst(RR_E_WASSERQUELLE, 1), RR_OK);
    PRUEF_GL(schoner(60, 20), RR_OK);
    PRUEF(dunkel_werden());
    S.tank = RR_S_TROCKEN;
    PRUEF(SIM_BIS(D.seite == 60 + RR_F_WASSERMANGEL, 1));
    sim(0.3);
    PRUEF_GL(hell(), 40);
    PRUEF(tippen(48, 2));
    sim(100);
    PRUEF(D.seite == 2 && hell() == 40);
    ANZ_SAUBER();
}

static void anz_temperatur(void)
{
    printf("Anzeige: Temperatur steht still, Fühlerfehler, °F\n");
    anz_neu(60, 60);
    sim_start(1);
    PRUEF(auf(2));
    int wechsel = 0, rueck = 0, alt = vp(0x1011);
    for (int i = 0; i < 6000; i++) {
        sim_schritt();
        int n = vp(0x1011);
        if (n != alt) wechsel++, rueck += n < alt;
        alt = n;
    }
    printf("  Aufheizen: %d Schritte, davon %d zurück, Anzeige %d bei %.1f °C\n", wechsel, rueck, alt - 1000, tk());
    PRUEF(wechsel > 5 && rueck == 0);
    PRUEF(fabs(alt - 1000 - or_t[0] / 100.0) <= 0.75);
    PRUEF_GL(vp(0x1016), 1);                               // heizt
    // °F: ohne +1000, kaufmännisch gerundet wie in der App (96 °C = 205, 124 °C = 255; Rocket schneidet ab: 204)
    blaettern(4);
    PRUEF(tippen(1, 5));
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9600), RR_OK);
    PRUEF_GL(einst(RR_E_SOLL_DAMPF, 12400), RR_OK);
    PRUEF(tippen(7, 5));
    sim(0.5);
    PRUEF_GL(vp(0x1010), 1);
    PRUEF_GL(vp(0x1103), 205);
    PRUEF_GL(vp(0x1104), 255);
    PRUEF(abs(vp(0x1011) - (int)(or_t[0] * 0.018 + 32)) <= 2);
    PRUEF(tippen(3, 5));
    sim(0.3);
    PRUEF_GL(OR_W(SOLL_KAFFEE), 9700);
    PRUEF_GL(vp(0x1103), 207);
    PRUEF(tippen(7, 5));
    sim(0.5);
    PRUEF(vp(0x1010) == 0 && vp(0x1103) == 97);
    ANZ_SAUBER();
}

// Auswahl auf Seite 11 und 13: Das Display schreibt sie selbst in VP 1100 und 1106. Der Kern übernimmt sie, wenn die Seite geht
// Der ESP führt die Einheit, der Kern vergisst sie mit dem Strom.
// RR_B_ANZEIGE_LICHT Bit 24 und 25: 0 = lassen, 1 = °C, 2 = °F. Taste 7 am Display wirkt sofort und geht auch an den ESP
static void anz_einheit(void)
{
    printf("Anzeige: Einheit vom ESP und vom Display\n");
    anz_neu(96, 124);
    sim_start(1);
    PRUEF(auf(2));
    sim(1);
    const int32_t hell = 63 | 10 << 8;
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9600), RR_OK);
    PRUEF_GL(vp(0x1010), 0);
    PRUEF_GL(befehl(RR_B_ANZEIGE_LICHT, hell | (int32_t)RR_EINHEIT_F << 24), RR_OK);
    PRUEF(SIM_BIS(vp(0x1010) == 1 && vp(0x1103) == 205, 2));
    PRUEF_GL(befehl(RR_B_ANZEIGE_LICHT, 40 | 10 << 8), RR_OK);              // ohne Angabe (ESP bis 0.3.0): bleibt
    sim(1);
    PRUEF_GL(vp(0x1010), 1);
    PRUEF_GL(befehl(RR_B_ANZEIGE_LICHT, hell | (int32_t)RR_EINHEIT_C << 24), RR_OK);
    PRUEF(SIM_BIS(vp(0x1010) == 0 && vp(0x1103) == 96, 2));
    PRUEF_GL(befehl(RR_B_ANZEIGE_LICHT, hell | (int32_t)3 << 24), RR_GRENZE);
    // am Display umgeschaltet: gleich zu sehen, und der ESP erfährt es genau einmal
    PRUEF(tippen(1, 5));
    S.anz_n = 0;
    PRUEF(tippen(7, 5));
    PRUEF(SIM_BIS(vp(0x1010) == 1, 1));
    sim(1);
    PRUEF_GL(anz_zaehlen(RR_ANZ_TASTE, 5, 7), 1);
    // ohne ESP schaltet das Display allein um
    S.s3 = false;
    sim(5);
    PRUEF(tippen(1, 5));
    PRUEF(tippen(7, 5));
    PRUEF(SIM_BIS(vp(0x1010) == 0, 1));
    ANZ_SAUBER();
}

static bool waehlen(uint16_t seite, uint16_t v, uint16_t wert)
{
    blaettern(4);
    sim(0.3);
    blaettern(seite);
    sim(0.5);
    ne_wort_setzen(D.e, v, wert);
    bool ok = tippen(12, 4);
    sim(0.7);
    return ok && D.seite == 4;
}
static void anz_auswahl(void)
{
    printf("Anzeige: Sprache und Wassereinlauf\n");
    anz_neu(93, 122);
    S.tank = RR_S_NASS;
    sim_start(1);
    PRUEF(auf(2));
    PRUEF(waehlen(13, 0x1106, 0));                         // Behälter
    PRUEF(OR_W(WASSERQUELLE) == 1 && vp(0x1106) == 0);
    PRUEF_GL(OR_W(SPRACHE), 2);                            // das andere bleibt
    PRUEF(waehlen(11, 0x1100, 1));                         // English
    PRUEF(OR_W(SPRACHE) == 1 && OR_W(WASSERQUELLE) == 1 && vp(0x1100) == 1);
    PRUEF(waehlen(11, 0x1100, 4));
    PRUEF(OR_W(SPRACHE) == 4 && vp(0x1100) == 4);
    PRUEF(waehlen(11, 0x1100, 7));                         // gibt es nicht: Das Display zeigt wieder, was gilt
    PRUEF(OR_W(SPRACHE) == 4 && vp(0x1100) == 4);
    PRUEF(waehlen(13, 0x1106, 9));
    PRUEF(OR_W(WASSERQUELLE) == 1 && vp(0x1106) == 0);
    // Display neu gestartet: Es zeigt die gespeicherte Auswahl, nicht seine Anfangswerte
    anz_einschalten();
    PRUEF(auf(4));
    sim(1);
    PRUEF(vp(0x1100) == 4 && vp(0x1106) == 0);
    // Vom ESP geändert: Das Display folgt
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    PRUEF_GL(einst(RR_E_WASSERQUELLE, 0), RR_OK);
    sim(1);
    PRUEF_GL(vp(0x1106), 1);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(auf(2));
    // Ohne Pfeil zurück: Nach 60 s fällt die Seite zurück, die Auswahl gilt trotzdem
    blaettern(13);
    sim(0.5);
    ne_wort_setzen(D.e, 0x1106, 0);
    PRUEF(SIM_BIS(D.seite == 2, 65));
    sim(0.7);
    PRUEF(OR_W(WASSERQUELLE) == 1 && vp(0x1106) == 0);
    // Ändert der ESP derweil etwas anderes, springt die Auswahl nicht zurück. Ändert er die Quelle selbst, gilt das
    blaettern(13);
    sim(0.5);
    ne_wort_setzen(D.e, 0x1106, 1);
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9200), RR_OK);
    sim(1);
    PRUEF(vp(0x1106) == 1 && vp(0x1103) == 92);
    PRUEF(tippen(12, 4));
    sim(0.7);
    PRUEF(OR_W(WASSERQUELLE) == 0 && vp(0x1106) == 1);
    PRUEF(waehlen(13, 0x1106, 0));
    PRUEF_GL(OR_W(WASSERQUELLE), 1);
    // Startet das Display auf der offenen Seite neu, stehen dort Anfangswerte (Wassernetz): Die gelten nicht als Auswahl
    blaettern(13);
    sim(0.5);
    ne_wort_setzen(D.e, 0x1106, 1);
    anz_einschalten();
    ne_wort_setzen(D.e, 0x1106, 1);                        // 22_Config.bin
    sim(3);
    PRUEF(D.seite == 13 && vp(0x1106) == 0);
    PRUEF(SIM_BIS(D.seite == 2, 65));
    sim(0.7);
    PRUEF(OR_W(WASSERQUELLE) == 1 && vp(0x1106) == 0);
    // Ändert der ESP die Quelle und der Rahmen dazu geht verloren, kommt der Wert mit der Wiederholung
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    sim(1);
    blaettern(13);
    sim(0.5);
    PRUEF_GL(vp(0x1106), 0);
    D.da = false;
    PRUEF_GL(einst(RR_E_WASSERQUELLE, 0), RR_OK);
    sim(0.15);
    D.da = true;
    sim(1);
    PRUEF(D.seite == 13 && vp(0x1106) == 1);
    PRUEF_GL(einst(RR_E_WASSERQUELLE, 1), RR_OK);
    sim(1);
    PRUEF_GL(vp(0x1106), 0);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(auf(2));
    // Während die Pumpe läuft, bleibt die Quelle: Umgelegt wird das Ventil nur in Ruhe
    blaettern(13);
    sim(0.5);
    ne_wort_setzen(D.e, 0x1106, 1);
    S.m.hebel = true;
    PRUEF(auf(3));
    sim(0.7);
    PRUEF(or_bezug && OR_W(WASSERQUELLE) == 1 && vp(0x1106) == 0);
    S.m.hebel = false;
    sim(8);
    // Display stirbt gleich nach der Taste: nichts übernommen, danach steht die alte Auswahl da
    blaettern(13);
    sim(0.5);
    ne_wort_setzen(D.e, 0x1106, 1);
    taste(12);
    PRUEF(SIM_BIS(D.seite == 4, 1));
    D.da = false;
    sim(5);
    anz_einschalten();
    PRUEF(auf(4));
    sim(1);
    PRUEF(OR_W(WASSERQUELLE) == 1 && vp(0x1106) == 0);
    // Mit Verlust auf der Leitung geht keine Auswahl halb durch: Kern und Display sind sich danach einig
    D.verlust = 200;
    for (int i = 0; i < 40; i++) {
        (void)waehlen(13, 0x1106, i & 1);
        (void)waehlen(11, 0x1100, i % 5);
    }
    D.verlust = 0;
    sim(5);
    PRUEF(vp(0x1106) == !OR_W(WASSERQUELLE) && vp(0x1100) == OR_W(SPRACHE));
    // Gleich nach dem Start: Ändert der ESP etwas anderes, bleibt die offene Auswahl stehen, bei beiden Wasserquellen
    for (int q = 0; q < 2; q++) {
        PRUEF_GL(einst(RR_E_WASSERQUELLE, q), RR_OK);
        PRUEF(SIM_BIS(or_einst_fertig(), 60));             // im EEPROM, geschrieben wird nur ohne Last
        sim_start(1);
        anz_einschalten();
        PRUEF(auf(2));
        sim(1);
        PRUEF(OR_W(WASSERQUELLE) == q);
        blaettern(13);
        sim(0.5);
        PRUEF_GL(vp(0x1106), !q);
        ne_wort_setzen(D.e, 0x1106, q);
        PRUEF_GL(einst(RR_E_ECO_AN, !OR_W(ECO_AN)), RR_OK);
        sim(0.7);
        PRUEF(D.seite == 13 && vp(0x1106) == q && vp(0x1101) == OR_W(ECO_AN));
    }
    ANZ_SAUBER();
}

static void anz_menue(void)
{
    printf("Anzeige: Menü, Sollwerte, Dampfkessel, ECO, Rückfall\n");
    anz_neu(93, 122);
    sim_start(1);
    PRUEF(auf(2));
    // Von der Hauptseite zum Soll und zurück, aus dem Menü zum Soll und zurück ins Menü
    PRUEF(tippen(1, 5));
    PRUEF(tippen(47, 2));
    blaettern(4);
    sim(0.3);
    PRUEF_GL(D.seite, 4);                                  // der Kern zwingt sie nicht zurück
    PRUEF(tippen(1, 5));
    // Schnell getippt geht es nach fünf Einerschritten in Fünfern weiter, bis 100 und bis 40 °C
    static const uint8_t ab[] = {99, 98, 97, 96, 95, 90, 85, 80, 75, 70, 65, 60, 55, 50, 45, 40, 40};
    for (int i = 0; i < 12; i++) PRUEF(tippen(3, 5));
    PRUEF_GL(OR_W(SOLL_KAFFEE), 10000);
    PRUEF_GL(vp(0x1103), 100);
    for (size_t i = 0; i < sizeof ab; i++) {
        PRUEF(tippen(4, 5));
        PRUEF_GL(OR_W(SOLL_KAFFEE), ab[i] * 100);
        PRUEF_GL(vp(0x1103), ab[i]);
    }
    // Pause oder andere Richtung: wieder einzeln
    for (int i = 0; i < 6; i++) PRUEF(tippen(3, 5));
    PRUEF_GL(OR_W(SOLL_KAFFEE), 5000);
    PRUEF(tippen(4, 5));
    PRUEF_GL(OR_W(SOLL_KAFFEE), 4900);
    for (int i = 0; i < 5; i++) PRUEF(tippen(4, 5));
    PRUEF_GL(OR_W(SOLL_KAFFEE), 4000);
    for (int i = 0; i < 6; i++) PRUEF(tippen(3, 5));
    sim(3);
    PRUEF(tippen(3, 5));
    PRUEF_GL(OR_W(SOLL_KAFFEE), 5100);
    for (int i = 0; i < 9; i++) {                          // langsam: immer einzeln
        sim(3);
        PRUEF(tippen(3, 5));
    }
    PRUEF_GL(OR_W(SOLL_KAFFEE), 6000);
    PRUEF(tippen(2, 7));
    for (int i = 0; i < 8; i++) PRUEF(tippen(5, 7));
    PRUEF_GL(OR_W(SOLL_DAMPF), 12600);
    PRUEF_GL(vp(0x1104), 126);
    for (int i = 0; i < 25; i++) PRUEF(tippen(6, 7));      // Grenze 40 °C
    PRUEF_GL(OR_W(SOLL_DAMPF), 4000);
    PRUEF_GL(vp(0x1104), 40);
    PRUEF(tippen(1, 5));
    PRUEF(tippen(8, 6));                                   // Dampfkessel aus
    PRUEF_GL(OR_W(DAMPF_AN), 0);
    sim(0.3);
    PRUEF(vp(0x1105) == 0 && vp(0x1109) == 0);
    PRUEF(tippen(8, 5));
    PRUEF_GL(OR_W(DAMPF_AN), 1);
    PRUEF(tippen(47, 4));
    PRUEF(tippen(9, 4));
    sim(0.3);
    PRUEF(OR_W(ECO_AN) == 1 && vp(0x1101) == 1);
    PRUEF(tippen(9, 4));
    PRUEF_GL(OR_W(ECO_AN), 0);
    PRUEF_GL(D.sprache_n, 1);
    // Rückfall auf die Hauptseite nach 60 s ohne Taste
    sim(55);
    PRUEF_GL(D.seite, 4);
    sim(8);
    PRUEF_GL(D.seite, 2);
    ANZ_SAUBER();
    // Jede Taste auf jeder Seite, mit und ohne ESP: quittiert, keine unbekannte Seite, Betrieb unberührt. Ohne ESP steht nie eine
    // seiner Seiten, mit ESP erfährt er genau seine Tasten und den Wechsel der Einheit
    static const uint16_t weit[] = {100, 101, 102, 103, 109, 200, 255, 256, 267, 1000, 0x0A00, 65535};
    for (int ohne = 0; ohne < 2; ohne++) {
        S.s3 = !ohne;
        sim(2);
        for (uint16_t seite = 2; seite <= 99; seite++) {
            if (seite == 40) seite = 54;
            for (uint16_t k = 1; k <= 49 + sizeof(weit) / sizeof(*weit); k++) {
                uint16_t t = k <= 49 ? k : weit[k - 50];
                if (t == 10) continue;
                sim(0.2);                                  // der Wechsel der vorigen Taste ist hinaus, er löscht sonst diese
                blaettern(seite);
                taste(t);
                S.anz_n = 0;
                sim(0.12);
                if (vp(0x1000) != 0) sim(0.2);
                if (ohne) SIM_BIS(D.seite == 4 || !rr_anz_seite_esp((uint8_t)D.seite), 0.4);   // erst mit einer Abfrage auf 39
                int gemeldet = 0;
                for (int i = 0; i < S.anz_n; i++) gemeldet += S.anz[i].art == RR_ANZ_TASTE && S.anz[i].taste == t;
                if (vp(0x1000) != 0 || D.seite == 0 || D.seite > 99 || !or_betrieb() ||
                    gemeldet != (!ohne && (rr_anz_taste_esp(t) || t == RR_TASTE_EINHEIT) && seite != RR_SEITE_OHNE_ESP) ||
                    (ohne && D.seite != 4 && rr_anz_seite_esp((uint8_t)D.seite))) {
                    printf("  Taste %d auf Seite %d: Seite %d, Zustand %d, gemeldet %d\n", t, seite, D.seite, or_zustand, gemeldet);
                    PRUEF(!"Taste");
                }
            }
        }
    }
    S.s3 = true;
    ANZ_SAUBER();
}

// „Ein/Aus“ in der Mitte der Hauptseite: Die rechte Hälfte liegt auf der Fläche von „Start“ (242). Ohne ESP gibt es kein „Start“
static void anz_ein_aus_ohne_esp(void)
{
    printf("Anzeige: Ein/Aus ohne ESP\n");
    anz_neu(93, 122);
    S.s3 = false;
    sim_start(1);
    PRUEF(auf(2));
    sim(2);
    PRUEF(!or_verbunden && D.seite == 2);
    taste(242);
    sim(1);
    PRUEF(or_zustand == RR_Z_STANDBY && D.seite == 1);
    S.s3 = true;
    ANZ_SAUBER();
}

// Dampfkessel aus: „Dampf“ führt zu seinem Schalter statt ins Leere, und die Hauptseite zeigt keinen Sollwert, der nicht gilt
static void anz_dampf_aus(void)
{
    printf("Anzeige: Dampfkessel aus\n");
    anz_neu(93, 122);
    ee_einst(RR_E_DAMPF_AN, 0);
    sim_start(1);
    PRUEF(auf(2));
    sim(1);
    PRUEF(vp(0x1105) == 0 && vp(0x1104) == 0 && vp(0x1103) == 93);
    // „Dampf“ auf der Hauptseite: der Schalter, der Pfeil führt zurück, und es bleibt aus
    PRUEF(tippen(2, 6));
    PRUEF(tippen(47, 2));
    PRUEF_GL(OR_W(DAMPF_AN), 0);
    // Einschalten: wer über „Dampf“ kam, landet auf der Dampf-Seite, der Sollwert steht sofort da
    PRUEF(tippen(2, 6));
    PRUEF(tippen(8, 7));
    PRUEF(OR_W(DAMPF_AN) == 1 && vp(0x1105) == 1 && vp(0x1104) == 122);
    PRUEF(tippen(5, 7));
    PRUEF_GL(vp(0x1104), 123);
    PRUEF(tippen(8, 6));                                   // dort wieder aus und an
    PRUEF_GL(vp(0x1104), 0);
    PRUEF(tippen(8, 7));
    PRUEF_GL(vp(0x1104), 123);
    PRUEF(tippen(47, 2));
    // Wer über „Kaffee“ kam, bleibt bei Kaffee, auch wenn vorher „Dampf“ dran war
    PRUEF_GL(einst(RR_E_DAMPF_AN, 0), RR_OK);
    sim(0.3);
    PRUEF_GL(vp(0x1104), 0);
    PRUEF(tippen(1, 6));
    PRUEF(tippen(8, 5));
    PRUEF_GL(vp(0x1104), 123);
    PRUEF(tippen(8, 6));
    PRUEF(tippen(2, 6));                                   // „Dampf“ auf Seite 6: bleibt dort, danach zählt der Dampf
    PRUEF(tippen(8, 7));
    PRUEF(tippen(1, 5));
    PRUEF(tippen(47, 2));
    // Aus dem Menü führt der Pfeil ins Menü zurück
    PRUEF_GL(einst(RR_E_DAMPF_AN, 0), RR_OK);
    blaettern(4);
    sim(0.3);
    PRUEF(tippen(2, 6));
    PRUEF(tippen(47, 4));
    blaettern(2);
    sim(0.3);
    // °F: auch dort 0 und nicht 32
    PRUEF(tippen(1, 6));
    PRUEF(tippen(7, 6));
    sim(0.3);
    PRUEF(vp(0x1010) == 1 && vp(0x1104) == 0 && vp(0x1103) == 199);
    PRUEF(tippen(7, 6));
    PRUEF(tippen(47, 2));
    // Neustart des Displays: Auch die erste Liste sagt „aus“
    anz_einschalten();
    ne_wort_setzen(D.e, 0x1104, 123);
    PRUEF(auf(2));
    sim(0.5);
    PRUEF(vp(0x1105) == 0 && vp(0x1104) == 0);
    // Vom ESP wieder an: sofort da. ECO heizt den Dampfkessel nicht, abgeschaltet ist er damit nicht
    PRUEF_GL(einst(RR_E_DAMPF_AN, 1), RR_OK);
    PRUEF(SIM_BIS(vp(0x1104) == 123 && vp(0x1105) == 1, 0.3));
    PRUEF(SIM_BIS(or_zustand == RR_Z_AUFHEIZEN || or_zustand == RR_Z_BEREIT, 60));
    PRUEF_GL(befehl(RR_B_ECO, 1), RR_OK);
    sim(1);
    PRUEF(or_zustand == RR_Z_ECO && vp(0x1104) == 123);
    ANZ_SAUBER();
    // Schalter ohne vorherige Wahl (Display stand noch auf Seite 6): Kaffee
    anz_neu(93, 122);
    ee_einst(RR_E_DAMPF_AN, 0);
    sim_start(1);
    PRUEF(auf(2));
    blaettern(6);
    sim(0.3);
    PRUEF(tippen(8, 5));
    // Obergrenze wie im Kern
    PRUEF(tippen(2, 7));
    for (int i = 0; i < 12; i++) PRUEF(tippen(5, 7));
    PRUEF(OR_W(SOLL_DAMPF) == OR_SOLL_DAMPF_MAX && vp(0x1104) == 126);
    ANZ_SAUBER();
}

static void anz_bezug(void)
{
    printf("Anzeige: Bezug\n");
    anz_neu(93, 122);
    sim_start(1);
    PRUEF(auf(2));
    sim(3);
    blaettern(4);
    sim(1);
    S.m.hebel = true;
    PRUEF(SIM_BIS(D.seite == 3, 0.5));
    sim(20);
    PRUEF(abs(vp(0x101E) - 1020) <= 1);
    PRUEF_GL(D.seite, 3);
    S.m.hebel = false;
    sim(1);
    int stand = vp(0x101E);
    PRUEF_GL(D.seite, 3);                                  // 5 s stehen lassen
    sim(3);
    PRUEF_GL(D.seite, 3);
    sim(2);
    PRUEF_GL(D.seite, 2);
    PRUEF_GL(vp(0x101E), stand);
    // Wer nach dem Bezug selbst weiterblättert, wird nicht zurückgeholt
    S.m.hebel = true;
    sim(5);
    S.m.hebel = false;
    sim(1);
    blaettern(4);
    sim(8);
    PRUEF_GL(D.seite, 4);
    // Vorbrühen 2 s, Pause 3 s (Werk): Die Sekunden stehen auf 0, bis der Shot läuft
    PRUEF_GL(einst(RR_E_VORBRUEHEN_AN, 1), RR_OK);
    S.m.hebel = true;
    for (int i = 0; i < 9; i++) {
        sim(.5);
        PRUEF_GL(vp(0x101E), 1000);
    }
    PRUEF_GL(D.seite, 3);
    sim(10.8);                                             // 15,3 s nach dem Hebel
    PRUEF(abs(vp(0x101E) - 1010) <= 1);
    S.m.hebel = false;
    sim(1);
    PRUEF(abs(vp(0x101E) - 1010) <= 1);
    // Tasten des ESP auf der Bezugsseite, ab 216: jede genau einmal. Alle anderen des ESP und seine Seiten bleiben im Bezug gesperrt
    PRUEF_GL(einst(RR_E_VORBRUEHEN_AN, 0), RR_OK);
    sim(6);
    S.m.hebel = true;
    PRUEF(auf(3));
    S.anz_n = 0;
    PRUEF(tippen(215, 3) && tippen(100, 3) && tippen(26, 3));
    PRUEF_GL(anz_zaehlen(RR_ANZ_TASTE, -1, -1), 0);
    PRUEF(tippen(216, 3) && tippen(217, 3) && tippen(218, 3) && tippen(217, 3));
    PRUEF(anz_zaehlen(RR_ANZ_TASTE, 3, 216) == 1 && anz_zaehlen(RR_ANZ_TASTE, 3, 217) == 2 && anz_zaehlen(RR_ANZ_TASTE, 3, 218) == 1);
    PRUEF_GL(anz_zaehlen(RR_ANZ_TASTE, -1, -1), 4);
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_FALSCHER_ZUSTAND);
    PRUEF(or_zustand == RR_Z_BEZUG && D.seite == 3);
    S.s3 = false;                                          // ohne ESP: quittiert, sonst nichts, keine Hinweisseite
    sim(2);
    PRUEF(!or_verbunden);
    S.anz_n = 0;
    PRUEF(tippen(216, 3) && tippen(218, 3) && tippen(100, 3));
    sim(1);
    PRUEF(or_zustand == RR_Z_BEZUG && D.seite == 3);
    S.s3 = true;
    sim(2);
    PRUEF_GL(anz_zaehlen(RR_ANZ_TASTE, -1, -1), 0);        // auch nachträglich nicht
    PRUEF(or_verbunden && or_zustand == RR_Z_BEZUG);
    taste(10);                                             // Aus bleibt Aus
    PRUEF(SIM_BIS(or_zustand == RR_Z_STANDBY, 0.5));
    S.m.hebel = false;
    sim(1);
    ANZ_SAUBER();
}

static void anz_fehler(void)
{
    printf("Anzeige: Fehlerseiten und Quittieren\n");
    anz_neu(93, 122);
    sim_start(1);
    PRUEF(auf(2));
    sim(2);
    S.m.ntc_offen[0] = true;
    PRUEF(SIM_BIS(D.seite == 61, 3));
    sim(0.3);
    PRUEF_GL(vp(0x1015), 1);
    PRUEF(tippen(48, 61));                                 // Ursache besteht noch
    PRUEF(verriegelt(1));
    PRUEF(tippen(10, 61));                                 // Standby geht im Fehler nicht, der Fehler bleibt stehen
    blaettern(2);                                          // Pfeil zurück: Hauptseite ansehen
    sim(20);
    PRUEF_GL(D.seite, 2);
    PRUEF(tippen(10, 61));                                 // Ein/Aus zeigt wieder den Grund
    blaettern(2);
    sim(62);
    PRUEF_GL(D.seite, 61);                                 // und von selbst nach 60 s
    S.m.ntc_offen[0] = false;
    sim(3);
    PRUEF(tippen(48, 1));
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    PRUEF_GL(or_verriegelt, 0);
    PRUEF(tippen(11, 2));
    // Zwei Fehler: der zweite kommt nach dem Quittieren des ersten
    or_fehler(RR_F_FUELLZEIT, 0);
    or_fehler(RR_F_KEIN_ANSTIEG_DAMPF, 0);
    PRUEF(auf(67));
    PRUEF(tippen(48, 67));                                 // erst abkühlen lassen
    sim(1801);
    PRUEF(auf(67));
    PRUEF(tippen(48, 54));                                 // F12 hat bei Rocket die Seite 54
    PRUEF(tippen(48, 1));
    PRUEF_GL(or_verriegelt, 0);
    // Jede Fehlernummer hat ihre Seite
    for (uint8_t n = 1; n < RR_F_ANZAHL; n++) {
        or_fehler(n, 0);
        PRUEF(auf(n == 12 ? 54 : 60 + n));
        if (n == RR_F_KEIN_ANSTIEG_KAFFEE || n == RR_F_KEIN_ANSTIEG_DAMPF) sim(1801);
        PRUEF(tippen(48, 1));
    }
    // „Netzstecker ziehen“ (SSR klebt) deckt jeden anderen Fehler ab, auch nach Ein/Aus
    or_fehler(RR_F_KEIN_ANSTIEG_KAFFEE, 0);
    or_fehler(RR_F_SSR_KLEBT_DAMPF, 0);
    PRUEF(auf(71));
    PRUEF(tippen(10, 71));
    sim(1801);
    PRUEF(tippen(48, 66));
    PRUEF(tippen(48, 1));
    // Quittiert vom ESP, der Zustand steht aber noch auf FEHLER (bis zum nächsten 100-ms-Lauf): genau dann Aus, Ein oder OK am Display
    static const uint8_t t3[] = {10, 11, 48};
    for (int i = 0; i < 300; i++) {
        uint8_t nutz[8];
        or_fehler(RR_F_STROM_MASCHINE, 0);
        PRUEF(auf(83));
        sim(0.2 + (rand() % 20) * 0.01);
        taste(t3[i % 3]);
        for (int k = rand() % 12; k > 0; k--) sim_schritt();
        s3_senden(RR_BEFEHL, nutz, rr_pack_befehl(RR_B_QUITTIEREN, 0, nutz));
        sim(0.5);
        PRUEF(or_verriegelt == 0 && D.seite != 0 && vp(0x1000) == 0);
        PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
        PRUEF(auf(1));
    }
    PRUEF(tippen(11, 2));
    // Hinweis ohne Verriegelung: Hebel beim Start oben. Quittieren blendet ihn aus, die Maschine läuft weiter
    anz_neu(93, 122);
    S.m.hebel = true;
    sim_start(1);
    PRUEF(auf(85));
    sim(70);
    PRUEF_GL(D.seite, 85);
    PRUEF(tippen(48, 2));
    sim(70);
    PRUEF_GL(D.seite, 2);
    PRUEF(or_betrieb());
    S.m.hebel = false;
    sim(2);
    PRUEF_GL(D.seite, 2);
    ANZ_SAUBER();
    // Einrichtung offen: Seite 60 sagt es nach Netz-Ein, bei jedem Einschalten und nach 60 s wieder
    sim_neu(20, 20, 1.4);
    anz_einschalten();
    sim_start(1);
    PRUEF(auf(60));
    PRUEF(tippen(11, 60));
    PRUEF(tippen(48, 1));
    PRUEF(tippen(11, 60));
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    PRUEF(tippen(48, 1));
    PRUEF(tippen(11, 60));
    blaettern(1);                                          // Pfeil zurück
    sim(1);
    PRUEF_GL(D.seite, 1);
    sim(62);
    PRUEF_GL(D.seite, 60);
    PRUEF_GL(einst(RR_E_KENNLINIE_BELEGT, 1), RR_OK);
    PRUEF(auf(1));
    PRUEF(tippen(11, 2));
}

// F12 fragt „Weiter füllen?“ (Seite 54): Ja = Code 48 (im alten Satz OK), Nein = Code 49
static uint32_t evc_vor;
static bool wasser(double s) { return fabs((S.evc_ms - evc_vor) / 1000.0 - s) <= 0.25; }   // seit evc_vor so lange gefüllt
static bool gesperrt_auf(double s, int blatt)      // s Sekunden lang keine Last, danach steht diese Seite da
{
    bool aus = true;
    evc_vor = S.evc_ms;
    for (int i = 0; i < s * 100; i++) {
        sim_schritt();
        aus = aus && !(S.aus & OR_A_LASTEN);
    }
    return aus && S.evc_ms == evc_vor && verriegelt(RR_F_FUELLZEIT) && D.seite == blatt;
}
static bool gesperrt(double s) { return gesperrt_auf(s, 54); }   // die Frage
static void strom_weg(void)             // Display und Platine gehen zusammen aus
{
    sim_start(1);
    anz_einschalten();
}
static bool frage_kalt(void)               // Erstfüllung, die Sonde wird nie nass: nach der Füllzeit-Grenze kommt die Frage
{
    anz_neu(20, 20);
    S.m.pegel = 0.1;
    S.sonde_zwang = RR_S_TROCKEN;
    evc_vor = S.evc_ms;
    sim_start(1);
    return SIM_BIS(D.seite == 54, 45) && wasser(OR_W(FUELLZEIT_MAX_S)) && gesperrt(5);
}
static void anz_weiter_fuellen(void)
{
    printf("Anzeige: Weiter füllen? Ja, Nein, Netz-Aus\n");
    PRUEF(frage_kalt());
    PRUEF(gesperrt(120));                                  // ohne Taste nie
    // Nein: Standby-Seite, die Sperre bleibt. Beim Einschalten kommt die Frage wieder
    PRUEF(tippen(49, 1));
    PRUEF_GL(vp(0x1000), 0);
    PRUEF(gesperrt_auf(65, 1));
    PRUEF(tippen(11, 54));
    PRUEF(gesperrt(5));
    PRUEF(tippen(49, 1));
    PRUEF(gesperrt_auf(5, 1));
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_FEHLER_AKTIV);
    PRUEF(gesperrt_auf(5, 1));
    // Ein neuer Fehler kommt trotzdem auf den Schirm
    or_fehler(RR_F_UEBERTEMP_DAMPF, 0);
    PRUEF(SIM_BIS(D.seite == 60 + RR_F_UEBERTEMP_DAMPF, 2));
    sim(1);
    PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_UEBERTEMP_DAMPF), RR_OK);
    PRUEF(SIM_BIS(D.seite == 54, 2) && gesperrt(5));
    // Netz-Aus und -Ein: sofort wieder gesperrt, keine Last, auch wenn die Sonde jetzt nass oder gar nichts meldet
    for (int i = 0; i < 6; i++) {
        S.sonde_zwang = (int[]){RR_S_TROCKEN, RR_S_NASS, RR_S_UNBEKANNT}[i % 3];
        if (i > 2) PRUEF(tippen(49, 1));
        strom_weg();
        PRUEF(gesperrt(15));
    }
    S.sonde_zwang = RR_S_TROCKEN;
    sim(3);
    // Ja: füllt ohne weiteren Handgriff, genau eine Füllzeit lang, dann kommt die Frage wieder
    for (int i = 0; i < 3; i++) {
        evc_vor = S.evc_ms;
        PRUEF(tippen(48, 2));
        PRUEF(or_zustand == RR_Z_FUELLEN);
        PRUEF(SIM_BIS(D.seite == 54, 45) && wasser(OR_W(FUELLZEIT_MAX_S)));
        PRUEF(gesperrt(20));
    }
    // Netz-Aus nach dem Ja, in jedem Takt davor, dabei und mitten im Füllen: Das Ja ist verbraucht
    for (int i = 0; i < 60; i++) {
        taste(48);
        for (int k = i < 50 ? i : (i - 49) * 250; k > 0; k--) sim_schritt();
        strom_weg();
        PRUEF(gesperrt(6));
    }
    // Standby mitten im Füllen und wieder an: zusammen bleibt es bei einer Füllzeit
    evc_vor = S.evc_ms;
    PRUEF(tippen(48, 2));
    sim(10);
    PRUEF(tippen(10, 1));
    sim(5);
    PRUEF(tippen(11, 2));
    PRUEF(SIM_BIS(D.seite == 54, 45) && wasser(OR_W(FUELLZEIT_MAX_S)));
    // Vom ESP quittiert: Standby wie bisher, gefüllt wird erst nach dem Einschalten
    sim(0.2);                                              // im selben Lauf wie der Fehler gilt die Ursache noch
    PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT), RR_OK);
    PRUEF(auf(1));
    evc_vor = S.evc_ms;
    sim(20);
    PRUEF(wasser(0) && or_zustand == RR_Z_STANDBY);
    strom_weg();                                        // auch hier überlebt die Erlaubnis kein Netz-Aus
    PRUEF(gesperrt(15));
    // Ein zweiter Fehler: Das Ja schaltet nicht ein, solange er steht
    or_fehler(RR_F_STROM_MASCHINE, 0);
    PRUEF(tippen(48, 60 + RR_F_STROM_MASCHINE));
    PRUEF(S.aus == 0);
    PRUEF(tippen(48, 1));
    PRUEF(tippen(11, 54));                                 // Das Ja bleibt nicht liegen, die Frage kommt wieder (bis 1.12 füllte er)
    PRUEF(gesperrt(5));
    // Das Wasser kommt an: voll, aufheizen. Danach ist ein Netz-Aus wieder harmlos
    PRUEF(frage_kalt());
    S.sonde_zwang = -1;
    S.m.pegel = 0.7;
    sim(1);
    PRUEF(tippen(48, 2));
    PRUEF(SIM_BIS(or_zustand == RR_Z_AUFHEIZEN, 30));
    PRUEF(S.m.pegel >= 1.0 && S.m.pegel < 1.15);
    sim(3);
    PRUEF_GL(or_marke_ist, OR_M_OFFEN1);
    strom_weg();
    PRUEF(auf(2));
    sim(10);
    PRUEF(or_betrieb() && !or_verriegelt);
    ANZ_SAUBER();
    // Sonde inzwischen nass: Es gibt nichts zu füllen, quittiert wird in den Standby
    PRUEF(frage_kalt());
    S.sonde_zwang = RR_S_NASS;
    sim(1);
    evc_vor = S.evc_ms;
    PRUEF(tippen(48, 1));
    PRUEF(tippen(11, 2));
    sim(5);
    PRUEF(wasser(0) && !or_verriegelt && or_betrieb());
    // Vom ESP quittiert, dann von Hand gefüllt: Die Erlaubnis ist damit erledigt und gilt nicht für später
    PRUEF(frage_kalt());
    PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT), RR_OK);
    S.sonde_zwang = RR_S_NASS;
    sim(3);
    PRUEF(or_marke_ist == OR_M_OFFEN1 && !or_weiter);
    S.sonde_zwang = RR_S_TROCKEN;
    evc_vor = S.evc_ms;
    PRUEF(tippen(11, 2));
    PRUEF(SIM_BIS(D.seite == 54, 45) && wasser(10));
    // Heißer Kessel: Ein Ja am Display wirkt immer, sonst bleibt er stundenlang gesperrt. Ab 95 °C kann die
    // Sonde lügen (100 bis 105 °C), da gibt es je Ja nur 10 s. Der ESP darf dort weiter nicht quittieren
    for (int i = 0; i < 2; i++) {
        anz_neu(93, i ? 102 : 85);
        sim_start(1);
        sim(5);
        S.sonde_zwang = RR_S_TROCKEN;
        PRUEF(SIM_BIS(D.seite == 54, 20));
        PRUEF(tippen(49, 1));
        PRUEF(gesperrt_auf(5, 1));
        PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT), RR_URSACHE_BESTEHT);
        PRUEF(tippen(11, 54));
        for (int k = 0; k < 3; k++) {
            if (i) S.m.tw[1] = S.m.ts[1] = 102;        // das Füllen kühlt, die 102 °C sollen bleiben
            sim(3);
            evc_vor = S.evc_ms;
            PRUEF(tippen(48, 2));
            PRUEF(SIM_BIS(D.seite == 54, 45) && wasser(i ? 10 : OR_W(FUELLZEIT_MAX_S)));
            PRUEF(gesperrt(5));
            if (i) PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT), RR_URSACHE_BESTEHT);
        }
        strom_weg();                                   // das Ja überlebt auch hier kein Netz-Aus
        PRUEF(gesperrt(15));
    }
    // Heiß und die Sonde misst nichts: Ja führt in den Standby, gefüllt wird nicht
    S.sonde_zwang = RR_S_UNBEKANNT;
    sim(5);                                                // so lange gilt der letzte Messwert noch
    evc_vor = S.evc_ms;
    PRUEF(tippen(48, 1));
    PRUEF(tippen(11, 2));
    sim(13);
    PRUEF(wasser(0) && or_verriegelt);
    anz_neu(93, 102);
    sim_start(1);
    sim(5);
    S.sonde_zwang = RR_S_TROCKEN;
    PRUEF(SIM_BIS(D.seite == 54, 20));
    evc_vor = S.evc_ms;
    // Nur Kaffee, Dampfkessel aus: gesperrt wird nichts, was nicht füllt
    PRUEF_GL(einst(RR_E_DAMPF_AN, 0), RR_OK);
    PRUEF(tippen(48, 1));
    PRUEF(tippen(11, 2));
    sim(10);
    strom_weg();
    PRUEF(auf(2));
    sim(10);
    PRUEF(or_betrieb() && !or_verriegelt && wasser(0));
    // Dampfkessel wieder an, die Sperre steht noch
    PRUEF_GL(einst(RR_E_DAMPF_AN, 1), RR_OK);
    PRUEF(SIM_BIS(D.seite == 54, 5) && wasser(0));
}

static void uhr_ist(time_t t)
{
    struct tm m;
    gmtime_r(&t, &m);
    PRUEF_GL(vp(0x1019), 100 + m.tm_min);
    PRUEF_GL(vp(0x101A), 100 + m.tm_hour);
    PRUEF_GL(vp(0x101B), 100 + m.tm_mday);
    PRUEF_GL(vp(0x101C), 101 + m.tm_mon);
    PRUEF_GL(vp(0x101D), m.tm_year % 100);
}

static void anz_uhr(void)
{
    printf("Anzeige: Uhr vom ESP und von Hand\n");
    anz_neu(93, 122);
    sim_start(1);
    PRUEF(auf(2));
    static const time_t t0[] = {1798761599, 1772323199, 1835395199, 1835481599, 1782856800, 1767225600, 2145916799};
    for (size_t i = 0; i < sizeof(t0) / sizeof(t0[0]); i++) {   // Jahres-, Monatsende, Schalttag, je mit Übergang
        PRUEF_GL(befehl(RR_B_ORTSZEIT, (int32_t)t0[i]), RR_OK);
        sim(0.4);
        uhr_ist(t0[i]);
        sim(2);
        uhr_ist(t0[i] + 2);
    }
    for (int i = 0; i < 300; i++) {
        time_t t = 1767225600 + (time_t)(rand() % 300000) * 1200 + rand() % 30;
        PRUEF_GL(befehl(RR_B_ORTSZEIT, (int32_t)t), RR_OK);
        sim(0.3);
        uhr_ist(t);
    }
    PRUEF_GL(befehl(RR_B_ORTSZEIT, 1798761600 - 3600), RR_OK);
    sim(3600.5);
    uhr_ist(1798761600);
    PRUEF_GL(befehl(RR_B_ORTSZEIT, 5), RR_ABGELEHNT);      // vor 2026: Unsinn, die Uhr bleibt
    sim(0.3);
    uhr_ist(1798761600);
    // Von Hand: 01.01.27 00:00 -> 28.02.28 23:59
    blaettern(4);
    PRUEF(tippen(13, 12));
    PRUEF_GL(vp(0x1200), 101);
    PRUEF_GL(vp(0x1201), 101);
    PRUEF_GL(vp(0x1202), 27);
    PRUEF_GL(vp(0x1203), 100);
    for (int i = 0; i < 4; i++) PRUEF(tippen(15, 12));     // 1 -> 31 -> 28
    blaettern(14);
    PRUEF(tippen(16, 14));
    blaettern(15);
    PRUEF(tippen(18, 15));
    blaettern(16);
    PRUEF(tippen(21, 16));
    blaettern(17);
    PRUEF(tippen(23, 17));
    sim(0.3);
    PRUEF_GL(vp(0x1200), 128);
    PRUEF_GL(vp(0x1201), 102);
    PRUEF_GL(vp(0x1202), 28);
    PRUEF_GL(vp(0x1203), 123);
    PRUEF_GL(vp(0x1204), 159);
    PRUEF_GL(vp(0x101C), 101);                             // die Uhr selbst läuft noch auf dem alten Stand
    PRUEF(tippen(25, 4));
    sim(0.3);
    PRUEF(vp(0x101B) == 128 && vp(0x101C) == 102 && vp(0x101D) == 28 && vp(0x101A) == 123 && vp(0x1019) == 159);
    sim(60);
    PRUEF(vp(0x101B) == 129 && vp(0x101C) == 102 && vp(0x101A) == 100 && vp(0x1019) == 100);   // Schaltjahr
    // 31. Februar gibt es nicht
    blaettern(4);
    PRUEF(tippen(13, 12));
    PRUEF(tippen(14, 12));
    PRUEF(tippen(14, 12));
    PRUEF_GL(vp(0x1200), 131);
    PRUEF(tippen(25, 4));
    sim(0.3);
    PRUEF_GL(vp(0x101B), 129);
    ANZ_SAUBER();
}

static void anz_leitung(void)
{
    printf("Anzeige: Verlust, Störung, Neustart des Displays, ausgelasteter ESP\n");
    anz_neu(93, 122);
    sim_start(1);
    PRUEF(auf(2));
    // Neustart des Displays, kürzer als die Überwachung: VP 1001 = 0 verrät ihn
    anz_einschalten();
    PRUEF(auf(2));
    sim(0.5);
    PRUEF(vp(0x1103) == 93 && vp(0x0082) == 0x3F00 && vp(0x1100) == 2);
    // Abgezogen: der Kern arbeitet weiter und merkt es, danach ist alles wieder da
    D.da = false;
    sim(3);
    PRUEF(!or_anzeige_lebt && or_betrieb());
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    sim(3);
    anz_einschalten();
    PRUEF(auf(1));
    PRUEF(SIM_BIS(vp(0x0082) == 0x0A00, 1));
    PRUEF(tippen(11, 2));
    // Jeder zehnte Rahmen fehlt, je Richtung
    D.verlust = 100;
    for (int i = 0; i < 40; i++) {
        blaettern(4);
        taste(1);
        PRUEF(SIM_BIS(D.seite == 5 && vp(0x1000) == 0, 3));
        taste(i & 1 ? 3 : 4);
        PRUEF(SIM_BIS(vp(0x1000) == 0 && vp(0x1103) == OR_W(SOLL_KAFFEE) / 100, 3));
    }
    D.verlust = 0;
    ANZ_SAUBER();
    // Müll vom Display: kein Absturz, keine Last, danach geht es weiter
    D.da = false;
    for (int i = 0; i < 20000; i++) {
        static const uint8_t oft[] = {0x5A, 0xA5, 0x05, 0x0C, 0x82, 0x83, 0x4F, 0x4B, 0x10, 0x00, 0x03};
        for (int k = rand() % 40; k > 0; k--) or_anz_empfang(rand() % 2 ? (uint8_t)rand() : oft[(size_t)rand() % sizeof(oft)]);
        sim_schritt();
    }
    anz_einschalten();
    sim(2);
    PRUEF(auf(or_betrieb() ? 2 : 1));
    // Der ESP fragt, so schnell es geht: das Display merkt nichts davon
    long n0 = D.rahmen;
    for (int i = 0; i < 1000; i++) {
        uint8_t nutz[8];
        s3_senden(RR_EINST_LESEN, nutz, rr_pack_einst_lesen(RR_E_SOLL_KAFFEE, nutz));
        sim_schritt();
    }
    printf("  %.1f Rahmen je s ans Display\n", (D.rahmen - n0) / 10.0);
    PRUEF((D.rahmen - n0) / 10.0 > 10);
    ANZ_SAUBER();
}

static int anz_zaehlen(uint8_t art, int seite, int code)   // seit S.anz_n = 0; -1 = egal
{
    int n = 0;
    for (int i = 0; i < S.anz_n; i++)
        n += S.anz[i].art == art && (seite < 0 || S.anz[i].seite == seite) && (code < 0 || S.anz[i].taste == code);
    return n;
}

static void anz_durchreichen(void)
{
    printf("Anzeige: Durchreichen für den ESP\n");
    uint16_t w[RR_ANZ_WORTE];
    anz_neu(93, 122);
    D.da = false;
    sim_start(1);
    sim(2);
    for (int i = 0; i < RR_ANZ_WORTE; i++) w[i] = (uint16_t)(0x4100 + i * 257);
    PRUEF(!(S.st.flags & RR_FL_ANZEIGE) && S.anz_n == 0);
    PRUEF_GL(anz_schreiben(0x3000, w, 5), RR_FALSCHER_ZUSTAND);   // kein Display
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_FALSCHER_ZUSTAND);
    anz_einschalten();
    PRUEF(auf(2));
    sim(0.3);
    PRUEF((S.st.flags & (RR_FL_ANZEIGE | RR_FL_UHR)) == RR_FL_ANZEIGE);
    PRUEF(anz_zaehlen(RR_ANZ_DA, -1, 0) >= 1 && anz_zaehlen(RR_ANZ_SEITE, 2, 0) == 1);
    PRUEF_GL(befehl(RR_B_ORTSZEIT, 1798761600), RR_OK);
    sim(0.2);
    PRUEF(S.st.flags & RR_FL_UHR);
    // Werte: jede Länge kommt vollständig an
    for (uint8_t n = 1; n <= RR_ANZ_WORTE; n++) {
        for (int i = 0; i < n; i++) w[i] = (uint16_t)rand();
        PRUEF_GL(anz_schreiben((uint16_t)(0x3000 + n), w, n), RR_OK);
        sim(0.35);
        for (int i = 0; i < n; i++) PRUEF(vp((uint16_t)(0x3000 + n + i)) == w[i]);
    }
    PRUEF_GL(anz_schreiben(0x1107, w, 29), RR_OK);
    PRUEF_GL(anz_schreiben(0x3FE0, w, 32), RR_FALSCHER_ZUSTAND);   // der vorige läuft noch
    sim(0.35);
    PRUEF_GL(anz_schreiben(0x3FE0, w, 32), RR_OK);
    sim(0.35);
    PRUEF(vp(0x1107) == w[0] && vp(0x1123) == w[28] && vp(0x3FFF) == w[31]);
    // Fremde Bereiche: jede VP mit jeder Länge genau so beurteilt wie im gemeinsamen Kopf, und nichts davon erreicht das Display
    long anders = 0;
    for (uint32_t v = 0; v < 0x10000; v += v > 0x0FF0 && v < 0x1130 ? 1 : 13)
        for (int n = 0; n <= 2 + 2 * RR_ANZ_WORTE + 2; n++) {
            uint8_t p[2 + 2 * RR_ANZ_WORTE + 2] = {(uint8_t)v, (uint8_t)(v >> 8)};
            bool soll = n >= 4 && n % 2 == 0 && n <= 2 + 2 * RR_ANZ_WORTE && rr_anz_vp_erlaubt((uint16_t)v, (uint8_t)((n - 2) / 2));
            if (!soll && or_anzeige_schreiben(p, (uint8_t)n) != RR_ABGELEHNT) anders++;
        }
    PRUEF_GL(anders, 0);
    sim(0.5);
    ANZ_SAUBER();
    // Tasten: mit der Seite, auf der sie gedrückt wurden, jede genau einmal
    blaettern(4);
    sim(0.3);
    S.anz_n = 0;
    PRUEF(tippen(26, 4) && tippen(44, 4) && tippen(100, 4));
    PRUEF(anz_zaehlen(RR_ANZ_TASTE, 4, 26) == 1 && anz_zaehlen(RR_ANZ_TASTE, 4, 44) == 1 && anz_zaehlen(RR_ANZ_TASTE, 4, 100) == 1);
    PRUEF_GL(anz_zaehlen(RR_ANZ_TASTE, -1, -1), 3);
    PRUEF_GL(befehl(RR_B_ANZEIGE_KALENDER, 1), RR_OK);
    sim(0.3);
    PRUEF_GL(vp(0x1102), 1);
    PRUEF_GL(befehl(RR_B_ANZEIGE_KALENDER, 2), RR_GRENZE);
    PRUEF_GL(befehl(RR_B_ANZEIGE_KALENDER, 0), RR_OK);
    sim(0.3);
    PRUEF_GL(vp(0x1102), 0);
    // Seiten des ESP
    for (int s = -1; s < 300; s++) {
        bool darf = s >= 0 && s < 256 && rr_anz_seite_esp((uint8_t)s);
        int e = befehl(RR_B_ANZEIGE_SEITE, s);
        PRUEF_GL(e, darf ? RR_OK : RR_ABGELEHNT);
        if (darf) PRUEF(auf((uint16_t)s));
        if (darf) sim(0.25);
    }
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_OK);
    PRUEF(auf(25));
    sim(0.2);
    S.anz_n = 0;
    sim(62);                                               // Rückfall wie bei den eigenen Menüs, der ESP erfährt es
    PRUEF(D.seite == 2 && anz_zaehlen(RR_ANZ_SEITE, 2, 0) == 1);
    PRUEF(tippen(1, 5));                                   // von den eigenen Einstellseiten holt der ESP niemanden weg
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_FALSCHER_ZUSTAND);
    PRUEF(tippen(47, 2));
    // Bezug, Hinweis, Fehler (auch weggeblättert), Standby gehen vor
    S.m.hebel = true;
    PRUEF(auf(3));
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_FALSCHER_ZUSTAND);
    S.m.hebel = false;
    sim(3);
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_FALSCHER_ZUSTAND);   // der Shot-Timer steht noch
    sim(4);
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_OK);
    PRUEF(auf(25));
    S.m.hebel = true;                                      // Bezug verdrängt die Seite des ESP sofort
    PRUEF(auf(3));
    S.m.hebel = false;
    sim(8);
    or_fehler(RR_F_KEIN_ANSTIEG_KAFFEE, 0);
    PRUEF(auf(66));
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_FALSCHER_ZUSTAND);
    blaettern(2);
    sim(0.3);
    for (int i = 0; i < 70; i++) {
        PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 4), RR_FALSCHER_ZUSTAND);
        sim(1);
        if (D.seite == 66) break;
    }
    PRUEF_GL(D.seite, 66);                                 // der Fehler meldet sich trotz ESP wieder
    sim(1801);
    PRUEF(tippen(48, 1));
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 25), RR_FALSCHER_ZUSTAND);
    PRUEF(tippen(11, 2));
    // Lader: Seite 88 steht, bevor es losgeht, und nichts holt sie wieder weg
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    sim(1);
    or_hd.lader = 1;
    PRUEF_GL(befehl(RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE), RR_OK);
    while (!or_neustart_noetig() && S.jetzt < 0xFFFFFF00u) sim_schritt();
    PRUEF_GL(D.seite, RR_SEITE_UPDATE);
    taste(11);
    sim(1);
    PRUEF(D.seite == RR_SEITE_UPDATE && or_zustand == RR_Z_STANDBY);
    or_hd.lader = 0;
    // Service: jede Taste beendet ihn
    sim_start(4);
    sim(2);
    PRUEF_GL(befehl(RR_B_SERVICE, 1), RR_OK);
    PRUEF_GL(befehl(RR_B_AUSGANG, 1), RR_OK);
    sim(0.2);
    PRUEF(S.aus != 0);
    taste(48);
    sim(0.2);
    PRUEF(S.aus == 0 && or_zustand == RR_Z_STANDBY && vp(0x1000) == 0);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(auf(2));
    sim(1);
    // ESP fällt weg, während seine Seite steht und ein Auftrag läuft
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 26), RR_OK);
    PRUEF(auf(26));
    sim(0.2);
    PRUEF_GL(anz_schreiben(0x3100, w, 32), RR_OK);
    S.s3 = false;
    PRUEF(SIM_BIS(D.seite == 39, 2));
    sim(0.3);
    PRUEF(vp(0x3100) == w[0] && vp(0x311F) == w[31]);      // Angenommenes geht noch hinaus, danach ist Ruhe
    PRUEF(tippen(102, 4) && tippen(100, 39) && tippen(48, 4) && tippen(26, 39) && tippen(43, 4) && tippen(26, 39));
    PRUEF(tippen(10, 1) && tippen(11, 2));
    S.anz_n = 0;
    S.s3 = true;
    sim(0.5);
    PRUEF(anz_zaehlen(RR_ANZ_DA, -1, 0) == 1 && anz_zaehlen(RR_ANZ_SEITE, 2, 0) == 1);
    // ESP neu gestartet (HALLO) und Display neu gestartet: jedes Mal „da“
    uint8_t nutz[8];
    s3_senden(RR_HALLO, nutz, rr_pack_hallo(1, nutz));
    sim(0.3);
    PRUEF_GL(anz_zaehlen(RR_ANZ_DA, -1, 0), 2);
    anz_einschalten();
    PRUEF(auf(2));
    sim(0.5);
    PRUEF(anz_zaehlen(RR_ANZ_DA, -1, 0) >= 3 && anz_zaehlen(RR_ANZ_WEG, -1, 0) == 0);
    int weg = or_anzeige_weg;
    D.da = false;
    sim(3);
    PRUEF(anz_zaehlen(RR_ANZ_WEG, -1, 0) == 1 && !(S.st.flags & RR_FL_ANZEIGE));
    PRUEF_GL(or_anzeige_weg, weg + 1);
    anz_einschalten();
    PRUEF(auf(2));
    ANZ_SAUBER();
    // Dauerfeuer: der ESP schreibt jeden Takt 32 Worte und verlangt dauernd andere Seiten. Werte, Tasten und STATUS laufen weiter
    blaettern(4);
    sim(1);
    D.werte_zeit = D.werte_luecke = 0;
    int langsam = 0;
    for (int i = 0; i < 6000; i++) {
        uint8_t p[RR_NUTZ_MAX];
        s3_senden(RR_ANZ_SCHREIBEN, p, rr_pack_anz_schreiben(0x3200, w, 32, p));
        if (i % 3 == 0) s3_senden(RR_BEFEHL, p, rr_pack_befehl(RR_B_ANZEIGE_SEITE, i % 2 ? 25 : 26, p));
        if (i % 60 == 0) taste(9);
        if (i % 60 == 40) langsam += vp(0x1000) != 0;
        sim_schritt();
    }
    printf("  Dauerfeuer des ESP: Werte des Kerns höchstens %u ms auseinander, %d Tasten zu langsam\n", D.werte_luecke, langsam);
    PRUEF(D.werte_luecke <= 500 && langsam == 0);
    or_fehler(RR_F_KEIN_ANSTIEG_KAFFEE, 0);
    PRUEF(auf(66));
    ANZ_SAUBER();
    // Vor der Einrichtung: Seite 60 führt ins WLAN und wieder zurück
    sim_neu(20, 20, 1.4);
    anz_einschalten();
    sim_start(1);
    PRUEF(auf(60));
    sim(0.3);
    PRUEF(tippen(100, 60) && anz_zaehlen(RR_ANZ_TASTE, 60, 100) == 1);
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 27), RR_OK);
    PRUEF(auf(27));
    sim(0.2);
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 4), RR_OK);        // ein Menü gibt es noch nicht
    PRUEF(auf(60));
    S.s3 = false;
    sim(1.5);
    PRUEF(tippen(100, 39) && tippen(102, 60));
    PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0);
    ANZ_SAUBER();
}

// „Shots“, die verschobenen Seiten und „Datum / Uhrzeit“: Seiten und Tasten des großen Satzes, der Kern bleibt wie er ist
static void anz_shots_wege(void)
{
    printf("Anzeige: Wege von „Shots“, „Anzeigen“ und Datum\n");
    anz_neu(93, 122);
    sim_start(1);
    PRUEF(auf(2));
    sim(1);
    S.anz_n = 0;
    // Leiste auf Seite 2 und Menüzeile: Die Taste geht an den ESP, der darf 26 verlangen
    PRUEF(tippen(180, 2) && anz_zaehlen(RR_ANZ_TASTE, 2, 180) == 1);
    PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 26), RR_OK);
    PRUEF(auf(26));
    sim(0.3);
    uint16_t w[4] = {1, 2, 3, 4};
    PRUEF_GL(anz_schreiben(0x3900, w, 4), RR_OK);
    sim(0.3);
    PRUEF(vp(0x3903) == 4);
    blaettern(4);
    sim(0.3);
    PRUEF(tippen(181, 4) && anz_zaehlen(RR_ANZ_TASTE, 4, 181) == 1);
    // „Anzeigen“, „Kleines Display“, „Zustand“: Das Display wechselt selbst, der ESP erfährt es. Verlangen darf er von dort nichts
    static const uint8_t SELBST[3] = {55, 52, 53};
    for (int i = 0; i < 3; i++) {
        blaettern(SELBST[i]);
        sim(0.5);
        PRUEF(D.seite == SELBST[i] && anz_zaehlen(RR_ANZ_SEITE, SELBST[i], 0) == 1);
        PRUEF_GL(befehl(RR_B_ANZEIGE_SEITE, 4), RR_FALSCHER_ZUSTAND);
    }
    blaettern(99);                                          // Shot-Ziel: − und + gehen an den ESP
    sim(0.5);
    PRUEF(tippen(201, 99) && anz_zaehlen(RR_ANZ_TASTE, 99, 201) == 1);
    // „Datum / Uhrzeit“ ohne ESP: Auf 39 weist der Kern jede Taste ab, deshalb erst die eigene Seite 56 des Displays
    blaettern(39);
    sim(0.5);
    PRUEF(!tippen(13, 12));
    blaettern(56);
    sim(0.5);
    PRUEF(tippen(13, 12));
}

static void anz_standby_regel(void)
{
    printf("Anzeige: Standby nach 15 min nur, wenn ESP und Display schweigen\n");
    anz_neu(93, 122);
    ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
    sim_start(1);
    sim(5);
    S.s3 = false;
    sim(1000);
    PRUEF(or_betrieb());                                   // das Display ist da
    D.da = false;
    sim(880);
    PRUEF(or_betrieb());
    sim(30);
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    // Nur der ESP da: auch dann läuft sie weiter
    S.s3 = true;
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    sim(1000);
    PRUEF(or_betrieb());
    // ECO: jede Berührung weckt
    anz_einschalten();
    PRUEF(auf(2));
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 600));
    PRUEF_GL(befehl(RR_B_ECO, 1), RR_OK);
    sim(1);
    PRUEF_GL(D.seite, 2);
    blaettern(4);
    sim(0.3);
    PRUEF(or_zustand == RR_Z_AUFHEIZEN || or_zustand == RR_Z_BEREIT);
    SAUBER();
}

static void test_anzeige(void)
{
    anz_start();
    anz_licht();
    anz_temperatur();
    anz_einheit();
    anz_schoner();
    anz_menue();
    anz_ein_aus_ohne_esp();
    anz_dampf_aus();
    anz_auswahl();
    anz_bezug();
    anz_fehler();
    anz_weiter_fuellen();
    anz_shots_wege();
    anz_uhr();
    anz_leitung();
    anz_durchreichen();
    anz_standby_regel();
    sim_anzeige = NULL;
    ne_frei(D.e);
    D.e = NULL;
}
