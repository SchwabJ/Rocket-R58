// MQTT: Netz (esp-mqtt), Ablage und REST. Themen, Nachrichten und Automat: n_mqtt.h.
// Ab Werk aus. Die Aufgabe, ihre Puffer und der MQTT-Client entstehen erst mit einem eingerichteten Server.
// Sperren: s_ablage (NVS, Einrichtung) vor s_sperre (alles Übrige, nur kurz). Während publish, stop und destroy ist keine
// Sperre gehalten (sie dauern bis zu Sekunden, und der Ereignis-Rückruf nimmt s_sperre). Auf die Kern-Sperre wartet die
// Aufgabe nie (np_versuchen).
// Das Passwort liegt nur im eigenen NVS-Bereich „mqtt“ und erscheint weder in Antworten noch in Log oder Journal. Ohne TLS
// geht es nur an eine Adresse im eigenen Netz: Ein Name wird hier aufgelöst, geprüft und als Adresse an den Client gegeben.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "mqtt_client.h"
#include "nvs.h"

#include "anlern_funk.h"
#include "mqtt_n.h"
#include "n_muehle.h"
#include "plattform.h"

static const char *TAG = "mqtt_n";
static const char *NVS_NS = "mqtt";

#define STAPEL 7168                    // tiefster Weg eines Befehls im Kern rund 2,5 KB, dazu printf der C-Bibliothek und Sendeweg
#define STAPEL_CLIENT 6144             // Vorgabe von esp-mqtt
#define TAKT_MS 200
#define JE_TAKT 4                      // Nachrichten je Durchgang
#define NEU_AUFLOESEN_MS 60000         // so lange getrennt: Client neu bauen (ein Name kann eine neue Adresse haben)
#define WIEDER_MS 15000
#define KOERPER_MAX 768

typedef struct {                       // Arbeitsplatz der Aufgabe, im PSRAM
    nmq_t m;                           // unter s_sperre
    nmq_konfig_t k;                    // Einrichtung des laufenden Clients; nur die Aufgabe ändert sie, nie bei laufendem Client
    nmq_stand_t stand;
    nmq_nachricht_t nachricht;
    char host[NMQ_SERVER_MAX];
} arbeit_t;

typedef struct {                       // Einrichtung und Steckdose, im PSRAM, immer da
    nmq_konfig_t k, entwurf;           // k unter s_sperre, entwurf unter s_ablage
    nmq_dose_t dose;                   // unter s_sperre
    bool dose_da, dose_abo, offen, offen_an;
    int ist;
    int64_t offen_ms;
} fest_t;

static SemaphoreHandle_t s_ablage, s_sperre;
static fest_t *s_f;
static arbeit_t *s_a;                  // gehört der Aufgabe
static TaskHandle_t s_aufgabe;         // angelegt und beendet unter s_sperre
static esp_mqtt_client_handle_t s_client;   // nur die Aufgabe
static int s_client_stapel = -1;       // kleinster freier Stapel von esp-mqtt, -1 = läuft nicht; unter s_sperre
static bool s_neu;                     // Einrichtung geändert
static const char *s_fehler;           // Code für die Oberfläche, NULL = keiner
static char s_kennung[7];

static int64_t jetzt(void) { return esp_timer_get_time() / 1000; }
static void sperren(void) { xSemaphoreTake(s_sperre, portMAX_DELAY); }
static void freigeben(void) { xSemaphoreGive(s_sperre); }

static void fehler_merken(const char *f)
{
    sperren();
    s_fehler = f;
    freigeben();
}

__attribute__((weak)) bool muehle_mqtt_schalten(bool an)
{
    (void)an;
    return false;
}

// ------------------------------------------------------------------ Ablage (unter s_ablage)
static void nvs_text(nvs_handle_t h, const char *name, char *ziel, size_t max)
{
    size_t n = max;
    char t[NMQ_PASSWORT_MAX];
    if (n > sizeof t) n = sizeof t;
    if (nvs_get_str(h, name, t, &n) == ESP_OK) snprintf(ziel, max, "%s", t);
    memset(t, 0, sizeof t);
}

