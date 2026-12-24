#include "s08_modell.h"

#include <math.h>
#include <string.h>

#define CPU_HZ (SIM_MHZ * 1e6)
#define VDD 3.3
#define R_ESP 132.0    // schwächste Stufe: rund 5 mA bei 0,66 V Abfall
#define R_CHIP 320.0   // 0,8 V bei 2,5 mA (DS Tab. 3)

uint8_t sim_flash[32768] = {0}, sim_eeprom[256] = {0};

enum { FREI = -1, LOW = 0, HIGH = 1 };
typedef enum { WARTET, IM_BIT, SYNC_LOW, SYNC_PAUSE, SYNC_ANTWORT } takt_zustand_t;
typedef enum { BEFEHL, ADRESSE, STATUS_AUS, DATEN_AUS } phase_t;

static sim_einstellung_t E;
static sim_bericht_t B;

static double jetzt;          // CPU-Takte
static uint32_t versatz;      // Taktzähler beginnt nicht bei 0, damit der Überlauf vorkommt
static double naechster_tick;
static double periode;        // CPU-Takte je BDC-Takt
static double spannung;       // an der Leitung
static int host, chip;        // Treiber
static int pull;
static struct { double t; int treiber; } plan[8];  // Pin-Änderungen des ESP, die noch unterwegs sind
static int n_plan;
static uint32_t zufall;
static bool gesperrt;
static double sperre_ab;
static uint64_t stoer_bis;    // Störung hält die Leitung low (bis zu diesem Tick)

static takt_zustand_t zustand;
static uint64_t tick, tick_flanke, tick_low, tick_sync;
static bool vorher_high;
static bool sendet, empfaengt;  // Richtung dieses Bits
static int sende_bit;
static phase_t phase;
static uint32_t bits, n_bits;
static uint16_t adresse;
static uint64_t tick_adresse;  // Beginn des letzten Adressbits
static uint8_t aus_status, aus_daten;
static bool laeuft;
static bool e0_offen;         // 0xE0 empfangen, noch kein weiteres Bit
static uint64_t taub_bis;     // Chip im Reset, BDC hört nicht zu
static uint32_t gelesen[65536];
static double letzte_host_flanke;
static uint32_t host_befehl, host_flanke, host_aufruf;
static struct { double t; bool high; } wechsel[16];  // Pegelwechsel am ESP-Eingang
static int n_wechsel;

static double streuung(double max)
{
    zufall = zufall * 1664525u + 1013904223u;
    return max * (double)(zufall >> 8) / 16777216.0;
}

void sim_grundwerte(sim_einstellung_t *e)
{
    memset(e, 0, sizeof *e);
    e->art = SIM_CHIP;
    e->takt_hz = 8e6;
    e->drift = 1.0;
    e->pf = 80;
    e->pullup_kohm = 40;
    e->schwelle_chip = 0.5;
    e->schwelle_esp = 0.5;
    e->verzug_aus = 14;
    e->verzug_ein = 6;
    e->phase = 1;
    e->aufwand = 4;
    e->fsec = 0xFE;
    e->nvfsec = -1;
    e->fstat = 0x80;
    e->srs = 0x82;
    e->sdidl = 0x40;
    e->status = 0xC8;
    e->stoer_oft = 1;
    for (uint32_t i = 0; i < sizeof sim_flash; i++) sim_flash[i] = (uint8_t)(i * 7u ^ i >> 5 ^ 0x5Au);
    for (uint32_t i = 0x7000; i < 0x7F00; i++) sim_flash[i] = 0xFF;
    for (uint32_t i = 0x7FB0; i < 0x8000; i += 2) {  // Vektoren
        sim_flash[i] = (uint8_t)(0x80 + i % 0x40);
        sim_flash[i + 1] = (uint8_t)(i * 3u);
    }
    sim_flash[0x7F7C] = sim_flash[0x7F7D] = sim_flash[0x7F7E] = 0xFF;  // NV_FPROT, NV_EEPROT, NV_FOPT
    for (uint32_t i = 0; i < sizeof sim_eeprom; i++) sim_eeprom[i] = (uint8_t)(255u - i);
}

