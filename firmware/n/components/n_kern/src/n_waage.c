#include "n_waage.h"

#include <math.h>
#include <string.h>

#define FENSTER_MS 2000              // Durchfluss aus den letzten 2 s
#define RECHNE_MS 1600               // so lange mit dem letzten Durchfluss weiterrechnen und danach stoppen. Am Standplatz bis 1,5 s Pause gemessen
#define SPRUNG_CG 500
#define TASSE_CG 500                 // bis dahin darf eine Tasse noch dazukommen, sie zählt ab 30 g
#define TASSE_AB_CG 3000
#define STOSS_CGS 1500               // schneller als 15 g/s ist kein Kaffee
#define STOSS_MAX_MS 4000            // so lange darf es wackeln, bis das Gewicht für diesen Bezug nicht mehr zählt
#define FLIESST_CGS 500              // Tasse gestellt, während schon Kaffee läuft: langsamer als 5 g/s
#define FLIESST_N 8
#define UNGENAU_GS 3.0f              // darüber nicht lernen
#define NACH_MAX_MS 15000
#define STILL_MS 1500                // zwei Fenster dieser Länge im Mittel gleich: ausgetropft
#define STILL_N 3                    // so viele Werte braucht jedes davon mindestens
#define STILL_CG 8
#define TROPF_CG 80                  // je 1,5 s: kein Strahl mehr, nur noch Tropfen. Das hört erst mit „Hebel runter“ auf und zählt nicht
#define TROPF_AB_MS 8000             // vorher auf Ruhe warten
#define RUNTER_WARTE_MS 3000         // so lange auf Werte warten, die vor „Hebel runter“ gemessen, aber noch unterwegs sind (Pause bis 2,7 s gemessen)
#define RUNTER_VOR_MS 200            // so viel später erfährt der ESP davon (Entprellen, STATUS, Takt), das Wasser ist dann schon da
#define RUNTER_FENSTER_MS 1100       // Gerade bis „Hebel runter“: länger überschätzt sie, weil das Nachtropfen abklingt
#define RUNTER_LERN_MS 1500          // ging der Hebel früher runter, war vom Nachtropfen noch zu wenig zu sehen, um daraus zu lernen
#define DANEBEN_G 5.0f               // größere Abweichung: Ausrutscher, bis sie sich wiederholt
#define ERSATZ_MS 5000               // Brew Ratio: so lange fehlt die Waage, bis die Bezugszeit einspringt. Funkpausen dauern bis 1,5 s
#define CG_MAX 1000000               // 10 kg: mehr ist kein Gewicht, sondern Unsinn

