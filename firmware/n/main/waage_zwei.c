// Zweite Waage im eigenen Netz: wiegt vor dem Bezug das Kaffeemehl (Regeln n_waage_zwei.h, Verbindung n_waage_ws.h und waage_tcp.c).
// Die Waage unter der Tasse (waage_ws.c) merkt davon nichts. Aufgabe und Puffer liegen im PSRAM, entstehen beim ersten Wiegen oder Suchen
// und bleiben bis zum nächsten Start. Ohne offene Seite „Dosis“ und ohne Rezept nach Brew Ratio schläft die Aufgabe, dann gibt es auch
// keine Verbindung.
// Weil der Stapel im PSRAM liegt, darf die Aufgabe nie ins Flash schreiben: Gespeichert wird aus dem Webserver und, was am Display
// gewogen wurde, aus dem Takt (waage_zwei_takt).
#include <math.h>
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

#include "cnp.h"
#include "muehle_anlernen.h"
#include "n_waage_kern.h"
#include "n_waage_zwei.h"
#include "plattform.h"
#include "waage_netz.h"
#include "waage_tcp.h"

static const char *TAG = "waage2", *NAME = "name2";

#define STAPEL 6144
#define KOERPER_MAX 256
#define FUNDE_MAX 6
#define SUCHE_MS 2500
#define AUFLOESEN_MS 2000

typedef enum { ART_WAAGE, ART_HDS, ART_ANZAHL } art_t;
static const char *const ART[] = {"waage", "hds"}, *const DIENST[] = {"_rocketwaage", "_decentscale"};
typedef struct {                      // steht so im NVS („ziel2“)
    char name[40];                    // aus mDNS, leer = feste Adresse
    char host[40];
    char ip[16];                      // nur bei fester Adresse gespeichert
    uint16_t port;
    uint8_t art;
    int32_t leer_cg;                  // bis 0.4.15 der eine Siebträger. Steht noch da, damit ziel2 dieselbe Größe behält; jetzt „siebe“
} ziel_t;

// s_ablage (NVS) immer vor s_sperre (alles Übrige, nur kurz) nehmen
static SemaphoreHandle_t s_ablage, s_sperre;
static struct { ziel_t ziel, funde[FUNDE_MAX]; nwz_t z; nbr_siebe_t siebe; char eigen[NBR_NAME]; nwz_akku_t akku; } *s;   // im PSRAM: Der interne Speicher ist knapp
static uint32_t s_ziel_nr;            // zählt Änderungen: Die Aufgabe trennt die alte Verbindung
static int s_funde_n;
static bool s_suchen, s_an;           // Wünsche an die Aufgabe
static bool s_siebe_neu;              // Leergewicht vom Display, noch nicht im Flash
static const char *s_zustand = "ruht";   // fester Text
static char s_ip[16];
static bool s_fest_neu;               // wie in waage_ws.c
static TaskHandle_t s_aufgabe;

typedef struct {
    nww_t w;
    ziel_t ziel;
    uint32_t nr;
    nwk_maschine_t m;
    char ip[16];
    uint32_t vergebens;               // Versuche seit der letzten Verbindung
    uint8_t ip4[4];                   // zu der gerade verbunden wird
    wtcp_abruf_t abruf;               // Akku (GET /stand) neben der Verbindung
    char antwort[AKKU_ANTWORT_MAX];
} arbeit_t;

static int64_t jetzt(void) { return esp_timer_get_time() / 1000; }
static int64_t uhr(void *ctx) { return (void)ctx, jetzt(); }
static bool da_(const ziel_t *z) { return z->name[0] || z->ip[0]; }
static void sperren(void) { xSemaphoreTake(s_sperre, portMAX_DELAY); }
static void freigeben(void) { xSemaphoreGive(s_sperre); }
static bool netz_ok(void) { return !n_kern_flashmodus(g_kern) && !muehle_anlernen_laeuft() && !funk_fremd() && geraet_wlan_ok(); }

