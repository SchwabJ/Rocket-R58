// Funkwaage im eigenen Netz: finden, verbinden, Werte an den Kern geben (Verbindung n_waage_ws.h und waage_tcp.c, Rechnung n_waage.h).
// Eine eigene Aufgabe redet mit der Waage. Während des Netzverkehrs hält sie keine Sperre, und auf die Kern-Sperre wartet sie nie
// (np_versuchen): Eine stockende Waage hält weder die Leitung zur Maschine noch das Web auf. Sie meldet sich bei keinem Watchdog.
// Aufgabe und Puffer liegen im PSRAM und entstehen erst, wenn eine Waage eingerichtet ist oder gesucht wird. Einmal angelegt, bleiben
// sie bis zum nächsten Start. Weil der Stapel im PSRAM liegt, darf die Aufgabe nie ins Flash schreiben.
// Gespeichert wird der Name der Waage, nicht ihre Adresse: Die vergibt der Router, sie wird vor jedem Verbinden neu erfragt. Fest ist
// eine Adresse nur, wenn sie jemand von Hand einträgt.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mdns.h"
#include "nvs.h"

#include "muehle_anlernen.h"
#include "n_muehle.h"
#include "n_waage_kern.h"
#include "n_waage_ws.h"
#include "plattform.h"
#include "waage_tcp.h"

static const char *TAG = "waage";
static const char *NVS_NS = "waage";

#define STAPEL 6144
#define KOERPER_MAX 256
#define FUNDE_MAX 6
#define SUCHE_MS 2500
#define AUFLOESEN_MS 2000             // endet früher, sobald eine Antwort da ist

typedef enum { ART_WAAGE, ART_HDS, ART_ANZAHL } art_t;
static const char *const ART[] = {"waage", "hds"}, *const DIENST[] = {"_rocketwaage", "_decentscale"};
typedef struct {
    char name[40];                    // aus mDNS, leer = feste Adresse
    char host[40];                    // Rechnername dazu, ohne „.local“
    char ip[16];                      // nur bei fester Adresse gespeichert
    uint16_t port;
    uint8_t art;
} ziel_t;

// s_ablage (NVS) immer vor s_sperre (alles Übrige, nur kurz) nehmen
static SemaphoreHandle_t s_ablage, s_sperre;
static ziel_t s_ziel;
static uint32_t s_ziel_nr;            // zählt Änderungen: Die Aufgabe trennt die alte Verbindung
static ziel_t s_funde[FUNDE_MAX];
static int s_funde_n;
static bool s_suchen, s_sucht;
static nww_wunsch_t s_wunsch;
static struct {
    bool verbunden;
    const char *zustand;              // fester Text
    nww_form_t form;
    char modell[24], fassung[12];
    int8_t rssi;
    uint32_t werte, verworfen, abbrueche;
    char ip[16];                      // womit gerade verbunden wird
} s_stand = {.zustand = "aus"};
static TaskHandle_t s_aufgabe;

// Gehört der Aufgabe
typedef struct {
    nww_t w;
    ziel_t ziel;
    uint32_t nr;
    bool verbunden;                   // und sie hat schon Gewichte geschickt
    nwk_maschine_t m;
    mdns_search_once_t *frage[ART_ANZAHL];
    ziel_t funde[FUNDE_MAX];
    int funde_n;
    char ip[16];                      // aufgelöst, leer = noch keine
    mdns_search_once_t *aufl;
    bool geloest, veraltet;           // veraltet: Die laufende Auflösung gilt noch der vorigen Waage
} arbeit_t;

static int64_t jetzt(void) { return esp_timer_get_time() / 1000; }
static int64_t uhr(void *ctx) { return (void)ctx, jetzt(); }
static bool da_(const ziel_t *z) { return z->name[0] || z->ip[0]; }
static void sperren(void) { xSemaphoreTake(s_sperre, portMAX_DELAY); }
static void freigeben(void) { xSemaphoreGive(s_sperre); }

// ------------------------------------------------------------------ Ablage (unter s_ablage, nie aus der Aufgabe)
static void laden(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof s_ziel;
    if (nvs_get_blob(h, "ziel", &s_ziel, &n) != ESP_OK || n != sizeof s_ziel || s_ziel.art >= ART_ANZAHL) memset(&s_ziel, 0, sizeof s_ziel);
    s_ziel.name[sizeof s_ziel.name - 1] = s_ziel.host[sizeof s_ziel.host - 1] = s_ziel.ip[sizeof s_ziel.ip - 1] = 0;
    nvs_close(h);
}

