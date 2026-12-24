// Verbindung zum Regelrechner (STM32G071) auf der Ersatzplatine, nur für dieses Board (boards/ersatzplatine.h).
// Ausnahme: regel_job_abwarten am Ende der Datei braucht auch die Trägerplatine (eigene Software auf der Originalplatine).
//
// Die Logik liegt plattformneutral im Kern (n_regel.c: HALLO, HERZ, Wiederholungen, Einstellungs-Cache; n_regel_kern.c:
// Werte in den Kern; n_stm_flash.c: Update über den Bootloader nach AN3155). Hier nur:
//   - UART (115200 8N1, GPIO-Matrix, Pins aus der Board-Datei) und eine Aufgabe, die alle 10 ms die empfangenen Bytes
//     unter der Kern-Sperre in n_regel_rein/n_regel_schritt gibt. Gesendet wird aus der Sperre heraus in den
//     UART-Puffer (kein Warten, solange der Puffer nicht voll ist; 1 KB bei Rahmen unter 100 Byte).
//   - die Pins BOOT0 (GPIO21) und NRST (GPIO38) und die UART-Umschaltung auf 8E1 für den Flasher,
//   - das Abbild des STM32 (firmware/regel/build/regel.bin), falls es beim Konfigurieren des Builds existiert,
//   - die Entscheidung, wann geflasht wird: auf Anforderung per REST (POST /api/v1/regel/stm32/update) oder automatisch
//     einmal je Start von N, wenn das Abbild vom laufenden abweicht, der STM32 im Standby ist und beide Kessel unter 60 °C
//     haben (nsf_auto_pruefen). Der Flasher läuft in dieser Aufgabe OHNE Kern-Sperre (er braucht Sekunden); in der Zeit
//     ist n_regel stumm (n_regel_ruhe), und der Kern sieht den STM32 nach 3 s als still.
#include "board.h"

#if N_BOARD_BETRIEB == N_BETRIEB_ERSATZ

#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "n_regel.h"
#include "n_stm_flash.h"
#include "plattform.h"

#define BAUD 115200
#define TAKT_MS 10
#define AUTO_PRUEFEN_MS 2000    // so oft wird der Auto-Update-Entscheid neu geprüft
#define AUTO_START_MS 15000     // frühestens so lange nach dem Start von N (STM32 hat sich gemeldet, Einstellungen gelesen)

static const char *TAG = "regel";
static const uart_port_t PORT = (uart_port_t)N_UART_REGEL;

static n_regel_t s_regel;
static nsf_t s_flash;
static volatile uint32_t s_bytes;
static volatile bool s_verbunden;
static int s_auto_versuche;
static bool s_uart_da;

#ifdef N_STM32_ABBILD
extern const uint8_t abbild_start[] asm("_binary_regel_bin_start");
extern const uint8_t abbild_ende[] asm("_binary_regel_bin_end");
#endif

static int64_t mono_ms(void) { return esp_timer_get_time() / 1000; }

// ------------------------------------------------------------------ Senden aus n_regel
static void senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    // Während des Updates gehört die UART dem Flasher (8E1): kein Protokollrahmen darf dazwischenkommen. Läuft immer unter
    // der Kern-Sperre, das Lesen des Merkers ist deshalb sicher.
    if (s_uart_da && !s_regel.flash_ruhe) uart_write_bytes(PORT, d, n);
}

void regel_vorbereiten(n_plattform_t *pf)
{
    n_regel_init(&s_regel, senden, NULL, N_S3_VERSION, (uint8_t)esp_random());
#ifdef N_STM32_ABBILD
    // regel.bin = Abbild + 4 Byte CRC32: verglichen wird mit diesen 4 Byte, nicht mit dem CRC über die ganze Datei
    s_regel.abbild_groesse = (uint32_t)(abbild_ende - abbild_start);
    s_regel.abbild_da = nsf_abbild_kennung(abbild_start, s_regel.abbild_groesse, &s_regel.abbild_crc);
    if (!s_regel.abbild_da) ESP_LOGE(TAG, "eingebettetes STM32-Abbild ohne gültigen CRC am Ende: Update gesperrt");
#endif
    pf->sendeweg = n_kern_regel_sendeweg(&s_regel);
}