static float grenze(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

void nwg_lern_werk(nwg_lern_t *l)
{
    memset(l, 0, sizeof *l);
    l->v_s = 1.2f;                   // erster echter Bezug an der R58: 9,2 g bei 1,9 g/s
    l->rest_g = 6.2f;
    l->p00 = 0.09f;                  // 0,3 s
    l->p11 = 1.0f;                   // 1 g
}

bool nwg_lern_gueltig(const nwg_lern_t *l)
{
    if (!l || !(l->v_s >= 0 && l->v_s <= 3) || !(l->rest_g >= 0 && l->rest_g <= 8)) return false;
    if (!(l->p00 > 0 && l->p00 < 10) || !(l->p11 > 0 && l->p11 < 10) || !(l->p01 * l->p01 <= l->p00 * l->p11)) return false;
    for (int i = 0; i < NWG_REZEPTE; i++)
        if (!(fabsf(l->rezept[i].g) <= 1.5f)) return false;
    return true;
}

bool nwg_wahl_gueltig(const nwg_wahl_t *w)
{
    if (!w || w->art > NWG_ART_ZUERST) return false;
    if (w->ziel_cg < 0 || w->ziel_cg > 50000 || w->ziel_ms > 180000 || w->grenze_ms > 180000 || w->schnell_ms > 180000) return false;
    const bool g = w->art == NWG_ART_GEWICHT || w->art == NWG_ART_ZUERST, z = w->art == NWG_ART_ZEIT || w->art == NWG_ART_ZUERST;
    if (g && w->ziel_cg < 500) return false;
    if (z && w->ziel_ms < 3000) return false;
    if (z && w->grenze_ms && w->grenze_ms < w->ziel_ms) return false;
    return !(z && w->ab_tropfen && !w->grenze_ms);   // ohne Waage gibt es keinen ersten Tropfen, dann muss die Grenze greifen
}

void nwg_init(nwg_t *w, const nwg_lern_t *g)
{
    memset(w, 0, sizeof *w);
    if (nwg_lern_gueltig(g)) w->lern = *g;
    else nwg_lern_werk(&w->lern);
    w->lernen_an = true;
}

static int platz(const nwg_lern_t *l, uint32_t rezept)
{
    for (int i = 0; rezept && i < NWG_REZEPTE; i++)
        if (l->rezept[i].id == rezept) return i;
    return -1;
}

float nwg_nachlauf(const nwg_t *w, float f, uint32_t rezept)
{
    const int i = platz(&w->lern, rezept);
    return grenze(w->lern.v_s * f + w->lern.rest_g + (i >= 0 ? w->lern.rezept[i].g : 0), 0, 12);
}

static bool juenger(const nwg_t *w, int64_t jetzt, int64_t ms) { return w->da && !w->aus && w->wert_t && jetzt - w->wert_t <= ms; }
bool nwg_frisch(const nwg_t *w, int64_t jetzt) { return juenger(w, jetzt, NWG_WEG_MS); }

bool nwg_letzter(const nwg_t *w, int64_t jetzt, int32_t *cg)
{
    *cg = w->letzt_cg;
    return nwg_frisch(w, jetzt);
}

bool nwg_netto(const nwg_t *w, int32_t *cg)
{
    *cg = w->netto;
    return w->phase != NWG_RUHE && w->null_da && !w->null_weg;
}

static void dazu(nwg_t *w, int64_t t, int32_t cg)
{
    if (w->n == NWG_RING) {
        memmove(w->t, w->t + 1, sizeof w->t[0] * (NWG_RING - 1));
        memmove(w->cg, w->cg + 1, sizeof w->cg[0] * (NWG_RING - 1));
        w->n--;
    }
    w->t[w->n] = t;
    w->cg[w->n++] = cg;
}

// Ausgleichsgerade über die letzten 2 s: Gewicht zum Zeitpunkt t und Durchfluss
static bool gerade(const nwg_t *w, int64_t fenster, int64_t t, float *g, float *f, float *rest)
{
    int a = w->n;
    while (a > 0 && w->t[w->n - 1] - w->t[a - 1] <= fenster) a--;
    const int n = w->n - a;
    if (n < 4) return false;
    const int64_t t0 = w->t[w->n - 1];
    float sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = a; i < w->n; i++) {
        const float x = (float)(w->t[i] - t0) / 1000.0f, y = (float)(w->cg[i] - w->null_cg) / 100.0f;
        sx += x;
        sy += y;
        sxx += x * x;
        sxy += x * y;
    }
    const float det = (float)n * sxx - sx * sx;
    if (det < 1e-4f) return false;
    const float m = ((float)n * sxy - sx * sy) / det, c = (sy - m * sx) / (float)n;
    *f = m > 0 ? m : 0;
    *g = c + *f * ((float)(t - t0) / 1000.0f);
    *rest = (float)(w->cg[w->n - 1] - w->null_cg) / 100.0f - c;
    return true;
}

// ------------------------------------------------------------------ Nullwert
static void null_setzen(nwg_t *w, int32_t cg)
{
    w->null_cg = cg;
    w->null_da = true;
    w->unruhig = false;
    w->netto = w->hoechst = 0;
    w->n = w->ruhig_n = w->fliesst_n = w->ueber_n = 0;
    w->fluss = 0;
}

// Endgültig für diesen Bezug: Das Gewicht sagt nicht mehr, was in der Tasse ist
static void null_aufgeben(nwg_t *w, nwg_aus_t g)
{
    if (w->null_weg) return;
    w->null_weg = true;
    w->grund = g;
}

// Die Waage hat ihren Nullwert geändert: aus und wieder an, neu gestartet, tariert
static void null_verlieren(nwg_t *w, int64_t jetzt, nwg_aus_t g)
{
    w->n = 0;
    w->roh_t = 0;
    w->umsetzen = false;
    if (w->phase == NWG_NACH) {      // es gilt, was vorher in der Tasse war
        w->gesprungen = true;
        return;
    }
    w->null_da = w->unruhig = false;
    if (w->phase == NWG_BEZUG && (w->tropft || jetzt - w->hebel_t > NWG_WARTE_MS)) null_aufgeben(w, g);
}

void nwg_tara(nwg_t *w, int64_t jetzt) { null_verlieren(w, jetzt, NWG_AUS_TARA); }

// Läuft schon Kaffee in die Tasse, zählt er weiter: Der nächste Wert wird auf den alten Nullwert umgerechnet. Nach einer Lücke, bei Unruhe
// oder ohne Tasse ist nicht bekannt, was der Sprung war
void nwg_tara_sprung(nwg_t *w, int64_t jetzt)
{
    if (w->phase == NWG_BEZUG && w->null_da && !w->null_weg && !w->unruhig && !w->weg_n && w->roh_t && juenger(w, jetzt, RECHNE_MS)) w->umsetzen = true;
    else nwg_tara(w, jetzt);
}

static void umsetzen(nwg_t *w, int64_t t, int32_t cg)
{
    const int32_t um = cg - w->roh_cg - (int32_t)lroundf(w->fluss * (float)(t - w->roh_t) / 10.0f);   // was seit dem letzten Wert dazukam, bleibt
    w->umsetzen = false;
    w->null_cg += um;
    w->roh_cg += um;
    w->null_kand += um;
    for (int i = 0; i < w->n; i++) w->cg[i] += um;
    if (w->tropft) w->gestoert = true;   // geschätzt: daraus nicht lernen
}

