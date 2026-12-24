// Geräte der Ersatzplatine: Unterbodenlicht, Summer, Mini-Display (Logik ohne Hardware, siehe n_geraete.h).
// Die Hardware (RMT für WS2812, LEDC für den Summer, UART2 für das OLED) liegt in main/geraete.c und holt sich hier
// alle Ausgaben. Kein Heap: Ringpuffer und Warteschlangen haben feste Größe.
#include <stdio.h>
#include <string.h>

#include "n_geraete.h"
#include "n_intern.h"

// ------------------------------------------------------------------ Festwerte mit Quelle
#define NETZTEIL_VOLL_MA 4000      // IRM-20-5 bis 45 °C
#define NETZTEIL_KNICK_1_C 45.0f
#define NETZTEIL_KNICK_2_C 70.0f
#define NETZTEIL_STEIL_1 80        // mA/K von 45 bis 70 °C (4,0 A → 2,0 A)
#define NETZTEIL_STEIL_2 120       // mA/K über 70 °C (2,0 A bei 70 °C, 0,8 A bei 80 °C)
#define LICHT_MAX_MA 1400          // Firmware-Grenze Unterboden (§27.6)
#define GRUNDLAST_MA 1700          // Grundlast mit den Relais G5RL (§27.14, ersetzt 1,52 A aus §27.7; Spule K6 noch nicht eingerechnet)
#define SERVO_MA 500               // Servo an J11 (PWM-Modus 2): Spitze 0,5 A (§27.17), von der Unterbodengrenze abzuziehen
#define LICHT_MA_JE_KANAL 20       // 60 mA je LED bei Vollweiß (§27.6), also 20 mA je Farbkanal bei 255
#define LICHT_MAX_LEDS 25          // Vorgabe (§27.6)

#define REGELN_MS 250              // Regeln und Lage nur so oft neu lesen
#define MINI_MS 250                // Ausgabeschicht des Mini-Displays so oft aufrufen
#define WARTE_MAX 4                // Signale in Warteschlange

// ------------------------------------------------------------------ reine Rechnungen
int ng_netzteil_ma(float t_c)
{
    int ma;
    if (t_c <= NETZTEIL_KNICK_1_C) ma = NETZTEIL_VOLL_MA;
    else if (t_c <= NETZTEIL_KNICK_2_C) ma = NETZTEIL_VOLL_MA - (int)(NETZTEIL_STEIL_1 * (t_c - NETZTEIL_KNICK_1_C) + 0.5f);
    else ma = NETZTEIL_VOLL_MA - (int)(NETZTEIL_STEIL_1 * (NETZTEIL_KNICK_2_C - NETZTEIL_KNICK_1_C) + 0.5f) -
              (int)(NETZTEIL_STEIL_2 * (t_c - NETZTEIL_KNICK_2_C) + 0.5f);
    return ma < 0 ? 0 : ma;
}

int ng_licht_grenze_ma(float t_c, int grundlast_ma, int servo_ma)
{
    int g = ng_netzteil_ma(t_c) - grundlast_ma - servo_ma;
    if (g > LICHT_MAX_MA) g = LICHT_MAX_MA;
    return g < 0 ? 0 : g;
}

int ng_licht_strom_ma(uint8_t r, uint8_t g, uint8_t b, int anzahl)
{
    const int64_t s = (int64_t)anzahl * ((int)r + g + b) * LICHT_MA_JE_KANAL;   // in 1/255 mA
    return (int)((s + 254) / 255);
}

bool ng_licht_begrenzen(uint8_t *r, uint8_t *g, uint8_t *b, int anzahl, int grenze_ma)
{
    if (grenze_ma < 0) grenze_ma = 0;
    const int64_t s = (int64_t)anzahl * ((int)*r + *g + *b) * LICHT_MA_JE_KANAL;
    if (s > (int64_t)grenze_ma * 255) {
        // c' = c × Grenze / Strom (abgerundet): Summe danach höchstens Grenze
        const int64_t gr = (int64_t)grenze_ma * 255;
        *r = (uint8_t)(*r * gr / s);
        *g = (uint8_t)(*g * gr / s);
        *b = (uint8_t)(*b * gr / s);
    }
    return (*r | *g | *b) != 0;
}