#define TEXTE(k) {"server", (k)->server, sizeof (k)->server}, {"user", (k)->benutzer, sizeof (k)->benutzer}, \
    {"pw", (k)->passwort, sizeof (k)->passwort}, {"basis", (k)->basis, sizeof (k)->basis}, \
    {"praefix", (k)->praefix, sizeof (k)->praefix}, {"name", (k)->name, sizeof (k)->name}
typedef struct {
    const char *name;
    char *wert;
    size_t max;
} eintrag_t;

static void laden(nmq_konfig_t *k)
{
    nmq_vorgaben(k, s_kennung);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    const eintrag_t e[] = {TEXTE(k)};
    for (size_t i = 0; i < sizeof e / sizeof *e; i++) nvs_text(h, e[i].name, e[i].wert, e[i].max);
    uint16_t port;
    uint8_t b;
    if (nvs_get_u16(h, "port", &port) == ESP_OK) k->port = port;
    if (nvs_get_u8(h, "tls", &b) == ESP_OK) k->tls = b != 0;
    if (nvs_get_u8(h, "disc", &b) == ESP_OK) k->discovery = b != 0;
    nvs_close(h);
    if (nmq_pruefen(k)) k->server[0] = 0;   // unbrauchbar gespeichert: aus
}

static bool speichern(nmq_konfig_t *k)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    // Erst schreiben, gelöscht wird nur, was wegfällt: Scheitert etwas, bleibt die alte Einrichtung lesbar
    esp_err_t f = ESP_OK;
    const eintrag_t e[] = {TEXTE(k)};
    if (k->server[0]) {
        for (size_t i = 0; f == ESP_OK && i < sizeof e / sizeof *e; i++) f = nvs_set_str(h, e[i].name, e[i].wert);
        if (f == ESP_OK) f = nvs_set_u16(h, "port", k->port);
        if (f == ESP_OK) f = nvs_set_u8(h, "tls", k->tls);
        if (f == ESP_OK) f = nvs_set_u8(h, "disc", k->discovery);
    } else {   // ausgeschaltet: alles ist überzählig, zuerst der Server (ohne ihn gilt MQTT als aus)
        const char *const zahlen[] = {"port", "tls", "disc"};
        for (size_t i = 0; f == ESP_OK && i < sizeof e / sizeof *e + 3; i++) {
            f = nvs_erase_key(h, i < sizeof e / sizeof *e ? e[i].name : zahlen[i - sizeof e / sizeof *e]);
            if (f == ESP_ERR_NVS_NOT_FOUND) f = ESP_OK;
        }
    }
    if (f == ESP_OK) f = nvs_commit(h);
    nvs_close(h);
    if (f != ESP_OK) ESP_LOGE(TAG, "nicht gespeichert: %s", esp_err_to_name(f));
    return f == ESP_OK;
}

// ------------------------------------------------------------------ Netz
static bool eigenes_netz(uint8_t ip[4], uint8_t maske[4])
{
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t i;
    if (!sta || esp_netif_get_ip_info(sta, &i) != ESP_OK || !i.ip.addr) return false;
    memcpy(ip, &i.ip.addr, 4);
    memcpy(maske, &i.netmask.addr, 4);
    return true;
}

static bool im_eigenen_netz(const char *adresse)
{
    uint8_t ip[4], maske[4], ziel[4];
    return eigenes_netz(ip, maske) && nmu_adresse(adresse, ip, maske, ziel);
}

// Wohin verbunden wird. Ohne TLS nur an eine geprüfte Adresse im eigenen Netz
static const char *ziel_bestimmen(const nmq_konfig_t *k, char host[NMQ_SERVER_MAX])
{
    snprintf(host, NMQ_SERVER_MAX, "%s", k->server);
    if (k->tls) return geraet_ntp_ok() ? NULL : "uhr";   // Zertifikate brauchen die Uhrzeit
    uint8_t ip[4], maske[4];
    if (!eigenes_netz(ip, maske)) return "wlan";
    if (!nmq_klartext_erlaubt(k->server, ip, maske)) return "tls_noetig";
    if (nmq_server_art(k->server) == NMQ_S_IP) return NULL;
    const struct addrinfo wunsch = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    struct addrinfo *r = NULL;
    if (getaddrinfo(k->server, NULL, &wunsch, &r) != 0 || !r) return "name";
    const struct sockaddr_in *a = (const struct sockaddr_in *)r->ai_addr;
    inet_ntoa_r(a->sin_addr, host, NMQ_SERVER_MAX);
    freeaddrinfo(r);
    return im_eigenen_netz(host) ? NULL : "tls_noetig";
}