static void laden(void)
{
    nvs_handle_t h;
    if (nvs_open("waage", NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof s->ziel;
    if (nvs_get_blob(h, "ziel2", &s->ziel, &n) != ESP_OK || n != sizeof s->ziel || s->ziel.art >= ART_ANZAHL || s->ziel.leer_cg < 0 || s->ziel.leer_cg > NWZ_LEER_MAX_CG)
        memset(&s->ziel, 0, sizeof s->ziel);
    s->ziel.name[sizeof s->ziel.name - 1] = s->ziel.host[sizeof s->ziel.host - 1] = s->ziel.ip[sizeof s->ziel.ip - 1] = 0;
    n = sizeof s->siebe;
    if (nvs_get_blob(h, "siebe", &s->siebe, &n) != ESP_OK || n != sizeof s->siebe || !nbr_siebe_ok(&s->siebe)) {
        memset(&s->siebe, 0, sizeof s->siebe);
        if (s->ziel.leer_cg) nbr_sieb_setzen(&s->siebe, 0, "Siebträger", s->ziel.leer_cg);   // bis 0.4.15 gab es nur einen
    }
    nvs_close(h);
    if (da_(&s->ziel)) waage_name_laden(NAME, s->eigen);
}

static bool speichern(const char *name, const void *was, size_t n)
{
    nvs_handle_t h;
    if (nvs_open("waage", NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t f = nvs_set_blob(h, name, was, n);
    if (f == ESP_OK) f = nvs_commit(h);
    nvs_close(h);
    if (f != ESP_OK) ESP_LOGE(TAG, "nicht gespeichert: %s", esp_err_to_name(f));
    return f == ESP_OK;
}

// ------------------------------------------------------------------ Aufgabe
// true = die App wiegt noch und kein Bezug steht an. Der belegte Kern hält nichts auf, dann gilt die letzte bekannte Lage
static bool gebraucht(arbeit_t *a)
{
    if (np_versuchen()) {
        if (!n_waage_maschine(g_kern, &a->m)) a->m.bekannt = false;
        np_freigeben();
    }
    sperren();
    const bool ja = da_(&s->ziel) && nwz_gebraucht(&s->z, jetzt(), &a->m);
    freigeben();
    return ja && netz_ok();
}

static void zustand(const char *t)
{
    sperren();
    s_zustand = t;
    freigeben();
}

// Akku der Waage: nur während einer Verbindung, die schon wiegt, selten und ohne dass ein Takt darauf wartet
static void akku_takt(arbeit_t *a)
{
    const int64_t ms = jetzt();
    if (a->abruf.laeuft) {
        int8_t balken;
        bool laedt;
        if (wtcp_abruf_schritt(&a->abruf, ms) != 1 || nwz_akku_lesen(a->antwort, &balken, &laedt) < 0) return;
        sperren();
        if (a->nr == s_ziel_nr) nwz_akku_merken(&s->akku, ms, balken, laedt);
        freigeben();
        return;
    }
    if (a->ziel.art != ART_WAAGE) return;   // die HDS hat kein /stand
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < AKKU_FREI_MIN) return;   // später, der Kaffee geht vor
    sperren();
    const bool faellig = s->z.n && nww_akku_ruhe(&a->w, ms) && nwz_akku_faellig(&s->akku, ms);
    if (faellig) nwz_akku_gefragt(&s->akku, ms);
    freigeben();
    if (faellig) (void)wtcp_abruf_start(&a->abruf, a->ip4, a->ziel.port, ms, a->antwort, sizeof a->antwort);
}

static bool takt(void *ctx)
{
    arbeit_t *a = ctx;
    vTaskDelay(pdMS_TO_TICKS(20));    // eine Gegenstelle ohne Pause lässt select() nie warten
    if (!gebraucht(a)) {              // nicht einfach trennen: Was die Rocket eingeschaltet hat, schaltet sie auch aus
        wtcp_abruf_ende(&a->abruf);
        sperren();
        const bool noch = nwz_ausschalten(&s->z, jetzt(), &a->w);
        freigeben();
        return noch;
    }
    nww_meldung_t q;
    sperren();
    while (nww_meldung(&a->w, &q)) nwz_meldung(&s->z, &q);
    if (s_an && a->w.offen) {
        a->w.wunsch = NWW_W_AN;
        nwz_an(&s->z);
        s_an = false;
    }
    if (a->w.offen && a->w.form != NWW_FORM_UNBEKANNT) s_zustand = "verbunden";
    const bool gilt = a->nr == s_ziel_nr && !s_suchen;
    freigeben();
    if (gilt && a->w.offen) akku_takt(a);
    return gilt;
}

static void suchen(void)
{
    ziel_t neu[FUNDE_MAX];
    int n = 0;
    mdns_search_once_t *frage[ART_ANZAHL];
    for (int i = 0; i < ART_ANZAHL; i++) frage[i] = mdns_query_async_new(NULL, DIENST[i], "_tcp", MDNS_TYPE_PTR, SUCHE_MS, FUNDE_MAX, NULL);
    for (int i = 0; i < ART_ANZAHL; i++) {
        if (!frage[i]) continue;
        mdns_result_t *r = NULL;
        while (!mdns_query_async_get_results(frage[i], 100, &r, NULL)) {}   // endet nach SUCHE_MS von selbst
        for (const mdns_result_t *e = r; e && n < FUNDE_MAX; e = e->next) {
            if (!e->instance_name || !e->hostname || !e->port || strlen(e->hostname) >= sizeof neu->host) continue;
            ziel_t z = {.port = e->port, .art = (uint8_t)i};
            uint8_t egal[4];
            nww_name(z.name, sizeof z.name, e->instance_name);
            strcpy(z.host, e->hostname);
            if (!z.name[0] || !z.host[0] || (waage_v4(e, z.ip) && !waage_adresse_ok(z.ip, egal))) continue;
            bool schon = waage_unter_der_tasse(z.host, z.ip);
            for (int k = 0; k < n; k++) schon = schon || (neu[k].art == z.art && !strcmp(neu[k].name, z.name));
            if (!schon) neu[n++] = z;
        }
        mdns_query_results_free(r);
        mdns_query_async_delete(frage[i]);
    }
    sperren();
    memcpy(s->funde, neu, sizeof *neu * (size_t)n);
    s_funde_n = n;
    s_suchen = false;
    freigeben();
}

// Bleibt die Antwort aus (Multicast geht im WLAN leicht verloren), gilt die letzte Adresse weiter
static void aufloesen(arbeit_t *a)
{
    if (!a->ziel.name[0]) {
        memcpy(a->ip, a->ziel.ip, sizeof a->ip);
        return;
    }
    mdns_result_t *r = NULL;
    mdns_search_once_t *f = mdns_query_async_new(a->ziel.host, NULL, NULL, MDNS_TYPE_A, AUFLOESEN_MS, 1, NULL);
    if (!f) return;
    while (!mdns_query_async_get_results(f, 100, &r, NULL)) {}
    char ip[16];
    uint8_t egal[4];
    for (const mdns_result_t *e = r; e; e = e->next)
        if (waage_v4(e, ip) && waage_adresse_ok(ip, egal)) memcpy(a->ip, ip, sizeof a->ip);
    mdns_query_results_free(r);
    mdns_query_async_delete(f);
}

// Kein ulTaskNotifyTake: Der geführte Ablauf weckt die Aufgabe jede Sekunde
static void pause(const arbeit_t *a)
{
    for (uint32_t t = nwz_pause_ms(a->vergebens); t; t -= 100) {
        vTaskDelay(pdMS_TO_TICKS(100));
        sperren();
        const bool neu = s_suchen || a->nr != s_ziel_nr;
        freigeben();
        if (neu) return;
    }
}

static void aufgabe(void *arg)
{
    arbeit_t *a = arg;
    const wtcp_umfeld_t u = {uhr, takt, a};
    for (;;) {
        sperren();
        const bool los = s_suchen;
        if (a->nr != s_ziel_nr) {
            a->nr = s_ziel_nr;
            a->ziel = s->ziel;
            a->ip[0] = 0;
            a->vergebens = 0;
            nww_neue_waage(&a->w, s->ziel.art == ART_HDS ? NWW_FORM_HDS : NWW_FORM_1);   // so geht „an“ sofort hinaus, nicht erst nach ihrer ersten Meldung
        }
        freigeben();
        if (los) {
            suchen();
            continue;
        }
        if (!gebraucht(a)) {
            zustand("ruht");
            // Blatt zu: schlafen, bis die App wieder fragt. Blatt offen, aber Bezug oder kein WLAN: in einer halben Sekunde noch einmal sehen
            sperren();
            const bool offen = s->z.bis && jetzt() < s->z.bis;
            s_an = false;
            nwz_leeren(&s->z);
            freigeben();
            ulTaskNotifyTake(pdTRUE, offen ? pdMS_TO_TICKS(500) : portMAX_DELAY);
            continue;
        }
        sperren();
        if (!strcmp(s_zustand, "ruht")) s_zustand = "verbindet";   // sonst bleibt der letzte Grund stehen
        nwz_leeren(&s->z);
        freigeben();
        if (nwz_name_fragen(a->ip[0], a->vergebens)) aufloesen(a);
        const char *grund = a->ip[0] ? "nicht_erreichbar" : "nicht_gefunden";
        if (a->ip[0] && waage_adresse_ok(a->ip, a->ip4)) {
            sperren();
            memcpy(s_ip, a->ip, sizeof s_ip);
            freigeben();
            grund = wtcp_lauf(&a->w, a->ip4, a->ziel.port, &u);
            wtcp_abruf_ende(&a->abruf);
        }
        sperren();
        a->vergebens = strcmp(s_zustand, "verbunden") ? a->vergebens + 1 : 0;
        freigeben();
        if (!grund) continue;         // Blatt zu, Hebel hoch oder andere Waage
        zustand(grund);
        pause(a);
    }
}

static bool wecken(void)              // unter s_sperre
{
    if (s_aufgabe) return xTaskNotifyGive(s_aufgabe), true;
    arbeit_t *a = heap_caps_calloc(1, sizeof *a, MALLOC_CAP_SPIRAM);
    if (!a) return false;
    nww_init(&a->w, esp_random);
    a->nr = s_ziel_nr - 1;
    if (xTaskCreateWithCaps(aufgabe, "n_waage2", STAPEL, a, 3, &s_aufgabe, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return true;
    ESP_LOGE(TAG, "Aufgabe nicht angelegt");
    free(a);
    s_aufgabe = NULL;
    return false;
}

// ------------------------------------------------------------------ Großes Display: „Dosis“ und geführter Kaffee (nanz_kern_dosis)
// Alle laufen unter der Kern-Sperre in der Aufgabe der Leitung: kein Netz, kein Flash, s_sperre nur kurz
// Setzt das Leergewicht des Siebträgers, der gerade gilt; Rückgabe: Platz in der Liste, −1 = keiner
static int sieb_gilt(uint8_t wunsch, uint16_t soll_dg, int32_t cg)      // unter s_sperre
{
    s->z.leer_cg = nbr_leer(&s->siebe, wunsch, cg, soll_dg);
    for (int i = 0; s->z.leer_cg && i < s->siebe.n; i++)
        if (s->siebe.s[i].leer_cg == s->z.leer_cg) return i;
    return -1;
}

void waage_zwei_stand(void *ctx, nwz_stand_t *a)
{
    (void)ctx;
    memset(a, 0, sizeof *a);
    if (!s_sperre) return;
    uint16_t soll;
    const uint8_t wunsch = nwk_sieb(g_kern, &soll);
    sperren();
    const int64_t ms = jetzt();
    const bool da = da_(&s->ziel);
    a->wert = da && !s->z.aus && nwz_brutto(&s->z, ms, &a->brutto_cg);
    a->ruhig = a->wert && nwz_ruhig(&s->z, ms);
    sieb_gilt(wunsch, soll, a->wert ? a->brutto_cg : 0);
    if (a->wert) a->netto_cg = nwz_netto(&s->z, a->brutto_cg);
    a->leer_cg = s->z.leer_cg;
    a->lage = (uint8_t)nwz_lage(da, s_zustand, s->z.aus);
    freigeben();
}

void waage_zwei_siebe(void *ctx, nbr_siebe_t *l)
{
    (void)ctx;
    memset(l, 0, sizeof *l);
    if (!s_sperre) return;
    sperren();
    *l = s->siebe;
    freigeben();
}

void waage_zwei_merken(void *ctx, int32_t leer_cg)
{
    (void)ctx;
    if (!s_sperre) return;
    sperren();
    if (nbr_leer_merken(&s->siebe, 0, leer_cg, "Siebträger")) s_siebe_neu = true;
    freigeben();
}

uint8_t waage_zwei_wunsch(void *ctx, uint8_t was)
{
    (void)ctx;
    if (!s_sperre) return NWZ_OK;
    uint8_t grund = NWZ_OK;
    uint16_t soll;
    const uint8_t wunsch = nwk_sieb(g_kern, &soll);
    sperren();
    if (was == NWZ_W_LEER) {
        int32_t cg = 0;
        grund = (uint8_t)nwz_leer_wiegen(&s->z, jetzt(), &cg);
        if (grund == NWZ_OK && nbr_leer_merken(&s->siebe, wunsch, cg, "Siebträger")) s_siebe_neu = true;
    } else if (was == NWZ_W_AUS) {
        nwz_schluss(&s->z);           // die Aufgabe schickt „aus“ und trennt
    } else if (da_(&s->ziel)) {
        nwz_wiegen(&s->z, jetzt());
        if (was == NWZ_W_AN) s_an = true;
        wecken();
    }
    freigeben();
    return grund;
}

void waage_zwei_takt(void)
{
    if (!s_sperre) return;
    static nwz_akku_t gemeldet;       // was der Kern vom Akku schon weiß, nur in dieser Aufgabe
    sperren();
    const bool neu = s_siebe_neu;
    const nwz_akku_t akku = s->akku;
    freigeben();
    if (memcmp(&akku, &gemeldet, sizeof akku)) {
        np_sperren();
        n_waage_akku_setzen(g_kern, NWK_SIEB, &akku);
        np_freigeben();
        gemeldet = akku;
    }
    if (!neu) return;
    static nbr_siebe_t l;             // nur in dieser Aufgabe
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    sperren();
    l = s->siebe;
    s_siebe_neu = false;
    freigeben();
    speichern("siebe", &l, sizeof l);
    xSemaphoreGive(s_ablage);
}

// ------------------------------------------------------------------ Web: /api/v1/waage/dosis
static void text_oder_null(cJSON *j, const char *name, const char *t)
{
    if (t && t[0]) cJSON_AddStringToObject(j, name, t);
    else cJSON_AddNullToObject(j, name);
}

static void gramm_oder_null(cJSON *j, const char *name, bool da, int32_t cg)
{
    if (da) cJSON_AddNumberToObject(j, name, round(cg / 10.0) / 10);
    else cJSON_AddNullToObject(j, name);
}

static esp_err_t stand_senden(httpd_req_t *req)
{
    cJSON *j = cJSON_CreateObject();
    uint16_t soll;
    np_sperren();
    const uint8_t wunsch = nwk_sieb(g_kern, &soll);
    const bool warnung = n_waage_akku_warnung(g_kern, NWK_SIEB);
    np_freigeben();
    sperren();
    const bool da = da_(&s->ziel);
    const int64_t ms = jetzt();
    int32_t cg = 0;
    const bool wert = da && nwz_brutto(&s->z, ms, &cg);
    const int gilt = sieb_gilt(wunsch, soll, wert ? cg : 0);
    cJSON_AddBoolToObject(j, "eingerichtet", da);
    text_oder_null(j, "name", s->ziel.name);
    text_oder_null(j, "eigener_name", s->eigen);
    text_oder_null(j, "adresse", s->ziel.name[0] ? s_ip : s->ziel.ip);
    text_oder_null(j, "art", da ? ART[s->ziel.art] : NULL);
    cJSON_AddStringToObject(j, "zustand", da ? s_zustand : "aus");
    cJSON_AddBoolToObject(j, "schlaeft", da && s->z.aus);
    waage_akku_json(j, da ? &s->akku : NULL, ms, warnung);
    gramm_oder_null(j, "brutto_g", wert, cg);
    gramm_oder_null(j, "netto_g", wert, nwz_netto(&s->z, cg));
    gramm_oder_null(j, "leer_g", gilt >= 0, s->z.leer_cg);
    if (gilt >= 0) cJSON_AddNumberToObject(j, "sieb", s->siebe.s[gilt].id);
    else cJSON_AddNullToObject(j, "sieb");
    cJSON *sb = cJSON_AddArrayToObject(j, "siebtraeger");
    for (int i = 0; i < s->siebe.n; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "id", s->siebe.s[i].id);
        cJSON_AddStringToObject(e, "name", s->siebe.s[i].name);
        gramm_oder_null(e, "leer_g", true, s->siebe.s[i].leer_cg);
        cJSON_AddItemToArray(sb, e);
    }
    cJSON_AddBoolToObject(j, "ruhig", wert && nwz_ruhig(&s->z, ms));
    cJSON_AddBoolToObject(j, "sucht", s_suchen);
    // Kleinster freier Stapel der Aufgabe seit ihrem Start in Byte, null = sie läuft nicht
    if (s_aufgabe) cJSON_AddNumberToObject(j, "stapel_frei", uxTaskGetStackHighWaterMark(s_aufgabe));
    else cJSON_AddNullToObject(j, "stapel_frei");
    cJSON *f = cJSON_AddArrayToObject(j, "gefunden");
    for (int i = 0; i < s_funde_n; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "name", s->funde[i].name);
        text_oder_null(e, "adresse", s->funde[i].ip);
        cJSON_AddStringToObject(e, "art", ART[s->funde[i].art]);
        cJSON_AddItemToArray(f, e);
    }
    freigeben();
    char *t = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!t) return waage_ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    const esp_err_t e = waage_antworten(req, "200 OK", t);
    free(t);
    return e;
}

static esp_err_t api_lesen(httpd_req_t *req) { return web_erlaubt(req, WEB_NACH_WEG) ? stand_senden(req) : ESP_OK; }

static esp_err_t uebernehmen(httpd_req_t *req, const ziel_t *z)
{
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    const bool ok = speichern("ziel2", z, sizeof *z);
    bool umbenannt = false;
    if (ok) {
        sperren();
        const bool andere = strcmp(z->name, s->ziel.name) || strcmp(z->ip, s->ziel.ip) || z->art != s->ziel.art || z->port != s->ziel.port;
        umbenannt = !z->name[0] || strcmp(z->name, s->ziel.name);
        if (umbenannt) s->eigen[0] = 0;
        s->ziel = *z;
        if (andere) {
            s_ziel_nr++;
            s_ip[0] = 0;
            s_zustand = "ruht";
            nwz_leeren(&s->z);
            memset(&s->akku, 0, sizeof s->akku);
        }
        freigeben();
        if (umbenannt) waage_name_speichern(NAME, "");
    }
    xSemaphoreGive(s_ablage);
    return ok ? stand_senden(req) : waage_ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
}

// {"name": …} aus der Liste der Gefundenen oder {"adresse": …, "port": …, "art": …}
static esp_err_t einrichten(httpd_req_t *req, const cJSON *b)
{
    ziel_t z = {.port = 80};
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "name"));
    const char *ip = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "adresse"));
    const char *art = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "art"));
    if (name && name[0]) {
        bool da = false;
        sperren();
        for (int i = 0; i < s_funde_n && !da; i++)
            if (!strcmp(s->funde[i].name, name) && (!art || !strcmp(ART[s->funde[i].art], art))) z = s->funde[i], da = true;
        freigeben();
        if (!da) return waage_ablehnen(req, "422 Unprocessable Entity", "Diese Waage wurde nicht gefunden", "name");
        if (waage_unter_der_tasse(z.host, z.ip)) return waage_ablehnen(req, "409 Conflict", "Diese Waage steht schon unter der Tasse", "doppelt");
        z.ip[0] = 0;                  // die Adresse wird jedes Mal neu erfragt
    } else {
        const cJSON *port = cJSON_GetObjectItemCaseSensitive(b, "port");
        uint8_t roh[4];
        if (!ip || strlen(ip) >= sizeof z.ip || !waage_adresse_ok(ip, roh)) return waage_ablehnen(req, "422 Unprocessable Entity", "Keine Adresse im eigenen Netz", "adresse");
        if (port && (!cJSON_IsNumber(port) || port->valuedouble < 1 || port->valuedouble > 65535)) return waage_ablehnen(req, "422 Unprocessable Entity", "Eingabe ungültig", "port");
        if (art && strcmp(art, ART[ART_WAAGE]) && strcmp(art, ART[ART_HDS])) return waage_ablehnen(req, "422 Unprocessable Entity", "Eingabe ungültig", "art");
        if (waage_unter_der_tasse("", ip)) return waage_ablehnen(req, "409 Conflict", "Diese Waage steht schon unter der Tasse", "doppelt");
        if (port) z.port = (uint16_t)port->valuedouble;
        z.art = art && !strcmp(art, ART[ART_HDS]) ? ART_HDS : ART_WAAGE;
        strcpy(z.ip, ip);
    }
    sperren();
    z.leer_cg = s->ziel.leer_cg;
    freigeben();
    return uebernehmen(req, &z);
}