static bool speichern(const ziel_t *z)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t f = nvs_set_blob(h, "ziel", z, sizeof *z);
    if (f == ESP_OK) f = nvs_commit(h);
    nvs_close(h);
    if (f != ESP_OK) ESP_LOGE(TAG, "nicht gespeichert: %s", esp_err_to_name(f));
    return f == ESP_OK;
}

// ------------------------------------------------------------------ Suche über mDNS, ohne zu warten: Die Verbindung läuft weiter
static bool adresse_ok(const char *ip, uint8_t aus[4])
{
    uint8_t eigen[4], maske[4];
    return muehle_netz(eigen, maske) && nmu_adresse(ip, eigen, maske, aus);
}

// Die Waage antwortet auch mit IPv6 (fe80::): nur IPv4 zählt
static bool v4(const mdns_result_t *r, char ip[16])
{
    for (const mdns_ip_addr_t *a = r->addr; a; a = a->next)
        if (a->addr.type == ESP_IPADDR_TYPE_V4) return snprintf(ip, 16, IPSTR, IP2STR(&a->addr.u_addr.ip4)), true;
    return false;
}

static void fund(arbeit_t *a, const mdns_result_t *r, art_t art)
{
    if (!r->instance_name || !r->hostname || !r->port || a->funde_n == FUNDE_MAX || strlen(r->hostname) >= sizeof s_ziel.host) return;
    ziel_t z = {.port = r->port, .art = art};
    uint8_t egal[4];
    nww_name(z.name, sizeof z.name, r->instance_name);
    strcpy(z.host, r->hostname);
    if (!z.name[0] || !z.host[0] || (v4(r, z.ip) && !adresse_ok(z.ip, egal))) return;
    for (int i = 0; i < a->funde_n; i++)
        if (a->funde[i].art == art && !strcmp(a->funde[i].name, z.name)) {
            if (z.ip[0]) memcpy(a->funde[i].ip, z.ip, sizeof z.ip);
            return;
        }
    a->funde[a->funde_n++] = z;
}

// Name → IPv4, ohne zu warten. true = fertig. Bleibt die Antwort aus (Multicast geht im WLAN leicht verloren), gilt die letzte Adresse weiter
static bool aufloesen(arbeit_t *a)
{
    if (!a->ziel.name[0]) {
        memcpy(a->ip, a->ziel.ip, sizeof a->ip);
        return true;
    }
    if (!a->aufl) {
        if (a->geloest) return true;
        a->aufl = mdns_query_async_new(a->ziel.host, NULL, NULL, MDNS_TYPE_A, AUFLOESEN_MS, 1, NULL);
        a->veraltet = false;
        a->geloest = !a->aufl;
        return a->geloest;
    }
    mdns_result_t *r = NULL;
    if (!mdns_query_async_get_results(a->aufl, 0, &r, NULL)) return false;
    char ip[16];
    uint8_t egal[4];
    for (const mdns_result_t *e = r; e && !a->veraltet; e = e->next)
        if (v4(e, ip) && adresse_ok(ip, egal)) memcpy(a->ip, ip, sizeof a->ip);
    mdns_query_results_free(r);
    mdns_query_async_delete(a->aufl);
    a->aufl = NULL;
    a->geloest = !a->veraltet;
    return a->geloest;
}

static void suche_takt(arbeit_t *a)
{
    sperren();
    const bool los = !s_sucht && s_suchen;
    if (los) s_sucht = true, s_suchen = false;
    const bool sucht = s_sucht;
    freigeben();
    if (los) {
        a->funde_n = 0;
        for (int i = 0; i < ART_ANZAHL; i++) a->frage[i] = mdns_query_async_new(NULL, DIENST[i], "_tcp", MDNS_TYPE_PTR, SUCHE_MS, FUNDE_MAX, NULL);
        return;
    }
    if (!sucht) return;
    bool offen = false;
    for (int i = 0; i < ART_ANZAHL; i++) {
        if (!a->frage[i]) continue;
        mdns_result_t *r = NULL;
        if (!mdns_query_async_get_results(a->frage[i], 0, &r, NULL)) {
            offen = true;
            continue;
        }
        for (const mdns_result_t *e = r; e; e = e->next) fund(a, e, (art_t)i);
        mdns_query_results_free(r);
        mdns_query_async_delete(a->frage[i]);
        a->frage[i] = NULL;
    }
    if (offen) return;
    sperren();
    memcpy(s_funde, a->funde, sizeof s_funde);
    s_funde_n = a->funde_n;
    s_sucht = false;
    freigeben();
}

