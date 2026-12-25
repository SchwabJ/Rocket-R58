// Sprache am großen Display (n_sprache.h): Seitenbilder aus dem Programm, Merkzettel im NVS, Rechenspeicher im PSRAM
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"

#include "n_sprache.h"
#include "plattform.h"

static const char *TAG = "sprache";

#ifdef N_SEITENBILDER
extern const uint8_t bilder_start[] asm("_binary_seitenbilder_bin_start");
extern const uint8_t bilder_ende[] asm("_binary_seitenbilder_bin_end");
#endif

// NVS-Bereich „n_start“, Schlüssel „display“
static bool merk_lesen(void *ctx, nspr_merk_t *m)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open("n_start", NVS_READONLY, &h) != ESP_OK) return false;
    size_t n = sizeof *m;
    const bool da = nvs_get_blob(h, "display", m, &n) == ESP_OK && n == sizeof *m;
    nvs_close(h);
    return da;
}
static bool merk_schreiben(void *ctx, const nspr_merk_t *m)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open("n_start", NVS_READWRITE, &h) != ESP_OK) return false;
    const bool gut = nvs_set_blob(h, "display", m, sizeof *m) == ESP_OK && nvs_commit(h) == ESP_OK;
    if (!gut) ESP_LOGE(TAG, "NVS nimmt den Merkzettel nicht an");
    nvs_close(h);
    return gut;
}

static void *holen(void *ctx, size_t n) { (void)ctx; return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
static void geben(void *ctx, void *p) { (void)ctx; free(p); }
static void sperren(void *ctx) { (void)ctx; np_sperren(); }
static void freigeben(void *ctx) { (void)ctx; np_freigeben(); }

struct nspr *sprache_starten(struct n_kern *k, struct n_regel *r, struct ndp *d)
{
    const nspr_anbindung_t a = {
#ifdef N_SEITENBILDER
        .bilder = bilder_start, .bilder_n = (size_t)(bilder_ende - bilder_start),
#endif
        .merk_lesen = merk_lesen, .merk_schreiben = merk_schreiben, .holen = holen, .geben = geben, .sperren = sperren, .freigeben = freigeben};
    nspr_t *s = nspr_neu(k, r, d, &a);
    if (!s) ESP_LOGE(TAG, "Kein Speicher: Das große Display bleibt bei seiner Sprache");
    return s;
}