// ------------------------------------------------------------------ Name an die Waage selbst (waage_name.c), wie in waage_ws.c
bool waage_fuer_siebtraeger(const char *host)
{
    if (!s_sperre) return false;
    sperren();
    const bool ja = da_(&s->ziel) && !strcasecmp(host, s->ziel.host);
    freigeben();
    return ja;
}

static bool name_ruht(void)
{
    if (!s_sperre) return false;
    sperren();
    const bool ja = !strcmp(s_zustand, "ruht") && !s_suchen;
    freigeben();
    return ja;
}

static bool name_offen(waage_auftrag_t *a)
{
    *a = (waage_auftrag_t){0};
    char eigen[NBR_NAME];
    sperren();
    const ziel_t z = s->ziel;
    const bool fest_neu = s_fest_neu;
    memcpy(eigen, s->eigen, sizeof eigen);
    freigeben();
    if (!da_(&z) || z.art != ART_WAAGE || (!z.name[0] && !fest_neu)) return false;
    strcpy(z.name[0] ? a->host : a->ip, z.name[0] ? z.host : z.ip);
    a->port = z.port;
    return waage_auftrag(a, eigen, a->host) && !waage_unter_der_tasse(a->netz, "");
}

static void name_fertig(const waage_auftrag_t *a)
{
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    waage_auftrag_t jetzt_offen;
    if (name_offen(&jetzt_offen) && !strcmp(jetzt_offen.host, a->host) && !strcmp(jetzt_offen.ip, a->ip)) {
        sperren();
        ziel_t z = s->ziel;
        freigeben();
        strcpy(z.name, z.name[0] ? a->netz : "");
        if (z.name[0]) strcpy(z.host, a->netz);
        if (!z.name[0] || speichern("ziel2", &z, sizeof z)) {
            sperren();
            s->ziel = z;
            s_ziel_nr++;
            s_fest_neu = false;
            freigeben();
        }
    }
    xSemaphoreGive(s_ablage);
}
const waage_benennen_t waage_benennen_sieb = {name_offen, name_ruht, name_fertig};

