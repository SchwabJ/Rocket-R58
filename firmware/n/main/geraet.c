// Gerät: Einstellungen im NVS, Laufzeitdaten für /api/v1/system, Zeit (SNTP), Status-LED und Taste.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/lock.h>
#include <sys/time.h>
#include <time.h>
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_bt.h"
#include "esp_wifi.h"
#include "led_strip.h"
#include "nvs.h"
#include "anlern_funk.h"
#include "board.h"
#include "n_api_platine.h"
#include "n_geraete.h"
#include "n_uhr.h"
#include "plattform.h"
#include "sdkconfig.h"

static const char *TAG = "geraet";
static const char *NVS_NS = "rocket";
static const char *NVS_EINST = "einst";

#define CODES_FREI_MS (5 * 60 * 1000)     // Kopplungscodes im Web nach kurzem Tastendruck
#define LANG_MS 5000                      // langer Druck: Boot-Schutz zurücksetzen

// ------------------------------------------------------------------ Einstellungen
char *geraet_einstellungen_lesen(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return NULL;
    size_t n = 0;
    char *t = NULL;
    if (nvs_get_blob(h, NVS_EINST, NULL, &n) == ESP_OK && n > 0 && (t = malloc(n + 1)) != NULL) {
        if (nvs_get_blob(h, NVS_EINST, t, &n) == ESP_OK) {
            t[n] = 0;
        } else {
            free(t);
            t = NULL;
        }
    }
    nvs_close(h);
    return t;
}

// Ruft der Kern unter seiner Sperre. Gleicher Inhalt wird nicht erneut geschrieben (Flash schonen).
void geraet_einstellungen_speichern(void *ctx, const char *json)
{
    (void)ctx;
    char *alt = geraet_einstellungen_lesen();
    bool gleich = alt && strcmp(alt, json) == 0;
    free(alt);
    if (gleich) {
        npl_speicher_melden(g_kern, false);   // steht schon so im Flash: ein früherer Fehler ist erledigt
        return;
    }
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_blob(h, NVS_EINST, json, strlen(json));
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    if (e != ESP_OK) ESP_LOGE(TAG, "Einstellungen nicht gespeichert: %s", esp_err_to_name(e));
    npl_speicher_melden(g_kern, e != ESP_OK);   // Fehler 107 der Platinen-API
}

// ------------------------------------------------------------------ Zeit
static volatile bool s_ntp_ok;
static volatile int64_t s_ntp_letzte_ms = N_KEINE;

// Quelle „manuell“: SNTP läuft weiter, stellt die Uhr aber nicht (n_uhr.h). Die Sperre gilt nur für SNTP und Umstellen.
static n_uhr_sntp_t s_sntp;
static _lock_t s_uhr_sperre;

static void uhr_setzen(int64_t ms)
{
    const struct timeval tv = {.tv_sec = (time_t)(ms / 1000), .tv_usec = (suseconds_t)(ms % 1000 * 1000)};
    settimeofday(&tv, NULL);
}

// Ersetzt die schwache Fassung von lwIP (apps/sntp/sntp.c), die die Uhr immer stellt. Läuft in der Aufgabe von TCP/IP.
// Den Sprung meldet np_ms() beim nächsten Zugriff unter der Kern-Sperre
void sntp_sync_time(struct timeval *tv)
{
    const int64_t ms = (int64_t)tv->tv_sec * 1000 + tv->tv_usec / 1000;
    _lock_acquire(&s_uhr_sperre);
    if (n_uhr_sntp_meldung(&s_sntp, ms, esp_timer_get_time() / 1000)) settimeofday(tv, NULL);
    _lock_release(&s_uhr_sperre);
    s_ntp_ok = true;
    s_ntp_letzte_ms = ms;
    sntp_set_sync_status(SNTP_SYNC_STATUS_COMPLETED);
}

void geraet_uhr_quelle(void *ctx, bool manuell)
{
    (void)ctx;
    int64_t ms;
    _lock_acquire(&s_uhr_sperre);
    if (n_uhr_sntp_quelle(&s_sntp, manuell, esp_timer_get_time() / 1000, &ms)) uhr_setzen(ms);
    _lock_release(&s_uhr_sperre);
}

void geraet_uhr_stellen(void *ctx, int64_t ms)
{
    (void)ctx;
    uhr_setzen(ms);
}

void geraet_uhr_zone(void *ctx, const char *posix)
{
    (void)ctx;
    setenv("TZ", posix, 1);
    tzset();
}

void geraet_sntp_start(void)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_N_NTP_SERVER);
    if (esp_netif_sntp_init(&cfg) != ESP_OK) ESP_LOGE(TAG, "SNTP startet nicht");
}

