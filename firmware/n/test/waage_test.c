// Host-Test: Bezug nach Gewicht und Zeit beenden (n_waage.c) an einer nachgerechneten Waage und Maschine. Rückgabe 0 = alles gut.
// Die Tasse füllt sich mit wählbarem Durchfluss, die Waage filtert, rundet, verliert Werte, geht aus, startet neu und erzählt Unsinn.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "n_waage.h"

static int g_fehler, g_faelle;
#define PRUEFE(b, ...)                                    \
    do {                                                  \
        g_faelle++;                                       \
        if (!(b)) {                                       \
            g_fehler++;                                   \
            printf("  FEHLER Zeile %d: ", __LINE__);      \
            printf(__VA_ARGS__);                          \
            puts("");                                     \
        }                                                 \
    } while (0)

static unsigned g_saat = 1;
static double zufall(void)
{
    g_saat = g_saat * 1103515245u + 12345u;
    return ((g_saat >> 16) & 0x7fff) / 32767.0;
}
static double normal(void) { return sqrt(-2 * log(zufall() * 0.999 + 0.0005)) * cos(6.283185 * zufall()); }

typedef struct {
    double fluss, anstieg, ziel, start;          // g/s, Änderung je s, Ziel, Vorlast (Träger und Tasse)
    double verlust, funk;                        // Anteil verlorener Werte, Verzögerung bis … ms
    double stau;                                 // Anteil der Werte, die 0,6 bis 1,5 s hängen. Was danach kommt, wartet mit (TCP)
    double filter, puls, nachlauf_s, nachlauf_g; // Filter der Waage in s, Schwingung der Pumpe in g, wahrer Nachlauf
    double nach_tau;                             // so zäh tropft es nach (s)
    int tropf_ab;                                // erster Tropfen, ms nach dem Hebel
    int tasse_bei, weg_bei, weg_ms, ausreisser_bei;
    int luecke_ab, luecke_ms, stoss_bei;
    int aus_bei, aus_ms;                         // meldet „aus“, stellt sich beim Einschalten auf 0, start bleibt gleich
    int neustart_bei, neustart_ms;               // so lange kommt nichts, dann neuer start und auf 0
    int tara_bei, tara_ms;                       // so lange kommt nichts, danach auf 0
    bool tara_sprung;                            // Direktfunk: erkannt am ersten Wert danach
    int uhr_bei, uhr_ms;                         // Laufzeit der Waage springt um so viel
    int an_bei;                                  // bis dahin aus
    int hebel_nach, pause_ab, pause_ms;
    double spritz;                               // „Hebel runter“ entlastet die Brühgruppe: so viel Wasser trifft den Träger (g), nicht die Tasse
    int takt_ms;                                 // Abstand der Werte
    int jeder;                                   // nur jeder n-te Wert kommt an, 0 = alle
    int zacke_ab;                                // ab dann ist jeder zweite Wert 8 g zu hoch
    int ablehnen;                                // Stopp wird abgelehnt
    bool mitten;                                 // ESP startet mitten im Bezug
    int zweiter_ms;                              // so schnell nach „Hebel runter“ kommt der nächste Bezug, 0 = keiner
    uint32_t rezept;
    bool automatik;
    nwg_wahl_t wahl;
} fall_t;

typedef struct {
    uint32_t ereignisse;
    int stopps, fertig;
    double stopp_s, stopp_g, end_g;              // Zeit seit Hebel, wirklich in der Tasse beim Stopp und am Ende
    nwg_aus_t grund;                             // zuletzt gemeldet
    nwg_erg_t e;                                 // Ergebnis beim ersten „fertig“
} lauf_t;

static const fall_t NORMAL = {.fluss = 1.8, .ziel = 38, .start = 900, .funk = 60, .filter = 0.35, .puls = 0.05, .nachlauf_s = 0.5,
                              .nachlauf_g = 1.2, .nach_tau = 0.8, .tropf_ab = 6000, .tasse_bei = -1, .weg_bei = -1, .ausreisser_bei = -1, .luecke_ab = -1,
                              .stoss_bei = -1, .aus_bei = -1, .neustart_bei = -1, .tara_bei = -1, .uhr_bei = -1, .an_bei = -1, .zacke_ab = -1,
                              .hebel_nach = 2500, .pause_ab = -1, .takt_ms = 250, .automatik = true, .wahl = {.art = NWG_ART_GEWICHT}};

static bool zwischen(int64_t b, int ab, int ms) { return ab >= 0 && b >= ab && b < ab + ms; }

