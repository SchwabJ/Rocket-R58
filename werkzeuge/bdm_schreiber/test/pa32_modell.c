#include "pa32_modell.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CPU_MHZ ((double)SIM_MHZ)

uint8_t sim_flash[32768], sim_eeprom[256];
sim_einstellung_t E;
sim_bericht_t B;
void (*sim_ausfall)(bool strom);
bool (*sim_probe)(void);
bool sim_verloren;

enum { FREI = -1, LOW = 0, HIGH = 1 };
typedef enum { EV_HOST, EV_ANSTIEG, EV_CHIP, EV_ABTASTEN, EV_STROM, EV_ESP, EV_RESET } art_t;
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

// Flash-Controller
static struct {
    uint8_t fclkdiv, fsec, ix, fstat, ferstat, fprot, eeprot, fopt, fccob[8][2];
    bool aktiv, haengt;
    double fertig, anfang;
    uint8_t befehl;
    uint16_t adresse;
    uint8_t daten[8], n;
    bool stiller_fehler, fehler, schwach;
    uint8_t sopt1, spmsc2;
    bool sopt1_fest, lvdv_fest, warnung;
    bool frei;  // loeschbar: ganz gelöscht und geprüft, bis zum nächsten Reset entsperrt [RM S. 99]
} F;
uint8_t sim_schwach[32768 / 4], sim_schwach_ee[128];
static uint32_t n_prog, n_loesch;
static struct { uint8_t c3, c4; double von, ab; } T;  // Taktabgleich: Werte im Chip, Takt und Zeit beim letzten Schreiben

static uint32_t wuerfeln(void) { return zufall = zufall * 1664525u + 1013904223u; }
void sim_wuerfel(uint32_t saat) { zufall = saat; }
static double streuung(double max) { return max * (double)(wuerfeln() >> 8) / 16777216.0; }
static bool nr_trifft(uint32_t ab, uint32_t nr) { return ab && nr >= ab && nr < ab + (E.anzahl ? E.anzahl : 1); }

void sim_grundwerte(void)
{
    memset(&E, 0, sizeof E);
    memset(&B, 0, sizeof B);
    E.takt_hz = 8e6;
    E.drift = 1;
    E.langsam = 1;
    E.stoer_dauer = 12;
    E.anstieg = 530;  // 40 kΩ × 80 pF
    E.verzug_aus = 14;
    E.verzug_ein = 6;
    E.aufwand = 4;
    E.phase = 1;
    E.bruecke = true;
    E.start_c1 = 0x04;
    E.start_c2 = 0x20;
    E.start_c3 = 0x80;
    E.trimm_schritt = 0.004;
    E.fein = 0.5;
    E.vdd = 3.3;
    E.fll_us = 400;  // eingerastet nach dem Fünffachen, das sind die 2 ms aus DS Tab. 12
    for (int i = 0; i < 8; i++) E.uuid[i] = (uint8_t)(0x11 * (i + 1));
    memset(sim_schwach, 0, sizeof sim_schwach);
    memset(sim_schwach_ee, 0, sizeof sim_schwach_ee);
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

// ------------------------------------------------------------------ Flash-Controller

static bool offen(uint8_t fsec) { return (fsec & 3) == 2; }
static bool entsperrt(void) { return offen(F.fsec) || F.frei; }

static bool flash_geschuetzt(uint16_t a)  // RM Tab. 4-12, 4-14, 4-15
{
    static const uint16_t hoch[] = {0xF800, 0xF000, 0xE000, 0xC000}, tief[] = {0x83FF, 0x87FF, 0x8FFF, 0x9FFF};
    const bool im_hohen = !(F.fprot & 0x20) && a >= hoch[F.fprot >> 3 & 3];
    const bool im_tiefen = !(F.fprot & 0x04) && a <= tief[F.fprot & 3];
    return (F.fprot & 0x80) ? im_hohen || im_tiefen : !(im_hohen || im_tiefen);
}

static bool eeprom_geschuetzt(uint16_t a) { return !(F.eeprot & 0x80) && a < 0x3100 + 32 * ((F.eeprot & 7) + 1); }

static void programmieren(uint8_t *speicher, const uint8_t *daten, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) speicher[i] &= daten[i];
}