// ------------------------------------------------------------------ Werte
static void im_bezug(nwg_t *w, int64_t t, int32_t cg)
{
    if (w->umsetzen) umsetzen(w, t, cg);
    const int64_t dt = w->roh_t ? t - w->roh_t : 0;
    const float d = (float)cg - (float)w->roh_cg, cgs = dt > 0 ? d * 1000.0f / (float)(dt < 200 ? 200 : dt) : 0;
    const bool schnell = fabsf(cgs) > STOSS_CGS;
    w->roh_t = t;
    w->roh_cg = cg;
    if (w->null_weg) return;
    w->ruhig_n = dt > 0 && !schnell && (w->tropft || fabsf(d) <= 30) ? w->ruhig_n + 1 : 0;
    if (!w->null_da) {
        if (t - w->hebel_t > NWG_WARTE_MS) {
            null_aufgeben(w, NWG_AUS_WAAGE_WEG);
            return;
        }
        null_setzen(w, cg);
        w->unruhig = true;           // gilt erst, wenn der nächste Wert es bestätigt
        return;
    }
    const int32_t netto = cg - w->null_cg;
    if (!w->tropft) {
        if (schnell || netto < -SPRUNG_CG) {   // Tasse wird gestellt oder verschoben
            w->unruhig = true;
            w->n = 0;
        }
        if (w->unruhig) {
            w->fliesst_n = dt > 0 && cgs <= FLIESST_CGS && d >= -10 ? w->fliesst_n + 1 : 0;
            if (w->fliesst_n == 3) w->null_kand = cg;
            if (w->ruhig_n >= 2) null_setzen(w, cg);
            else if (w->fliesst_n >= FLIESST_N) null_setzen(w, w->null_kand);   // es läuft schon, ruhig wird es nicht mehr
            else return;
        }
    } else {
        if (netto < w->hoechst - SPRUNG_CG) {
            w->gestoert = true;
            if (++w->weg_n >= 2) w->grund = NWG_AUS_TASSE_WEG;   // ein einzelner Ausreißer zählt nicht
            return;
        }
        w->weg_n = 0;
        if (dt > NWG_FRISCH_MS) {    // nach einer Lücke höchstens so viel mehr, wie Kaffee fließen kann
            w->gestoert = true;
            if ((float)netto > (float)w->hoechst + SPRUNG_CG + (float)dt * 0.4f) {
                null_aufgeben(w, NWG_AUS_STOSS);
                return;
            }
        }
        if (schnell && !w->unruhig) {
            w->unruhig = w->gestoert = true;
            w->stoss_seit = t;
            return;
        }
        if (w->unruhig) {
            if (w->ruhig_n < 2) {
                if (t - w->stoss_seit > STOSS_MAX_MS) null_aufgeben(w, NWG_AUS_STOSS);
                return;
            }
            const float seit = (float)(t - (w->n ? w->t[w->n - 1] : w->stoss_seit)) / 1000.0f;
            if ((float)netto > (float)w->hoechst + w->fluss * 100.0f * seit + SPRUNG_CG) {   // es liegt etwas zusätzlich darauf
                if (w->hoechst <= TASSE_CG && netto - w->hoechst >= TASSE_AB_CG) {   // die Tasse kam erst, als es schon tropfte
                    null_setzen(w, cg);
                    return;
                }
                null_aufgeben(w, NWG_AUS_STOSS);
                return;
            }
            w->unruhig = false;
        }
    }
    dazu(w, t, cg);
    w->netto = cg - w->null_cg;
    if (w->netto > w->hoechst) w->hoechst = w->netto;
    w->ueber_n = w->ziel_cg > 0 && w->netto >= w->ziel_cg ? w->ueber_n + 1 : 0;
    if (w->netto >= 100 && !w->tropft) {
        w->tropft = true;
        w->tropf_t = t;
    }
}

// „Hebel runter“ entlastet die Brühgruppe, das Wasser trifft den Träger der Tassen (schlagartig mehr Gewicht). Es gilt der
// letzte Wert, der vorher gemessen wurde. Was seit dem Stopp nicht gemessen wurde, bleibt beim Stand von dort
static void runter(nwg_t *w, int64_t jetzt)
{
    w->runter_t = jetzt - RUNTER_VOR_MS;
    if (w->gesprungen) return;
    for (int i = w->n - 1; i >= 0; i--)
        if (w->t[i] <= w->runter_t) {
            w->netto = w->cg[i] - w->null_cg;
            return;
        }
}

