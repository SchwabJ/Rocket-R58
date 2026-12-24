// Ein Buchstabe über USB, Antwort in Klartext, letzte Zeile „GUT …“ oder „FEHLER …“
//   a ansehen (ändert nichts)   L löschen, schreiben, vergleichen, starten   v vergleichen   s starten   p Leitung prüfen
// Drähte: GPIO10 an CN3 Loch 1 (BKGD), G an Loch 2, 3.3 an Loch 4. Eine Brücke von 10 nach G hält BKGD beim Einstecken low und
// kommt danach ab. Ab da hält der ESP die Leitung.
#include <stdarg.h>
#include <stdio.h>
#include "bdm_port.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pa16.h"

#define LED_PIN 8                // blaue LED, leuchtet bei low

extern const uint8_t bild[] asm("_binary_shot_timer_bin_start");
extern const uint8_t bild_ende[] asm("_binary_shot_timer_bin_end");

static pa16_t p;

__attribute__((format(printf, 1, 2))) static void sag(const char *f, ...)
{
    char z[200];
    va_list a;
    va_start(a, f);
    int n = vsnprintf(z, sizeof z - 1, f, a);
    va_end(a);
    if (n > (int)sizeof z - 2) n = (int)sizeof z - 2;
    z[n++] = '\n';
    usb_serial_jtag_write_bytes(z, (size_t)n, pdMS_TO_TICKS(500));
}

static void meldung(const char *was, unsigned prozent) { sag("%s %u %%", was, prozent); }

static void fehler(void)
{
    sag("FEHLER %s bei %04X: Ergebnis %d, Leitung %d, FSTAT %02X, Anstieg %lu, SYNC %u-mal, zuerst %lu, Status %02X", p.stelle, p.adresse, p.ergebnis,
        (int)p.bdm.ergebnis, p.fstat, (unsigned long)p.bdm.anstieg, p.bdm.n_sync, (unsigned long)p.bdm.sync[0], p.bdm.status[0]);
}

static bool verbinde(void)
{
    for (int i = 0; i < 5; i++) {
        if (pa16_verbinden(&p)) {
            sag("Chip %03X, SRS %02X, FSEC %02X (%s), FPROT %02X, Takt %lu kHz", p.sdid, p.srs, p.fsec, (p.fsec & 3) == 2 ? "offen" : "gesperrt",
                p.fprot, (unsigned long)p.khz);
            return true;
        }
    }
    if (p.bdm.ergebnis == BDM_LEITUNG_LOW) sag("BKGD bleibt low: Ist die Brücke noch dran?");
    if (p.bdm.urteil == BDM_LAEUFT) sag("Der Chip läuft: mit Brücke neu einstecken");
    if (p.sdid) sag("Kennung %03X", p.sdid);
    fehler();
    return false;
}

static void auftrag(char c)
{
    if (c == 'p') {
        // Eine gelöste Leitung: zieht sie jemand hoch, und lässt sie sich hochziehen?
        bdm_leitung_t l;
        bdm_t b;
        bdm_start(&b, false);
        (void)bdm_leitungstest(&b, &l);
        bdm_los();
        bdm_pause_us(20000);
        const int frei = (int)bdm_pegel();
        bdm_pull(1);
        uint32_t us = 0;
        while (!bdm_pegel() && us < 20000) {
            bdm_pause_us(1);
            us++;
        }
        bdm_pull(0);
        bdm_pause_us(20000);
        sag("GUT Pull-down %d, Pull-up %d nach %lu us, frei nach low %d, frei nach high %d", l.pulldown, l.pullup, (unsigned long)us, frei, (int)bdm_pegel());
        pa16_start();
    } else if (c == 's') {
        if (!verbinde()) return;
        pa16_reset(false);
        sag("GUT gestartet");
    } else if (c == 'a') {
        if (!verbinde()) return;
        pa16_start();
        sag("GUT angesehen");
    } else if (c == 'v') {
        if (!verbinde()) return;
        if (!pa16_vergleichen(&p, bild)) fehler();
        else sag("GUT stimmt Byte für Byte");
        pa16_start();
    } else if (c == 'L') {
        for (int i = 0; i < 3; i++) {
            if (!verbinde()) return;
            if (!pa16_schreiben(&p, bild, meldung)) {
                fehler();
                continue;
            }
            // Noch einmal nach einem Reset: offen und unverändert?
            pa16_reset(true);
            if (!verbinde()) return;
            if ((p.fsec & 3) != 2 || !pa16_vergleichen(&p, bild)) {
                fehler();
                continue;
            }
            pa16_reset(false);
            sag("GUT geschrieben, verglichen, gestartet");
            return;
        }
        pa16_start();
        sag("FEHLER nach drei Durchgängen");
    }
}

static void aufgabe(void *arg)
{
    (void)arg;
    bdm_port_eingang();
    pa16_start();
    for (;;) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
        gpio_set_level(LED_PIN, 0);
        auftrag(c);
        gpio_set_level(LED_PIN, 1);
    }
}

void app_main(void)
{
    (void)bdm_port_start();      // zuerst: ab hier hält der ESP BKGD low
    gpio_set_level(LED_PIN, 1);
    const gpio_config_t c = {.pin_bit_mask = BIT64(LED_PIN), .mode = GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&c));
    usb_serial_jtag_driver_config_t u = {.tx_buffer_size = 1024, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&u));
    ESP_ERROR_CHECK(bild_ende - bild == PA16_LAENGE ? ESP_OK : ESP_FAIL);
    xTaskCreate(aufgabe, "schreiber", 8192, NULL, 5, NULL);
}