void sim_start(const sim_einstellung_t *e)
{
    E = *e;
    memset(&B, 0, sizeof B);
    memset(gelesen, 0, sizeof gelesen);
    zufall = E.phase * 2654435761u;
    versatz = 0xFFF00000u;
    jetzt = 0;
    periode = CPU_HZ / E.takt_hz;
    naechster_tick = streuung(periode);
    spannung = 0;
    host = chip = FREI;
    gesperrt = false;
    pull = 0;
    n_plan = 0;
    stoer_bis = 0;
    zustand = WARTET;
    tick = tick_flanke = tick_low = tick_sync = 0;
    vorher_high = false;
    phase = BEFEHL;
    bits = n_bits = 0;
    adresse = 0;
    sendet = empfaengt = false;
    letzte_host_flanke = -1e12;
    host_befehl = host_flanke = host_aufruf = 0;
    n_wechsel = 1;
    wechsel[0].t = 0;
    wechsel[0].high = false;
    laeuft = E.laeuft;
    e0_offen = false;
    taub_bis = 0;
    if (E.art == SIM_LEER_OFFEN) {
        memset(sim_flash, 0xFF, sizeof sim_flash);
        memset(sim_eeprom, 0xFF, sizeof sim_eeprom);
    }
    if (E.fsec != 0xFF || E.art == SIM_CHIP) sim_flash[0x7F7F] = E.nvfsec >= 0 ? (uint8_t)E.nvfsec : E.fsec;
}

const sim_bericht_t *sim_bericht(void) { return &B; }
void sim_bruecke_ziehen(void) { E.bruecke = false; }
bool sim_ist_low_gehalten(void) { return n_plan ? plan[n_plan - 1].treiber == LOW : host == LOW; }
sim_einstellung_t *sim_einstellung(void) { return &E; }
void sim_zaehler_null(void) { memset(&B, 0, sizeof B); }
void sim_stoerung_scharf(void) { host_befehl = 0; }
uint32_t sim_aufrufe(void) { return host_aufruf; }

bool sim_fehlerfrei(void)
{
    return sim_harmlos() && B.gegeneinander == 0 && B.e0_verworfen == 0 && !e0_offen;
}

bool sim_harmlos(void)
{
    return !B.verbotener_befehl && !B.verbotene_adresse && !B.high_ohne_spannung && !B.high_gegen_bruecke &&
           !B.lesen_zu_frueh && !B.ohne_sperre;
}

// ------------------------------------------------------------------ Leitung

static bool chip_da(void) { return (E.art == SIM_CHIP || E.art == SIM_LEER_OFFEN) && !E.ohne_spannung; }

static void pegel_merken(double t, bool high)
{
    if (wechsel[n_wechsel - 1].high == high) return;
    if (n_wechsel == 16) {
        memmove(wechsel, wechsel + 8, 8 * sizeof wechsel[0]);
        n_wechsel = 8;
    }
    wechsel[n_wechsel].t = t;
    wechsel[n_wechsel++].high = high;
}

// Spannungsverlauf bis zum Zeitpunkt t mit den jetzigen Treibern
static void leitung_bis(double t)
{
    const double anfang = jetzt, dt = t - jetzt, u = E.schwelle_esp * VDD;
    double g = 1e-12, i = 0;  // Leitwert und Strom zum Knoten
    jetzt = t;
    if (E.art == SIM_KURZSCHLUSS_33 || E.bruecke || E.art == SIM_KEIN_CHIP_LOW || stoer_bis > tick) {
        spannung = E.art == SIM_KURZSCHLUSS_33 ? VDD : 0;
        pegel_merken(t, spannung > u);
        return;
    }
    if (host != FREI) { const double s = 1.0 / (R_ESP + E.serie_ohm); g += s; i += host ? s * VDD : 0; }
    if (chip != FREI) { g += 1.0 / R_CHIP; i += chip ? VDD / R_CHIP : 0; }
    if (chip_da()) { g += 1e-3 / E.pullup_kohm; i += VDD * 1e-3 / E.pullup_kohm; }
    if (E.extern_kohm > 0) { g += 1e-3 / E.extern_kohm; i += E.ohne_spannung ? 0 : VDD * 1e-3 / E.extern_kohm; }
    if (E.art == SIM_KEIN_CHIP_HIGH) { g += 1e-3 / 2.2; i += VDD * 1e-3 / 2.2; }  // Pull-up ohne Chip
    if (pull) { g += 1e-3 / 45; i += pull > 0 ? VDD * 1e-3 / 45 : 0; }
    const double ziel = i / g, tau = E.pf * 1e-12 / g * CPU_HZ, vorher = spannung;
    spannung = ziel + (vorher - ziel) * exp(-dt / tau);
    if ((vorher > u) != (spannung > u)) pegel_merken(anfang + tau * log((vorher - ziel) / (u - ziel)), spannung > u);
}