static void danach(nwg_t *w, int64_t t, int32_t cg)
{
    if (w->gesprungen || (w->runter_t && t > w->runter_t)) return;
    const int32_t netto = cg - w->null_cg;
    const int64_t dt = w->roh_t ? t - w->roh_t : 0;
    if (dt > 0 && (fabsf((float)cg - (float)w->roh_cg) * 1000.0f / (float)(dt < 200 ? 200 : dt) > STOSS_CGS || netto < w->netto - SPRUNG_CG)) {
        w->gesprungen = true;
        return;
    }
    w->roh_t = t;
    w->roh_cg = cg;
    w->netto = netto;
}

// Dichter als NWG_ABSTAND_MS: Der Wert macht Durchfluss und Gewicht genauer, wenn gerade alles ruhig ist und er dazu passt. Ob etwas gestoßen,
// weggenommen oder dazugestellt wurde, entscheidet erst der nächste volle Wert
static void dazwischen(nwg_t *w, int64_t t, int32_t cg)
{
    if (w->phase == NWG_RUHE) return;   // der Nullwert entsteht nur aus vollen Werten
    if (w->n && t - w->t[w->n - 1] < NWG_DICHT_MS) return;
    if (!w->roh_t || w->umsetzen || w->gesprungen || fabsf((float)cg - (float)w->roh_cg) > STOSS_CGS * 0.2f) return;
    const int32_t netto = cg - w->null_cg;
    if (w->phase == NWG_BEZUG) {
        if (!w->null_da || w->null_weg || w->unruhig || w->weg_n || netto < w->hoechst - SPRUNG_CG) return;
        w->netto = netto;
        if (netto > w->hoechst) w->hoechst = netto;
    } else if (!w->runter_t || t <= w->runter_t) {
        w->netto = netto;
    }
    dazu(w, t, cg);
}

void nwg_probe(nwg_t *w, int64_t jetzt, const nwg_probe_t *p)
{
    const bool neu = !w->da || p->start != w->start;
    if (!neu && (int32_t)(p->nr - w->nr) <= 0) return;   // doppelt oder überholt
    const int64_t her = jetzt - w->empfang;
    const int32_t dms = (int32_t)(p->ms - w->ms_vor);
    if (neu) {
        if (w->da) null_verlieren(w, jetzt, NWG_AUS_NEUSTART);
        w->da = true;
        w->start = p->start;
    }
    if (neu || dms <= 0 || dms > her + 2000 || w->spaet_n >= 8) {   // Uhr der Waage springt oder steht: neu ansetzen
        w->ms64 = 0;
        w->versatz = jetzt;
        w->spaet_n = 0;
    } else {
        w->ms64 += dms;
    }
    w->ms_vor = p->ms;
    w->nr = p->nr;
    w->empfang = jetzt;
    if (!p->ok || p->cg > CG_MAX || p->cg < -CG_MAX) {
        if (!p->ok && p->grund == NWG_G_AUS && !w->aus) {
            w->aus = true;
            null_verlieren(w, jetzt, NWG_AUS_ABGESCHALTET);
        }
        return;
    }
    // Lesezeit der Waage in eigene Zeit: Der schnellste Weg der letzten Zeit zählt, langsam nachgeben wegen der Quarze
    const int64_t v = jetzt - w->ms64;
    w->versatz = v < w->versatz + 1 ? v : w->versatz + 1;
    const int64_t t = w->ms64 + w->versatz;
    w->spaet_n = jetzt - t > 3000 ? (uint8_t)(w->spaet_n + 1) : 0;
    w->aus = false;
    w->wert_t = t;
    w->letzt_cg = p->cg;
    if (w->probe_t && t >= w->probe_t && t - w->probe_t < NWG_ABSTAND_MS) {
        dazwischen(w, t, p->cg);
        return;
    }
    w->probe_t = t;
    if (w->phase == NWG_BEZUG) {
        im_bezug(w, t, p->cg);
        return;
    }
    if (w->phase == NWG_NACH) danach(w, t, p->cg);
    dazu(w, t, p->cg);
}

// Mittel der letzten Sekunde, wenn es ruhig war. Sonst wartet im_bezug auf Ruhe
static void null_vor_bezug(nwg_t *w, int64_t jetzt)
{
    int32_t mi = INT32_MAX, ma = INT32_MIN;
    int64_t s = 0;
    int n = 0;
    for (int i = w->n - 1; i >= 0 && jetzt - w->t[i] <= 1100; i--, n++) {
        s += w->cg[i];
        if (w->cg[i] < mi) mi = w->cg[i];
        if (w->cg[i] > ma) ma = w->cg[i];
    }
    const int32_t letzt = w->n ? w->cg[w->n - 1] : 0;
    w->roh_t = n ? w->t[w->n - 1] : 0;
    w->roh_cg = letzt;
    w->null_da = false;
    w->unruhig = false;
    w->netto = w->hoechst = 0;
    w->n = w->ruhig_n = w->fliesst_n = w->weg_n = w->ueber_n = 0;
    if (!n) return;
    w->null_da = true;
    w->unruhig = n < 2 || ma - mi > 30;
    w->null_cg = w->unruhig ? letzt : (int32_t)(s / n);
}

