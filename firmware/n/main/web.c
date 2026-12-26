// Web von N: Oberfläche (firmware/n/web, beim Bauen gzip-gepackt), REST /api/v1/* über den Kern und
// Server-Sent Events unter /api/v1/ereignisse (docs/schnittstellen.md §3 und §4).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_http_server.h"
#include "esp_app_format.h"
#include "cJSON.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "esp_netif.h"
#include <errno.h>
#include "esp_system.h"
#include "lwip/sockets.h"
#include "esp_timer.h"
#include "n_zugang.h"
#include "n_frist.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "anlern_funk.h"
#include "board.h"
#include "n_abbild.h"
#include "n_api_flash.h"
#include "plattform.h"
#include "web_daten.h"


#define MAX_KOERPER (16 * 1024)
// Grenzen; Der kleine Bau (ESP32-C3) setzt kleinere Werte beim Bauen
#ifndef MAX_SSE
#define MAX_SSE 3
#endif
#ifndef WEB_SSE_PUFFER          // Ereignisse auf Vorrat, je eines bis einige KB
#define WEB_SSE_PUFFER 32
#endif
#ifndef WEB_MAX_SOCKETS
#define WEB_MAX_SOCKETS 7
#endif
#ifndef WEB_HEAP_RESERVE        // darunter werden Ereignisse verworfen, unter der Hälfte API-Anfragen abgesagt (0 = nie)
#define WEB_HEAP_RESERVE 0
#endif
#ifndef WEB_SENDE_GEDULD_MS     // > 0: bei vollem Sendepuffer so lange erneut versuchen statt abzubrechen
#define WEB_SENDE_GEDULD_MS 0
#endif
#ifndef WEB_LINGER_S            // > 0: geschlossene Verbindungen geben ihre Puffer nach so vielen Sekunden sicher frei
#define WEB_LINGER_S 0
#endif
#define PING_MS 10000

static const char *TAG = "web";

typedef struct {
    char art[16];
    char *daten;
} ereignis_t;

static httpd_handle_t s_server;
static bool s_laeuft;
static QueueHandle_t s_ereignisse;
static httpd_req_t *s_sse[MAX_SSE];
static SemaphoreHandle_t s_sse_sperre;
static volatile int s_sse_anzahl;

static const char *status_text(int s)
{
    switch (s) {
    case 200: return "200 OK";
    case 201: return "201 Created";
    case 202: return "202 Accepted";
    case 204: return "204 No Content";
    case 400: return "400 Bad Request";
    case 401: return "401 Unauthorized";
    case 403: return "403 Forbidden";
    case 404: return "404 Not Found";
    case 405: return "405 Method Not Allowed";
    case 409: return "409 Conflict";
    case 410: return "410 Gone";
    case 413: return "413 Payload Too Large";
    case 414: return "414 URI Too Long";
    case 415: return "415 Unsupported Media Type";
    case 422: return "422 Unprocessable Entity";
    case 423: return "423 Locked";
    case 429: return "429 Too Many Requests";
    case 501: return "501 Not Implemented";
    case 503: return "503 Service Unavailable";
    default: return "500 Internal Server Error";
    }
}

static esp_err_t json_senden(httpd_req_t *req, int status, const char *json, size_t n)
{
    httpd_resp_set_status(req, status_text(status));
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, (ssize_t)n);
}

static esp_err_t fehler_senden(httpd_req_t *req, int status, const char *text, const char *code)
{
    char b[200];
    int n = snprintf(b, sizeof b, "{\"fehler\": \"%s\", \"code\": \"%s\"}", text, code);
    return json_senden(req, status, b, (size_t)n);
}

// ------------------------------------------------------------------ REST
int web_empfangen(httpd_req_t *req, char *ziel, size_t n)
{
    for (int still = 0; still < 4; still++) {   // recv_wait_timeout ist 5 s (HTTPD_DEFAULT_CONFIG)
        const int r = httpd_req_recv(req, ziel, n);
        if (r != HTTPD_SOCK_ERR_TIMEOUT) return r;
    }
    ESP_LOGW(TAG, "Übertragung abgerissen");
    return -1;
}

static const char *methode_text(int m)
{
    switch (m) {
    case HTTP_GET: return "GET";
    case HTTP_POST: return "POST";
    case HTTP_PUT: return "PUT";
    case HTTP_DELETE: return "DELETE";
    default: return "?";
    }
}

