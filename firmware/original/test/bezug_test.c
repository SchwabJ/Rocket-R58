// Bezug und Milch zugleich, am Modell der echten Maschine. Die Parameter sind an die Messung (bezug_messung.h) und an die vier
// Sollsprünge (firmware/n/test/lernen_messung.h) angepasst.
//
// Jeder Kessel hat zwei Zonen: die am Fühler, wo das kalte Wasser ankommt, und den Rest, wo der größere Teil der Heizung sitzt. Darum fällt
// die Anzeige im Bezug um 7 K, obwohl der Rest des Kessels heiß bleibt, und steigt nach dem Bezug ohne jede Heizung wieder. Die Messung
// legt den Kaffeekessel nicht eindeutig fest: Zwei Sätze passen gleich gut, beide müssen bestehen.
#include <stdlib.h>

#include "bezug_messung.h"
#include "sim.h"

static int geprueft, fehler;
#define PRUEF(b) (geprueft++, (b) ? (void)0 : (fehler++, (void)printf("FEHLER Zeile %d: %s\n", __LINE__, #b)))

#define KALT 20.0                 // °C, zulaufendes Wasser (angenommen)
typedef struct {
    double tempo, tot, tau_heiz;  // K/s bei 100 %, Totzeit und Zeitkonstante der Heizung in s
    double zone;                  // Anteil des Wassers am Fühler
    double misch, misch_fluss;    // s, Ausgleich zwischen den Zonen, ohne und mit Durchfluss
    double tau_fuehler;
    double verlust;               // K/s am Soll
    double heiz_zone;             // Anteil der Heizung am Fühler
    double fluss_ab, fluss_1, fluss_1_s, fluss_2;   // kaltes Wasser: ab, Anteil des Kessels je s, so lange, danach
} kessel_t;
static const kessel_t KAFFEE_M[2] = {
    {.5811, 3.77, .50, .580, 3.73, 14.34, 2.35, .0634, .120, 5.02, .0118, 8.31, .0027},
    {.5988, 5.46, .50, .445, 10.09, 14.14, .70, .0659, .401, 6.07, .0097, 9.64, .0039},
};
static const kessel_t DAMPF_M = {.4196, .17, .30, .600, 13.25, 13.25, 2.33, .0272, .607, 0, 0, 0, 0};
// Dieselbe Maschine, an den ganz offenen Hahn angepasst (HAHN_MESSUNG): mehr Verlust, die Zonen gleichen sich langsamer aus
static const kessel_t DAMPF_HAHN = {.395, .177, .479, .570, 17.0, 17.0, 3.03, .040, .398, 0, 0, 0, 0};
static const double G_HAHN[2][3] = {{.994, 5.7, .368}, {1.018, 3.0, .328}};   // je Satz: K/s bei 122 °C beim Öffnen, so viele s, danach
#define HAHN_ZU 77.0
// Dampfentnahme in K/s des ganzen Kessels bei 122 °C: Lanze primen, Milch neben dem Bezug, Milch danach, zweite Milch
#define G_PRIMEN .911
#define G_MILCH .268
#define G_MILCH_NACH .369
#define G_MILCH_2 .386

typedef struct { double q, tz, tb, ts, vor[1000]; int i; } zustand_t;
static zustand_t Z[2];
static kessel_t P[2];
static double fluss, dampf;       // 1/s, K/s

static void setzen(double tk, double td)
{
    for (int i = 0; i < 2; i++) {
        memset(&Z[i], 0, sizeof Z[i]);
        Z[i].tz = Z[i].tb = Z[i].ts = i ? td : tk;
    }
}

static void schritt(int i, double u, double w, double g, double dt)
{
    zustand_t *z = &Z[i];
    const kessel_t *p = &P[i];
    const int n = (int)(p->tot / dt + .5);
    z->vor[z->i] = u;
    z->q += (z->vor[(z->i + 1000 - n) % 1000] * p->tempo - z->q) * dt / p->tau_heiz;
    z->i = (z->i + 1) % 1000;
    const double f = p->zone, x = (z->tb - z->tz) / (w > 0 ? p->misch_fluss : p->misch), v = p->verlust * (z->tb - 25) / (i ? 98 : 71);
    const double dz = w * (KALT - z->tz) / f + x + (z->q * p->heiz_zone - g) / f - v;
    const double db = (w * (z->tz - z->tb) - x * f + z->q * (1 - p->heiz_zone)) / (1 - f) - v;
    z->tz += dz * dt;
    z->tb += db * dt;
    z->ts += (z->tz - z->ts) * dt / p->tau_fuehler;
}

static double druck(double t) { return exp(17.62 * t / (243.12 + t) - 17.62 * 122 / (243.12 + 122)); }

static void kessel(uint8_t a, double dt)
{
    schritt(0, (a & OR_A_SSR_KAFFEE) != 0, fluss, 0, dt);
    schritt(1, (a & OR_A_SSR_DAMPF) != 0, 0, dampf * druck(Z[1].tz), dt);
    for (int i = 0; i < 2; i++) {
        S.m.ts[i] = Z[i].ts;
        S.m.tw[i] = Z[i].tb;
    }
}

static double fluss_bei(double x, double dauer)
{
    const kessel_t *p = &P[0];
    return x < p->fluss_ab || x >= dauer ? 0 : x < p->fluss_ab + p->fluss_1_s ? p->fluss_1 : p->fluss_2;
}

// ------------------------------------------------------------------ Modell gegen Messung: gemessene Stellgrößen hinein, Temperaturen vergleichen
static void test_modell(void)
{
    const int n = sizeof BEZUG_MESSUNG / sizeof BEZUG_MESSUNG[0];
    P[1] = DAMPF_M;
    for (int m = 0; m < 2; m++) {
        double e[2] = {0, 0}, gr[2] = {0, 0}, x = BEZUG_MESSUNG[0][0] * .1;
        int k = 0;
        P[0] = KAFFEE_M[m];
        setzen(BEZUG_MESSUNG[0][1] * .01, BEZUG_MESSUNG[0][2] * .01);
        for (int i = 0; i < 2; i++) {            // die Heizung hält gerade die Temperatur
            Z[i].q = .12 * P[i].tempo;
            for (int j = 0; j < 1000; j++) Z[i].vor[j] = .12;
        }
        for (int r = 0; r < n; r++) {
            for (; x < BEZUG_MESSUNG[r][0] * .1; x += .01) {
                const double g = x < -4.9 ? 0 : x < -2 ? G_PRIMEN : x < 28.5 ? G_MILCH : x < 57.3 ? G_MILCH_NACH : x < 61.5 || x > 103.8 ? 0 : G_MILCH_2;
                schritt(0, BEZUG_MESSUNG[r][3] * .01, x < 0 ? 0 : fluss_bei(x, 28.4), 0, .01);
                schritt(1, BEZUG_MESSUNG[r][4] * .01, 0, g * druck(Z[1].tz), .01);
            }
            for (int i = 0; i < 2 && x < 119; i++) {
                const double d = Z[i].ts - BEZUG_MESSUNG[r][1 + i] * .01;
                e[i] += d * d;
                if (fabs(d) > gr[i]) gr[i] = fabs(d);
                k += i;
            }
        }
        printf("Modell %d gegen Messung: Kaffee %.2f K im Mittel (höchstens %.1f), Dampf %.2f K (%.1f)\n", m + 1, sqrt(e[0] / k), gr[0], sqrt(e[1] / k), gr[1]);
        PRUEF(sqrt(e[0] / k) < .45 && sqrt(e[1] / k) < .25 && gr[0] < 1.8);
    }
}

