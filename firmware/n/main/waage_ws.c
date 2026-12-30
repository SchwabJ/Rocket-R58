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
#include <strings.h>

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
#include "n_muehle.h"
#include "n_waage_kern.h"
#include "n_waage_ws.h"
#include "plattform.h"
#include "waage_netz.h"
#include "waage_now.h"
#include "waage_tcp.h"

static const char *TAG = "waage";
static const char *NVS_NS = "waage", *NAME = "name";

#define STAPEL 6144
#define KOERPER_MAX 256
#define FUNDE_MAX 6
#define SUCHE_MS 2500
#define SUCHE_FUNK_MS 12000           // die Waage geht im Direktfunk alle Kanäle durch und macht dazwischen Pausen. Treffer stehen sofort in der Liste
#define AUFLOESEN_MS 2000             // endet früher, sobald eine Antwort da ist

typedef enum { ART_WAAGE, ART_HDS, ART_NETZ, ART_DIREKT = ART_NETZ, ART_ANZAHL } art_t;   // bis ART_NETZ im WLAN, danach Direktfunk
static const char *const ART[] = {"waage", "hds", "direkt"}, *const DIENST[] = {"_rocketwaage", "_decentscale"};
typedef struct {
    char name[40];                    // aus mDNS, leer = feste Adresse
    char host[40];                    // Rechnername dazu, ohne „.local“. Direktfunk: die Funkadresse (die Größe bleibt, sonst gilt Gespeichertes nicht mehr)
    char ip[16];                      // nur bei fester Adresse gespeichert
    uint16_t port;
    uint8_t art;
} ziel_t;

// s_ablage (NVS) immer vor s_sperre (alles Übrige, nur kurz) nehmen
static SemaphoreHandle_t s_ablage, s_sperre;
static ziel_t s_ziel;
static char s_eigen[NBR_NAME];         // selbst vergebener Name, leer = Gerätename
static uint32_t s_ziel_nr;            // zählt Änderungen: Die Aufgabe trennt die alte Verbindung
static ziel_t s_funde[FUNDE_MAX];
static int s_funde_n;
static bool s_suchen, s_sucht;
static nww_wunsch_t s_wunsch;
static bool s_fest_neu;               // umbenannt, und die Adresse ist von Hand eingetragen: Was sie jetzt sagt, ist unbekannt
static bool s_messen;                 // Zähler des Direktfunks auf null
static struct {
    bool verbunden;
    const char *zustand;              // fester Text
    nww_form_t form;
    char modell[24], fassung[12];
    int8_t rssi;
    uint32_t werte, verworfen, abbrueche;
    bool wiegt;                       // eingeschaltet
    char ip[16];                      // womit gerade verbunden wird
    nwz_akku_t akku;
    struct {                          // Direktfunk, seit „messen“
        uint32_t pakete, luecken, doppelt;
        int32_t pause_ms;
        int verzug_ms, verzug_max_ms; // −1 = zu wenig Werte
        int8_t rssi_min;
        uint8_t kanal;
    } funk;
} s_stand = {.zustand = "aus"};
static TaskHandle_t s_aufgabe;

// Gehört der Aufgabe
typedef struct {
    nww_t w;
    ziel_t ziel;
    uint32_t nr;
    bool verbunden;                   // und sie hat schon Gewichte geschickt
    nwk_maschine_t m;
    mdns_search_once_t *frage[ART_NETZ];
    nwn_t n;                          // Direktfunk
    int64_t funk_bis, funk_ms;        // Ende der Suche, letzte Auswertung
    ziel_t funde[FUNDE_MAX];
    int funde_n;
    char ip[16];                      // aufgelöst, leer = noch keine
    mdns_search_once_t *aufl;
    bool geloest, veraltet;           // veraltet: Die laufende Auflösung gilt noch der vorigen Waage
    nwz_akku_t akku;                  // GET /stand neben der Verbindung, nie im Bezug
    bool akku_neu;                    // noch nicht im Kern
    bool akku_fehlt;                  // diese Fassung kennt keinen Akku: nicht noch einmal fragen
    char akku_fassung[12];
    wtcp_abruf_t abruf;
    uint8_t abruf_ip[4];
    char antwort[AKKU_ANTWORT_MAX];
} arbeit_t;