// Kam die Anfrage über das eigene WLAN? Unsere Adresse ist die des AP, und der Absender liegt in seinem Netz (Antworten
// dorthin gehen nur über den AP, aus dem Heimnetz kommt so keine Verbindung zustande)
static bool s_eigenes_wlan;
bool web_ueber_eigenes_wlan(void) { return s_eigenes_wlan; }

static uint32_t ipv4(const struct sockaddr_storage *s)
{
    if (s->ss_family == AF_INET) return ((const struct sockaddr_in *)s)->sin_addr.s_addr;
    const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)s;   // mit IPv6 kommt IPv4 als ::ffff:a.b.c.d
    return a->sin6_addr.un.u32_addr[2] == htonl(0xFFFF) ? a->sin6_addr.un.u32_addr[3] : 0;
}

static bool aus_eigenem_wlan(httpd_req_t *req)
{
    esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    esp_netif_ip_info_t ip;
    struct sockaddr_storage hier, dort;
    socklen_t lh = sizeof hier, ld = sizeof dort;
    const int fd = httpd_req_to_sockfd(req);
    if (!matter_n_hotspot() || !ap || esp_netif_get_ip_info(ap, &ip) != ESP_OK || getsockname(fd, (struct sockaddr *)&hier, &lh) != 0 ||
        getpeername(fd, (struct sockaddr *)&dort, &ld) != 0)
        return false;
    return ipv4(&hier) == ip.ip.addr && (ipv4(&dort) & ip.netmask.addr) == (ip.ip.addr & ip.netmask.addr);
}

// Flashmodus (n_kern.h): Es geht nur der Stand dieses Updates. Schon das Verschicken einer Antwort reißt Lücken in die Pakete, deshalb kurz
static bool gesperrt_im_flashmodus(httpd_req_t *req)
{
    static const char FREI[] = "/api/v1/platine/mini";
    return n_kern_flashmodus(g_kern) && (strncmp(req->uri, FREI, sizeof FREI - 1) || (req->uri[sizeof FREI - 1] && req->uri[sizeof FREI - 1] != '?'));
}

// Fremde Webseiten abweisen, auch beim Lesen (Regel in n_kern.h): Sonst könnte eine Seite, deren Name auf die Adresse der Maschine
// umgelenkt wird, alles mitlesen. Zu lange Kopfzeilen gelten als fremd. Danach das Kennwort, wenn eines gesetzt ist
bool web_erlaubt(httpd_req_t *req, web_recht_t recht)
{
    if (gesperrt_im_flashmodus(req)) {
        fehler_senden(req, 503, N_MINI_BELEGT_GRUND, "laeuft");
        return false;
    }
    char host[96] = "", origin[112] = "", pfad[160];
    const esp_err_t h = httpd_req_get_hdr_value_str(req, "Host", host, sizeof host);
    const esp_err_t o = httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof origin);
    if (h == ESP_ERR_HTTPD_RESULT_TRUNC || o == ESP_ERR_HTTPD_RESULT_TRUNC || !n_web_schreiben_erlaubt(host, origin)) {
        ESP_LOGW(TAG, "Fremde Anfrage abgewiesen (Host „%s“, Origin „%s“)", host, origin);
        fehler_senden(req, 403, "Anfrage von einer fremden Webseite", "fremd");
        return false;
    }
    snprintf(pfad, sizeof pfad, "%.*s", (int)strcspn(req->uri, "?"), req->uri);
    if (recht == WEB_BEDIENEN || (recht == WEB_NACH_WEG && zugang_frei(methode_text(req->method), pfad)) || zugang_angemeldet(req)) return true;
    fehler_senden(req, 401, "Kennwort nötig", "kennwort");
    return false;
}