// ------------------------------------------------------------------ Hardware für den Flasher
static void h_boot0(void *c, bool hoch)
{
    (void)c;
    gpio_set_level(N_PIN_STM_BOOT0, hoch ? 1 : 0);
}
static void h_nrst(void *c, bool reset)
{
    (void)c;
    gpio_set_level(N_PIN_STM_NRST, reset ? 1 : 0);   // high = N-FET an = NRST low
}
static void h_uart_modus(void *c, bool gerade)
{
    (void)c;
    uart_wait_tx_done(PORT, pdMS_TO_TICKS(100));
    uart_set_parity(PORT, gerade ? UART_PARITY_EVEN : UART_PARITY_DISABLE);
    uart_flush_input(PORT);
}
static void h_leeren(void *c)
{
    (void)c;
    uart_flush_input(PORT);
}
static void h_senden(void *c, const uint8_t *d, size_t n)
{
    (void)c;
    uart_write_bytes(PORT, d, n);
    uart_wait_tx_done(PORT, pdMS_TO_TICKS(1000));
}
static size_t h_lesen(void *c, uint8_t *d, size_t n, uint32_t timeout_ms)
{
    (void)c;
    int r = uart_read_bytes(PORT, d, n, pdMS_TO_TICKS(timeout_ms) + 1);
    return r > 0 ? (size_t)r : 0;
}
static void h_warten(void *c, uint32_t ms)
{
    (void)c;
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}
static int64_t h_zeit(void *c)
{
    (void)c;
    return mono_ms();
}
static void h_fortschritt(void *c, int prozent, const char *text)
{
    (void)c;
    np_sperren();
    if (prozent >= 0) s_regel.flash_prozent = prozent;
    snprintf(s_regel.flash_text, sizeof s_regel.flash_text, "%.63s", text);
    np_freigeben();
    ESP_LOGI(TAG, "Update %d %%: %s", prozent, text);
}
static const nsf_hal_t HAL __attribute__((unused)) = {NULL, h_boot0, h_nrst, h_uart_modus, h_leeren, h_senden, h_lesen, h_warten, h_zeit, h_fortschritt};

// Ein Durchgang der Verbindung: Bytes lesen (wartet bis zu TAKT_MS), unter der Kern-Sperre verarbeiten und den Takt geben
static void zug(void)
{
    uint8_t buf[128];
    const int n = uart_read_bytes(PORT, buf, sizeof buf, pdMS_TO_TICKS(TAKT_MS) + 1);
    const int64_t ms = mono_ms();
    np_sperren();
    if (n > 0) {
        s_bytes += (uint32_t)n;
        n_regel_rein(&s_regel, buf, (size_t)n, ms);
    }
    n_regel_schritt(&s_regel, ms);
    s_verbunden = n_regel_verbunden(&s_regel);
    np_freigeben();
}

// Update abbrechen, bevor der Flasher läuft
static void flash_abbruch(const char *text)
{
    np_sperren();
    s_regel.flash_prozent = -1;
    s_regel.flash_wunsch = false;
    s_regel.flash_erzwingen = false;
    s_regel.flash_start = 0;
    snprintf(s_regel.flash_text, sizeof s_regel.flash_text, "%.63s", text);
    np_freigeben();
    ESP_LOGW(TAG, "STM32-Update: %s", text);
}