// ------------------------------------------------------------------ Lernen
static void lernen(nwg_t *w)
{
    nwg_lern_t *l = &w->lern;
    int r = platz(l, w->rezept);
    const float f = w->stopp_fluss, y = (float)w->erg.end_cg / 100.0f - w->stopp_g;
    float e = y - (l->v_s * f + l->rest_g + (r >= 0 ? l->rezept[r].g : 0));
    // Der allererste Bezug darf weit danebenliegen, später nur, wenn der vorige es in dieselbe Richtung auch tat
    const bool neu = !l->bezuege || w->daneben_g * e > 0;
    w->daneben_g = fabsf(e) > DANEBEN_G ? e : 0;
    if (w->daneben_g != 0 && !neu) return;
    if (w->daneben_g == 0) e = grenze(e, -2.5f, 2.5f);
    else l->p00 = 0.09f, l->p01 = 0, l->p11 = 1.0f;   // neue Gewohnheit: so schnell lernen wie am Anfang
    // Kalman: Beide Größen dürfen sich langsam ändern, die Unsicherheit steigt nie über den Startwert
    const float a = fminf(l->p00 + 0.0004f, 0.09f), b = l->p01, c = fminf(l->p11 + 0.01f, 1.0f);
    const float h0 = f * a + b, h1 = f * b + c, s = f * h0 + h1 + 0.16f, k0 = h0 / s, k1 = h1 / s;
    l->v_s = grenze(l->v_s + k0 * e, 0, 3);
    l->rest_g = grenze(l->rest_g + k1 * e, 0, 8);
    l->p00 = fmaxf(a - k0 * h0, 1e-5f);
    l->p11 = fmaxf(c - k1 * h1, 1e-4f);
    const float m = 0.99f * sqrtf(l->p00 * l->p11);
    l->p01 = grenze(b - k0 * h1, -m, m);
    l->bezuege++;
    if (w->rezept && r < 0) {        // freier Platz, sonst der am längsten nicht gebrauchte
        r = 0;
        for (int i = 1; i < NWG_REZEPTE && l->rezept[r].id; i++)
            if (!l->rezept[i].id || l->rezept[i].zuletzt < l->rezept[r].zuletzt) r = i;
        l->rezept[r].id = w->rezept;
        l->rezept[r].g = 0;
    }
    if (r >= 0) {
        l->rezept[r].g = grenze(l->rezept[r].g + 0.25f * (1 - k0 * f - k1) * e, -1.5f, 1.5f);
        l->rezept[r].zuletzt = l->bezuege;
    }
    w->erg.gelernt = true;
}

// ------------------------------------------------------------------ Ablauf
void nwg_abgelehnt(nwg_t *w)
{
    if (w->phase == NWG_RUHE) return;
    w->zeit_aus = true;
    w->grund = NWG_AUS_ABGELEHNT;
    w->erg.stopp = NWG_S_KEINER;
    w->erg.hinweis = NWG_H_KEINER;
    w->lernbar = false;
    if (w->phase == NWG_NACH && w->offen && !w->war_unten) {   // der Bezug läuft noch
        w->phase = NWG_BEZUG;
        w->stopp_t = 0;
    }
}

void nwg_getrennt(nwg_t *w)
{
    w->phase = NWG_RUHE;
    w->war_unten = w->offen = false;
    w->n = 0;
}

static void beginn(nwg_t *w, int64_t jetzt, const nwg_lage_t *l)
{
    null_vor_bezug(w, jetzt);
    w->phase = NWG_BEZUG;
    w->tropft = w->hebel_unten = w->gestoert = w->lernbar = w->gesprungen = w->null_weg = false;
    w->zeit_aus = w->umsetzen = false;
    w->grund = NWG_AUS_KEINER;
    w->gemeldet = 0;
    w->offen = true;
    w->pumpe_vor = l->pumpe;
    w->rezept = l->rezept;
    w->hebel_t = jetzt;
    w->tropf_t = w->nach_seit = w->stopp_t = w->stoss_seit = w->runter_t = 0;
    w->fluss = 0;
    memset(&w->erg, 0, sizeof w->erg);
    if (!w->war_unten) {             // der Bezug lief schon, als der ESP startete: von Hand zu Ende
        w->zeit_aus = true;
        null_aufgeben(w, NWG_AUS_LIEF_SCHON);
    }
    w->war_unten = false;
}

static void nach_beginn(nwg_t *w, int64_t jetzt, uint32_t shot_ms)
{
    w->phase = NWG_NACH;
    w->nach_seit = jetzt;
    w->gesprungen = w->unruhig || !w->null_da || w->null_weg;
    w->erg.dauer_ms = (uint32_t)(jetzt - w->hebel_t);
    w->erg.shot_ms = shot_ms;
    w->rest_ms = 0;
    w->auto_an = false;
}