static esp_err_t api(httpd_req_t *req)
{
    if (!web_erlaubt(req, WEB_NACH_WEG)) return ESP_OK;
    char pfad[160];
    size_t l = strcspn(req->uri, "?");
    if (l >= sizeof pfad) return fehler_senden(req, 414, "Pfad zu lang", "pfad");
    memcpy(pfad, req->uri, l);
    pfad[l] = 0;
    // Der Vertrag liegt unverändert im Flash: direkt senden statt in einen Puffer zu kopieren
    // (gleiche Bytes wie n_kern_api, spart 44 KB Text bzw. 64 KB Puffer je Abruf)
    if (req->method == HTTP_GET && strcmp(pfad, "/api/v1/vertrag") == 0 && g_kern) {
        const n_vertrag_t *v = n_kern_vertrag(g_kern);
        if (v && v->json) return json_senden(req, 200, v->json, v->json_len);
    }
    char query[256];
    bool hat_query = httpd_req_get_url_query_str(req, query, sizeof query) == ESP_OK;
    // Zustand für die Oberfläche: der Kern hält ihn fertig. Genau so groß kopieren, wie er ist (rund 8,5 KB), statt
    // ihn in einen wachsenden Puffer zu schreiben, der dabei kurz alten und neuen Block hält (C3: bis zu 18 KB).
    if (req->method == HTTP_GET && strcmp(pfad, "/api/v1/zustand") == 0 && !hat_query && g_kern) {
        np_sperren();
        const char *z = n_kern_zustand_web(g_kern);
        size_t zn = strlen(z);
        char *b = malloc(zn + 1);
        if (b) memcpy(b, z, zn + 1);
        np_freigeben();
        if (!b) return fehler_senden(req, 503, "Kein Speicher", "speicher");
        esp_err_t e = json_senden(req, 200, b, zn);
        free(b);
        return e;
    }

    size_t kl = req->content_len;
    if (kl > MAX_KOERPER) return fehler_senden(req, 413, "Körper zu groß", "zu_gross");
#if WEB_HEAP_RESERVE > 0
    if (esp_get_free_heap_size() < WEB_HEAP_RESERVE / 2)
        return fehler_senden(req, 503, "Speicher knapp, gleich nochmal", "speicher");
#endif
    char *koerper = NULL;
    if (kl > 0) {
        koerper = malloc(kl + 1);
        if (!koerper) return fehler_senden(req, 503, "Kein Speicher", "speicher");
        size_t da = 0;
        while (da < kl) {
            int r = web_empfangen(req, koerper + da, kl - da);
            if (r <= 0) {
                free(koerper);
                return ESP_FAIL;
            }
            da += (size_t)r;
        }
        koerper[kl] = 0;
    }
    // POST absicht ist für jeden frei, die Automatiken darin nicht (n_zugang.c)
    if (req->method == HTTP_POST && nz_ist_absicht(pfad) && koerper) {
        cJSON *b = cJSON_ParseWithLength(koerper, kl);   // liest wie der Kern, auch hinter einem NUL-Byte weiter
        const bool frei = nz_absicht_frei(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "art")));
        cJSON_Delete(b);
        if (!frei && !web_erlaubt(req, WEB_EINRICHTEN)) {
            free(koerper);
            return ESP_OK;
        }
    }

    n_json_t aus;
    nj_init(&aus, 2048);
    const bool eigenes = aus_eigenem_wlan(req);
    np_sperren();
    s_eigenes_wlan = eigenes;   // für wlan_setzen (web_ueber_eigenes_wlan), nur unter der Kern-Sperre
    int status = n_kern_api(g_kern, methode_text(req->method), pfad, hat_query ? query : NULL, koerper, kl, "web",
                            &aus);
    s_eigenes_wlan = false;
    const uint32_t regel_job = status == 202 ? n_kern_regel_job(g_kern) : 0;
    np_freigeben();
#if N_BOARD_BETRIEB == N_BETRIEB_ERSATZ || N_PLATINE_WAEHLBAR
    // Auftrag an den Regelrechner (202 mit Job-Nummer): hier OHNE Kern-Sperre auf seine Antwort warten (regel.c).
    // Kommt sie nicht rechtzeitig, bleibt es bei 202 und die Oberfläche fragt GET /api/v1/regel/job/<nr> ab.
    if (regel_job) {
        n_json_t antwort;
        nj_init(&antwort, 512);
        const int st = regel_job_abwarten(g_kern, regel_job, &antwort);
        if (st != 0 && !antwort.fehler) {
            nj_frei(&aus);
            aus = antwort;
            status = st;
        } else {
            nj_frei(&antwort);
        }
    }
#else
    (void)regel_job;
