// Hebel und Sonden. Was nicht gemessen ist, bleibt hochohmig, und der Kern bekommt den Wert, bei dem nichts anläuft.
#include "or_hal.h"

void hal_eingang_takt(void)
{
#if HAL_HEBEL_FREI
    or_ein.hebel = (HAL_D(HAL_HEBEL_ADR) & HAL_HEBEL_MASKE) == HAL_HEBEL_AKTIV;
#else
    or_ein.hebel = 0;                                // Pegel unbekannt (H2): kein Bezug
#endif
    hal_sonde_takt();
    or_ein.sonde[1] = RR_S_UNBEKANNT;                // Tanksonde: nicht angeschlossen (Festwasser), Pin 25 bleibt hochohmig
    or_ein.sonde_roh[1] = RR_U16_UNGUELTIG;
}