static int64_t jetzt(void) { return esp_timer_get_time() / 1000; }
static int64_t uhr(void *ctx) { return (void)ctx, jetzt(); }
static bool da_(const ziel_t *z) { return z->name[0] || z->ip[0]; }
static bool direkt(const ziel_t *z) { return z->art == ART_DIREKT && da_(z); }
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
    uint8_t egal[6];
    if (s_ziel.art == ART_DIREKT && !nwn_mac_lesen(s_ziel.host, egal)) memset(&s_ziel, 0, sizeof s_ziel);
    if (da_(&s_ziel)) waage_name_laden(NAME, s_eigen);
}

// ------------------------------------------------------------------ Selbst vergebener Name, auch für waage_zwei.c
void waage_name_laden(const char *schluessel, char name[NBR_NAME])
{
    nvs_handle_t h;
    size_t n = NBR_NAME;
    name[0] = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_str(h, schluessel, name, &n) != ESP_OK || !nbr_name_ok(name)) name[0] = 0;
    nvs_close(h);
}

bool waage_name_speichern(const char *schluessel, const char *name)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t f = name[0] ? nvs_set_str(h, schluessel, name) : nvs_erase_key(h, schluessel);
    if (f == ESP_ERR_NVS_NOT_FOUND) f = ESP_OK;
    if (f == ESP_OK) f = nvs_commit(h);
    nvs_close(h);
    if (f != ESP_OK) ESP_LOGE(TAG, "Name nicht gespeichert: %s", esp_err_to_name(f));
    return f == ESP_OK;
}

const char *waage_name_neu(const cJSON *b)
{
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(b, "name");
    if (!j || cJSON_IsNull(j)) return "";
    const char *t = cJSON_GetStringValue(j);
    return t && (!t[0] || (strlen(t) < NBR_NAME && nbr_name_ok(t))) ? t : NULL;
}

// Gehört auch waage_zwei.c: dieselbe Waage nicht für Tasse und Kaffeemehl
bool waage_unter_der_tasse(const char *host, const char *ip)
{
    sperren();
    const bool netz = da_(&s_ziel) && !direkt(&s_ziel);
    const bool ja = netz && ((host[0] && !strcasecmp(host, s_ziel.host)) || (ip[0] && (!strcmp(ip, s_ziel.ip) || !strcmp(ip, s_stand.ip))));
    freigeben();
    return ja;
}