static lauf_t lauf(nwg_t *w, const fall_t *c)
{
    static int64_t uhr = 100000;
    static uint32_t nr = 5, start = 77;
    lauf_t r = {.stopp_s = -1};
    double kaffee = 0, nach_soll = 0, nach_ist = 0, null0 = c->start - 300;
    uint32_t tara_nr = 0;
    double anzeige = c->start + (c->tasse_bei >= 0 ? -150 : 0);
    struct { int64_t da; nwg_probe_t p; } post[64];
    int post_n = 0;
    int64_t post_zuletzt = 0;
    const int64_t t0 = uhr + 5000;
    int64_t naechst = uhr + (int64_t)(zufall() * c->takt_ms), stopp = -1, runter = -1;
    const int meldung = 40 + (int)(160 * zufall());
    uint32_t ms0 = 4000000000u;                  // läuft im Bezug über
    bool hebel = false, bezug = false, steht = false;
    for (int64_t t = uhr; t < t0 + 110000; t += 10) {
        const int64_t b = t - t0;
        if (b >= 0 && stopp < 0) hebel = bezug = true;
        if (stopp >= 0 && t - stopp > 150 && !c->ablehnen) bezug = false;          // die Hauptplatine beendet den Bezug, der Hebel ist noch oben
        if (stopp >= 0 && t - stopp > c->hebel_nach && runter < 0) {
            runter = t;
            nach_soll = fmin(nach_soll, nach_ist + 0.3);   // ohne Druck läuft kaum noch Kaffee
        }
        if (runter >= 0 && t - runter >= meldung) hebel = bezug = false;   // Entprellen 30 ms, STATUS alle 100 ms, Übertragung und Takt
        if (runter >= 0 && c->zweiter_ms && t - runter > c->zweiter_ms) hebel = bezug = true;
        const bool pause = zwischen(b, c->pause_ab, c->pause_ms);
        if (b > c->tropf_ab && stopp < 0 && !pause) {
            const double f = c->fluss + c->anstieg * (double)(b - c->tropf_ab) / 1000.0, an = (double)(b - c->tropf_ab) / 2500.0;
            kaffee += (f > 0 ? f : 0) * (an < 1 ? an : 1) * 0.01;
        }
        if (stopp >= 0) {
            const double d = (nach_soll - nach_ist) * 0.01 / c->nach_tau;
            nach_ist += d;
            kaffee += d;
        }
        double last = c->start + kaffee;
        if (c->tasse_bei >= 0 && b < c->tasse_bei) last -= 150;
        if (c->weg_bei >= 0 && b >= c->weg_bei && (!c->weg_ms || b < c->weg_bei + c->weg_ms)) last = c->start - 150;
        if (zwischen(b, c->stoss_bei, 400)) last += 60;
        if (runter >= 0) last += c->spritz * fmin(1, (double)(t - runter) / 100.0);
        const bool schnell = c->stoss_bei >= 0 || c->tasse_bei >= 0 || c->weg_bei >= 0;
        anzeige += (last - anzeige) * 0.01 / (schnell ? 0.2 : c->filter);
        const bool aus = zwischen(b, c->aus_bei, c->aus_ms) || (c->an_bei >= 0 && b < c->an_bei);
        const bool stumm = zwischen(b, c->neustart_bei, c->neustart_ms) || zwischen(b, c->tara_bei, c->tara_ms);
        if ((c->aus_bei >= 0 && b == c->aus_bei + c->aus_ms) || (c->an_bei >= 0 && b == c->an_bei) ||
            (c->tara_bei >= 0 && b == c->tara_bei + c->tara_ms))
            null0 = last;
        if (c->tara_bei >= 0 && b == c->tara_bei + c->tara_ms) {
            if (c->tara_sprung) null0 = anzeige, tara_nr = nr + 1;
            else nwg_tara(w, t);
        }
        if (c->neustart_bei >= 0 && b == c->neustart_bei + c->neustart_ms) {
            null0 = last;
            start++;
            nr = 0;
            ms0 = (uint32_t)-t;
        }
        if (c->uhr_bei >= 0 && b == c->uhr_bei) ms0 += (uint32_t)c->uhr_ms;
        if (t >= naechst) {
            naechst += c->takt_ms;
            nr++;
            nwg_probe_t p = {.start = start, .nr = nr, .ms = ms0 + (uint32_t)t, .ok = true};
            p.cg = (int32_t)lround((anzeige - null0 + c->puls * normal()) * 10) * 10;
            if (c->ausreisser_bei >= 0 && !steht && b >= c->ausreisser_bei) {
                p.cg = -20000;
                steht = true;
            }
            if (c->zacke_ab >= 0 && b >= c->zacke_ab && stopp < 0 && nr % 2) p.cg += 800;
            if (aus) p = (nwg_probe_t){.start = start, .nr = nr, .ms = p.ms, .grund = NWG_G_AUS};
            const bool weg = stumm || zufall() < c->verlust || (c->jeder && nr % (uint32_t)c->jeder) || zwischen(b, c->luecke_ab, c->luecke_ms);
            if (!weg && post_n < 64) {
                post[post_n].da = t + 5 + (int64_t)(c->stau > 0 && zufall() < c->stau ? 600 + 900 * zufall() : zufall() * c->funk);
                if (c->stau > 0 && post[post_n].da <= post_zuletzt) post[post_n].da = post_zuletzt + 10;
                post_zuletzt = post[post_n].da;
                post[post_n++].p = p;
            }
        }
        for (int i = 0; i < post_n;) {
            if (post[i].da > t) {
                i++;
                continue;
            }
            if (tara_nr && (int32_t)(post[i].p.nr - tara_nr) >= 0) {
                nwg_tara_sprung(w, t);
                tara_nr = 0;
            }
            nwg_probe(w, t, &post[i].p);
            if (zufall() < 0.1) nwg_probe(w, t, &post[i].p);       // doppelt
            post[i] = post[--post_n];
        }
        if (t % 100 || (c->mitten && b < 10000)) continue;
        nwg_lage_t l = {.bezug = bezug, .hebel = hebel, .pumpe = bezug && !pause, .automatik = c->automatik, .wahl = c->wahl, .rezept = c->rezept,
                        .shot_ms = b < 0 ? 0 : c->pause_ab < 0 ? (uint32_t)b : b < c->pause_ab + c->pause_ms ? 0 : (uint32_t)(b - c->pause_ab - c->pause_ms)};
        l.wahl.ziel_cg = (int32_t)(c->ziel * 100);
        const uint32_t e = nwg_takt(w, t, &l);
        r.ereignisse |= e;
        if (e & NWG_E_AUTO_AUS) r.grund = w->grund;
        if (e & NWG_E_STOPP) {
            if (!r.stopps++) {
                r.stopp_s = (double)b / 1000.0;
                r.stopp_g = kaffee;
            }
            if (c->ablehnen) nwg_abgelehnt(w);
        }
        if (stopp < 0 && (((e & NWG_E_STOPP) && !c->ablehnen) || kaffee > c->ziel + 15 || (b > 70000 && c->fluss < 0.5))) {
            stopp = t;
            nach_soll = c->fluss * c->nachlauf_s + c->nachlauf_g + 0.15 * normal();
        }
        if ((e & NWG_E_FERTIG) && !r.fertig++) r.e = w->erg;
        if (r.fertig && !c->zweiter_ms && !hebel) break;
        if (r.fertig && c->zweiter_ms && t - runter > c->zweiter_ms + 3000) break;
    }
    r.end_g = kaffee;
    uhr += 200000;
    const nwg_lage_t ruhe = {0};
    for (int i = 0; i < 200; i++) nwg_takt(w, uhr + i * 100, &ruhe);
    PRUEFE(w->phase == NWG_RUHE, "nicht in Ruhe");
    return r;
}

// 50 verschiedene Maschinen und Kaffees, je mehrere Bezüge hintereinander: nach drei Bezügen mindestens 9 von 10 in ±1 g
static void reihe(const char *name, fall_t c, double f0, double f1, int n)
{
    int gut = 0, erst = 0, ges = 0;
    g_saat = 1;                                   // immer dieselben Bezüge, egal welche Prüfungen davor laufen
    double schlimmster = 0, summe = 0;
    for (int d = 0; d < 50; d++) {
        nwg_t w;
        nwg_init(&w, NULL);
        c.nachlauf_s = 0.2 + 0.9 * zufall();
        c.nachlauf_g = 1 + 8 * zufall();          // an der R58 gemessen: 9 g
        c.filter = 0.1 + 0.5 * zufall();
        for (int i = 0; i < n; i++) {
            c.fluss = f0 + (f1 - f0) * zufall();
            c.anstieg = fmax(0.004 * normal(), -0.002 * c.fluss);   // versiegt nie vor dem Ziel
            const lauf_t r = lauf(&w, &c);
            const double a = fabs(r.end_g - c.ziel);
            // 1,2 g: Was nach „Hebel runter“ noch tropft (0,3 g), zählt nicht, und die Waage hinkt ihrem Filter hinterher. Fehlen kurz vorher Werte,
            // fehlt auch, was in der Zeit lief
            PRUEFE(r.stopps == 1, "%s: %d Stopps (Grund %d, Bezug %d)", name, r.stopps, r.grund, i);
            PRUEFE(r.e.gewogen && fabs(r.e.end_cg / 100.0 - r.end_g) < 1.2 + 3 * c.puls + (c.verlust > 0 ? 1.4 : 0), "%s: gewogen %d, %.2f statt %.2f g", name, r.e.gewogen, r.e.end_cg / 100.0, r.end_g);
            if (i < 3) erst += a <= 1;
            else {
                gut += a <= 1;
                ges++;
                summe += a;
                if (a > schlimmster) schlimmster = a;
            }
        }
        PRUEFE(nwg_lern_gueltig(&w.lern), "Lernwerte ungültig");
    }
    printf("  %-34s erste 3: %3d %%, danach %5.1f %% in ±1 g, im Mittel %.2f g, schlimmster %.2f g\n", name, erst * 100 / 150, gut * 100.0 / ges, summe / ges, schlimmster);
    PRUEFE(gut >= ges * 0.9, "%s: weniger als 90 %% in ±1 g", name);
    PRUEFE(c.stau <= 0 || schlimmster < 1.5, "%s: eine Funkpause macht die Tasse zu voll (%.1f g)", name, schlimmster);
}

