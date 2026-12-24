// Hauptprogramm. Heißt absichtlich nicht main(): SDCC würde sonst einen Resetvektor in den Prüfbau legen.
#include "or_hal.h"

void haupt(void)
{
    uint8_t n = hal_ursache();                       // zuerst: Der Lader verlässt sich auf den Zähler
    hal_uebergabe_pruefen();
    hal_takt_start();
    hal_wacht_start();
    hal_nvm_start();
    hal_diag_start();
    hal_adc_start();
    hal_sonde_start();
    or_ein.hebel = 0;
    or_init(n);
    hal_takt_korrektur();                            // erst jetzt kennt der Kern die Einstellung
    hal_uart_start();
    hal_zeit_start();
    __asm__("cli");
    for (;;) {
        hal_warte_takt();
        hal_punkt(0);
        hal_adc_takt();
        hal_punkt(1);
        hal_eingang_takt();
        hal_punkt(2);
        hal_ausgang(or_takt());
        hal_punkt(3);
        hal_uart_takt();
        hal_eeprom_takt();
#if HAL_UHR_FREI
        hal_uhr_takt();                              // höchstens ein Byte, wartet auf nichts
#endif
        hal_punkt(4);
        hal_wacht_takt();
        hal_punkt(5);
        n = or_neustart_noetig();
        if (n) hal_neustart(n);
        // Einzige Fütterung im Betrieb: Der Zeitgeber hat die Schleife weitergelassen und stimmt (hal_zeit_pruefen), alle Schritte
        // der HAL sind gelaufen (hal_punkt), und der Kern bestätigt seinen eigenen Ablauf.
#ifndef GEGENPROBE_WDOG_FREI
        if (or_wdog_frei())
#endif
            hal_wdog_fuettern();
    }
}
