// Brücke: UART2 zum eigenen DWIN-Display (protokoll/dwin.yaml, Satz und Header je Display: dwin_satz.h).
// 115200 8N1, DGUS-Rahmen, T5L ohne CRC, T5 mit CRC (n_dwin.c). Pins aus der Board-Datei (Brückenplatine: TX GPIO48, RX GPIO38).
// Senden an das DWIN ist kein Senden an die Maschine: Das DWIN hängt nur an N.
//
// Seiten, Felder und Tasten stehen in n_kern/src/n_dwin.c (am Mac gegen dwin.yaml geprüft: test/dwin_test.c,
// test/dwin_pruefen.py). Hier nur UART, Takt und Kern-Sperre:
//   alle 10 ms die empfangenen Bytes mit ihrer Ankunftszeit an nd_rein (eigener Zustand, ohne Kern-Sperre),
//   alle 50 ms nd_schritt unter der Kern-Sperre, die Ausgabe danach ohne Sperre auf den UART.
// DWIN-Tasten werden in n_dwin.c Absichten mit Quelle „lokal“, nie Tastencodes an die Maschine.
#include <stdbool.h>
#include "board.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "n_dwin.h"
#include "plattform.h"

#define DWIN_UART UART_NUM_2
#define BAUD 115200
#define LESE_MS 10      // Empfang abholen: Ankunftszeit für den Zerleger (angefangener Rahmen verfällt nach 50 ms)
#define SCHRITT_MS 50   // nd_schritt (Tasten-Abfrage alle 100 ms, Seite alle 1 s, Abgleich alle 5 s)
#define LAGE_MS 1000    // WLAN und Uhr nachsehen

static const char *TAG = "dwin";
static QueueHandle_t s_ereignisse;
static volatile uint32_t s_bytes;
static nd_t *s_nd;

static int64_t mono_ms(void) { return esp_timer_get_time() / 1000; }

static void empfangen(void)
{
    uart_event_t ev;
    while (xQueueReceive(s_ereignisse, &ev, 0) == pdTRUE) {
        if (ev.type == UART_FIFO_OVF || ev.type == UART_BUFFER_FULL) {
            uart_flush_input(DWIN_UART);   // Rest verwerfen: Der Zerleger fängt beim nächsten 5A A5 neu an
            xQueueReset(s_ereignisse);
            break;
        }
    }
    uint8_t buf[128];
    int n;
    while ((n = uart_read_bytes(DWIN_UART, buf, sizeof buf, 0)) > 0) {
        s_bytes += (uint32_t)n;
        nd_rein(s_nd, buf, (size_t)n, mono_ms());
    }
}

static void aufgabe(void *arg)
{
    (void)arg;
    static uint8_t aus[ND_AUS_MAX];
    nd_lage_t lage = {0};
    int64_t lage_ms = 0, schritt_ms = 0;
    bool lage_da = false;
    TickType_t t = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&t, pdMS_TO_TICKS(LESE_MS));
        empfangen();
        int64_t ms = mono_ms();
        if (ms - schritt_ms < SCHRITT_MS) continue;
        schritt_ms = ms;
        if (!lage_da || ms - lage_ms >= LAGE_MS) {
            lage.wlan = geraet_wlan_ok();
            lage.zeit_gueltig = geraet_ntp_ok();
            lage_ms = ms;
            lage_da = true;
        }
        lage.versorgt = leitung_versorgt();
        size_t n = 0;
        np_sperren();
        if (g_kern) n = nd_schritt(s_nd, g_kern, &lage, ms, aus, sizeof aus);
        np_freigeben();
        if (n) uart_write_bytes(DWIN_UART, aus, n);
    }
}

void dwin_start(void)
{
    if (N_PIN_DISPLAY_RX < 0 || N_PIN_DISPLAY_TX < 0) {
        ESP_LOGE(TAG, "Board %s: Pins zum DWIN fehlen, Display aus", N_BOARD_NAME);
        return;
    }
    s_nd = nd_neu(mono_ms());
    if (!s_nd) {
        ESP_LOGE(TAG, "kein Speicher für das Display, Display aus");
        return;
    }
    const uart_config_t cfg = {
        .baud_rate = BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(DWIN_UART, 1024, 2048, 16, &s_ereignisse, 0));
    ESP_ERROR_CHECK(uart_param_config(DWIN_UART, &cfg));
    // Invertierende Stufen (Trägerplatine Z1): vor uart_set_pin, siehe leitung.c
    const uint32_t invers = (N_UART_TX_INVERTIERT ? UART_SIGNAL_TXD_INV : 0) | (N_UART_RX_INVERTIERT ? UART_SIGNAL_RXD_INV : 0);
    if (invers) ESP_ERROR_CHECK(uart_set_line_inverse(DWIN_UART, invers));
    ESP_ERROR_CHECK(uart_set_pin(DWIN_UART, N_PIN_DISPLAY_TX, N_PIN_DISPLAY_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    xTaskCreate(aufgabe, "dwin", 8192, NULL, 5, NULL);
    ESP_LOGI(TAG, "UART%d zum DWIN: TX GPIO %d, RX GPIO %d, %s", (int)DWIN_UART, N_PIN_DISPLAY_TX, N_PIN_DISPLAY_RX,
             nd_satz_name());
}

uint32_t dwin_bytes(void) { return s_bytes; }
