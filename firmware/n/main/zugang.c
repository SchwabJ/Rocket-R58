// Freiwilliges Kennwort der Weboberfläche: Ablage im NVS, Rechnen mit mbedTLS, /api/v1/zugang. Regeln in n_zugang.c.
// HTTP bleibt unverschlüsselt: Es hält Leute im WLAN vom Verstellen ab, nicht jemanden, der den Verkehr mitliest.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mbedtls/pkcs5.h"
#include "nvs.h"

#include "n_kern.h"
#include "n_zugang.h"
#include "plattform.h"

#define RUNDEN 4096
#define KOERPER_MAX 256

static const char *TAG = "zugang";
static nz_t s_z;
static SemaphoreHandle_t s_sperre;

static void zufall(uint8_t *ziel, size_t n) { esp_fill_random(ziel, n); }
static bool hash(const char *kennwort, size_t n, const uint8_t salz[16], uint8_t aus[32])
{
    return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const unsigned char *)kennwort, n, salz, 16, RUNDEN, 32, aus) == 0;
}
static const nz_krypto_t KRYPTO = {zufall, hash};

static int64_t jetzt(void) { return esp_timer_get_time() / 1000; }
static void sperren(void) { xSemaphoreTake(s_sperre, portMAX_DELAY); }
static void freigeben(void) { xSemaphoreGive(s_sperre); }

static bool sichern(const nz_satz_t *s)
{
    nvs_handle_t h;
    if (nvs_open("zugang", NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t e = s->version ? nvs_set_blob(h, "satz", s, sizeof *s) : nvs_erase_key(h, "satz");
    if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK;
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK;
}

void zugang_start(void)
{
    nz_init(&s_z, &KRYPTO);
    nvs_handle_t h;
    if (nvs_open("zugang", NVS_READONLY, &h) == ESP_OK) {
        nz_satz_t s;
        size_t n = sizeof s;
        if (nvs_get_blob(h, "satz", &s, &n) == ESP_OK) nz_laden(&s_z, &s, n);
        nvs_close(h);
    }
    s_sperre = xSemaphoreCreateMutex();
    if (!s_sperre) abort();
    if (nz_aktiv(&s_z)) ESP_LOGI(TAG, "Kennwort gesetzt");
}

bool zugang_frei(const char *methode, const char *pfad) { return nz_frei(methode, pfad); }

bool zugang_angemeldet(httpd_req_t *req)
{
    char c[512];
    if (httpd_req_get_hdr_value_str(req, "Cookie", c, sizeof c) != ESP_OK) c[0] = 0;
    sperren();
    const bool da = nz_angemeldet(&s_z, c);
    freigeben();
    return da;
}

bool zugang_hebel(bool standby, bool oben)
{
    // Der Takt ruft das unter der Kern-Sperre auf. Rechnet der Webserver gerade am Kennwort, gilt der nächste Takt
    if (xSemaphoreTake(s_sperre, 0) != pdTRUE) return false;
    const bool weg = nz_hebel(&s_z, standby, oben, jetzt());
    if (weg && !sichern(&s_z.satz)) ESP_LOGE(TAG, "Kennwort nicht aus der Ablage gelöscht");
    freigeben();
    return weg;
}

// ------------------------------------------------------------------ /api/v1/zugang
static esp_err_t antworten(httpd_req_t *req, const char *status, const char *json)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t lesen(httpd_req_t *req)
{
    if (!web_erlaubt(req, WEB_BEDIENEN)) return ESP_OK;
    sperren();
    const bool aktiv = nz_aktiv(&s_z);
    freigeben();
    const bool da = zugang_angemeldet(req);
    return antworten(req, "200 OK", !aktiv ? "{\"kennwort\":false,\"angemeldet\":true}" : da ? "{\"kennwort\":true,\"angemeldet\":true}" : "{\"kennwort\":true,\"angemeldet\":false}");
}

static esp_err_t schreiben(httpd_req_t *req)
{
    if (!web_erlaubt(req, WEB_BEDIENEN)) return ESP_OK;
    if (!req->content_len || req->content_len >= KOERPER_MAX) return antworten(req, "413 Payload Too Large", "{\"fehler\":\"Körper zu groß\",\"code\":\"zu_gross\"}");
    char k[KOERPER_MAX];
    for (size_t da = 0; da < req->content_len;) {
        const int r = web_empfangen(req, k + da, req->content_len - da);
        if (r <= 0) return ESP_FAIL;
        da += (size_t)r;
    }
    cJSON *b = cJSON_ParseWithLength(k, req->content_len);
    memset(k, 0, sizeof k);
    char *kennwort = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "kennwort"));
    char *neu = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "neu"));
    const char *aktion = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "aktion"));
    nz_ergebnis_t e = NZ_FEHLER;
    bool bekannt = true;
    sperren();
    const nz_satz_t vorher = s_z.satz;
    if (aktion && !strcmp(aktion, "anmelden")) e = nz_pruefen(&s_z, kennwort, jetzt());
    else if (aktion && !strcmp(aktion, "setzen")) e = nz_setzen(&s_z, kennwort, neu, jetzt());
    else if (aktion && !strcmp(aktion, "entfernen")) e = nz_entfernen(&s_z, kennwort, jetzt());
    else bekannt = false;
    if (e == NZ_OK && memcmp(&vorher, &s_z.satz, sizeof vorher) && !sichern(&s_z.satz)) {
        s_z.satz = vorher;        // sonst gälte bis zum nächsten Start etwas anderes als danach
        e = NZ_FEHLER;
    }
    char wert[NZ_COOKIE_ZEICHEN], cookie[sizeof wert + 96];
    nz_cookie(&s_z, wert);
    const bool aktiv = nz_aktiv(&s_z);
    freigeben();
    if (kennwort) memset(kennwort, 0, strlen(kennwort));
    if (neu) memset(neu, 0, strlen(neu));
    cJSON_Delete(b);
    if (!bekannt) return antworten(req, "400 Bad Request", "{\"fehler\":\"Unbekannte Aktion\",\"code\":\"eingabe\"}");
    switch (e) {
    case NZ_OK: break;
    case NZ_FALSCH: return antworten(req, "403 Forbidden", "{\"fehler\":\"Kennwort falsch\",\"code\":\"falsch\"}");
    case NZ_WARTEN: return antworten(req, "429 Too Many Requests", "{\"fehler\":\"Zu viele Versuche, gleich nochmal\",\"code\":\"warten\"}");
    case NZ_LAENGE: return antworten(req, "422 Unprocessable Entity", "{\"fehler\":\"6 bis 64 Zeichen\",\"code\":\"laenge\"}");
    default: return antworten(req, "500 Internal Server Error", "{\"fehler\":\"Nicht gespeichert\",\"code\":\"speicher\"}");
    }
    snprintf(cookie, sizeof cookie, NZ_COOKIE "=%s; Path=/; Max-Age=%d; HttpOnly; SameSite=Strict", aktiv ? wert : "", aktiv ? 365 * 86400 : 0);
    httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    return antworten(req, "200 OK", aktiv ? "{\"kennwort\":true,\"angemeldet\":true}" : "{\"kennwort\":false,\"angemeldet\":true}");
}

void zugang_web(void *server)
{
    const httpd_uri_t wege[] = {
        {.uri = "/api/v1/zugang", .method = HTTP_GET, .handler = lesen},
        {.uri = "/api/v1/zugang", .method = HTTP_POST, .handler = schreiben},
    };
    for (size_t i = 0; i < sizeof wege / sizeof *wege; i++) httpd_register_uri_handler(server, &wege[i]);
}