#endif
    free(koerper);
    esp_err_t e = aus.fehler ? fehler_senden(req, 503, "Kein Speicher", "speicher")
                             : json_senden(req, status, aus.p, aus.n);
    nj_frei(&aus);
    return e;
}

// ------------------------------------------------------------------ Oberfläche
static esp_err_t statisch(httpd_req_t *req)
{
    if (gesperrt_im_flashmodus(req)) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        return httpd_resp_sendstr(req, "<!doctype html><meta name=viewport content=\"width=device-width\"><meta http-equiv=refresh content=30><body style=\"font:17px system-ui;text-align:center;padding:30vh 24px\">Das kleine Display bekommt gerade seine neue Software.");
    }
    char pfad[128];
    size_t l = strcspn(req->uri, "?#");
    if (l == 0 || l >= sizeof pfad) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Nicht gefunden");
    memcpy(pfad, req->uri, l);
    pfad[l] = 0;
    if (strcmp(pfad, "/") == 0) strcpy(pfad, "/index.html");
    for (size_t i = 0; i < web_anzahl; i++) {
        const web_datei_t *d = &web_dateien[i];
        if (strcmp(d->pfad, pfad) != 0) continue;
        httpd_resp_set_type(req, d->typ);
        httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");   // keine fremde Seite legt sich über die Knöpfe
        // Der Browser darf die Datei behalten, fragt aber jedes Mal nach: Nach einem Update steht sofort die neue App da,
        // Unverändertes (ETag = Prüfsumme des Inhalts) geht nicht noch einmal durchs WLAN
        httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
        httpd_resp_set_hdr(req, "ETag", d->etag);
        char bekannt[24];
        if (httpd_req_get_hdr_value_str(req, "If-None-Match", bekannt, sizeof bekannt) == ESP_OK && strcmp(bekannt, d->etag) == 0) {
            httpd_resp_set_status(req, "304 Not Modified");
            return httpd_resp_send(req, NULL, 0);
        }
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        return httpd_resp_send(req, (const char *)d->d, (ssize_t)d->n);
    }
    httpd_resp_set_status(req, "404 Not Found");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(req, "Nicht gefunden");
}

// ------------------------------------------------------------------ SSE
static esp_err_t sse(httpd_req_t *req)
{
    if (!web_erlaubt(req, WEB_NACH_WEG)) return ESP_OK;
    if (s_sse_anzahl >= MAX_SSE)
        return fehler_senden(req, 503, "Zu viele Ereignis-Verbindungen, die Oberfläche fragt den Zustand ab", "belegt");
    httpd_req_t *kopie = NULL;
    if (httpd_req_async_handler_begin(req, &kopie) != ESP_OK) return ESP_FAIL;
    httpd_resp_set_type(kopie, "text/event-stream; charset=utf-8");
    httpd_resp_set_hdr(kopie, "Cache-Control", "no-store");

    // Startzustand sofort (wie der Simulator), erst danach übernimmt die SSE-Aufgabe die Verbindung
    np_sperren();
    const char *z = n_kern_zustand_web(g_kern);
    size_t zn = strlen(z);
    char *b = malloc(zn + 32);
    int bn = b ? snprintf(b, zn + 32, "event: zustand\ndata: %s\n\n", z) : 0;
    np_freigeben();
    esp_err_t e = b ? httpd_resp_send_chunk(kopie, b, bn) : ESP_ERR_NO_MEM;
    free(b);
    if (e != ESP_OK) {
        httpd_req_async_handler_complete(kopie);
        return ESP_OK;
    }
    xSemaphoreTake(s_sse_sperre, portMAX_DELAY);
    bool frei = false;
    for (int i = 0; i < MAX_SSE && !frei; i++) {
        if (!s_sse[i]) {
            s_sse[i] = kopie;
            s_sse_anzahl++;
            frei = true;
        }
    }
    xSemaphoreGive(s_sse_sperre);
    if (!frei) httpd_req_async_handler_complete(kopie);
    return ESP_OK;
}