// ------------------------------------------------------------------ Ganze Abläufe mit dem Kern
typedef struct {
    const char *name;
    double soll_k, soll_d, dauer, milch, leistung, traege, wasser;   // milch 1 wie gemessen, dauer in s
    int bezuege;
    bool primen;
    int summe;                    // heiz_summe_prozent, 0 = Werk
} fall_t;
typedef struct { double tief, ueber, dampf, dampf_ende, ruhig, heiss, pause_k, pause_d; } erg_t;
static double noetig[2];          // schlechtester Wert über alle Fälle: Überschwingen, Temperatur im Kessel

// Jeder Fall beginnt am Soll und in Ruhe: 20 s ohne Kontrollpuls und Pause. Den Bezug aus dem Puls und aus der Pause prüft test_pause_puls()
static bool in_ruhe(double soll_k, double soll_d)
{
    int n = 0;
    for (int i = 0; i < 60000 && n < 2000; i++) {
        sim_schritt();
        n = !or_puls && !or_ausgesetzt[0] && !or_ausgesetzt[1] && fabs(or_t[0] * .01 - soll_k) < .15 && fabs(or_t[1] * .01 - soll_d) < .5 ? n + 1 : 0;
    }
    return n >= 2000;
}

static erg_t lauf(int m, const fall_t *f)
{
    erg_t e = {999, -999, 999, 0, 0, 0, 0, 0};
    P[0] = KAFFEE_M[m];
    P[1] = DAMPF_M;
    for (int i = 0; i < 2; i++) {
        P[i].tempo *= f->leistung;
        P[i].tot *= f->traege;
        P[i].tau_heiz *= f->traege;
        P[i].misch *= f->traege;
        P[i].misch_fluss *= f->traege;
        P[i].tau_fuehler *= f->traege;
    }
    P[0].fluss_1 *= f->wasser;
    P[0].fluss_2 *= f->wasser;
    // So fährt die Maschine
    static const int32_t W[][2] = {{RR_E_KENNLINIE_BELEGT, 1}, {RR_E_VORSTEUER_PROZENT, 70}, {RR_E_K_KP, 15364}, {RR_E_K_KI, 384}, {RR_E_K_KD, 63760},
                                   {RR_E_D_KP, 31491}, {RR_E_D_KI, 820}, {RR_E_D_KD, 75579}};
    sim_neu(f->soll_k, f->soll_d, 1.4);
    S.m.rauschen = .001;
    for (size_t i = 0; i < sizeof W / sizeof W[0]; i++) ee_einst((uint16_t)W[i][0], W[i][1]);
    ee_einst(RR_E_SOLL_KAFFEE, lround(f->soll_k * 100));
    ee_einst(RR_E_SOLL_DAMPF, lround(f->soll_d * 100));
    if (f->summe) ee_einst(RR_E_HEIZ_SUMME, f->summe);
    setzen(f->soll_k, f->soll_d);
    fluss = dampf = 0;
    sim_kessel = kessel;
    sim_start(1);
    sim(400);
    // Steht der Wert im Halten zu ruhig, prüft der Wächter mit einer Pause, ob der Fühler lebt (or_waechter.c, K3). Nicht hier messen
    PRUEF(in_ruhe(f->soll_k, f->soll_d));
    for (int b = 0; b < f->bezuege; b++) {
        const double ende = b < f->bezuege - 1 ? f->dauer + 60 : 180;
        for (double x = f->primen && !b ? -6 : 0; x < ende; x += .01) {
            S.m.hebel = x >= 0 && x < f->dauer;
            fluss = fluss_bei(x, f->dauer);
            dampf = f->milch * (x < -5.9 ? 0 : x < -3 ? G_PRIMEN : x < f->dauer ? G_MILCH : x < f->dauer + 28.8 ? G_MILCH_NACH : 0);
            sim_schritt();
            const double k = or_t[0] * .01, d = or_t[1] * .01;
            if (k < e.tief && x < f->dauer + 3) e.tief = k;
            if (k - f->soll_k > e.ueber && x > f->dauer) e.ueber = k - f->soll_k;
            if (d < e.dampf) e.dampf = d;
            if (x < f->dauer && !b) e.dampf_ende = d;
            if (Z[0].tb > e.heiss) e.heiss = Z[0].tb;
            if (x > f->dauer && x < f->dauer + 90 && fabs(k - f->soll_k) > .5) e.ruhig = x - f->dauer;
            e.pause_k += or_ausgesetzt[0] ? .01 : 0;
            e.pause_d += or_ausgesetzt[1] ? .01 : 0;
        }
    }
    printf("  %-34s %d | Kaffee tief %5.1f  über Soll %+4.1f  ±0,5 K nach %2.0f s  Wasser höchstens %5.1f | Dampf tief %5.1f  Bezugsende %5.1f | Pause %2.0f/%2.0f s | beide %4.1f s\n", f->name, m + 1, e.tief,
           e.ueber, e.ruhig, e.heiss, e.dampf, e.dampf_ende, e.pause_k, e.pause_d, S.beide_n * .01);
    PRUEF(f->summe > 100 || !S.beide_n);
    PRUEF(!or_verriegelt && !S.inv && !S.rahmen_falsch);
    if (S.inv) printf("%s\n", S.inv_text);
    if (e.ueber > noetig[0]) noetig[0] = e.ueber;
    if (e.heiss > noetig[1]) noetig[1] = e.heiss;
    return e;
}

#define HOCH (OR_SOLL_KAFFEE_MAX / 100.0)
static void test_ziel(void)
{
    // Gemessen mit 1.7: Kaffee tief 88,9, über Soll +2,4, Dampf tief 114,0
    static const fall_t F[] = {{"wie gemessen", 96, 123, 27.5, 1, 1, 1, 1, 1, true, 0}, {"ohne Milch", 96, 123, 27.5, 0, 1, 1, 1, 1, false, 0},
                               {"Soll 90", 90, 123, 27.5, 1, 1, 1, 1, 1, false, 0}, {"höchstes Soll", HOCH, 123, 27.5, 1, 1, 1, 1, 1, false, 0}};
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++)
        for (int m = 0; m < 2; m++) {
            const erg_t e = lauf(m, &F[i]);
            PRUEF(e.ueber < 1);
            PRUEF(e.tief > F[i].soll_k - 8 && e.ruhig < 40);
            PRUEF(e.dampf > (F[i].milch > 0 ? 115 : 122) && e.dampf_ende > (F[i].milch > 0 ? 116.5 : 122));
        }
}