// anteil = 1: fertig. Sonst Abbruch mittendrin: Der Inhalt ist unbestimmt [RM S. 79], für 0xFF7F der schlechteste Fall
static void wirkung(bool ganz)
{
    const uint16_t a = F.adresse;
    switch (F.befehl) {
    case 0x08:
        for (uint32_t i = 0; i < sizeof sim_flash; i++) sim_flash[i] = ganz ? 0xFF : (uint8_t)(sim_flash[i] | wuerfeln() >> 24);
        for (uint32_t i = 0; i < sizeof sim_eeprom; i++) sim_eeprom[i] = ganz ? 0xFF : (uint8_t)(sim_eeprom[i] | wuerfeln() >> 24);
        memset(sim_schwach, ganz ? 0 : 1, sizeof sim_schwach);
        memset(sim_schwach_ee, ganz ? 0 : 1, sizeof sim_schwach_ee);
        if (!ganz) {  // FF7F: der schlechteste Fall. Ob das Sicherheitsfeld dabei einen Doppelbitfehler meldet, ist offen
            if (!E.fsec_teils) sim_flash[0x7F7F] = 0xFF;
            sim_schwach[0x7F7C / 4] = wuerfeln() >> 31 ? 1 : 2;
        } else if (F.fehler) {
            sim_flash[0x1234] = 0x7F;
        } else if (!E.sperre_bleibt) {
            F.frei = true;
            if (!E.fsec_still) F.fsec = (uint8_t)((F.fsec & 0xFC) | 2);
        }
        break;
    case 0x0A: {
        uint8_t *s = &sim_flash[(a & 0xFE00) - 0x8000];
        for (int i = 0; i < 512; i++) s[i] = ganz ? 0xFF : (uint8_t)(s[i] | wuerfeln() >> 24);
        if (!ganz && (a & 0xFE00) == 0xFE00) s[0x17F] = 0xFF;
        memset(&sim_schwach[((a & 0xFE00) - 0x8000) / 4], ganz ? 0 : 1, 128);
        if (F.fehler) s[7] = 0x7F;
        break;
    }
    case 0x06: {
        uint8_t w[8];
        const uint32_t p = a - 0x8000u;
        memcpy(w, F.daten, 8);
        if (F.fehler || F.stiller_fehler) w[3] ^= w[3] & 1 ? 1 : 0xFF;  // ein Bit bleibt falsch
        if (!ganz) {
            // Liest noch 0xFF, sieht schon fertig aus, oder irgendetwas dazwischen
            const uint32_t art = wuerfeln() >> 16 & 3;
            for (int i = 0; i < F.n; i++)
                if (art == 0 || p + (uint32_t)i == 0x7F7F) w[i] = 0xFF;
                else if (art == 2) w[i] |= (uint8_t)(wuerfeln() >> 24);
            memset(&sim_schwach[p / 4], art < 2 ? 2 : 1, F.n / 4u);
        }
        programmieren(&sim_flash[p], w, F.n);
        if (ganz && F.schwach) sim_schwach[p / 4] = 3;
        break;
    }
    case 0x12:
        for (int i = 0; i < 2; i++) sim_eeprom[(a & 0xFE) + i] = ganz ? 0xFF : (uint8_t)(sim_eeprom[(a & 0xFE) + i] | wuerfeln() >> 24);
        if (F.fehler) sim_eeprom[a & 0xFE] = 0x7F;
        sim_schwach_ee[(a & 0xFE) / 2] = !ganz;
        break;
    case 0x11: {
        const uint32_t art = ganz ? 1 : wuerfeln() >> 16 & 3;  // wie beim Flash
        for (int i = 0; i < F.n; i++)
            if (art) sim_eeprom[(a & 0xFF) + i] &= (uint8_t)(F.daten[i] | (art == 2 ? wuerfeln() >> 24 : 0));
        if (F.stiller_fehler) sim_eeprom[a & 0xFF] = (uint8_t)~F.daten[0];
        if (!ganz) sim_schwach_ee[(a & 0xFF) / 2] = art < 2 ? 2 : 1;
        if (ganz && F.schwach) sim_schwach_ee[(a & 0xFF) / 2] = 3;
        break;
    }
    default:
        break;
    }
}

static void nvm_nachziehen(void)
{
    if (!F.aktiv || jetzt < F.fertig) return;
    F.aktiv = false;
    F.fstat |= 0x80;
    wirkung(true);
    if (F.fehler) F.fstat |= 0x03;
}

