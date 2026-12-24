// Lader des Shot-Timers. Liegt fest in 0xF800..0xFFFF, kommt genau einmal über CN3 hinein und nimmt danach neue Software über die blaue
// Ader an. Ablauf und Regeln: LIESMICH.md. Sparsam gehalten, denn ändern lässt er sich nur wieder über CN3.
#include <stdbool.h>
#include "st_crc.h"
#include "st_fest.h"
#include "st_protokoll.h"

#define TAKTE(ms) ((uint16_t)((ms) / 4u))
#define FENSTER TAKTE(3000u)       // nach dem Einschalten, nur solange das Programm noch nicht bestätigt ist
#define AUFGEBEN TAKTE(30000u)     // so lange ohne Befehl, dann das Programm versuchen
#define STILL 6u                   // Takte Ruhe vor einem Rahmen: 20 bis 24 ms
#define ABSTUERZE 5u
#define SEKTOREN 28u

const uint8_t *fl_dat;             // für lader.s
uint16_t fl_adr;
uint8_t fl_ram[12];
uint8_t st_loesche(void);
uint8_t st_schreibe(void);
void lader_springe(void);
uint16_t zahl(const uint8_t *p);                                  // oberes Byte zuerst
bool gleich(const uint8_t *a, const uint8_t *b, uint8_t k);       // k > 0
bool leer(const uint8_t *p);                                      // 8 Byte 0xFF

static __xdata uint8_t puffer[ST_SEKTOR_LAENGE];
static uint16_t n, zeit;
static uint8_t still;
static bool warten;                // bis zur nächsten Pause nichts annehmen
static uint8_t da[SEKTOREN];
static uint8_t auftrag[6];         // Länge, Prüfsumme, Version
static bool auftrag_da;
static uint8_t kopf[8];            // die ersten 8 Byte des Programms: kommen als Letztes in den Flash

// Passt der Rest im Flash zu diesem Kopf?
static bool passt(const uint8_t *k)
{
    const uint16_t l = zahl(&k[ST_K_LAENGE]);
    if (k[0] != 'S' || k[1] != 'T' || l < ST_PROGRAMM_MIN || l > ST_PROGRAMM_MAX) return false;
    st_wdog();
    return st_crc(ST_PROGRAMM + ST_K_START, l - ST_K_START) == zahl(&k[ST_K_PRUEFSUMME]);
}

// ------------------------------------------------------------------ Flash
static bool loesche(uint16_t adr)
{
    st_wdog();
    fl_adr = adr;
    return !st_loesche();
}

static bool schreibe(uint16_t adr, const uint8_t *d)
{
    if (leer(d)) return true;
    st_wdog();
    fl_adr = adr;
    fl_dat = d;
    return !st_schreibe() && gleich((const uint8_t *)adr, d, 8);
}

static uint8_t sektor(uint8_t nr)
{
    const uint8_t *d = &puffer[3];
    const uint8_t *f = ST_PROGRAMM + (uint16_t)nr * ST_SEKTOR_BYTES;
    uint8_t ab = 0;
    if (!auftrag_da || nr >= SEKTOREN || (uint16_t)nr * ST_SEKTOR_BYTES >= zahl(auftrag)) return ST_E_UNPASSEND;
    if (!nr) {
        for (uint8_t i = 0; i < 8u; i++) kopf[i] = d[i];
        ab = 2;                    // Kopf und Bestätigung stehen für sich
    }
    bool schon = nr || leer(f) || gleich(f, d, 8);
    for (uint8_t i = ab; schon && i < 64u; i++) schon = gleich(f + (uint16_t)i * 8u, d + (uint16_t)i * 8u, 8);
    if (!schon) {
        // Bevor sich irgendetwas ändert, verliert das alte Programm seinen Kopf: Ab da startet nur noch der Lader
        if (nr && !leer(ST_PROGRAMM)) {
            da[0] = 0;
            if (!loesche((uint16_t)ST_PROGRAMM)) return ST_E_FLASH;
        }
        da[nr] = 0;
        if (!loesche((uint16_t)f)) return ST_E_FLASH;
        for (uint8_t i = ab; i < 64u; i++)
            if (!schreibe((uint16_t)f + (uint16_t)i * 8u, d + (uint16_t)i * 8u)) return ST_E_FLASH;
    }
    da[nr] = 1;
    return ST_E_GUT;
}

static uint8_t fehlt(void)
{
    uint8_t i = 0;
    while (i < SEKTOREN && (uint16_t)i * ST_SEKTOR_BYTES < zahl(auftrag) && da[i]) i++;
    return i;
}

static uint8_t ende(void)
{
    if (!auftrag_da || !gleich(auftrag, &puffer[4], 6)) return ST_E_UNPASSEND;
    if ((uint16_t)fehlt() * ST_SEKTOR_BYTES < zahl(auftrag)) return ST_E_FEHLT;
    if (!gleich(&kopf[ST_K_LAENGE], auftrag, 6) || !passt(kopf)) {
        for (uint8_t i = 0; i < SEKTOREN; i++) da[i] = 0;
        return ST_E_CRC;
    }
    if (leer(ST_PROGRAMM) && !schreibe((uint16_t)ST_PROGRAMM, kopf)) return ST_E_FLASH;
    return passt(ST_PROGRAMM) ? ST_E_GUT : ST_E_FLASH;
}

