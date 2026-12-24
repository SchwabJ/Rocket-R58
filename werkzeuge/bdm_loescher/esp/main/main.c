// BDM-Löscher: nimmt am USB die Anfragen von bdm_loeschen.py an und beantwortet sie mit kern/loescher_dienst.c.
// Von selbst tut er nichts. Aufspielen nur ohne Verbindung zur Rocket-Platine.
#include <stdio.h>
#include <string.h>

#include "bdm_port.h"
#include "driver/usb_serial_jtag.h"
#include "esp_check.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led.h"
#include "loescher_dienst.h"

static bool s_startpegel;
static lo_dienst_t s_dienst;
static char s_geraet[80];

static void led_nachziehen(void)
{
    static const led_zustand_t led[] = {
        [SB_Z_HALTEN] = LED_WARTET,     [SB_Z_OFFEN] = LED_LIEST,   [SB_Z_FREI] = LED_LIEST,
        [SB_Z_GESPERRT] = LED_GESPERRT, [SB_Z_FERTIG] = LED_FERTIG, [SB_Z_FEHLER] = LED_FEHLER,
    };
    led_zeigen(led[s_dienst.kern.s.zustand]);
}

// Der C3 hat nur einen Kern: Während eines Befehls ruht USB, deshalb dauert keiner länger als wenige Sekunden.
static void loescher_aufgabe(void *arg)
{
    (void)arg;
    bdm_port_eingang();
    lo_dienst_start(&s_dienst, esp_random(), s_geraet, s_startpegel);
    led_nachziehen();
    static char zeile[SB_ANFRAGE_MAX + 1];
    size_t n = 0;
    for (;;) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
        if (c != '\n') {
            if (n < SB_ANFRAGE_MAX) zeile[n++] = c;  // zu lange Zeilen scheitern an Länge und Prüfsumme
            continue;
        }
        zeile[n] = '\0';
        n = 0;
        const char *antwort = lo_dienst_zeile(&s_dienst, zeile);
        led_nachziehen();
        if (!antwort) continue;
        usb_serial_jtag_write_bytes(antwort, strlen(antwort), pdMS_TO_TICKS(500));
        usb_serial_jtag_write_bytes("\n", 1, pdMS_TO_TICKS(500));
    }
}

void app_main(void)
{
    s_startpegel = bdm_port_start();  // zuerst: ab hier hält der ESP BKGD low
    led_start();
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_geraet, sizeof s_geraet, "mac=%02X:%02X:%02X:%02X:%02X:%02X pin=%d grund=%d", mac[0], mac[1], mac[2],
             mac[3], mac[4], mac[5], BDM_PIN, (int)esp_reset_reason());
    usb_serial_jtag_driver_config_t u = {.tx_buffer_size = 2048, .rx_buffer_size = 2048};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&u));
    xTaskCreate(loescher_aufgabe, "loescher", 8192, NULL, 5, NULL);
}