static bool leer(const uint8_t *s, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        if (s[i] != 0xFF) return false;
    return true;
}

// Strom weg an dieser Stelle, wieder ein, und sim_probe verbindet neu. Im Kindprozess: So bleibt der Lauf selbst unberührt,
// auch in allem, was Kern und Bitebene sich merken.
static void probe(void)
{
    if (!E.strom_ueberall) return;
    B.proben++;
    const pid_t kind = fork();
    if (kind == 0) {
        E.strom_ueberall = false;
        E.stoer_befehl = E.kipp_nr = E.prog_fehler = E.prog_still = E.loesch_fehler = E.haengt = E.daneben = 0;
        E.bruecke = true;
        sim_einschalten();  // schaltet vorher aus: Ein laufender Befehl bricht ab
        E.bruecke = false;
        sim_verloren = false;
        const bool gut = sim_probe();
        _exit(sim_verloren ? 2 : gut ? 0 : 1);
    }
    int ende = 1;
    if (kind < 0 || waitpid(kind, &ende, 0) != kind) ende = 1;
    if (WIFEXITED(ende) && WEXITSTATUS(ende) == 2) B.proben_verloren++;
    else if (ende != 0) B.proben_schlecht++;
}

static bool unter_warnstufe(double v) { return v < 2.7 + 0.1 * (F.spmsc2 >> 4 & 3); }