// Der erste echte Bezug: Stopp bei 35,8 g, 1,9 g/s, danach 9,2 g in 14,5 s, am Ende 45 g statt 38 g und nichts gelernt
static void zaeh(void)
{
    fall_t c = NORMAL;
    c.fluss = 1.9, c.nachlauf_s = 0, c.nachlauf_g = 9.2, c.nach_tau = 4.6, c.hebel_nach = 11500;   // so lange blieb er damals oben
    for (int alt = 0; alt < 2; alt++) {          // Werkswerte und die alten, viel zu kleinen
        nwg_t w;
        nwg_init(&w, NULL);
        if (alt) w.lern.v_s = 0.4f, w.lern.rest_g = 1.5f;
        for (int i = 0; i < 6; i++) {
            const lauf_t r = lauf(&w, &c);
            PRUEFE(r.stopps == 1 && r.e.gelernt, "zäh %d, Bezug %d: %d Stopps, gelernt %d", alt, i, r.stopps, r.e.gelernt);
            // Gewogen wird, sobald es nur noch tropft. Was bis „Hebel runter“ noch fällt, zählt nicht
            PRUEFE(fabs(r.e.end_cg / 100.0 - 38) < (i || !alt ? 1.2 : 9) && r.end_g - r.e.end_cg / 100.0 < 2.2, "zäh %d, Bezug %d: %.1f g, am Ende %.1f g", alt, i, r.e.end_cg / 100.0, r.end_g);
        }
        // Ein einzelner Ausrutscher ändert nichts, eine neue Gewohnheit schon
        const float vor = nwg_nachlauf(&w, 1.9f, 0);
        fall_t kurz = c;
        kurz.nachlauf_g = 2.0, kurz.nach_tau = 0.8;
        PRUEFE(!lauf(&w, &kurz).e.gelernt && nwg_nachlauf(&w, 1.9f, 0) == vor, "aus einem Ausrutscher gelernt");
        PRUEFE(lauf(&w, &kurz).e.gelernt, "zweimal gleich ist kein Ausrutscher");
        for (int i = 0; i < 3; i++) lauf(&w, &kurz);
        const lauf_t r = lauf(&w, &kurz);
        PRUEFE(fabs(r.end_g - 38) < 1.5, "neue Gewohnheit: %.1f g", r.end_g);
    }
}

// 2 bis 3 s nach dem Stopp geht der Hebel runter, dabei spritzt Wasser aus der Brühgruppe auf den Träger der Tassen. Das ist kein
// Kaffee: Es darf weder im Ergebnis noch in den gelernten Werten stehen
static void spritzer(void)
{
    for (int f = 0; f < 4; f++) {
        fall_t c = NORMAL;
        c.fluss = 1.9, c.nachlauf_s = 0, c.nachlauf_g = 9.2, c.nach_tau = 4.6, c.spritz = 3, c.filter = 0.15;
        if (f == 1) c.verlust = 0.15, c.funk = 150;
        if (f == 2) c.stau = 0.05;               // Werte kommen bis 1,5 s später an: Es zählt, wann gemessen wurde
        if (f == 3) c.spritz = 8;
        nwg_t w;
        nwg_init(&w, NULL);
        for (int i = 0; i < 12; i++) {
            c.hebel_nach = 2000 + (int)(1000 * zufall());
            const lauf_t r = lauf(&w, &c);
            PRUEFE(r.stopps == 1 && r.fertig == 1 && r.e.gewogen, "Spritzer %d, Bezug %d: %d Stopps, gewogen %d", f, i, r.stopps, r.e.gewogen);
            PRUEFE(fabs(r.e.end_cg / 100.0 - r.end_g) < 1.4, "Spritzer %d, Bezug %d: %.2f g gemeldet, %.2f g in der Tasse", f, i, r.e.end_cg / 100.0, r.end_g);
            if (i >= 4) PRUEFE(fabs(r.end_g - 38) < 1.6, "Spritzer %d, Bezug %d: %.1f g statt 38 g", f, i, r.end_g);
        }
    }
    // Von Hand beendet: Stopp und „Hebel runter“ sind eins
    fall_t c = NORMAL;
    c.wahl.art = NWG_ART_AUS, c.spritz = 3, c.hebel_nach = 0, c.nachlauf_g = 0.3, c.nachlauf_s = 0;
    nwg_t w;
    nwg_init(&w, NULL);
    const lauf_t r = lauf(&w, &c);
    PRUEFE(!r.stopps && r.e.gewogen && fabs(r.e.end_cg / 100.0 - r.end_g) < 1.0, "von Hand: %.2f statt %.2f g", r.e.end_cg / 100.0, r.end_g);
    // Zieht der Hebel sofort nach, war vom Nachtropfen noch nichts zu sehen: daraus nicht lernen
    c = NORMAL;
    c.hebel_nach = 500;
    PRUEFE(!lauf(&w, &c).e.gelernt, "aus 0,5 s Nachtropfen gelernt");
}

// Mittlere Abweichung vom Ziel, wenn alles eingelernt ist
static double streuung(fall_t c)
{
    double summe = 0;
    int n = 0;
    g_saat = 1;
    for (int d = 0; d < 60; d++) {
        nwg_t w;
        nwg_init(&w, NULL);
        c.nachlauf_s = 0.2 + 0.9 * zufall();
        c.nachlauf_g = 1 + 8 * zufall();
        for (int i = 0; i < 15; i++) {
            c.fluss = 1.4 + 0.8 * zufall();
            const lauf_t r = lauf(&w, &c);
            PRUEFE(r.stopps == 1 && r.fertig == 1 && r.e.gewogen, "dicht: %d Stopps, gewogen %d", r.stopps, r.e.gewogen);
            if (i >= 5) summe += fabs(r.end_g - c.ziel), n++;
        }
    }
    return summe / n;
}

// Die Nano misst alle 107 ms: Jeder Wert muss in die Rechnung, nicht nur jeder zweite
static void dicht(void)
{
    const unsigned saat = g_saat;
    fall_t c = NORMAL;
    c.takt_ms = 107, c.puls = 0.25, c.filter = 0.2;
    const double alle = streuung(c);
    c.jeder = 2;
    const double halb = streuung(c);
    printf("  alle 107 ms: im Mittel %.3f g daneben, mit jedem zweiten Wert %.3f g\n", alle, halb);
    g_saat = saat;
    PRUEFE(alle < 0.9 * halb, "dichte Werte bringen nichts: %.3f statt %.3f g", alle, halb);
}

static nwg_t W;
static lauf_t R;
static fall_t C;
#define FALL(...) (nwg_init(&W, NULL), W.lern.v_s = 0.4f, W.lern.rest_g = 1.5f, C = NORMAL, __VA_ARGS__, R = lauf(&W, &C))
#define NAH(g) (R.stopps == 1 && fabs(R.end_g - 38) < (g))

