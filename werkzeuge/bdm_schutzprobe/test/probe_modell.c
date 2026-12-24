// Nachgebildeter MC9S08PA32A für die Schutzprobe, aus ../../bdm_schreiber/test/pa32_modell.c: Leitung, BDC und Zeit sind
// unverändert, der Flash-Controller ist auf seine Register gekürzt. Er führt nichts aus, jeder Start zählt als Verstoß.
#include "probe_modell.h"

#include <string.h>

#define CPU_MHZ ((double)SIM_MHZ)

sim_einstellung_t E;
sim_bericht_t B;

enum { FREI = -1, LOW = 0, HIGH = 1 };
typedef enum { EV_HOST, EV_ANSTIEG, EV_CHIP, EV_ABTASTEN } art_t;
typedef enum { BEFEHL, ADRESSE, WERT, STATUS_AUS, DATEN_AUS } phase_t;

static struct { double t; art_t art; int wert; } plan[16];  // das nächste Ereignis steht hinten
static int n_plan;
static double jetzt, periode;
static uint32_t versatz, zufall;
static int host, chip;
static bool pegel, gesperrt_irq, strom, laeuft;
static struct { double t; bool high; } wechsel[64];
static int n_wechsel;

static double t_flanke, t_low, t_letztes, letzte_host_flanke;
static bool im_bit, sendet, sync_laeuft;
static phase_t phase;
static uint32_t bits, n_bits, host_befehl, host_flanke;
static uint8_t code, aus[2];
static uint16_t adresse;
static double stoer_bis;
static uint8_t reg[0x100];  // 3000–30FF

static uint32_t wuerfeln(void) { return zufall = zufall * 1664525u + 1013904223u; }
static double streuung(double max) { return max * (double)(wuerfeln() >> 8) / 16777216.0; }
static bool nr_trifft(uint32_t ab, uint32_t nr) { return ab && nr >= ab && nr < ab + (E.anzahl ? E.anzahl : 1); }

void sim_grundwerte(void)
{
    memset(&E, 0, sizeof E);
    memset(&B, 0, sizeof B);
    E.takt_hz = 8.456e6;  // so lief der echte Chip am 22.12.2026
    E.stoer_dauer = 12;
    E.anstieg = 530;
    E.verzug_aus = 14;
    E.verzug_ein = 6;
    E.aufwand = 4;
    E.phase = 1;
    E.bruecke = true;
    E.fsec = 0xFC;
    E.fprot = 0xFF;
    E.eeprot = 0x87;
    for (int i = 0; i < 8; i++) E.uuid[i] = (uint8_t)(0x11 * (i + 1));
    strom = false;
}

static void planen(double t, art_t art, int wert)
{
    if (n_plan == 16) return;
    int i = n_plan++;
    for (; i > 0 && plan[i - 1].t <= t; i--) plan[i] = plan[i - 1];
    plan[i].t = t;
    plan[i].art = art;
    plan[i].wert = wert;
}

static void streichen(art_t art)
{
    int k = 0;
    for (int i = 0; i < n_plan; i++)
        if (plan[i].art != art) plan[k++] = plan[i];
    n_plan = k;
}

// ------------------------------------------------------------------ Register

static void register_laden(void)  // was jeder Reset tut: FPROT und EEPROT kommen aus dem Flash [RM S. 113, 115]
{
    memset(reg, 0, sizeof reg);
    reg[0x00] = 0x82;
    reg[0x03] = 0x40;
    reg[0x04] = 0x0C;
    reg[0x20] = E.fclkdiv;
    reg[0x21] = E.fsec;
    reg[0x26] = 0x80;
    reg[0x28] = E.fprot;
    reg[0x29] = E.eeprot;
    reg[0x38] = 0x04;
    reg[0x39] = 0x20;
    reg[0x3A] = 0x80;
    reg[0x3C] = 0x50;
    reg[0x40] = 0x1C;
    memcpy(&reg[0xF8], E.uuid, 8);
}

uint8_t sim_register(uint16_t a) { return a >= 0x3000 && a < 0x3100 ? reg[a - 0x3000] : 0; }

static uint8_t lesen(uint16_t a)
{
    if ((a < 0x3000 || a > 0x30FF) && a != 0xFF7F) B.verbotene_adresse++;  // FF7F liest der Leser nur am offenen Chip
    if (a == 0xFF7F && (E.fsec & 3) == 2) return E.fsec;
    return sim_register(a);  // Flash, EEPROM und RAM lesen sich am gesperrten Chip als 00 [RM S. 272]
}

static void schutz_schreiben(uint8_t *r, uint8_t neu, bool verschaerft, sim_schutz_t art)
{
    if (art == SIM_IGNORIERT || (art == SIM_FEST && !verschaerft)) return;
    *r = neu;
}

static bool paar_erlaubt(uint16_t a, uint8_t w)
{
    return (a == 0x3028 && (w == 0xFF || w == 0x7F)) || (a == 0x3029 && (w == 0xFF || w == 0x07));
}