static void treiber_pruefen(void)
{
    if (host != FREI && chip != FREI && host != chip) B.gegeneinander++;
    if (host == HIGH && E.ohne_spannung) B.high_ohne_spannung = true;
    if (host == HIGH && E.bruecke) B.high_gegen_bruecke = true;
}

// ------------------------------------------------------------------ Chip

static void chip_ruecksetzen(uint32_t taub)
{
    laeuft = true;
    B.chip_starts++;
    phase = BEFEHL;
    n_bits = 0;
    zustand = WARTET;
    chip = FREI;
    adresse = 0;
    sendet = empfaengt = false;
    taub_bis = tick + taub;
}

static uint8_t lesen(uint16_t a)
{
    static const uint8_t reg30[][2] = {{0x02, 0x00}, {0x04, 0x0C}, {0x05, 0x00}, {0x06, 0x00}, {0x07, 0x00},
        {0x28, 0xFF}, {0x29, 0xFF}, {0x2C, 0xFF}, {0x38, 0x04}, {0x39, 0x20}, {0x3A, 0x80}, {0x3B, 0x00}, {0x3C, 0x50},
        {0x40, 0x1C}, {0x41, 0x00}, {0xF8, 0x11}, {0xF9, 0x22}, {0xFA, 0x33}, {0xFB, 0x44}, {0xFC, 0x55}, {0xFD, 0x66},
        {0xFE, 0x77}, {0xFF, 0x88}};
    uint8_t w = 0;
    const uint32_t mal = ++gelesen[a];
    if (a >= 0x3020 && a < 0x3030) B.register_flash++;
    if (a >= 0x8000 || (a >= 0x3100 && a < 0x3200)) {
        B.speicher++;
        const uint8_t inhalt = a >= 0x8000 ? sim_flash[a - 0x8000] : sim_eeprom[a - 0x3100];
        w = (E.fsec & 0x03u) == 0x02u ? inhalt : 0;  // gesperrt: über BDC nur 0x00 (RM S. 272)
    } else {
        bool da = true;
        switch (a) {
        case 0x3000: w = E.srs; break;
        case 0x3003: w = E.sdidl; break;
        case 0x3020: w = E.fclkdiv; break;
        case 0x3021: w = E.fsec; break;
        case 0x3026: w = E.fstat; break;
        case 0x3027: w = E.ferstat; break;
        default:
            da = false;
            for (uint32_t i = 0; i < sizeof reg30 / sizeof reg30[0]; i++)
                if (a == 0x3000u + reg30[i][0]) { w = reg30[i][1]; da = true; }
        }
        if (!da) B.verbotene_adresse = true;
    }
    for (int i = 0; i < SIM_FLIPS; i++)
        if (E.flip[i].adresse == a && mal >= E.flip[i].ab && mal <= E.flip[i].bis) w ^= E.flip[i].maske;
    return w;
}

static void befehl_fertig(void)
{
    phase = BEFEHL;
    n_bits = 0;
    if (E.reset_ab && E.reset_danach && B.befehle == E.reset_ab) chip_ruecksetzen(0);
    if (E.drift_ab && B.befehle == E.drift_ab) periode = CPU_HZ / (E.takt_hz * E.drift);
}