// Ein Name, der im WLAN schon vergeben ist, geht nicht an die Waage: Sie hieße dann „…-2“, und die Rocket fände die falsche
bool waage_auftrag(waage_auftrag_t *a, const char *eigen, const char *host)
{
    if (!eigen[0]) return false;
    nww_geraetename(a->geraet, eigen);
    nww_netzname(a->netz, a->geraet);
    return a->geraet[0] && strcmp(a->netz, CONFIG_N_HOSTNAME) && strcasecmp(a->netz, host);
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
bool waage_adresse_ok(const char *ip, uint8_t aus[4])
{
    uint8_t eigen[4], maske[4];
    return muehle_netz(eigen, maske) && nmu_adresse(ip, eigen, maske, aus);
}

// Die Waage antwortet auch mit IPv6 (fe80::): nur IPv4 zählt
bool waage_v4(const mdns_result_t *r, char ip[16])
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
    if (!z.name[0] || !z.host[0] || (waage_v4(r, z.ip) && !waage_adresse_ok(z.ip, egal))) return;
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
        if (waage_v4(e, ip) && waage_adresse_ok(ip, egal)) memcpy(a->ip, ip, sizeof a->ip);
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
        a->funk_bis = wnow_an() ? jetzt() + SUCHE_FUNK_MS : 0;
        nwn_suchen(&a->n, a->funk_bis != 0);
        for (int i = 0; i < ART_NETZ; i++) a->frage[i] = mdns_query_async_new(NULL, DIENST[i], "_tcp", MDNS_TYPE_PTR, SUCHE_MS, FUNDE_MAX, NULL);
        return;
    }
    if (!sucht) return;
    wnow_runde(&a->n, &a->w, 0);
    bool offen = jetzt() < a->funk_bis;
    for (int i = 0; i < ART_NETZ; i++) {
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
    ziel_t alle[FUNDE_MAX];
    int n = a->funde_n;
    memcpy(alle, a->funde, sizeof alle);
    for (int i = 0; i < a->n.funde && n < FUNDE_MAX; i++) {
        ziel_t *z = &alle[n++];
        *z = (ziel_t){.art = ART_DIREKT};
        snprintf(z->name, sizeof z->name, "%s", a->n.fund[i].name[0] ? a->n.fund[i].name : "Waage");
        nwn_mac_text(z->host, a->n.fund[i].mac);
    }
    if (!offen) {
        nwn_suchen(&a->n, false);
        if (!direkt(&a->ziel)) wnow_aus();
    }
    sperren();
    memcpy(s_funde, alle, sizeof s_funde);
    s_funde_n = n;
    s_sucht = offen;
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
    sperren();
    if (a->nr == s_ziel_nr) memcpy(n.eigen, s_eigen, sizeof n.eigen);
    freigeben();
    const bool frei = np_versuchen();
    if (frei) {
        if (!n_waage_maschine(g_kern, &a->m)) a->m.bekannt = false;
        n_waage_netz(g_kern, &n);
        if (a->akku_neu) n_waage_akku_setzen(g_kern, NWK_TASSE, &a->akku), a->akku_neu = false;
        nww_meldung_t q;
        while (nww_meldung(&a->w, &q)) {
            if (q.art == NWW_GEWICHT) n_waage_probe(g_kern, q.ms, &q.probe);
            else if (q.art == NWW_TARA) n_waage_tara(g_kern, q.ms, q.sprung);
            else n_waage_an(g_kern, q.neustart, q.rest_s);
        }
        np_freigeben();
    }
    nww_maschine(&a->w, jetzt(), &a->m);
    return frei;
}

static void akku_merken(arbeit_t *a)
{
    a->akku_neu = true;
    sperren();
    if (a->nr == s_ziel_nr) s_stand.akku = a->akku;
    freigeben();
}

// Akku der Waage: selten, ein Schritt je Takt, und mit dem Hebel ist sofort Schluss
static void akku_takt(arbeit_t *a)
{
    const int64_t ms = jetzt();
    if (!nww_akku_frei(&a->w, ms, &a->m)) {
        wtcp_abruf_ende(&a->abruf);
        return;
    }
    if (a->abruf.laeuft) {
        int8_t balken;
        bool laedt;
        if (wtcp_abruf_schritt(&a->abruf, ms) != 1) return;
        const int da = nwz_akku_lesen(a->antwort, &balken, &laedt);
        if (da < 0) return;
        a->akku_fehlt = !da;
        memcpy(a->akku_fassung, a->w.fassung, sizeof a->akku_fassung);
        nwz_akku_merken(&a->akku, ms, balken, laedt);
        akku_merken(a);
        return;
    }
    if (a->akku_fehlt && !strcmp(a->akku_fassung, a->w.fassung)) return;
    if (!nwz_akku_faellig(&a->akku, ms) || heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < AKKU_FREI_MIN) return;
    nwz_akku_gefragt(&a->akku, ms);
    (void)wtcp_abruf_start(&a->abruf, a->abruf_ip, a->ziel.port, ms, a->antwort, sizeof a->antwort);
}

