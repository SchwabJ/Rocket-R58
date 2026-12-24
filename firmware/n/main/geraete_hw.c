// Hardware der Geräte auf der Ersatzplatine: Unterbodenlicht X20 (WS2812 über RMT, GPIO45), Summer BZ1 (LEDC, GPIO46),
// Mini-Display CN9 (UART1 des S3, GPIO15 TX / GPIO16 RX, invertiert). Die Logik liegt im Kern (n_geraete.c).
//
// Strapping-Pins: GPIO45 (VDD_SPI) und GPIO46 (Boot-Modus) müssen beim Reset low sein. Beide hängen an Pull-downs
// (pins.md). Diese Datei fasst sie erst nach dem Start an und schaltet nie interne Pull-ups ein; im Leerlauf liegen beide
// auf low (RMT-Leerlaufpegel low, Summer über ledc_stop mit Leerlaufpegel 0).
// Nicht blockierend: eine eigene Aufgabe (20 ms) für Licht, Summer und Ausgabe, eine für den Empfang des Mini-Displays.
// Es wird nach dem Start nichts auf dem Heap angelegt.
#include "board.h"
#include "plattform.h"

#if N_BOARD_BETRIEB == N_BETRIEB_ERSATZ && defined(N_PIN_BODEN) && defined(N_PIN_SUMMER) && defined(N_PIN_MINI_TX)

#include "driver/ledc.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "n_geraete.h"

static const char *TAG = "geraete";

#define LICHT_LEDS 25                         // Streifen am X20 (Vorgabe, höchstens 25)
#define TAKT_MS 20
#define MINI_PORT UART_NUM_1                  // UART_NUM_2 gehört dem DWIN (dwin.c), UART_NUM_0 dem Regelrechner (regel.c)
#define SUMMER_TIMER LEDC_TIMER_0
#define SUMMER_KANAL LEDC_CHANNEL_0
#define SUMMER_AUFLOESUNG LEDC_TIMER_10_BIT   // Tastgrad 0…1023, ein halbes = 512

static led_strip_handle_t s_streifen;
static QueueHandle_t s_mini_ereignisse;
static uint32_t s_baud;
static bool s_ton_laeuft;
static uint32_t s_duty_alt;

static int64_t mono_ms(void) { return esp_timer_get_time() / 1000; }

// ------------------------------------------------------------------ Unterboden
static void licht_start(void)
{
    const led_strip_config_t sc = {
        .strip_gpio_num = N_PIN_BODEN,
        .max_leds = LICHT_LEDS,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
    };
    // Mit DMA: Der Datenstrom bleibt auch bei WLAN-Last sauber (ein Interrupt-gefütterter RMT-Kanal kann flackern).
    led_strip_rmt_config_t rc = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 1024,
        .flags.with_dma = true,
    };
    esp_err_t e = led_strip_new_rmt_device(&sc, &rc, &s_streifen);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "Unterboden: RMT mit DMA nicht möglich (%s), ohne DMA", esp_err_to_name(e));
        rc.mem_block_symbols = 0;
        rc.flags.with_dma = false;
        e = led_strip_new_rmt_device(&sc, &rc, &s_streifen);
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "Unterboden: RMT startet nicht (%s), Licht bleibt aus", esp_err_to_name(e));
        s_streifen = NULL;
        return;
    }
    led_strip_clear(s_streifen);   // Streifen ist nach dem Einschalten undefiniert: sofort schwarz
}

static void licht_setzen(const ng_aus_t *a)
{
    if (!s_streifen) return;
    for (uint32_t i = 0; i < LICHT_LEDS; i++) {
        if (i < a->licht_anzahl) led_strip_set_pixel(s_streifen, i, a->licht_r, a->licht_g, a->licht_b);
        else led_strip_set_pixel(s_streifen, i, 0, 0, 0);
    }
    led_strip_refresh(s_streifen);
}

// ------------------------------------------------------------------ Summer
static void summer_start(void)
{
    const ledc_timer_config_t tc = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = SUMMER_AUFLOESUNG,
        .timer_num = SUMMER_TIMER,
        .freq_hz = NG_TON_HZ,   // 2700 Hz, Datenblatt XHXDZ-8530-5V
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&tc));
    const ledc_channel_config_t cc = {
        .gpio_num = N_PIN_SUMMER,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = SUMMER_KANAL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = SUMMER_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&cc));
    ledc_stop(LEDC_LOW_SPEED_MODE, SUMMER_KANAL, 0);   // Leerlauf low: nie Gleichstrom durch die 32-Ω-Spule
}