static void an_alle(const char *t, size_t n)
{
    httpd_req_t *liste[MAX_SSE];
    xSemaphoreTake(s_sse_sperre, portMAX_DELAY);
    memcpy(liste, s_sse, sizeof liste);
    xSemaphoreGive(s_sse_sperre);
    for (int i = 0; i < MAX_SSE; i++) {
        if (!liste[i]) continue;
        if (httpd_resp_send_chunk(liste[i], t, (ssize_t)n) == ESP_OK) continue;
        // Gegenstelle weg: Verbindung abschließen und Platz freigeben
        xSemaphoreTake(s_sse_sperre, portMAX_DELAY);
        s_sse[i] = NULL;
        s_sse_anzahl--;
        xSemaphoreGive(s_sse_sperre);
        httpd_req_async_handler_complete(liste[i]);
    }
}

static void sse_aufgabe(void *arg)
{
    (void)arg;
    int64_t letzter_ping = esp_timer_get_time() / 1000;
    for (;;) {
        ereignis_t *e = NULL;
        if (xQueueReceive(s_ereignisse, &e, pdMS_TO_TICKS(1000)) == pdTRUE && e) {
            // In drei Stücken senden statt in eine zweite Kopie zu schreiben (spart je Zustand rund 8,5 KB)
            char kopf[40];
            int kn = snprintf(kopf, sizeof kopf, "event: %s\ndata: ", e->art);
            an_alle(kopf, (size_t)kn);
            an_alle(e->daten, strlen(e->daten));
            an_alle("\n\n", 2);
            free(e->daten);
            free(e);
        }
        int64_t jetzt = esp_timer_get_time() / 1000;
        if (jetzt - letzter_ping >= PING_MS && !n_kern_flashmodus(g_kern)) {
            an_alle(": ping\n\n", 8);
            letzter_ping = jetzt;
        }
    }
}

int web_sse_anzahl(void)
{
    return s_sse_anzahl;
}

bool web_ereignis_platz(void)
{
#if WEB_HEAP_RESERVE > 0
    if (esp_get_free_heap_size() <= WEB_HEAP_RESERVE) return false;
#endif
    return s_ereignisse && uxQueueMessagesWaiting(s_ereignisse) == 0;
}

void web_ereignis(const char *art, char *daten)
{
    if (!daten) return;
#if WEB_HEAP_RESERVE > 0
    bool platz = esp_get_free_heap_size() > WEB_HEAP_RESERVE;
#else
    bool platz = true;
#endif
    ereignis_t *e = s_sse_anzahl > 0 && platz ? malloc(sizeof *e) : NULL;
    if (!e) {
        free(daten);
        return;
    }
    snprintf(e->art, sizeof e->art, "%s", art);
    e->daten = daten;
    if (xQueueSend(s_ereignisse, &e, 0) != pdTRUE) {   // voll: Ereignis verwerfen, die Oberfläche holt den Zustand nach
        free(e->daten);
        free(e);
    }
}

// ------------------------------------------------------------------ Geduldiges Senden
// Ohne PSRAM ist der Sendepuffer bei mehreren parallelen Abrufen kurz voll. Der Standard bricht die Antwort
// dann ab (CSS/JS fehlen im Browser), hier wird gewartet und erneut gesendet.
static int senden_geduldig(httpd_handle_t hd, int fd, const char *buf, size_t len, int flags)
{
    (void)hd;
    int64_t bis = esp_timer_get_time() + (int64_t)WEB_SENDE_GEDULD_MS * 1000;
    for (;;) {
        int r = send(fd, buf, len, flags);
        if (r >= 0) return r;
        bool voll = errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOMEM || errno == ENOBUFS;
        if (voll && esp_timer_get_time() < bis) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
    }
}

// ------------------------------------------------------------------ Wartebudget beim Lesen (n_frist.h)
// Gilt für alles, was der Webserver liest, auch ohne unser Zutun. Nur seine eigene Aufgabe greift darauf zu
static n_frist_t s_frist[CONFIG_LWIP_MAX_SOCKETS];

static int empfangen_befristet(httpd_handle_t hd, int fd, char *buf, size_t len, int flags)
{
    (void)hd;
    if (!buf) return HTTPD_SOCK_ERR_INVALID;
    const int64_t ab = esp_timer_get_time();
    const int r = recv(fd, buf, len, flags);
    const int e = errno;
    const int platz = fd - LWIP_SOCKET_OFFSET;
    if (!(flags & MSG_DONTWAIT) && platz >= 0 && platz < CONFIG_LWIP_MAX_SOCKETS && !nfr_gelesen(&s_frist[platz], ab, esp_timer_get_time(), r)) {
        ESP_LOGW(TAG, "Verbindung sendet zu langsam, geschlossen");
        return HTTPD_SOCK_ERR_FAIL;
    }
    if (r >= 0) return r;
    return e == EAGAIN || e == EINTR ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
}