static uint32_t stoppen(nwg_t *w, int64_t jetzt, const nwg_lage_t *l, nwg_stopp_t weg, bool messbar, float g, float f)
{
    w->erg.stopp = weg;
    w->erg.fluss = f;
    w->erg.stopp_cg = (int32_t)lroundf(g * 100.0f);
    w->lernbar = messbar && !w->gestoert;
    w->stopp_g = g;
    w->stopp_fluss = f;
    w->stopp_t = jetzt;
    nach_beginn(w, jetzt, l->shot_ms);
    return NWG_E_STOPP;             // den Hinweis setzt empfehlung() am Ende des Bezugs, damit es genau einen gibt
}

// Ausgetropft? tropft: noch nicht, aber nur noch langsam
static bool ruhe(const nwg_t *w, int32_t *mittel, bool *tropft)
{
    if (!w->n) return false;
    const int64_t t0 = w->t[w->n - 1];
    int64_t a = 0, b = 0;
    int na = 0, nb = 0;
    if (t0 - 2 * STILL_MS < w->nach_seit) return false;
    for (int i = w->n - 1; i >= 0 && t0 - w->t[i] < 2 * STILL_MS; i--) {
        if (t0 - w->t[i] < STILL_MS) b += w->cg[i], nb++;
        else a += w->cg[i], na++;
    }
    if (na < STILL_N || nb < STILL_N) return false;
    b /= nb;
    const int64_t d = b - a / na;
    *mittel = (int32_t)b - w->null_cg;
    *tropft = d >= -STILL_CG && d <= TROPF_CG;
    return d <= STILL_CG && d >= -STILL_CG;
}

// Empfehlung nach dem Bezug: genau eine, Reihenfolge Dosis vor Mahlgrad. Mehr Kaffeemehl macht den Bezug
// langsamer, zwei Hinweise würden einander widersprechen.
// Es zählt nur der Bezug mit gültigem Gewicht: Ohne Waage, mit verlorenem Nullwert, bei abgelehntem Stopp, beim
// Rückspülen und bei „diesen Bezug von Hand beenden“ gibt es nichts. Spülen bekommt in n_waage_kern.c zusätzlich
// keine Dosis mit auf den Weg.
// Die Dosis steht vor dem Bezug fest und wird nicht währendessen gemessen, sie braucht deshalb keine Mittelung
// über Stichproben. Das Bezugsgewicht in end_cg ist schon gemittelt (Ausgleichsgerade bis „Hebel runter“).
static void empfehlung(nwg_t *w, const nwg_lage_t *l)
{
    nwg_erg_t *e = &w->erg;   // wie abschluss(): der Hinweis wird hier gesetzt
    // Bei "ab erstem Tropfen" zaehlt takt_bezug() die Zielzeit ab dem ersten Tropfen. Der Hinweis muss vom
    // selben Bezug ausgehen, sonst ist jeder Bezug mit Tropfenzeit zu langsam. e->tropf_ms ist Hebel bis Tropfen
    const uint32_t bezug_ms = w->ab_tropfen && e->tropf_ms < e->shot_ms ? e->shot_ms - e->tropf_ms : e->shot_ms;
    if (!e->gewogen || e->stopp == NWG_S_KEINER || w->grund == NWG_AUS_ABGELEHNT) return;
    if (w->dosis_ist_dg && w->dosis_soll_dg) {   // mehr oder weniger Kaffeemehl
        const int ist = w->dosis_ist_dg, soll = w->dosis_soll_dg, diff = ist > soll ? ist - soll : soll - ist;
        // Ohne Division, hier mit den 3 % ab Werk: 3 % von 18,0 g (180 Zehntelgramm) sind 5,4, rundet auf 5 = 2,8 %. Gerechnet wird
        // als Vergleich, damit „ab 3 %“ auch ab 3 % ist
        const bool dgross = diff >= DOSIS_ABWEICH_DG, pgross = diff * 100 >= soll * w->empf_dosis_prozent;
        if (dgross && pgross) {
            e->hinweis = ist > soll ? NWG_H_WENIG_KAFFEE : NWG_H_MEHR_KAFFEE;
            return;
        }
    }
    if (!l->automatik) return;   // „diesen Bezug von Hand beenden“: Die Zeit kam vom Menschen, sie sagt nichts
    if (e->stopp == NWG_S_GEWICHT) {
        if (w->ziel_ms && bezug_ms * 100 > w->ziel_ms * (100 + w->empf_zeit_prozent)) e->hinweis = NWG_H_ZU_LANGSAM;
        else if (w->schnell_ms && bezug_ms < w->schnell_ms) e->hinweis = NWG_H_ZU_SCHNELL;   // Bestandsregel, unverändert
    }
    // "Nach Zeit beendet und mehr als 10 % fehlen" steht in abschluss(): Von hier aus koennte der Zweig nur
    // dasselbe schreiben, was dort schon steht. Dort bleibt er stehen, weil er zusaetzlich ohne Automatik gilt
}