static void summer_setzen(const ng_aus_t *a)
{
    if (!a->ton_an || a->ton_duty_promille == 0) {
        if (s_ton_laeuft) {
            ledc_stop(LEDC_LOW_SPEED_MODE, SUMMER_KANAL, 0);
            s_ton_laeuft = false;
            s_duty_alt = 0;
        }
        return;
    }
    uint32_t p = a->ton_duty_promille > 500 ? 500 : a->ton_duty_promille;   // höchstens 1/2 duty
    const uint32_t duty = (p * 1024u + 500u) / 1000u;
    if (s_ton_laeuft && duty == s_duty_alt) return;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, SUMMER_KANAL, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, SUMMER_KANAL);   // schaltet den Ausgang wieder ein
    s_ton_laeuft = true;
    s_duty_alt = duty;
}

// ------------------------------------------------------------------ Mini-Display
static void mini_start(void)
{
    // UNBELEGT: Baudrate 115200 ist nur der Startwert für den Mitschnitt (Regel mini.baud), Rahmen 8N1 nicht belegt
    s_baud = 115200;
    const uart_config_t cfg = {
        .baud_rate = (int)s_baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(MINI_PORT, 1024, 0, 16, &s_mini_ereignisse, 0));   // ohne Sendepuffer: nichts geht ohne Protokoll
    ESP_ERROR_CHECK(uart_param_config(MINI_PORT, &cfg));
    // pins.md: beide Leitungen in der Firmware invertiert (vor uart_set_pin, wie dwin.c)
    ESP_ERROR_CHECK(uart_set_line_inverse(MINI_PORT, UART_SIGNAL_TXD_INV | UART_SIGNAL_RXD_INV));
    ESP_ERROR_CHECK(uart_set_pin(MINI_PORT, N_PIN_MINI_TX, N_PIN_MINI_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
}

static void mini_baud_setzen(uint32_t baud)
{
    if (baud == s_baud || baud == 0) return;
    if (uart_set_baudrate(MINI_PORT, baud) == ESP_OK) {
        ESP_LOGI(TAG, "Mini-Display: Baudrate %u (unbelegt, nur zum Mitschnitt)", (unsigned)baud);
        s_baud = baud;
    }
}

// Empfang: Bytes mit Zeitstempel in den Mitschnitt des Kerns, Fehler zählen
static void mini_empfang(void *arg)
{
    (void)arg;
    uart_event_t ev;
    uint8_t buf[128];
    for (;;) {
        if (xQueueReceive(s_mini_ereignisse, &ev, portMAX_DELAY) != pdTRUE) continue;
        int fehler = -1;
        switch (ev.type) {
        case UART_DATA: {
            size_t n = ev.size;
            while (n > 0) {
                const int l = uart_read_bytes(MINI_PORT, buf, n < sizeof buf ? n : sizeof buf, 0);
                if (l <= 0) break;
                const int64_t ms = mono_ms();
                np_sperren();
                n_geraete_mini_rein(ms, buf, (size_t)l);
                np_freigeben();
                n -= (size_t)l;
            }
            break;
        }
        case UART_FRAME_ERR: fehler = 0; break;
        case UART_PARITY_ERR: fehler = 1; break;
        case UART_BREAK: fehler = 2; break;
        case UART_FIFO_OVF:
        case UART_BUFFER_FULL:
            fehler = 3;
            uart_flush_input(MINI_PORT);
            xQueueReset(s_mini_ereignisse);
            break;
        default: break;
        }
        if (fehler >= 0) {
            np_sperren();
            n_geraete_mini_fehler(fehler);
            np_freigeben();
        }
    }
}

// ------------------------------------------------------------------ Aufgabe
static void aufgabe(void *arg)
{
    (void)arg;
    TickType_t t = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&t, pdMS_TO_TICKS(TAKT_MS));
        ng_aus_t a;
        np_sperren();
        n_geraete_schritt(g_kern, mono_ms(), geraet_ntp_ok(), &a);
        np_freigeben();
        if (a.licht_neu) licht_setzen(&a);
        summer_setzen(&a);
        mini_baud_setzen(a.mini_baud);
        // Nur mit gewähltem Protokoll ist mini_n > 0; heute gibt es keins
        if (a.mini_n > 0) uart_write_bytes(MINI_PORT, a.mini_bytes, a.mini_n);
    }
}

void geraete_hw_start(void)
{
    licht_start();
    summer_start();
    mini_start();
    xTaskCreate(mini_empfang, "mini_rx", 4096, NULL, 5, NULL);
    xTaskCreate(aufgabe, "geraete", 4096, NULL, 4, NULL);
    ESP_LOGI(TAG, "Unterboden GPIO%d, Summer GPIO%d (%u Hz), Mini-Display UART%d TX GPIO%d RX GPIO%d", N_PIN_BODEN, N_PIN_SUMMER,
             (unsigned)NG_TON_HZ, (int)MINI_PORT, N_PIN_MINI_TX, N_PIN_MINI_RX);
}

#else

void geraete_hw_start(void) {}

#endif