// ------------------------------------------------------------------ Systemdaten
void geraet_system_info(void *ctx, n_system_info_t *i)
{
    (void)ctx;
    static char fw[40], ssid[33], ip[16];
    snprintf(fw, sizeof fw, "n-%s", esp_app_get_description()->version);
    i->fw = fw;
    i->laufzeit_s = esp_timer_get_time() / 1000000;
    i->heap_frei = (int64_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    i->heap_min = (int64_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    size_t ps = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    i->psram_frei = ps > 0 ? (int64_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM) : -1;
    wifi_ap_record_t ap;
    i->wlan_ssid = NULL;
    i->wlan_rssi = 0;
    i->wlan_ip = NULL;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        snprintf(ssid, sizeof ssid, "%s", (const char *)ap.ssid);
        i->wlan_ssid = ssid;
        i->wlan_rssi = ap.rssi;
        esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        esp_netif_ip_info_t info;
        if (sta && esp_netif_get_ip_info(sta, &info) == ESP_OK && info.ip.addr != 0) {
            snprintf(ip, sizeof ip, IPSTR, IP2STR(&info.ip));
            i->wlan_ip = ip;
        }
    }
    wifi_ps_type_t sparen;
    i->wlan_dauernd = esp_wifi_get_ps(&sparen) == ESP_OK ? sparen == WIFI_PS_NONE : -1;
    i->bluetooth = esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_IDLE;
    i->hotspot = matter_n_hotspot();
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP) == ESP_OK) i->hotspot_kennung = (uint16_t)(mac[4] << 8 | mac[5]);   // wie matter_n.cpp
    i->ntp_ok = s_ntp_ok;
    i->ntp_letzte_ms = s_ntp_letzte_ms;
}

// Für das DWIN (dwin.c): dasselbe wie wlan_ip und ntp_ok oben, aber ohne die statischen Puffer von
// geraet_system_info, die schon Takt und Web-Aufrufe beschreiben.
bool geraet_wlan_ok(void)
{
    wifi_ap_record_t ap;
    if (anlern_funk_unterwegs()) return false;   // verbunden, aber mit dem Netz der Steckdose
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t info;
    return sta && esp_netif_get_ip_info(sta, &info) == ESP_OK && info.ip.addr != 0;
}

// Die Uhr stimmt, woher auch immer: aus dem Netz, von Hand oder vom Handy. Sie übersteht einen Neustart ohne Stromausfall
bool geraet_ntp_ok(void) { return time(NULL) >= 1735689600; }   // 1.1.2025
bool geraet_sntp_ok(void) { return s_ntp_ok && !s_sntp.manuell; }

// ------------------------------------------------------------------ Taste
static int64_t s_druck_seit = -1;     // Laufzeit in ms, -1 = nicht gedrückt
static bool s_lang_erledigt;
static int64_t s_codes_bis = -1;

bool geraet_codes_frei(void)
{
    return s_codes_bis >= 0;
}

static void bootschutz_zuruecksetzen(void)
{
    static const char koerper[] = "{\"art\": \"bootschutz_zuruecksetzen\"}";
    n_json_t aus;
    nj_init(&aus, 512);
    int st = n_kern_api(g_kern, "POST", "/api/v1/absicht", NULL, koerper, sizeof koerper - 1, "lokal", &aus);
    ESP_LOGI(TAG, "Taste lang: Boot-Schutz zurücksetzen → %d %s", st, aus.p);
    nj_frei(&aus);
}

void geraet_taste_schritt(int64_t ms)
{
    (void)ms;
    int64_t jetzt = esp_timer_get_time() / 1000;
#if N_PIN_TASTE >= 0
    bool gedrueckt = gpio_get_level(N_PIN_TASTE) == 0;
#else
    bool gedrueckt = false;
#endif
    if (gedrueckt && s_druck_seit < 0) {
        s_druck_seit = jetzt;
        s_lang_erledigt = false;
    } else if (gedrueckt && !s_lang_erledigt && jetzt - s_druck_seit >= LANG_MS) {
        s_lang_erledigt = true;
        bootschutz_zuruecksetzen();
    } else if (!gedrueckt && s_druck_seit >= 0) {
        if (!s_lang_erledigt && jetzt - s_druck_seit >= 50) {
            // Kurz: Kopplungscodes 5 min im Web zeigen, ungekoppelt auch das Kopplungsfenster öffnen
            s_codes_bis = jetzt + CODES_FREI_MS;
            n_kern_matter_codes_frei(g_kern, true);
            matter_n_kopplungsfenster();
            ESP_LOGI(TAG, "Taste kurz: Kopplungscodes für 5 min frei");
        }
        s_druck_seit = -1;
    }
    if (s_codes_bis >= 0 && jetzt >= s_codes_bis) {
        s_codes_bis = -1;
        n_kern_matter_codes_frei(g_kern, false);
    }
}

// ------------------------------------------------------------------ LED
#if N_LED_ART == N_LED_WS2812
static led_strip_handle_t s_led;
#endif