// Zähler für /api/v1/waage, einmal je Sekunde: Die Auswertung geht alle Fächer durch
static void funk_stand(arbeit_t *a)
{
    sperren();
    const bool neu = s_messen;
    s_messen = false;
    freigeben();
    if (neu) nwn_messen(&a->n);
    if (!neu && jetzt() - a->funk_ms < 1000) return;
    a->funk_ms = jetzt();
    const nwn_messung_t *m = &a->n.mess;
    int p = -1, h = -1;
    if (!nfk_verzug(&m->verzug, &p, &h)) p = h = -1;
    a->w.rssi = m->rssi;
    sperren();
    s_stand.funk.pakete = m->pakete;
    s_stand.funk.luecken = m->luecken;
    s_stand.funk.doppelt = m->doppelt;
    s_stand.funk.pause_ms = m->pause_ms;
    s_stand.funk.verzug_ms = p;
    s_stand.funk.verzug_max_ms = h;
    s_stand.funk.rssi_min = m->rssi_min;
    s_stand.funk.kanal = a->n.kanal;
    freigeben();
}

// Der ESP hat Wichtigeres im WLAN: Das kleine Display bekommt Software, oder er ist zum Anlernen der Steckdose fort
static bool ruht(void) { return n_kern_flashmodus(g_kern) || muehle_anlernen_laeuft(); }

// Der Direktfunk braucht nur ein laufendes WLAN-Teil, weder Router noch Adresse: Fällt das Netz im Bezug aus, wiegt er weiter
static bool netz_ok(const arbeit_t *a) { return !funk_fremd() && (direkt(&a->ziel) || geraet_wlan_ok()); }

