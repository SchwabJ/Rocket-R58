// Rechenteil des selbstlernenden Reglers (n_lernen.c) an echten Messungen und an Kesseln, deren Verhalten bekannt ist.
#include "n_lernen.h"

#include <math.h>
#include <stdio.h>

#include "lernen_messung.h"

static int g_pruefungen, g_fehler;
#define PRUEFE(b)                                                      \
    do {                                                               \
        g_pruefungen++;                                                \
        if (!(b)) {                                                    \
            g_fehler++;                                                \
            printf("FEHLER %s:%d: %s\n", __FILE__, __LINE__, #b);      \
        }                                                              \
    } while (0)

static int16_t T[NLN_MAX];
static uint8_t U[NLN_MAX];
static nln_rechner_t R;

static bool rechne(int n)
{
    int schritte = 0;
    nln_rechnen_start(&R, T, U, n);
    while (!nln_rechnen(&R))
        if (++schritte > 1000) return false;
    return nln_brauchbar(&R);
}
static bool messung(const lernmess_t *m, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        T[i] = m[i].t;
        U[i] = m[i].u;
    }
    return rechne((int)n);
}
#define MESSUNG(m) messung(m, sizeof m / sizeof m[0])
static bool nah(double a, double b, double anteil) { return fabs(a - b) <= fabs(b) * anteil; }

static void test_gemessen(void)
{
    nln_modell_t k[2], d[2];
    PRUEFE(MESSUNG(MESS_KAFFEE_1));
    k[0] = R.m;
    PRUEFE(MESSUNG(MESS_KAFFEE_2));
    k[1] = R.m;
    PRUEFE(MESSUNG(MESS_DAMPF_1));
    d[0] = R.m;
    PRUEFE(MESSUNG(MESS_DAMPF_2));
    d[1] = R.m;
    for (int i = 0; i < 2; i++) {
        printf("  Kaffee %.3f K/s, Verzug %.1f s, Halten %.1f %%, Fehler %.2f K   Dampf %.3f, %.1f, %.1f, %.2f\n", (double)k[i].tempo,
               (double)k[i].verzug, (double)k[i].halten, (double)k[i].fehler, (double)d[i].tempo, (double)d[i].verzug, (double)d[i].halten, (double)d[i].fehler);
        PRUEFE(nah(k[i].tempo, 0.59, 0.1) && nah(k[i].verzug, 8, 0.15) && nah(k[i].halten, 10.4, 0.15));
        PRUEFE(nah(d[i].tempo, 0.42, 0.1) && nah(d[i].verzug, 4, 0.2) && nah(d[i].halten, 6.2, 0.15));
        int32_t p[3];
        PRUEFE(nln_regler(&k[i], p));
        printf("  Kaffee Kp %.1f Ki %.2f Kd %.0f", p[0] / 1000.0, p[1] / 1000.0, p[2] / 1000.0);
        // Mit 30/1,5/150 schoss der Kaffeekessel um 2 bis 2,7 K über, 15/0,3/60 liegt am Optimum des Modells
        PRUEFE(p[0] >= 11000 && p[0] <= 18000 && p[1] >= 200 && p[1] <= 400 && p[2] >= 40000 && p[2] <= 80000);
        PRUEFE(nln_regler(&d[i], p));
        printf("   Dampf Kp %.1f Ki %.2f Kd %.0f\n", p[0] / 1000.0, p[1] / 1000.0, p[2] / 1000.0);
        PRUEFE(p[0] >= 25000 && p[0] <= 42000 && p[1] >= 600 && p[1] <= 1300 && p[2] >= 60000 && p[2] <= 110000);
    }
}

