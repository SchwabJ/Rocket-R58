// Prüft die Wandler zur Maschine auf der Trägerplatine Z1, bevor am Originalchip etwas gelöscht wird: Was der ESP an J1 „RX“
// sendet, muss über eine Drahtbrücke J1 „RX“–„TX“ unverändert zurückkommen. Pins und Polarität kommen aus der Boarddatei der
// echten Software. Ohne Brücke muss die Leitung getrennt sein, sonst täuscht ein Lötfehler am Zero eine heile Z1 vor.
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "traeger_zero.h"

#define TX N_PIN_MASCHINE_TX
#define RX N_PIN_MASCHINE_RX
#define PORT UART_NUM_1
#define BLOCK 256

// Liefert J1 5 V? Vorher entladen wie in leitung.c, denn ohne Z1 ist der Pin offen
static int versorgt(void)
{
    static portMUX_TYPE sperre = portMUX_INITIALIZER_UNLOCKED;
    portENTER_CRITICAL(&sperre);
    gpio_set_level(N_PIN_VERSORGUNG, 0);
    gpio_set_direction(N_PIN_VERSORGUNG, GPIO_MODE_INPUT_OUTPUT);
    esp_rom_delay_us(2);
    gpio_set_direction(N_PIN_VERSORGUNG, GPIO_MODE_INPUT);
    esp_rom_delay_us(20);
    const int v = gpio_get_level(N_PIN_VERSORGUNG);
    portEXIT_CRITICAL(&sperre);
    return v;
}

// Bit 0: RX bei TX low, Bit 1: RX bei TX high. Zwei Inverter hintereinander: Mit Brücke folgt RX (2).
// Ohne Brücke hält der Pull-down an Q2 RX oben (3)
static int pegel(void)
{
    gpio_reset_pin(TX);
    gpio_reset_pin(RX);          // 45 kΩ nach 3,3 V bleiben an, wie der 10-kΩ-Widerstand auf Z1
    gpio_set_direction(TX, GPIO_MODE_OUTPUT);
    gpio_set_direction(RX, GPIO_MODE_INPUT);
    int bild = 0;
    for (int i = 0; i < 2; i++) {
        gpio_set_level(TX, i);
        esp_rom_delay_us(200);
        bild |= gpio_get_level(RX) << i;
    }
    gpio_set_level(TX, 0);
    return bild;
}

// Alle 256 Bytewerte senden, falsch oder nicht angekommene zählen. innen: im Baustein zurückgeführt, prüft die
// Probe selbst. Dieser Weg umgeht die Umkehrung beim Senden, darum läuft er ganz ohne
static int falsch(int baud, bool innen)
{
    const uart_config_t cfg = {.baud_rate = baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                               .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
    ESP_ERROR_CHECK(uart_driver_install(PORT, 1024, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(PORT, &cfg));
    ESP_ERROR_CHECK(uart_set_line_inverse(PORT, innen ? 0 : (N_UART_TX_INVERTIERT ? UART_SIGNAL_TXD_INV : 0) | (N_UART_RX_INVERTIERT ? UART_SIGNAL_RXD_INV : 0)));
    ESP_ERROR_CHECK(uart_set_pin(PORT, TX, RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_set_loop_back(PORT, innen));
    vTaskDelay(pdMS_TO_TICKS(20));
    uart_flush_input(PORT);
    uint8_t aus[BLOCK], ein[BLOCK] = {0};
    for (int i = 0; i < BLOCK; i++) aus[i] = (uint8_t)i;
    uart_write_bytes(PORT, aus, BLOCK);
    const int n = uart_read_bytes(PORT, ein, BLOCK, pdMS_TO_TICKS(400));
    int f = 0;
    for (int i = 0; i < BLOCK; i++) f += i >= n || ein[i] != aus[i];
    uart_driver_delete(PORT);
    return f;
}

void app_main(void)
{
    static const int BAUD[] = {9600, 115200, 230400};   // 230400: doppelte Reserve
    for (unsigned lauf = 1;; lauf++) {
        const int v = versorgt(), p = pegel();
        printf("Z1 lauf=%u 5V=%d pegel=%d selbst=%d", lauf, v, p, falsch(115200, true));
        for (size_t i = 0; i < sizeof BAUD / sizeof *BAUD; i++) printf(" %d=%d", BAUD[i], falsch(BAUD[i], false));
        printf("\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(300));
    }
}