static void test_robust(void)
{
    static const fall_t F[] = {
        {"30 % mehr Leistung", 96, 123, 27.5, 1, 1.3, 1, 1, 1, false, 0}, {"30 % weniger Leistung", 96, 123, 27.5, 1, .7, 1, 1, 1, false, 0},
        {"30 % träger", 96, 123, 27.5, 1, 1, 1.3, 1, 1, false, 0},        {"30 % flinker", 96, 123, 27.5, 1, 1, .7, 1, 1, false, 0},
        {"40 % weniger Wasser", 96, 123, 27.5, 1, 1, 1, .6, 1, false, 0}, {"40 % mehr Wasser", 96, 123, 27.5, 1, 1, 1, 1.4, 1, false, 0},
        {"Bezug 20 s", 96, 123, 20, 1, 1, 1, 1, 1, false, 0},             {"Bezug 35 s", 96, 123, 35, 1, 1, 1, 1, 1, false, 0},
        {"drei Bezüge, wenig Milch", 96, 123, 27.5, .5, 1, 1, 1, 3, false, 0}, {"drei Bezüge ohne Milch", 96, 123, 27.5, 0, 1, 1, 1, 3, false, 0},
        {"höchstes Soll, mehr Leistung", HOCH, 123, 27.5, 0, 1.3, 1, 1, 3, false, 0}, {"dazu 40 % weniger Wasser", HOCH, 123, 27.5, 0, 1.3, 1, .6, 1, false, 0}};
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++)
        for (int m = 0; m < 2; m++) {
            const erg_t e = lauf(m, &F[i]);
            PRUEF(e.ueber < (F[i].leistung > 1 && F[i].wasser < 1 ? 3 : 2) && F[i].soll_k + e.ueber < OR_TMAX_KAFFEE * .01 - 2);
        }
    // Hebel nur kurz oben, im Modell noch ohne Durchfluss: Die Vorsteuerung wärmt, ohne dass kaltes Wasser kommt
    static const fall_t L[] = {{"Leerbezug 5 s", 96, 123, 5, 0, 1, 1, 1, 1, false, 0}, {"höchstes Soll, Leerbezug 5 s", HOCH, 123, 5, 0, 1.3, 1, 1, 1, false, 0},
                               {"Leerbezug 10 s", 96, 123, 10, 0, 1, 1, 1, 1, false, 0}};
    for (size_t i = 0; i < sizeof L / sizeof L[0]; i++)
        for (int m = 0; m < 2; m++) {
            const erg_t e = lauf(m, &L[i]);
            PRUEF(e.ueber < 3 && L[i].soll_k + e.ueber < OR_TMAX_KAFFEE * .01 - 2);
        }
}

// ------------------------------------------------------------------ Beide Heizungen zugleich (heiz_summe_prozent)
static void test_summe(void)
{
    // Die Sicherungsregeln (Zustand, 120 s, 60 s Pause, Summe) prüft sim.c in jedem Takt
    static const int SUMME[] = {100, 178, 200};
    double tief[3][2][2] = {0};
    for (int s = 0; s < 3; s++)
        for (int m = 0; m < 2; m++) {
            char name[40];
            snprintf(name, sizeof name, "wie gemessen, Summe %d %%", SUMME[s]);
            const erg_t e = lauf(m, &(fall_t){name, 96, 123, 27.5, 1, 1, 1, 1, 1, true, SUMME[s]});
            PRUEF(e.ueber < 1 && e.tief > 88 && (s == 0) == (S.beide_n == 0));
            tief[s][m][0] = e.dampf;
            tief[s][m][1] = e.dampf_ende;
            snprintf(name, sizeof name, "drei Bezüge mit Milch, %d %%", SUMME[s]);
            const erg_t d = lauf(m, &(fall_t){name, 96, 123, 27.5, 1, 1, 1, 1, 3, false, SUMME[s]});
            PRUEF(d.ueber < 2);
            if (s) PRUEF(tief[s][m][0] > tief[0][m][0] + 1 && tief[s][m][1] > tief[0][m][1] + 2);
        }
}

// Beide Kessel verlangen dauernd alles: langer Bezug mit viel kaltem Wasser, dazu viel Dampf. An der Maschine setzt der Wächter eine Heizung,
// die nichts bewirkt, lange vor der Zeitgrenze aus (or_waechter.c, K3). Hier ist er dafür abgeschaltet: Die Zeitgrenze muss allein tragen
#define K3_AUS ((1u << (OR_P_LOSE_K - 32)) | (1u << (OR_P_LOSE_D - 32)) | (1u << (OR_P_STEHT - 32)))
static void last_start(int summe)
{
    P[0] = KAFFEE_M[0];
    P[1] = DAMPF_M;
    sim_neu(96, 123, 1.4);
    static const int32_t W[][2] = {{RR_E_KENNLINIE_BELEGT, 1}, {RR_E_SOLL_KAFFEE, 9600}, {RR_E_SOLL_DAMPF, 12300}, {RR_E_BEZUG_MAX_S, 300}, {RR_E_PUMPE_MAX_LAUF_S, 900}, {RR_E_PUMPE_FENSTER_S, 1800},
                                   {RR_E_D_KP, 31491}, {RR_E_D_KI, 820}, {RR_E_D_KD, 75579}};
    for (size_t i = 0; i < sizeof W / sizeof W[0]; i++) ee_einst((uint16_t)W[i][0], W[i][1]);
    ee_einst(RR_E_HEIZ_SUMME, summe);
    setzen(96, 123);
    fluss = dampf = 0;
    sim_kessel = kessel;
    sim_start(1);
    sim(5);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 60));
    S.m.hebel = true;
    fluss = .02;
    dampf = .45;
}
static bool beide(void) { return (S.aus & OR_A_SSR_KAFFEE) && (S.aus & OR_A_SSR_DAMPF); }
#define HEIZT (S.aus & (OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF))

static void test_grenzen(void)
{
    or_test_aus2 |= K3_AUS;
    // Zeitgrenze: 120 s zugleich, 60 s nacheinander, dann wieder. Ohne ESP genauso, die Grenze sitzt im Chip
    for (int esp = 0; esp < 2; esp++) {
        last_start(200);
        if (!esp) S.s3 = false;
        PRUEF(SIM_BIS(beide(), 15));
        const uint32_t ab = S.jetzt;
        PRUEF(SIM_BIS(S.jetzt - S.beide_zu > 2000, 200));
        const double an = (S.beide_zu - ab) / 1000.0;
        const uint32_t zu = S.beide_zu;
        PRUEF(HEIZT && or_stell[0] + or_stell[1] <= 100);        // einer heizt weiter
        PRUEF(SIM_BIS(beide(), 100));
        const double pause = (S.jetzt - zu) / 1000.0;
        printf("  Beide mit voller Last%s: %.1f s zugleich, dann %.1f s nicht\n", esp ? "" : ", ESP weg", an, pause);
        PRUEF(an > 115 && an <= 121 && pause >= 60 && pause < 64 && or_zustand == RR_Z_BEZUG);
        PRUEF(!S.inv && !or_verriegelt);
        if (S.inv) printf("%s\n", S.inv_text);
    }
    // Anteil: Bei 178 % überlappen sie sich nur 78 % der Zeit
    last_start(178);
    PRUEF(SIM_BIS(beide(), 15));
    sim(10);
    int n[2] = {0, 0};
    for (int i = 0; i < 1000; i++) {
        sim_schritt();
        n[0] += beide();
        n[1] += ((S.aus & OR_A_SSR_KAFFEE) != 0) + ((S.aus & OR_A_SSR_DAMPF) != 0);
    }
    printf("  Summe 178 %%: im Mittel %.0f %%, davon zugleich %.0f %%\n", n[1] / 10., n[0] / 10.);
    PRUEF(n[1] <= 1785 && n[1] > 1700 && n[0] <= 785 && !S.inv);
    or_test_aus2 &= ~K3_AUS;
    // Ende des Bezugs: In „Aufheizen“ wieder nacheinander, mit Pause zwischen den SSR (prüft sim.c)
    last_start(200);
    PRUEF(SIM_BIS(beide(), 15));
    sim(40);
    S.m.hebel = false;
    fluss = 0;
    PRUEF(SIM_BIS(or_zustand == RR_Z_AUFHEIZEN, 3));
    const long vor = S.beide_n;
    for (int i = 0; i < 3000 && or_zustand == RR_Z_AUFHEIZEN; i++) sim_schritt();
    PRUEF(S.beide_n == vor && !S.inv && !or_verriegelt);
    // Standby, Fehler und verfälschter Ausgang mitten darin: alles aus
    last_start(200);
    PRUEF(SIM_BIS(beide(), 15));
    PRUEF(befehl(RR_B_STANDBY, 0) == RR_OK);
    sim(.05);
    PRUEF(!HEIZT);
    last_start(200);
    PRUEF(SIM_BIS(beide(), 15));
    S.adc_zwang[0] = 65520;                                      // Fühler Kaffee offen
    PRUEF(SIM_BIS(or_verriegelt, 5) && !HEIZT && !S.inv);
    sim(5);
    PRUEF(!HEIZT);
    // Dampf darf nur bei nasser Sonde heizen, auch mit Freigabe
    last_start(200);
    PRUEF(SIM_BIS(beide(), 15));
    S.sonde_zwang = RR_S_TROCKEN;
    sim(20);
    PRUEF(!(S.aus & OR_A_SSR_DAMPF) && !S.inv);
    // Im Betrieb nicht verstellbar, Grenzen 100 bis 200
    last_start(100);
    sim(20);
    PRUEF(!S.beide_n && einst(RR_E_HEIZ_SUMME, 200) == RR_FALSCHER_ZUSTAND);
    PRUEF(befehl(RR_B_STANDBY, 0) == RR_OK && einst(RR_E_HEIZ_SUMME, 99) == RR_GRENZE && einst(RR_E_HEIZ_SUMME, 201) == RR_GRENZE);
    PRUEF(einst(RR_E_HEIZ_SUMME, 200) == RR_OK && einst_lesen(RR_E_HEIZ_SUMME) && S.ew.wert == 200);
}