void geraet_start(void)
{
#if N_PIN_TASTE >= 0
    {
        const gpio_config_t g = {
            .pin_bit_mask = 1ULL << N_PIN_TASTE,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&g);
    }
#endif
#if N_LED_ART == N_LED_WS2812 && N_PIN_LED >= 0
    {
        const led_strip_config_t sc = {
            .strip_gpio_num = N_PIN_LED,
            .max_leds = 1,
            .led_model = LED_MODEL_WS2812,
            .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        };
        const led_strip_rmt_config_t rc = {
            .clk_src = RMT_CLK_SRC_DEFAULT,
            .resolution_hz = 10 * 1000 * 1000,
        };
        if (led_strip_new_rmt_device(&sc, &rc, &s_led) != ESP_OK) s_led = NULL;
        if (s_led) led_strip_clear(s_led);
    }
#elif N_LED_ART == N_LED_EINFACH && N_PIN_LED >= 0
    {
        const gpio_config_t g = {
            .pin_bit_mask = 1ULL << N_PIN_LED,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&g);
        gpio_set_level(N_PIN_LED, N_LED_AKTIV_LOW);   // aus
    }
#endif
    ESP_LOGI(TAG, "Board: %s", N_BOARD_NAME);
}

// Vorrang von oben nach unten. WS2812: Farben gedimmt (Gehäuse innen). Einfarbig: Blinkmuster.
// Takt 200 ms.
#if N_LED_ART == N_LED_WS2812
void geraet_led_schritt(const geraet_lage_t *l)
{
    if (!s_led) return;
    static uint32_t takt;
    takt++;
    bool an2 = (takt % 2) == 0;          // 2,5 Hz bei 200 ms Takt
    bool an5 = (takt % 10) < 5;          // 0,5 Hz
    uint8_t r = 0, g = 0, b = 0;
    if (l->identify) {
        r = g = b = an2 ? 40 : 0;
    } else if (l->bootschutz) {
        r = an2 ? 40 : 0;
    } else if (l->codes_frei) {
        r = an5 ? 25 : 0;
        b = an5 ? 40 : 0;
    } else if (l->dunkel) {
        // Standby oder Netzschalter aus: dunkel. Identify, Boot-Schutz und Kopplungscodes (oben) bleiben sichtbar, weil
        // jemand sie gerade ausgelöst hat.
    } else if (l->maschine == NG_M_FEHLER) {
        // Maschinenfehler (nur Ersatzplatine): rot, Doppelblitz alle 2 s. Steht vor „nicht gekoppelt“ und „kein WLAN“, damit
        // ihn nichts verdeckt; der Boot-Schutz (rot, 2,5 Hz) bleibt davon unterscheidbar.
        const uint32_t t10 = takt % 10;
        r = (t10 == 0 || t10 == 2) ? 60 : 0;
    } else if (!l->gekoppelt) {
        b = an5 ? 40 : 4;
    } else if (!l->wlan) {
        r = 30;
        g = 20;
    } else if (!l->leitung) {
        r = 30;
        g = 8;
    } else if (l->maschine == NG_M_AUFHEIZEN) {
        // Aufheizen: orange, pulsierend (Dreieck 2 s, 25 … 100 %)
        const int p = (int)(takt % 10);
        const int tri = p < 5 ? p : 10 - p;   // 0 … 5
        const int h = 25 + 15 * tri;          // Prozent
        r = (uint8_t)(40 * h / 100);
        g = (uint8_t)(10 * h / 100);
    } else if (l->maschine == NG_M_BEZUG) {
        // Bezug: weiß, ruhig
        r = g = b = 22;
    } else if (l->maschine == NG_M_EINRICHTUNG) {
        // Start, Selbsttest, Einrichtung, Service: blaugrün, ruhig
        g = 12;
        b = 12;
    } else {
        g = 12;   // bereit (oder ohne STATUS, andere Boards): grün, ruhig
    }
    led_strip_set_pixel(s_led, 0, r, g, b);
    led_strip_refresh(s_led);
}
#elif N_LED_ART == N_LED_EINFACH && N_PIN_LED >= 0
void geraet_led_schritt(const geraet_lage_t *l)
{
    static uint32_t takt;
    takt++;
    uint32_t t10 = takt % 10;   // 2-s-Zyklus
    bool an;
    if (l->identify) an = (takt % 2) == 0;                     // schnell (2,5 Hz)
    else if (l->bootschutz) an = t10 == 0 || t10 == 2;          // Doppelblitz alle 2 s: sicherer Modus
    else if (l->codes_frei) an = (takt % 4) < 2;                // 1,25 Hz: Kopplungscodes frei
    else if (l->dunkel) an = false;                             // Standby oder Netzschalter aus
    else if (!l->gekoppelt) an = t10 < 5;                       // langsam (0,5 Hz): ungekoppelt
    else if (!l->wlan) an = t10 == 0;                           // kurzer Blitz alle 2 s: kein WLAN
    else if (!l->leitung) an = t10 != 0;                        // an mit kurzer Lücke: Leitung still
    else an = true;                                             // an: alles in Ordnung
    gpio_set_level(N_PIN_LED, an != N_LED_AKTIV_LOW);
}
#else
void geraet_led_schritt(const geraet_lage_t *l)
{
    (void)l;
}
#endif