static void lagen(void)
{
    FALL(C.automatik = false);
    PRUEFE(!R.stopps && R.e.gewogen, "Automatik aus darf nicht stoppen, wiegt aber");
    FALL(C.ziel = 0);
    PRUEFE(!R.stopps, "ohne Ziel darf nicht stoppen");
    FALL(C.luecke_ab = 12000, C.luecke_ms = 700);
    PRUEFE(NAH(4) && !(R.ereignisse & NWG_E_AUTO_AUS), "kurze Lücke: %d %.1f", R.stopps, R.end_g);
    FALL(C.luecke_ab = 12000, C.luecke_ms = 4000);
    PRUEFE(NAH(4) && R.grund == NWG_AUS_WAAGE_WEG && !R.e.gelernt && R.e.gewogen, "lange Lücke, die Waage kommt wieder: %d %.1f", R.stopps, R.end_g);
    FALL(C.luecke_ab = 12000, C.luecke_ms = 90000);
    PRUEFE(!R.stopps && R.grund == NWG_AUS_WAAGE_WEG && !R.e.gewogen, "Waage bleibt weg: %d, gewogen %d", R.stopps, R.e.gewogen);
    // Eine lange Lücke über dem Ziel stoppt nicht von allein, erst der nächste Wert
    FALL(C.luecke_ab = 23000, C.luecke_ms = 5000);
    PRUEFE(R.stopps == 1 && R.stopp_s >= 28, "Stopp allein aus der Vorhersage: %.1f s", R.stopp_s);
    FALL(C.luecke_ab = 12000, C.luecke_ms = 4000, C.stoss_bei = 15900);
    PRUEFE(!R.stopps || fabs(R.end_g - 38) < 5, "Stoß nach Lücke: %d %.1f", R.stopps, R.end_g);
    FALL(C.weg_bei = 14000);
    PRUEFE(!R.stopps && R.grund == NWG_AUS_TASSE_WEG && !R.e.gewogen, "Tasse weg: %d %d", R.stopps, R.grund);
    FALL(C.weg_bei = 14000, C.weg_ms = 3000);
    PRUEFE(!R.stopps && R.grund == NWG_AUS_TASSE_WEG && R.e.gewogen && !R.e.gelernt, "Tasse kurz weg: %d %d, gewogen %d", R.stopps, R.grund, R.e.gewogen);
    FALL(C.ausreisser_bei = 14000);
    PRUEFE(NAH(4) && !(R.ereignisse & NWG_E_AUTO_AUS), "ein einzelner Ausreißer: %d %.1f Grund %d", R.stopps, R.end_g, R.grund);
    FALL(C.tasse_bei = 3000);
    PRUEFE(NAH(4), "Tasse nach dem Hebel: %d %.1f Grund %d", R.stopps, R.end_g, R.grund);
    // Tasse erst gestellt, wenn der Kaffee schon läuft: es zählt, was von da an in die Tasse läuft. Bis 5 g vorher, egal in welchem Augenblick
    for (int ms = 7300; ms <= 10000; ms += 50) {
        FALL(C.tasse_bei = ms, C.tropf_ab = 7000);
        PRUEFE(R.stopps == 1 && R.end_g > 36 && R.end_g < 45, "Tasse nach %d ms unter den laufenden Kaffee: %d %.1f", ms, R.stopps, R.end_g);
        PRUEFE(!R.e.gelernt || ms < 9000, "Tasse nach %d ms: daraus darf er nicht lernen", ms);
    }
    // Ist schon mehr in der Tasse, bleibt ein Sprung ein Stoß
    FALL(C.tasse_bei = 14000, C.tropf_ab = 7000);
    PRUEFE(!R.stopps && R.grund == NWG_AUS_STOSS, "150 g dazu bei halb voller Tasse: %d, Grund %d", R.stopps, R.grund);
    FALL(C.stoss_bei = 13000);
    PRUEFE((R.stopps == 1 && fabs(R.end_g - 38) < 5 && !R.e.gelernt) || !R.stopps, "Stoß: %d %.1f", R.stopps, R.end_g);
    FALL(C.pause_ab = 8000, C.pause_ms = 5000);
    PRUEFE(NAH(4), "Vorbrühen: %d %.1f", R.stopps, R.end_g);
    FALL(C.fluss = 4.5);
    PRUEFE(R.stopps == 1 && R.e.ungenau && !R.e.gelernt, "sehr schnell: stoppen, aber nicht lernen");
    FALL(C.takt_ms = 100);
    PRUEFE(NAH(4) && R.e.gewogen && fabs(R.e.end_cg / 100.0 - R.end_g) < 0.5, "10 Werte je Sekunde: %.1f, gemeldet %.2f", R.end_g, R.e.end_cg / 100.0);
    FALL(C.takt_ms = 107, C.zacke_ab = 12000);
    PRUEFE(!R.stopps || R.end_g > 34, "jeder zweite Wert falsch: zu früh gestoppt bei %.1f g", R.end_g);
    for (int ms = 60; ms <= 240; ms += 20) {
        FALL(C.takt_ms = ms, C.hebel_nach = 14000);
        PRUEFE(NAH(4) && R.fertig == 1 && R.e.gewogen && R.e.gelernt && fabs(R.e.end_cg / 100.0 - R.end_g) < 0.5, "alle %d ms: %d Stopps, %.1f g, gemeldet %.2f, gelernt %d", ms, R.stopps, R.end_g, R.e.end_cg / 100.0, R.e.gelernt);
    }
    FALL(C.takt_ms = 1000);
    PRUEFE(R.stopps == 1 && R.end_g < 45, "nur ein Wert je Sekunde: %d %.1f", R.stopps, R.end_g);
    FALL(C.takt_ms = 500);
    PRUEFE(NAH(4), "zwei Werte je Sekunde: %d %.1f", R.stopps, R.end_g);
}