// Der Dampf heizt lange allein mit dem ganzen Rest, weniger als 5 K unter Soll. Dabei darf nichts überlappen, auch kein einzelner Schritt an der
// Fenstergrenze: Er zählte als ganze Sekunde, und nach 120 s wäre die Freigabe verbraucht, wenn der nächste Bezug sie braucht
static void test_ungenutzt(void)
{
    or_test_aus2 |= K3_AUS;
    or_test_aus = ~0u & ~(1u << OR_P_EINLASS);                    // sonst meldet ein Wächter die lange Volllast ohne Anstieg
    last_start(200);
    S.m.hebel = false;
    fluss = 0;
    dampf = .37;
    sim(40);
    S.beide_n = 0;
    double voll = 0, tief = 999, k = 0;
    for (int i = 0; i < 15000; i++) {
        sim_schritt();
        voll += (or_stell[0] + or_stell[1] >= 100) / 15000.;
        tief = fmin(tief, or_t[1] * .01);
        k += or_stell[0] / 15000.;
    }
    printf("  Dampf allein am Anschlag: %.0f %% der Zeit, mindestens %.1f °C, Kaffee im Mittel %.0f %%, %.2f s beide zugleich\n", voll * 100, tief, k, S.beide_n * .01);
    PRUEF(voll > .9 && tief > 118 && k > 3 && S.beide_n == 0);
    S.m.hebel = true;
    fluss = .012;
    const uint32_t ab = S.jetzt;
    PRUEF(SIM_BIS(beide(), 12));
    printf("  Bezug danach: nach %.1f s heizen beide zugleich\n", (S.jetzt - ab) * .001);
    or_test_aus = or_test_aus2 = 0;
}

// Der Regler ist kaputt und verlangt in jedem Takt beide Heizungen: Die letzte Stelle vor den Pins hält alle Regeln trotzdem ein
static void test_falscher_regler(void)
{
    static const struct { const char *name; int summe; double tk, td; uint8_t z; bool darf; } F[] = {
        {"Summe 100, Bereit", 100, 96, 123, RR_Z_BEREIT, false}, {"Summe 200, Bereit", 200, 96, 123, RR_Z_BEREIT, true},
        {"Summe 200, Aufheizen", 200, 70, 90, RR_Z_AUFHEIZEN, false}, {"Summe 200, Standby", 200, 96, 123, RR_Z_STANDBY, false}};
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) {
        last_start(F[i].summe);
        S.m.hebel = false;
        fluss = dampf = 0;
        sim(2);
        if (F[i].z == RR_Z_STANDBY) PRUEF(befehl(RR_B_STANDBY, 0) == RR_OK);
        if (F[i].z == RR_Z_AUFHEIZEN) setzen(F[i].tk, F[i].td);
        PRUEF(SIM_BIS(or_zustand == F[i].z, 60));
        or_test_beide = 1;
        sim_schritt();                                            // Die Pause beim Wechsel macht das Fenster, nicht die Ausgangsstufe: dieser Takt zählt nicht
        S.beide_n = S.inv = 0;
        // Das Modell bleibt stehen, damit der Zustand hält
        for (int k = 0; k < 3000 && or_zustand == F[i].z; k++) {
            setzen(F[i].tk, F[i].td);
            sim_schritt();
        }
        printf("  Falscher Regler, %s: %.1f s beide zugleich\n", F[i].name, S.beide_n * .01);
        PRUEF((S.beide_n > 0) == F[i].darf);
        // Nur die Ausgangsstufe ist hier gefragt: Den verlangten Dauerlauf darf auch der Wächter melden
        PRUEF(!S.inv);
        if (S.inv) printf("%s\n", S.inv_text);
        or_test_beide = 0;
    }
    // Zeitgrenze und Fehler
    last_start(200);
    S.m.hebel = false;
    fluss = dampf = 0;
    or_test_beide = 1;
    or_test_aus = ~0u & ~(1u << OR_P_EINLASS);                    // alle Wächter aus, sonst endet es vor der Zeit
    or_test_aus2 = ~0u;
    long an = 0, laengste = 0;
    for (int k = 0; k < 40000; k++) {
        setzen(96, 123);
        sim_schritt();
        if (beide()) an++;
        else if (HEIZT) an = 0;
        if (an > laengste) laengste = an;
    }
    printf("  Falscher Regler, 400 s in Bereit: längstens %.1f s zugleich, zusammen %.1f s\n", laengste * .01, S.beide_n * .01);
    PRUEF(!S.inv && laengste > 11500 && laengste <= 12100 && S.beide_n < 28500);
    if (S.inv) printf("%s\n", S.inv_text);
    or_test_aus = or_test_aus2 = 0;
    last_start(200);
    or_test_beide = 1;
    PRUEF(SIM_BIS(beide(), 5));
    or_aktiv |= OR_BIT32(RR_F_LECK);                              // irgendein anstehender Fehler, auch einer ohne Verriegelung
    sim_schritt();
    PRUEF(!or_beide && !beide());
    or_aktiv = 0;
    for (int i = 0; i < 2; i++) {                                 // Kontrollpause eines Kessels
        PRUEF(SIM_BIS(beide(), 5));
        or_ausgesetzt[i] = 5;
        sim_schritt();
        PRUEF(!or_beide && !beide());
        or_ausgesetzt[i] = 0;
    }
    or_test_beide = 0;
}

