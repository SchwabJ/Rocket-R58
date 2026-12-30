// Fühler (ADC → Temperatur), PID je Kessel und SSR-Fenster. Verhalten wie firmware/regel/kern/rk_pid.c und rk_kern.c, in
// ganzen Zahlen. Einheiten: Temperatur 0,01 °C; P und D in 1e-5 %, I in 1e-6 % (so passt alles in 32 Bit, siehe unten).
#include "or_intern.h"

#include "or_ntc_tabelle.h"

#define ADC_KURZ 655              // < 1 % des Vollausschlags (rk_ntc.c)
#define ADC_OFFEN 64209u          // > 98 %
#define E_MAX 10000               // Regelabweichung auf ±100 K begrenzt: kp_max 200000 × 10000 = 2e9 < 2^31
#define PD_MAX 500000000L         // P und D auf ±5000 % begrenzt, damit die Summe in 32 Bit bleibt
#define TEILEN_AB 300             // Wechsel beim Aufheizen, solange beide Kessel mehr als 3 K unter Soll sind (abgeleitet)
#define I_WARTET 6000000L         // Dampf: Verlangt P allein über 60 %, wartet der I-Anteil. Sonst lädt er sich bei offenem Hahn auf, und der Dampf schwingt nach dem
                                  // Schließen über. Zum Halten bleibt er unbegrenzt, auch wenn ein Kessel viel mehr Wärme verliert
#define BEIDE_AB 500              // in Bereit heizen beide nur zugleich, solange der Dampf mehr als 5 K unter Soll ist: Den Rest schafft er allein ohne Schwinger
#define STEIGT_D 7                // D-Anteil unter -5,2 % (8 × 65536 in 1e-5 %): mit kd 64 steigt der Kaffeekessel schneller als 0,08 K/s

int16_t or_t[2];
uint8_t or_t_ok[2], or_t_schlecht[2];
uint8_t or_stell[2];
uint8_t or_gebremst;
uint8_t or_geteilt;
uint8_t or_ausgesetzt[2], or_puls;
OR_NULL uint8_t or_probe;
or_pid_t or_pid[2];
uint8_t or_pid_vor;
uint16_t or_adc_f[2];

typedef struct {                  // je Kessel. Verbund mit Zeiger, weil der S08 Felder mit Index teuer rechnet
    uint32_t summe;               // Mittel über 100 ms ohne größten und kleinsten Wert
    uint16_t gr, kl;
    uint8_t schlecht;
    uint8_t filter_neu, pid_neu;
    int32_t filter;               // ADC × 256, erste Ordnung mit etwa 0,5 s (rk_kern.c: IIR 0,5 s)
    int32_t tief;                 // Temperatur × 256, 1 s, für den D-Anteil
} fuehler_t;
static fuehler_t fuehler[2];
static uint8_t anzahl;
static uint8_t an[2];             // Schritte im laufenden 1-s-Fenster
static uint8_t pos;
static uint8_t block;             // 0 = 1-s-Fenster nach Stellgröße, 1..6 = Sekunde im Wechsel Kaffee (1..3), Dampf (4..6)
static uint8_t heiz_letzte;       // zuletzt eingeschaltetes SSR
static uint8_t heiz_pause;        // Schritte seitdem

static void leeren(fuehler_t *f)
{
    f->summe = 0;
    f->gr = 0;
    f->kl = 0xFFFF;
    f->schlecht = 0;
}

static void aus(uint8_t i)
{
    fuehler[i].pid_neu = 1;
    or_stell[i] = 0;
    or_pid[i].p = or_pid[i].i = or_pid[i].d = 0;
}

void or_regler_init(void)
{
    uint8_t i;
    for (i = 0; i < 2; i++) {
        or_t[i] = RR_T_UNGUELTIG;
        or_t_ok[i] = or_t_schlecht[i] = 0;
        aus(i);
        or_adc_f[i] = 0;
        leeren(&fuehler[i]);
        fuehler[i].filter_neu = 1;                // damit gelten filter und (aus aus()) tief als leer
        an[i] = 0;
    }
    or_gebremst = 0;
    or_geteilt = 0;
    or_ausgesetzt[KAFFEE] = or_ausgesetzt[DAMPF] = or_probe = or_puls = 0;
    or_pid_vor = 0;
    anzahl = 0;
    pos = 0;
    block = 0;
    heiz_letzte = 0;
    heiz_pause = 0;
}

void or_fuehler_10ms(void)
{
    uint8_t i;
    uint16_t x;
    fuehler_t *f = fuehler;
    if (anzahl >= 60) return;     // 100-ms-Lauf bleibt aus: nicht weiter summieren
    for (i = 0; i < 2; i++, f++) {
        x = or_ein.adc[i];
        if (x < ADC_KURZ || x > ADC_OFFEN) f->schlecht = 1;
        f->summe += x;
        if (x > f->gr) f->gr = x;
        if (x < f->kl) f->kl = x;
    }
    anzahl++;
}

