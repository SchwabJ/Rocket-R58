// Daten über Neustarts (Bezüge, Aufheizungen, Tage, Verlauf; Kern: n_speicher.c) im Flash hinter der
// Partitionstabelle. Der Bereich gehört zu keiner Partition, deshalb bleibt die Tabelle, wie sie ist, und ein Update
// per WLAN (OTA) reicht. Vor der Freigabe wird geprüft, dass der Chip groß genug ist und keine Partition den Bereich
// berührt; sonst bleibt alles nur im RAM.
//   Der kleine Bau (ESP32-C3):  0x3E0000 … 0x400000 (128 KB hinter ota_1)
//   N (S3, 8 MB):            0x726000 … 0x800000 (872 KB hinter fctry)
// Schreiben und Löschen über esp_flash (wie NVS): kurz ohne Cache; die UART-Interrupts liegen dafür im IRAM
// (CONFIG_UART_ISR_IN_IRAM), damit beim Durchreichen kein Byte verloren geht.
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "plattform.h"

static const char *TAG = "daten";
static uint32_t s_adr;

static bool lesen(void *ctx, uint32_t v, void *d, uint32_t n)
{
    return esp_flash_read(NULL, d, s_adr + v, n) == ESP_OK;
}

static bool schreiben(void *ctx, uint32_t v, const void *d, uint32_t n)
{
    return esp_flash_write(NULL, d, s_adr + v, n) == ESP_OK;
}

static bool loeschen(void *ctx, uint32_t v)
{
    return esp_flash_erase_region(NULL, s_adr + v, 4096) == ESP_OK;
}

void daten_flash_einrichten(n_plattform_t *pf, uint32_t adr, uint32_t groesse)
{
    uint32_t chip = 0;
    if (esp_flash_get_physical_size(NULL, &chip) != ESP_OK || adr % 4096 || adr + groesse > chip) {
        ESP_LOGW(TAG, "Flash %lu Byte: Bereich 0x%lx+0x%lx passt nicht, Daten nur im RAM", (unsigned long)chip,
                 (unsigned long)adr, (unsigned long)groesse);
        return;
    }
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
    for (; it; it = esp_partition_next(it)) {
        const esp_partition_t *p = esp_partition_get(it);
        if (p->flash_chip == esp_flash_default_chip && p->address < adr + groesse && p->address + p->size > adr) {
            ESP_LOGW(TAG, "Partition %s liegt im Datenbereich, Daten nur im RAM", p->label);
            esp_partition_iterator_release(it);
            return;
        }
    }
    esp_partition_iterator_release(it);
    s_adr = adr;
    pf->speicher_groesse = groesse;
    pf->speicher_lesen = lesen;
    pf->speicher_schreiben = schreiben;
    pf->speicher_loeschen = loeschen;
    ESP_LOGI(TAG, "Daten über Neustarts: Flash 0x%lx … 0x%lx", (unsigned long)adr, (unsigned long)(adr + groesse));
}