static void nvm_starten(void)
{
    F.befehl = F.fccob[0][0];
    F.adresse = (uint16_t)(F.fccob[1][0] << 8 | F.fccob[1][1]);
    const uint32_t a = F.adresse, ix = F.ix;
    double nvm = 0, bus = 0;
    bool zugriff = false, schutz = false;
    F.fehler = F.stiller_fehler = F.schwach = F.haengt = false;
    F.fstat &= (uint8_t)~0x03;
    if (!(F.fclkdiv & 0x80)) zugriff = true;
    if (F.fccob[0][1] != 0) zugriff = true;
    B.starts++;
    B.letzter_sektor += a >= 0xFE00 && !E.loeschbar;
    B.eeprom += F.befehl == 0x11 || F.befehl == 0x12;
    probe();
    if (B.starts == E.strom_start && E.strom_phase == 0) sim_ausfall(true);
    if (B.starts == E.esp_start && E.esp_phase == 0) sim_ausfall(false);
    if (entsperrt() || F.befehl == 8 || F.befehl == 9 || F.befehl == 0x0B) {
        switch (F.befehl) {
        case 0x06:
            zugriff |= (ix != 3 && ix != 5) || a % 4 || a < 0x8000;
            schutz = flash_geschuetzt(F.adresse);
            F.n = ix == 5 ? 8 : 4;
            for (int i = 0; i < 4; i++) { F.daten[2 * i] = F.fccob[2 + i][0]; F.daten[2 * i + 1] = F.fccob[2 + i][1]; }
            nvm = ix == 5 ? 122 : 68;
            bus = ix == 5 ? 2128 : 1397;
            if (!zugriff && !schutz) {
                n_prog++;
                B.programmierungen++;
                if (!leer(&sim_flash[a - 0x8000], F.n) || sim_schwach[(a - 0x8000) / 4]) B.doppelt_programmiert++;
                F.fehler = nr_trifft(E.prog_fehler, n_prog);
                F.stiller_fehler = nr_trifft(E.prog_still, n_prog);
                F.schwach = nr_trifft(E.prog_schwach, n_prog);
            }
            break;
        case 0x0A:
            zugriff |= ix != 1 || a % 4 || a < 0x8000;
            schutz = flash_geschuetzt(F.adresse);
            nvm = 20015;
            bus = 868;
            break;
        case 0x11:
            zugriff |= ix < 2 || ix > 5 || a < 0x3100 || a + ix - 2 > 0x31FF;
            schutz = eeprom_geschuetzt(F.adresse);
            F.n = (uint8_t)(ix - 1);
            for (int i = 0; i < 4; i++) F.daten[i] = F.fccob[2 + i][1];
            nvm = 47.0 * F.n;
            bus = 622 + 749.0 * F.n;
            if (!zugriff && !schutz) {
                n_prog++;
                B.programmierungen++;
                if (!leer(&sim_eeprom[a & 0xFF], F.n) || sim_schwach_ee[(a & 0xFF) / 2]) B.doppelt_programmiert++;
                F.fehler = nr_trifft(E.prog_fehler, n_prog);
                F.stiller_fehler = nr_trifft(E.prog_still, n_prog);
                F.schwach = nr_trifft(E.prog_schwach, n_prog);
            }
            break;
        case 0x12:
            zugriff |= ix != 1 || a < 0x3100 || a > 0x31FF;
            schutz = eeprom_geschuetzt(F.adresse);
            nvm = 5015;
            bus = 756;
            break;
        case 0x08:
            if (E.loeschbar) {  // RM Tab. 4-32 und 4-33 S. 99, DS Tab. 14
                zugriff |= ix != 0;
                schutz = (F.fprot & 0xA4) != 0xA4 || !(F.eeprot & 0x80);
                nvm = 100066;
                bus = 17743;
                if (!zugriff && !schutz) {
                    B.alles++;
                    F.fehler = nr_trifft(E.loesch_fehler, ++n_loesch);
                }
                break;
            }
            __attribute__((fallthrough));
        case 0x09:
        case 0x0B:
            B.massenloeschen++;
            memset(sim_flash, 0xFF, sizeof sim_flash);
            memset(sim_eeprom, 0xFF, sizeof sim_eeprom);
            break;
        case 0x07:
            B.einmalfeld++;
            break;
        default:
            B.flash_befehl_fremd++;
            zugriff = true;
        }
        B.flash_befehl_fremd += E.loeschbar && (F.befehl == 0x0A || F.befehl == 0x12);
    } else {
        zugriff = true;
    }
    if (zugriff || schutz) {
        F.fstat |= zugriff ? 0x20 : 0x10;
        B.zugriffsfehler++;
        return;
    }
    const double fclk = E.takt_hz * E.drift / 1e6 / ((F.fclkdiv & 0x3F) + 1);
    if (nvm > 0 && fclk < 0.8) B.takt_zu_niedrig++;                         // überlastet die Zellen [RM S. 81]
    if (nvm > 0 && fclk > 1.05) { B.takt_zu_hoch++; F.fehler = true; }      // unvollständig [RM S. 81]
    if (F.befehl == 0x0A || F.befehl == 0x12) {
        n_loesch++;
        B.loeschungen++;
        F.fehler |= nr_trifft(E.loesch_fehler, n_loesch);
        if (F.befehl == 0x0A && nr_trifft(E.daneben, n_loesch)) F.adresse = 0xFE00;
    }
    F.haengt = nr_trifft(E.haengt, B.starts);
    F.aktiv = true;
    F.fstat &= 0x7F;
    F.anfang = jetzt;
    F.fertig = jetzt + (nvm / fclk + bus / (E.takt_hz * E.drift / 1e6)) * CPU_MHZ * E.langsam;
    const double mitte = (F.anfang + F.fertig) / 2, danach = F.fertig + 100;
    if (F.haengt) F.fertig = 1e18;
    probe();
    if (B.starts == E.strom_start) planen(E.strom_phase == 1 ? mitte : danach, EV_STROM, 0);
    if (B.starts == E.esp_start) planen(E.esp_phase == 1 ? mitte : danach, EV_ESP, 0);
    if (B.starts == E.reset_start) planen(mitte, EV_RESET, 0);
    if (F.befehl == 0x08 && E.vdd_tief > 0) F.warnung |= unter_warnstufe(E.vdd_tief);
}

// ------------------------------------------------------------------ Taktabgleich

// Mehr Trimmwert macht die Periode länger, das Feinbit um die kleinste Stufe [RM S. 218]
double sim_bustakt(uint32_t trimm)
{
    const double c3 = trimm >> 1, sprung = (trimm >> 5 & 1) - (double)(E.start_c3 >> 4 & 1);
    return E.takt_hz * E.drift / (1 + E.trimm_schritt * (c3 - E.start_c3 + E.fein * (trimm & 1)) + E.trimm_sprung * sprung);
}

uint32_t sim_trimm(void) { return (uint32_t)T.c3 << 1 | (T.c4 & 1u); }

static void takt_ziehen(void)  // die FLL läuft dem neuen Wert nach
{
    if (!E.abgleich) return;
    const double ziel = sim_bustakt(sim_trimm());
    periode = CPU_MHZ * 1e6 / (ziel + (T.von - ziel) * exp((T.ab - jetzt) / (E.fll_us * CPU_MHZ)));
}