static uint8_t skal(uint8_t c, int prozent)
{
    if (prozent <= 0) return 0;
    if (prozent >= 100) return c;
    return (uint8_t)((c * prozent + 50) / 100);
}

void ng_licht_farbe(const ng_licht_einst_t *e, const ng_licht_lage_t *l, int64_t ms, uint8_t *r, uint8_t *g, uint8_t *b)
{
    *r = *g = *b = 0;
    if (e->modus == 0 || l->dunkel || l->heiss) return;
    int h = e->helligkeit_prozent;
    if (h <= 0) return;
    if (h > 100) h = 100;
    uint8_t fr = e->r, fg = e->g, fb = e->b;
    if (e->modus == 2) {
        if (l->fehler) {
            // Rot blinkend, 2 Hz; nicht unter 20 %, sonst fiele er nachts kaum auf
            if (ms % 500 >= 250) return;
            fr = 255;
            fg = fb = 0;
            if (h < 20) h = 20;
        } else if (l->zustand == RR_Z_AUFHEIZEN || l->zustand == RR_Z_FUELLEN) {
            // Pulsieren: Dreieck 3 s, 20 … 100 % der Helligkeit
            const int p = (int)(ms % 3000);
            const int tri = p < 1500 ? p : 3000 - p;   // 0 … 1500
            h = h * (20 + 80 * tri / 1500) / 100;
        } else if (l->zustand == RR_Z_BEZUG || l->zustand == RR_Z_SPUELEN || l->zustand == RR_Z_ENTKALKEN) {
            h += e->bezug_plus;
            if (h > 100) h = 100;
        }
        // bereit und alle übrigen Zustände: ruhig mit der eingestellten Helligkeit
    }
    *r = skal(fr, h);
    *g = skal(fg, h);
    *b = skal(fb, h);
}

// ------------------------------------------------------------------ Tonfolgen (nur Rhythmus: Ton, Pause, Ton, …, 0)
static const uint16_t FOLGE_BEREIT[] = {100, 100, 100, 0};
static const uint16_t FOLGE_ZIEL[] = {400, 0};
static const uint16_t FOLGE_ENDE[] = {60, 60, 60, 60, 60, 0};
static const uint16_t FOLGE_FEHLER[] = {300, 200, 300, 200, 300, 200, 300, 0};
static const uint16_t FOLGE_ERINNERUNG[] = {100, 100, 100, 100, 300, 0};
static const uint16_t FOLGE_TASTE[] = {20, 0};

const uint16_t *ng_tonfolge(int art)
{
    switch (art) {
    case NG_SIG_BEREIT: return FOLGE_BEREIT;
    case NG_SIG_ZIEL_ERREICHT: return FOLGE_ZIEL;
    case NG_SIG_BEZUG_ENDE: return FOLGE_ENDE;
    case NG_SIG_FEHLER: return FOLGE_FEHLER;
    case NG_SIG_ERINNERUNG: return FOLGE_ERINNERUNG;
    case NG_SIG_TASTE: return FOLGE_TASTE;
    default: return NULL;
    }
}

int ng_signal_prioritaet(int art)
{
    switch (art) {
    case NG_SIG_FEHLER: return 5;
    case NG_SIG_ZIEL_ERREICHT: return 4;
    case NG_SIG_BEZUG_ENDE: return 3;
    case NG_SIG_BEREIT:
    case NG_SIG_ERINNERUNG: return 2;
    case NG_SIG_TASTE: return 1;
    default: return 0;
    }
}

// Regel je Signalart (Wert „an“ oder „aus“)
static const char *const SIG_REGEL[NG_SIG_ANZAHL] = {NULL,
                                                     "summer.bereit",
                                                     "summer.ziel_erreicht",
                                                     "summer.bezug_ende",
                                                     "summer.fehler",
                                                     "summer.erinnerung",
                                                     "summer.taste"};