// Update von 1.9: Der Platz war dort leer (0). Alle Einstellungen bleiben, beide Heizungen laufen weiter nie zugleich
static void test_update(void)
{
    sim_neu(20, 20, 1.4);
    ee_einst(RR_E_SOLL_KAFFEE, 9500);
    ee_einst(RR_E_VORSTEUER_PROZENT, 70);
    for (int k = 0; k <= 96; k += 96) {
        or_einst_t x;
        memcpy(&x, S.ee + k, sizeof x);
        if (x.magie == 0xFF) continue;
        PRUEF(x.w[OR_W_HEIZ_SUMME] == 100);
        x.w[OR_W_HEIZ_SUMME] = 0;
        uint16_t c = 0xFFFF;
        for (int i = 0; i < OR_CRC_BYTES; i++) c = or_crc16(c, ((uint8_t *)&x)[i]);
        x.crc = c;
        memcpy(S.ee + k, &x, sizeof x);
    }
    sim_start(1);
    sim(1);
    PRUEF(!or_verriegelt && OR_W(SOLL_KAFFEE) == 9500 && OR_W(VORSTEUER_PROZENT) == 70 && OR_W(HEIZ_SUMME) == 100 && or_einst_crc_ok());
}

// Lagen, in denen die Temperatur im Bezug steigt, aber keine Wärme steckt: Hier muss der Kaffee weiter heizen. Beide hat der Zufallstest gefunden
// (Saat 154 und 1216, dort bis zur Meldung „Kaffee heizt nicht“)
static void test_steigt(void)
{
    P[0] = KAFFEE_M[0];
    P[1] = DAMPF_M;
    sim_neu(40, 122, 1.4);
    S.m.rauschen = .001;
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_VORSTEUER_PROZENT, 70);
    ee_einst(RR_E_SOLL_KAFFEE, 9600);
    setzen(40, 122);
    fluss = dampf = 0;
    sim_kessel = kessel;
    sim_start(1);
    sim(40);                                                      // kalter Kessel, heizt auf
    S.m.hebel = true;
    fluss = .001;                                                 // tröpfelt nur, der Kessel steigt weiter
    sim(12);
    double von = or_t[0], voll = 0;
    for (int i = 0; i < 2000; i++) {
        sim_schritt();
        voll += or_stell[0] / 2000.;
    }
    printf("  Bezug am kalten Kessel: steigt um %.1f K auf %.1f °C, Kaffee heizt mit %.0f %%\n", (or_t[0] - von) * .01, or_t[0] * .01, voll);
    PRUEF(or_t[0] < 8600 && or_t[0] > von + 100 && voll > 95);
    // Folgebezug, während die Temperatur vom vorigen noch steigt
    setzen(92, 122);
    S.m.hebel = false;
    fluss = 0;
    sim(1);
    double an = 0;
    sim(14);
    const int16_t k = or_t[0];
    sim(1);
    const int st = or_t[0] - k;
    PRUEF(st > 7 && k < 9560);                                    // steigt schneller als die Schwelle
    S.m.hebel = true;
    for (int i = 0; i < 400; i++) {
        sim_schritt();
        an += or_stell[0] / 400.;
    }
    printf("  Folgebezug bei steigender Temperatur: Kaffee heizt in den ersten 4 s mit %.0f %% (stieg um %.2f K/s bei %.1f °C)\n", an, st * .01, k * .01);
    PRUEF(an > 50);
    S.m.hebel = false;
    PRUEF(!or_verriegelt && !S.inv);
}

// Dampfhahn ganz offen: erst das Modell gegen die Messung, dann der Kern, 77 s offen, allein und mit einem Bezug ab 10 s
static double hahn(int m, double x) { return x < 0 || x > HAHN_ZU ? 0 : x < G_HAHN[m][1] ? G_HAHN[m][0] : G_HAHN[m][2]; }

static void test_hahn(void)
{
    for (int m = 0; m < 2; m++) {
        const int n = sizeof HAHN_MESSUNG / sizeof HAHN_MESSUNG[0];
        double e = 0, x = HAHN_MESSUNG[0][0] * .1;
        P[1] = m ? DAMPF_HAHN : DAMPF_M;
        setzen(96, HAHN_MESSUNG[0][1] * .01);
        Z[1].q = .06 * P[1].tempo;
        for (int r = 0; r < n; r++) {
            for (; x < HAHN_MESSUNG[r][0] * .1; x += .01) schritt(1, HAHN_MESSUNG[r][2] * .01, 0, hahn(m, x) * druck(Z[1].tz), .01);
            e += (Z[1].ts - HAHN_MESSUNG[r][1] * .01) * (Z[1].ts - HAHN_MESSUNG[r][1] * .01) / n;
        }
        printf("Dampf-Satz %d gegen die Messung mit offenem Hahn: %.2f K im Mittel\n", m + 1, sqrt(e));
        PRUEF(sqrt(e) < (m ? .25 : .7));
    }
    static const int SUMME[] = {100, 178, 200};
    for (int mit = 0; mit < 2; mit++)
        for (int ohne_k3 = 0; ohne_k3 < 2; ohne_k3++)
            for (int m = 0; m < 2; m++) {
                double tief[3];
                for (int s = 0; s < 3; s++) {
                    P[0] = KAFFEE_M[m];
                    P[1] = m ? DAMPF_HAHN : DAMPF_M;
                    sim_neu(96, 123, 1.4);
                    S.m.rauschen = .001;
                    static const int32_t W[][2] = {{RR_E_KENNLINIE_BELEGT, 1}, {RR_E_VORSTEUER_PROZENT, 70}, {RR_E_K_KP, 15364}, {RR_E_K_KI, 384}, {RR_E_K_KD, 63760},
                                                   {RR_E_D_KP, 31491}, {RR_E_D_KI, 820}, {RR_E_D_KD, 75579}, {RR_E_SOLL_KAFFEE, 9600}, {RR_E_SOLL_DAMPF, 12300}};
                    for (size_t i = 0; i < sizeof W / sizeof W[0]; i++) ee_einst((uint16_t)W[i][0], W[i][1]);
                    ee_einst(RR_E_HEIZ_SUMME, SUMME[s]);
                    setzen(96, 123);
                    fluss = dampf = 0;
                    sim_kessel = kessel;
                    sim_start(1);
                    sim(400);
                    PRUEF(SIM_BIS(!or_ausgesetzt[0] && !or_ausgesetzt[1] && abs(or_t[0] - 9600) < 15 && abs(or_t[1] - 12300) < 50, 200));
                    or_test_aus2 = ohne_k3 ? K3_AUS : 0;
                    S.beide_n = 0;
                    double t60 = 0, auf = -99, k_tief = 999, k_auf = -99, pause = 0;
                    tief[s] = 999;
                    for (double x = 0; x < 260; x += .01) {
                        dampf = hahn(m, x);
                        S.m.hebel = mit && x >= 10 && x < 37.5;
                        fluss = mit ? fluss_bei(x - 10, 27.5) : 0;
                        sim_schritt();
                        const double k = or_t[0] * .01, d = or_t[1] * .01;
                        if (x < HAHN_ZU && d < tief[s]) tief[s] = d;
                        if (fabs(x - 60) < .005) t60 = d;
                        if (x > HAHN_ZU && d - 123 > auf) auf = d - 123;
                        if (k < k_tief) k_tief = k;
                        if (x > 37.5 && k - 96 > k_auf) k_auf = k - 96;
                        pause += or_ausgesetzt[1] ? .01 : 0;
                    }
                    or_test_aus2 = 0;
                    printf("  Hahn offen%-11s Summe %3d %%%s %d | Dampf tief %5.1f  nach 60 s %5.1f  danach über Soll %+4.1f | Kaffee tief %4.1f  über Soll %+4.1f | zugleich %4.1f s  Pause %2.0f s\n",
                           mit ? " mit Bezug" : "", SUMME[s], ohne_k3 ? " ohne K3" : "        ", m + 1, tief[s], t60, auf, k_tief, k_auf, S.beide_n * .01, pause);
                    PRUEF(!or_verriegelt && !S.inv && auf < .75 && k_auf < 1.5);
                }
                if (ohne_k3) PRUEF(tief[1] >= tief[0] - .1 && tief[2] >= tief[0] - .1 && (!mit || tief[2] > tief[0] + 1));
            }
}