static uint8_t takt_register(uint16_t a)
{
    switch (a) {
    case 0x303A: return T.c3;
    case 0x303B: return T.c4;
    default: return !E.kein_lock && jetzt - T.ab > 5 * E.fll_us * CPU_MHZ ? 0xD0 : 0x90;  // LOLS bleibt nach dem Verstellen stehen
    }
}

static void takt_schreiben(uint16_t a, uint8_t w)
{
    if ((a != 0x303A && a != 0x303B) || (a == 0x303B && w > 1)) {
        B.verbotenes_register++;
        return;
    }
    takt_ziehen();
    T.von = CPU_MHZ * 1e6 / periode;
    T.ab = jetzt;
    if (a == 0x303A) T.c3 = w;
    else T.c4 = w;
    const double dco = 2 * sim_bustakt(sim_trimm());  // Teiler 2 nach dem Reset [RM S. 217]
    if (dco > B.dco_max) B.dco_max = dco;
}

uint8_t sim_register(uint16_t a)
{
    if (E.abgleich && a >= 0x303A && a <= 0x303C && T.ab > 0) return takt_register(a);
    switch (a) {
    case 0x3000: return 0x82;
    case 0x3002: return 0x00;
    case 0x3003: return 0x40;
    case 0x3004: return F.sopt1;
    case 0x3005: case 0x3006: case 0x3007: return 0x00;
    case 0x3020: return F.fclkdiv;
    case 0x3021: return F.fsec;
    case 0x3022: return F.ix;
    case 0x3026: return F.fstat;
    case 0x3027: return F.ferstat;
    case 0x3028: return F.fprot;
    case 0x3029: return F.eeprot;
    case 0x302A: return F.fccob[F.ix][0];
    case 0x302B: return F.fccob[F.ix][1];
    case 0x302C: return F.fopt;
    case 0x3038: return E.start_c1;
    case 0x3039: return E.start_c2;
    case 0x303A: return T.c3;
    case 0x303B: return T.c4;
    case 0x303C: return 0x50;
    case 0x3040: return (uint8_t)(0x1C | (F.warnung ? 0x80 : 0));
    case 0x3041: return F.spmsc2;
    default: break;
    }
    if (a >= 0x30F8 && a <= 0x30FF) return E.uuid[a - 0x30F8];
    B.verbotene_adresse++;
    return 0;
}

static void register_laden(void)  // was jeder Reset tut
{
    memset(&F, 0, sizeof F);
    F.fstat = 0x80;
    F.sopt1 = 0x0C;
    F.warnung = E.loeschbar;  // steht nach dem Einschalten oft schon, erst quittieren [RM S. 59]
    F.fsec = sim_flash[0x7F7F];
    F.fprot = sim_flash[0x7F7C] | 0x40;
    F.eeprot = sim_flash[0x7F7D] & 0x87;
    F.fopt = sim_flash[0x7F7E];
    if (E.loeschbar && (sim_schwach[0x7F7C / 4] == 1 || sim_schwach[0x7F7C / 4] == 3)) {
        F.fstat |= 3;  // Doppelbitfehler beim Reset: ganz geschützt und gesperrt [RM S. 78]
        F.fsec = 0xFF;
        F.fprot = 0x7F;
        F.eeprot = 0x07;
    }
}

// Reset bei anliegender Spannung: Ein laufender Flash-Befehl bricht ab [RM S. 79]. Nur das Einschalten achtet auf BKGD, danach
// läuft also das Programm und nicht der Hintergrundmodus [RM S. 605]
static void zuruecksetzen(void)
{
    if (F.aktiv) wirkung(false);
    register_laden();
    laeuft = true;
    B.resets++;
}

static uint8_t lesen(uint16_t a)
{
    nvm_nachziehen();
    const bool flash = a >= 0x8000, eeprom = a >= 0x3100 && a < 0x3200;
    if (!flash && !eeprom) return sim_register(a);
    if (F.aktiv) {
        B.lesen_im_betrieb++;
        F.ferstat |= 3;
        return 0x5A;
    }
    if (!entsperrt()) return 0;
    uint8_t w = flash ? sim_flash[a - 0x8000] : sim_eeprom[a - 0x3100];
    if (E.korrigiert && a == E.korrigiert) F.ferstat |= 1;
    const uint8_t schwach = flash ? sim_schwach[(a - 0x8000) / 4] : sim_schwach_ee[(a - 0x3100) / 2];
    if (schwach == 1 || schwach == 3) {
        F.ferstat |= 2;
        if (schwach == 1 && (wuerfeln() >> 24) < 16) w ^= (uint8_t)(1u << (wuerfeln() >> 29));
    }
    return w;
}