static bool takt(void *ctx)
{
    arbeit_t *a = ctx;
    if (ruht() || !netz_ok(a)) return false;
    // Schickt eine Gegenstelle ohne Pause, wartet select() nie. Hier kommen auch dann Leerlauf und mDNS an die Reihe
    vTaskDelay(pdMS_TO_TICKS(20));
    suche_takt(a);
    kern_takt(a);
    if (direkt(&a->ziel)) funk_stand(a);
    else akku_takt(a);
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
    s_stand.wiegt = a->w.wiegt;
    s_stand.werte = a->w.werte;
    s_stand.verworfen = a->w.verworfen + a->n.verworfen;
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

// Beim Suchen wartet die Waage nur rund 60 ms je Kanal auf Antwort: so lange auf den Direktfunk hören statt schlafen
static void pause(arbeit_t *a)
{
    const int64_t bis = jetzt() + 100;
    if (jetzt() >= a->funk_bis) vTaskDelay(pdMS_TO_TICKS(100));
    else while (jetzt() < bis) wnow_runde(&a->n, &a->w, 20);
}

static void aufgabe(void *arg)
{
    arbeit_t *a = arg;
    const wtcp_umfeld_t u = {uhr, takt, a};
    int64_t ende = 0;                 // der letzten Verbindung, 0 = gleich verbinden
    int fehlschlaege = 0;
    bool gemeldet = false;
    for (;; pause(a)) {
        if (ruht()) {                 // einmal „getrennt“ melden, danach den Kern ganz in Ruhe lassen
            wnow_aus();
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
            memset(&a->akku, 0, sizeof a->akku);
            a->akku_neu = true, a->akku_fehlt = false;
            s_stand.akku = a->akku;
            nww_neue_waage(&a->w, direkt(&s_ziel) ? NWW_FORM_FUNK : s_ziel.art == ART_HDS ? NWW_FORM_HDS : NWW_FORM_UNBEKANNT);
            uint8_t mac[6];
            nwn_koppeln(&a->n, direkt(&s_ziel) && nwn_mac_lesen(s_ziel.host, mac) ? mac : NULL);
            if (direkt(&s_ziel)) nww_name(a->w.modell, sizeof a->w.modell, s_ziel.name);
            else if (!s_sucht) wnow_aus();
            ende = 0;
            fehlschlaege = 0;
            s_stand.abbrueche = 0;
        }
        memcpy(s_stand.ip, a->ip, sizeof s_stand.ip);
        freigeben();
        kern_takt(a);
        const bool da = da_(&a->ziel);
        if (!netz_ok(a)) {
            wnow_aus();
            zustand(da ? "kein_wlan" : "aus");
            ende = 0;
            continue;
        }
        suche_takt(a);
        if (!da) zustand("aus");
        if (direkt(&a->ziel)) {       // keine Pause: Er hört nur zu, das erste Gewicht verbindet
            if (!fehlschlaege) zustand("verbindet");
            const uint32_t vorher = a->w.werte;
            const char *grund = wnow_lauf(&a->n, &a->w, &u);
            if (!grund) continue;
            if (a->w.werte == vorher) vTaskDelay(pdMS_TO_TICKS(900));   // der Funk startet nicht: nicht zehnmal je Sekunde versuchen
            zustand(grund);
            fehlschlaege = 1;         // der Grund bleibt stehen, bis sie wieder da ist
            if (a->w.werte == vorher) continue;
            sperren();
            s_stand.abbrueche++;
            freigeben();
            ESP_LOGI(TAG, "getrennt: %s", grund);
            continue;
        }
        // Die Pause rechnet jede Runde neu: Beginnt ein Bezug, wird sie sofort kürzer
        if (!da || (ende && jetzt() < ende + nww_pause(&a->m, fehlschlaege)) || !aufloesen(a)) continue;
        a->geloest = false;
        uint8_t ip[4];
        const uint32_t werte = a->w.werte;
        const char *grund = a->ip[0] ? "nicht_erreichbar" : "nicht_gefunden";
        if (a->ip[0] && waage_adresse_ok(a->ip, ip)) {
            if (!fehlschlaege) zustand("verbindet");   // sonst bleibt der letzte Grund stehen
            sperren();
            memcpy(s_stand.ip, a->ip, sizeof s_stand.ip);
            freigeben();
            memcpy(a->abruf_ip, ip, sizeof ip);
            grund = wtcp_lauf(&a->w, ip, a->ziel.port, &u);
            wtcp_abruf_ende(&a->abruf);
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
    nwn_init(&a->n, esp_random());
    a->nr = s_ziel_nr - 1;
    if (xTaskCreateWithCaps(aufgabe, "n_waage", STAPEL, a, 3, &s_aufgabe, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return true;
    ESP_LOGE(TAG, "Aufgabe nicht angelegt");
    free(a);
    s_aufgabe = NULL;
    return false;
}

// ------------------------------------------------------------------ REST: /api/v1/waage
esp_err_t waage_antworten(httpd_req_t *req, const char *status, const char *json)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

esp_err_t waage_ablehnen(httpd_req_t *req, const char *status, const char *text, const char *code)
{
    char b[200];
    snprintf(b, sizeof b, "{\"fehler\":\"%s\",\"code\":\"%s\"}", text, code);
    return waage_antworten(req, status, b);
}

static void text_oder_null(cJSON *j, const char *name, const char *t)
{
    if (t && t[0]) cJSON_AddStringToObject(j, name, t);
    else cJSON_AddNullToObject(j, name);
}

// Der letzte Stand des Akkus, auch ohne Verbindung. null = die Waage meldet keinen
void waage_akku_json(cJSON *j, const nwz_akku_t *a, int64_t ms, bool warnung)
{
    if (!a || !a->n || (a->w[0].balken < 0 && !a->w[0].laedt)) {
        cJSON_AddNullToObject(j, "akku");
        return;
    }
    cJSON *k = cJSON_AddObjectToObject(j, "akku");
    if (a->w[0].balken >= 0) cJSON_AddNumberToObject(k, "balken", a->w[0].balken);
    else cJSON_AddNullToObject(k, "balken");
    cJSON_AddBoolToObject(k, "laedt", a->w[0].laedt);
    cJSON_AddNumberToObject(k, "alter_s", (double)((ms - a->ms) / 1000));
    cJSON_AddBoolToObject(k, "warnung", warnung);
}

static esp_err_t stand_senden(httpd_req_t *req)
{
    cJSON *j = cJSON_CreateObject();
    np_sperren();
    const bool warnung = n_waage_akku_warnung(g_kern, NWK_TASSE);
    np_freigeben();
    sperren();
    const bool da = da_(&s_ziel);
    cJSON_AddBoolToObject(j, "eingerichtet", da);
    text_oder_null(j, "name", s_ziel.name);
    text_oder_null(j, "eigener_name", s_eigen);
    const bool funk = direkt(&s_ziel);
    text_oder_null(j, "adresse", funk ? s_ziel.host : s_ziel.name[0] ? da ? s_stand.ip : NULL : s_ziel.ip);
    if (da && !funk) cJSON_AddNumberToObject(j, "port", s_ziel.port);
    else cJSON_AddNullToObject(j, "port");
    text_oder_null(j, "art", !da ? NULL : funk || s_stand.form == NWW_FORM_UNBEKANNT ? ART[s_ziel.art] : ART[s_stand.form == NWW_FORM_HDS]);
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
    waage_akku_json(j, da ? &s_stand.akku : NULL, jetzt(), warnung);
    cJSON_AddBoolToObject(j, "sucht", s_sucht || s_suchen);
    if (funk) {                       // seit der Einrichtung oder „messen“
        cJSON *d = cJSON_AddObjectToObject(j, "direktfunk");
        cJSON_AddNumberToObject(d, "kanal", s_stand.funk.kanal);
        cJSON_AddNumberToObject(d, "pakete", s_stand.funk.pakete);
        cJSON_AddNumberToObject(d, "luecken", s_stand.funk.luecken);
        cJSON_AddNumberToObject(d, "doppelt", s_stand.funk.doppelt);
        cJSON_AddNumberToObject(d, "laengste_pause_ms", s_stand.funk.pause_ms);
        cJSON_AddNumberToObject(d, "verzug_ms", s_stand.funk.verzug_ms);
        cJSON_AddNumberToObject(d, "verzug_max_ms", s_stand.funk.verzug_max_ms);
        cJSON_AddNumberToObject(d, "rssi_min", s_stand.funk.rssi_min);
    }
    // Kleinster freier Stapel der Aufgabe seit ihrem Start in Byte, null = sie läuft nicht
    if (s_aufgabe) cJSON_AddNumberToObject(j, "stapel_frei", uxTaskGetStackHighWaterMark(s_aufgabe));
    else cJSON_AddNullToObject(j, "stapel_frei");
    cJSON *f = cJSON_AddArrayToObject(j, "gefunden");
    for (int i = 0; i < s_funde_n; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "name", s_funde[i].name);
        text_oder_null(e, "adresse", s_funde[i].art == ART_DIREKT ? s_funde[i].host : s_funde[i].ip);
        cJSON_AddNumberToObject(e, "port", s_funde[i].port);
        cJSON_AddStringToObject(e, "art", ART[s_funde[i].art]);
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

// {"name": …} aus der Liste der Gefundenen oder {"adresse": …, "port": …, "art": …}
static esp_err_t einrichten(httpd_req_t *req, const cJSON *b)
{
    ziel_t z = {.port = 80};
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "name"));
    const char *ip = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "adresse"));
    const char *welche = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "art"));   // dieselbe Waage kann im WLAN und im Direktfunk da sein
    if (name && name[0]) {
        bool da = false;
        sperren();
        for (int i = 0; i < s_funde_n && !da; i++)
            if (!strcmp(s_funde[i].name, name) && (!welche || !strcmp(ART[s_funde[i].art], welche)) &&
                (!ip || !strcmp(s_funde[i].art == ART_DIREKT ? s_funde[i].host : s_funde[i].ip, ip))) z = s_funde[i], da = true;
        freigeben();
        z.ip[0] = 0;                  // die Adresse wird jedes Mal neu erfragt
        if (!da) return waage_ablehnen(req, "422 Unprocessable Entity", "Diese Waage wurde nicht gefunden", "name");
    } else {
        const cJSON *port = cJSON_GetObjectItemCaseSensitive(b, "port"), *art = cJSON_GetObjectItemCaseSensitive(b, "art");
        uint8_t roh[4];
        if (!ip || strlen(ip) >= sizeof z.ip || !waage_adresse_ok(ip, roh)) return waage_ablehnen(req, "422 Unprocessable Entity", "Keine Adresse im eigenen Netz", "adresse");
        if (port && (!cJSON_IsNumber(port) || port->valuedouble < 1 || port->valuedouble > 65535)) return waage_ablehnen(req, "422 Unprocessable Entity", "Eingabe ungültig", "port");
        if (port) z.port = (uint16_t)port->valuedouble;
        if (art && (!cJSON_IsString(art) || (strcmp(art->valuestring, ART[ART_WAAGE]) && strcmp(art->valuestring, ART[ART_HDS]))))
            return waage_ablehnen(req, "422 Unprocessable Entity", "Eingabe ungültig", "art");
        z.art = art && !strcmp(art->valuestring, ART[ART_HDS]) ? ART_HDS : ART_WAAGE;
        strcpy(z.ip, ip);
    }
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    const bool ok = speichern(&z);
    bool platz = true, andere = false;
    if (ok) {
        sperren();
        andere = !z.name[0] || strcmp(z.name, s_ziel.name);
        if (andere) s_eigen[0] = 0;
        s_ziel = z;
        s_ziel_nr++;
        s_stand.verbunden = false;
        s_stand.zustand = "verbindet";
        s_stand.form = NWW_FORM_UNBEKANNT;
        s_stand.ip[0] = 0;
        platz = aufgabe_anlegen();
        freigeben();
        if (andere) waage_name_speichern(NAME, "");
    }
    xSemaphoreGive(s_ablage);
    if (!ok) return waage_ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
    return platz ? stand_senden(req) : waage_ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
}