// Zusammenspiel mit dem Wächter: Ein Bezug beginnt mitten in einer Kontrollpause oder einem Kontrollpuls am Kaffeekessel. Beide enden mit dem
// kalten Wasser, der Puls heizt sofort weiter. Mit 1.9 ging die Pause im Bezug weiter
static void test_pause_puls(void)
{
    static const int SUMME[] = {100, 200};
    for (int hoch = 0; hoch < 2; hoch++)
        for (int s = 0; s < 2; s++)
            for (int m = 0; m < 2; m++) {
                double tief[3] = {999, 999, 999}, aus[3] = {0};
                for (int art = 0; art < 3; art++) {                // 0 ohne, 1 im Puls, 2 in der Pause
                    const double soll = hoch ? HOCH : 96;
                    P[0] = KAFFEE_M[m];
                    P[1] = DAMPF_M;
                    sim_neu(soll, 123, 1.4);
                    S.m.rauschen = .001;
                    static const int32_t W[][2] = {{RR_E_KENNLINIE_BELEGT, 1}, {RR_E_VORSTEUER_PROZENT, 70}, {RR_E_K_KP, 15364}, {RR_E_K_KI, 384}, {RR_E_K_KD, 63760},
                                                   {RR_E_D_KP, 31491}, {RR_E_D_KI, 820}, {RR_E_D_KD, 75579}, {RR_E_SOLL_DAMPF, 12300}, {RR_E_AUTO_STANDBY_MIN, 0}};
                    for (size_t i = 0; i < sizeof W / sizeof W[0]; i++) ee_einst((uint16_t)W[i][0], W[i][1]);
                    ee_einst(RR_E_SOLL_KAFFEE, lround(soll * 100));
                    ee_einst(RR_E_HEIZ_SUMME, SUMME[s]);
                    setzen(soll, 123);
                    fluss = dampf = 0;
                    sim_kessel = kessel;
                    sim_start(1);
                    sim(400);
                    if (art == 2) or_test_aus2 = 1u << (OR_P_PULS - 32);   // sonst käme die Pause gar nicht erst
                    if (!art) PRUEF(in_ruhe(soll, 123));
                    else PRUEF(SIM_BIS(art == 1 ? or_puls : or_ausgesetzt[0], 7200));
                    or_test_aus2 = 0;
                    if (art == 1) PRUEF(!or_beide);                // im Puls heizt höchstens der Dampfkessel
                    if (art) sim(art == 1 ? 1 : 5);
                    for (double x = 0; x < 120; x += .01) {
                        S.m.hebel = x < 27.5;
                        fluss = fluss_bei(x, 27.5);
                        dampf = x < 27.5 ? G_MILCH : 0;
                        sim_schritt();
                        if (or_t[0] * .01 < tief[art]) tief[art] = or_t[0] * .01;
                        if (x < 27.5) aus[art] += or_puls || or_ausgesetzt[0] ? .01 : 0;
                    }
                    PRUEF(!or_verriegelt && !S.inv);
                }
                printf("  Bezug bei Soll %3.0f, Summe %3d %%, %d | Kaffee tief %.1f, aus dem Puls %.1f (%.1f s aus), aus der Pause %.1f (%.1f s aus)\n", hoch ? HOCH : 96, SUMME[s], m + 1,
                       tief[0], tief[1], aus[1], tief[2], aus[2]);
                PRUEF(aus[0] == 0 && aus[1] < 1.1 && tief[1] > tief[0] - .6 && aus[2] < 9 && tief[2] > tief[0] - 3.5);
            }
}

// Vorbrühen: Pumpe kurz an, Pause, dann der Bezug. Die Shot-Zeit steht solange auf 0, in der Pause sind Pumpe und Ventile zu
#define PUMPT ((S.aus & OR_A_PUMPE) != 0)
static void vorbr_start(int an, int ms, int pause)
{
    P[0] = KAFFEE_M[0];
    P[1] = DAMPF_M;
    sim_neu(96, 123, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_SOLL_KAFFEE, 9600);
    ee_einst(RR_E_SOLL_DAMPF, 12300);
    if (an) ee_einst(RR_E_VORBRUEHEN_AN, an);
    if (ms) ee_einst(RR_E_VORBRUEHEN_MS, ms);
    if (pause) ee_einst(RR_E_VORBRUEHEN_PAUSE, pause);
    setzen(96, 123);
    fluss = dampf = 0;
    sim_kessel = kessel;
    sim_start(1);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 60));
    sim(20);
}
static int ende_ds(void) { return letztes(RR_EV_BEZUG_ENDE) ? (int)letztes(RR_EV_BEZUG_ENDE)->a : -1; }
// Ein Bezug: wann die Pumpe an- und ausging, in s nach dem Hebel. Die Shot-Zeit im STATUS beginnt erst mit der Pumpe nach der Pause
static void vorbr_bezug(double *aus, double *an)
{
    *aus = *an = -1;
    S.m.hebel = true;
    PRUEF(SIM_BIS(PUMPT, 1));
    const uint32_t ab = S.jetzt;
    for (int i = 0; i < 2500; i++) {
        sim_schritt();
        const double t = (S.jetzt - ab) * .001;
        if (!PUMPT && *aus < 0) *aus = t;
        if (PUMPT && *aus >= 0 && *an < 0) *an = t;
        if (!PUMPT) PRUEF(!(S.aus & (OR_A_EV_C | OR_A_EV_R | OR_A_EV_TAN)));
        if (OR_W(VORBRUEHEN_AN) && *an < 0) PRUEF(or_shot_ds == 0 && (t < .1 || S.st.bezug_ds == 0));   // STATUS kommt alle 100 ms
        else PRUEF(fabs(S.st.bezug_ds * .1 - (t - (*an < 0 ? 0 : *an))) < .35);
        PRUEF(or_bezug && or_zustand == RR_Z_BEZUG && or_t[0] < 9900);   // hier fließt im Modell nichts: Auch dann wird der Kessel nicht zu heiß
    }
    PRUEF(or_bezug_ds >= 248 && or_bezug_ds <= 252 && !or_verriegelt && !S.inv);
}
static void test_vorbruehen(void)
{
    static const int F[][2] = {{2000, 3000}, {500, 500}, {8000, 10000}, {1500, 4000}};
    double aus, an;
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) {
        vorbr_start(1, F[i][0], F[i][1]);
        for (int b = 0; b < 2; b++) {                             // auch der zweite Bezug beginnt von vorn
            vorbr_bezug(&aus, &an);
            PRUEF(fabs(aus - F[i][0] * .001) < .15 && fabs(an - (F[i][0] + F[i][1]) * .001) < .15);
            S.m.hebel = false;
            sim(30);
            PRUEF(!or_bezug && !PUMPT);
            PRUEF(abs(ende_ds() - (250 - (F[i][0] + F[i][1]) / 100)) <= 3 && S.st.bezug_ds == ende_ds());   // danach steht die letzte Dauer
        }
        printf("  Vorbrühen %.1f s, Pause %.1f s: Pumpe aus nach %.1f s, wieder an nach %.1f s\n", F[i][0] * .001, F[i][1] * .001, aus, an);
    }
    // Hebel in der Pause herunter: Schluss, die Pumpe kommt nicht wieder
    S.m.hebel = true;
    sim(3);
    PRUEF(!PUMPT && or_bezug);
    S.m.hebel = false;
    for (int i = 0; i < 1500; i++) {
        sim_schritt();
        if (i > 20) PRUEF(!or_bezug);
        if (or_zustand != RR_Z_FUELLEN && !or_fuellt) PRUEF(!PUMPT);
    }
    PRUEF(S.st.bezug_ds == 0 && ende_ds() == 0);                  // kein Shot, keine Zeit
    S.m.hebel = true;                                             // ebenso schon beim Anfeuchten
    sim(1);
    PRUEF(PUMPT && S.st.bezug_ds == 0);
    S.m.hebel = false;
    sim(2);
    PRUEF(!or_bezug && S.st.bezug_ds == 0 && ende_ds() == 0);
    // Die Höchstdauer zählt weiter ab dem Hebel, die Shot-Zeit ist um das Vorbrühen kürzer
    vorbr_start(1, 4000, 6000);
    PRUEF(einst(RR_E_BEZUG_MAX_S, 30) == RR_OK);
    S.m.hebel = true;
    PRUEF(SIM_BIS(PUMPT, 1));
    const uint32_t ab = S.jetzt;
    PRUEF(SIM_BIS(!or_bezug, 60) && fabs((S.jetzt - ab) * .001 - 30) < .3 && !PUMPT);
    sim(.3);
    PRUEF(abs(S.st.bezug_ds - 200) <= 3 && S.st.bezug_ds == ende_ds());
    S.m.hebel = false;
    sim(1);
    // Aus (Werk): durchgehend. Im Betrieb verstellbar, Grenzen, übersteht den Neustart
    vorbr_start(0, 0, 0);
    vorbr_bezug(&aus, &an);
    PRUEF(aus < 0);
    S.m.hebel = false;
    sim(5);
    PRUEF(einst_lesen(RR_E_VORBRUEHEN_AN) && S.ew.wert == 0 && einst_lesen(RR_E_VORBRUEHEN_MS) && S.ew.wert == 2000 &&
          einst_lesen(RR_E_VORBRUEHEN_PAUSE) && S.ew.wert == 3000);
    PRUEF(einst(RR_E_VORBRUEHEN_AN, 2) == RR_GRENZE && einst(RR_E_VORBRUEHEN_MS, 499) == RR_GRENZE && einst(RR_E_VORBRUEHEN_MS, 8001) == RR_GRENZE &&
          einst(RR_E_VORBRUEHEN_PAUSE, 499) == RR_GRENZE && einst(RR_E_VORBRUEHEN_PAUSE, 10001) == RR_GRENZE);
    PRUEF(einst(RR_E_VORBRUEHEN_AN, 1) == RR_OK && einst(RR_E_VORBRUEHEN_MS, 3000) == RR_OK && einst(RR_E_VORBRUEHEN_PAUSE, 1000) == RR_OK);
    vorbr_bezug(&aus, &an);
    PRUEF(fabs(aus - 3) < .15 && fabs(an - 4) < .15);
    S.m.hebel = false;
    sim(70);                                                      // speichern
    sim_start(1);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 60));
    PRUEF(OR_W(VORBRUEHEN_AN) == 1 && OR_W(VORBRUEHEN_MS) == 3000 && OR_W(VORBRUEHEN_PAUSE) == 1000 && OR_W(HEIZ_SUMME) == 100);
}

