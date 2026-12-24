// BDM-Leser: nimmt am USB die Anfragen von bdm_lesen.py an und beantwortet sie mit kern/bdm_dienst.c.
// Aufspielen nur ohne Verbindung zur Rocket-Platine.
#include <stdio.h>
#include <string.h>

#include "bdm_dienst.h"
#include "bdm_port.h"
#include "driver/usb_serial_jtag.h"
#include "esp_check.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led.h"

static bool s_startpegel;
static bdm_dienst_t s_dienst;
static char s_geraet[80];

static const char *neustartgrund(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "EINGESCHALTET";
    case ESP_RST_BROWNOUT: return "UNTERSPANNUNG";
    case ESP_RST_USB: return "USB";
    case ESP_RST_EXT: return "RESET_TASTE";
    case ESP_RST_SW: return "SOFTWARE";
    case ESP_RST_PANIC: return "ABSTURZ";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "WATCHDOG";
    default: return "ANDERER";
    }
}

static void led_nachziehen(void)
{
    static const led_zustand_t led[] = {
        [BDM_Z_HALTEN] = LED_WARTET,     [BDM_Z_OFFEN] = LED_LIEST,   [BDM_Z_GESPERRT] = LED_GESPERRT,
        [BDM_Z_FERTIG] = LED_FERTIG,     [BDM_Z_FEHLER] = LED_FEHLER,
    };
    led_zeigen(s_dienst.kern.startpegel ? LED_FEHLER : led[s_dienst.kern.zustand]);
}

// Am S3 fest auf Kern 1, Kern 0 bedient USB und LED. Der C3 hat nur einen Kern, dort ruht USB während eines Befehls.
static void leser_aufgabe(void *arg)
{
    (void)arg;
    bdm_port_eingang();
    bdm_dienst_start(&s_dienst, esp_random(), s_geraet, s_startpegel);
    led_nachziehen();
    static char zeile[BDM_ANFRAGE_MAX + 1];
    size_t n = 0;
    for (;;) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
        if (c != '\n') {
            if (n < BDM_ANFRAGE_MAX) zeile[n++] = c;  // zu lange Zeilen scheitern an Länge und Prüfsumme
            continue;
        }
        zeile[n] = '\0';
        n = 0;
        const char *antwort = bdm_dienst_zeile(&s_dienst, zeile);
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
    snprintf(s_geraet, sizeof s_geraet, "mac=%02X:%02X:%02X:%02X:%02X:%02X pin=%d takt=%d grund=%s", mac[0], mac[1], mac[2],
             mac[3], mac[4], mac[5], BDM_PIN, BDM_TAKT_MHZ, neustartgrund());
    usb_serial_jtag_driver_config_t u = {.tx_buffer_size = 2048, .rx_buffer_size = 1024};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&u));
    xTaskCreatePinnedToCore(leser_aufgabe, "leser", 6144, NULL, 5, NULL, portNUM_PROCESSORS - 1);
}