static void abonnieren(esp_mqtt_client_handle_t c)   // in der Client-Aufgabe (CONNECTED) oder der eigenen
{
    char t[NMQ_THEMA_MAX + 16];
    snprintf(t, sizeof t, "%s/+/set", s_a->k.basis);
    esp_mqtt_client_subscribe(c, t, 0);
    snprintf(t, sizeof t, "%s/status", s_a->k.praefix);
    esp_mqtt_client_subscribe(c, t, 0);
}

static void ereignis(void *arg, esp_event_base_t basis, int32_t id, void *daten)
{
    (void)arg;
    (void)basis;
    const esp_mqtt_event_handle_t e = daten;
    // Selbst messen: Die Aufgabe des Clients entsteht und vergeht mit ihm, von außen wäre ihr Griff unsicher
    const int frei = (int)uxTaskGetStackHighWaterMark(NULL);
    sperren();
    s_client_stapel = frei;
    freigeben();
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        sperren();
        nmq_verbunden(&s_a->m);
        s_f->dose_abo = s_f->dose_da;
        s_f->ist = -1;
        s_fehler = NULL;
        freigeben();
        abonnieren(e->client);
        break;
    case MQTT_EVENT_DISCONNECTED:
        sperren();
        nmq_getrennt(&s_a->m);
        s_f->ist = -1;
        s_f->offen = false;
        freigeben();
        break;
    case MQTT_EVENT_DATA:
        if (e->topic_len <= 0) break;   // Folgestück einer langen Nachricht
        sperren();
        nmq_empfang(&s_a->m, &s_a->k, jetzt(), e->topic, (size_t)e->topic_len, e->data, (size_t)e->data_len, e->retain,
                    (size_t)e->current_data_offset, (size_t)e->total_data_len);
        if (s_f->dose_da && !e->current_data_offset && e->data_len == e->total_data_len) {
            const int s = nmq_dose_stand(&s_f->dose, e->topic, (size_t)e->topic_len, e->data, (size_t)e->data_len);
            if (s >= 0) s_f->ist = s;
        }
        freigeben();
        break;
    case MQTT_EVENT_ERROR: {
        const esp_mqtt_error_codes_t *f = e->error_handle;
        if (!f) break;
        if (f->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED)
            fehler_merken(f->connect_return_code == MQTT_CONNECTION_REFUSE_BAD_USERNAME ||
                                  f->connect_return_code == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED
                              ? "zugang" : "abgewiesen");
        else fehler_merken(f->esp_tls_cert_verify_flags ? "zertifikat" : "netz");
        break;
    }
    default: break;
    }
}

static bool aufbauen(void)
{
    const nmq_konfig_t *k = &s_a->k;
    const char *f = ziel_bestimmen(k, s_a->host);
    if (f) {
        fehler_merken(f);
        return false;
    }
    char id[16], wille[NMQ_THEMA_MAX + 16];
    snprintf(id, sizeof id, "r58_%s", s_kennung);
    nmq_thema_status(k, wille, sizeof wille);
    // hostname und port statt uri: esp-mqtt schreibt eine fehlerhafte URI ins Log
    const esp_mqtt_client_config_t cfg = {
        .broker.address.hostname = s_a->host,
        .broker.address.port = nmq_port(k),
        .broker.address.transport = k->tls ? MQTT_TRANSPORT_OVER_SSL : MQTT_TRANSPORT_OVER_TCP,
        .broker.verification.crt_bundle_attach = k->tls ? esp_crt_bundle_attach : NULL,
        .credentials.client_id = id,
        .credentials.username = k->benutzer[0] ? k->benutzer : NULL,
        .credentials.authentication.password = k->passwort[0] ? k->passwort : NULL,
        .session.last_will = {.topic = wille, .msg = "offline", .retain = 1},
        .session.keepalive = 60,
        .network.timeout_ms = 5000,
        .network.reconnect_timeout_ms = 10000,
        .task.priority = 3,
        .task.stack_size = STAPEL_CLIENT,
        .buffer.size = 512,
        .buffer.out_size = 1024,
    };
    s_client = esp_mqtt_client_init(&cfg);
    if (s_client && esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, ereignis, NULL) == ESP_OK &&
        esp_mqtt_client_start(s_client) == ESP_OK)
        return true;
    if (s_client) esp_mqtt_client_destroy(s_client);
    s_client = NULL;
    fehler_merken("speicher");
    return false;
}

