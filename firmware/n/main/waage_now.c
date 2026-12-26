#include "waage_now.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "direktfunk";

#define SCHLANGE 24                   // gut 2 s Gewichte
#define KANAL_MS 1000
#define WARTEN_MS 50

typedef struct {
    int64_t ms;
    uint8_t mac[6], n, daten[NWP_L_SUCHE];
    int8_t rssi;
} rein_t;
static QueueHandle_t s_rein;          // bleibt bestehen: Der Empfang läuft in der Aufgabe des WLAN und könnte gerade darin schreiben
static bool s_an;
static int64_t s_kanal_ms;

// Aufgabe des WLAN: nur kopieren. Ist die Schlange voll, fällt das Paket weg
static void empfang(const esp_now_recv_info_t *i, const uint8_t *d, int n)
{
    rein_t r;
    if (n < 4 || n > (int)sizeof r.daten || d[0] != 'W' || d[1] != 'G') return;
    r.ms = esp_timer_get_time() / 1000;
    memcpy(r.mac, i->src_addr, 6);
    memcpy(r.daten, d, (size_t)n);
    r.n = (uint8_t)n;
    r.rssi = (int8_t)i->rx_ctrl->rssi;
    xQueueSend(s_rein, &r, 0);
}

bool wnow_an(void)
{
    if (s_an) return true;
    if (!s_rein) s_rein = xQueueCreateWithCaps(SCHLANGE, sizeof(rein_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_rein) return false;
    esp_err_t f = esp_now_init();
    if (f == ESP_OK) {
        f = esp_now_register_recv_cb(empfang);
        if (f != ESP_OK) esp_now_deinit();
    }
    if (f != ESP_OK) {
        ESP_LOGE(TAG, "nicht gestartet: %s", esp_err_to_name(f));
        return false;
    }
    xQueueReset(s_rein);
    s_kanal_ms = 0;
    return s_an = true;
}

void wnow_aus(void)
{
    if (!s_an) return;
    s_an = false;
    esp_now_unregister_recv_cb();
    esp_now_deinit();
}

static void senden(const nwn_paket_t *p)
{
    if (!esp_now_is_peer_exist(p->mac)) {
        esp_now_peer_info_t g = {.ifidx = WIFI_IF_STA};   // Kanal 0: der des Routers
        memcpy(g.peer_addr, p->mac, 6);
        if (esp_now_add_peer(&g) == ESP_ERR_ESPNOW_FULL) {   // beim Suchen kann viel antworten: Die ältesten weichen
            esp_now_peer_info_t alt;
            if (esp_now_fetch_peer(true, &alt) == ESP_OK) esp_now_del_peer(alt.peer_addr);
            esp_now_add_peer(&g);
        }
    }
    esp_now_send(p->mac, p->daten, p->n);   // geht es schief, wiederholt der Kern oder die Waage
}

void wnow_runde(nwn_t *n, nww_t *w, int warten_ms)
{
    if (!s_an) {
        if (warten_ms) vTaskDelay(pdMS_TO_TICKS(warten_ms));
        return;
    }
    const int64_t jetzt = esp_timer_get_time() / 1000;
    if (!s_kanal_ms || jetzt - s_kanal_ms >= KANAL_MS) {   // der Router darf ihn wechseln
        // Ohne Router sucht das WLAN ihn auf allen Kanälen: Dann den letzten weiter nennen, nicht den zufällig gerade eingestellten
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) n->kanal = ap.primary <= 13 ? ap.primary : 0;
        s_kanal_ms = jetzt;
    }
    rein_t r;
    for (int i = 0; i < SCHLANGE && xQueueReceive(s_rein, &r, i ? 0 : pdMS_TO_TICKS(warten_ms)); i++) nwn_rein(n, w, r.ms, r.mac, r.daten, r.n, r.rssi);
    nwn_takt(n, w, esp_timer_get_time() / 1000);
    nwn_paket_t p;
    while (nwn_aus(n, &p)) senden(&p);
}

const char *wnow_lauf(nwn_t *n, nww_t *w, const wtcp_umfeld_t *u)
{
    if (!wnow_an()) return "nicht_erreichbar";
    nww_getrennt(w);
    w->fehler = NULL;
    const char *grund = NULL;
    while (u->takt(u->ctx)) {
        wnow_runde(n, w, WARTEN_MS);
        if (!nww_takt(w, u->uhr(u->ctx))) {
            grund = w->fehler;
            break;
        }
    }
    nww_getrennt(w);
    return grund;
}