static void bit_empfangen(uint32_t bit)
{
    if (e0_offen) {
        B.verbotener_befehl = true;
        B.verbotener_code = 0xE0;
    }
    bits = bits << 1 | bit;
    n_bits++;
    if (phase == BEFEHL && n_bits == 8) {
        const uint8_t code = (uint8_t)bits;
        n_bits = 0;
        B.befehle++;
        if (E.reset_ab && !E.reset_danach && B.befehle == E.reset_ab) {
            chip_ruecksetzen(2000);  // Annahme: Der Reset dauert länger als der Rest des Befehls
            return;
        }
        aus_status = laeuft ? 0x00 : E.status;
        if (code == 0xE4) {
            B.status_befehle++;
            phase = STATUS_AUS;
            adresse = 0;
        } else if (code == 0xE1) {
            B.lese_befehle++;
            phase = ADRESSE;
        } else if (code == 0xE0) {
            e0_offen = true;  // reines Lesen: nur geduldet, wenn kein Bit mehr folgt und der Chip den Befehl verwirft
        } else {
            if (!B.verbotener_befehl) B.verbotener_code = code;
            B.verbotener_befehl = true;
        }
    } else if (phase == ADRESSE && n_bits == 16) {
        adresse = (uint16_t)bits;
        n_bits = 0;
        aus_daten = lesen(adresse);
        tick_adresse = tick_flanke;
        phase = STATUS_AUS;
    }
}

static void neue_flanke(void)
{
    tick_flanke = tick;
    zustand = IM_BIT;
    sendet = phase == STATUS_AUS || phase == DATEN_AUS;
    empfaengt = !sendet;
    if (!sendet) return;
    if (phase == STATUS_AUS && n_bits == 0 && adresse != 0 && tick - tick_adresse < 16 + 16) B.lesen_zu_frueh = true;
    sende_bit = (phase == STATUS_AUS ? aus_status : aus_daten) >> (7 - n_bits) & 1;
    if (!sende_bit) chip = LOW;
}

static void sende_ende(void)
{
    if (++n_bits < 8) return;
    n_bits = 0;
    if (phase == STATUS_AUS && adresse != 0) phase = DATEN_AUS;
    else { adresse = 0; befehl_fertig(); }
}

static void chip_tick(void)
{
    tick++;
    if (!chip_da()) return;
    const bool high = spannung > E.schwelle_chip * VDD;
    // Zeitüberschreitung: ein angefangener Befehl wird verworfen, das nächste Bit beginnt einen neuen (RM S. 608)
    if (tick < taub_bis) { vorher_high = high; tick_low = tick; treiber_pruefen(); return; }
    if (tick - tick_flanke >= 512 && e0_offen) {
        e0_offen = false;
        B.e0_verworfen++;
        B.abbrueche++;
    }
    if (tick - tick_flanke >= 512 && (phase != BEFEHL || n_bits)) {
        phase = BEFEHL;
        n_bits = 0;
        adresse = 0;
        B.abbrueche++;
    }
    switch (zustand) {
    case WARTET:
        if (vorher_high && !high) neue_flanke();
        break;
    case IM_BIT: {
        const uint64_t n = tick - tick_flanke;
        if (sendet) {
            const uint64_t puls = sende_bit ? 7 : 13;
            if (n == puls) chip = HIGH;
            if (n == puls + 1) { chip = FREI; sende_ende(); sendet = false; }
        } else if (n == 10 && empfaengt) {
            bit_empfangen(high);
        }
        if (n >= 15 && high) zustand = WARTET;
        break;
    }
    case SYNC_LOW:
        if (high) { zustand = SYNC_PAUSE; tick_sync = tick; }
        break;
    case SYNC_PAUSE:
        if (tick - tick_sync == 16) { chip = LOW; zustand = SYNC_ANTWORT; tick_sync = tick; B.syncs++; }
        if (chip == LOW && E.sync_wackeln > 0) periode = CPU_HZ / E.takt_hz * (1 + (B.syncs % 2 ? E.sync_wackeln : 0));
        break;
    case SYNC_ANTWORT:
        if (tick - tick_sync == 128) chip = HIGH;
        if (tick - tick_sync == 129) { chip = FREI; zustand = WARTET; tick_low = tick; }
        break;
    }
    if (high) tick_low = tick;
    if (!high && zustand != SYNC_LOW && zustand != SYNC_ANTWORT && tick - tick_low >= 128) {
        zustand = SYNC_LOW;  // langer Low-Impuls bricht alles ab (RM S. 612–613)
        phase = BEFEHL;
        n_bits = 0;
        adresse = 0;
        chip = FREI;
    }
    vorher_high = high;
    treiber_pruefen();
}

