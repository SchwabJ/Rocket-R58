// Ausgänge: letzte Stelle vor den Pins. Schreibt jeden Takt alle Ports neu, damit ein verstelltes Register höchstens 10 ms bleibt.
#include "or_hal.h"

void hal_ausgang(uint8_t a)
{
    // Kommt vom Kern nie. Kommt es doch, ist das RAM oder der Ablauf verfälscht.
#ifndef GEGENPROBE_AUSGANG_UNBELEGT
    if (a & OR_A_UNBELEGT) hal_sicher(HAL_G_AUSGANG);
#endif
#ifndef GEGENPROBE_AUSGANG_BEIDE
    if ((a & OR_A_SSR_KAFFEE) && (a & OR_A_SSR_DAMPF) && !or_beide) hal_sicher(HAL_G_AUSGANG);
#endif
#ifndef GEGENPROBE_AUSGANG_PUMPE
    if ((a & OR_A_PUMPE) ? !(a & (OR_A_EV_R | OR_A_EV_TAN)) : (a & (OR_A_EV_C | OR_A_EV_R | OR_A_EV_TAN)))
        hal_sicher(HAL_G_AUSGANG);                   // Pumpe nur mit Einlass, Ventile nur mit Pumpe
#endif
    // Erst die Pegel, dann die Richtung (RM S. 158)
    HAL_D(PORT_PTAD) = HAL_PTA_WERT(a);
    HAL_D(PORT_PTBD) = HAL_PTB_WERT(a);
    HAL_D(PORT_PTCD) = HAL_PTC_WERT(a);
    HAL_D(PORT_PTDD) = HAL_PTD_WERT(a);
    HAL_D(PORT_PTED) = HAL_PTE_WERT(a);
    HAL_D(PORT_PTFD) = HAL_PTF_WERT(a);
    HAL_D(PORT_PTGD) = HAL_PTG_WERT(a);
    HAL_D(PORT_PTHD) = HAL_PTH_WERT(a);
#ifndef GEGENPROBE_RICHTUNG
    HAL_X(PORT_PTAOE) = HAL_PTA_AUS;
    HAL_X(PORT_PTBOE) = HAL_PTB_AUS;
    HAL_X(PORT_PTCOE) = HAL_PTC_AUS;
    HAL_X(PORT_PTDOE) = HAL_PTD_AUS;
    HAL_X(PORT_PTEOE) = HAL_PTE_AUS;
    HAL_X(PORT_PTFOE) = HAL_PTF_AUS;
    HAL_X(PORT_PTGOE) = HAL_PTG_AUS;
    HAL_X(PORT_PTHOE) = HAL_PTH_AUS;
    HAL_X(PORT_PTAIE) = HAL_PTA_EIN | (HAL_UHR_FREI ? HAL_UHR_SCL | HAL_UHR_SDA : 0);
    HAL_X(PORT_PTBIE) = HAL_PTB_EIN;
    HAL_X(PORT_PTCIE) = HAL_PTC_EIN;
    HAL_X(PORT_PTDIE) = HAL_PTD_EIN;
    HAL_X(PORT_PTEIE) = HAL_PTE_EIN;
    HAL_X(PORT_PTFIE) = HAL_PTF_EIN;
    HAL_X(PORT_PTGIE) = HAL_PTG_EIN;
    HAL_X(PORT_PTHIE) = HAL_PTH_EIN;
    HAL_X(PORT_PTAPE) = HAL_PTA_PULL;                // nur, wo pins.def ..._PU sagt: Ein Pull-up an einer Sonde verfälscht sie
#if defined(GEGENPROBE_PULLUP)
    HAL_X(PORT_PTBPE) = 0;
    HAL_X(PORT_PTCPE) = HAL_PTC_PULL;
#elif defined(GEGENPROBE_RX_PULLUP)
    HAL_X(PORT_PTBPE) = HAL_HEBEL_MASKE;
    HAL_X(PORT_PTCPE) = 0;
#else
    HAL_X(PORT_PTBPE) = HAL_PTB_PULL;                // Hebel und Empfang vom Display: Der offene Schalter oder Stecker hinge sonst in der Luft
    HAL_X(PORT_PTCPE) = HAL_PTC_PULL;                // Empfang vom ESP
#endif
    HAL_X(PORT_PTDPE) = HAL_PTD_PULL;
    HAL_X(PORT_PTEPE) = HAL_PTE_PULL;
    HAL_X(PORT_PTFPE) = HAL_PTF_PULL;
    HAL_X(PORT_PTGPE) = HAL_PTG_PULL;
    HAL_X(PORT_PTHPE) = HAL_PTH_PULL;
    HAL_X(PORT_HDRVE) = 0;
#endif
}