// Der Nullwert geht verloren: Das Gewicht darf diesen Bezug nicht mehr beenden, auch wenn die Waage wieder sauber sendet
static void nullwert(void)
{
    FALL(C.aus_bei = 12000, C.aus_ms = 3000);
    PRUEFE(!R.stopps && R.grund == NWG_AUS_ABGESCHALTET && !R.e.gewogen && !R.e.gelernt, "im Bezug aus und wieder an: Stopp bei %.1f g, Grund %d", R.stopp_g, R.grund);
    FALL(C.aus_bei = 12000, C.aus_ms = 3000, C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 28000);
    PRUEFE(R.stopps == 1 && R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 28) < 0.3 && !R.e.gewogen && !R.e.gelernt, "aus und an, dann zählt die Zeit: %d %.1f s", R.e.stopp, R.stopp_s);
    FALL(C.neustart_bei = 12000, C.neustart_ms = 3000);
    PRUEFE(!R.stopps && !R.e.gewogen, "Neustart mit 3 s Pause: Stopp bei %.1f g, Grund %d", R.stopp_g, R.grund);
    FALL(C.neustart_bei = 14000, C.neustart_ms = 0);
    PRUEFE(!R.stopps && R.grund == NWG_AUS_NEUSTART, "Neustart ohne Pause: %d %d", R.stopps, R.grund);
    FALL(C.tara_bei = 12000, C.tara_ms = 2500);
    PRUEFE(!R.stopps && !R.e.gewogen, "Tara in einer Lücke: Stopp bei %.1f g", R.stopp_g);
    FALL(C.tara_bei = 12000, C.tara_ms = 0);
    PRUEFE(!R.stopps && R.grund == NWG_AUS_TARA, "Tara mitten im Bezug: %d %d", R.stopps, R.grund);
    // Vor dem ersten Tropfen und höchstens 6 s nach dem Hebel gilt der neue Nullwert
    FALL(C.tara_bei = 2000, C.tara_ms = 0);
    PRUEFE(NAH(4), "Tara gleich nach dem Hebel: %d %.1f", R.stopps, R.end_g);
    // Direktfunk: Der Hebel tariert, die Waage braucht dafür bis zu 4 s. Läuft dann schon Kaffee, wird weitergerechnet
    static const int TARA[] = {300, 1400, 3000, 4100, 5900, 6100, 6400, 7500, 9000, 12000, 18000};
    for (int v = 0; v < 2; v++)                   // die Nano schickt alle 107 ms
        for (size_t i = 0; i < sizeof TARA / sizeof *TARA; i++)
            for (int n = 0; n < 20; n++) {
                FALL(C.tara_bei = TARA[i], C.tara_ms = 0, C.tara_sprung = true, C.takt_ms = v ? 107 : 250);
                PRUEFE(NAH(3) && R.e.stopp == NWG_S_GEWICHT && R.e.gewogen && !(R.ereignisse & NWG_E_AUTO_AUS), "Tara am Hebel wirkt nach %d ms: %d Stopps, %.1f g, Grund %d", TARA[i], R.stopps, R.end_g, R.grund);
                PRUEFE(fabs(R.e.end_cg / 100.0 - R.end_g) < 1.0, "Tara nach %d ms: %.2f statt %.2f g", TARA[i], R.e.end_cg / 100.0, R.end_g);
            }
    FALL(C.tara_bei = 12000, C.tara_ms = 1000, C.tara_sprung = true);
    PRUEFE(NAH(4) && R.e.gewogen, "Tara in einer kurzen Lücke: %d %.1f, Grund %d", R.stopps, R.end_g, R.grund);
    // Was in einer langen Lücke lief, weiß niemand
    FALL(C.tara_bei = 12000, C.tara_ms = 3500, C.tara_sprung = true, C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 28000);
    PRUEFE(R.stopps == 1 && R.e.stopp == NWG_S_ZEIT && !R.e.gewogen, "Tara in einer langen Lücke, dann nach Zeit: %d %.1f s", R.e.stopp, R.stopp_s);
    FALL(C.aus_bei = 500, C.aus_ms = 3000);
    PRUEFE(NAH(4), "geht mit dem Hebel aus und gleich wieder an: %d %.1f", R.stopps, R.end_g);
    FALL(C.neustart_bei = 500, C.neustart_ms = 3000);
    PRUEFE(NAH(4), "startet mit dem Hebel neu: %d %.1f", R.stopps, R.end_g);
    FALL(C.an_bei = 3000);
    PRUEFE(NAH(4), "geht erst mit dem Hebel an: %d %.1f Grund %d", R.stopps, R.end_g, R.grund);
    FALL(C.aus_bei = 5000, C.aus_ms = 3000, C.tropf_ab = 12000);
    PRUEFE(!R.stopps && !R.e.gewogen, "neue Null erst 8 s nach dem Hebel: %d %.1f", R.stopps, R.end_g);
    FALL(C.an_bei = 12000);
    PRUEFE(!R.stopps && R.grund == NWG_AUS_WAAGE_WEG && !R.e.gewogen, "Waage kommt zu spät: %d %d", R.stopps, R.grund);
    // So ist es jetzt immer: Der Hebel schaltet die Waage ein, mit der Tasse darauf meldet sie erst nach ms 0,0 g, davor „aus“
    static const int AN[] = {1000, 2000, 3000, 5000};
    for (int v = 0; v < 2; v++)
        for (int i = 0; i < 4; i++)
            for (int n = 0; n < 20; n++) {        // jedes Mal andere Laufzeiten im Funk
                FALL(C.an_bei = AN[i], v ? (C.pause_ab = 3000, C.pause_ms = 4000, C.tropf_ab = 8500) : 0);
                PRUEFE(NAH(3) && R.e.stopp == NWG_S_GEWICHT && R.e.gewogen && !(R.ereignisse & NWG_E_AUTO_AUS), "an nach %d ms, Vorbrühen %d: %d Stopps, %.1f g, Grund %d", AN[i], v, R.stopps, R.end_g, R.grund);
                PRUEFE(fabs(R.e.end_cg / 100.0 - R.end_g) < 0.5, "an nach %d ms, Vorbrühen %d: Nullwert daneben, %.2f statt %.2f g", AN[i], v, R.e.end_cg / 100.0, R.end_g);
            }
    for (int v = 0; v < 2; v++) {
        FALL(C.an_bei = NWG_WARTE_MS + 300, C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 28000, v ? (C.pause_ab = 3000, C.pause_ms = 4000, C.tropf_ab = 8500) : 0);
        PRUEFE(R.stopps == 1 && R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - (v ? 35 : 28)) < 0.3 && !R.e.gewogen && !R.e.gelernt, "erst nach 6 s an, dann nach Zeit: %d %.1f s", R.e.stopp, R.stopp_s);
        FALL(C.an_bei = NWG_WARTE_MS + 300, v ? (C.pause_ab = 3000, C.pause_ms = 4000, C.tropf_ab = 8500) : 0);
        PRUEFE(!R.stopps && R.grund == NWG_AUS_WAAGE_WEG && !R.e.gewogen, "erst nach 6 s an, dann von Hand: %d %d", R.stopps, R.grund);
    }
    // Der ESP startet mitten im Bezug: von Hand zu Ende, auch nach Zeit
    FALL(C.mitten = true);
    PRUEFE(!R.stopps && !R.e.gewogen, "ESP startet im Bezug: %d", R.stopps);
    FALL(C.mitten = true, C.wahl.art = NWG_ART_ZEIT, C.wahl.ziel_ms = 20000);
    PRUEFE(!R.stopps, "ESP startet im Bezug, nach Zeit: %d", R.stopps);
}

static void unsinn(void)
{
    FALL(C.uhr_bei = 20000, C.uhr_ms = -900000);
    PRUEFE(NAH(4), "Uhr der Waage springt zurück: %d %.1f", R.stopps, R.end_g);
    FALL(C.uhr_bei = 20000, C.uhr_ms = 500000);
    PRUEFE(NAH(4), "Uhr der Waage springt vor: %d %.1f", R.stopps, R.end_g);
    FALL(C.uhr_bei = 20000, C.uhr_ms = 1500);
    PRUEFE(NAH(4), "Uhr der Waage springt wenig vor: %d %.1f", R.stopps, R.end_g);
    // Beliebige Werte: kein Absturz, kein undefiniertes Verhalten, höchstens ein Stopp je Bezug, Lernwerte bleiben gültig
    int stopps = 0;
    nwg_init(&W, NULL);
    uint32_t nr = 0;
    int64_t t = 1000;
    for (int i = 0; i < 400000; i++) {
        t += (int64_t)(zufall() * 120) + (zufall() < 0.001 ? 90000 : 0);
        nwg_probe_t p = {.start = zufall() < 0.002 ? (uint32_t)(zufall() * 9) : W.start, .nr = zufall() < 0.01 ? (uint32_t)(zufall() * 4e9) : ++nr,
                         .ms = zufall() < 0.01 ? (uint32_t)(zufall() * 4e9) : (uint32_t)t, .ok = zufall() > 0.02, .grund = (uint8_t)(zufall() * 5)};
        p.cg = zufall() < 0.02 ? (int32_t)((zufall() - 0.5) * 4.2e9) : (int32_t)(t / 6 % 6000);
        nwg_probe(&W, t, &p);
        if (zufall() < 0.0005) nwg_tara(&W, t);
        if (zufall() < 0.0005) nwg_tara_sprung(&W, t);
        const bool bezug = t / 40000 % 2;
        nwg_lage_t l = {.bezug = bezug, .hebel = bezug, .pumpe = zufall() > 0.05, .automatik = true, .shot_ms = (uint32_t)(t % 40000), .rezept = (uint32_t)(t / 80000 % 40),
                        .wahl = {.art = (uint8_t)(t / 80000 % 4), .ziel_cg = 3800, .ziel_ms = 25000}};
        static bool vor;
        static int je;
        if (bezug && !vor) je = 0;
        vor = bezug;
        if (nwg_takt(&W, t, &l) & NWG_E_STOPP) {
            stopps++;
            PRUEFE(bezug && ++je == 1, "%d Stopps in einem Bezug", je);
            if (zufall() < 0.3) nwg_abgelehnt(&W);
        }
        int32_t cg;
        (void)nwg_letzter(&W, t, &cg);
        (void)nwg_netto(&W, &cg);
    }
    PRUEFE(nwg_lern_gueltig(&W.lern), "Lernwerte nach Unsinn ungültig");
    printf("  Unsinn: %d Stopps\n", stopps);
    // Großer Sprung nach langer Lücke (Überlauf beim Quadrieren)
    nwg_init(&W, NULL);
    const nwg_lage_t aus = {0}, an = {.bezug = true, .hebel = true, .pumpe = true, .automatik = true, .wahl = {.art = NWG_ART_GEWICHT, .ziel_cg = 3800}};
    nwg_takt(&W, 1, &aus);
    nwg_takt(&W, 100, &an);
    nwg_probe(&W, 200, &(nwg_probe_t){1, 1, 1, 0, true, 0});
    nwg_probe(&W, 90200, &(nwg_probe_t){1, 2, 90001, 990000, true, 0});
    PRUEFE(!(nwg_takt(&W, 90300, &an) & NWG_E_STOPP), "Sprung um 9,9 kg");
}