// Der Wert, mit dem gerade gerechnet wird. Mit 32 Bit schreibt SDCC jeden Zwischenwert mehrmals um, ein Aufruf dieser Helfer kostet dagegen
// nur 5 bis 10 Byte. Geschoben wird immer um 8, das sind nur Bytes: >> 4 heißt mal 16, mal 13 >> 7 mal 26
int32_t or_x;
void or_laden(const int32_t *p) { or_x = *p; }
static void ablegen(int32_t *p) { *p = or_x; }
static void plus(const int32_t *p) { or_x += *p; }
static void minus(const int32_t *p) { or_x -= *p; }
static void mal(int16_t m) { or_x *= m; }
static void mal_256tel(uint8_t m)
{
    mal(m);
    or_x >>= 8;
}
void or_klemmen(int32_t g)                    // auf ±g
{
    if (or_x > g) or_x = g;
    g = -g;
    if (or_x < g) or_x = g;
}
static void mal_pd(int16_t m)
{
    mal(m);
    or_klemmen(PD_MAX);
}

static fuehler_t *f;                          // Kessel, der im 100-ms-Lauf dran ist
static or_pid_t *w;

static int16_t temperatur(uint8_t kessel, uint16_t adc)
{
    uint8_t i = (uint8_t)(adc >> 10);
    const int16_t *p = &or_ntc_tabelle[kessel][i];
    int16_t a = p[0];
    uint16_t d = (uint16_t)(a - p[1]);   // fällt monoton, passt in 16 Bit
    return (int16_t)(a - (int16_t)(((uint32_t)d * (uint16_t)(adc << 6)) >> 16));   // die unteren 10 Bit von adc nach oben: >> 16 kostet nichts
}

uint32_t or_ohm(uint16_t adc) OR_STAPEL   // Fühlerwiderstand aus dem Teiler, für den Abgleich der Kennlinie am Gerät
{
    if (adc < ADC_KURZ) return 0;
    if (adc > ADC_OFFEN) return 0xFFFFFFFFUL;
    return (uint32_t)adc * OR_NTC_PULLUP / (uint16_t)(65520u - adc);
}

void or_fuehler_100ms(void) OR_STAPEL
{
    uint8_t i;
    if (anzahl < 3) return;       // nachgeholter Lauf nach einer Verspätung: Werte weiter sammeln
    f = fuehler;
    for (i = 0; i < 2; i++, f++) {
        or_t_ok[i] = 0;
        // Ein einziger Wert außerhalb macht das Fenster ungültig (Wackelkontakt); gerechnet wird mit dem letzten gültigen
        if (!f->schlecht) {
            or_x = f->summe;
            or_x -= f->gr;
            or_x -= f->kl;
            or_x /= (uint8_t)(anzahl - 2);
            mal(256);
            if (!f->filter_neu) {
                minus(&f->filter);
                mal_256tel(48);                   // 3/16; höchstens 2^24 × 48 < 2^31
                plus(&f->filter);
            }
            ablegen(&f->filter);
            f->filter_neu = 0;
            or_adc_f[i] = (uint16_t)(or_x >> 8);
            or_t[i] = (int16_t)(temperatur(i, or_adc_f[i]) + (i == KAFFEE ? OR_W(OFFSET_KAFFEE) : OR_W(OFFSET_DAMPF)));
            or_t_ok[i] = 1;
            or_t_schlecht[i] = 0;
        } else {
            if (or_t_schlecht[i] < 255) or_t_schlecht[i]++;
            if (or_t_schlecht[i] >= 5) {      // 0,5 s: Wert gilt nicht mehr (F01/F02)
                or_t[i] = RR_T_UNGUELTIG;
                f->filter_neu = f->pid_neu = 1;
            }
        }
        leeren(f);
    }
    anzahl = 0;
}

static int32_t pd;
static void stellwert(void)                   // or_x = P + D + I in 1e-5 %
{
    or_laden(&w->i);
    or_x /= 10;
    plus(&pd);
}

