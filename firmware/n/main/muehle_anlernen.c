// Meross-Steckdose ohne Konto anlernen: die Rückrufe für n_muehle_anlernen.c, der Auftrag aus der App und die Vormerkung im NVS.
//
// Läuft in der Mühlen-Aufgabe (interner Stapel, sie darf ins NVS schreiben). Die Hauptplatine regelt unabhängig vom ESP weiter.
// Schlüssel und WLAN-Passwort stehen in keinem Log, Journal und keiner Antwort. Die Vormerkung (NVS, Bereich „muehle“, Einträge mit a…)
// enthält den neuen Schlüssel: Bricht etwas ab, nachdem die Steckdose ihn hat, ist sie sonst nicht mehr zu erreichen.
#include "muehle_anlernen.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/etharp.h"
#include "lwip/tcpip.h"
#include "nvs.h"

#include "anlern_funk.h"
#include "muehle_ecdh.h"
#include "n_muehle_http.h"
#include "n_muehle_krypt.h"
#include "plattform.h"

static const char *TAG = "anlernen";
static const char *NVS_NS = "muehle";

#define GLEICH_MS 3500                             // so lange fragt die App noch ab und sieht, dass es losgeht
#define HIN_MS 20000
#define SUCHEN_MAL 3
#define ARP_GLEICHZEITIG 6                         // die Tabelle von lwIP fasst zehn
#define ARP_WARTEN_MS 250
#define ECDH_STAPEL 8192
#define INTERN_MIN 12288                           // interner RAM: so viel muss frei sein …
#define INTERN_BLOCK 4096                          // … und so viel am Stück

typedef enum { TU_NICHTS = 0, TU_ANLERNEN, TU_FINDEN, TU_FINDEN_START } auftrag_t;
typedef struct {                                   // PSRAM, nur während eines Auftrags
    nma_arbeit_t arbeit;
    nma_heim_t heim;
    nma_neu_t vorher, neu;
    nma_netz_t netz, funde[NMA_NETZE_MAX], einzeln[2];
} lauf_t;

static SemaphoreHandle_t s_sperre;                 // nur kurz, nie zusammen mit den Sperren von muehle.c in anderer Reihenfolge
static nma_stand_t s_stand;
static int64_t s_bis_ms;
static auftrag_t s_auftrag;
static bool s_laeuft;
static volatile bool s_abbruch;
static char s_netz[33];                            // gewählt oder eingetippt, „“ = suchen

static int64_t jetzt(void) { return esp_timer_get_time() / 1000; }
static void sperren(void) { xSemaphoreTake(s_sperre, portMAX_DELAY); }
static void freigeben(void) { xSemaphoreGive(s_sperre); }

static void schritt(void *ctx, nma_schritt_t s)
{
    (void)ctx;
    static const int DAUER[] = {[NMA_S_SUCHT] = 20, [NMA_S_GLEICH] = 95, [NMA_S_DORT] = 90, [NMA_S_ZURUECK] = 60, [NMA_S_FINDET] = 150, [NMA_S_FEHLER] = 0};
    ESP_LOGI(TAG, "%s", nma_schritt_text(s));
    sperren();
    s_stand.schritt = s;
    s_bis_ms = jetzt() + DAUER[s] * 1000LL;
    freigeben();
}

// ------------------------------------------------------------------ Vormerkung
static void text_lesen(nvs_handle_t h, const char *name, char *ziel, size_t max)
{
    size_t n = max;
    if (nvs_get_str(h, name, ziel, &n) != ESP_OK) ziel[0] = 0;
}

// auto_ = nach einem Neustart von selbst suchen
static bool vormerkung_lesen(nma_neu_t *n, bool *auto_)
{
    nvs_handle_t h;
    uint8_t a = 0;
    memset(n, 0, sizeof *n);
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    text_lesen(h, "akey", n->schluessel, sizeof n->schluessel);
    text_lesen(h, "auuid", n->uuid, sizeof n->uuid);
    text_lesen(h, "amac", n->mac[0], sizeof n->mac[0]);
    text_lesen(h, "amac2", n->mac[1], sizeof n->mac[1]);
    text_lesen(h, "aart", n->art, sizeof n->art);
    nvs_get_u8(h, "aauto", &a);
    nvs_close(h);
    if (auto_) *auto_ = a != 0;
    return n->schluessel[0] && n->uuid[0] && n->mac[0][0];
}