// Bekannter Kessel mit PID: Sollsprung nach unten und zurück
static unsigned g_z = 7;
static double rauschen(void) { return ((g_z = g_z * 1103515245u + 12345u) >> 16 & 1023) / 1023.0 - 0.5; }
static int kessel(double tempo, double tau, double tot, double halten, double hub, double rausch)
{
    static double puffer[400];
    const int m = (int)(tot * 10);
    double temp = 96, f = 96, s = 96, integral = halten;
    int n = 0;
    for (int i = 0; i <= m; i++) puffer[i] = 96;
    for (int i = 0; i < 2600; i++) {
        const double x = i * 0.1, soll = x >= 15 && x < 130 ? 96 - hub : 96, e = soll - f, d = f - s;
        s += d * 0.1;
        const double pd = 15 * e - 60 * d;
        double w = pd + integral;
        if (!(w >= 100 && e > 0) && !(w <= 0 && e < 0)) integral += 0.03 * e;
        integral = fmin(100, fmax(0, integral));
        w = fmin(100, fmax(0, pd + integral));
        temp += tempo * (w - halten) / 1000;
        const double alt = puffer[i % (m + 1)];
        puffer[i % (m + 1)] = temp;
        f += (alt - f) * 0.1 / tau;
        if (i % 5 == 0) {
            T[n] = (int16_t)lround((f + rauschen() * rausch) * 100);
            U[n++] = (uint8_t)lround(w);
        }
    }
    return n;
}

static void test_bekannt(void)
{
    static const double K[][5] = {{1.1, 4, 2.3, 15, 4}, {1.3, 6, 1, 15, 4}, {0.8, 3, 5, 12, 4}, {0.4, 3, 1.5, 6, 3}, {0.35, 6, 3, 6, 3}, {2.5, 2, 2, 20, 4}};
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) {
        const double *k = K[i];
        PRUEFE(rechne(kessel(k[0], k[1], k[2], k[3], k[4], 0.06)));
        PRUEFE(nah(R.m.tempo, k[0], 0.1) && fabs((double)R.m.verzug - k[1] - k[2]) <= 1.3 && fabs((double)R.m.halten - k[3]) <= 2);
    }
}

static void test_unbrauchbar(void)
{
    int32_t p[3] = {1, 2, 3};
    // nichts passiert: aus Rauschen wird kein Regler
    for (int i = 0; i < 400; i++) {
        T[i] = (int16_t)(9600 + lround(rauschen() * 6));
        U[i] = 10;
    }
    PRUEFE(!rechne(400));
    // Heizung wirkt nicht: Temperatur fällt trotz Leistung
    for (int i = 0; i < 400; i++) {
        T[i] = (int16_t)(9600 - i);
        U[i] = i < 200 ? 0 : 100;
    }
    PRUEFE(!rechne(400));
    // springende Werte (Wackelkontakt)
    const int n = kessel(0.6, 3, 4, 10, 4, 6);
    PRUEFE(!rechne(n));
    PRUEFE(!rechne(20) && !rechne(0));
    const nln_modell_t null = {0, 0, 0, 0}, nan = {NAN, 5, 5, 0}, wild = {50, 5, 5, 0};
    PRUEFE(!nln_regler(&null, p) && !nln_regler(&nan, p) && !nln_regler(&wild, p) && p[0] == 1 && p[1] == 2 && p[2] == 3);
}

static void test_grenzen(void)         // alles, was brauchbar heißt, passt in die Grenzen der Platine und hält den Wächter ruhig
{
    for (float tempo = 0.05f; tempo <= 4; tempo *= 1.3f)
        for (float verzug = 0.5f; verzug <= 14; verzug += 0.5f) {
            const nln_modell_t m = {tempo, verzug, 10, 0.1f};
            int32_t p[3];
            if (!nln_regler(&m, p)) continue;
            PRUEFE(p[0] >= 3000 && p[0] <= 80000 && p[1] >= 20 && p[1] <= 5000 && p[2] >= 0 && p[2] <= 400000);
            PRUEFE((double)p[0] / p[1] <= 51);           // Nachstellzeit: hängt nie so lange unter dem Soll, dass „Heizen wirkt nicht“ anspringt
            PRUEFE(p[0] / 1000.0 * (double)tempo / 100 * ((double)verzug + 0.8) <= 0.8);   // Abstand zum Schwingen (bei 1,57)
        }
}

int main(void)
{
    test_gemessen();
    test_bekannt();
    test_unbrauchbar();
    test_grenzen();
    printf("lernen: %d Prüfungen, %d Fehler\n", g_pruefungen, g_fehler);
    return g_fehler != 0;
}