// Ein Schritt je 100 ms. Liefert 0..grenze in %
static uint8_t pid(uint8_t i, int16_t soll, uint8_t vor, uint8_t grenze) OR_STAPEL
{
    static_assert(OR_L_D_KP == OR_L_K_KP + 3 && OR_L_D_KD == OR_L_K_KD + 3, "Reihenfolge der Regelwerte");
    static const int32_t *k;
    static int32_t oben;
    static int16_t e, d;
    static uint8_t voll;
    k = i ? &OR_L(D_KP) : &OR_L(K_KP);
    f = &fuehler[i];
    w = &or_pid[i];
    e = or_t[i];
    or_x = e;
    mal(256);
    if (f->pid_neu) {
        ablegen(&f->tief);
        w->i = 0;
        f->pid_neu = 0;
    }
    // D auf die Messung, Filter erster Ordnung mit 1 s: Abstand zum Tiefpass = gefilterter Anstieg in 0,01 K/s
    minus(&f->tief);
    ablegen(&pd);
    mal_256tel(26);                           // 13/128 ≈ 1/10; höchstens 2^24 × 26 < 2^31
    plus(&f->tief);
    ablegen(&f->tief);
    or_laden(&pd);
    mal_256tel(16);
    or_klemmen(16000);                        // ±10 K/s; kd/16 × 16000 = 2e9 < 2^31
    d = -(int16_t)or_x;
    e = soll - e;                             // passt in 16 Bit: Soll bis 130 °C, die Kennlinie endet bei 250 °C
    if (e > E_MAX) e = E_MAX;
    if (e < -E_MAX) e = -E_MAX;
    or_laden(k);
    mal_pd(e);
    ablegen(&w->p);
    ablegen(&pd);
    voll = i && or_x > I_WARTET;
    or_laden(k + 2);
    mal_256tel(16);
    mal_pd(d);
    ablegen(&w->d);
    plus(&pd);
    ablegen(&pd);
    or_x = 100000L;
    mal(vor);
    plus(&pd);
    ablegen(&pd);
    or_x = 100000L;
    mal(grenze);
    ablegen(&oben);
    stellwert();
    // Bedingte Integration: nicht weiter in die Richtung, in der der Ausgang anliegt
    if (!((or_x >= oben || voll) && e > 0) && !(or_x <= 0 && e < 0)) {
        or_laden(k + 1);
        mal(e);                               // höchstens 2e8 je Schritt
        plus(&w->i);
    } else or_laden(&w->i);
    if (or_x < 0) or_x = 0;
    ablegen(&w->i);
    or_laden(&oben);
    mal(10);
    if (w->i > or_x) ablegen(&w->i);
    stellwert();
    if (or_x <= 0) return 0;
    if (or_x >= oben) return grenze;
    return (uint8_t)((or_x + 50000L) / 100000L);
}

void or_regler_100ms(void)
{
    uint8_t rest;
    uint8_t frei = or_betrieb() && OR_W(KENNLINIE_BELEGT) == 1 && or_verriegelt == 0;
    uint8_t dampf = frei && or_t[DAMPF] != RR_T_UNGUELTIG && or_dampf_soll_an() && or_sonde[0] == RR_S_NASS &&
                    or_zustand != RR_Z_FUELLEN && !or_probe && !or_ausgesetzt[DAMPF];
    // Beim Aufheizen teilen sich beide Kessel den Anschluss abwechselnd. Sonst hat der Kaffeekessel Vorrang.
    or_geteilt = dampf && or_zustand == RR_Z_AUFHEIZEN && !or_bezug && or_t[KAFFEE] != RR_T_UNGUELTIG &&
                 or_t[KAFFEE] < or_soll_kaffee() - TEILEN_AB && or_t[DAMPF] < OR_W(SOLL_DAMPF) - TEILEN_AB;
    or_pid_vor = 0;
    if (or_zustand == RR_Z_SERVICE) {             // volle Leistung oder nichts, begrenzt durch or_service.c
        aus(KAFFEE);
        aus(DAMPF);
        or_gebremst = 0;
        rest = or_service_soll();
        if (rest & OR_A_SSR_KAFFEE) or_stell[KAFFEE] = 100;
        if (rest & OR_A_SSR_DAMPF) or_stell[DAMPF] = 100;
        return;
    }
    if (frei && or_t[KAFFEE] != RR_T_UNGUELTIG && !or_ausgesetzt[KAFFEE]) {
        rest = or_geteilt ? 50 : 100;
        if (or_bezug && !or_bezug_gesperrt) {
            if (!or_vorbr_pause) or_pid_vor = (uint8_t)OR_W(VORSTEUER_PROZENT);   // ohne kaltes Wasser keine Vorsteuerung
            // Steigt die Temperatur im Bezug wieder, steckt schon genug Wärme in Heizung und Kessel: Kaffee setzt aus, der Dampf bekommt sie.
            // Nicht in den ersten 10 s (da steigt sie noch vom vorigen Bezug) und nicht weit unter dem Soll (kalter Kessel)
            if (or_bezug_ds > 100 && or_t[KAFFEE] > or_soll_kaffee() - 1000 && (int16_t)(or_pid[KAFFEE].d >> 16) < -STEIGT_D) rest = 0;
        }
        or_stell[KAFFEE] = pid(KAFFEE, or_soll_kaffee(), or_pid_vor, rest);
    } else aus(KAFFEE);
    if (or_puls || or_t[KAFFEE] > or_tmax(KAFFEE)) or_stell[KAFFEE] = 0;   // Grenze, unabhängig vom Wächter
    // Dampfkessel: nur der Rest. Ohne Freigabe (or_beide) heizen nie beide zugleich. Die Grenze geht in den PID.
    // Teilen sich beide den Anschluss, bleiben ihm so mindestens 50 %, und mehr, sobald der Kaffeekessel weniger braucht
    rest = (uint8_t)((or_beide && (or_bezug || or_t[DAMPF] < OR_W(SOLL_DAMPF) - BEIDE_AB) ? (uint8_t)OR_W(HEIZ_SUMME) : 100) - or_stell[KAFFEE]);
    if (rest > 100) rest = 100;
    or_gebremst = or_ausgesetzt[DAMPF] != 0;
    if (dampf) {
        or_stell[DAMPF] = pid(DAMPF, OR_W(SOLL_DAMPF), 0, rest);
        if (rest < 100 && or_stell[DAMPF] >= rest && or_t[DAMPF] < OR_W(SOLL_DAMPF) - 50) or_gebremst = 1;
    } else aus(DAMPF);
    if (or_t[DAMPF] > or_tmax(DAMPF)) or_stell[DAMPF] = 0;
}