// ------------------------------------------------------------------ Name an die Waage selbst (waage_name.c)
static bool name_ruht(void)
{
    if (!s_sperre) return false;
    sperren();
    const bool ja = !s_stand.verbunden || !s_stand.wiegt;
    freigeben();
    return ja;
}

static bool name_offen(waage_auftrag_t *a)
{
    *a = (waage_auftrag_t){.port = 80};
    char eigen[NBR_NAME];
    sperren();
    const ziel_t z = s_ziel;
    const bool fest_neu = s_fest_neu;
    memcpy(eigen, s_eigen, sizeof eigen);
    freigeben();
    if (!da_(&z) || z.art == ART_HDS) return false;
    if (!z.name[0]) {
        strcpy(a->ip, z.ip);
        a->port = z.port;
        return waage_auftrag(a, eigen, "") && fest_neu && !waage_fuer_siebtraeger(a->netz);
    }
    if (direkt(&z)) {                 // gemerkt ist die Funkadresse. Im WLAN heißt sie nach ihrem Namen
        char alt[NWW_GERAETENAME];
        nww_geraetename(alt, z.name);
        nww_netzname(a->host, alt);
        // Heißt die andere Waage genauso, ist nicht klar, welche antwortet
        if (waage_fuer_siebtraeger(a->host)) return false;
    } else {
        strcpy(a->host, z.host);
        a->port = z.port;
    }
    return waage_auftrag(a, eigen, a->host) && !waage_fuer_siebtraeger(a->netz);
}