static void zeit(void)
{
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 30000);
    PRUEFE(R.stopps == 1 && R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_KEINER, "zuerst Gewicht: %d", R.e.stopp);
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 30000, C.fluss = 0.8);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 30) < 0.3 && R.e.hinweis == NWG_H_ZU_LANGSAM && R.e.gelernt, "zu langsam, Ziel verfehlt, Empfehlung „gröber“: %d %.1f %d", R.e.stopp, R.stopp_s, R.e.hinweis);
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 30000, C.wahl.schnell_ms = 20000, C.fluss = 2.9);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_ZU_SCHNELL, "zu schnell, Empfehlung „feiner“: %d %d %.1f", R.e.stopp, R.e.hinweis, R.stopp_s);
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 28000, C.luecke_ab = 10000, C.luecke_ms = 60000);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && !R.e.gelernt && R.grund == NWG_AUS_WAAGE_WEG && R.e.hinweis == NWG_H_KEINER, "Waage weg, die Zeit greift: %d", R.e.stopp);
    // Brew Ratio: Die Zeit springt nur ein, wenn das Gewicht ausfällt
#define ERSATZ C.wahl.zeit_ersatz = true, C.wahl.ziel_ms
    FALL(ERSATZ = 15000);
    PRUEFE(NAH(4) && R.e.stopp == NWG_S_GEWICHT && R.stopp_s > 20, "Waage da: Die Zeit darf nicht stoppen: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(ERSATZ = 15000, C.fluss = 0.3);
    PRUEFE(!R.stopps, "Waage da, Ziel nie erreicht: %.1f", R.stopp_s);
    FALL(ERSATZ = 28000, C.luecke_ab = 10000, C.luecke_ms = 90000);
    PRUEFE(R.stopps == 1 && R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 28) < 0.3 && !R.e.gelernt && R.e.hinweis == NWG_H_KEINER, "Waage weg, Zeit springt ein: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(ERSATZ = 28000, C.an_bei = 200000);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 28) < 0.3, "nie eine Waage: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(ERSATZ = 28000, C.an_bei = 200000, C.wahl.ab_tropfen = true);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 28) < 0.3, "ohne Waage kein erster Tropfen, es zählt der Hebel: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(ERSATZ = 18000, C.neustart_bei = 12000, C.neustart_ms = 2000);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 18) < 0.3, "Waage startet neu, Nullwert verloren: %d %.1f", R.e.stopp, R.stopp_s);
    // Funkpause nach der Zeit: Kommt die Waage wieder, zählt das Gewicht. Bleibt sie weg, ist nach 5 s Schluss
    FALL(ERSATZ = 15000, C.luecke_ab = 16000, C.luecke_ms = 4000);
    PRUEFE(NAH(4) && R.e.stopp == NWG_S_GEWICHT, "Funkpause bricht den Bezug nicht ab: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(ERSATZ = 15000, C.luecke_ab = 18000, C.luecke_ms = 90000);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 23) < 0.6, "nach der Zeit ausgefallen: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(ERSATZ = 15000, C.luecke_ab = 10000, C.luecke_ms = 90000, C.automatik = false);
    PRUEFE(!R.stopps, "ohne Automatik stoppt nichts");
    FALL(ERSATZ = 0, C.luecke_ab = 10000, C.luecke_ms = 90000);
    PRUEFE(!R.stopps, "ohne Zeit im Rezept bleibt es beim Hebel");
    FALL(C.wahl.grenze_ms = 40000, C.fluss = 0.3);
    PRUEFE(R.e.stopp == NWG_S_GRENZE && fabs(R.stopp_s - 40) < 0.3, "Notgrenze: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(C.wahl.art = NWG_ART_ZEIT, C.wahl.ziel_ms = 25000, C.ziel = 60);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 25) < 0.3, "nur Zeit: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(C.wahl.art = NWG_ART_ZEIT, C.wahl.ziel_ms = 25000, C.ziel = 60, C.an_bei = 200000);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 25) < 0.3 && !R.e.gewogen && !(R.ereignisse & NWG_E_AUTO_AUS), "nur Zeit, ohne Waage: %d %.1f", R.e.stopp, R.stopp_s);
    // Die Bezugszeit beginnt wie auf den Displays erst nach der Pause des Vorbrühens
    FALL(C.wahl.art = NWG_ART_ZEIT, C.wahl.ziel_ms = 20000, C.ziel = 60, C.pause_ab = 3000, C.pause_ms = 4000);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && fabs(R.stopp_s - 27) < 0.3 && R.e.shot_ms >= 20000 && R.e.shot_ms < 20300, "Zeit mit Vorbrühen: %.1f", R.stopp_s);
    FALL(C.wahl.art = NWG_ART_ZEIT, C.wahl.ziel_ms = 15000, C.wahl.ab_tropfen = true, C.wahl.grenze_ms = 50000);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && R.stopp_s > 21.5 && R.stopp_s < 24, "ab Tropfen: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(C.wahl.art = NWG_ART_ZEIT, C.wahl.ziel_ms = 15000, C.wahl.ab_tropfen = true, C.wahl.grenze_ms = 30000, C.an_bei = 200000);
    PRUEFE(R.e.stopp == NWG_S_GRENZE && fabs(R.stopp_s - 30) < 0.3, "ab Tropfen ohne Waage: %d %.1f", R.e.stopp, R.stopp_s);
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 20000, C.automatik = false);
    PRUEFE(!R.stopps, "Rückspülen: Die Zeit darf nicht stoppen");
    FALL(C.wahl.art = NWG_ART_AUS, C.wahl.grenze_ms = 20000);
    PRUEFE(!R.stopps, "Art aus darf nicht stoppen");
    FALL(C.ablehnen = 1, C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 30000);
    PRUEFE(R.stopps == 1 && R.grund == NWG_AUS_ABGELEHNT && R.e.stopp == NWG_S_KEINER && !R.e.gelernt, "abgelehnt, nicht wiederholen: %d %d", R.stopps, R.grund);
    // Leerbezug: Wasser ohne Tasse auf der Waage. Es kommt nie Gewicht dazu
    FALL(C.fluss = 0);
    PRUEFE(!R.stopps && R.e.gewogen && fabs(R.e.end_cg / 100.0 - R.end_g) < 0.5, "Leerbezug: %d %d", R.stopps, R.e.end_cg);
    // Der nächste Bezug beginnt, während der vorige noch austropft: beide werden gemeldet
    FALL(C.zweiter_ms = 600, C.hebel_nach = 300);
    PRUEFE(R.fertig >= 1 && R.e.stopp == NWG_S_GEWICHT && R.stopps == 1, "zweiter Bezug sofort: fertig %d, Stopp %d", R.fertig, R.e.stopp);
    FALL(C.hebel_nach = 9000);
    PRUEFE(R.fertig == 1 && W.erg.hebel_ms > 8500 && W.erg.hebel_ms < 9500, "Hebel lange nach dem Stopp: %u ms", (unsigned)W.erg.hebel_ms);
}