// ------------------------------------------------------------------ Aufgabe
static bool kern_takt(arbeit_t *a)     // false = der Kern war gerade belegt
{
    nwk_netz_t n = {.eingerichtet = da_(&a->ziel), .verbunden = a->w.offen && a->w.form != NWW_FORM_UNBEKANNT, .rssi = a->w.rssi,
                    .schlaeft = a->w.schlaeft};
    a->verbunden = n.verbunden;
    memcpy(n.adresse, a->ip, sizeof n.adresse);
    memcpy(n.modell, a->w.modell, sizeof n.modell);
    const bool frei = np_versuchen();
    if (frei) {
        if (!n_waage_maschine(g_kern, &a->m)) a->m.bekannt = false;
        n_waage_netz(g_kern, &n);
        nww_meldung_t q;
        while (nww_meldung(&a->w, &q)) {
            if (q.art == NWW_GEWICHT) n_waage_probe(g_kern, q.ms, &q.probe);
            else if (q.art == NWW_TARA) n_waage_tara(g_kern, q.ms);
            else n_waage_an(g_kern, q.neustart, q.rest_s);
        }
        np_freigeben();
    }
    nww_maschine(&a->w, jetzt(), &a->m);
    return frei;
}

// Der ESP hat Wichtigeres im WLAN: Das kleine Display bekommt Software, oder er ist zum Anlernen der Steckdose fort
static bool ruht(void) { return n_kern_flashmodus(g_kern) || muehle_anlernen_laeuft(); }

static bool takt(void *ctx)
{
    arbeit_t *a = ctx;
    if (ruht() || !geraet_wlan_ok()) return false;
    // Schickt eine Gegenstelle ohne Pause, wartet select() nie. Hier kommen auch dann Leerlauf und mDNS an die Reihe
    vTaskDelay(pdMS_TO_TICKS(20));
    suche_takt(a);
    kern_takt(a);
    sperren();
    const bool gilt = a->nr == s_ziel_nr;
    if (s_wunsch != NWW_W_KEINER && a->w.offen) a->w.wunsch = s_wunsch;
    s_wunsch = NWW_W_KEINER;
    s_stand.verbunden = a->verbunden;
    if (a->verbunden) s_stand.zustand = "verbunden";
    s_stand.form = a->w.form;
    memcpy(s_stand.modell, a->w.modell, sizeof s_stand.modell);
    memcpy(s_stand.fassung, a->w.fassung, sizeof s_stand.fassung);
    s_stand.rssi = a->w.rssi;
    s_stand.werte = a->w.werte;
    s_stand.verworfen = a->w.verworfen;
    freigeben();
    return gilt;
}

static void zustand(const char *z)
{
    sperren();
    s_stand.verbunden = false;
    s_stand.zustand = z;
    s_wunsch = NWW_W_KEINER;
    freigeben();
}