static void name_fertig(const waage_auftrag_t *a)
{
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    sperren();
    ziel_t z = s_ziel;
    freigeben();
    waage_auftrag_t jetzt_offen;
    const bool gilt = name_offen(&jetzt_offen) && !strcmp(jetzt_offen.host, a->host) && !strcmp(jetzt_offen.ip, a->ip);   // inzwischen eine andere eingerichtet?
    if (gilt && z.name[0]) {
        const bool funk = direkt(&z);
        strcpy(z.name, funk ? a->geraet : a->netz);
        if (!funk) strcpy(z.host, a->netz);
        if (speichern(&z)) {
            sperren();
            s_ziel = z;
            if (!funk) s_ziel_nr++;   // neue Adresse suchen. Der Direktfunk läuft weiter
            freigeben();
        }
    } else if (gilt) {
        sperren();
        s_fest_neu = false;
        freigeben();
    }
    xSemaphoreGive(s_ablage);
}
const waage_benennen_t waage_benennen_tasse = {name_offen, name_ruht, name_fertig};

static esp_err_t entfernen(httpd_req_t *req)
{
    const ziel_t leer = {0};
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    const bool ok = speichern(&leer);
    if (ok) {
        sperren();
        s_ziel = leer;
        s_eigen[0] = 0;
        s_ziel_nr++;
        freigeben();
        waage_name_speichern(NAME, "");
    }
    xSemaphoreGive(s_ablage);
    return ok ? stand_senden(req) : waage_ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
}

