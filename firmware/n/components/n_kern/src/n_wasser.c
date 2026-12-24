// Siehe n_wasser.h. Woher die Zahlen kommen:
//   Kessel    0,42 K/s bei voller Leistung, 4 s Verzug, 6,2 % zum Halten: gemessen am 23.12.2026 (test/lernen_messung.h). Hat der ESP
//             die Werte dieser Maschine gelernt (n_lernen_ablauf.c), gelten die.
//   Leistung  1400 W je Kessel: Datenblatt der R58 von Rocket. 1400 W / 0,42 K/s = 3333 J/K für Wasser und Metall.
//   Dampf     Verdampfen bei 122 °C kostet 2196 J/g (Dampftafel), also 1,5 g je K.
//   Zufluss   1 ml/s von 15 °C auf 123 °C braucht 450 W, das sind 0,13 K/s. Abkühlen von selbst: höchstens 0,043 K/s gemessen.
//   Halten    wächst mit dem Abstand zur Raumtemperatur (die 6,2 % gelten bei 122 °C). Lernt der ESP bei 60 °C Dampf-Soll, wären seine
//             Werte bei 122 °C zu klein und Halten sähe aus wie Dampf: Es zählt der größere Wert, auf die Temperatur umgerechnet.
//   Siedepunkt Bis 100 °C gibt es im Kessel weder Druck noch Dampf. Was ihn dort abkühlt, zählt für H8 nicht. Kaltes Wasser (H7) kostet
//             bei 60 °C weniger Wärme: 9 K/min sind dann 2,7 statt 1,1 ml/s. Der Hinweis kommt also später, nicht öfter.
//   Werkswerte der Schwellen (protokoll.yaml):
//     H7  9 K/min = 0,15 K/s: rund 1,1 ml/s, das 3,5-Fache des größten gemessenen Abkühlens.
//     H8  400 ml: mehr kann zwischen zwei Nachfüllungen nicht fehlen. Die längste beobachtete dauert 5 s
//        , die größte übliche Pumpe dieser Bauart schafft 200 l/h (Katalog Fluid-o-Tech):
//         278 ml. Dazu nach dem Kaltstart die Ausdehnung des Wassers, 6 % von höchstens 1,8 l (Datenblatt): 108 ml. Zusammen 386 ml.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "n_wasser.h"

#define LEISTUNG_W 1400.0f
#define DAMPF_JG 2196.0f
#define LUECKE_MS 1000                 // so lange kein STATUS: die Rechnung beginnt neu
#define BEZUG_MIN 12                   // s, kürzer ist Spülen
#define BEZUG_MAX 90
#define VOR 10                         // s Ruhe vor dem Bezug
#define NACH_AB 10                     // s nach dem Bezug: dann ist das kalte Wasser am Fühler angekommen
#define NACH_BIS 20
#define NACH_FUELLUNG 60               // s, so lange wirkt eine Nachfüllung nach
#define NAHE 300                       // 0,01 K: weiter weg vom Soll heizt der Kessel noch auf
#define WARM 50
#define ENTNAHME 100
#define ENTNAHME_MIN_K 2.0f            // darunter ist es Regelschwankung (3 g)
#define KRAEFTIG 15                    // % über der Halteleistung
#define RUHIG_S 120                    // so lange ohne kräftiges Heizen: die Entnahme ist vorbei, auch unter dem Soll
#define SIEDEPUNKT 10000               // 0,01 °C
#define HALTEN_BEI 122.0f              // °C, dort sind die 6,2 % gemessen
#define RAUM 22.0f
#define TROCKEN_N 10                   // STATUS in Folge = 1 s

static const nln_modell_t GEMESSEN = {.tempo = 0.42f, .verzug = 4, .halten = 6.2f};

void nwa_neu(nwa_t *w)
{
    w->n = 0;
    w->da = w->pumpe = w->pumpe_s = w->fuellt = w->fuellt_s = w->warm = w->entnahme = false;
    w->t_summe = w->u_summe = 0;
    w->t_n = w->u_n = 0;
    w->trocken = 0;
    w->b_von = w->b_bis = w->fuell_n = w->f_von = w->f_bis = -1;
}