static void aufgabe(void *arg)
{
    arbeit_t *a = arg;
    const wtcp_umfeld_t u = {uhr, takt, a};
    int64_t ende = 0;                 // der letzten Verbindung, 0 = gleich verbinden
    int fehlschlaege = 0;
    bool gemeldet = false;
    for (;; vTaskDelay(pdMS_TO_TICKS(100))) {
        if (ruht()) {                 // einmal „getrennt“ melden, danach den Kern ganz in Ruhe lassen
            if (!gemeldet) gemeldet = kern_takt(a);
            zustand("ruht");
            ende = 0;
            continue;
        }
        gemeldet = false;
        sperren();
        if (a->nr != s_ziel_nr) {
            a->nr = s_ziel_nr;
            a->ziel = s_ziel;
            a->ip[0] = 0;
            a->geloest = false;
            a->veraltet = true;
            nww_neue_waage(&a->w, s_ziel.art == ART_HDS ? NWW_FORM_HDS : NWW_FORM_UNBEKANNT);
            ende = 0;
            fehlschlaege = 0;
            s_stand.abbrueche = 0;
        }
        memcpy(s_stand.ip, a->ip, sizeof s_stand.ip);
        freigeben();
        kern_takt(a);
        const bool da = da_(&a->ziel);
        if (!geraet_wlan_ok()) {
            zustand(da ? "kein_wlan" : "aus");
            ende = 0;
            continue;
        }
        suche_takt(a);
        if (!da) zustand("aus");
        // Die Pause rechnet jede Runde neu: Beginnt ein Bezug, wird sie sofort kürzer
        if (!da || (ende && jetzt() < ende + nww_pause(&a->m, fehlschlaege)) || !aufloesen(a)) continue;
        a->geloest = false;
        uint8_t ip[4];
        const uint32_t werte = a->w.werte;
        const char *grund = a->ip[0] ? "nicht_erreichbar" : "nicht_gefunden";
        if (a->ip[0] && adresse_ok(a->ip, ip)) {
            if (!fehlschlaege) zustand("verbindet");   // sonst bleibt der letzte Grund stehen
            sperren();
            memcpy(s_stand.ip, a->ip, sizeof s_stand.ip);
            freigeben();
            grund = wtcp_lauf(&a->w, ip, a->ziel.port, &u);
        }
        if (!grund) continue;                          // wir wollten das Ende
        zustand(grund);
        ende = jetzt();
        if (a->w.werte == werte) {
            fehlschlaege++;
            continue;
        }
        fehlschlaege = 0;                              // die Verbindung stand
        sperren();
        s_stand.abbrueche++;
        freigeben();
        ESP_LOGI(TAG, "getrennt: %s", grund);
    }
}

static bool aufgabe_anlegen(void)     // unter s_sperre
{
    if (s_aufgabe) return true;
    arbeit_t *a = heap_caps_calloc(1, sizeof *a, MALLOC_CAP_SPIRAM);
    if (!a) return false;
    nww_init(&a->w, esp_random);
    a->nr = s_ziel_nr - 1;
    if (xTaskCreateWithCaps(aufgabe, "n_waage", STAPEL, a, 3, &s_aufgabe, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return true;
    ESP_LOGE(TAG, "Aufgabe nicht angelegt");
    free(a);
    s_aufgabe = NULL;
    return false;
}

// ------------------------------------------------------------------ REST: /api/v1/waage
static esp_err_t antworten(httpd_req_t *req, const char *status, const char *json)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t ablehnen(httpd_req_t *req, const char *status, const char *text, const char *code)
{
    char b[200];
    snprintf(b, sizeof b, "{\"fehler\":\"%s\",\"code\":\"%s\"}", text, code);
    return antworten(req, status, b);
}

static void text_oder_null(cJSON *j, const char *name, const char *t)
{
    if (t && t[0]) cJSON_AddStringToObject(j, name, t);
    else cJSON_AddNullToObject(j, name);
}

static esp_err_t stand_senden(httpd_req_t *req)
{
    cJSON *j = cJSON_CreateObject();
    sperren();
    const bool da = da_(&s_ziel);
    cJSON_AddBoolToObject(j, "eingerichtet", da);
    text_oder_null(j, "name", s_ziel.name);
    text_oder_null(j, "adresse", s_ziel.name[0] ? da ? s_stand.ip : NULL : s_ziel.ip);
    if (da) cJSON_AddNumberToObject(j, "port", s_ziel.port);
    else cJSON_AddNullToObject(j, "port");
    text_oder_null(j, "art", !da ? NULL : s_stand.form == NWW_FORM_UNBEKANNT ? ART[s_ziel.art] : ART[s_stand.form == NWW_FORM_HDS]);
    cJSON_AddBoolToObject(j, "fest", da && !s_ziel.name[0]);
    cJSON_AddBoolToObject(j, "verbunden", da && s_stand.verbunden);
    cJSON_AddStringToObject(j, "zustand", da ? s_stand.zustand : "aus");
    text_oder_null(j, "modell", da ? s_stand.modell : NULL);
    text_oder_null(j, "fassung", da ? s_stand.fassung : NULL);
    if (da && s_stand.rssi) cJSON_AddNumberToObject(j, "rssi", s_stand.rssi);
    else cJSON_AddNullToObject(j, "rssi");
    cJSON_AddNumberToObject(j, "werte", s_stand.werte);
    cJSON_AddNumberToObject(j, "verworfen", s_stand.verworfen);
    cJSON_AddNumberToObject(j, "abbrueche", s_stand.abbrueche);
    cJSON_AddBoolToObject(j, "sucht", s_sucht || s_suchen);
    // Kleinster freier Stapel der Aufgabe seit ihrem Start in Byte, null = sie läuft nicht
    if (s_aufgabe) cJSON_AddNumberToObject(j, "stapel_frei", uxTaskGetStackHighWaterMark(s_aufgabe));
    else cJSON_AddNullToObject(j, "stapel_frei");
    cJSON *f = cJSON_AddArrayToObject(j, "gefunden");
    for (int i = 0; i < s_funde_n; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "name", s_funde[i].name);
        text_oder_null(e, "adresse", s_funde[i].ip);
        cJSON_AddNumberToObject(e, "port", s_funde[i].port);
        cJSON_AddStringToObject(e, "art", ART[s_funde[i].art]);
        cJSON_AddItemToArray(f, e);
    }
    freigeben();
    char *t = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!t) return ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    const esp_err_t e = antworten(req, "200 OK", t);
    free(t);
    return e;
}

