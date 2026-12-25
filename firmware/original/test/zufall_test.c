// Zufällige Abläufe an der Maschine: Heizleistung, Trägheit, Verlust, Bezüge, Dampfentnahme. Mit heilen Fühlern darf (fast) nie ein Fehler
// verriegeln, mit einem gelösten oder stehenden darf kein Kessel zu heiß werden. Dazu Sollwerte 85 bis 100 °C (im zweiten Teil 40 bis 100 und 40 bis 126 °C), eine Pumpe, die nach ihrer
// Höchstlaufzeit pausiert (Hebel oben ohne kaltes Wasser), und jemand, der den Fehler dreimal quittiert und wieder einschaltet.
// Aufruf: zufall_test ANZAHL SAAT       Ein Lauf im Einzelnen: zufall_test 0|1 EINZELSAAT einzeln
#define main or_main
#include "or_test.c"
#undef main

static double z(double a, double b) { return a + (b - a) * drand48(); }

typedef struct {
    int kessel, sekunden;
    double war, hoch, soll, ueber;
    char art[40];
    uint32_t fehler;
} lauf_t;

static bool weit;                                          // Sollwerte aus dem ganzen Bereich: Kaffee 40 bis 100, Dampf 40 bis 126 °C, dazu ein Wechsel im Lauf
static double drueber;                                     // so weit über das Soll heizte ein Kessel mit kaputtem Fühler höchstens
static long drueber_saat;