// Update ausführen (aus der Aufgabe, ohne Kern-Sperre)
static void flashen(nsf_start_t start)
{
#ifdef N_STM32_ABBILD
    if (start == NSF_START_BEFEHL) {
        // Erst BEFEHL BOOTLOADER senden und die ANTWORT abwarten: Der STM32 springt danach über einen Software-Reset in den
        // Systemspeicher. Erst wenn er „ok“ geantwortet hat, übernimmt der Flasher (wartet 100 ms, sendet 0x7F, kein NRST).
        np_sperren();
        const uint32_t job = n_regel_befehl(&s_regel, RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE, 0);
        s_regel.flash_prozent = 0;
        snprintf(s_regel.flash_text, sizeof s_regel.flash_text, "BEFEHL BOOTLOADER");
        np_freigeben();
        int erg = job ? -1 : NRG_E_ZEIT;
        for (int i = 0; i < 200 && erg < 0; i++) {   // höchstens ≈ 2 s
            zug();
            np_sperren();
            const nrg_job_t *j = n_regel_job(&s_regel, job);
            if (!j) erg = NRG_E_ZEIT;
            else if (j->stand == NRG_J_FERTIG) erg = j->ergebnis;
            np_freigeben();
        }
        if (erg != RR_OK) {
            char t[64];
            snprintf(t, sizeof t, "BEFEHL BOOTLOADER: %s", n_regel_ergebnis_text(erg < 0 ? NRG_E_ZEIT : erg));
            flash_abbruch(t);
            return;
        }
    }
    np_sperren();
    n_regel_ruhe(&s_regel, true);
    s_regel.flash_prozent = 0;
    np_freigeben();
    const nsf_ergebnis_t e = nsf_flashen(&s_flash, &HAL, start, abbild_start, s_regel.abbild_groesse);
    np_sperren();
    n_regel_ruhe(&s_regel, false);   // danach beginnt die Verbindung neu mit HALLO
    s_regel.flash_prozent = -1;
    s_regel.flash_wunsch = false;
    s_regel.flash_erzwingen = false;
    s_regel.flash_start = 0;
    snprintf(s_regel.flash_text, sizeof s_regel.flash_text, "%.63s", s_flash.text);
    np_freigeben();
    if (e == NSF_OK) ESP_LOGI(TAG, "STM32 aktualisiert");
    else ESP_LOGW(TAG, "STM32-Update fehlgeschlagen: %s", s_flash.text);
#else
    (void)start;
    np_sperren();
    s_regel.flash_wunsch = false;
    snprintf(s_regel.flash_text, sizeof s_regel.flash_text, "%s", nsf_ergebnis_text(NSF_KEIN_ABBILD));
    np_freigeben();
#endif
}

// ------------------------------------------------------------------ Aufgabe
static void aufgabe(void *arg)
{
    (void)arg;
    const int64_t start_ms = mono_ms();
    int64_t auto_ms = 0;
    for (;;) {
        zug();   // wartet bis zu TAKT_MS auf Bytes
        const int64_t ms = mono_ms();
        bool wunsch = false, wunsch_start_auto = true;
        nsf_start_t start = NSF_START_RESET;
        bool auto_ja = false;

        np_sperren();
        const bool verbunden = s_verbunden && s_regel.hallo_da;
        if (s_regel.flash_wunsch) {
            wunsch = true;
            switch (s_regel.flash_start) {
            case 1: start = NSF_START_OHNE_RESET; wunsch_start_auto = false; break;
            case 2: start = NSF_START_RESET; wunsch_start_auto = false; break;
            case 3: start = NSF_START_BEFEHL; wunsch_start_auto = false; break;
            default: break;
            }
            // Startart nach Lage: meldet sich der STM32, läuft seine Anwendung (BOOT0 + NRST). Sonst ist der Chip vermutlich
            // leer (BOOT0 wirkt dann nicht, und NRST würde den leeren Zustand verlieren): nur 0x7F, ohne Reset.
            if (wunsch_start_auto) start = verbunden ? NSF_START_RESET : NSF_START_OHNE_RESET;
            // Ist die Maschine inzwischen am Arbeiten, nichts tun (die REST-Prüfung lag schon etwas zurück)
            if (verbunden && s_regel.status_da) {
                const int z = s_regel.status.zustand;
                if (z == RR_Z_BEZUG || z == RR_Z_SPUELEN || z == RR_Z_ENTKALKEN || z == RR_Z_FUELLEN) {
                    s_regel.flash_wunsch = false;
                    snprintf(s_regel.flash_text, sizeof s_regel.flash_text, "Update abgebrochen: Maschine arbeitet");
                    wunsch = false;
                }
            }
        } else if (ms - start_ms > AUTO_START_MS && ms - auto_ms >= AUTO_PRUEFEN_MS && s_regel.stufe == NRG_BEREIT) {
            auto_ms = ms;
            const nsf_auto_t a = nsf_auto_pruefen(s_regel.abbild_da, s_regel.abbild_crc, s_regel.hallo_da, &s_regel.hallo,
                                                  s_regel.status_da && n_regel_status_alter(&s_regel) < 1000, &s_regel.status,
                                                  s_auto_versuche);
            auto_ja = a == NSF_AUTO_JA;
            if (auto_ja) ESP_LOGI(TAG, "Abbild weicht ab (CRC %08lx, Regelrechner meldet %08lx): Update im Standby",
                                  (unsigned long)s_regel.abbild_crc, (unsigned long)s_regel.hallo.bild_crc);
        }
        np_freigeben();

        if (wunsch) {
            flashen(start);
        } else if (auto_ja) {
            s_auto_versuche++;
            flashen(NSF_START_RESET);
        }
    }
}