static esp_err_t api_lesen(httpd_req_t *req) { return web_erlaubt(req, WEB_NACH_WEG) ? stand_senden(req) : ESP_OK; }

// {"name": …} aus der Liste der Gefundenen oder {"adresse": …, "port": …, "art": …}
static esp_err_t einrichten(httpd_req_t *req, const cJSON *b)
{
    ziel_t z = {.port = 80};
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "name"));
    const char *ip = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "adresse"));
    if (name && name[0]) {
        bool da = false;
        sperren();
        for (int i = 0; i < s_funde_n && !da; i++)
            if (!strcmp(s_funde[i].name, name) && (!ip || !strcmp(s_funde[i].ip, ip))) z = s_funde[i], da = true;
        freigeben();
        z.ip[0] = 0;                  // die Adresse wird jedes Mal neu erfragt
        if (!da) return ablehnen(req, "422 Unprocessable Entity", "Diese Waage wurde nicht gefunden", "name");
    } else {
        const cJSON *port = cJSON_GetObjectItemCaseSensitive(b, "port"), *art = cJSON_GetObjectItemCaseSensitive(b, "art");
        uint8_t roh[4];
        if (!ip || strlen(ip) >= sizeof z.ip || !adresse_ok(ip, roh)) return ablehnen(req, "422 Unprocessable Entity", "Keine Adresse im eigenen Netz", "adresse");
        if (port && (!cJSON_IsNumber(port) || port->valuedouble < 1 || port->valuedouble > 65535)) return ablehnen(req, "422 Unprocessable Entity", "Eingabe ungültig", "port");
        if (port) z.port = (uint16_t)port->valuedouble;
        if (art && (!cJSON_IsString(art) || (strcmp(art->valuestring, ART[ART_WAAGE]) && strcmp(art->valuestring, ART[ART_HDS]))))
            return ablehnen(req, "422 Unprocessable Entity", "Eingabe ungültig", "art");
        z.art = art && !strcmp(art->valuestring, ART[ART_HDS]) ? ART_HDS : ART_WAAGE;
        strcpy(z.ip, ip);
    }
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    const bool ok = speichern(&z);
    bool platz = true;
    if (ok) {
        sperren();
        s_ziel = z;
        s_ziel_nr++;
        s_stand.verbunden = false;
        s_stand.zustand = "verbindet";
        s_stand.form = NWW_FORM_UNBEKANNT;
        s_stand.ip[0] = 0;
        platz = aufgabe_anlegen();
        freigeben();
    }
    xSemaphoreGive(s_ablage);
    if (!ok) return ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
    return platz ? stand_senden(req) : ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
}

static esp_err_t entfernen(httpd_req_t *req)
{
    const ziel_t leer = {0};
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    const bool ok = speichern(&leer);
    if (ok) {
        sperren();
        s_ziel = leer;
        s_ziel_nr++;
        freigeben();
    }
    xSemaphoreGive(s_ablage);
    return ok ? stand_senden(req) : ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
}