static bool verbunden(void)
{
    sperren();
    const bool v = s_a && s_a->m.verbunden;
    freigeben();
    return v;
}

// abmelden: die Teile in Home Assistant entfernen und die behaltenen Stände löschen
static void abbauen(bool abmelden)
{
    if (!s_client) return;
    if (verbunden()) {
        nmq_nachricht_t *n = &s_a->nachricht;
        if (abmelden) {
            for (int i = 0; nmq_abmelden(&s_a->k, s_kennung, i, n); i++)
                if (esp_mqtt_client_publish(s_client, n->thema, n->text, 0, 0, 1) < 0) break;
        } else {   // ein sauberes Trennen löst den Last Will nicht aus
            nmq_thema_status(&s_a->k, n->thema, sizeof n->thema);
            esp_mqtt_client_publish(s_client, n->thema, "offline", 0, 0, 1);
        }
    }
    esp_mqtt_client_stop(s_client);
    esp_mqtt_client_destroy(s_client);
    s_client = NULL;
    sperren();
    nmq_getrennt(&s_a->m);
    s_f->ist = -1;
    s_f->offen = false;
    s_client_stapel = -1;
    freigeben();
}

// ------------------------------------------------------------------ Aufgabe
// Befehle ausführen und den Stand lesen, nur wenn die Kern-Sperre gerade frei ist. false = später noch einmal
static bool kern_schritt(void)
{
    if (!np_versuchen()) return false;   // Befehle bleiben liegen und verfallen nach NMQ_BEFEHL_MS
    nmq_e_t e;
    double wert;
    bool muehle = false, muehle_an = false;
    const bool gesperrt = n_kern_bootschutz_aktiv(g_kern);
    for (;;) {
        sperren();
        const bool da = nmq_befehl_holen(&s_a->m, jetzt(), &e, &wert);
        freigeben();
        if (!da) break;
        if (e == NMQ_E_MUEHLE) {   // keine Absicht der Maschine: eigener Weg unten, sicherer Modus wie in muehle.c
            if (gesperrt) {
                n_kern_journal(g_kern, "mqtt", "MQTT: Mühle abgelehnt: sicherer Modus");
                sperren();
                nmq_erneut(&s_a->m, e);
                freigeben();
            } else {
                muehle = true;
                muehle_an = wert != 0;
            }
            continue;
        }
        char grund[240];
        uint16_t absicht = 0;
        nmq_kern_befehl(g_kern, e, wert, grund, sizeof grund, &absicht);
        sperren();
        if (absicht) s_a->m.offen[e] = absicht;
        else nmq_erneut(&s_a->m, e);   // abgelehnt: den wirklichen Stand gleich zurückmelden
        freigeben();
    }
    // Angenommene Befehle: nach dem Ende (erledigt oder gescheitert) den wirklichen Stand erzwungen senden
    sperren();
    for (int i = 0; i < NMQ_E_ANZAHL; i++)
        if (s_a->m.offen[i] && nmq_kern_beendet(g_kern, s_a->m.offen[i])) {
            s_a->m.offen[i] = 0;
            nmq_erneut(&s_a->m, (nmq_e_t)i);
        }
    freigeben();
    const int8_t alt = s_a->stand.muehle;
    nmq_kern_stand(g_kern, &s_a->stand);
    s_a->stand.muehle = alt;
    np_freigeben();

    if (muehle && !muehle_mqtt_schalten(muehle_an)) {
        if (np_versuchen()) {
            n_kern_journal(g_kern, "mqtt", "MQTT: Mühle nicht geschaltet");
            np_freigeben();
        }
        sperren();
        nmq_erneut(&s_a->m, NMQ_E_MUEHLE);
        freigeben();
    }
    const uint8_t a = muehle_anzeige_stand(NULL);   // 0 nicht eingerichtet, 1 aus, 2 an, 3 antwortet nicht
    s_a->stand.muehle = a == 0 ? NMQ_FEHLT : a == 1 ? 0 : a == 2 ? 1 : NMQ_UNBEKANNT;
    return true;
}