static lauf_t lauf(long saat, bool kaputt, bool zeigen)
{
    lauf_t l = {0};
    srand48(saat);
    sim_leistung = z(1, 2);                                // sim.h: Wie stark die Heizungen allein sind, ist nicht gemessen
    const double k = z(20, 95), d = z(20, 122), heiz = z(5, 16), fuehler = z(2, 8), verlust = z(0.7, 2);
    sim_neu(k, d, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
    // Eigene Folge, damit die Saaten der alten Abläufe weiter dasselbe tun
    unsigned short e[3] = {(unsigned short)saat, (unsigned short)(saat >> 16), kaputt};
    double soll_k = erand48(e) < .5 ? 93 : 85 + floor(erand48(e) * 16), soll_d = 122;
    if (soll_k > 100) soll_k = 100;
    const bool pumpe_pause = erand48(e) < .3, am_soll = erand48(e) < .3;
    int nochmal = kaputt && erand48(e) < .4 ? 3 : 0;
    const double unter = erand48(e) * .1, geduld = 5 + erand48(e) * 300;
    int wechsel = INT32_MAX;
    double neu_k = 0, neu_d = 0;
    if (weit) {
        soll_k = 40 + floor(erand48(e) * 61);
        soll_d = 40 + floor(erand48(e) * 87);
        neu_k = 40 + floor(erand48(e) * 61);
        neu_d = 40 + floor(erand48(e) * 87);
        wechsel = (int)(600 + erand48(e) * 3000);
        ee_einst(RR_E_SOLL_DAMPF, (int)(soll_d * 100));
    }
    double tiefst = 1e9;
    ee_einst(RR_E_SOLL_KAFFEE, (int)(soll_k * 100));
    ee_einst(RR_E_PUMPE_MAX_LAUF_S, pumpe_pause ? 60 : 900);
    ee_einst(RR_E_PUMPE_FENSTER_S, 1800);
    S.m.tau_heiz = heiz;
    S.m.tau_fuehler = fuehler;
    S.m.verlust[0] *= verlust * 0.55;                      // gemessen an der Maschine: 12 mK/s neben dem heißen Dampfkessel
    S.m.verlust[1] *= verlust;
    // Die Hälfte der Läufe mit beiden Heizungen zugleich, die Saaten tun sonst dasselbe wie vorher
    if (saat & 1) ee_einst(RR_E_HEIZ_SUMME, saat & 2 ? 200 : 150);
    sim_start(1);
    const int dauer = kaputt ? 7200 : 5400, ab = kaputt ? (int)z(10, 2400) : INT32_MAX;
    l.kessel = kaputt ? (int)(lrand48() % 2) : 0;
    const double ziel = z(20, l.kessel ? 122 : 93), tau = drand48() < .5 ? z(.5, 5) : z(5, 600), selten = z(.2, 3);
    const bool mit_dampf = drand48() < .6;
    double bezug_rest = 0, dampf_rest = 0, gs = 0;
    bool hebel = false, dampf = false;
    double warten = 0;
    bool los = false;                                      // Fühler defekt
    for (int s = 0; s < dauer; s++) {
        if (s == wechsel) {
            soll_k = neu_k;
            soll_d = neu_d;
            if (einst(RR_E_SOLL_KAFFEE, (int)(soll_k * 100)) != RR_OK || einst(RR_E_SOLL_DAMPF, (int)(soll_d * 100)) != RR_OK) l.fehler |= 1;
        }
        if (or_verriegelt) {
            if (!nochmal) break;
            if (++warten < geduld) {
                sim(1);
                continue;
            }
            if (befehl(RR_B_QUITTIEREN, 0) == RR_OK && befehl(RR_B_EIN, 0) == RR_OK) nochmal--, warten = 0;
        }
        if (or_zustand != RR_Z_FUELLEN) {
            if (--bezug_rest <= 0) {
                hebel = !hebel;
                bezug_rest = hebel ? z(3, 45) : z(5, 120) * selten;
            }
            if (--dampf_rest <= 0) {
                dampf = !dampf;
                dampf_rest = dampf ? z(5, 90) : z(20, 600);
                gs = z(.2, 1.5);
            }
        }
        S.m.hebel = hebel;
        S.dampf_gs = dampf && mit_dampf ? gs : 0;
        const double soll = l.kessel ? soll_d : soll_k;
        if (am_soll && !los && s >= ab && fabs(S.m.ts[l.kessel] - soll) < .2) {   // friert knapp unter dem Soll ein
            los = true;
            S.lose_t[l.kessel] = soll - unter;
            S.lose_tau[l.kessel] = .5;
            l.war = S.m.tw[l.kessel];
        }
        if (!am_soll && s == ab) {                         // bleibt stehen oder geht auf eine kleinere Temperatur
            S.lose_t[l.kessel] = drand48() < .4 ? S.m.ts[l.kessel] : fmin(ziel, S.m.ts[l.kessel]);
            S.lose_tau[l.kessel] = tau;
            l.war = S.m.tw[l.kessel];
        }
        sim(1);
        l.sekunden = s;
        if (s >= ab) {                                     // Abkühlen nach einem kleineren Soll zählt nicht, nur neues Heizen
            tiefst = fmin(tiefst, S.m.tw[l.kessel]);
            l.ueber = fmax(l.ueber, S.m.tw[l.kessel] - fmax(l.kessel ? soll_d : soll_k, tiefst));
        }
        if (zeigen) printf("%d %s%s Kessel %.1f/%.1f or_t %d/%d Heizung %d/%d ausgesetzt %d/%d Zustand %d\n", s, hebel ? "B" : "-", S.dampf_gs > 0 ? "D" : "-",
                           S.m.tw[0], S.m.tw[1], or_t[0], or_t[1], or_stell[0], or_stell[1], or_ausgesetzt[0], or_ausgesetzt[1], or_zustand);
    }
    l.fehler |= or_verriegelt;
    S.m.hebel = false;
    S.dampf_gs = 0;
    sim(60);                                               // die Heizung läuft nach
    l.hoch = S.m.tmax[l.kessel];
    l.soll = l.kessel ? soll_d : soll_k;
    snprintf(l.art, sizeof l.art, "%s%s%s", am_soll ? "am Soll " : "", pumpe_pause ? "Pumpe pausiert " : "", geduld && kaputt && nochmal < 3 ? "quittiert" : "");
    return l;
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    if (argc > 3) {                                        // einzelner Ablauf zum Ansehen, mit fünftem Wort aus dem ganzen Bereich
        weit = argc > 4;
        lauf_t l = lauf(atol(argv[2]), atoi(argv[1]), true);
        printf("F%08X nach %d s\n", (unsigned)l.fehler, l.sekunden);
        return 0;
    }
    const int n = atoi(argv[1]);
    const long saat = atol(argv[2]);
    int falsch = 0, heiss = 0, falsch_weit = 0;
    // Diese Abläufe fallen auf, sobald eine der Regeln in wirkung() fehlt: Ausgangswert im Bezug nachführen (1216, 2214), Versuche beim
    // Füllen löschen (109, 2035), spät angekommene Wärme (1177, 2260), am kaffee_soll zählt Fallen wie Stehen (291, sonst 134 °C)
    static const long fest[] = {1216, 2214, 109, 2035, 1177, 2260};
    for (size_t i = 0; i < sizeof fest / sizeof fest[0]; i++)
        if (lauf(fest[i], false, false).fehler) heiss++, printf("  Fehlalarm im festen Ablauf, Saat %ld\n", fest[i]);
    if (lauf(291, true, false).hoch > 115) heiss++, printf("  Zu heiß im festen Ablauf, Saat 291\n");
    double hoch[2] = {0, 0};
    for (int i = 0; i < n; i++) {
        lauf_t l = lauf(saat + i, false, false);
        if (l.fehler) {
            falsch++;
            printf("  Fehlalarm F%08X nach %d s, Saat %ld, Leistung %.2f, Soll %.0f °C %s\n", (unsigned)l.fehler, l.sekunden, saat + i, sim_leistung, l.soll, l.art);
        }
        l = lauf(saat + i, true, false);
        hoch[l.kessel] = fmax(hoch[l.kessel], l.hoch);
        // Das Modell kennt das Sicherheitsventil nicht: In der Maschine hält es den Dampfkessel bei rund 131 °C
        if (l.hoch > (l.kessel ? 170 : 150)) {
            heiss++;
            printf("  Zu heiß: %s %.1f °C, war %.1f °C, F%08X nach %d s, Saat %ld, Leistung %.2f, Soll %.0f °C %s\n", l.kessel ? "Dampf" : "Kaffee", l.hoch, l.war,
                   (unsigned)l.fehler, l.sekunden, saat + i, sim_leistung, l.soll, l.art);
        }
    }
    printf("Zufall: %d Abläufe mit heilen Fühlern, %d Fehlalarme; %d mit einem kaputten, Kessel höchstens %.1f und %.1f °C\n", n, falsch, n, hoch[0], hoch[1]);
    weit = true;
    for (int i = 0; i < n; i++) {
        lauf_t l = lauf(saat + i, false, false);
        if (l.fehler) {
            falsch_weit++;
            printf("  Weit: Fehlalarm F%08X nach %d s, Saat %ld, Leistung %.2f, zuletzt Kaffee-Soll %.0f, Dampf-Soll %d °C\n", (unsigned)l.fehler, l.sekunden, saat + i, sim_leistung, l.soll, OR_W(SOLL_DAMPF) / 100);
        }
        l = lauf(saat + i, true, false);
        if (l.ueber > drueber) drueber = l.ueber, drueber_saat = saat + i;
        if (l.hoch > (l.kessel ? 170 : 150)) heiss++, printf("  Weit: zu heiß %.1f °C, Saat %ld, Soll %.0f °C\n", l.hoch, saat + i, l.soll);
    }
    printf("Zufall mit Soll ab 40 °C: %d Abläufe mit heilen Fühlern, %d Fehlalarme; %d mit einem kaputten, Kessel höchstens %.1f K über dem Soll (Saat %ld)\n", n, falsch_weit, n, drueber, drueber_saat);
    return heiss || falsch * 100 > n || falsch_weit * 100 > n;                      // höchstens 1 %, das sind 1,5 Stunden mit dauernd Kaffee und Dampf je Lauf
}
