// Zeitgeber: MTIM0 mit genau 1 ms. Die Hauptschleife läuft alle 10 ms und kommt ohne ihn nicht weiter, dann greift der Watchdog.
#include "or_hal.h"

volatile uint32_t hal_ms;
volatile uint8_t hal_schlag;
static uint32_t letzt_ms;
static uint8_t faellig, letzt_schlag;

void hal_zeit_start(void)
{
    HAL_D(MTIM0_SC) = 0x30;                          // anhalten und zurücksetzen, TOIE noch aus (RM S. 396)
    HAL_D(MTIM0_CLK) = HAL_MTIM_CLK;
    HAL_D(MTIM0_MOD) = HAL_MTIM_MOD;
    HAL_D(MTIM0_SC) = HAL_MTIM_SC;
    faellig = OR_TAKT_MS;
}

// Setzt or_ein.jetzt_ms selbst: Ein Rückgabewert mit 32 Bit kostete hier und in haupt() 9 Byte der knappen Zero Page
void hal_warte_takt(void)
{
    uint8_t s;                                       // 8 Bit reichen: Der Watchdog greift lange vor 127 ms Verspätung
    do {
#ifndef GEGENPROBE_MINI_FREI
        // Das Byte für den Shot-Timer ist unterwegs: Sender aus, er sendet noch zu Ende und gibt den Pin frei (RM S. 419), denn der Timer
        // antwortet beim Aktualisieren auf derselben Ader
        if (HAL_X(SCI2_S1) & 0x80u) HAL_X(SCI2_C2) = 0;
#endif
        s = hal_schlag;
    } while ((int8_t)(s - faellig) < 0);
    faellig += OR_TAKT_MS;
    if ((int8_t)(s - faellig) >= 0) faellig = s + OR_TAKT_MS;   // zu spät: nicht nachholen
    __critical { or_ein.jetzt_ms = hal_ms; }         // 4 Byte, dazwischen darf der Interrupt nicht zählen
}

// Beide Zähler müssen seit dem letzten Aufruf gleich weit gelaufen sein, und zwar um eine glaubhafte Zeit.
void hal_zeit_pruefen(void)
{
    uint8_t s;
    uint32_t t;
    __critical { t = hal_ms; s = hal_schlag; }
#ifndef GEGENPROBE_ZEIT_DOPPELT
    letzt_ms += (uint8_t)(s - letzt_schlag);
    if (t != letzt_ms || s == letzt_schlag) hal_sicher(HAL_G_ZEIT);
#endif
    letzt_ms = t;
    letzt_schlag = s;
#ifndef GEGENPROBE_ZEIT_REGISTER
    if ((HAL_D(MTIM0_SC) & 0x7Fu) != HAL_MTIM_SC || HAL_D(MTIM0_CLK) != HAL_MTIM_CLK || HAL_D(MTIM0_MOD) != HAL_MTIM_MOD)
        hal_sicher(HAL_G_ZEIT);
#endif
}