// Abbild von 1.9 und 1.10 (80 Byte, dahinter leer oder Reste): Alles bleibt, das Vorbrühen steht auf Werk. Und zurück: Die ersten 80 Byte
// sind für 1.9 gültig wie immer
static void test_vorbr_abbild(void)
{
    for (int art = 0; art < 3; art++) {
        sim_neu(20, 20, 1.4);
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        ee_einst(RR_E_SOLL_KAFFEE, 9500);
        ee_einst(RR_E_VORBRUEHEN_AN, 1);
        ee_einst(RR_E_VORBRUEHEN_MS, 4000);
        for (int k = 0; k <= 96; k += 96) {
            if (S.ee[k] == 0xFF) continue;
            uint16_t c = 0xFFFF;
            for (int i = 0; i < 78; i++) c = or_crc16(c, S.ee[k + i]);
            PRUEF(!memcmp(&c, S.ee + k + 78, 2));
            if (art) memset(S.ee + k + 80, art == 1 ? 0xFF : 0, 16);
        }
        sim_start(1);
        sim(1);
        PRUEF(!or_verriegelt && !or_aktiv && OR_W(SOLL_KAFFEE) == 9500 && or_einst_crc_ok());
        PRUEF(OR_W(VORBRUEHEN_AN) == !art && OR_W(VORBRUEHEN_MS) == (art ? 2000 : 4000) && OR_W(VORBRUEHEN_PAUSE) == 3000);
    }
}