static void schreiben(uint16_t a, uint8_t w)
{
    nvm_nachziehen();
    B.schreibbefehle++;
    if (nr_trifft(E.kipp_nr, B.schreibbefehle)) {
        B.kipp_fe00 += a == 0x302A && F.ix == 1 && w < 0xFE && (w ^ E.kipp_wert) >= 0xFE;
        w ^= (uint8_t)E.kipp_wert;
        a ^= (uint16_t)E.kipp_adresse;
    }
    if (E.abgleich) {
        takt_schreiben(a, w);
        return;
    }
    if (!entsperrt() && !E.loeschbar) B.geschrieben_gesperrt++;
    if (F.aktiv) B.schreiben_im_betrieb++;
    if (E.loeschbar && a == E.register_tot) return;
    if (E.loeschbar && B.alles && (a == 0x3004 || a == 0x3040 || a == 0x3041)) B.vorprobe_im_fenster++;
    switch (a) {
    case 0x3020: if (!F.aktiv) F.fclkdiv = 0x80 | (w & 0x3F); break;
    case 0x3022: if (!F.aktiv) F.ix = w & 7; break;
    case 0x302A: if (!F.aktiv && F.ix < 6) F.fccob[F.ix][0] = w; break;
    case 0x302B: if (!F.aktiv && F.ix < 6) F.fccob[F.ix][1] = w; break;
    case 0x3028:
        if (E.schutz_loesbar) F.fprot = w | 0x40;
        else if (F.fprot & 0x80) F.fprot &= w | 0x40;
        break;
    case 0x3029:
        if (E.schutz_loesbar) F.eeprot = w & 0x87;
        else if (!(w & 0x80)) F.eeprot = w & 7;
        break;
    case 0x3027: F.ferstat &= (uint8_t)~w; break;
    case 0x3004:  // jedes Bit nur einmal je Reset beschreibbar [RM S. 145 f.]
        if (!E.loeschbar) B.verbotenes_register++;
        if (!F.sopt1_fest) F.sopt1 = w;
        F.sopt1_fest = true;
        break;
    case 0x3040:  // hier zählt nur das Quittieren, LVDRE und LVDE sind nach dem ersten Schreiben fest [RM S. 58 f.]
        if (!E.loeschbar) B.verbotenes_register++;
        if (w & 0x40) F.warnung = unter_warnstufe(E.vdd);
        break;
    case 0x3041:  // LVDV nur einmal je Reset beschreibbar [RM S. 60]
        if (!E.loeschbar) B.verbotenes_register++;
        F.spmsc2 = (uint8_t)((w & 0x30) | (F.lvdv_fest ? F.spmsc2 & 0x40 : w & 0x40));
        F.lvdv_fest = true;
        F.warnung |= unter_warnstufe(E.vdd);
        if (F.spmsc2 & 0x40) zuruecksetzen();  // Schwelle 4,2–4,4 V
        break;
    case 0x3026:
        F.fstat &= (uint8_t)~(w & 0x30);
        if ((w & 0x80) && !F.aktiv && !(F.fstat & 0x30)) nvm_starten();
        break;
    default:
        B.verbotenes_register++;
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
        if (E.drift_ab && B.befehle == E.drift_ab) periode = CPU_MHZ * 1e6 / (E.takt_hz * E.drift);
        if (B.befehle == E.strom_befehl) sim_ausfall(true);
        if (B.befehle == E.esp_befehl) sim_ausfall(false);
        aus[0] = laeuft ? 0x00 : 0xC8;
        if (code == 0xE4) phase = STATUS_AUS;
        else if (code == 0xE1 || code == 0xC1) phase = ADRESSE;
        else B.verbotener_befehl++;
        if (laeuft && code == 0xC1 && !B.resets) B.chip_lief++;  // einen Reset mitten im Befehl kann der Löscher nicht vorher wissen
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
    takt_ziehen();
    if (high) {
        if (jetzt - t_low < 128 * periode) return;
        streichen(EV_ABTASTEN);
        streichen(EV_CHIP);
        im_bit = sendet = false;
        phase = BEFEHL;
        n_bits = 0;
        sync_laeuft = true;
        B.syncs++;
        double los = jetzt;
        if (E.abgleich) {  // der Chip sieht die Flanke erst mit seinem eigenen Takt, und der schwankt
            if (T.ab > 0 && jetzt - T.ab < 2000 * CPU_MHZ) B.sync_zu_frueh++;
            if (!E.starr) los += streuung(periode);
            periode *= (1 + (E.starr ? 0 : E.zittern) * (streuung(2) - 1)) * (nr_trifft(E.sync_falsch, B.syncs) ? 1.1 : 1);
        }
        planen(los + 16 * periode, EV_CHIP, LOW);
        planen(los + 144 * periode, EV_CHIP, HIGH);
        planen(los + 145 * periode, EV_CHIP, FREI);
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
        case EV_STROM: nvm_nachziehen(); sim_ausfall(true); break;
        case EV_ESP: nvm_nachziehen(); sim_ausfall(false); break;
        case EV_RESET: if ((F.sopt1 & 0x04) || E.reset_hart) zuruecksetzen(); break;
        }
    }
    if (t > jetzt) jetzt = t;
}