void regel_start(n_kern_t *k)
{
    const gpio_config_t g = {
        .pin_bit_mask = (1ULL << N_PIN_STM_BOOT0) | (1ULL << N_PIN_STM_NRST),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_set_level(N_PIN_STM_BOOT0, 0);
    gpio_set_level(N_PIN_STM_NRST, 0);
    gpio_config(&g);
    gpio_set_level(N_PIN_STM_BOOT0, 0);   // low = Anwendung booten
    gpio_set_level(N_PIN_STM_NRST, 0);    // low = FET aus = kein Reset

    const uart_config_t cfg = {
        .baud_rate = BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(PORT, 1024, 1024, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(PORT, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(PORT, N_PIN_REGEL_TX, N_PIN_REGEL_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    s_uart_da = true;
    nsf_init(&s_flash);
    np_sperren();
    n_kern_regel_anbinden(k, &s_regel);
    np_freigeben();
    xTaskCreate(aufgabe, "regel", 6144, NULL, 10, NULL);
    ESP_LOGI(TAG, "Regel-UART%d: TX GPIO %d, RX GPIO %d, BOOT0 GPIO %d, NRST GPIO %d, Abbild %s", (int)PORT, N_PIN_REGEL_TX,
             N_PIN_REGEL_RX, N_PIN_STM_BOOT0, N_PIN_STM_NRST, s_regel.abbild_da ? "eingebettet" : "keins");
}

uint32_t regel_bytes(void) { return s_bytes; }
bool regel_verbunden(void) { return s_verbunden; }

#endif   // N_BETRIEB_ERSATZ

#if N_BOARD_BETRIEB == N_BETRIEB_ERSATZ || N_PLATINE_WAEHLBAR
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "plattform.h"

// Für web.c: Auftrag der letzten REST-Anfrage abwarten, ohne die Kern-Sperre zu halten
// (nach n_kern_api mit Status 202 und n_kern_regel_job > 0). Liefert den Status der Antwort.
int regel_job_abwarten(n_kern_t *k, uint32_t job, n_json_t *aus)
{
    int status = 0;
    for (int i = 0; i < 80; i++) {   // 80 × 25 ms = 2 s (Wiederholungen des Auftrags: 3 × 100 ms + Reserve)
        np_sperren();
        status = n_kern_regel_job_antwort(k, job, aus);
        np_freigeben();
        if (status != 0) return status;
        vTaskDelay(pdMS_TO_TICKS(25) + 1);
    }
    return 0;
}

#endif
