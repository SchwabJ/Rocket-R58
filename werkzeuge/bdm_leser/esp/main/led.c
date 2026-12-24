#include "led.h"

#include "driver/gpio.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static volatile led_zustand_t s_zustand = LED_WARTET;

#if CONFIG_IDF_TARGET_ESP32C3
#define LED_PIN 8  // blaue LED des SuperMini, leuchtet bei low

// Eine Farbe: an = wartet, schnell = liest oder Fehler, aus = fertig, langsam = gesperrt. Was gilt, sagt das Skript.
static void led_aufgabe(void *arg)
{
    (void)arg;
    static const uint8_t halb[] = {
        [LED_WARTET] = 0, [LED_LIEST] = 1, [LED_FERTIG] = 0, [LED_GESPERRT] = 10, [LED_FEHLER] = 1};
    gpio_set_direction(LED_PIN, GPIO_MODE_OUTPUT);
    for (uint32_t zehntel = 0;; zehntel++) {
        const led_zustand_t z = s_zustand;
        const bool an = halb[z] == 0 ? z == LED_WARTET : zehntel / halb[z] % 2 == 0;
        gpio_set_level(LED_PIN, !an);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
#else
#define LED_PIN 21
#define TAKT_HZ 10000000  // 0,1 µs

static void led_aufgabe(void *arg)
{
    (void)arg;
    rmt_channel_handle_t kanal;
    rmt_encoder_handle_t bytes;
    const rmt_tx_channel_config_t kc = {
        .gpio_num = LED_PIN,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = TAKT_HZ,
        .mem_block_symbols = 48,
        .trans_queue_depth = 1,
    };
    const rmt_bytes_encoder_config_t bc = {
        .bit0 = {.level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9},
        .bit1 = {.level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3},
        .flags.msb_first = 1,
    };
    // Ohne LED liest der Leser trotzdem
    if (rmt_new_tx_channel(&kc, &kanal) != ESP_OK || rmt_new_bytes_encoder(&bc, &bytes) != ESP_OK ||
        rmt_enable(kanal) != ESP_OK)
        vTaskDelete(NULL);
    static const struct {
        uint8_t gruen, rot, blau, halb;  // halb = halbe Blinkdauer in 0,1 s, 0 = ruhig
    } bild[] = {
        [LED_WARTET] = {0, 0, 24, 0},
        [LED_LIEST] = {12, 12, 12, 0},
        [LED_FERTIG] = {24, 0, 0, 0},
        [LED_GESPERRT] = {0, 24, 0, 10},
        [LED_FEHLER] = {0, 24, 0, 1},
    };
    const rmt_transmit_config_t tc = {.loop_count = 0};
    for (uint32_t zehntel = 0;; zehntel++) {
        const led_zustand_t z = s_zustand;
        const bool an = bild[z].halb == 0 || zehntel / bild[z].halb % 2 == 0;
        const uint8_t grb[3] = {an ? bild[z].gruen : 0, an ? bild[z].rot : 0, an ? bild[z].blau : 0};
        rmt_transmit(kanal, bytes, grb, sizeof grb, &tc);
        rmt_tx_wait_all_done(kanal, 100);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
#endif

void led_start(void)
{
    xTaskCreatePinnedToCore(led_aufgabe, "led", 3072, NULL, 1, NULL, 0);
}

void led_zeigen(led_zustand_t zustand)
{
    s_zustand = zustand;
}
