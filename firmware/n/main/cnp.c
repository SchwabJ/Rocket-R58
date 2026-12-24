// CNP am ESP32-S3-Zero: Pin, Aufgabe, NVS und Funk für n_cnp. BKGD liegt an GPIO10 (bdm_port.h), auf der Trägerplatine frei und
// als Pad erreichbar (hardware/traegerplatine_zero/pins.md). Drei direkte Drähte und die Brücke GPIO10–GND wie am 22.12.2026.
//
// Die Aufgabe läuft auf Kern 1: Funk und Webserver liegen auf Kern 0. Jeder Befehl an den Chip läuft mit gesperrten Unterbrechungen
// (rund 200 µs) aus dem internen RAM. Dazwischen darf Kern 0 den Flash benutzen: Er wartet dafür auf Kern 1.
#include "cnp.h"

#include "sdkconfig.h"

#if CONFIG_N_BOARD_TRAEGER_ZERO
#include "bdm_port.h"
#include "board.h"
#include "driver/dedic_gpio.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "n_cnp.h"
#include "nvs.h"
#include "plattform.h"

static const char *TAG = "cnp";
static n_cnp_t s_cnp;
static TaskHandle_t s_aufgabe;

#if N_CNP_ABBILD
extern const uint8_t cnp_bild[] asm("_binary_cnp_abbild_bin_start");
extern const uint8_t cnp_bild_ende[] asm("_binary_cnp_abbild_bin_end");
#endif

// ------------------------------------------------------------------ NVS
static void nvs_text(const char *name, char *ziel, size_t n)
{
    nvs_handle_t h;
    ziel[0] = 0;
    if (nvs_open("cnp", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_str(h, name, ziel, &n) != ESP_OK) ziel[0] = 0;
    nvs_close(h);
}

static bool nvs_schreiben(const char *name, const char *text, int64_t zeit)
{
    nvs_handle_t h;
    if (nvs_open("cnp", NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t e = text ? nvs_set_str(h, name, text) : nvs_erase_key(h, name);
    if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK;
    if (e == ESP_OK && text && zeit) e = nvs_set_i64(h, "probe_zeit", zeit);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    if (e != ESP_OK) ESP_LOGE(TAG, "NVS %s: %s", name, esp_err_to_name(e));
    return e == ESP_OK;
}

// ------------------------------------------------------------------ Plattform
static bool versorgt(void *x)
{
    (void)x;
    return leitung_versorgt();
}
static void anstossen(void *x) { (void)x; xTaskNotifyGive(s_aufgabe); }
static int64_t wanduhr(void *x) { (void)x; return np_ms(); }  // immer unter der Kern-Sperre gerufen
static void sperren(void *x) { (void)x; np_sperren(); }
static void freigeben(void *x) { (void)x; np_freigeben(); }
static void atmen(void *x) { (void)x; vTaskDelay(1); }
static bool merken(void *x, const char *chip) { (void)x; return nvs_schreiben("angefangen", chip, 0); }
static bool probe_merken(void *x, const char *chip, int64_t zeit) { (void)x; return nvs_schreiben("probe", chip, zeit); }

static bool eingang(void)  // gehört zu dem CPU-Kern, auf dem er eingerichtet wird, und muss Kanal 0 sein (bdm_port.h)
{
    static const int pin[] = {BDM_PIN};
    const dedic_gpio_bundle_config_t c = {.gpio_array = pin, .array_size = 1, .flags = {.in_en = 1}};
    dedic_gpio_bundle_handle_t b;
    uint32_t kanal = 1;
    return dedic_gpio_new_bundle(&c, &b) == ESP_OK && dedic_gpio_get_in_offset(b, &kanal) == ESP_OK && kanal == 0;
}

static void gescheitert(const char *text)
{
    np_sperren();
    nc_gescheitert(&s_cnp, text);
    np_freigeben();
    ESP_LOGE(TAG, "%s", text);
}

static void aufgabe(void *x)
{
    (void)x;
    const bool da = eingang();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!da) {
            gescheitert("Der Eingang für BKGD ließ sich nicht einrichten.");
            continue;
        }
        if (s_cnp.art == NC_ANSEHEN) {
            nc_lauf(&s_cnp);
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(1500));  // die Antwort noch hinauslassen
        if (cnp_funk_aus()) {
            vTaskDelay(pdMS_TO_TICKS(500));  // 3,3 V beruhigen
            nc_lauf(&s_cnp);
        } else gescheitert("Nichts verändert. Das WLAN ließ sich nicht abschalten.");
        cnp_funk_an();
    }
}

// Ohne Strom aus der Maschine: Steckt die Brücke (oder ist ein Chip angefangen), hält ab jetzt der Zero BKGD low
static void pin_start(void)
{
    const gpio_config_t c = {.pin_bit_mask = BIT64(BDM_PIN), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_DISABLE,
                             .pull_down_en = GPIO_PULLDOWN_DISABLE, .intr_type = GPIO_INTR_DISABLE};
    gpio_config(&c);
    if (versorgt(NULL)) return;
    bdm_pull(1);
    esp_rom_delay_us(200);
    const bool low = gpio_get_level(BDM_PIN) == 0;
    bdm_pull(0);
    bdm_port_start();
    nc_start(&s_cnp, low || s_cnp.angefangen[0] != 0);
}

void cnp_start(void)
{
    static const nc_plattform_t pf = {.versorgt = versorgt, .anstossen = anstossen, .wanduhr_ms = wanduhr, .sperren = sperren, .freigeben = freigeben,
                                      .atmen = atmen, .merken = merken, .probe_merken = probe_merken};
    char angefangen[NC_CHIP], probe[NC_CHIP];
    nc_abbild_t a = {0};
#if N_CNP_ABBILD
    if (!nc_abbild_lesen(cnp_bild, (size_t)(cnp_bild_ende - cnp_bild), &a)) ESP_LOGE(TAG, "Abbild für CNP beschädigt");
#endif
    nvs_text("angefangen", angefangen, sizeof angefangen);
    nvs_text("probe", probe, sizeof probe);
    n_cnp_neu(&s_cnp, &pf, &a, angefangen, probe);
    if (xTaskCreatePinnedToCore(aufgabe, "cnp", 6144, NULL, 10, &s_aufgabe, 1) != pdPASS) {
        ESP_LOGE(TAG, "Aufgabe nicht angelegt, kein CNP");
        return;
    }
    np_sperren();
    pin_start();
    n_cnp_anbinden(g_kern, &s_cnp);
    np_freigeben();
}

#else
void cnp_start(void) {}
#endif