static float temp(const nwa_t *w, int32_t i) { return w->t[i % NWA_RING] / 100.0f; }

static float halten(const nln_modell_t *m, float t)
{
    return fmaxf(m->halten, GEMESSEN.halten) * fmaxf(0, (t - RAUM) / (HALTEN_BEI - RAUM));
}

// Verlust in K von Probe a bis Probe b. false = nicht mehr oder noch nicht im Ring
static bool verlust(const nwa_t *w, const nln_modell_t *m, int32_t a, int32_t b, float *k)
{
    const int32_t v = (int32_t)lroundf(m->verzug);
    if (a - v < 0 || a - v <= w->n - 1 - NWA_RING || b >= w->n || b <= a) return false;
    float u = 0;
    for (int32_t i = a + 1; i <= b; i++) u += (float)w->u[(i - v) % NWA_RING] - halten(m, temp(w, i));
    *k = temp(w, a) - temp(w, b) + m->tempo * u / 100;
    return true;
}

static void bezug_bewerten(nwa_t *w, const nln_modell_t *m, float kalt_ks)
{
    const int32_t v = (int32_t)lroundf(m->verzug), a = w->b_von, b = w->b_bis, dauer = b - a;
    float vor, nach, ganz, teil[3];
    bool ok = verlust(w, m, a - VOR, a, &vor) && verlust(w, m, b + NACH_AB, b + NACH_BIS, &nach) && verlust(w, m, a + v, b + v, &ganz);
    bool kalt = ok;
    for (int i = 0; ok && i < 3; i++) {
        const int32_t x = a + v + dauer * i / 3, y = a + v + dauer * (i + 1) / 3;
        ok = verlust(w, m, x, y, &teil[i]);
        kalt = kalt && ok && teil[i] / (float)(y - x) >= kalt_ks;
    }
    if (!ok) return;
    const float ruhig = kalt_ks * 2 / 3;
    w->bezug_ks = ganz / (float)dauer;
    if (w->bezug_ks < ruhig) {
        if (w->kalt) w->geaendert = true;
        w->kalt = 0;
    } else if (kalt && vor / VOR <= ruhig && nach / (NACH_BIS - NACH_AB) <= ruhig) {
        // Das kalte Wasser kam und ging mit der Pumpe. Milchschäumen beginnt später oder hört früher auf
        if (w->kalt < 255) w->kalt++;
        w->geaendert = true;
    }
}

static void entnahme_ende(nwa_t *w, const nln_modell_t *m, int16_t t)
{
    if (!w->entnahme) return;
    w->entnahme = false;
    const float k = w->e_k + (w->e_t0 - t) / 100.0f;
    if (k < ENTNAHME_MIN_K) return;
    w->verdampft_g += k / m->tempo * LEISTUNG_W / DAMPF_JG;
    w->geaendert = true;
}

static void entnahme_schritt(nwa_t *w, const nln_modell_t *m)
{
    const int32_t i = w->n - 1, v = (int32_t)lroundf(m->verzug);
    const int16_t t = w->t[i % NWA_RING];
    if (w->entnahme) {
        const float u = i >= v ? (float)w->u[(i - v) % NWA_RING] - halten(m, t / 100.0f) : 0;
        w->e_k += m->tempo * u / 100;
        w->e_ruhig = u >= KRAEFTIG ? 0 : (uint8_t)(w->e_ruhig + 1);
        if (t >= w->soll - WARM || t <= SIEDEPUNKT || w->e_ruhig >= RUHIG_S) {
            entnahme_ende(w, m, t);
            w->warm = false;
        }
    }
    if (t >= w->soll - WARM) w->warm = true;
    else if (w->warm && !w->entnahme && t > SIEDEPUNKT && t <= w->soll - ENTNAHME) {
        w->entnahme = true;
        w->e_t0 = t;
        w->e_k = 0;
        w->e_ruhig = 0;
    }
}