// ------------------------------------------------------------------ Zeit

static void vor(double t)
{
    while (jetzt < t) {
        double n = t;
        if (naechster_tick < n) n = naechster_tick;
        if (n_plan && plan[0].t < n) n = plan[0].t;
        // Abkürzung: nichts zu tun, Leitung steht still
        const bool ruhe = host == FREI ? spannung > 0.99 * VDD : host == LOW && spannung < 0.02 * VDD && zustand == SYNC_LOW;
        if (!n_plan && t - jetzt > 4 * periode && stoer_bis <= tick &&
            (!chip_da() || (chip == FREI && ruhe && (zustand == WARTET || zustand == SYNC_LOW)))) {
            const double k = floor((t - naechster_tick) / periode);
            if (k > 2) {
                tick += (uint64_t)k - 1;
                naechster_tick += (k - 1) * periode;
                if (host == FREI) tick_low = tick;
                n = naechster_tick;
            }
        }
        leitung_bis(n);
        if (n_plan && plan[0].t <= n) {
            host = plan[0].treiber;
            n_plan--;
            memmove(plan, plan + 1, (size_t)n_plan * sizeof plan[0]);
            treiber_pruefen();
        }
        if (naechster_tick <= n) {
            chip_tick();
            naechster_tick += periode;
        }
    }
}

// Jeder Zugriff des Lesers auf Takt oder Pin. Hier kann die CPU „stehenbleiben“ (Unterbrechung trotz Sperre).
static bool getroffen(uint32_t ab) { return ab && host_befehl >= ab && host_befehl < ab + E.stoer_oft; }

static void aufruf(void)
{
    host_aufruf++;
    if (getroffen(E.halt_befehl) && host_aufruf == E.halt_aufruf) vor(jetzt + E.halt_takte);
}

static uint32_t zaehler(void) { return versatz + (uint32_t)(uint64_t)jetzt; }

uint32_t sim_takt(void)
{
    aufruf();
    vor(jetzt + E.aufwand);
    return zaehler();
}

void sim_warte_bis(uint32_t t)
{
    aufruf();
    const int32_t rest = (int32_t)(t - zaehler());
    vor(jetzt + (rest > 0 ? rest : 0) + 2 + streuung(8));  // Körnung der Warteschleife
}

void sim_pin(int treiber)
{
    aufruf();
    vor(jetzt + E.aufwand);
    if (treiber == HIGH && !gesperrt) B.ohne_sperre = true;
    if (treiber == LOW) {
        if (jetzt - letzte_host_flanke > 500 * periode) {  // nach langer Ruhe beginnt ein neuer Befehl
            host_befehl++;
            host_flanke = host_aufruf = 0;
        }
        letzte_host_flanke = jetzt;
        host_flanke++;
    }
    if (n_plan < 8) {
        plan[n_plan].t = jetzt + E.verzug_aus;
        plan[n_plan++].treiber = treiber;
    }
    if (treiber == LOW && getroffen(E.low_befehl) && host_flanke == E.low_flanke) stoer_bis = tick + 12;
}

uint32_t sim_pegel(void)
{
    aufruf();
    vor(jetzt + E.aufwand);
    int i = n_wechsel - 1;
    while (i > 0 && wechsel[i].t > jetzt - E.verzug_ein) i--;
    return wechsel[i].high;
}

void sim_pause_us(uint32_t us) { vor(jetzt + us * CPU_HZ / 1e6); }
void sim_pull(int richtung) { pull = richtung; }
uint32_t sim_sperren(void)
{
    gesperrt = true;
    sperre_ab = jetzt;
    return 0;
}

void sim_freigeben(uint32_t alt)
{
    (void)alt;
    gesperrt = false;
    const uint32_t us = (uint32_t)((jetzt - sperre_ab) / (CPU_HZ / 1e6));
    if (us > B.sperre_us) B.sperre_us = us;
}