// Display, unter der Kern-Sperre. Ob ein Bezug läuft, hat der Kern schon geprüft
void waage_anzeige_schalten(void *ctx, bool an)
{
    (void)ctx;
    if (!s_sperre) return;
    sperren();
    if (s_stand.verbunden) s_wunsch = an ? NWW_W_AN : NWW_W_AUS;
    freigeben();
}

// Tarieren und Ausschalten nähmen einem laufenden Bezug das Gewicht. Wer das will, drückt an der Waage
static esp_err_t wunsch(httpd_req_t *req, nww_wunsch_t w)
{
    np_sperren();
    const bool bezug = n_waage_bezug(g_kern);
    np_freigeben();
    if (bezug && w != NWW_W_AN) return ablehnen(req, "409 Conflict", "Nicht während des Bezugs", "bezug");
    sperren();
    const bool da = s_stand.verbunden;
    if (da) s_wunsch = w;
    freigeben();
    return da ? antworten(req, "202 Accepted", "{\"ok\":true}") : ablehnen(req, "409 Conflict", "Die Waage ist nicht verbunden", "getrennt");
}

static esp_err_t api_schreiben(httpd_req_t *req)
{
    if (!web_erlaubt(req, WEB_BEDIENEN)) return ESP_OK;
    np_sperren();
    const bool gesperrt = n_kern_bootschutz_aktiv(g_kern);
    np_freigeben();
    if (gesperrt) return ablehnen(req, "423 Locked", "Sicherer Modus: nur lesend", "sicherer_modus");
    if (!req->content_len || req->content_len >= KOERPER_MAX) return ablehnen(req, "413 Payload Too Large", "Körper zu groß", "zu_gross");
    char koerper[KOERPER_MAX];
    size_t n = 0;
    while (n < req->content_len) {
        const int r = web_empfangen(req, koerper + n, req->content_len - n);
        if (r <= 0) return ESP_FAIL;
        n += (size_t)r;
    }
    cJSON *b = cJSON_ParseWithLength(koerper, n);
    const char *t = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "aktion"));
    const char *aktion = t ? t : "";
    esp_err_t e;
    if (!strcmp(aktion, "tara")) e = wunsch(req, NWW_W_TARA);
    else if (!strcmp(aktion, "an")) e = wunsch(req, NWW_W_AN);
    else if (!strcmp(aktion, "aus")) e = wunsch(req, NWW_W_AUS);
    else if (!web_erlaubt(req, WEB_EINRICHTEN)) e = ESP_OK;   // bedienen darf jeder, einrichten nur angemeldet
    else if (!strcmp(aktion, "einrichten")) e = einrichten(req, b);
    else if (!strcmp(aktion, "entfernen")) e = entfernen(req);
    else if (!strcmp(aktion, "suchen")) {
        sperren();
        const bool platz = aufgabe_anlegen();
        if (platz) s_suchen = true;
        freigeben();
        e = platz ? antworten(req, "202 Accepted", "{\"ok\":true}") : ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    } else e = ablehnen(req, "400 Bad Request", "Unbekannte Aktion", "eingabe");
    cJSON_Delete(b);
    return e;
}

// web.c ruft das vor der allgemeinen API auf (dort schwach vorbelegt), damit diese Wege Vorrang haben
void waage_web(httpd_handle_t server)
{
    if (!s_sperre) return;
    const httpd_uri_t wege[] = {
        {.uri = "/api/v1/waage", .method = HTTP_GET, .handler = api_lesen},
        {.uri = "/api/v1/waage", .method = HTTP_POST, .handler = api_schreiben},
    };
    for (size_t i = 0; i < sizeof wege / sizeof *wege; i++) httpd_register_uri_handler(server, &wege[i]);
}

// ------------------------------------------------------------------ Start (nach Matter, vor dem Web)
void waage_start(void)
{
    s_ablage = xSemaphoreCreateMutex();
    SemaphoreHandle_t sperre = xSemaphoreCreateMutex();
    if (!s_ablage || !sperre) {
        ESP_LOGE(TAG, "kein Speicher");
        return;
    }
    laden();
    s_sperre = sperre;
    sperren();
    if (da_(&s_ziel)) aufgabe_anlegen();
    freigeben();
}
