// Der Weg ins Einrichtungsnetz einer Meross-Steckdose und zurück, nach dem Muster von cnp_funk.cpp.
//
// Der WLAN-Treiber behält seine Einstellung im NVS, und CHIP liest dort nach, welches Netz hinterlegt ist. Deshalb:
//   hin:     Matter die Hand vom WLAN nehmen, Speicher des Treibers auf RAM, erst dann das fremde Netz einstellen
//   zurück:  WLAN aus, das gesicherte Heimnetz noch im RAM einstellen, Speicher zurück auf Flash, erst dann Matter wieder machen lassen
// Das NVS wird dabei nie beschrieben: Auch nach einem Absturz oder Stromausfall mittendrin verbindet sich der ESP mit dem Heimnetz.
#include "anlern_funk.h"

#include <cstring>

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <platform/CHIPDeviceLayer.h>

#include "cnp.h"
#include "n_api_flash.h"
#include "n_muehle_krypt.h"
#include "plattform.h"

using namespace chip;
using namespace chip::DeviceLayer;

static const char *TAG = "anlernen";
static volatile bool s_unterwegs;
static wifi_config_t s_heim;                       // unter der CHIP-Sperre, nur solange s_unterwegs
static char s_ziel[33];
static esp_timer_handle_t s_frist, s_notaus;
static volatile int64_t s_notaus_us;               // erst danach neu starten, vorher nur nachsehen, ob er schon daheim ist

// Sieht alle 5 s nach und beendet sich von selbst, sobald er daheim ist: Ein Ausfall des Routers danach ist kein Grund für einen Neustart
static bool notaus_stellen(int ms)
{
    esp_timer_stop(s_notaus);
    s_notaus_us = esp_timer_get_time() + ms * 1000LL;
    return esp_timer_start_periodic(s_notaus, 5000000ULL) == ESP_OK;
}

bool anlern_funk_unterwegs(void) { return s_unterwegs; }

// Unter der CHIP-Sperre
static void zurueck()
{
    if (!s_unterwegs) return;
    esp_wifi_stop();
    const bool ok = esp_wifi_set_config(WIFI_IF_STA, &s_heim) == ESP_OK && esp_wifi_set_storage(WIFI_STORAGE_FLASH) == ESP_OK && esp_wifi_start() == ESP_OK;
    s_unterwegs = false;
    nmu_wischen(&s_heim, sizeof s_heim);
    if (!ok || ConnectivityMgr().SetWiFiStationMode(ConnectivityManager::kWiFiStationMode_Enabled) != CHIP_NO_ERROR) {
        ESP_LOGE(TAG, "WLAN kommt nicht zurück, Neustart");
        esp_restart();                             // im NVS steht das Heimnetz
    }
    esp_timer_stop(s_frist);
    notaus_stellen(ANLERN_HEIMWEG_MS);             // ob das Heimnetz auch wirklich kam
}

static void frist(void *)
{
    if (!s_unterwegs) return;
    ESP_LOGW(TAG, "Frist abgelaufen, zurück ins WLAN");
    (void)PlatformMgr().ScheduleWork([](intptr_t) { zurueck(); });   // sonst greift der Notausgang
}

static void notaus(void *)
{
    if (anlern_funk_daheim()) {
        esp_timer_stop(s_notaus);
        return;
    }
    if (esp_timer_get_time() < s_notaus_us) return;
    // Nie mitten in ein Update hinein. n_kern_belegt liest nur Merker: Auf die Kern-Sperre darf der Zeitgeber nicht warten
    if (cnp_funk_ruht() || n_kern_belegt(g_kern)) {
        s_notaus_us = esp_timer_get_time() + ANLERN_HEIMWEG_MS * 1000LL;
        return;
    }
    ESP_LOGE(TAG, "WLAN kommt nicht zurück, Neustart");
    esp_restart();
}

bool anlern_funk_start(void)
{
    esp_timer_create_args_t a = {};
    a.callback = frist;
    a.name = "anlern_frist";
    if (esp_timer_create(&a, &s_frist) != ESP_OK) return false;
    a.callback = notaus;
    a.name = "anlern_notaus";
    return esp_timer_create(&a, &s_notaus) == ESP_OK;
}

static bool adresse(esp_ip4_addr_t *ip)
{
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t i;
    if (!sta || esp_netif_get_ip_info(sta, &i) != ESP_OK || !i.ip.addr) return false;
    *ip = i.ip;
    return true;
}

bool anlern_funk_daheim(void)
{
    wifi_ap_record_t ap;
    esp_ip4_addr_t ip;
    return !s_unterwegs && esp_wifi_sta_get_ap_info(&ap) == ESP_OK && adresse(&ip);
}