// {"name": …}, wie benennen() in waage_ws.c
static esp_err_t benennen(httpd_req_t *req, const cJSON *b)
{
    const char *name = waage_name_neu(b);
    if (!name) return waage_ablehnen(req, "422 Unprocessable Entity", "Name mit 1 bis 16 Zeichen", "name");
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    sperren();
    const bool da = da_(&s->ziel);
    freigeben();
    const bool ok = da && waage_name_speichern(NAME, name);
    if (ok) {
        sperren();
        strcpy(s->eigen, name);
        s_fest_neu = true;
        freigeben();
        waage_name_bald();
    }
    xSemaphoreGive(s_ablage);
    if (!da) return waage_ablehnen(req, "404 Not Found", "Diese Waage wurde nicht gefunden", "name");
    return ok ? stand_senden(req) : waage_ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
}

// {"id": …, "name": …, "g": …}: ohne id ein neuer, bei einem vorhandenen darf eins von beiden fehlen. weg: löschen
static esp_err_t sieb(httpd_req_t *req, const cJSON *b, bool weg)
{
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(b, "id"), *g = cJSON_GetObjectItemCaseSensitive(b, "g");
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(b, "name");
    int32_t cg = 0;
    if (id && !cJSON_IsNull(id) && !(cJSON_IsNumber(id) && id->valuedouble >= 1 && id->valuedouble <= 255 && id->valuedouble == (int)id->valuedouble))
        return waage_ablehnen(req, "422 Unprocessable Entity", "Eingabe ungültig", "id");
    if (name && !(cJSON_IsString(name) && strlen(name->valuestring) < NBR_NAME && nbr_name_ok(name->valuestring)))
        return waage_ablehnen(req, "422 Unprocessable Entity", "Name mit 1 bis 16 Zeichen", "name");
    if (g && !(cJSON_IsNumber(g) && nwz_leer_von_hand(g->valuedouble, &cg)))
        return waage_ablehnen(req, "422 Unprocessable Entity", "Leergewicht zwischen 50 und 2000 g", "g");
    const uint8_t nr = cJSON_IsNumber(id) ? (uint8_t)id->valuedouble : 0;
    nbr_siebe_t *l = heap_caps_malloc(sizeof *l, MALLOC_CAP_SPIRAM);
    if (!l) return waage_ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    const char *status = "409 Conflict", *text = "Mehr Siebträger passen nicht", *code = "voll";
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    sperren();
    *l = s->siebe;
    freigeben();
    const int i = nbr_sieb(l, nr);
    bool ok;
    if (nr && i < 0) {
        ok = false, status = "404 Not Found", text = "Diesen Siebträger gibt es nicht", code = "id";
    } else if (weg) {
        ok = nbr_sieb_loeschen(l, nr);
    } else {
        char alt[NBR_NAME] = "";
        if (i >= 0) strcpy(alt, l->s[i].name);
        if (i < 0 && (!name || !g)) ok = false, status = "422 Unprocessable Entity", text = "Name und Leergewicht fehlen", code = "g";
        else ok = nbr_sieb_setzen(l, nr, name ? name->valuestring : alt, g ? cg : l->s[i].leer_cg) != 0;
    }
    if (ok && !(ok = speichern("siebe", l, sizeof *l))) status = "500 Internal Server Error", text = "Nicht gespeichert", code = "speicher";
    if (ok) {
        sperren();
        s->siebe = *l;
        s_siebe_neu = false;
        freigeben();
    }
    xSemaphoreGive(s_ablage);
    free(l);
    return ok ? stand_senden(req) : waage_ablehnen(req, status, text, code);
}