static void dose_schritt(void)
{
    nmq_dose_t d;
    sperren();
    const bool abo = s_f->dose_abo, senden = s_f->offen && jetzt() - s_f->offen_ms <= NMQ_BEFEHL_MS, an = s_f->offen_an;
    s_f->dose_abo = s_f->offen = false;
    d = s_f->dose;
    const bool da = s_f->dose_da;
    freigeben();
    if (!da) return;
    if (abo && d.thema_stand[0]) esp_mqtt_client_subscribe(s_client, (const char *)d.thema_stand, 0);
    nmq_konfig_t *k = &s_a->k;
    if (senden && !nmq_dose_im_kreis(&d, k)) {
        const char *thema, *text;
        nmq_dose_befehl(&d, an, &thema, &text);
        esp_mqtt_client_publish(s_client, thema, text, 0, 0, 0);   // nie behalten: ein Neustart des Brokers schaltet nichts
    }
}

static void senden(void)
{
    const char *sw = esp_app_get_description()->version;
    nmq_nachricht_t *n = &s_a->nachricht;
    for (int i = 0; i < JE_TAKT; i++) {
        sperren();
        const bool da = nmq_naechste(&s_a->m, &s_a->k, s_kennung, sw, &s_a->stand, jetzt(), n);
        freigeben();
        // QoS 0 und publish: nichts landet in der Outbox (die läge im internen RAM)
        if (!da || esp_mqtt_client_publish(s_client, n->thema, n->text, 0, 0, n->retain) < 0) return;
        sperren();
        nmq_gesendet(&s_a->m, n, jetzt());
        freigeben();
    }
}

static void einrichtung_uebernehmen(void)
{
    nmq_konfig_t *neu = heap_caps_malloc(sizeof *neu, MALLOC_CAP_SPIRAM);
    if (!neu) return;   // s_neu bleibt, nächster Durchgang
    sperren();
    *neu = s_f->k;
    s_neu = false;
    s_fehler = NULL;
    freigeben();
    const nmq_konfig_t *alt = &s_a->k;
    // Entfernt oder andere Themen bzw. anderer Server: die alten Teile aufräumen
    abbauen(!neu->server[0] || strcmp(alt->server, neu->server) || nmq_port(alt) != nmq_port(neu) ||
            strcmp(alt->basis, neu->basis) || strcmp(alt->praefix, neu->praefix));
    sperren();
    s_a->k = *neu;
    freigeben();
    memset(neu, 0, sizeof *neu);
    free(neu);
}