// Die Sonde war trocken oder die Platine füllt: Sie arbeitet, und zu viel Wasser ist auch nicht im Kessel
static void gefuellt(nwa_t *w, const nln_modell_t *m)
{
    if (w->n) entnahme_ende(w, m, w->t[(w->n - 1) % NWA_RING]);
    if (!w->kalt && w->verdampft_g > w->groesste_g) w->groesste_g = w->verdampft_g;   // mit kaltem Wasser wäre es kein Dampf
    if (w->verdampft_g > 0 || w->kalt) w->geaendert = true;
    w->verdampft_g = 0;
    w->kalt = 0;
    w->warm = false;                   // Aufwärmen des kalten Wassers ist kein Dampf
    w->b_von = w->b_bis = -1;
}

static void probe(nwa_t *w, const nln_modell_t *m, float kalt_ks)
{
    const int32_t i = w->n++;
    w->t[i % NWA_RING] = (int16_t)(w->t_summe / w->t_n);
    w->u[i % NWA_RING] = (uint8_t)(w->u_summe / w->u_n);
    if (w->fuellt_s) {
        w->fuell_n = i;
        if (w->f_von < 0 || w->f_bis >= 0) w->f_von = i - 1, w->f_bis = -1;
    } else if (w->f_von >= 0 && w->f_bis < 0) {
        w->f_bis = i;
    }
    if (w->f_bis >= 0 && i == w->f_bis + NACH_AB) {
        float k;
        if (!w->f_erst && w->f_s >= 1 && w->f_von >= 0 && verlust(w, m, w->f_von, i, &k)) w->fuellung_ks = k / w->f_s;
        w->f_von = w->f_bis = -1;
    }
    if (w->pumpe_s && !w->pumpe) {
        const bool ruhe = i > VOR && (w->fuell_n < 0 || i - w->fuell_n > NACH_FUELLUNG) && w->t[(i - 1) % NWA_RING] >= w->soll - NAHE;
        w->b_von = ruhe ? i - 1 : -1;
        w->b_bis = -1;
    } else if (!w->pumpe_s && w->pumpe && w->b_von >= 0) {
        w->b_bis = i - 1;
        if (w->b_bis - w->b_von < BEZUG_MIN || w->b_bis - w->b_von > BEZUG_MAX) w->b_von = w->b_bis = -1;
    }
    w->pumpe = w->pumpe_s;
    if (w->b_bis >= 0 && i >= w->b_bis + NACH_BIS) {
        bezug_bewerten(w, m, kalt_ks);
        w->b_von = w->b_bis = -1;
    }
    entnahme_schritt(w, m);
}

