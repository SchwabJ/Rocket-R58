// Siehe n_lernen.h. Modell: Temperatur = Anfang + tempo × ∫Leistung − Verlust × Zeit, um eine Totzeit verschoben und mit einer
// Zeitkonstante geglättet. Je Punkt des Rasters sind Anfang, tempo und Verlust eine lineare Ausgleichsrechnung, das Ergebnis hängt
// also nie an Startwerten.
#include "n_lernen.h"

#include <math.h>
#include <string.h>

#define DT 0.5
static const double TAU[] = {0.5, 1, 1.5, 2, 3, 4, 5, 6, 8};
#define TAUS ((int)(sizeof TAU / sizeof TAU[0]))
#define TOTE 25                        // Totzeit 0 bis 12 s
#define FEHLER_MAX 0.5f                // K, gemessen an der Maschine: Kaffee 0,39 und 0,36, Dampf 0,15
#define SPANNE_MIN 150                 // 0,01 °C: weniger Bewegung sagt nichts

// Regel: Kp = A / (tempo × Verzug), Vorhalt = V × Verzug, Nachstellzeit = N × Verzug. Am gemessenen Modell der Maschine gesucht (Raster über
// Sollsprung und Bezug, auch mit 30 % falschem Tempo und 25 % falschem Verzug), Schwinggrenze bei A = 1,57
#define A 0.7f
#define V 0.5f
#define N 8.0f
#define NACHSTELL_MAX 40.0f            // s. Länger hinge der Kessel nach einem Warmstart so lange knapp unter dem Soll, dass die Platine die Heizung aussetzt
#define NACHSTELL_MIN 16.0f
#define KD_MAX 400.0f                  // darüber verstärkt der Vorhalt nur noch das Rauschen des Fühlers
#define FILTER_S 0.8f                  // Fühlerfilter der Platine und halbes Heizfenster

void nln_rechnen_start(nln_rechner_t *r, const int16_t *t, const uint8_t *u, int n)
{
    memset(r, 0, sizeof *r);
    r->t = t;
    r->u = u;
    r->n = n;
    r->m.fehler = INFINITY;
    int lo = INT16_MAX, hi = INT16_MIN;
    for (int i = 0; i < n; i++) {
        if (t[i] < lo) lo = t[i];
        if (t[i] > hi) hi = t[i];
    }
    r->spanne = n > 0 ? hi - lo : 0;
}

bool nln_rechnen(nln_rechner_t *r)
{
    if (r->n < 120 || r->punkt >= TAUS * TOTE) return true;
    const double tau = TAU[r->punkt / TOTE];
    const int tot = r->punkt % TOTE;
    const bool rand = tot == TOTE - 1;
    r->punkt++;
    // Summen für Y = c + tempo × g − v × h, h = Zeit in Einheiten der halben Länge
    const double a = DT / (tau + DT), h_teil = 2.0 / r->n;
    double g_roh = 0, g = 0, sg = 0, sh = 0, sy = 0, gg = 0, hh = 0, gh = 0, gy = 0, hy = 0, yy = 0;
    for (int i = 0; i < r->n; i++) {
        g_roh += (i >= tot ? r->u[i - tot] : r->u[0]) * (DT / 100);
        g += (g_roh - g) * a;
        const double h = i * h_teil - 1, y = (r->t[i] - r->t[0]) * 0.01;
        sg += g;
        sh += h;
        sy += y;
        gg += g * g;
        hh += h * h;
        gh += g * h;
        gy += g * y;
        hy += h * y;
        yy += y * y;
    }
    const double n = r->n;
    gg -= sg * sg / n;
    hh -= sh * sh / n;
    gh -= sg * sh / n;
    gy -= sg * sy / n;
    hy -= sh * sy / n;
    yy -= sy * sy / n;
    const double det = gg * hh - gh * gh;
    if (det > 1e-6 * gg * hh) {        // sonst lief die Heizung gleichmäßig durch: nicht zu trennen
        const double tempo = (gy * hh - hy * gh) / det, neigung = (hy * gg - gy * gh) / det;
        const double rest = yy - tempo * gy - neigung * hy;
        const float fehler = (float)sqrt(rest > 0 ? rest / n : 0);
        if (tempo > 0 && fehler < r->m.fehler) {
            const double verlust = -neigung * h_teil / DT;          // K/s
            r->m = (nln_modell_t){(float)tempo, (float)(tot * DT + tau), (float)(100 * verlust / tempo), fehler};
            r->kante = rand;
        }
    }
    return r->punkt >= TAUS * TOTE;
}

static bool sinnvoll(const nln_modell_t *m)
{
    return m->tempo >= 0.05f && m->tempo <= 5 && m->verzug >= 0.5f && m->verzug <= 14;   // NAN fällt durch
}

bool nln_brauchbar(const nln_rechner_t *r)
{
    const nln_modell_t *m = &r->m;
    return r->n >= 120 && r->punkt >= TAUS * TOTE && !r->kante && r->spanne >= SPANNE_MIN && sinnvoll(m) && m->halten >= 0 && m->halten <= 60 &&
           m->fehler <= FEHLER_MAX && m->fehler * 100 <= (float)r->spanne * 0.15f;
}

bool nln_regler(const nln_modell_t *m, int32_t pid[3])
{
    if (!sinnvoll(m)) return false;
    const float s = m->verzug + FILTER_S, kp = A / (m->tempo / 100 * s);
    if (!(kp >= 3 && kp <= 80)) return false;
    const float nachstell = fmaxf(NACHSTELL_MIN, fminf(N * s, NACHSTELL_MAX));
    pid[0] = (int32_t)lroundf(kp * 1000);
    pid[1] = (int32_t)lroundf(kp / nachstell * 1000);
    pid[2] = (int32_t)lroundf(fminf(kp * V * s, KD_MAX) * 1000);
    return true;
}