static void aufgabe(void *arg)
{
    (void)arg;
    int64_t versuch_ms = 0, getrennt_ms = 0;
    bool stand_da = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TAKT_MS));
        if (n_kern_flashmodus(g_kern)) continue;
        sperren();
        const bool neu = s_neu;
        freigeben();
        if (neu) {
            einrichtung_uebernehmen();
            versuch_ms = 0;
        }
        if (!s_a->k.server[0]) {   // nichts mehr eingerichtet: Stapel und Puffer zurückgeben
            sperren();
            if (s_neu || s_f->k.server[0]) {
                freigeben();
                continue;
            }
            memset(s_a, 0, sizeof *s_a);
            free(s_a);
            s_a = NULL;
            s_aufgabe = NULL;
            freigeben();
            vTaskDelete(NULL);
        }
        // Im offenen Netz der Mühlen-Steckdose darf er sich nicht von selbst neu anmelden: Ohne TLS ginge das Passwort im Klartext hin
        if (s_client && !s_a->k.tls && anlern_funk_unterwegs()) abbauen(false);
        if (!geraet_wlan_ok()) continue;
        const int64_t ms = jetzt();
        // Das WLAN kann gewechselt haben: Ohne TLS nie über das eigene Netz hinaus
        if (s_client && !s_a->k.tls && !im_eigenen_netz(s_a->host)) abbauen(false);
        if (!s_client) {
            if (ms < versuch_ms) continue;
            versuch_ms = ms + WIEDER_MS;
            getrennt_ms = ms;
            aufbauen();
            continue;
        }
        if (!verbunden()) {
            if (ms - getrennt_ms > NEU_AUFLOESEN_MS) {
                abbauen(false);
                versuch_ms = 0;
            }
            continue;
        }
        getrennt_ms = ms;
        if (kern_schritt()) stand_da = true;
        dose_schritt();
        if (stand_da) senden();
    }
}