// Fühler: Nach jedem Start liefert der Wandler erst Nullen, bis seine Kontrollen durch sind. Das und ein kurzer Aussetzer sind keine Störung
// (vier Zeilen „Temperaturfühler defekt“ nach jedem Einschalten). Gemeldet wird erst, was auch verriegelt: 5 Fenster zu 0,1 s am Stück
static void test_fuehler_kurz(void)
{
    const uint32_t F = OR_BIT32(RR_F_NTC_KAFFEE) | OR_BIT32(RR_F_NTC_DAMPF);
    sim_neu(80, 80, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    S.adc_zwang[0] = S.adc_zwang[1] = 0;
    sim_start(1);
    for (int i = 0; i < 300; i++) {
        if (i == 6) S.adc_zwang[0] = S.adc_zwang[1] = -1;       // Kontrollen nach 60 ms durch
        sim_schritt();
        PRUEF(!(or_aktiv & F) && !(or_verriegelt & F));
    }
    PRUEF(or_t[0] != RR_T_UNGUELTIG && or_t[1] != RR_T_UNGUELTIG);
    for (int k = 0; k < 2; k++) {
        const uint32_t f = OR_BIT32(RR_F_NTC_KAFFEE + k);
        for (int n = 1; n <= 31; n += 10) {                       // bis 0,3 s gestört: nichts
            S.adc_zwang[k] = 0;
            for (int i = 0; i < n; i++) sim_schritt(), PRUEF(!(or_aktiv & f));
            S.adc_zwang[k] = -1;
            for (int i = 0; i < 100; i++) sim_schritt(), PRUEF(!(or_aktiv & f) && !(or_verriegelt & f));
        }
        S.adc_zwang[k] = 65520;                                   // Fühler ab: nach 0,5 s, höchstens 0,1 s später, gemeldet und verriegelt
        sim(.65);
        PRUEF((or_aktiv & f) && (or_verriegelt & f));
        S.adc_zwang[k] = -1;
        sim(1);
        PRUEF(!(or_aktiv & f) && (or_verriegelt & f));
        S.adc_zwang[k] = 0;                                       // verriegelt: Schon ein schlechter Wert hindert am Quittieren
        sim(.2);
        PRUEF((or_aktiv & f) && befehl(RR_B_QUITTIEREN, RR_F_NTC_KAFFEE + k) == RR_URSACHE_BESTEHT);
        S.adc_zwang[k] = -1;
        sim(1);
        PRUEF(befehl(RR_B_QUITTIEREN, RR_F_NTC_KAFFEE + k) == RR_OK && !(or_verriegelt & f));
    }
}

// Milch: Der Dampf nimmt so viel Wärme mit, wie die volle Heizung bringt, der Wert steht dabei 2 bis 3 K unter dem Soll. An der Maschine
// setzte der Wächter die Heizung deshalb nach 24 s mitten im Schäumen aus, der Kessel fiel von 120,5 auf 118,6 °C (10:38 und 10:39)
static void test_milch(void)
{
    double steht = 0;
    for (int zugleich = 0; zugleich < 2; zugleich++)
        for (int soll = 122; soll <= 124; soll++)
            for (int g = 20; g <= 46; g += 2) {     // gemessen .27 bis .39
                last_start(200);
                S.m.hebel = false;
                fluss = dampf = 0;
                PRUEF(befehl(RR_B_STANDBY, 0) == RR_OK && einst(RR_E_SOLL_DAMPF, soll * 100) == RR_OK && befehl(RR_B_EIN, 0) == RR_OK);
                PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 300));
                PRUEF(in_ruhe(or_soll_kaffee() * .01, soll));
                double aus = 0, tief = 999, hoch = 0;
                for (double x = 0; x < 60; x += .01) {
                    S.m.hebel = zugleich && x < 27;
                    fluss = zugleich ? fluss_bei(x, 27) : 0;
                    dampf = x < 2 ? G_PRIMEN : g * .01;
                    sim_schritt();
                    aus += or_ausgesetzt[1] ? .01 : 0;
                    if (x > 15 && x < 45) tief = fmin(tief, or_t[1] * .01), hoch = fmax(hoch, or_t[1] * .01);
                }
                if (hoch - tief < .4) steht++;
                if (aus > 0) printf("  Milch %d g=.%d Soll %d: Heizung %.1f s aus, %.1f bis %.1f °C\n", zugleich, g, soll, aus, tief, hoch);
                PRUEF(aus == 0 && !or_verriegelt);
            }
    printf("Milch 60 s: in %.0f von 84 Läufen steht die Temperatur, die Heizung läuft durch\n", steht);
    // Langer Bezug, auch mit wenig oder viel Wasser: Der Kaffeekessel steht dann ebenso mit voller Heizung unter dem Soll
    for (int m = 0; m < 2; m++)
        for (int dauer = 25; dauer <= 85; dauer += 20)
            for (int w = 5; w <= 25; w += 2) {
                last_start(200);
                P[0] = KAFFEE_M[m];
                S.m.hebel = false;
                fluss = dampf = 0;
                PRUEF(in_ruhe(96, 123));
                double aus = 0;
                for (double x = 0; x < dauer; x += .01) {
                    S.m.hebel = true;
                    fluss = x < P[0].fluss_ab ? 0 : w * .001;
                    dampf = x < 45 ? .35 : 0;
                    sim_schritt();
                    aus += or_ausgesetzt[0] || or_ausgesetzt[1] || or_puls ? .01 : 0;
                }
                if (aus > 0) printf("  Bezug %d s, Wasser %d, Modell %d: Heizung %.1f s aus\n", dauer, w, m + 1, aus);
                PRUEF(aus == 0 && !or_verriegelt);
            }
    PRUEF(steht > 3);                                             // sonst prüft der Test nicht, was an der Maschine war
}

// Fünf Milchkannen hintereinander: Zwischen ihnen ist der Hahn nur kurz zu, der Kessel steigt dabei keine 1 K. Bis 1.14 zählte die Wärme
// darum weiter, und ab der zweiten oder dritten Kanne setzte die Heizung aus. Beim Öffnen fällt der Druck mit einem Stoß (die Lanze war leer)
// oder nicht. Gemessen an der Maschine: 41 s, 7 s zu, 37 s, bei Soll 124 °C, die erste neben einem Bezug
static double kannen(int stoss, int bezug, double pause, int dauer, int g, int soll)
{
    double aus = 0, t = 0;
    last_start(200);
    S.m.hebel = false;
    fluss = dampf = 0;
    PRUEF(einst(RR_E_SOLL_DAMPF, soll * 100) == RR_OK && befehl(RR_B_EIN, 0) == RR_OK);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 300) && in_ruhe(96, soll));
    for (int n = 0; n < 5; n++)
        for (double x = !n && bezug == 2 ? -27 : 0; x < dauer + pause; x += .01, t += .01) {
            const bool offen = x >= 0 && x < dauer;
            S.m.hebel = bezug && t < 27;
            fluss = bezug ? fluss_bei(t, 27) : 0;
            dampf = !offen ? 0 : x < 1.5 && (!stoss || (stoss == 1 && !n)) ? G_PRIMEN : g * .01;
            sim_schritt();
            aus += offen && or_ausgesetzt[1] ? .01 : 0;
        }
    PRUEF(!or_verriegelt);
    return aus;
}

// Ab 3 s Pause setzt die Heizung nie aus. Eine Ausnahme ist bekannt und angenommen: 60 s je Kanne, dazwischen 3 s, mit .42 mehr
// Dampf als je gemessen (.27 bis .39), Soll 124 °C, jede Kanne mit Stoß. Jeder andere Fall macht den Test rot. Bei kürzeren Pausen ist kaum zu
// erkennen, dass der Hahn zu war: Dort wird nur gezählt
static void test_kannen(void)
{
    static const double PAUSE[] = {1, 2, 3, 4, 7, 20};
    static const int DAUER[] = {20, 40, 60}, G[] = {28, 36, 42};
    int n = 0, kurz_n = 0, kurz = 0, schlecht = 0;
    double bekannt = 0;
    for (int stoss = 0; stoss < 3; stoss++)                       // bei jeder Kanne, nur bei der ersten, nie
        for (int bezug = 0; bezug < 3; bezug++)                   // keiner, neben der ersten Kanne, direkt davor
            for (int p = 0; p < 6; p++)
                for (int d = 0; d < 3; d++)
                    for (int g = 0; g < 3; g++)
                        for (int soll = 122; soll <= 124; soll++) {
                            const double aus = kannen(stoss, bezug, PAUSE[p], DAUER[d], G[g], soll);
                            if (PAUSE[p] < 3) {
                                kurz_n++;
                                kurz += aus > 0;
                                continue;
                            }
                            n++;
                            if (!stoss && !bezug && PAUSE[p] == 3 && DAUER[d] == 60 && G[g] == 42 && soll == 124) bekannt = aus;
                            else if (aus > 0 && ++schlecht <= 5)
                                printf("  Kannen %d s, %.0f s zu, Dampf .%d, Soll %d, Stoß %d, Bezug %d: Heizung %.1f s aus\n", DAUER[d], PAUSE[p], G[g], soll, stoss, bezug, aus);
                        }
    printf("Fünf Kannen, ab 3 s Pause: in %d von %d Läufen setzt die Heizung aus, dazu die bekannte Ausnahme mit %.1f s. Bei 1 und 2 s: %d von %d\n", schlecht, n - 1, bekannt, kurz, kurz_n);
    PRUEF(!schlecht && bekannt < 7);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    test_modell();
    test_ziel();
    test_robust();
    test_steigt();
    test_pause_puls();
    test_hahn();
    test_summe();
    test_grenzen();
    test_ungenutzt();
    test_milch();
    test_kannen();
    test_falscher_regler();
    test_update();
    test_vorbruehen();
    test_vorbr_abbild();
    test_fuehler_kurz();
    printf("Bezug: höchstens %.1f K über Soll, Wasser höchstens %.1f °C; %d geprüft, %d Fehler\n", noetig[0], noetig[1], geprueft, fehler);
    return fehler != 0;
}
