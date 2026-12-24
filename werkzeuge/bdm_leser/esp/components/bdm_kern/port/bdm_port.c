#include <stdbool.h>

#include "bdm_port.h"

#include "driver/dedic_gpio.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/gpio_ll.h"

void bdm_pause_us(uint32_t us)
{
    if (us >= 20000) {
        vTaskDelay(pdMS_TO_TICKS(us / 1000) + 1);
    } else {
        esp_rom_delay_us(us);
    }
}

void bdm_pull(int richtung)
{
    gpio_set_pull_mode(BDM_PIN, richtung > 0 ? GPIO_PULLUP_ONLY : richtung < 0 ? GPIO_PULLDOWN_ONLY : GPIO_FLOATING);
}

bool bdm_port_start(void)
{
    REG_WRITE(GPIO_OUT_W1TC_REG, BIT(BDM_PIN));
    // Nicht gpio_reset_pin(): Das schaltet den Pull-up ein und speiste den Chip über BKGD
    const gpio_config_t c = {
        .pin_bit_mask = BIT64(BDM_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&c));
    ESP_ERROR_CHECK(gpio_set_drive_capability(BDM_PIN, GPIO_DRIVE_CAP_0));  // rund 5 mA, begrenzt jeden Fehlerstrom
    bool high = false;
    for (int i = 0; i < 100; i++) {
        high |= gpio_get_level(BDM_PIN) != 0;
        esp_rom_delay_us(10);
    }
    gpio_ll_matrix_out_default(&GPIO, BDM_PIN);  // Ausgang folgt allein OUT und ENABLE, wie bdm_port.h es braucht
    bdm_low();
    return high;
}

void bdm_port_eingang(void)
{
    static const int pin[] = {BDM_PIN};
    const dedic_gpio_bundle_config_t c = {.gpio_array = pin, .array_size = 1, .flags = {.in_en = 1}};
    dedic_gpio_bundle_handle_t buendel;
    uint32_t kanal = 1;
    ESP_ERROR_CHECK(dedic_gpio_new_bundle(&c, &buendel));
    ESP_ERROR_CHECK(dedic_gpio_get_in_offset(buendel, &kanal));
    ESP_ERROR_CHECK(kanal == 0 ? ESP_OK : ESP_FAIL);
}