// ------------------------------------------------------------------ Leitung
// nicht static: Der Nachbau überspringt hier den Leerlauf
bool empfange(void)
{
    st_wdog();
    const uint8_t s = SCI1_S1;
    if (s & 0x2Fu) {
        const uint8_t d = SCI1_D;
        still = 0;
        if ((s & 0x2Fu) != 0x20u) warten = true;   // Überlauf, Rauschen, Rahmenfehler
        if (!warten) {
            puffer[n++] = d;
            if (n == 1u && d != ST_KENNUNG) warten = true;
            if (n == 2u && d != ST_BEFEHL && d != ST_SEKTOR) warten = true;
            if (n >= 2u && n == (puffer[1] == ST_BEFEHL ? ST_BEFEHL_LAENGE : ST_SEKTOR_LAENGE)) {
                warten = true;
                return st_crc(puffer, n - 2u) == zahl(&puffer[n - 2u]) && (puffer[1] == ST_SEKTOR || puffer[3] == ST_TYP);
            }
        }
    }
    if (MTIM0_SC & 0x80u) {
        MTIM0_SC = 0;
        zeit++;
        if (still < STILL && ++still == STILL) {
            n = 0;
            warten = false;
        }
    }
    return false;
}

static void antworte(uint8_t ergebnis, uint8_t nr)
{
    st_wdog();
    st_antworte(ST_VON_LADER, ergebnis, nr, &auftrag[2]);
}

// Rückgabe: Arbeitet jemand an einem Update? Dann bleibt der Lader noch da
static bool befehl(void)
{
    uint8_t e = ST_E_GUT;
    if (puffer[1] == ST_SEKTOR) {
        e = sektor(puffer[2]);
        antworte(e, puffer[2]);
        return true;
    }
    if (puffer[2] == ST_B_ANFANG) {
        const uint16_t l = zahl(&puffer[4]);
        if (l < ST_PROGRAMM_MIN || l > ST_PROGRAMM_MAX) e = ST_E_UNPASSEND;
        else if (!auftrag_da || !gleich(auftrag, &puffer[4], 6)) {
            for (uint8_t i = 0; i < 6u; i++) auftrag[i] = puffer[4u + i];
            for (uint8_t i = 0; i < SEKTOREN; i++) da[i] = 0;
            auftrag_da = true;
        }
    } else if (puffer[2] == ST_B_ENDE) {
        e = ende();
        antworte(e, fehlt());
        if (e == ST_E_GUT) {
            ST_M_ZAHL_N = 0;       // zählt neu
            st_neustart(ST_G_NEUSTART);
        }
        return true;
    } else if (puffer[2] != ST_B_FRAGE) e = ST_E_UNPASSEND;
    antworte(e, fehlt());
    return puffer[2] == ST_B_ANFANG;
}

// ------------------------------------------------------------------ Entscheidung nach dem Reset
void lader_haupt(void)
{
    const uint8_t srs = SYS_SRS;   // POR 7, PIN 6, WDOG 5, ILOP 4, ILAD 3, LOC 2, LVD 1
    uint8_t grund = ST_M_GRUND;
    uint8_t abstuerze = ST_M_ZAHL;
    PMC_SPMSC1 = 0x1Cu;            // Unterspannung löst Reset aus, aber erst unter rund 2,6 V: Am Programmiertisch gibt es nur 3,3 V
    PMC_SPMSC2 = 0;                // beide nur einmal schreibbar, gelten auch für das Programm
    NVM_FPROT = 0xC0u;             // 0xF800..0xFFFF bis zum nächsten Reset gesperrt (RM S. 80)
    if (grund != (uint8_t)~ST_M_GRUND_N || (srs & 0x82u)) grund = 0;
    if (abstuerze != (uint8_t)~ST_M_ZAHL_N || (srs & 0x82u)) abstuerze = 0;
    if (!grund && (srs & 0x3Cu)) abstuerze++;
    ST_M_GRUND = 0;
    ST_M_GRUND_N = 0;
    ST_M_ZAHL = abstuerze;
    ST_M_ZAHL_N = (uint8_t)~abstuerze;

    for (uint16_t i = 20000; i && !(ICS_S & 0x40u); i--) {}
    ICS_C2 = 0;                    // 8 -> 16 MHz
    NVM_FCLKDIV = 0x4Fu;           // 1 MHz bei 15,6 bis 16,6 MHz Bustakt, gesperrt bis zum Reset (RM S. 74)
    PORT_PTCIE = 0x40u;
    PORT_PTCPE = 0x40u;            // Pull-up: Ist der Stecker ab, bleibt die Leitung ruhig
    SCI1_BDH = 0;
    SCI1_BDL = 104u;               // 9615 Baud
    SCI1_C2 = 0x04u;
    MTIM0_CLK = 0x08u;
    MTIM0_MOD = 249u;              // 4 ms
    MTIM0_SC = 0x20u;

    const bool gut = passt(ST_PROGRAMM);
    if (gut && grund == ST_G_BESTAETIGEN && leer(ST_PROGRAMM + ST_K_BESTAETIGT)) (void)schreibe((uint16_t)ST_PROGRAMM + ST_K_BESTAETIGT, (const uint8_t *)"bestaet.");
    uint16_t frist = 0;
    if (!gut || grund == ST_G_LADER || abstuerze >= ABSTUERZE) frist = AUFGEBEN;
    else if ((srs & 0x82u) && leer(ST_PROGRAMM + ST_K_BESTAETIGT)) frist = FENSTER;
    while (zeit < frist) {
        if (!empfange()) continue;
        if (befehl()) {
            frist = AUFGEBEN;
            zeit = 0;
        }
        n = 0;
        still = 0;
        warten = true;
    }
    if (frist == AUFGEBEN) {
        ST_M_ZAHL_N = 0;
        st_neustart(gut ? ST_G_NEUSTART : ST_G_LADER);
    }
    SCI1_C2 = 0;
    lader_springe();
}