bool anlern_funk_heim(nma_heim_t *h)
{
    wifi_config_t c = {};
    wifi_mode_t m = WIFI_MODE_NULL;
    esp_ip4_addr_t ip;
    memset(h, 0, sizeof *h);
    if (!anlern_funk_daheim() || cnp_funk_ruht() || !matter_n_wlan_ruhig() || esp_wifi_get_mode(&m) != ESP_OK || m != WIFI_MODE_STA || !adresse(&ip) ||
        esp_wifi_get_config(WIFI_IF_STA, &c) != ESP_OK || !c.sta.ssid[0])
        return false;
    memcpy(h->ssid, c.sta.ssid, sizeof c.sta.ssid);
    memcpy(h->passwort, c.sta.password, sizeof c.sta.password);
    nmu_wischen(&c, sizeof c);
    esp_ip4addr_ntoa(&ip, h->ip, sizeof h->ip);
    return true;
}

int anlern_funk_suchen(const char *name, nma_netz_t *n, int max)
{
    wifi_scan_config_t c = {};
    uint8_t ssid[33] = {};
    if (name) {
        strlcpy(reinterpret_cast<char *>(ssid), name, sizeof ssid);
        c.ssid = ssid;
    }
    c.show_hidden = true;
    for (int i = 0; esp_wifi_scan_start(&c, true) != ESP_OK; i++) {   // es läuft schon eine Suche oder ein Verbindungsversuch
        if (i >= 4) return -1;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    int da = 0;
    wifi_ap_record_t ap;
    while (esp_wifi_scan_get_ap_record(&ap) == ESP_OK) {              // einzeln: kein Platz für alle auf dem Stapel
        const bool meross = nma_netz_ok(reinterpret_cast<const char *>(ap.ssid));
        nma_netz_t e = {};
        if (!meross && (ap.ssid[0] || !nma_vermuten(ap.bssid, e.ssid))) continue;
        if (da >= max) continue;
        if (meross) memcpy(e.ssid, ap.ssid, sizeof e.ssid);
        memcpy(e.bssid, ap.bssid, sizeof e.bssid);
        e.kanal = ap.primary;
        e.rssi = ap.rssi;
        e.offen = ap.authmode == WIFI_AUTH_OPEN;
        e.verborgen = !meross;
        n[da++] = e;
    }
    esp_wifi_clear_ap_list();
    return da;
}

bool anlern_funk_hin(const nma_netz_t *n, int frist_ms)
{
    wifi_config_t c = {};
    PlatformMgr().LockChipStack();
    bool ok = !s_unterwegs && !cnp_funk_ruht() && esp_wifi_get_config(WIFI_IF_STA, &s_heim) == ESP_OK && s_heim.sta.ssid[0];
    if (ok) {
        // Erst die Zeitgeber: Ab hier kommt er in jedem Fall zurück
        ok = esp_timer_start_once(s_frist, ANLERN_FRIST_MS * 1000ULL) == ESP_OK;
        ok = notaus_stellen(ANLERN_FRIST_MS + ANLERN_NEUSTART_MS) && ok;
    }
    if (ok) {
        strlcpy(s_ziel, n->ssid, sizeof s_ziel);
        s_unterwegs = true;                        // vor dem Abschalten: hotspot_pruefen läuft im selben Faden und sieht es
        memcpy(c.sta.ssid, n->ssid, strnlen(n->ssid, sizeof c.sta.ssid));
        c.sta.threshold.authmode = WIFI_AUTH_OPEN;
        c.sta.channel = n->kanal;                  // dort zuerst suchen
        memcpy(c.sta.bssid, n->bssid, sizeof c.sta.bssid);
        c.sta.bssid_set = true;                    // genau das geprüfte Gerät, kein anderes mit demselben Namen
        ok = ConnectivityMgr().SetWiFiStationMode(ConnectivityManager::kWiFiStationMode_ApplicationControlled) == CHIP_NO_ERROR &&
             esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK && esp_wifi_stop() == ESP_OK && esp_wifi_set_config(WIFI_IF_STA, &c) == ESP_OK && esp_wifi_start() == ESP_OK;
    } else {
        esp_timer_stop(s_frist);
        esp_timer_stop(s_notaus);
    }
    PlatformMgr().UnlockChipStack();
    const int64_t bis = esp_timer_get_time() / 1000 + frist_ms;
    int64_t neu = 0;
    while (ok && s_unterwegs && esp_timer_get_time() / 1000 < bis) {
        wifi_ap_record_t ap;
        esp_ip4_addr_t ip;
        const bool da = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
        if (da && !strncmp(reinterpret_cast<const char *>(ap.ssid), s_ziel, 32) && !memcmp(ap.bssid, n->bssid, sizeof ap.bssid) && adresse(&ip) && esp_ip4_addr1(&ip) == 10 && esp_ip4_addr2(&ip) == 10 &&
            esp_ip4_addr3(&ip) == 10)
            return true;                           // 10.10.10.x: eine Adresse von ihr, keine übrige von zu Hause
        const int64_t ms = esp_timer_get_time() / 1000;
        if (!da && ms >= neu && esp_wifi_connect() == ESP_OK) neu = ms + 5000;   // so lange hat ein Versuch Zeit
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    return false;
}

void anlern_funk_zurueck(void)
{
    PlatformMgr().LockChipStack();
    zurueck();
    PlatformMgr().UnlockChipStack();
}