// Empfehlung nach dem Bezug (Paket 02). dosis_ist_dg/dosis_soll_dg trägt, was n_waage_kern.c aus der gewogenen
// Menge und dem Rezept füllt, 0 = unbekannt. Der Normallauf endet nach Gewicht bei rund 26 s; Zielzeit 28 s heißt
// für die neue Grenze 32,2 s. Bewusst langsamere Bezüge laufen bei 1,2 g/s rund 36 s.
static void empfehlungen(void)
{
    FALL(C.wahl.dosis_ist_dg = 180, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_KEINER, "genau passend: Stopp %d, %.1f s, Hinweis %d", R.e.stopp, R.stopp_s, R.e.hinweis);
    // Bezug des Betreibers: 18,4 g gegen 18 g sind unter 3 %, es gibt keinen Hinweis
    FALL(C.wahl.dosis_ist_dg = 184, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000);
    PRUEFE(R.e.hinweis == NWG_H_KEINER, "0,4 g sind Messrauschen: %d", R.e.hinweis);
    // 2 g unter dem Rezept, und der Bezug läuft dabei zu langsam: zuerst die Dosis
    FALL(C.wahl.dosis_ist_dg = 160, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000, C.fluss = 1.2);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_MEHR_KAFFEE, "zu wenig Kaffee schlägt den Mahlgrad: Stopp %d, Hinweis %d", R.e.stopp, R.e.hinweis);
    FALL(C.wahl.dosis_ist_dg = 195, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000);
    PRUEFE(R.e.hinweis == NWG_H_WENIG_KAFFEE, "zu viel Kaffee: %d", R.e.hinweis);
    // Nur die Zeit abweichend, Dosis passt
    FALL(C.wahl.dosis_ist_dg = 180, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000, C.fluss = 1.2);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_ZU_LANGSAM, "nur die Zeit: Stopp %d, %.1f s, Hinweis %d", R.e.stopp, R.stopp_s, R.e.hinweis);
    // Bestandsregel bleibt: Nach Zeit beendet und mehr als 10 % Ziel verfehlt
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 30000, C.fluss = 0.8);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && R.e.hinweis == NWG_H_ZU_LANGSAM, "Bestandsregel Zeit: %d, Hinweis %d", R.e.stopp, R.e.hinweis);
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 30000, C.wahl.schnell_ms = 20000, C.fluss = 2.9);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_ZU_SCHNELL, "Bestandsregel schnell: %d, Hinweis %d", R.e.stopp, R.e.hinweis);
    // Bezüge, die nicht zählen
    FALL(C.wahl.dosis_ist_dg = 160, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000, C.an_bei = 200000);
    PRUEFE(!R.e.gewogen && R.e.hinweis == NWG_H_KEINER, "ohne gültiges Gewicht: gewogen %d, Hinweis %d", R.e.gewogen, R.e.hinweis);
    FALL(C.wahl.dosis_ist_dg = 160, C.wahl.dosis_soll_dg = 180, C.ablehnen = 1);
    PRUEFE(R.grund == NWG_AUS_ABGELEHNT && R.e.hinweis == NWG_H_KEINER, "Stopp abgelehnt: %d, Hinweis %d", R.grund, R.e.hinweis);
    // Automatik aus (Rueckspuelen, "von Hand"): kein Stopp, und damit auch keine Empfehlung. Das ist die
    // Stopp-Sperre (Zeile 520), nicht die Spuel-Ausnahme: die steht in n_waage_kern.c:259 (dosis_ist_dg = 0)
    FALL(C.wahl.dosis_ist_dg = 160, C.wahl.dosis_soll_dg = 180, C.automatik = false);
    PRUEFE(!R.stopps && R.e.hinweis == NWG_H_KEINER, "Automatik aus: %d Stopps, Hinweis %d", R.stopps, R.e.hinweis);
    // Brew Ratio: n_waage_kern.c bildet VERHAELTNIS auf GEWICHT ab (n_waage.h), hier kommt es also als GEWICHT an.
    // Ohne Menge im Rezept gibt es keine Dosis-Empfehlung, nur den Mahlgrad
    FALL(C.wahl.art = NWG_ART_GEWICHT, C.wahl.ziel_ms = 28000, C.fluss = 1.2);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_ZU_LANGSAM, "Brew Ratio ohne Rezeptdosis: Stopp %d, Hinweis %d", R.e.stopp, R.e.hinweis);
    // M1: Ohne Stopp gibt es keine Empfehlung, auch keine zur Dosis (n_waage.c:520). Paritaet zum Simulator
    FALL(C.wahl.art = NWG_ART_AUS, C.wahl.dosis_ist_dg = 160, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000);
    PRUEFE(R.e.stopp == NWG_S_KEINER && R.e.hinweis == NWG_H_KEINER, "ohne Stopp: Stopp %d, Hinweis %d", R.e.stopp, R.e.hinweis);
    // M2: 3 % von 18,0 g sind 0,54 g. In 0,1 g ist die erste Stufe 0,6 g, 0,5 g waeren 2,8 %
    FALL(C.wahl.dosis_ist_dg = 185, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000);
    PRUEFE(R.e.hinweis == NWG_H_KEINER, "0,5 g sind unter 3 %%: %d", R.e.hinweis);
    FALL(C.wahl.dosis_ist_dg = 186, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000);
    PRUEFE(R.e.hinweis == NWG_H_WENIG_KAFFEE, "0,6 g sind 3,3 %%: %d", R.e.hinweis);
    // Kleines Sieb: 0,2 g sind bei 6 g schon 3,3 %, aber Messrauschen
    FALL(C.wahl.dosis_ist_dg = 62, C.wahl.dosis_soll_dg = 60, C.wahl.ziel_ms = 28000);
    PRUEFE(R.e.hinweis == NWG_H_KEINER, "0,2 g sind Messrauschen: %d", R.e.hinweis);
    // M5: Beim Spuelen setzt n_waage_kern.c dosis_ist_dg = 0 (Zeile 259). Ohne Dosis bleibt der Mahlgrad
    FALL(C.wahl.dosis_ist_dg = 0, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000, C.fluss = 1.2);
    PRUEFE(R.e.hinweis == NWG_H_ZU_LANGSAM, "Spuelen, 0 g vorgemerkt: keine Dosis, der Mahlgrad bleibt: %d", R.e.hinweis);
    // H1: Bei "ab Tropfen" rechnet der Stopp ab dem ersten Tropfen (takt_bezug(): um). Der Hinweis nimmt
    // denselben Massstab. Zielzeit so gewaehlt, dass die Hebelzeit ueber Ziel + 15 % liegt, die Zeit ab dem
    // Tropfen aber noch darin: mit der alten Vergleichsregel hiesse dieser Bezug "grober".
    // grenze_ms ist die Notgrenze und muss DEUTLICH ueber dem Stopp liegen, sonst endet der Bezug an ihr
    FALL(C.wahl.ab_tropfen = true, C.wahl.grenze_ms = 60000, C.wahl.dosis_ist_dg = 180, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 20000);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.tropf_ms > 0 && R.e.hinweis == NWG_H_KEINER,
           "ab Tropfen im Fenster: Tropfen %u ms, Bezug %u ms, Ziel %u ms, Stopp %d, Hinweis %d",
           R.e.tropf_ms, R.e.shot_ms, C.wahl.ziel_ms, R.e.stopp, R.e.hinweis);
    // dasselbe, ausgeschrieben: der Bezug liegt ueber Ziel + 15 %, ab dem ersten Tropfen nicht
    PRUEFE(R.e.shot_ms * 100 > C.wahl.ziel_ms * (100 + ZEIT_ZU_LANGSAM_PROZENT) &&
               (uint64_t)(R.e.shot_ms - R.e.tropf_ms) * 100 <= (uint64_t)C.wahl.ziel_ms * (100 + ZEIT_ZU_LANGSAM_PROZENT),
           "Massstab: Bezug %u ms, Tropfen %u ms, Ziel %u ms", R.e.shot_ms, R.e.tropf_ms, C.wahl.ziel_ms);
    // Dieselbe Regel, aber deutlich zu langsam: "grober" muss auch bei "ab Tropfen" noch kommen.
    // fluss 1.2 mit ziel_ms 28000 ergab schon "grober", hiess: dieser Bezug laeuft laenger als 32,2 s
    FALL(C.wahl.ab_tropfen = true, C.wahl.grenze_ms = 60000, C.wahl.dosis_ist_dg = 180, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 19000, C.fluss = 1.2);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_ZU_LANGSAM,
           "ab Tropfen, zu langsam: Bezug %u ms, Tropfen %u ms, Ziel %u ms, Stopp %d, Hinweis %d",
           R.e.shot_ms, R.e.tropf_ms, C.wahl.ziel_ms, R.e.stopp, R.e.hinweis);
    // M1/N2: Ohne Automatik entsteht kein Stopp (n_waage.c: Zeitstopp und auto_an brauchen l->automatik),
    // und ohne Stopp gibt es keine Empfehlung - auch keine zur Dosis. Das belegt die Stopp-Sperre,
    // nicht die Spuel-Ausnahme (die steht in n_waage_kern.c:259, dosis_ist_dg = 0)
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 20000, C.wahl.dosis_ist_dg = 160, C.wahl.dosis_soll_dg = 180, C.automatik = false);
    PRUEFE(!R.stopps && R.e.stopp == NWG_S_KEINER && R.e.hinweis == NWG_H_KEINER,
           "ohne Automatik: %d Stopps, Stopp %d, 2 g fehlend, Hinweis %d", R.stopps, R.e.stopp, R.e.hinweis);
    // Abgeschaltet kommt gar nichts: weder Kaffeemehl noch Mahlgrad, auch nicht nach Zeit mit zu wenig in der Tasse
    FALL(C.wahl.ohne_empfehlung = true, C.wahl.dosis_ist_dg = 160, C.wahl.dosis_soll_dg = 180, C.wahl.ziel_ms = 28000);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.gewogen && R.e.hinweis == NWG_H_KEINER, "abgeschaltet, 2 g fehlen: %d", R.e.hinweis);
    FALL(C.wahl.ohne_empfehlung = true, C.wahl.ziel_ms = 28000, C.fluss = 1.2);
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_KEINER, "abgeschaltet, zu langsam: %d", R.e.hinweis);
    FALL(C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 20000, C.fluss = 1.2);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && R.e.hinweis == NWG_H_ZU_LANGSAM, "nach Zeit, zu wenig in der Tasse: Stopp %d, Hinweis %d", R.e.stopp, R.e.hinweis);
    FALL(C.wahl.ohne_empfehlung = true, C.wahl.art = NWG_ART_ZUERST, C.wahl.ziel_ms = 20000, C.fluss = 1.2);
    PRUEFE(R.e.stopp == NWG_S_ZEIT && R.e.hinweis == NWG_H_KEINER, "abgeschaltet, nach Zeit: Stopp %d, Hinweis %d", R.e.stopp, R.e.hinweis);
    // Eigene Schwellen in Prozent. Unter 0,3 g bleibt es Messrauschen, egal wie klein die Schwelle ist
    static const struct { uint8_t prozent; uint16_t ist; nwg_hinweis_t soll; } D[] = {
        {10, 163, NWG_H_KEINER}, {10, 162, NWG_H_MEHR_KAFFEE}, {10, 197, NWG_H_KEINER}, {10, 198, NWG_H_WENIG_KAFFEE},
        {2, 183, NWG_H_KEINER}, {2, 184, NWG_H_WENIG_KAFFEE}, {1, 182, NWG_H_KEINER}, {1, 183, NWG_H_WENIG_KAFFEE}, {0, 185, NWG_H_KEINER}, {0, 186, NWG_H_WENIG_KAFFEE}};
    for (size_t i = 0; i < sizeof D / sizeof *D; i++) {
        FALL(C.wahl.empf_dosis_prozent = D[i].prozent, C.wahl.dosis_ist_dg = D[i].ist, C.wahl.dosis_soll_dg = 180);
        PRUEFE(R.e.hinweis == D[i].soll, "Kaffeemehl %u statt 180, Schwelle %u %%: %d", D[i].ist, D[i].prozent, R.e.hinweis);
    }
    FALL(C.wahl.ziel_ms = 28000, C.fluss = 1.2);
    const uint32_t ueber = (R.e.shot_ms - 28000) * 100 / 28000;      // so viel Prozent über der Zeit, je Lauf etwas anders
    PRUEFE(ueber > 10 && ueber < 90, "Vorlage: %u %% über der Zeit", ueber);
    FALL(C.wahl.ziel_ms = 28000, C.fluss = 1.2, C.wahl.empf_zeit_prozent = (uint8_t)(ueber + 5));
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_KEINER, "Schwelle über der Abweichung: %d", R.e.hinweis);
    FALL(C.wahl.ziel_ms = 28000, C.fluss = 1.2, C.wahl.empf_zeit_prozent = (uint8_t)(ueber - 5));
    PRUEFE(R.e.stopp == NWG_S_GEWICHT && R.e.hinweis == NWG_H_ZU_LANGSAM, "Schwelle unter der Abweichung: %d", R.e.hinweis);
}