// ------------------------------------------------------------------ Mini-Display: Ausgabeschicht
// Heute ohne Protokoll (Protokoll des OLEDs unbekannt): Die Tabelle ist leer.
static const ng_mini_protokoll_t *const PROTOKOLLE[1] = {NULL};

static const ng_mini_protokoll_t *protokoll_suchen(const char *name)
{
    for (size_t i = 0; i < sizeof PROTOKOLLE / sizeof PROTOKOLLE[0]; i++)
        if (PROTOKOLLE[i] && PROTOKOLLE[i]->name && strcmp(PROTOKOLLE[i]->name, name) == 0) return PROTOKOLLE[i];
    return NULL;
}

size_t ng_mini_ausgabe(const ng_mini_protokoll_t *p, const ng_mini_lage_t *lage, uint8_t *aus, size_t max)
{
    if (!p || !p->kodieren || !aus || max == 0) return 0;
    const size_t n = p->kodieren(lage, aus, max);
    return n > max ? max : n;
}

// ------------------------------------------------------------------ Zustand
typedef struct {
    uint32_t nr;       // fortlaufend ab 1, 0 = leer
    uint32_t t_ms;
    uint8_t n;
    uint8_t d[NG_MITSCHNITT_DATEN];
} mit_t;

typedef struct {
    // Regeln (alle REGELN_MS gelesen)
    bool regeln_da;
    int64_t regeln_ms;
    ng_licht_einst_t licht_tag, licht_nacht;   // Helligkeit schon eingesetzt
    int licht_anzahl;
    bool summer_an;
    int vol_tag, vol_nacht;
    bool sig_an[NG_SIG_ANZAHL];
    uint32_t mini_baud;
    bool mitschnitt;
    const ng_mini_protokoll_t *protokoll;
    int mini_h_tag, mini_h_nacht;
    bool nacht;
    // Licht
    uint8_t lr, lg, lb;
    int lanz;
    bool licht_gesendet;
    int licht_grenze_ma, licht_strom_ma;
    float t_platine;
    bool licht_gesperrt;
    // Summer
    uint8_t wartend[WARTE_MAX];
    int n_wartend;
    int aktuell;                 // Signalart, 0 = still
    const uint16_t *folge;
    int idx;
    int64_t seg_ende_ms;
    // Mini
    int64_t mini_ms;
    // Mitschnitt
    mit_t mit[NG_MITSCHNITT_EINTRAEGE];
    uint32_t mit_naechste;       // Nummer des nächsten Eintrags, ab 1
    uint32_t bytes_gesamt;
    uint32_t fehler[4];
} ng_t;

static ng_t s_ng;

void n_geraete_zuruecksetzen(void)
{
    memset(&s_ng, 0, sizeof s_ng);
    s_ng.mit_naechste = 1;
    s_ng.mitschnitt = true;
    s_ng.mini_baud = 115200;
}

static void sicher_init(void)
{
    if (s_ng.mit_naechste == 0) n_geraete_zuruecksetzen();
}

