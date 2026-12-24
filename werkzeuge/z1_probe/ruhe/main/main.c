// Hält den Zero still, während der ESP32-C3 über CNP am Originalchip arbeitet und die Z1 schon an CN4 hängt: Der C3 versorgt dann
// über CN4 Pin 1 auch den Zero. Ohne Mac am USB geht der Zero nach 3 s in den Tiefschlaf, kein WLAN, kein Pin wird getrieben.
// Am Mac bleibt er wach, damit sich die eigentliche Software normal aufspielen lässt.
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "traeger_zero.h"

void app_main(void)
{
    gpio_config_t c = {.pin_bit_mask = 1ULL << N_PIN_VERSORGUNG, .mode = GPIO_MODE_INPUT, .pull_down_en = GPIO_PULLDOWN_DISABLE};
    ESP_ERROR_CHECK(gpio_config(&c));
    for (int ohne = 0; ohne < 30; ohne++) {   // 3 s: so lange darf der Mac zum Erkennen brauchen
        if (usb_serial_jtag_is_connected()) {
            ohne = 0;
            // 5V=1 hieße, die Schiene der Hauptplatine führt Spannung
            printf("Z1 ruhe 5V=%d\n", gpio_get_level(N_PIN_VERSORGUNG));
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    esp_deep_sleep_start();   // ohne Weckquelle: wach erst nach Aus und Ein
}
