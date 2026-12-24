// Kesselsonde. Schaltung und Rechnung: docs/originalplatine/pins.md, „Sondenschaltung“.
// Pin 13 (FTM2 Kanal 4) speist über R6 und C5 die Sonde. Chip 26 lädt sich über D2 und R7 auf, solange kein Wasser den Impuls ableitet:
// hoch = trocken, niedrig = nass. Eine tote Speisung sähe aus wie nass, ein Chip 26, der nicht mehr fällt, wie trocken. Deshalb liegt
// jede Messung zwischen zwei Prüfungen, und sie gilt erst, wenn die zweite bestanden ist:
//   TIEF  Pin 13 dauernd low:  Chip 26 muss fallen. Die Dauer zeigt, wie träge C6 ist (nicht gemessen), und gibt MESS die Zeit vor.
//   MESS  Impulse 100/100 us:  steigt Chip 26 über U_TROCKEN, ist die Sonde trocken; bleibt er unter U_NASS, ist sie nass; dazwischen unbekannt.
//   HOCH  Pin 13 dauernd high: Chip 26 muss steigen, auch mit Wasser, denn C5 sperrt Gleichstrom.
#include "or_hal.h"

#define TIEF 0
#define MESS 1
#define HOCH 2
#define GRENZE 50                                    // Takte zu 10 ms je Prüfung; damit ist ein Ergebnis nie älter als rund 1,6 s
#define VOLT(mv) ((uint16_t)((mv) * 65520ul / 5000u))   // Summe aus 16 Wandlungen bei 5 V. Die Schaltung hängt an denselben 5 V
// Ein Kriechstrom gegen Masse zieht Chip 26 auch ohne Wasser nach unten. In MESS lädt R6 nur die halbe Zeit. Der Strom, der bei 3,0 V
// dauernd übrig sein muss, (4,53 - 3,0) V / (R6 + R7), ist kleiner als der halbe bei U_NASS, (4,53 - 1,35) V / 2 / (R6 + R7):
// Wer HOCH besteht, steigt trocken also über U_NASS.
#define U_HOCH VOLT(3000)
#define U_TIEF VOLT(1200)
#define U_NASS VOLT(1350)
#define U_TROCKEN VOLT(1700)                         // gerechnet für R6 = 387 kOhm (H3, gemessen)

static const uint8_t wert_h[3] = {0, HAL_FTM_HALB >> 8, HAL_FTM_VOLL >> 8};
static const uint8_t wert_l[3] = {0, HAL_FTM_HALB & 0xFF, HAL_FTM_VOLL & 0xFF};
static __xdata uint8_t phase, dauer, warten, gemessen;   // nicht in die Zero Page, die ist fast voll

static void beginne(uint8_t p)
{
    phase = p;
    dauer = 0;
    HAL_X(FTM2_C4VH) = wert_h[p];                    // gilt ab der nächsten Periode (RM S. 355)
    HAL_X(FTM2_C4VL) = wert_l[p];
}

// Auch nach jedem Fehler: alles neu einstellen und mit HOCH von vorn beginnen
void hal_sonde_start(void)
{
    HAL_X(FTM2_SC) = 0;                              // steht: Die Werte gelten sofort (RM S. 354 f.)
    HAL_X(FTM2_C5SC) = 0;                            // Kanal 5 läge an der Status-LED (Pin 12)
    HAL_X(FTM2_CNTL) = 0;
    HAL_X(FTM2_MODH) = HAL_FTM_MOD >> 8;
    HAL_X(FTM2_MODL) = HAL_FTM_MOD & 0xFF;
    HAL_X(FTM2_C4SC) = HAL_FTM_C4SC;
    beginne(HOCH);
    HAL_X(FTM2_SC) = HAL_FTM_SC;
    gemessen = RR_S_UNBEKANNT;
    or_ein.sonde[0] = RR_S_UNBEKANNT;
    or_ein.sonde_roh[0] = RR_U16_UNGUELTIG;
}

// Läuft der Zeitgeber, und steht in seinen Registern noch, was hineingehört?
static uint8_t speisung_gut(void)
{
    uint8_t sc = HAL_X(FTM2_SC);
    HAL_X(FTM2_SC) = HAL_FTM_SC;                     // Überlauf löschen; in 10 ms kommen rund 50 neue
#ifndef GEGENPROBE_SONDE_TAKT
    if (!(sc & 0x80u)) return 0;
#endif
#ifndef GEGENPROBE_SONDE_REGISTER
    if ((sc & 0x7Fu) != HAL_FTM_SC || (HAL_X(FTM2_C4SC) & 0x7Fu) != HAL_FTM_C4SC || (HAL_X(FTM2_C5SC) & 0x7Fu) ||
        HAL_X(FTM2_MODH) != (HAL_FTM_MOD >> 8) || HAL_X(FTM2_MODL) != (HAL_FTM_MOD & 0xFF) ||
        HAL_X(FTM2_C4VH) != wert_h[phase] || HAL_X(FTM2_C4VL) != wert_l[phase])
        return 0;
#endif
    return 1;
}

void hal_sonde_takt(void)
{
    uint16_t u = hal_adc_sonde;
    if (!speisung_gut()
#ifndef GEGENPROBE_SONDE_ADC
        || u == HAL_ADC_KEINER
#endif
    ) {
        hal_sonde_start();
        return;
    }
    dauer++;
    if (phase == MESS) {
        if (u >= U_TROCKEN) gemessen = RR_S_TROCKEN;
        else if (dauer >= warten) gemessen = u <= U_NASS ? RR_S_NASS : RR_S_UNBEKANNT;
        else return;
        or_ein.sonde_roh[0] = (u >> 3) + (u >> 6) + (u >> 7) + (u >> 8);   // Vollausschlag = 9980 statt 10000, nur Anzeige; 32 Bit kosten Zero Page
        beginne(HOCH);
    } else if (phase == HOCH) {
#ifdef GEGENPROBE_SONDE_HOCH
        if (u >= U_HOCH || dauer >= GRENZE) {
#else
        if (u >= U_HOCH) {
#endif
            or_ein.sonde[0] = gemessen;
            beginne(TIEF);
        } else if (dauer >= GRENZE) hal_sonde_start();
    } else {
#ifdef GEGENPROBE_SONDE_TIEF
        if (u <= U_TIEF || dauer >= GRENZE) {
#else
        if (u <= U_TIEF) {
#endif
            warten = (uint8_t)(dauer + 3);           // trocken steigt Chip 26 in dieser Zeit sicher über U_NASS
            beginne(MESS);
        } else if (dauer >= GRENZE) hal_sonde_start();
    }
}