// Unter s_sperre
static bool aufgabe_anlegen(void)
{
    if (s_aufgabe) return true;
    arbeit_t *a = heap_caps_calloc(1, sizeof *a, MALLOC_CAP_SPIRAM);
    if (!a) return false;
    nmq_init(&a->m);
    nmq_stand_leer(&a->stand);
    a->k = s_f->k;
    s_a = a;
    s_neu = false;
    // Stapel im internen RAM: Ob der Weg eines Befehls (Sendeweg) je den Flash anfasst, ist nicht geprüft
    if (xTaskCreate(aufgabe, "n_mqtt", STAPEL, NULL, 3, &s_aufgabe) != pdPASS) {
        ESP_LOGE(TAG, "Aufgabe nicht angelegt");
        free(a);
        s_a = NULL;
        s_aufgabe = NULL;
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ Steckdose der Mühle
void mqtt_dose_setzen(const nmq_dose_t *d)
{
    if (!s_sperre) return;
    sperren();
    s_f->dose_da = d && nmq_dose_gueltig(d);
    if (s_f->dose_da) s_f->dose = *d;
    s_f->dose_abo = s_f->dose_da;
    s_f->offen = false;
    s_f->ist = -1;
    freigeben();
}

bool mqtt_bereit(void) { return s_sperre && verbunden(); }

bool mqtt_dose_schalten(bool an)
{
    if (!s_sperre) return false;
    sperren();
    const bool ok = s_f->dose_da && s_a && s_a->m.verbunden;
    if (ok) {
        s_f->offen = true;
        s_f->offen_an = an;
        s_f->offen_ms = jetzt();
    }
    freigeben();
    return ok;
}

int mqtt_dose_stand(void)
{
    if (!s_sperre) return -1;
    sperren();
    const int s = s_f->dose_da ? s_f->ist : -1;
    freigeben();
    return s;
}

// ------------------------------------------------------------------ REST: /api/v1/mqtt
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

static esp_err_t stand_senden(httpd_req_t *req)
{
    cJSON *j = cJSON_CreateObject();
    sperren();
    const nmq_konfig_t *k = &s_f->k;
    cJSON_AddBoolToObject(j, "eingerichtet", k->server[0] != 0);
    cJSON_AddBoolToObject(j, "verbunden", s_a && s_a->m.verbunden && !s_neu);
    cJSON_AddStringToObject(j, "server", k->server);
    cJSON_AddNumberToObject(j, "port", nmq_port(k));
    cJSON_AddBoolToObject(j, "tls", k->tls);
    cJSON_AddStringToObject(j, "benutzer", k->benutzer);
    cJSON_AddBoolToObject(j, "passwort_da", k->passwort[0] != 0);
    cJSON_AddStringToObject(j, "basis", k->basis);
    cJSON_AddStringToObject(j, "praefix", k->praefix);
    cJSON_AddBoolToObject(j, "discovery", k->discovery);
    cJSON_AddStringToObject(j, "name", k->name);
    cJSON_AddStringToObject(j, "kennung", s_kennung);
    if (s_fehler && k->server[0]) cJSON_AddStringToObject(j, "fehler", s_fehler);
    else cJSON_AddNullToObject(j, "fehler");
    // Kleinster freier Stapel seit dem Start in Byte, null = läuft nicht
    if (s_aufgabe) cJSON_AddNumberToObject(j, "stapel_frei", uxTaskGetStackHighWaterMark(s_aufgabe));
    else cJSON_AddNullToObject(j, "stapel_frei");
    if (s_client_stapel >= 0) cJSON_AddNumberToObject(j, "stapel_client_frei", s_client_stapel);
    else cJSON_AddNullToObject(j, "stapel_client_frei");
    freigeben();
    char *t = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!t) return ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    const esp_err_t e = antworten(req, "200 OK", t);
    free(t);
    return e;
}

static esp_err_t api_lesen(httpd_req_t *req) { return web_erlaubt(req, WEB_NACH_WEG) ? stand_senden(req) : ESP_OK; }

// Ein Textfeld: fehlt = bleibt. false = kein Text oder zu lang
static bool text_uebernehmen(const cJSON *b, const char *name, char *ziel, size_t max)
{
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(b, name);
    if (!f) return true;
    const char *t = cJSON_GetStringValue(f);
    if (!t || strlen(t) >= max) return false;
    memset(ziel, 0, max);
    memcpy(ziel, t, strlen(t));
    return true;
}

// {"aktion":"einrichten","server"?,"port"?,"tls"?,"benutzer"?,"passwort"?,"basis"?,"praefix"?,"discovery"?,"name"?}
// Fehlende Felder bleiben. Passwort leer = bleibt, Benutzer leer = beide gelöscht. Wird Server, Port oder TLS geändert, gilt
// das alte Passwort nicht mehr: Es ginge sonst an einen anderen Server. NULL = in Ordnung, sonst der Code des Fehlers
static const char *entwerfen(const cJSON *b, const nmq_konfig_t *alt, nmq_konfig_t *k)
{
    if (!text_uebernehmen(b, "server", k->server, sizeof k->server) || !k->server[0]) return "server";
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(b, "port");
    if (p) {
        if (!cJSON_IsNumber(p) || p->valuedouble < 0 || p->valuedouble > 65535 || p->valuedouble != p->valueint) return "port";
        k->port = (uint16_t)p->valueint;
    }
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(b, "tls");
    if (t) {
        if (!cJSON_IsBool(t)) return "tls";
        k->tls = cJSON_IsTrue(t);
    }
    const cJSON *d = cJSON_GetObjectItemCaseSensitive(b, "discovery");
    if (d) {
        if (!cJSON_IsBool(d)) return "discovery";
        k->discovery = cJSON_IsTrue(d);
    }
    if (strcmp(alt->server, k->server) || nmq_port(alt) != nmq_port(k) || alt->tls != k->tls)
        memset(k->passwort, 0, sizeof k->passwort);
    if (!text_uebernehmen(b, "benutzer", k->benutzer, sizeof k->benutzer)) return "benutzer";
    const char *pw = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "passwort"));
    if ((!pw || pw[0]) && !text_uebernehmen(b, "passwort", k->passwort, sizeof k->passwort)) return "passwort";
    if (!k->benutzer[0]) memset(k->passwort, 0, sizeof k->passwort);
    if (!text_uebernehmen(b, "basis", k->basis, sizeof k->basis)) return "basis";
    if (!text_uebernehmen(b, "praefix", k->praefix, sizeof k->praefix)) return "praefix";
    if (!text_uebernehmen(b, "name", k->name, sizeof k->name)) return "name";
    const char *falsch = nmq_pruefen(k);
    if (falsch) return falsch;
    if (!k->tls) {
        uint8_t ip[4], maske[4];
        if (!eigenes_netz(ip, maske)) return "wlan";
        if (!nmq_klartext_erlaubt(k->server, ip, maske)) return "tls_noetig";
    }
    return NULL;
}