static esp_err_t api_schreiben(httpd_req_t *req)
{
    if (!web_erlaubt(req, WEB_BEDIENEN)) return ESP_OK;
    np_sperren();
    const bool gesperrt = n_kern_bootschutz_aktiv(g_kern);
    np_freigeben();
    if (gesperrt) return waage_ablehnen(req, "423 Locked", "Sicherer Modus: nur lesend", "sicherer_modus");
    if (!req->content_len || req->content_len >= KOERPER_MAX) return waage_ablehnen(req, "413 Payload Too Large", "Körper zu groß", "zu_gross");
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
    const bool wiegen = !strcmp(aktion, "wiegen"), an = !strcmp(aktion, "an");
    esp_err_t e;
    if (wiegen || an) {               // hält die Verbindung NWZ_WIEGEN_MS lang
        sperren();
        const bool da = da_(&s->ziel);
        bool platz = true;
        if (da) {
            nwz_wiegen(&s->z, jetzt());
            if (an) s_an = true;
            platz = wecken();
        }
        freigeben();
        e = platz ? stand_senden(req) : waage_ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    } else if (!strcmp(aktion, "siebtraeger")) e = sieb(req, b, false);
    else if (!strcmp(aktion, "siebtraeger_loeschen")) e = sieb(req, b, true);
    else if (!web_erlaubt(req, WEB_EINRICHTEN)) e = ESP_OK;   // wiegen darf jeder, einrichten nur angemeldet
    else if (!strcmp(aktion, "einrichten")) e = einrichten(req, b);
    else if (!strcmp(aktion, "name")) e = benennen(req, b);
    else if (!strcmp(aktion, "entfernen")) {
        sperren();
        const ziel_t nichts = {.leer_cg = s->ziel.leer_cg};
        freigeben();
        e = uebernehmen(req, &nichts);
    } else if (!strcmp(aktion, "suchen")) {
        sperren();
        s_suchen = true;
        const bool platz = wecken();
        if (!platz) s_suchen = false;
        freigeben();
        e = platz ? stand_senden(req) : waage_ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    } else e = waage_ablehnen(req, "400 Bad Request", "Unbekannte Aktion", "eingabe");
    cJSON_Delete(b);
    return e;
}

void waage_zwei_web(httpd_handle_t server)
{
    if (!s_sperre) return;
    const httpd_uri_t wege[] = {
        {.uri = "/api/v1/waage/dosis", .method = HTTP_GET, .handler = api_lesen},
        {.uri = "/api/v1/waage/dosis", .method = HTTP_POST, .handler = api_schreiben},
    };
    for (size_t i = 0; i < sizeof wege / sizeof *wege; i++) httpd_register_uri_handler(server, &wege[i]);
}

void waage_zwei_start(void)
{
    s_ablage = xSemaphoreCreateMutex();
    SemaphoreHandle_t sperre = xSemaphoreCreateMutex();
    s = heap_caps_calloc(1, sizeof *s, MALLOC_CAP_SPIRAM);
    if (!s_ablage || !sperre || !s) {
        ESP_LOGE(TAG, "kein Speicher");
        return;
    }
    laden();
    s_sperre = sperre;
}