static uint32_t abschluss(nwg_t *w, const nwg_lage_t *l, bool still, bool tropft, int32_t mittel)
{
    nwg_erg_t *e = &w->erg;
    still = still && !w->gesprungen;
    tropft = tropft && !w->gesprungen;
    // Gewogen heißt: Nullwert da, die Tasse steht, und bis zum Ende kamen Werte
    e->gewogen = w->null_da && !w->null_weg && w->weg_n < 2 && w->wert_t >= w->nach_seit - NWG_FRISCH_MS;
    e->end_cg = !e->gewogen ? 0 : still ? mittel : w->netto;
    e->ziel_cg = w->ziel_cg;
    e->grund = w->grund;
    e->tropf_ms = w->tropf_t > w->hebel_t ? (uint32_t)(w->tropf_t - w->hebel_t) : 0;
    e->ungenau = w->stopp_t && w->stopp_fluss > UNGENAU_GS;
    e->bis_hebel = e->gewogen && w->runter_t && !w->gesprungen;
    if (e->bis_hebel) {              // die Gerade davor ist ruhiger als ein einzelner Wert
        const int n = w->n;
        float g, f, rest;
        while (w->n && w->t[w->n - 1] > w->runter_t) w->n--;
        if (w->runter_t - w->nach_seit >= FENSTER_MS && w->n && w->runter_t - w->t[w->n - 1] <= NWG_FRISCH_MS &&
            gerade(w, RUNTER_FENSTER_MS, w->runter_t + RUNTER_VOR_MS, &g, &f, &rest) && fabsf(g * 100.0f - (float)w->netto) <= 200.0f)
            e->end_cg = (int32_t)lroundf(g * 100.0f);
        w->n = n;
    }
    // Bis „Hebel runter“ gemessen und lange genug: So viel läuft bei diesen Gewohnheiten nach
    const bool genug = e->bis_hebel && w->stopp_t && w->runter_t - w->stopp_t >= RUNTER_LERN_MS && w->runter_t - w->roh_t <= NWG_FRISCH_MS;
    if (e->stopp != NWG_S_KEINER) {
        e->abweichung_g = e->gewogen && w->ziel_cg > 0 ? (float)(e->end_cg - w->ziel_cg) / 100.0f : 0;
        // Die Zeit war zuerst da, und es fehlen mehr als 10 %: zu fein gemahlen oder zu viel Kaffee
        if (e->stopp != NWG_S_GEWICHT && w->ziel_cg > 0 && e->gewogen && e->end_cg < w->ziel_cg / 10 * 9) e->hinweis = NWG_H_ZU_LANGSAM;
        if ((still || tropft || genug) && e->gewogen && w->lernbar && !e->ungenau && w->lernen_an) lernen(w);
    }
    empfehlung(w, l);
    if (w->ohne_empfehlung) e->hinweis = NWG_H_KEINER;   // eine Stelle für alle Hinweise, auch den nach Zeit oben
    w->offen = false;
    return NWG_E_FERTIG;
}