// entfernen: b == NULL
static esp_err_t einrichten(httpd_req_t *req, const cJSON *b)
{
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    const char *falsch = NULL;
    if (b) {
        s_f->entwurf = s_f->k;
        falsch = entwerfen(b, &s_f->k, &s_f->entwurf);
    } else {
        nmq_vorgaben(&s_f->entwurf, s_kennung);
    }
    bool ok = !falsch && speichern(&s_f->entwurf), platz = true;
    if (ok) {
        sperren();
        s_f->k = s_f->entwurf;
        s_neu = true;
        if (s_f->k.server[0]) platz = aufgabe_anlegen();
        freigeben();
    }
    memset(&s_f->entwurf, 0, sizeof s_f->entwurf);
    xSemaphoreGive(s_ablage);
    if (!platz) return ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    if (ok) return stand_senden(req);
    if (!falsch) return ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
    if (!strcmp(falsch, "wlan")) return ablehnen(req, "409 Conflict", "Kein WLAN", "wlan");
    if (!strcmp(falsch, "tls_noetig"))
        return ablehnen(req, "422 Unprocessable Entity", "Ohne TLS nur im eigenen Netz", "tls_noetig");
    return ablehnen(req, "422 Unprocessable Entity", "Eingabe ungültig", falsch);
}

static esp_err_t api_schreiben(httpd_req_t *req)
{
    if (!web_erlaubt(req, WEB_EINRICHTEN)) return ESP_OK;
    bool frei = false;
    for (int i = 0; i < 20 && !(frei = np_versuchen()); i++) vTaskDelay(pdMS_TO_TICKS(20));
    if (!frei) return ablehnen(req, "503 Service Unavailable", "Gerade beschäftigt", "beschaeftigt");
    const bool gesperrt = n_kern_bootschutz_aktiv(g_kern);
    np_freigeben();
    if (gesperrt) return ablehnen(req, "423 Locked", "Sicherer Modus: nur lesend", "sicherer_modus");
    if (!req->content_len || req->content_len >= KOERPER_MAX) return ablehnen(req, "413 Payload Too Large", "Körper zu groß", "zu_gross");
    char koerper[KOERPER_MAX];
    size_t da = 0;
    while (da < req->content_len) {
        const int r = web_empfangen(req, koerper + da, req->content_len - da);
        if (r <= 0) return ESP_FAIL;
        da += (size_t)r;
    }
    cJSON *b = cJSON_ParseWithLength(koerper, da);
    memset(koerper, 0, sizeof koerper);   // kann das Passwort enthalten
    const char *aktion = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "aktion"));
    esp_err_t e;
    if (aktion && !strcmp(aktion, "einrichten")) e = einrichten(req, b);
    else if (aktion && !strcmp(aktion, "entfernen")) e = einrichten(req, NULL);
    else e = ablehnen(req, "400 Bad Request", "Unbekannte Aktion", "eingabe");
    char *pw = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "passwort"));
    if (pw) memset(pw, 0, strlen(pw));
    cJSON_Delete(b);
    return e;
}

void mqtt_web(httpd_handle_t server)
{
    if (!s_sperre) return;
    const httpd_uri_t wege[] = {
        {.uri = "/api/v1/mqtt", .method = HTTP_GET, .handler = api_lesen},
        {.uri = "/api/v1/mqtt", .method = HTTP_POST, .handler = api_schreiben},
    };
    for (size_t i = 0; i < sizeof wege / sizeof *wege; i++) httpd_register_uri_handler(server, &wege[i]);
}

// ------------------------------------------------------------------ Start
void mqtt_start(void)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_kennung, sizeof s_kennung, "%02x%02x%02x", mac[3], mac[4], mac[5]);
    s_ablage = xSemaphoreCreateMutex();
    SemaphoreHandle_t sperre = xSemaphoreCreateMutex();
    s_f = heap_caps_calloc(1, sizeof *s_f, MALLOC_CAP_SPIRAM);
    if (!s_ablage || !sperre || !s_f) {
        ESP_LOGE(TAG, "kein Speicher");
        return;
    }
    s_f->ist = -1;
    laden(&s_f->k);
    s_sperre = sperre;
    sperren();
    if (s_f->k.server[0]) aufgabe_anlegen();
    freigeben();
}