// ------------------------------------------------------------------ Regeln lesen
static int minute(const char *s)
{
    int h, m;
    if (!s || sscanf(s, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) return -1;
    return h * 60 + m;
}

// Wie das DWIN (n_dwin.c): ohne gestellte Uhr gilt Tag
bool nk_nacht(const n_kern_t *k, bool zeit_gueltig)
{
    if (!zeit_gueltig) return false;
    const int von = minute(nk_regel_text(k, "anzeige.nacht_von", "22:00"));
    const int bis = minute(nk_regel_text(k, "anzeige.nacht_bis", "06:00"));
    if (von < 0 || bis < 0 || von == bis) return false;
    struct tm t;
    nz_lokal(k->ms, &t);
    const int jetzt = t.tm_hour * 60 + t.tm_min;
    return von < bis ? jetzt >= von && jetzt < bis : jetzt >= von || jetzt < bis;
}

static int ganz(n_kern_t *k, const char *id, int standard, int lo, int hi)
{
    double v = nk_regel_zahl(k, id, standard);
    if (!(v >= lo)) v = lo;     // auch NAN
    if (v > hi) v = hi;
    return (int)(v + 0.5);
}

static bool regel_an(n_kern_t *k, const char *id, bool standard)
{
    return strcmp(nk_regel_text(k, id, standard ? "an" : "aus"), "an") == 0;
}

static void regeln_lesen(n_kern_t *k, int64_t ms, bool zeit_gueltig)
{
    ng_t *g = &s_ng;
    g->regeln_ms = ms;
    g->regeln_da = true;
    g->nacht = nk_nacht(k, zeit_gueltig);
    const char *m = nk_regel_text(k, "licht.modus", "zustand");
    ng_licht_einst_t e = {0};
    e.modus = strcmp(m, "aus") == 0 ? 0 : strcmp(m, "fest") == 0 ? 1 : 2;
    e.r = (uint8_t)ganz(k, "licht.rot", 255, 0, 255);
    e.g = (uint8_t)ganz(k, "licht.gruen", 170, 0, 255);
    e.b = (uint8_t)ganz(k, "licht.blau", 80, 0, 255);
    e.bezug_plus = ganz(k, "licht.bezug_plus", 30, 0, 100);
    g->licht_tag = g->licht_nacht = e;
    g->licht_tag.helligkeit_prozent = ganz(k, "licht.helligkeit_tag", 60, 1, 100);
    g->licht_nacht.helligkeit_prozent = ganz(k, "licht.helligkeit_nacht", 10, 0, 100);
    g->licht_anzahl = ganz(k, "licht.anzahl", LICHT_MAX_LEDS, 1, LICHT_MAX_LEDS);
    g->summer_an = regel_an(k, "summer.modus", true);
    g->vol_tag = ganz(k, "summer.lautstaerke", 30, 0, 100);
    g->vol_nacht = ganz(k, "summer.lautstaerke_nacht", 0, 0, 100);
    for (int a = 1; a < NG_SIG_ANZAHL; a++) g->sig_an[a] = regel_an(k, SIG_REGEL[a], a != NG_SIG_TASTE);
    g->mini_baud = (uint32_t)ganz(k, "mini.baud", 115200, 1200, 921600);
    g->mitschnitt = regel_an(k, "mini.mitschnitt", true);
    g->protokoll = protokoll_suchen(nk_regel_text(k, "mini.protokoll", "keins"));
    g->mini_h_tag = ganz(k, "mini.helligkeit_tag", 100, 0, 100);
    g->mini_h_nacht = ganz(k, "mini.helligkeit_nacht", 30, 0, 100);
}

// ------------------------------------------------------------------ Summer
static void ton_starten(int art, int64_t ms)
{
    ng_t *g = &s_ng;
    g->aktuell = art;
    g->folge = ng_tonfolge(art);
    g->idx = 0;
    g->seg_ende_ms = ms + (g->folge ? g->folge[0] : 0);
}

void n_geraete_signal(n_kern_t *k, int art)
{
    sicher_init();
    ng_t *g = &s_ng;
    if (art <= 0 || art >= NG_SIG_ANZAHL || !k) return;
    if (!regel_an(k, "summer.modus", true) || !regel_an(k, SIG_REGEL[art], art != NG_SIG_TASTE)) return;
    const int p = ng_signal_prioritaet(art);
    if (g->aktuell == 0 && g->n_wartend == 0) {
        g->wartend[g->n_wartend++] = (uint8_t)art;   // n_geraete_schritt startet es (kennt die Uhr)
        return;
    }
    if (g->aktuell != 0 && p > ng_signal_prioritaet(g->aktuell)) {
        // wichtigeres Signal verdrängt das laufende und alles Wartende
        g->aktuell = 0;
        g->n_wartend = 0;
        g->wartend[g->n_wartend++] = (uint8_t)art;
        return;
    }
    if (art == NG_SIG_TASTE) return;       // ein Klick nie hinter anderen Tönen
    if (g->n_wartend < WARTE_MAX) g->wartend[g->n_wartend++] = (uint8_t)art;
}

// Setzt ton_an und Dauer fort; ms monoton
static void summer_schritt(int64_t ms, ng_aus_t *aus)
{
    ng_t *g = &s_ng;
    for (int rund = 0; rund < 16; rund++) {   // Sprung der Uhr nach Pause: nie endlos
        if (g->aktuell == 0) {
            if (g->n_wartend == 0) break;
            const int art = g->wartend[0];
            memmove(g->wartend, g->wartend + 1, (size_t)(g->n_wartend - 1));
            g->n_wartend--;
            ton_starten(art, ms);
            continue;
        }
        if (!g->folge || ms < g->seg_ende_ms) break;
        g->idx++;
        if (g->folge[g->idx] == 0) {
            g->aktuell = 0;
            g->folge = NULL;
            continue;
        }
        g->seg_ende_ms += g->folge[g->idx];
    }
    const int vol = g->nacht ? g->vol_nacht : g->vol_tag;
    aus->ton_an = g->summer_an && g->aktuell != 0 && g->folge && (g->idx % 2) == 0 && vol > 0;
    aus->ton_duty_promille = aus->ton_an ? (uint16_t)(vol * 5) : 0;   // 100 % = 1/2 duty = 500 ‰
}

// ------------------------------------------------------------------ Maschinenzustand
static bool status_frisch(const n_regel_t *rg)
{
    if (!rg || !rg->status_da) return false;
    const int64_t alter = n_regel_status_alter(rg);
    return alter >= 0 && alter <= NRG_ENDE_STATUS_MS;
}

int n_geraete_maschine(const n_kern_t *k)
{
    const n_regel_t *rg = k->rg;
    if (!status_frisch(rg)) return NG_M_KEINE;
    const n_wert_t *fn = &k->wert[RP_W_FEHLER_NUMMER];
    if ((fn->art == NW_ZAHL && fn->z > 0) || rg->status.zustand == RR_Z_FEHLER) return NG_M_FEHLER;
    switch (rg->status.zustand) {
    case RR_Z_STANDBY: return NG_M_STANDBY;
    case RR_Z_AUFHEIZEN:
    case RR_Z_FUELLEN: return NG_M_AUFHEIZEN;
    case RR_Z_BEREIT: return nk_durchgewaermt(k) ? NG_M_BEREIT : NG_M_AUFHEIZEN;
    case RR_Z_ECO: return NG_M_BEREIT;
    case RR_Z_BEZUG:
    case RR_Z_SPUELEN:
    case RR_Z_ENTKALKEN: return NG_M_BEZUG;
    default: return NG_M_EINRICHTUNG;
    }
}

// ------------------------------------------------------------------ Takt
void n_geraete_schritt(n_kern_t *k, int64_t ms, bool zeit_gueltig, ng_aus_t *aus)
{
    sicher_init();
    ng_t *g = &s_ng;
    memset(aus, 0, sizeof *aus);
    if (!g->regeln_da || ms - g->regeln_ms >= REGELN_MS || ms < g->regeln_ms) regeln_lesen(k, ms, zeit_gueltig);

    // --- Lage aus dem Regelrechner
    const n_regel_t *rg = k->rg;
    const bool status_ok = status_frisch(rg);
    const bool dunkel = n_kern_ruhe_dunkel(k);
    ng_licht_lage_t ll = {0};
    ll.dunkel = dunkel;
    ll.zustand = status_ok ? rg->status.zustand : -1;
    if (ll.zustand == RR_Z_BEREIT && !nk_durchgewaermt(k)) ll.zustand = RR_Z_AUFHEIZEN;   // Durchwärmen pulsiert wie Aufheizen
    if (ll.zustand == RR_Z_AUFHEIZEN && nk_kuehlt(k)) ll.zustand = RR_Z_BEREIT;           // Abkühlen ist kein Heizen: ruhig
    ll.fehler = n_geraete_maschine(k) == NG_M_FEHLER;
    float t = 0;
    bool t_ok = false;
    if (status_ok && rg->status.t_platine != RR_T_UNGUELTIG) {
        t = (float)rg->status.t_platine / 100.0f;
        t_ok = true;
    }
    g->t_platine = t;
    // Ohne frischen STATUS oder ohne gültige Platinentemperatur kennt N die Stromgrenze nicht: Licht aus.
    // F16 (Platine zu heiß) schaltet das Unterbodenlicht aus.
    ll.heiss = !t_ok || (rg->status.fehler_aktiv & (1u << RR_F_PLATINE_HEISS)) != 0;
    g->licht_gesperrt = ll.heiss;

    // --- Unterboden
    const ng_licht_einst_t *le = g->nacht ? &g->licht_nacht : &g->licht_tag;
    uint8_t r, gr, b;
    ng_licht_farbe(le, &ll, ms, &r, &gr, &b);
    int servo = SERVO_MA;
    if (status_ok) {
        // Servo an J11 nur im Modus 2; ist die Einstellung noch nicht gelesen, gilt der ungünstige Fall
        const nrg_einst_t *ei = n_regel_einst(rg, RR_E_PUMPE_PWM_MODUS);
        if (ei && ei->gueltig && ei->wert != 2) servo = 0;
    }
    g->licht_grenze_ma = t_ok ? ng_licht_grenze_ma(t, GRUNDLAST_MA, servo) : 0;
    ng_licht_begrenzen(&r, &gr, &b, g->licht_anzahl, g->licht_grenze_ma);
    g->licht_strom_ma = ng_licht_strom_ma(r, gr, b, g->licht_anzahl);
    aus->licht_r = r;
    aus->licht_g = gr;
    aus->licht_b = b;
    aus->licht_anzahl = (uint8_t)g->licht_anzahl;
    if (!g->licht_gesendet || r != g->lr || gr != g->lg || b != g->lb || g->licht_anzahl != g->lanz) {
        aus->licht_neu = true;
        g->licht_gesendet = true;
        g->lr = r;
        g->lg = gr;
        g->lb = b;
        g->lanz = g->licht_anzahl;
    }

    // --- Summer
    summer_schritt(ms, aus);

    // --- Mini-Display
    aus->mini_baud = g->mini_baud;
    aus->mini_mitschnitt = g->mitschnitt;
    if (g->protokoll && (g->mini_ms == 0 || ms - g->mini_ms >= MINI_MS || ms < g->mini_ms)) {
        g->mini_ms = ms ? ms : 1;
        ng_mini_lage_t ml = {0};
        ml.dunkel = dunkel;
        ml.nacht = g->nacht;
        ml.zustand = ll.zustand;
        const n_wert_t *bl = &k->wert[RP_W_BEZUG_LAEUFT];
        ml.bezug_laeuft = bl->art == NW_BOOL && bl->b;
        const n_wert_t *bd = &k->wert[RP_W_BEZUG_DAUER_S];
        ml.bezug_dauer_s = bd->art == NW_ZAHL ? (float)bd->z : 0;
        ml.helligkeit_prozent = g->nacht ? g->mini_h_nacht : g->mini_h_tag;
        aus->mini_n = ng_mini_ausgabe(g->protokoll, &ml, aus->mini_bytes, sizeof aus->mini_bytes);
    }
}

// ------------------------------------------------------------------ Mitschnitt
void n_geraete_mini_rein(int64_t t_ms, const uint8_t *daten, size_t n)
{
    sicher_init();
    ng_t *g = &s_ng;
    if (!daten || n == 0) return;
    g->bytes_gesamt += (uint32_t)n;
    if (!g->mitschnitt) return;
    while (n > 0) {
        const size_t m = n > NG_MITSCHNITT_DATEN ? NG_MITSCHNITT_DATEN : n;
        mit_t *e = &g->mit[(g->mit_naechste - 1) % NG_MITSCHNITT_EINTRAEGE];
        e->nr = g->mit_naechste++;
        e->t_ms = (uint32_t)t_ms;
        e->n = (uint8_t)m;
        memcpy(e->d, daten, m);
        daten += m;
        n -= m;
    }
}

void n_geraete_mini_fehler(int art)
{
    sicher_init();
    if (art >= 0 && art < 4) s_ng.fehler[art]++;
}

void n_geraete_mitschnitt_loeschen(void)
{
    sicher_init();
    memset(s_ng.mit, 0, sizeof s_ng.mit);
    s_ng.mit_naechste = 1;
    s_ng.bytes_gesamt = 0;
    memset(s_ng.fehler, 0, sizeof s_ng.fehler);
}

void n_geraete_mitschnitt_json(n_kern_t *k, n_json_t *j, uint32_t ab, uint32_t max)
{
    (void)k;
    sicher_init();
    ng_t *g = &s_ng;
    if (max == 0 || max > 64) max = 64;
    const uint32_t gesamt = g->mit_naechste - 1;
    const uint32_t aelteste = gesamt > NG_MITSCHNITT_EINTRAEGE ? gesamt - NG_MITSCHNITT_EINTRAEGE + 1 : 1;
    if (ab < aelteste) ab = aelteste;
    nj_obj(j);
    nj_ki(j, "baud", g->mini_baud);
    nj_ks(j, "protokoll", g->protokoll ? g->protokoll->name : "keins");
    nj_kb(j, "unbelegt", true);   // Baudrate und Protokoll sind nicht aus einer Quelle belegt
    nj_ki(j, "bytes_gesamt", g->bytes_gesamt);
    nj_ki(j, "eintraege_gesamt", gesamt);
    nj_ki(j, "verloren", gesamt > NG_MITSCHNITT_EINTRAEGE ? gesamt - NG_MITSCHNITT_EINTRAEGE : 0);
    nj_key(j, "fehler");
    nj_obj(j);
    nj_ki(j, "rahmen", g->fehler[0]);
    nj_ki(j, "paritaet", g->fehler[1]);
    nj_ki(j, "break", g->fehler[2]);
    nj_ki(j, "ueberlauf", g->fehler[3]);
    nj_obj_ende(j);
    nj_key(j, "eintraege");
    nj_arr(j);
    uint32_t nr = ab;
    uint32_t n = 0;
    for (; nr <= gesamt && n < max; nr++, n++) {
        const mit_t *e = &g->mit[(nr - 1) % NG_MITSCHNITT_EINTRAEGE];
        char hex[2 * NG_MITSCHNITT_DATEN + 1];
        for (int i = 0; i < e->n; i++) snprintf(hex + 2 * i, 3, "%02X", e->d[i]);
        hex[2 * e->n] = 0;
        nj_obj(j);
        nj_ki(j, "nr", e->nr);
        nj_ki(j, "ms", e->t_ms);
        nj_ks(j, "hex", hex);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_ki(j, "naechste", nr);
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Status
void n_geraete_status_json(n_kern_t *k, n_json_t *j)
{
    (void)k;
    sicher_init();
    const ng_t *g = &s_ng;
    nj_obj(j);
    nj_key(j, "licht");
    nj_obj(j);
    nj_ki(j, "rot", g->lr);
    nj_ki(j, "gruen", g->lg);
    nj_ki(j, "blau", g->lb);
    nj_ki(j, "anzahl", g->lanz);
    nj_ki(j, "strom_ma", g->licht_strom_ma);
    nj_ki(j, "grenze_ma", g->licht_grenze_ma);
    nj_kz(j, "t_platine", g->t_platine);
    nj_kb(j, "gesperrt", g->licht_gesperrt);
    nj_obj_ende(j);
    nj_key(j, "summer");
    nj_obj(j);
    nj_ki(j, "signal", g->aktuell);
    nj_ki(j, "wartend", g->n_wartend);
    nj_obj_ende(j);
    nj_key(j, "mini");
    nj_obj(j);
    nj_ki(j, "baud", g->mini_baud);
    nj_ks(j, "protokoll", g->protokoll ? g->protokoll->name : "keins");
    nj_ki(j, "bytes", g->bytes_gesamt);
    nj_obj_ende(j);
    nj_obj_ende(j);
}