static uint32_t takt_bezug(nwg_t *w, int64_t jetzt, const nwg_lage_t *l)
{
    const nwg_wahl_t *q = &l->wahl;
    if (!l->bezug) {
        w->war_unten = true;
        nach_beginn(w, jetzt, l->shot_ms);
        return 0;
    }
    w->ziel_cg = q->ziel_cg;         // darf im Bezug verstellt werden
    w->dosis_ist_dg = q->dosis_ist_dg;    // alles nur für die Empfehlung nach dem Bezug
    w->dosis_soll_dg = q->dosis_soll_dg;
    w->ziel_ms = q->ziel_ms;
    w->schnell_ms = q->schnell_ms;
    w->ab_tropfen = q->ab_tropfen;
    w->ohne_empfehlung = q->ohne_empfehlung;
    w->empf_dosis_prozent = q->empf_dosis_prozent ? q->empf_dosis_prozent : DOSIS_ABWEICH_PROZENT;
    w->empf_zeit_prozent = q->empf_zeit_prozent ? q->empf_zeit_prozent : ZEIT_ZU_LANGSAM_PROZENT;
    if (l->pumpe && !w->pumpe_vor) w->n = 0;   // nach der Pause des Vorbrühens neu messen
    const bool durch = l->pumpe && w->pumpe_vor;
    w->pumpe_vor = l->pumpe;
    if (!w->null_da && !w->null_weg && jetzt - w->hebel_t > NWG_WARTE_MS) null_aufgeben(w, NWG_AUS_WAAGE_WEG);
    float g = 0, f = 0, rest = 0;
    const bool gilt = w->null_da && !w->null_weg && w->tropft && !w->unruhig && w->weg_n == 0;
    const bool da = gilt && juenger(w, jetzt, RECHNE_MS) && gerade(w, FENSTER_MS, jetzt, &g, &f, &rest);
    w->fluss = da ? f : juenger(w, jetzt, RECHNE_MS) ? w->fluss : 0;
    w->rest_ms = 0;

    if (l->automatik && !w->zeit_aus && q->art != NWG_ART_AUS) {   // zuerst die Zeit, sie wirkt auch ohne Waage
        const bool weg = w->grund == NWG_AUS_WAAGE_WEG && !w->null_weg ? !juenger(w, jetzt, ERSATZ_MS) : w->grund != NWG_AUS_KEINER;
        const bool ersatz = q->zeit_ersatz && weg;
        const bool zeit = q->art == NWG_ART_ZEIT || q->art == NWG_ART_ZUERST || ersatz;
        const int64_t um = !q->ab_tropfen || (ersatz && !w->tropf_t) ? (int64_t)l->shot_ms : w->tropf_t ? jetzt - w->tropf_t : 0;
        const nwg_stopp_t s = zeit && q->ziel_ms && um >= q->ziel_ms                        ? NWG_S_ZEIT
                              : q->grenze_ms && jetzt - w->hebel_t >= (int64_t)q->grenze_ms ? NWG_S_GRENZE
                                                                                           : NWG_S_KEINER;
        if (s != NWG_S_KEINER) return stoppen(w, jetzt, l, s, da && durch && fabsf(rest) <= 1.0f, da ? g : (float)w->netto / 100.0f, f);
    }

    // Eine Lücke sperrt nur, solange sie dauert. Jeder andere Grund gilt bis zum Ende des Bezugs
    if (w->grund == NWG_AUS_KEINER && !nwg_frisch(w, jetzt) && jetzt - w->hebel_t > NWG_WARTE_MS) w->grund = NWG_AUS_WAAGE_WEG;
    else if (w->grund == NWG_AUS_WAAGE_WEG && !w->null_weg && nwg_frisch(w, jetzt)) w->grund = NWG_AUS_KEINER;
    const bool gewicht = l->automatik && q->ziel_cg > 0 && (q->art == NWG_ART_GEWICHT || q->art == NWG_ART_ZUERST);
    w->auto_an = gewicht && w->grund == NWG_AUS_KEINER;
    if (gewicht && w->grund != NWG_AUS_KEINER && !(w->gemeldet & 1u << w->grund)) {
        w->gemeldet |= (uint16_t)(1u << w->grund);
        return NWG_E_AUTO_AUS;
    }
    if (!gilt) return 0;
    const float ziel = (float)q->ziel_cg / 100.0f, mind = ziel < 20 ? ziel / 2 : 10;
    const float fehlt = ziel - nwg_nachlauf(w, f, w->rezept) - g;
    if (da && ziel > 0 && fehlt > 0 && f > 0.1f) w->rest_ms = (uint32_t)(fehlt / f * 1000.0f);
    if (!w->auto_an || !l->pumpe || !juenger(w, jetzt, RECHNE_MS)) return 0;
    if (da && g >= mind && fabsf(rest) <= 1.0f && fehlt <= 0) return stoppen(w, jetzt, l, NWG_S_GEWICHT, true, g, f);
    // Zu wenige oder zu unruhige Werte für eine Vorhersage, aber das Ziel ist erreicht
    if (w->ueber_n >= 2) return stoppen(w, jetzt, l, NWG_S_GEWICHT, false, (float)w->netto / 100.0f, f);
    return 0;
}

uint32_t nwg_takt(nwg_t *w, int64_t jetzt, const nwg_lage_t *l)
{
    if (w->phase == NWG_BEZUG) return takt_bezug(w, jetzt, l);
    if (w->phase == NWG_NACH) {      // nach dem Stopp oder nach „Hebel runter“ weiterwiegen
        if (!l->bezug) w->war_unten = true;
        if (!l->hebel && !w->hebel_unten) {
            w->hebel_unten = true;
            if (w->offen) runter(w, jetzt);
            if (w->stopp_t) w->erg.hebel_ms = (uint32_t)(jetzt - w->stopp_t);
        }
        const bool wieder = l->bezug && w->war_unten;   // schon der nächste Bezug: erst den alten abschließen
        if (w->offen) {
            int32_t mittel = 0;
            bool tropft = false;
            const bool still = !w->runter_t && nwg_frisch(w, jetzt) && ruhe(w, &mittel, &tropft);
            const bool ende = w->runter_t && (w->wert_t > w->runter_t + RUNTER_VOR_MS || jetzt - w->runter_t >= RUNTER_VOR_MS + RUNTER_WARTE_MS);
            const int64_t seit = jetzt - w->nach_seit;
            tropft = tropft && seit >= TROPF_AB_MS;
            if (still || tropft || ende || w->gesprungen || wieder || seit >= NACH_MAX_MS) return abschluss(w, l, still, tropft, mittel);
        }
        if (!wieder) {
            if (!w->offen && w->war_unten && w->hebel_unten) w->phase = NWG_RUHE;
            return 0;
        }
    }
    if (!l->bezug) {
        w->war_unten = true;
        return 0;
    }
    beginn(w, jetzt, l);
    return 0;
}