// {"name": …}: gilt sofort in der Anzeige. An die Waage selbst geht er, sobald sie frei ist (waage_name.c)
static esp_err_t benennen(httpd_req_t *req, const cJSON *b)
{
    const char *name = waage_name_neu(b);
    if (!name) return waage_ablehnen(req, "422 Unprocessable Entity", "Name mit 1 bis 16 Zeichen", "name");
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    sperren();
    const bool da = da_(&s_ziel);
    freigeben();
    const bool ok = da && waage_name_speichern(NAME, name);
    if (ok) {
        sperren();
        strcpy(s_eigen, name);
        s_fest_neu = true;
        freigeben();
        waage_name_bald();
    }
    xSemaphoreGive(s_ablage);
    if (!da) return waage_ablehnen(req, "404 Not Found", "Diese Waage wurde nicht gefunden", "name");
    return ok ? stand_senden(req) : waage_ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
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
    if (bezug && w != NWW_W_AN) return waage_ablehnen(req, "409 Conflict", "Nicht während des Bezugs", "bezug");
    sperren();
    const bool da = s_stand.verbunden;
    if (da) s_wunsch = w;
    freigeben();
    return da ? waage_antworten(req, "202 Accepted", "{\"ok\":true}") : waage_ablehnen(req, "409 Conflict", "Die Waage ist nicht verbunden", "getrennt");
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
    esp_err_t e;
    if (!strcmp(aktion, "tara")) e = wunsch(req, NWW_W_TARA);
    else if (!strcmp(aktion, "an")) e = wunsch(req, NWW_W_AN);
    else if (!strcmp(aktion, "aus")) e = wunsch(req, NWW_W_AUS);
    else if (!web_erlaubt(req, WEB_EINRICHTEN)) e = ESP_OK;   // bedienen darf jeder, einrichten nur angemeldet
    else if (!strcmp(aktion, "einrichten")) e = einrichten(req, b);
    else if (!strcmp(aktion, "entfernen")) e = entfernen(req);
    else if (!strcmp(aktion, "name")) e = benennen(req, b);
    else if (!strcmp(aktion, "messen")) {   // Reichweite des Direktfunks prüfen: Zähler auf null
        sperren();
        s_messen = true;
        freigeben();
        e = waage_antworten(req, "202 Accepted", "{\"ok\":true}");
    } else if (!strcmp(aktion, "suchen")) {
        sperren();
        const bool platz = aufgabe_anlegen();
        if (platz) s_suchen = true;
        freigeben();
        e = platz ? waage_antworten(req, "202 Accepted", "{\"ok\":true}") : waage_ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    } else e = waage_ablehnen(req, "400 Bad Request", "Unbekannte Aktion", "eingabe");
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