static esp_err_t sitzung_offen(httpd_handle_t hd, int fd)
{
    if (anlern_funk_unterwegs()) return ESP_FAIL;   // im offenen Netz der Mühlen-Steckdose bedient uns niemand
    if (WEB_SENDE_GEDULD_MS > 0) httpd_sess_set_send_override(hd, fd, senden_geduldig);
    const int platz = fd - LWIP_SOCKET_OFFSET;
    if (platz >= 0 && platz < CONFIG_LWIP_MAX_SOCKETS) nfr_neu(&s_frist[platz], esp_timer_get_time());
    return httpd_sess_set_recv_override(hd, fd, empfangen_befristet);
}

// ------------------------------------------------------------------ Firmware-Update per WLAN
// POST /api/v1/admin/ota mit dem App-Abbild (.bin) als Körper. Schreibt in die freie OTA-Partition,
// prüft das Abbild (esp_ota_end) und startet danach neu. Ohne OTA-Partitionen: 501.
static void neustart_spaeter(void *arg)
{
    do vTaskDelay(pdMS_TO_TICKS(800));
    while (web_platine_belegt());   // in der Zwischenzeit kann noch ein Update der Hauptplatine begonnen haben
    esp_restart();
}

static esp_err_t ota_antwort(httpd_req_t *req, const char *status, const char *json)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

static_assert(sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t) == NAB_VERSATZ, "Ort der Kennung");
static_assert(sizeof N_BOARD_NAME <= sizeof((nab_kennung_t *)0)->board, "Name des Boards zu lang für die Kennung");
static const __attribute__((section(".rodata_custom_desc"), used)) nab_kennung_t s_kennung = {NAB_MARKE, N_BOARD_NAME};