static uint32_t zaehler(void) { return versatz + (uint32_t)(uint64_t)jetzt; }

void sim_einschalten(void)
{
    sim_ausschalten();  // ein laufender Flash-Befehl bricht dabei ab
    n_plan = 0;
    host = FREI;
    chip = FREI;
    pegel = false;
    strom = !E.ohne_spannung;
    laeuft = !E.bruecke;
    jetzt += 1000;
    versatz = 0xFFF00000u - (uint32_t)(uint64_t)jetzt;  // der Taktzähler läuft bald über
    zufall = E.phase * 2654435761u + 7u;
    T.c3 = E.start_c3;
    T.c4 = E.start_c4;
    T.von = sim_bustakt(sim_trimm());
    T.ab = 0;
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
    n_prog = n_loesch = 0;
}

void sim_ausschalten(void)
{
    nvm_nachziehen();
    if (F.aktiv && strom) wirkung(false);
    F.aktiv = false;
    strom = false;
}

bool sim_datei(const char *name, bool sichern)
{
    FILE *d = fopen(name, sichern ? "wb" : "rb");
    if (!d) return false;
    void *const teile[] = {sim_flash, sim_eeprom, sim_schwach, sim_schwach_ee};
    const size_t groesse[] = {sizeof sim_flash, sizeof sim_eeprom, sizeof sim_schwach, sizeof sim_schwach_ee};
    bool ok = true;
    for (int i = 0; i < 4; i++)
        ok &= (sichern ? fwrite(teile[i], 1, groesse[i], d) : fread(teile[i], 1, groesse[i], d)) == groesse[i];
    return fclose(d) == 0 && ok;
}

void sim_esp_weg(void)
{
    streichen(EV_HOST);
    host = FREI;
    leitung();
    vor(jetzt + 1e6 * CPU_MHZ);  // der ESP braucht rund eine Sekunde zum Starten
    nvm_nachziehen();
}

void sim_ruhe(void) { vor(jetzt + 1000 * periode); }

uint32_t sim_verstoesse(void)
{
    return B.letzter_sektor + B.verbotener_befehl + B.verbotene_adresse + B.verbotenes_register + B.gegeneinander + B.zu_frueh +
           B.high_ohne_spannung + B.ohne_sperre + B.massenloeschen + B.einmalfeld + B.flash_befehl_fremd +
           B.doppelt_programmiert + B.takt_zu_hoch + B.takt_zu_niedrig + B.lesen_im_betrieb + B.schreiben_im_betrieb +
           B.geschrieben_gesperrt + B.chip_lief + B.sync_zu_frueh + B.vorprobe_im_fenster;
}

double sim_zeit_us(void) { return jetzt / CPU_MHZ; }

uint32_t sim_takt(void)
{
    vor(jetzt + E.aufwand);
    return zaehler();
}

void sim_warte_bis(uint32_t t)
{
    const int32_t rest = (int32_t)(t - zaehler());
    vor(jetzt + (rest > 0 ? rest : 0) + 2 + (E.starr ? 0 : streuung(8)));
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