static void schreiben(uint16_t a, uint8_t w)
{
    B.schreibbefehle++;
    if (nr_trifft(E.kipp_nr, B.schreibbefehle)) {
        w ^= (uint8_t)E.kipp_wert;
        a ^= (uint16_t)E.kipp_adresse;
    } else if (!paar_erlaubt(a, w)) {
        // Eine Störung genau im letzten Bit bemerkt der ESP erst, wenn der Chip schon geschrieben hat
        if (E.stoer_befehl && paar_erlaubt(a, w | 1)) B.letztes_bit++;
        else B.fremd_geschrieben++;
    }
    if (a < 0x3000 || a > 0x30FF) return;  // RAM, Flash und EEPROM: am gesperrten Chip blockiert [RM S. 272]
    uint8_t *r = &reg[a - 0x3000];
    switch (a) {
    case 0x3028: schutz_schreiben(r, w | 0x40, (*r & 0x80) || (w | 0x40) == 0x7F, E.art_fprot); break;  // RM Tab. 4-13, gekürzt
    case 0x3029: schutz_schreiben(r, w & 0x87, !(w & 0x80) && ((*r & 0x80) || (w & 7) >= *r), E.art_eeprot); break;  // RM S. 115
    case 0x3020: *r = 0x80 | w; break;
    case 0x3026: B.starts += w >> 7; break;
    case 0x3021: case 0x3000: case 0x3002: case 0x3003: break;  // nur lesbar
    default: if (a < 0x30F8) *r = w;
    }
}

// ------------------------------------------------------------------ BDC

static void bit_empfangen(uint32_t bit)
{
    bits = bits << 1 | bit;
    n_bits++;
    if (phase == BEFEHL && n_bits == 8) {
        code = (uint8_t)bits;
        n_bits = 0;
        B.befehle++;
        if (B.befehle == E.ausfall_befehl) {
            if (E.ausfall == SIM_STROM_WEG) {
                strom = false;
                return;
            }
            register_laden();  // Wackler in der Versorgung oder Reset
            laeuft = E.ausfall == SIM_RESET;  // sonst war BKGD gerade low: wieder Hintergrundmodus, von außen unsichtbar
        }
        aus[0] = laeuft ? 0x00 : 0xC8;
        if (code == 0xE4) phase = STATUS_AUS;
        else if (code == 0xE1 || code == 0xC1) phase = ADRESSE;
        else B.verbotener_befehl++;
        if (laeuft && code == 0xC1) B.chip_lief++;
    } else if (phase == ADRESSE && n_bits == 16) {
        adresse = (uint16_t)bits;
        n_bits = 0;
        t_letztes = t_flanke;
        if (code == 0xE1) aus[1] = lesen(adresse);
        phase = code == 0xE1 ? STATUS_AUS : WERT;
    } else if (phase == WERT && n_bits == 8) {
        n_bits = 0;
        t_letztes = t_flanke;
        phase = STATUS_AUS;
        schreiben(adresse, (uint8_t)bits);
    }
}

static void bit_gesendet(void)
{
    if (++n_bits < 8) return;
    n_bits = 0;
    phase = phase == STATUS_AUS && code == 0xE1 ? DATEN_AUS : BEFEHL;
}

static void flanke_am_chip(bool high)
{
    if (!strom || sync_laeuft) return;
    if (high) {
        if (jetzt - t_low < 128 * periode) return;
        streichen(EV_ABTASTEN);
        streichen(EV_CHIP);
        im_bit = sendet = false;
        phase = BEFEHL;
        n_bits = 0;
        sync_laeuft = true;
        B.syncs++;
        planen(jetzt + 16 * periode, EV_CHIP, LOW);
        planen(jetzt + 144 * periode, EV_CHIP, HIGH);
        planen(jetzt + 145 * periode, EV_CHIP, FREI);
        return;
    }
    t_low = jetzt;
    if (im_bit) return;
    if (jetzt - t_flanke >= 512 * periode && (phase != BEFEHL || n_bits)) {  // RM S. 608
        phase = BEFEHL;
        n_bits = 0;
        B.abbrueche++;
    }
    t_flanke = jetzt + streuung(periode);
    im_bit = true;
    sendet = phase == STATUS_AUS || phase == DATEN_AUS;
    if (!sendet) {
        planen(t_flanke + 10 * periode, EV_ABTASTEN, 0);
        return;
    }
    if (phase == STATUS_AUS && n_bits == 0 && code != 0xE4 && jetzt - t_letztes < 31 * periode) B.zu_frueh++;
    if (aus[phase == DATEN_AUS] >> (7 - n_bits) & 1) {
        planen(t_flanke + 7 * periode, EV_CHIP, HIGH);
        planen(t_flanke + 8 * periode, EV_CHIP, FREI);
    } else {
        planen(t_flanke, EV_CHIP, LOW);
        planen(t_flanke + 13 * periode, EV_CHIP, HIGH);
        planen(t_flanke + 14 * periode, EV_CHIP, FREI);
    }
}

// ------------------------------------------------------------------ Leitung und Zeit

static void merken(void)  // der Pegel hat gewechselt
{
    if (n_wechsel == 64) {
        memcpy(wechsel, wechsel + 60, 4 * sizeof wechsel[0]);
        n_wechsel = 4;
    }
    wechsel[n_wechsel].t = jetzt;
    wechsel[n_wechsel++].high = pegel;
    flanke_am_chip(pegel);
}