static bool vormerken(void *ctx, const nma_neu_t *n)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    const bool ok = nvs_set_str(h, "auuid", n->uuid) == ESP_OK && nvs_set_str(h, "amac", n->mac[0]) == ESP_OK &&
                    nvs_set_str(h, "amac2", n->mac[1]) == ESP_OK && nvs_set_str(h, "aart", n->art) == ESP_OK &&
                    nvs_set_u8(h, "aauto", 1) == ESP_OK && nvs_set_str(h, "akey", n->schluessel) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok) {
        sperren();
        s_stand.vorgemerkt = true;
        freigeben();
    }
    return ok;
}

static void nicht_mehr_von_selbst(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u8(h, "aauto", 0) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

static void vormerkung_weg(void)
{
    static const char *const NAME[] = {"akey", "auuid", "amac", "amac2", "aart", "aauto"};
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    for (size_t i = 0; i < sizeof NAME / sizeof *NAME; i++) nvs_erase_key(h, NAME[i]);
    nvs_commit(h);
    nvs_close(h);
    sperren();
    s_stand.vorgemerkt = false;
    freigeben();
}

// ------------------------------------------------------------------ Rückrufe
static bool abbruch(void *ctx) { (void)ctx; return s_abbruch; }
static bool hin(void *ctx, const nma_netz_t *n) { (void)ctx; return anlern_funk_hin(n, HIN_MS); }
static void zurueck(void *ctx) { (void)ctx; anlern_funk_zurueck(); }
static bool daheim(void *ctx) { (void)ctx; return anlern_funk_daheim(); }
static bool offen(void *ctx, const char *ssid)
{
    lauf_t *l = ctx;
    const int n = anlern_funk_suchen(ssid, l->einzeln, 2);
    for (int i = 0; i < n; i++)
        if (l->einzeln[i].offen && !strcmp(l->einzeln[i].ssid, ssid)) return true;
    return false;
}

// Alle Adressen im eigenen /24 nach ihrer Hardwareadresse fragen: rund 11 s, ohne eine Verbindung zu fremden Geräten
static bool finden(void *ctx, const char mac[2][13], char aus[16])
{
    (void)ctx;
    uint8_t ip[4], maske[4];
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    struct netif *n = sta ? esp_netif_get_netif_impl(sta) : NULL;
    if (!n || !muehle_netz(ip, maske)) return false;
    for (int a = 1; a <= 254; a += ARP_GLEICHZEITIG) {
        if (s_abbruch || !anlern_funk_daheim()) return false;
        LOCK_TCPIP_CORE();
        for (int i = a; i < a + ARP_GLEICHZEITIG && i <= 254; i++) {
            ip4_addr_t z;
            IP4_ADDR(&z, ip[0], ip[1], ip[2], i);
            if (i != ip[3]) etharp_query(n, &z, NULL);   // trägt sie ein, etharp_request allein täte das nicht
        }
        UNLOCK_TCPIP_CORE();
        vTaskDelay(pdMS_TO_TICKS(ARP_WARTEN_MS));
        for (int i = a; i < a + ARP_GLEICHZEITIG && i <= 254; i++) {
            char m[13];
            muehle_mac((const uint8_t[4]){ip[0], ip[1], ip[2], (uint8_t)i}, m);
            if (!m[0] || (strcmp(m, mac[0]) != 0 && strcmp(m, mac[1]) != 0)) continue;
            snprintf(aus, 16, "%u.%u.%u.%u", ip[0], ip[1], ip[2], (unsigned)i);
            return true;
        }
    }
    return false;
}

static int hole(void *ctx, const char *ip, const char *koerper, size_t laenge, bool krypt, char *antwort, size_t max, size_t *n)
{
    (void)ctx;
    *n = 0;
    // Hat die Frist uns schon zurückgeholt, darf nichts davon ins Heimnetz gehen. Umgekehrt genauso
    if (anlern_funk_unterwegs() != !strcmp(ip, NMA_ADRESSE)) return -1;
    const bool dort = !strcmp(ip, NMA_ADRESSE);    // im Heimnetz derselbe Typ wie beim Schalten (muehle.c)
    const int s = nmh_hole(ip, 80, !krypt ? "application/json" : dort ? "text/plain; charset=utf-8" : "application/octet-stream", koerper, laenge, NMA_FRIST_MS,
                           antwort, max, n);
    ESP_LOGI(TAG, "%s: Antwort %d, %u Byte", krypt ? "verschlüsselt" : "Klartext", s, (unsigned)*n);   // nie den Inhalt
    return s;
}

static int64_t zeit_ms(void *ctx) { (void)ctx; return jetzt(); }
static int64_t zeit_s(void *ctx) { (void)ctx; return geraet_ntp_ok() ? (int64_t)time(NULL) : 0; }
static void warten(void *ctx, int ms) { (void)ctx; vTaskDelay(pdMS_TO_TICKS(ms)); }
static void zufall(void *ctx, uint8_t *aus, size_t n) { (void)ctx; esp_fill_random(aus, n); }

// Die Rechnung braucht mehr Stapel, als die Mühlen-Aufgabe hat: kurz in einer eigenen, Stapel im PSRAM
typedef struct {
    bool neu, ok;
    uint8_t eigen[65], privat[32], fremd[65], gemeinsam[32];
    SemaphoreHandle_t fertig;
} ecdh_t;
static ecdh_t s_ecdh;

static int ecdh_zufall(void *ctx, unsigned char *aus, size_t n) { (void)ctx; esp_fill_random(aus, n); return 0; }
static void ecdh_aufgabe(void *arg)
{
    ecdh_t *e = arg;
    e->ok = e->neu ? mecdh_neu(ecdh_zufall, e->eigen, e->privat) : mecdh_gemeinsam(ecdh_zufall, e->privat, e->fremd, e->gemeinsam);
    xSemaphoreGive(e->fertig);
    vTaskSuspend(NULL);                            // abräumen kann nur ein anderer (Stapel im PSRAM)
}

static bool ecdh(bool neu)
{
    TaskHandle_t t = NULL;
    s_ecdh.neu = neu;
    s_ecdh.ok = false;
    s_ecdh.fertig = xSemaphoreCreateBinary();
    if (!s_ecdh.fertig) return false;
    if (xTaskCreateWithCaps(ecdh_aufgabe, "n_ecdh", ECDH_STAPEL, &s_ecdh, 3, &t, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
        xSemaphoreTake(s_ecdh.fertig, portMAX_DELAY);
        while (eTaskGetState(t) != eSuspended) vTaskDelay(1);
        vTaskDeleteWithCaps(t);
    }
    vSemaphoreDelete(s_ecdh.fertig);
    return s_ecdh.ok;
}

static bool ecdh_neu(void *ctx, uint8_t eigen[65])
{
    (void)ctx;
    if (!ecdh(true)) return false;
    memcpy(eigen, s_ecdh.eigen, 65);
    return true;
}

static bool ecdh_geheim(void *ctx, const uint8_t fremd[65], uint8_t geheim[32])
{
    (void)ctx;
    memcpy(s_ecdh.fremd, fremd, 65);
    const bool ok = ecdh(false);
    if (ok) memcpy(geheim, s_ecdh.gemeinsam, 32);
    nmu_wischen(&s_ecdh, sizeof s_ecdh);
    return ok;
}

// ------------------------------------------------------------------ Auftrag
// Auf die Kern-Sperre wartet die Mühlen-Aufgabe nie. Bekommt sie sie 2 s lang nicht, gilt die Maschine als beschäftigt
static bool ruhig(void)
{
    for (int i = 0; i < 40; i++, vTaskDelay(pdMS_TO_TICKS(50))) {
        if (!np_versuchen()) continue;
        const bool r = nmu_kern_ruhig(g_kern);
        np_freigeben();
        return r;
    }
    return false;
}

// Welches Netz? NMA_OK mit l->netz, oder s_stand.schritt = WAHL
static nma_ergebnis_t netz_suchen(lauf_t *l)
{
    char name[33];
    sperren();
    memcpy(name, s_netz, sizeof name);
    freigeben();
    int n = 0;
    for (int i = 0; i < SUCHEN_MAL && !n && !s_abbruch; i++) {
        if (i) vTaskDelay(pdMS_TO_TICKS(1500));
        n = anlern_funk_suchen(name[0] ? name : NULL, l->funde, NMA_NETZE_MAX);
        if (n < 0) n = 0;
        for (int k = 0; k < n; k++) {              // ohne Namen: Gibt es das vermutete Netz wirklich?
            if (!l->funde[k].verborgen) continue;
            if (name[0]) {
                l->funde[k].offen = false;
                continue;
            }
            const int m = anlern_funk_suchen(l->funde[k].ssid, l->einzeln, 2);
            const nma_netz_t *e = NULL;
            for (int x = 0; x < m; x++)
                if (!l->einzeln[x].verborgen && !strcmp(l->einzeln[x].ssid, l->funde[k].ssid)) e = &l->einzeln[x];
            if (e) l->funde[k] = *e;
            else l->funde[k].offen = false;        // fällt unten heraus
        }
        n = nma_netze(l->funde, n);
        for (int k = 0; name[0] && k < n; k++)
            if (!strcmp(l->funde[k].ssid, name)) l->funde[0] = l->funde[k], n = 1;
    }
    if (!n) return NMA_KEINE_DOSE;
    l->netz = l->funde[0];
    if (!name[0] && nma_nachfragen(l->funde, n)) { // mit Namen hat der Nutzer es schon gewählt
        sperren();
        memcpy(s_stand.netze, l->funde, sizeof s_stand.netze);
        s_stand.netze_n = n;
        s_stand.schritt = NMA_S_WAHL;
        freigeben();
    }
    return NMA_OK;
}

static nma_ergebnis_t anlernen(lauf_t *l, const nma_welt_t *w)
{
    schritt(NULL, NMA_S_SUCHT);
    if (!anlern_funk_heim(&l->heim)) return NMA_HEIM;
    const nma_ergebnis_t r = netz_suchen(l);
    if (r != NMA_OK || s_stand.schritt == NMA_S_WAHL || s_abbruch) return r;
    schritt(NULL, NMA_S_GLEICH);
    vTaskDelay(pdMS_TO_TICKS(GLEICH_MS));
    sperren();
    const bool weg = s_abbruch;
    if (!weg) s_stand.schritt = NMA_S_DORT;        // ab hier bricht niemand mehr ab
    freigeben();
    if (weg) return NMA_OK;
    if (!ruhig()) return NMA_BELEGT;
    if (!anlern_funk_heim(&l->heim)) return NMA_HEIM;
    vormerkung_lesen(&l->vorher, NULL);
    const nma_ergebnis_t e = nma_einrichten(&l->netz, &l->heim, &l->vorher, w, &l->arbeit, &l->neu);
    nmu_wischen(&s_ecdh, sizeof s_ecdh);
    nmu_wischen(&l->heim, sizeof l->heim);
    if (e != NMA_OK) return e;
    sperren();
    memcpy(s_stand.art, l->neu.art, sizeof s_stand.art);
    freigeben();
    return nma_finden(&l->neu, l->netz.ssid, w, &l->arbeit);
}

bool manl_zu_tun(bool wlan)
{
    if (!s_sperre) return false;
    sperren();
    const bool ja = s_auftrag != TU_NICHTS && (s_auftrag != TU_FINDEN_START || wlan);
    freigeben();
    return ja;
}

// Eine WLAN-Liste wird zu Hunderten kleiner Blöcke, und kleine Blöcke nimmt malloc aus dem knappen internen RAM. Für die Dauer
// des Auftrags kommen sie aus dem PSRAM; freigeben kann sie jeder, auch wenn gleichzeitig anderswo JSON gebaut wird
static void *im_psram(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n);
}

bool manl_ausfuehren(nmu_dose_t *neu)
{
    cJSON_Hooks psram = {im_psram, free};
    sperren();
    const auftrag_t tun = s_auftrag;
    s_auftrag = TU_NICHTS;
    freigeben();
    lauf_t *l = tun == TU_NICHTS ? NULL : heap_caps_calloc(1, sizeof *l, MALLOC_CAP_SPIRAM);
    nma_ergebnis_t e = NMA_SPEICHER;
    if (l) {
        const nma_welt_t w = {l, hin, zurueck, daheim, offen, finden, hole, vormerken, ecdh_neu, ecdh_geheim, zeit_ms, zeit_s, warten, zufall, schritt, abbruch};
        cJSON_InitHooks(&psram);
        if (tun == TU_ANLERNEN) e = anlernen(l, &w);
        else if (vormerkung_lesen(&l->neu, NULL)) {
            schritt(NULL, NMA_S_FINDET);
            e = nma_finden(&l->neu, "", &w, &l->arbeit);
        }
        cJSON_InitHooks(NULL);
    }
    sperren();
    const bool gefunden = l && e == NMA_OK && !s_abbruch && s_stand.schritt == NMA_S_FINDET;
    if (gefunden) nma_uebernehmen(&l->neu, neu);
    else if (s_abbruch) s_stand.schritt = NMA_S_AUS;
    else if (e != NMA_OK) {
        s_stand.schritt = NMA_S_FEHLER;
        s_stand.ergebnis = e;
    }
    s_bis_ms = 0;
    if (!gefunden) s_laeuft = false;               // sonst erst nach manl_abschluss
    freigeben();
    if (e == NMA_NICHT_GEFUNDEN || e == NMA_WIEDER_OFFEN || e == NMA_SCHLUESSEL) nicht_mehr_von_selbst();
    if (e != NMA_OK) ESP_LOGW(TAG, "nicht angelernt: %s", nma_text(e));
    if (l) nmu_wischen(l, sizeof *l);
    free(l);
    return gefunden;
}

void manl_abschluss(bool gespeichert)
{
    if (gespeichert) vormerkung_weg();
    sperren();
    s_stand.schritt = gespeichert ? NMA_S_FERTIG : NMA_S_FEHLER;
    s_stand.ergebnis = gespeichert ? NMA_OK : NMA_SPEICHER;
    s_laeuft = false;
    freigeben();
}

// ------------------------------------------------------------------ für die App
static const char *auftrag(auftrag_t a, const char *netz)
{
    const char *f = NULL;
    sperren();
    if (s_laeuft) f = "laeuft";
    else {
        s_laeuft = true;
        s_abbruch = false;
        s_auftrag = a;
        snprintf(s_netz, sizeof s_netz, "%s", netz ? netz : "");
        s_stand.schritt = a == TU_ANLERNEN ? NMA_S_SUCHT : NMA_S_FINDET;
        s_stand.netze_n = 0;
        s_stand.art[0] = 0;
        s_bis_ms = jetzt() + (a == TU_ANLERNEN ? 20000 : 150000);
    }
    freigeben();
    return f;
}

const char *manl_beginnen(const char *netz)
{
    if (!s_sperre) return "speicher";
    if (netz && !nma_netz_ok(netz)) return "eingabe";
    np_sperren();
    const bool frei = nmu_kern_ruhig(g_kern);
    np_freigeben();
    if (!frei) return "belegt";
    const uint32_t intern = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    if (heap_caps_get_free_size(intern) < INTERN_MIN || heap_caps_get_largest_free_block(intern) < INTERN_BLOCK) return "speicher";
    nma_heim_t h;
    const bool heim = anlern_funk_heim(&h);
    nmu_wischen(&h, sizeof h);
    return heim ? auftrag(TU_ANLERNEN, netz) : "wlan";
}

const char *manl_noch_einmal(void)
{
    if (!s_sperre) return "speicher";
    sperren();
    const bool da = s_stand.vorgemerkt;
    freigeben();
    return da ? auftrag(TU_FINDEN, NULL) : "nichts";
}

void manl_abbrechen(void)
{
    if (!s_sperre) return;
    sperren();
    const nma_schritt_t s = s_stand.schritt;
    if (!s_laeuft) s_stand.schritt = NMA_S_AUS;
    else if (s == NMA_S_SUCHT || s == NMA_S_GLEICH) s_abbruch = true;
    freigeben();
}

void manl_vergessen(void)
{
    if (!s_sperre) return;
    manl_abbrechen();
    sperren();
    if (s_laeuft) s_abbruch = true;                // sucht sie gerade noch: Der Fund gilt nicht mehr
    freigeben();
    vormerkung_weg();
}

void manl_ruhen(void)
{
    if (!s_sperre) return;
    sperren();
    const bool da = s_stand.vorgemerkt;
    if (s_laeuft && s_stand.schritt == NMA_S_FINDET) s_abbruch = true;
    freigeben();
    if (da) nicht_mehr_von_selbst();
}

void manl_zuruecknehmen(void)
{
    if (!s_sperre) return;
    sperren();
    if (s_auftrag != TU_NICHTS) {                  // noch hat ihn niemand geholt
        s_auftrag = TU_NICHTS;
        s_laeuft = false;
        s_stand.schritt = NMA_S_AUS;
    }
    freigeben();
}

bool muehle_anlernen_laeuft(void)
{
    if (!s_sperre) return false;
    sperren();
    const bool ja = s_laeuft && s_stand.schritt != NMA_S_FINDET;
    freigeben();
    return ja;
}

void manl_json(n_json_t *j, bool angemeldet)
{
    if (!s_sperre) {
        nj_null(j);
        return;
    }
    sperren();
    const int64_t rest = s_bis_ms - jetzt();
    s_stand.rest_s = s_laeuft && rest > 0 ? (int)(rest / 1000) + 1 : 0;
    nma_json(j, &s_stand, angemeldet);
    freigeben();
}

void manl_start(void)
{
    nma_neu_t n;
    bool auto_ = false;
    if (!anlern_funk_start()) return;
    s_stand.vorgemerkt = vormerkung_lesen(&n, &auto_);
    nmu_wischen(&n, sizeof n);
    s_sperre = xSemaphoreCreateMutex();
    if (s_sperre && s_stand.vorgemerkt && auto_) auftrag(TU_FINDEN_START, NULL);
}