// 1-s-Fenster zu 100 Schritten: Kaffee am Anfang, Dampf am Ende. Zwischen beiden bleibt an jeder Grenze ein Schritt frei,
// weil ein SSR erst im nächsten Nulldurchgang sperrt (bis 10 ms bei 50 Hz, rk_kern.c HR_NACHLAUF_MS). Beim Wechsel von einem
// Kessel zum anderen sind es immer zwei Schritte, auch über Fenstergrenzen hinweg.
// Mit or_beide dürfen sie sich überlappen, um genau den Teil, um den die Summe über 100 % liegt. Das begrenzt das Mittel über 1 s, nicht
// die Spitze: Das SSR schaltet ganze Halbwellen, solange beide an sind, fließt der volle Strom beider Heizungen.
// Verlangen beide beim Aufheizen ihre vollen 50 %, wechseln sie sich je 3 s ab (so an der Maschine beobachtet).
uint8_t or_fenster_10ms(void)
{
    uint8_t bits = 0, zugleich;
    if (or_zustand == RR_Z_SERVICE && !an[KAFFEE] && !an[DAMPF]) pos = 99;   // 2 s sind kurz: neues Fenster sofort
    if (++pos >= 100) {
        pos = 0;
        an[KAFFEE] = or_stell[KAFFEE];
        an[DAMPF] = or_stell[DAMPF];
        if (!or_geteilt || or_stell[KAFFEE] < 50 || or_stell[DAMPF] < 50) block = 0;
        else if (++block > 6) block = 1;
    }
    if (or_stell[KAFFEE] == 0) an[KAFFEE] = 0;   // Abschalten wirkt sofort, nicht erst im nächsten Fenster
    if (or_stell[DAMPF] == 0) an[DAMPF] = 0;
    // Überlappen nur, wenn zusammen mehr als 100 % verlangt sind: Schon ein einzelner Schritt an der Fenstergrenze zählt in or_kern.c als
    // ganze Sekunde der Zeitgrenze. Erlischt die Freigabe mitten im Fenster, gilt das sofort
    zugleich = or_beide && (uint8_t)(an[KAFFEE] + an[DAMPF]) > 100;
    if (!zugleich && an[KAFFEE] && an[DAMPF]) {
        if (an[KAFFEE] > 98) an[DAMPF] = 0;
        else if (an[DAMPF] > (uint8_t)(98 - an[KAFFEE])) an[DAMPF] = (uint8_t)(98 - an[KAFFEE]);
    }
    if (block) {
        if (block <= 3) bits = an[KAFFEE] ? OR_A_SSR_KAFFEE : 0;
        else bits = an[DAMPF] ? OR_A_SSR_DAMPF : 0;
    } else {
        if (an[KAFFEE] >= 100 || (pos >= 1 && pos <= an[KAFFEE])) bits = OR_A_SSR_KAFFEE;
        if (pos >= (uint8_t)(100 - an[DAMPF])) bits |= OR_A_SSR_DAMPF;
    }
    if (!zugleich && bits && bits != heiz_letzte && heiz_pause < 2) bits = 0;
    if (bits) {
        heiz_letzte = bits;
        heiz_pause = 0;
    } else if (heiz_pause < 2) heiz_pause++;
    return bits;
}