static void werte(void)
{
    nwg_wahl_t g = {.art = NWG_ART_ZUERST, .ziel_cg = 3800, .ziel_ms = 30000};
    PRUEFE(nwg_wahl_gueltig(&g), "Wahl");
    g.ab_tropfen = true;
    PRUEFE(!nwg_wahl_gueltig(&g), "ab Tropfen ohne Notgrenze");
    g.grenze_ms = 20000;
    PRUEFE(!nwg_wahl_gueltig(&g), "Notgrenze unter der Zeit");
    nwg_lern_t k;
    nwg_lern_werk(&k);
    PRUEFE(nwg_lern_gueltig(&k), "Werkswerte");
    k.v_s = NAN;
    PRUEFE(!nwg_lern_gueltig(&k), "NAN angenommen");
    // Rezepte haben eigene Plätze nach Kennung. Ist die Tabelle voll, geht der am längsten nicht gebrauchte
    nwg_init(&W, NULL);
    C = NORMAL;
    for (uint32_t id = 1; id <= NWG_REZEPTE + 3; id++) {
        C.rezept = id * 7;
        for (int i = 0; i < 2; i++) lauf(&W, &C);
    }
    bool erst = false, letzt = false;
    for (int i = 0; i < NWG_REZEPTE; i++) {
        erst |= W.lern.rezept[i].id == 7;
        letzt |= W.lern.rezept[i].id == (NWG_REZEPTE + 3) * 7;
    }
    PRUEFE(!erst && letzt && nwg_lern_gueltig(&W.lern), "Plätze der Rezepte");
}

int main(void)
{
    puts("  Bezug nach Gewicht:");
    fall_t c = NORMAL;
    reihe("gleicher Kaffee, 1,6 bis 2,0 g/s", c, 1.6, 2.0, 15);
    reihe("wechselnd, 0,8 bis 2,8 g/s", c, 0.8, 2.8, 25);
    c.verlust = 0.15;
    c.funk = 150;
    reihe("schlechter Funk, 15 % Verlust", c, 1.0, 2.5, 20);
    c = NORMAL;
    c.puls = 0.25;
    reihe("Pumpe schwingt, 0,25 g", c, 1.2, 2.4, 20);
    spritzer();
    dicht();
    lagen();
    nullwert();
    unsinn();
    zeit();
    empfehlungen();
    werte();
    c = NORMAL;
    c.stau = 0.05;                   // am Standplatz gemessen: Pausen bis 1,5 s, dabei geht nichts verloren
    reihe("Funkpausen bis 1,5 s", c, 0.8, 2.6, 25);
    zaeh();
    printf("waage_test: %d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
