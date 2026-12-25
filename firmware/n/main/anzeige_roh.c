// POST /api/v1/platine/anzeige/roh: Rohbytes fürs große Display (n_display_roh.h). Der Körper geht 1:1 ans Display, zurück kommt, was es
// antwortet. Leerer Körper beendet den Modus. Parameter: erwartet = so viele Byte Antwort, dann ist Schluss (sonst nach warte ms Stille),
// fenster = 1 … 4 Nachrichten ohne Quittung. Kopfzeile X-Verloren: so viele Nachrichten hat die Hauptplatine nicht quittiert.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "n_display_roh.h"
#include "n_kern.h"
#include "n_json.h"
#include "plattform.h"
#include "rr_protokoll.h"

#define KOERPER_MAX 40000          // ein Block von 32 KB samt Rahmen sind 36.700 Byte
#define ANTWORT_MAX 4096
#define WARTE_MAX_MS 3000          // nach 4 bis 5 s ohne Nachricht endet der Modus von selbst
#define PLATZ_MS 1000              // so lange darf eine Nachricht auf Platz in der Leitung warten

static const char *TAG = "anzeige_roh";

static void wecken(void *ctx) { xTaskNotifyGive((TaskHandle_t)ctx); }

static int zahl(const char *query, const char *name, int sonst, int max)
{
    char t[12];
    if (httpd_query_key_value(query, name, t, sizeof t) != ESP_OK) return sonst;
    const long z = strtol(t, NULL, 10);
    return z < 0 ? 0 : z > max ? max : (int)z;
}

static esp_err_t ablehnen(httpd_req_t *req, const char *status, const char *text, const char *code)
{
    char t[160];
    snprintf(t, sizeof t, "{\"fehler\": \"%s\", \"code\": \"%s\"}", text, code);
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, t);
}

static bool nachricht(ndp_t *d, const uint8_t *b, size_t n)
{
    const int64_t ab = esp_timer_get_time();
    for (;;) {
        np_sperren();
        const bool weg = ndp_senden(d, b, n);
        const bool aus = ndp_lage(d) != NDP_OK;
        np_freigeben();
        if (weg) return true;
        if (aus || esp_timer_get_time() - ab > PLATZ_MS * 1000) return false;
        ulTaskNotifyTake(pdTRUE, 1);
    }
}

static esp_err_t beenden(httpd_req_t *req, ndp_t *d)
{
    bool weg = false;
    for (int i = 0; i < 50 && !weg; i++) {
        np_sperren();
        weg = ndp_beenden(d);
        np_freigeben();
        if (!weg) vTaskDelay(pdMS_TO_TICKS(20));
    }
    np_sperren();
    const bool eigen = ndp_ist_eigen(d);
    np_freigeben();
    if (!weg) return ablehnen(req, "409 Conflict", ndp_text(eigen ? NDP_SPRACHE : NDP_KEINE_VERBINDUNG), "leitung");
    httpd_resp_set_type(req, "application/octet-stream");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t roh(httpd_req_t *req)
{
    ndp_t *d = leitung_display_roh();
    if (!web_erlaubt(req, WEB_EINRICHTEN)) return ESP_OK;
    if (!d) return ablehnen(req, "404 Not Found", "Kein Display an dieser Leitung", "leitung");
    np_sperren();
    const bool gesperrt = n_kern_bootschutz_aktiv(g_kern);
    np_freigeben();
    if (gesperrt) return ablehnen(req, "423 Locked", "Sicherer Modus: nur lesend", "sicherer_modus");
    if (req->content_len > KOERPER_MAX) return ablehnen(req, "413 Payload Too Large", "Portion zu groß", "zu_gross");
    if (!req->content_len) return beenden(req, d);

    char query[64] = "";
    if (httpd_req_get_url_query_str(req, query, sizeof query) != ESP_OK) query[0] = 0;
    const size_t erwartet = (size_t)zahl(query, "erwartet", 0, ANTWORT_MAX);
    const int warte = zahl(query, "warte", 500, WARTE_MAX_MS), fenster = zahl(query, "fenster", 1, NDP_FENSTER);

    uint8_t *rein = malloc(ANTWORT_MAX);
    if (!rein) return ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    np_sperren();
    ndp_lage_t lage = ndp_portion(d, rein, ANTWORT_MAX, fenster);
    if (lage == NDP_OK) ndp_wecken(d, wecken, xTaskGetCurrentTaskHandle());
    np_freigeben();
    if (lage != NDP_OK) {
        free(rein);
        return ablehnen(req, "409 Conflict", ndp_text(lage), lage == NDP_NICHT_STANDBY ? "nicht_standby" : "leitung");
    }

    bool netz = true, leitung = true;
    for (size_t rest = req->content_len; rest && netz && leitung;) {
        uint8_t b[RR_ANZ_ROH_MAX];
        const size_t soll = rest < sizeof b ? rest : sizeof b;
        size_t da = 0;
        while (da < soll) {        // volle Nachrichten: Bei 1 … 124 Byte liegt die Grenze zwischen zwei Rahmen des Displays
            const int r = web_empfangen(req, (char *)b + da, soll - da);
            if (r <= 0) {
                netz = false;
                break;
            }
            da += (size_t)r;
        }
        if (netz) leitung = nachricht(d, b, da);
        rest -= da;
    }

    size_t gekommen = 0;
    int64_t still = esp_timer_get_time();
    for (;;) {
        np_sperren();
        const size_t n = ndp_gekommen(d);
        const bool fertig = ndp_fertig(d);
        lage = ndp_lage(d);
        np_freigeben();
        const int64_t us = esp_timer_get_time();
        if (n != gekommen) still = us;
        gekommen = n;
        if (!netz || !leitung || lage != NDP_OK || (fertig && ((erwartet && n >= erwartet) || us - still > warte * 1000))) break;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
    }
    np_sperren();
    ndp_wecken(d, NULL, NULL);
    ndp_portion_ende(d);
    const int verloren = ndp_verloren(d);
    np_freigeben();

    esp_err_t e;
    if (!netz) {
        ESP_LOGW(TAG, "Portion abgerissen");
        e = ESP_FAIL;
    } else if (lage != NDP_OK || !leitung) {
        e = ablehnen(req, "409 Conflict", ndp_text(lage != NDP_OK ? lage : NDP_KEINE_VERBINDUNG), lage == NDP_NICHT_STANDBY ? "nicht_standby" : "leitung");
    } else {
        char v[12];
        snprintf(v, sizeof v, "%d", verloren);
        httpd_resp_set_type(req, "application/octet-stream");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_set_hdr(req, "X-Verloren", v);
        e = httpd_resp_send(req, (const char *)rein, (ssize_t)gekommen);
    }
    free(rein);
    return e;
}

void anzeige_roh_web(void *server)
{
    const httpd_uri_t u = {.uri = "/api/v1/platine/anzeige/roh", .method = HTTP_POST, .handler = roh};
    httpd_register_uri_handler(server, &u);
}