static esp_err_t ota(httpd_req_t *req)
{
    const esp_partition_t *ziel = esp_ota_get_next_update_partition(NULL);
    if (!web_erlaubt(req, WEB_EINRICHTEN)) return ESP_OK;
    const char *belegt = muehle_anlernen_laeuft() ? "Die Steckdose der Mühle wird gerade angelernt" : web_belegt_grund();
    if (belegt) {
        char t[200];
        snprintf(t, sizeof t, "{\"fehler\":\"%s\",\"code\":\"laeuft\"}", belegt);
        return ota_antwort(req, "409 Conflict", t);
    }
    if (!ziel) return ota_antwort(req, "501 Not Implemented", "{\"fehler\":\"Dieses Gerät hat keinen zweiten Firmware-Bereich\"}");
    if (req->content_len < 1024 || req->content_len > ziel->size)
        return ota_antwort(req, "400 Bad Request", "{\"fehler\":\"Datei passt nicht\"}");
    // Wer hier ankommt, erreicht den ESP: Damit hat sich auch eine Firmware bewährt, die noch keine Minute läuft (main.cpp). Ohne das
    // lehnt esp_ota_begin ein zweites Update so lange ab
    esp_ota_mark_app_valid_cancel_rollback();
    esp_ota_handle_t h;
    if (esp_ota_begin(ziel, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK)
        return ota_antwort(req, "500 Internal Server Error", "{\"fehler\":\"Update startet nicht\"}");
    char *buf = malloc(2048);
    if (!buf) {
        esp_ota_abort(h);
        return ota_antwort(req, "500 Internal Server Error", "{\"fehler\":\"kein Speicher\"}");
    }
    size_t rest = req->content_len;
    bool ok = true;
    while (rest > 0) {
        int n = web_empfangen(req, buf, rest < 2048 ? rest : 2048);
        if (n <= 0 || esp_ota_write(h, buf, (size_t)n) != ESP_OK) {
            ok = false;
            break;
        }
        rest -= (size_t)n;
    }
    free(buf);
    if (!ok) {
        esp_ota_abort(h);
        return ota_antwort(req, "500 Internal Server Error", "{\"fehler\":\"Übertragung abgebrochen\"}");
    }
    nab_kennung_t neu;
    if (esp_ota_end(h) != ESP_OK || esp_partition_read(ziel, NAB_VERSATZ, &neu, sizeof neu) != ESP_OK)
        return ota_antwort(req, "400 Bad Request", "{\"fehler\":\"Datei ist keine gültige Firmware\"}");
#if CONFIG_N_BOARD_TRAEGER_ZERO
    const bool ohne_ok = true;
#else
    const bool ohne_ok = false;
#endif
    if (!nab_passt(&neu, &s_kennung, ohne_ok))
        return ota_antwort(req, "400 Bad Request", "{\"fehler\":\"Diese Firmware ist für ein anderes Board\",\"code\":\"board\"}");
    if (esp_ota_set_boot_partition(ziel) != ESP_OK)
        return ota_antwort(req, "400 Bad Request", "{\"fehler\":\"Datei ist keine gültige Firmware\"}");
    ESP_LOGI(TAG, "Update in %s geschrieben, Neustart", ziel->label);
    ota_antwort(req, "200 OK", "{\"ok\":true,\"text\":\"Update geschrieben, startet neu\"}");
    if (g_kern) {             // Bezüge, Tage, Verlauf vor dem Neustart sichern
        np_sperren();
        n_kern_daten_sichern(g_kern);
        np_freigeben();
    }
    xTaskCreate(neustart_spaeter, "neustart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

// ------------------------------------------------------------------ Start
// Zusätzliche Seiten einer anderen Plattform.
// Werden vor der API und der Oberfläche registriert, damit sie Vorrang haben. Ebenso /api/v1/muehle (muehle.c),
// /api/v1/waage (waage_ws.c) und /api/v1/mqtt (mqtt_n.c).
__attribute__((weak)) void web_zusatz(httpd_handle_t server) { (void)server; }
__attribute__((weak)) void muehle_web(httpd_handle_t server) { (void)server; }
__attribute__((weak)) void waage_web(httpd_handle_t server) { (void)server; }
__attribute__((weak)) void waage_zwei_web(httpd_handle_t server) { (void)server; }
__attribute__((weak)) void mqtt_web(httpd_handle_t server) { (void)server; }

void web_start(void)
{
    s_sse_sperre = xSemaphoreCreateMutex();
    s_ereignisse = xQueueCreate(WEB_SSE_PUFFER, sizeof(ereignis_t *));
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 10240;
    cfg.max_uri_handlers = 24;         // belegt: 19. Fehlt Platz, fällt still der letzte Weg weg, die Oberfläche
    cfg.max_open_sockets = WEB_MAX_SOCKETS;
    cfg.lru_purge_enable = true;
    cfg.open_fn = sitzung_offen;
    if (WEB_LINGER_S > 0) {
        cfg.enable_so_linger = true;
        cfg.linger_timeout = WEB_LINGER_S;
    }
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "Webserver startet nicht");
        return;
    }
    zugang_web(s_server);
    web_zusatz(s_server);
    muehle_web(s_server);
    waage_web(s_server);
    waage_zwei_web(s_server);
    mqtt_web(s_server);
    // Reihenfolge zählt: zuerst Ereignisse, dann die übrige API, zuletzt die Oberfläche
    const httpd_uri_t liste[] = {
        {.uri = "/api/v1/ereignisse", .method = HTTP_GET, .handler = sse},
        {.uri = "/api/v1/admin/ota", .method = HTTP_POST, .handler = ota},
        {.uri = "/api/*", .method = HTTP_GET, .handler = api},
        {.uri = "/api/*", .method = HTTP_POST, .handler = api},
        {.uri = "/api/*", .method = HTTP_PUT, .handler = api},
        {.uri = "/api/*", .method = HTTP_DELETE, .handler = api},
        {.uri = "/*", .method = HTTP_GET, .handler = statisch},
    };
    for (size_t i = 0; i < sizeof liste / sizeof liste[0]; i++) httpd_register_uri_handler(s_server, &liste[i]);
    xTaskCreate(sse_aufgabe, "n_sse", 4096, NULL, 4, NULL);
    s_laeuft = true;
    ESP_LOGI(TAG, "Web läuft (%u Dateien)", (unsigned)web_anzahl);
}

bool web_laeuft(void) { return s_laeuft; }
