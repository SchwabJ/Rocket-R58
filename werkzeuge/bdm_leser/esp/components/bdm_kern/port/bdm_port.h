// Pin-Schicht des Lesers auf ESP32-S3 (Zero) und ESP32-C3 (SuperMini). Beschreibung der Funktionen: kern/bdm_kern.h.
//
// Ausgang über die GPIO-Register: Ausgabewert ruht auf 0, low und „los“ schalten nur die Freigabe, high setzt kurz den
// Wert. Eingang über Dedicated GPIO (ein CPU-Befehl). Die Laufzeit beider Wege misst der Kern beim SYNC.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_attr.h"
#include "esp_cpu.h"
#include "hal/dedic_gpio_cpu_ll.h"
#include "sdkconfig.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"
#if CONFIG_IDF_TARGET_ESP32C3
#include "riscv/csr.h"
#include "riscv/encoding.h"
#else
#include "xtensa/xtruntime.h"
#endif

// GPIO10: herausgeführt, kein Startpin (0, 3, 45, 46), nicht USB (19, 20), LED (21), PSRAM (33–37) oder Antenne,
// und auf der Leiste nicht neben 5V, 3V3 oder GND. Am C3 ebenso: Startpins sind dort 2, 8 und 9, USB 18 und 19
#define BDM_PIN 10
#ifdef BDM_TAKT_VORGABE  // firmware/n läuft am S3 mit 160 MHz, gleicher Takt wie der am Chip bewährte C3
#define BDM_TAKT_MHZ BDM_TAKT_VORGABE
#elif CONFIG_IDF_TARGET_ESP32C3
#define BDM_TAKT_MHZ 160
#else
#define BDM_TAKT_MHZ 240
#endif
#define BDM_TAKT_HZ (BDM_TAKT_MHZ * 1000000u)
_Static_assert(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ == BDM_TAKT_MHZ, "Die Bitzeiten rechnen mit dem vollen CPU-Takt");

#define BDM_SCHNELL
#define BDM_SCHNELL_INLINE inline __attribute__((always_inline))

static inline __attribute__((always_inline)) uint32_t bdm_takt(void)
{
    return esp_cpu_get_cycle_count();
}

static inline __attribute__((always_inline)) void bdm_warte_bis(uint32_t t)
{
    while ((int32_t)(esp_cpu_get_cycle_count() - t) < 0) { }
}

static inline __attribute__((always_inline)) void bdm_low(void)
{
    REG_WRITE(GPIO_ENABLE_W1TS_REG, BIT(BDM_PIN));
}

static inline __attribute__((always_inline)) void bdm_high(void)
{
    REG_WRITE(GPIO_OUT_W1TS_REG, BIT(BDM_PIN));
}

static inline __attribute__((always_inline)) void bdm_los(void)
{
    REG_WRITE(GPIO_ENABLE_W1TC_REG, BIT(BDM_PIN));
    REG_WRITE(GPIO_OUT_W1TC_REG, BIT(BDM_PIN));
}

static inline __attribute__((always_inline)) uint32_t bdm_pegel(void)
{
    return dedic_gpio_cpu_ll_read_in() & 1u;  // Kanal 0, beim Einrichten geprüft
}

static inline __attribute__((always_inline)) uint32_t bdm_sperren(void)
{
#if CONFIG_IDF_TARGET_ESP32C3
    return RV_CLEAR_CSR(mstatus, MSTATUS_MIE) & MSTATUS_MIE;
#else
    return XTOS_SET_INTLEVEL(XCHAL_NUM_INTLEVELS - 1);  // alles außer dem Debugger und NMI
#endif
}

static inline __attribute__((always_inline)) void bdm_freigeben(uint32_t alt)
{
#if CONFIG_IDF_TARGET_ESP32C3
    RV_SET_CSR(mstatus, alt);
#else
    XTOS_RESTORE_INTLEVEL(alt);
#endif
}

void bdm_pause_us(uint32_t us);
void bdm_pull(int richtung);

// Ganz am Anfang: Pin als Eingang ohne Pulls, Pegel lesen, dann low halten. true = Leitung war schon einmal high.
bool bdm_port_start(void);
// In der Aufgabe, die den Kern benutzt: Der Eingang gehört zu dem CPU-Kern, auf dem er eingerichtet wird.
void bdm_port_eingang(void);