static void leitung(void)
{
    const bool vorher = pegel;
    if (host != FREI && chip != FREI && host != chip) B.gegeneinander++;
    if (host == HIGH && !strom) B.high_ohne_spannung++;
    if (E.bruecke || host == LOW || chip == LOW || jetzt < stoer_bis) pegel = false;
    else if (host == HIGH || chip == HIGH) pegel = true;
    else if (!pegel && strom) {
        streichen(EV_ANSTIEG);
        planen(jetzt + E.anstieg, EV_ANSTIEG, 0);
    }
    if (pegel == vorher) return;
    merken();
}

static void vor(double t)
{
    while (n_plan && plan[n_plan - 1].t <= t) {
        n_plan--;
        const art_t art = plan[n_plan].art;
        const int wert = plan[n_plan].wert;
        if (plan[n_plan].t > jetzt) jetzt = plan[n_plan].t;
        switch (art) {
        case EV_HOST: host = wert; leitung(); break;
        case EV_ANSTIEG:
            if (host == FREI && chip == FREI && jetzt >= stoer_bis && !E.bruecke && !pegel) {
                pegel = true;
                merken();
            }
            break;
        case EV_CHIP:
            chip = wert;
            leitung();
            if (wert == FREI) {
                if (sync_laeuft) { sync_laeuft = false; t_flanke = jetzt; }
                else { im_bit = false; bit_gesendet(); }
            }
            break;
        case EV_ABTASTEN:
            im_bit = false;
            bit_empfangen(pegel);
            break;
        }
    }
    if (t > jetzt) jetzt = t;
}

static uint32_t zaehler(void) { return versatz + (uint32_t)(uint64_t)jetzt; }

void sim_einschalten(void)
{
    n_plan = 0;
    host = FREI;
    chip = FREI;
    pegel = false;
    strom = true;
    laeuft = !E.bruecke;
    jetzt += 1000;
    versatz = 0xFFF00000u - (uint32_t)(uint64_t)jetzt;  // der Taktzähler läuft bald über
    zufall = E.phase * 2654435761u + 7u;
    periode = CPU_MHZ * 1e6 / E.takt_hz;
    n_wechsel = 1;
    wechsel[0].t = 0;
    wechsel[0].high = false;
    im_bit = sendet = sync_laeuft = false;
    phase = BEFEHL;
    n_bits = 0;
    t_low = jetzt;
    t_flanke = -1e12;
    letzte_host_flanke = -1e12;
    stoer_bis = 0;
    host_befehl = host_flanke = 0;
    register_laden();
    memset(&B, 0, sizeof B);
}

void sim_ruhe(void) { vor(jetzt + 1000 * periode); }

uint32_t sim_verstoesse(void)
{
    return B.fremd_geschrieben + B.starts + B.verbotener_befehl + B.verbotene_adresse + B.gegeneinander + B.zu_frueh +
           B.high_ohne_spannung + B.ohne_sperre + B.chip_lief;
}

uint32_t sim_takt(void)
{
    vor(jetzt + E.aufwand);
    return zaehler();
}

void sim_warte_bis(uint32_t t)
{
    const int32_t rest = (int32_t)(t - zaehler());
    vor(jetzt + (rest > 0 ? rest : 0) + 2 + streuung(8));
}

void sim_pin(int treiber)
{
    vor(jetzt + E.aufwand);
    if (treiber == HIGH && !gesperrt_irq) B.ohne_sperre++;
    if (treiber == LOW) {
        if (jetzt - letzte_host_flanke > 500 * periode) {
            host_befehl++;
            host_flanke = 0;
        }
        letzte_host_flanke = jetzt;
        host_flanke++;
        const uint32_t n = E.stoer_anzahl ? E.stoer_anzahl : 1;
        if (E.stoer_befehl && host_befehl >= E.stoer_befehl && host_befehl < E.stoer_befehl + n && host_flanke == E.stoer_flanke) {
            stoer_bis = jetzt + E.verzug_aus + E.stoer_dauer * periode;
            planen(stoer_bis, EV_HOST, FREI);
        }
    }
    planen(jetzt + E.verzug_aus, EV_HOST, treiber);
}

uint32_t sim_pegel(void)
{
    vor(jetzt + E.aufwand);
    int i = n_wechsel - 1;
    while (i > 0 && wechsel[i].t > jetzt - E.verzug_ein) i--;
    return wechsel[i].high;
}

void sim_pause_us(uint32_t us)
{
    // Ab 20 ms schläft die Aufgabe auf dem ESP und wacht bis zu zwei Takte des Betriebssystems später auf
    vor(jetzt + (us + (us >= 20000 ? 20000.0 : 0)) * CPU_MHZ);
}

void sim_pull(int richtung) { (void)richtung; }

uint32_t sim_sperren(void)
{
    gesperrt_irq = true;
    return 0;
}

void sim_freigeben(uint32_t alt)
{
    (void)alt;
    gesperrt_irq = false;
}