void nwa_status(nwa_t *w, const rr_status_t *s, int64_t ms, const nln_modell_t *m, float kalt_ks)
{
    if (!m) m = &GEMESSEN;
    const bool pumpe = (s->ausgaenge >> RR_A_PUMPE) & 1, fuellt = pumpe && ((s->ausgaenge >> RR_A_FUELLVENTIL) & 1);
    w->trocken = s->sonde_kessel != RR_S_TROCKEN ? 0 : w->trocken < TROCKEN_N ? (uint8_t)(w->trocken + 1) : TROCKEN_N;
    if (fuellt || w->trocken == TROCKEN_N) gefuellt(w, m);
    // Nur in Betrieb mit eingeschaltetem Dampfkessel stimmt die Bilanz. Eine Entnahme bis hierher zählt noch
    const bool betrieb = s->zustand == RR_Z_AUFHEIZEN || s->zustand == RR_Z_BEREIT || s->zustand == RR_Z_BEZUG || s->zustand == RR_Z_FUELLEN;
    const bool soll_ok = s->soll_dampf > 0 && s->soll_dampf != RR_T_UNGUELTIG;
    if (!betrieb || !soll_ok || (w->da && (ms < w->vor_ms || ms - w->vor_ms > LUECKE_MS))) {
        if (w->n) entnahme_ende(w, m, w->t[(w->n - 1) % NWA_RING]);
        nwa_neu(w);
        if (!betrieb || !soll_ok) return;
    }
    if (!w->da) {
        w->da = true;
        w->probe_ms = ms;
        w->soll = s->soll_dampf;
    }
    if (s->soll_dampf != w->soll) {    // Der Weg zum neuen Soll ist Heizen, kein Dampf
        if (w->n) entnahme_ende(w, m, w->t[(w->n - 1) % NWA_RING]);
        w->warm = false;
        w->soll = s->soll_dampf;
    }
    if (fuellt) {
        if (!w->fuellt) {
            w->f_s = 0;
            w->f_erst = s->zustand == RR_Z_FUELLEN;
        } else w->f_s += (float)(ms - w->vor_ms) / 1000;
        if (!w->f_erst && w->f_s > w->laengste_s) w->laengste_s = w->f_s, w->geaendert = true;
    }
    w->fuellt = fuellt;
    w->vor_ms = ms;
    if (s->t_dampf != RR_T_UNGUELTIG) {
        w->t_summe += s->t_dampf;
        w->t_n++;
    }
    w->u_summe += s->stell_dampf;
    w->u_n++;
    w->pumpe_s = w->pumpe_s || (pumpe && !fuellt && s->zustand == RR_Z_BEZUG);
    w->fuellt_s = w->fuellt_s || fuellt;
    if (ms - w->probe_ms < 1000) return;
    if (!w->t_n) {                     // eine ganze Sekunde ohne Temperatur
        if (w->n) entnahme_ende(w, m, w->t[(w->n - 1) % NWA_RING]);
        nwa_neu(w);
        return;
    }
    w->probe_ms += 1000;
    probe(w, m, kalt_ks);
    w->t_summe = w->u_summe = 0;
    w->t_n = w->u_n = 0;
    w->pumpe_s = w->fuellt_s = false;
}

// Wasserzufuhr. Quelle der Schwellen: der am 24.12.2026 gemessene Bezug (firmware/original/test/bezug_messung.h). Der Kaffee fiel
// von 96,1 auf 88,9 °C, nach 9 s Pumpe schon um 2,7 °C, trotz voller Heizung. Ohne Bezug schwankt er um weniger als 0,5 °C
// (lernen_messung.h, dampftest_messung.h). Ein Lauf ohne Durchfluss ist noch nicht gemessen.
#define ZL_STURZ 200                   // 0,01 °C: ab hier floss Wasser
#define ZL_PUMPE_MS 20000              // kürzer zählt nicht (Spülen, Rückspülen), gemessener Bezug 27,5 s
#define ZL_BAND 200                    // 0,01 °C um das Soll: beim Aufheizen oder weit darüber sagt der Verlauf nichts

void nzl_neu(nzl_t *z) { z->vor_da = z->bezug = false; }

void nzl_status(nzl_t *z, const rr_status_t *s, int64_t ms)
{
    const bool bezug = s->zustand == RR_Z_BEZUG, da = s->t_kaffee != RR_T_UNGUELTIG;
    const bool luecke = ms < z->vor_ms || ms - z->vor_ms > LUECKE_MS;
    if (bezug && !z->bezug) {
        z->gueltig = da && z->vor_da && !luecke;
        z->start = z->tief = s->t_kaffee;
        z->im_band = abs(s->t_kaffee - s->soll_kaffee) <= ZL_BAND;
        z->pumpe_ms = 0;
    } else if (z->bezug) {
        if (luecke || (bezug && !da)) z->gueltig = false;
        else if ((s->ausgaenge >> RR_A_PUMPE) & 1) z->pumpe_ms += (int32_t)(ms - z->vor_ms);
        if (da && s->t_kaffee < z->tief) z->tief = s->t_kaffee;
        if (!bezug && z->gueltig) {
            if (z->start - z->tief >= ZL_STURZ) {
                if (z->trocken) z->trocken = 0, z->geaendert = true;
            } else if (z->im_band && z->pumpe_ms >= ZL_PUMPE_MS && z->trocken < 255) {
                z->trocken++;
                z->geaendert = true;
            }
        }
    }
    z->bezug = bezug;
    z->vor_da = da;
    z->vor_ms = ms;
}
