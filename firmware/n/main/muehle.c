// Kaffeemühle über eine smarte Steckdose im eigenen Netz (Automat und die Sprachen der Steckdosen: n_muehle.h).
// Eine eigene Aufgabe redet mit der Steckdose. Während des Netzverkehrs hält sie keine Sperre, und auf die Kern-Sperre wartet
// sie nie (np_versuchen): Die Leitung zur Maschine darf wegen der Mühle nicht stehen. Sie meldet sich bei keinem Watchdog.
// Die Einrichtung liegt nur im eigenen NVS-Bereich. Schlüssel, Benutzer und Passwort erscheinen weder in Antworten noch in
// Log und Journal; auch Anfragen werden nicht protokolliert.
// Interner RAM ist knapp: Aufgabe und Puffer gibt es nur, solange eine Steckdose eingerichtet ist oder gesucht wird.
// Matter hat kein HTTP: Kopplung und Schalten macht matter_dose.cpp, diese Aufgabe verfolgt sie nur und merkt das Ergebnis.
// Klartext-HTTP geht nur an ausgeschriebene Adressen im eigenen Netz, Weiterleitungen folgt der Client nicht.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cJSON.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/etharp.h"
#include "lwip/sockets.h"
#include "lwip/tcpip.h"
#include "nvs.h"

#include "matter_dose.h"
#include "muehle_anlernen.h"
#include "n_muehle.h"
#include "n_muehle_http.h"
#include "n_muehle_krypt.h"
#include "plattform.h"

static const char *TAG = "muehle";
static const char *NVS_NS = "muehle";

// Stand der Automatik über einen Neustart ohne Netz-Aus (Watchdog, Update): wie in wache.c im RTC-Speicher, kein Flash
#define RTC_MARKE 0x4d55484eu                 // ändert sich der Aufbau, ändert sich die Marke
static RTC_NOINIT_ATTR struct { uint32_t marke, stand, n_stand; } s_rtc;

#define ANTWORT_MAX 8192
#define PROBE_FRIST_MS 2000
#define SUCHE_VERBINDEN_MS 1500
#define SUCHE_GLEICHZEITIG 3
#define SUCHE_FEHLER 5                        // nach so vielen Fehlschlägen die Steckdose im Netz suchen …
#define SUCHE_ABSTAND_MS (10 * 60 * 1000)     // … höchstens so oft
#define KOERPER_MAX 512
#define UHR_WARTEN_MS 60000
#define UHR_STELLEN_MS (10 * 60 * 1000)

#define STAPEL 6144
typedef struct {                              // Arbeitsplatz der Aufgabe, im PSRAM
    nmu_anfrage_t anfrage;
    nmu_dose_t k;                             // die Einrichtung des laufenden Auftrags
    char antwort[ANTWORT_MAX + 1];
} arbeit_t;

// s_ablage (NVS und Einstellung ändern) immer vor s_sperre (Automat und alles Übrige, nur kurz) nehmen
static SemaphoreHandle_t s_ablage, s_sperre;
static nmu_dose_t s_k;
static uint32_t s_k_nr;                       // zählt Änderungen: Antworten auf alte Einstellungen verfallen
static nmu_t s_m;
static nmu_fund_t *s_funde;                   // NMU_FUNDE_MAX, im PSRAM, seit der ersten Suche
static int s_funde_n;
static nmu_gefragt_t *s_gefragt;              // im PSRAM: wer in den letzten 20 min schon ohne Unterschrift gefragt wurde
static int s_suche;                           // nächste Adresse .1 bis .254, 0 = keine Suche
static int64_t s_suche_ms = -SUCHE_ABSTAND_MS;
static char s_journal[120];
static TaskHandle_t s_aufgabe;                // NULL = läuft nicht; angelegt und beendet unter s_sperre
static bool s_ohne_uhr;                       // Schlüssel abgelehnt, als die Uhrzeit noch fehlte: danach einmal neu fragen
static arbeit_t *s_a;                         // gehört der Aufgabe
static nmu_dose_t s_entwurf;                  // unter s_ablage: die Einrichtung, die gerade geändert wird

// Kopplung einer Matter-Steckdose (unter s_sperre). Der Code selbst steht nie hier
#define MATTER_FREI_MIN (32 * 1024)           // so viel interner Speicher muss vor dem Koppeln frei sein. Gesetzt, nicht gemessen …
#define MATTER_BLOCK_MIN (8 * 1024)           // … ebenso am Stück. Die großen Teile liegen im PSRAM
#define MATTER_PSRAM_MIN (256 * 1024)         // die Kopplung selbst braucht rund 130 KB am Stück
#define MATTER_FRIST_MS 12000
static struct {
    bool laeuft, abbruch, gemessen;
    const char *schritt, *fehler;             // fehler: NULL = keiner
    uint32_t vorher, block, tief, stapel;     // Byte: intern frei und größter Block davor, Tiefstwert dabei, Stapelrest des Matter-Fadens
} s_mt;

static int64_t jetzt(void) { return esp_timer_get_time() / 1000; }
static void sperren(void) { xSemaphoreTake(s_sperre, portMAX_DELAY); }
static void freigeben(void) { xSemaphoreGive(s_sperre); }
static bool eingerichtet(void) { return nmu_dose_eingerichtet(&s_k); }

static void merken(const char *text)          // unter s_sperre
{
    snprintf(s_journal, sizeof s_journal, "%s", text);
}

// ------------------------------------------------------------------ Ablage (unter s_ablage)
static void nvs_text(nvs_handle_t h, const char *name, char *ziel, size_t max)
{
    size_t n = max;
    if (nvs_get_str(h, name, ziel, &n) != ESP_OK) ziel[0] = 0;
}

#define TEXTE(k) {"ip", (k)->ip, sizeof (k)->ip}, {"key", (k)->schluessel, sizeof (k)->schluessel}, \
    {"uuid", (k)->kennung, sizeof (k)->kennung}, {"user", (k)->benutzer, sizeof (k)->benutzer}, \
    {"pw", (k)->passwort, sizeof (k)->passwort}, {"name", (k)->name, sizeof (k)->name}
typedef struct {
    const char *name;
    char *wert;
    size_t max;
} eintrag_t;

// Ohne „typ“ (erste Fassung) ist es Meross
static void laden(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    const eintrag_t e[] = {TEXTE(&s_k)};
    for (size_t i = 0; i < sizeof e / sizeof *e; i++) nvs_text(h, e[i].name, e[i].wert, e[i].max);
    char typ[12];
    nvs_text(h, "typ", typ, sizeof typ);
    if (!nmu_typ_aus_text(typ, &s_k.typ)) s_k.typ = NMU_T_MEROSS;
    nvs_close(h);
}

static bool speichern(nmu_dose_t *k)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    // Erst schreiben, dann nur die leer gewordenen Felder löschen: Scheitert etwas, bleibt die alte Einrichtung lesbar
    esp_err_t f = ESP_OK;
    const eintrag_t e[] = {TEXTE(k)};
    for (size_t i = 0; f == ESP_OK && i < sizeof e / sizeof *e; i++)
        if (e[i].wert[0]) f = nvs_set_str(h, e[i].name, e[i].wert);
    if (f == ESP_OK) f = nvs_set_str(h, "typ", nmu_typ_text(k->typ));
    for (size_t i = 0; f == ESP_OK && i < sizeof e / sizeof *e; i++)
        if (!e[i].wert[0]) {
            f = nvs_erase_key(h, e[i].name);
            if (f == ESP_ERR_NVS_NOT_FOUND) f = ESP_OK;
        }
    if (f == ESP_OK) f = nvs_commit(h);
    nvs_close(h);
    if (f != ESP_OK) ESP_LOGE(TAG, "nicht gespeichert: %s", esp_err_to_name(f));
    return f == ESP_OK;
}

// ------------------------------------------------------------------ Netz
bool muehle_netz(uint8_t ip[4], uint8_t maske[4])
{
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t i;
    if (!sta || esp_netif_get_ip_info(sta, &i) != ESP_OK || !i.ip.addr) return false;
    memcpy(ip, &i.ip.addr, 4);       // liegt in Netzbytefolge: a.b.c.d
    memcpy(maske, &i.netmask.addr, 4);
    return true;
}

typedef struct {
    char *puffer;
    size_t max, n;
} sammeln_t;

static esp_err_t empfang(esp_http_client_event_t *e)
{
    sammeln_t *s = e->user_data;
    if (e->event_id == HTTP_EVENT_HEADERS_SENT) s->n = 0;   // nach 401 fragt der Client ein zweites Mal
    else if (e->event_id == HTTP_EVENT_ON_DATA && e->data_len > 0) {
        const size_t platz = s->max - s->n, l = (size_t)e->data_len < platz ? (size_t)e->data_len : platz;
        memcpy(s->puffer + s->n, e->data, l);
        s->n += l;
    }
    return ESP_OK;
}

// Der Netzverkehr für n_muehle_dose.c. ctx = Frist in ms. Anmeldung (Basic, Digest) macht der HTTP-Client
static int hole(void *ctx, const nmu_anfrage_t *q, char *antwort, size_t max, size_t *n)
{
    char ip[16];
    if (q->post && sscanf(q->url, "http://%15[0-9.]/config", ip) == 1)   // Meross: eigener Leser, Grund in n_muehle_http.h
        // Verschlüsseltes ist Base64, kein JSON. Den Typ schickt so auch die Home-Assistant-Integration meross_lan
        return nmh_hole(ip, 80, q->koerper[0] == '{' ? "application/json" : "application/octet-stream", q->koerper, q->laenge, *(const int *)ctx, antwort, max, n);
    sammeln_t s = {antwort, max, 0};
    const esp_http_client_config_t cfg = {.url = q->url, .method = q->post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
                                          .timeout_ms = *(const int *)ctx, .disable_auto_redirect = true,
                                          .username = q->benutzer, .password = q->passwort,
                                          .event_handler = empfang, .user_data = &s};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;
    if (q->laenge) {
        esp_http_client_set_header(c, "Content-Type", "application/json");
        esp_http_client_set_post_field(c, q->koerper, (int)q->laenge);
    }
    const esp_err_t e = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    if (e != ESP_OK && status != 401) {
        status = -1;
        s.n = 0;
    }
    esp_http_client_cleanup(c);
    *n = s.n;
    return status;
}

// Kleinster freier Stapel des Matter-Fadens seit dem Start, nur zum Ablesen (Diagnose)
static uint32_t matter_stapel(void)
{
    const TaskHandle_t t = xTaskGetHandle("CHIP");
    return t ? (uint32_t)uxTaskGetStackHighWaterMark(t) : 0;
}

static void kennung_wuerfeln(char id[33])     // messageId für Meross
{
    uint8_t zufall[16];
    esp_fill_random(zufall, sizeof zufall);
    for (int i = 0; i < 16; i++) snprintf(id + 2 * i, 3, "%02x", zufall[i]);
}

// ------------------------------------------------------------------ Suche im eigenen /24
// Hardwareadresse gleich nach dem Verbindungsversuch aus der ARP-Tabelle (sie fasst nur wenige), „“ = steht nicht darin
void muehle_mac(const uint8_t z[4], char mac[13])
{
    mac[0] = 0;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    struct netif *n = sta ? esp_netif_get_netif_impl(sta) : NULL;
    if (!n) return;
    ip4_addr_t ip;
    IP4_ADDR(&ip, z[0], z[1], z[2], z[3]);
    struct eth_addr *eth;
    const ip4_addr_t *gefunden;
    LOCK_TCPIP_CORE();
    if (etharp_find_addr(n, &ip, &eth, &gefunden) >= 0)
        snprintf(mac, 13, "%02x%02x%02x%02x%02x%02x", eth->addr[0], eth->addr[1], eth->addr[2], eth->addr[3], eth->addr[4], eth->addr[5]);
    UNLOCK_TCPIP_CORE();
}

static void fund_melden(const char *ip, const char *kennung, const char *name, nmu_typ_t typ, const char *mac)   // unter s_sperre
{
    if (!s_funde) return;
    nmu_fund_t f = {.typ = typ};
    snprintf(f.ip, sizeof f.ip, "%s", ip);
    snprintf(f.kennung, sizeof f.kennung, "%s", kennung);
    snprintf(f.name, sizeof f.name, "%s", name);
    snprintf(f.mac, sizeof f.mac, "%.12s", mac);
    s_funde_n = nmu_fund_melden(s_funde, s_funde_n, &f, s_k.kennung);
}

static void suche_beginnen(void)                             // unter s_sperre
{
    if (!s_funde) s_funde = heap_caps_calloc(NMU_FUNDE_MAX, sizeof *s_funde, MALLOC_CAP_SPIRAM);
    if (!s_gefragt) s_gefragt = heap_caps_calloc(1, sizeof *s_gefragt, MALLOC_CAP_SPIRAM);
    s_suche = 1;
    s_suche_ms = jetzt();
    nmu_funde_beginnen(s_funde, s_funde_n);                  // bekannte Treffer bleiben bis zum Ende stehen
}

// Die gemerkte Steckdose unter neuer Adresse übernehmen
static void suche_ende(void)
{
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    s_entwurf = s_k;
    bool neu = false;
    sperren();
    s_suche = 0;
    s_funde_n = nmu_funde_ende(s_funde, s_funde_n);
    char t[120];
    for (int i = 0; i < s_funde_n && !neu; i++) {
        const nmu_folgen_t f = nmu_folgen(&s_entwurf, &s_funde[i]);
        if (f == NMU_F_FRAGEN) {
            snprintf(t, sizeof t, "Mühle: Steckdose meldet sich unter %s, bitte in der App übernehmen", s_funde[i].ip);
            merken(t);
        }
        if (f != NMU_F_JA) continue;
        memcpy(s_entwurf.ip, s_funde[i].ip, sizeof s_entwurf.ip);
        neu = true;
    }
    if (neu) {
        snprintf(t, sizeof t, "Mühle: Steckdose unter neuer Adresse %s gefunden", s_entwurf.ip);
        merken(t);
        s_k = s_entwurf;
        s_k_nr++;
        nmu_neu_verbinden(&s_m);
    }
    freigeben();
    if (neu) speichern(&s_entwurf);
    memset(&s_entwurf, 0, sizeof s_entwurf);
    xSemaphoreGive(s_ablage);
}

// Wenige Adressen je Runde: Dazwischen kommen Schaltbefehle an die Reihe
static void suche_schritt(void)
{
    uint8_t ip[4], maske[4];
    if (!muehle_netz(ip, maske)) return;
    int fd[SUCHE_GLEICHZEITIG], wirt[SUCHE_GLEICHZEITIG];
    bool offen[SUCHE_GLEICHZEITIG] = {false};
    int n = 0;
    sperren();
    while (s_suche && s_suche <= 254 && n < SUCHE_GLEICHZEITIG) {
        if (s_suche != ip[3]) wirt[n++] = s_suche;
        s_suche++;
    }
    const bool fertig = s_suche > 254;
    freigeben();

    int warten = 0;
    for (int i = 0; i < n; i++) {
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(80)};
        const uint8_t z[4] = {ip[0], ip[1], ip[2], (uint8_t)wirt[i]};
        memcpy(&a.sin_addr.s_addr, z, 4);
        fd[i] = socket(AF_INET, SOCK_STREAM, 0);
        if (fd[i] < 0) continue;
        fcntl(fd[i], F_SETFL, O_NONBLOCK);
        if (connect(fd[i], (struct sockaddr *)&a, sizeof a) == 0) offen[i] = true;
        else if (errno == EINPROGRESS) warten++;
        else {
            close(fd[i]);
            fd[i] = -1;
        }
    }
    const int64_t bis = jetzt() + SUCHE_VERBINDEN_MS;
    while (warten > 0 && jetzt() < bis) {
        fd_set w;
        FD_ZERO(&w);
        int max = -1;
        for (int i = 0; i < n; i++)
            if (fd[i] >= 0 && !offen[i]) {
                FD_SET(fd[i], &w);
                if (fd[i] > max) max = fd[i];
            }
        struct timeval tv = {.tv_usec = 100 * 1000};
        if (max < 0 || select(max + 1, NULL, &w, NULL, &tv) <= 0) continue;
        for (int i = 0; i < n; i++) {
            if (fd[i] < 0 || offen[i] || !FD_ISSET(fd[i], &w)) continue;
            int fehler = 0;
            socklen_t fl = sizeof fehler;
            getsockopt(fd[i], SOL_SOCKET, SO_ERROR, &fehler, &fl);
            if (fehler) {
                close(fd[i]);
                fd[i] = -1;
            } else {
                offen[i] = true;
            }
            warten--;
        }
    }
    char mac[SUCHE_GLEICHZEITIG][13] = {{0}};
    for (int i = 0; i < n; i++) {
        muehle_mac((const uint8_t[4]){ip[0], ip[1], ip[2], (uint8_t)wirt[i]}, mac[i]);
        if (fd[i] >= 0) close(fd[i]);
    }
    for (int i = 0; i < n; i++) {
        char adr[16], kennung[40], name[NMU_NAME_MAX], id[33];
        nmu_typ_t typ;
        int frist = PROBE_FRIST_MS;
        snprintf(adr, sizeof adr, "%u.%u.%u.%u", ip[0], ip[1], ip[2], (unsigned)wirt[i]);
        if (!offen[i]) {
            sperren();
            if (s_funde) s_funde_n = nmu_fund_stumm(s_funde, s_funde_n, adr, mac[i], s_k.kennung);
            freigeben();
            continue;
        }
        kennung_wuerfeln(id);
        // Eine Steckdose mit Hardwareadresse von Meross fragt nmu_dose_erkennen gar nicht erst ohne Unterschrift
        const bool fragen = s_gefragt && !nmu_meross_mac(mac[i]) && nmu_fragen(s_gefragt, (uint8_t)wirt[i], jetzt());
        // Immer ohne Schlüssel und Zugangsdaten: Ins Netz geht bei der Suche nichts Geheimes
        if (nmu_dose_erkennen(adr, mac[i], fragen, hole, &frist, &s_a->anfrage, s_a->antwort, sizeof s_a->antwort, id, (int64_t)time(NULL), &typ,
                              kennung, name)) {
            sperren();
            fund_melden(adr, kennung, name, typ, mac[i]);
            freigeben();
        } else if (!fragen) {
            sperren();
            nmu_fund_gilt_noch(s_funde, s_funde_n, adr, mac[i]);
            freigeben();
        }
    }
    if (fertig) suche_ende();
}

// ------------------------------------------------------------------ Aufgabe
static void auftrag_ausfuehren(const nmu_auftrag_t *auftrag, uint32_t nr)
{
    const nmu_dose_t *k = &s_a->k;
    uint8_t ip[4], maske[4], ziel[4];
    nmu_antwort_t a = {0};
    nmu_ergebnis_t e = NMU_E_NETZ;
    // Klartext geht nur an ausgeschriebene Adressen im eigenen Netz, geprüft bei jedem Auftrag (das Netz kann gewechselt haben)
    if (k->typ == NMU_T_MATTER) {
        bool ist = false;
        if (mdo_ausfuehren(auftrag->tun == NMU_TUN_SCHALTEN ? auftrag->an : -1, &ist, MATTER_FRIST_MS) == MDO_OK) {
            e = NMU_E_OK;
            a.an = ist;
        }
    } else if (muehle_netz(ip, maske) && nmu_adresse(k->ip, ip, maske, ziel)) {
        char id[33];
        int frist = NMU_FRIST_MS;
        kennung_wuerfeln(id);
        e = nmu_dose_ausfuehren(k, auftrag->tun == NMU_TUN_SCHALTEN ? auftrag->an : -1, hole, &frist, &s_a->anfrage, s_a->antwort,
                                sizeof s_a->antwort, id, (int64_t)time(NULL), &a);
    }
    // Ohne Internet läuft die Uhr der Steckdose weg: höchstens alle 10 min nachstellen, geschaltet wird dabei nichts
    static int64_t gestellt = -UHR_STELLEN_MS;
    if (e == NMU_E_OK && k->typ == NMU_T_MEROSS && geraet_sntp_ok() && jetzt() - gestellt >= UHR_STELLEN_MS && nmu_uhr_daneben(&a, (int64_t)time(NULL))) {
        nmu_antwort_t egal;
        char id[33];
        int frist = NMU_FRIST_MS;
        gestellt = jetzt();
        s_a->k.krypt = a.krypt;
        kennung_wuerfeln(id);
        nmu_dose_ausfuehren(k, NMU_UHR, hole, &frist, &s_a->anfrage, s_a->antwort, sizeof s_a->antwort, id, (int64_t)time(NULL), &egal);
    }
    memset(&s_a->anfrage, 0, sizeof s_a->anfrage);
    // Meross: nur aus einer Antwort, die mit unserem Schlüssel unterschrieben ist
    const bool meross = k->typ == NMU_T_MEROSS, uhr = geraet_ntp_ok();
    const bool lernen = !k->kennung[0] && a.uuid[0] && (meross ? e == NMU_E_OK && a.echt : e == NMU_E_OK || e == NMU_E_SCHLUESSEL);
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    s_entwurf = s_k;
    sperren();
    const bool gilt = nr == s_k_nr;
    if (gilt) {
        nmu_ergebnis(&s_m, jetzt(), auftrag, e, a.an);
        if (meross && e == NMU_E_SCHLUESSEL) {
            nmu_anhalten(&s_m);
            s_ohne_uhr = !uhr;
        }
        if (meross && e == NMU_E_OK) s_k.krypt = a.krypt;
        if (lernen) {
            snprintf(s_k.kennung, sizeof s_k.kennung, "%s", a.uuid);
            s_entwurf = s_k;
        }
    } else {
        s_m.unterwegs = false;
    }
    freigeben();
    if (gilt && lernen) speichern(&s_entwurf);
    memset(&s_entwurf, 0, sizeof s_entwurf);
    xSemaphoreGive(s_ablage);
}

// Gekoppelt, aber die Mühle hängt nicht (mehr) daran: abmelden, sonst führte die Dose die Rocket weiter als Steuerung
static bool matter_rest(void) { return s_k.typ != NMU_T_MATTER && !s_mt.laeuft && mdo_gekoppelt(); }

static const char *matter_fehler(mdo_ergebnis_t e)
{
    switch (e) {
    case MDO_CODE: return "code";
    case MDO_NICHT_GEFUNDEN: return "nicht_gefunden";
    case MDO_ABGELEHNT: return "abgelehnt";
    case MDO_VOLL: return "voll";
    case MDO_KEINE_DOSE: return "keine_dose";
    case MDO_SPEICHER: return "speicher";
    case MDO_LAEUFT: return "laeuft";
    default: return "verbindung";
    }
}

static void matter_verfolgen(void)
{
    static const char *const SCHRITT[] = {"sucht", "sucht", "prueft", "traegt_ein", "verbindet", "verbindet", "verbindet"};
    mdo_stand_t st;
    mdo_stand(&st);
    if (st.schritt != MDO_S_FERTIG && st.schritt != MDO_S_FEHLER) {
        sperren();
        s_mt.schritt = SCHRITT[st.schritt];
        freigeben();
        return;
    }
    const uint32_t tief = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), stapel = matter_stapel();
    heap_caps_monitor_local_minimum_free_size_stop();        // danach gilt wieder der Tiefstwert seit dem Start
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    memset(&s_entwurf, 0, sizeof s_entwurf);
    s_entwurf.typ = NMU_T_MATTER;
    snprintf(s_entwurf.kennung, sizeof s_entwurf.kennung, "%s", st.kennung);
    nmu_name_nehmen(s_entwurf.name, st.name);
    const bool ok = st.schritt == MDO_S_FERTIG && !s_mt.abbruch;
    const bool abgelegt = ok && speichern(&s_entwurf);
    sperren();
    s_mt.laeuft = false;
    s_mt.gemessen = true;
    s_mt.tief = tief;
    s_mt.stapel = stapel;
    s_mt.fehler = abgelegt || s_mt.abbruch ? NULL : ok ? "speicher" : matter_fehler(st.ergebnis);
    if (abgelegt) {
        s_k = s_entwurf;
        s_k_nr++;
        s_m.offen = false;                                   // ein Wunsch an die alte Steckdose schaltet nicht die neue
        nmu_neu_verbinden(&s_m);
        merken("Mühle: Matter-Steckdose gekoppelt");
    }
    freigeben();
    xSemaphoreGive(s_ablage);
}

// Nichts eingerichtet, keine Suche, nichts mehr zu melden: Stapel und Puffer zurückgeben. Wer die Aufgabe braucht, legt sie
// unter derselben Sperre neu an (aufgabe_anlegen), es geht also nichts verloren
static void beenden_wenn_unnoetig(void)
{
    sperren();
    if (eingerichtet() || s_suche || s_journal[0] || s_mt.laeuft || matter_rest() || manl_zu_tun(true)) {
        freigeben();
        return;
    }
    free(s_a);
    s_a = NULL;
    s_aufgabe = NULL;
    s_rtc.marke = 0;
    freigeben();
    vTaskDelete(NULL);
}

// Anlernen dauert Minuten. Geschaltet wird so lange nicht, der ESP ist die meiste Zeit gar nicht im Heimnetz
static void anlernen(void)
{
    nmu_dose_t d;
    if (!manl_ausfuehren(&d)) return;
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    if (!strcmp(d.kennung, s_k.kennung)) memcpy(d.name, s_k.name, sizeof d.name);   // dieselbe Steckdose noch einmal
    const bool ok = speichern(&d);
    if (ok) {
        sperren();
        s_k = d;
        s_k_nr++;
        s_m.offen = false;                                   // ein Wunsch an die alte Steckdose schaltet nicht die neue
        nmu_neu_verbinden(&s_m);
        merken("Mühle: Steckdose angelernt");
        freigeben();
    }
    nmu_wischen(&d, sizeof d);
    xSemaphoreGive(s_ablage);
    manl_abschluss(ok);
}

static void aufgabe(void *arg)
{
    (void)arg;
    nmu_lage_t lage = {0};
    nmu_regeln_t regeln = {0};
    bool gelesen = false, gestoert = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(200));
        if (n_kern_flashmodus(g_kern)) continue;
        // Zustand der Maschine holen und Journal schreiben, nur wenn die Kern-Sperre gerade frei ist
        char text[sizeof s_journal];
        sperren();
        snprintf(text, sizeof text, "%s", s_journal);
        freigeben();
        if (np_versuchen()) {
            nmu_kern_lage(g_kern, &lage, &regeln);
            gelesen = true;
            if (text[0]) n_kern_journal(g_kern, "muehle", text);
            np_freigeben();
            sperren();
            if (text[0] && strcmp(text, s_journal) == 0) s_journal[0] = 0;
            freigeben();
        }

        const bool wlan = geraet_wlan_ok();
        sperren();
        const bool koppelt = s_mt.laeuft, rest = matter_rest();
        freigeben();
        if (koppelt) {
            matter_verfolgen();
            continue;
        }
        if (rest && wlan) mdo_entfernen(MATTER_FRIST_MS);
        if (manl_zu_tun(wlan)) {
            anlernen();
            continue;
        }
        nmu_auftrag_t auftrag = {NMU_TUN_NICHTS, false, 0};
        sperren();
        const int64_t ms = jetzt();
        if (gelesen) {
            nmu_maschine(&s_m, ms, &lage, &regeln);
            s_rtc.stand = (uint32_t)nmu_merken(&s_m);
            s_rtc.n_stand = ~s_rtc.stand;
            s_rtc.marke = RTC_MARKE;
        }
        const bool da = eingerichtet();
        if (!da) s_m.offen = false;   // ohne Steckdose nichts aufheben
        // Meross unterschreibt mit der Uhrzeit: nach dem Einschalten kurz darauf warten, ohne Internet geht es danach auch so
        else if (wlan && (s_k.typ != NMU_T_MEROSS || geraet_ntp_ok() || ms > UHR_WARTEN_MS)) {
            if (s_ohne_uhr && geraet_ntp_ok()) {
                s_ohne_uhr = false;
                nmu_neu_verbinden(&s_m);
            }
            auftrag = nmu_schritt(&s_m, ms);
        }
        s_a->k = s_k;
        const uint32_t nr = s_k_nr;
        freigeben();

        if (auftrag.tun != NMU_TUN_NICHTS) auftrag_ausfuehren(&auftrag, nr);

        sperren();
        bool an;
        nmu_quelle_t q;
        if (nmu_geschaltet(&s_m, &an, &q)) {
            char t[96];
            snprintf(t, sizeof t, "Mühle %s (%s)", an ? "ein" : "aus", nmu_quelle_text(q));
            merken(t);
        }
        const bool stoerung = da && nmu_anzeige(&s_m, jetzt(), true) == 3;
        if (stoerung && !gestoert) merken(s_m.schluessel_falsch ? "Mühle: Zugangsdaten passen nicht" : "Mühle: Steckdose antwortet nicht");
        gestoert = stoerung;
        if (da && s_k.typ != NMU_T_MATTER && s_k.kennung[0] && !s_suche && !s_m.erreichbar && s_m.fehler >= SUCHE_FEHLER && jetzt() - s_suche_ms >= SUCHE_ABSTAND_MS)
            suche_beginnen();
        const bool sucht = s_suche != 0;
        freigeben();
        if (sucht && wlan) suche_schritt();
        else if (!sucht) beenden_wenn_unnoetig();
    }
}

// Unter s_sperre. Beim Start des ESP zählt, ob die Maschine eben erst Strom bekam; später angelegt, ist eine laufende
// Maschine kein Einschalten
static bool aufgabe_anlegen(bool beim_start)
{
    if (s_aufgabe) return true;
    arbeit_t *a = heap_caps_calloc(1, sizeof *a, MALLOC_CAP_SPIRAM);
    if (!a) return false;
    nmu_gemerkt_t g = NMU_G_NICHTS;
    if (beim_start && s_rtc.marke == RTC_MARKE && s_rtc.n_stand == ~s_rtc.stand && s_rtc.stand <= NMU_G_BEREIT)
        g = (nmu_gemerkt_t)s_rtc.stand;
    nmu_init(&s_m);
    nmu_start(&s_m, beim_start && esp_reset_reason() == ESP_RST_POWERON, g);
    s_a = a;
    // Stapel im internen RAM: Die Aufgabe schreibt ins NVS
    if (xTaskCreate(aufgabe, "n_muehle", STAPEL, NULL, 3, &s_aufgabe) != pdPASS) {
        ESP_LOGE(TAG, "Aufgabe nicht angelegt");
        free(a);
        s_a = NULL;
        s_aufgabe = NULL;
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ Display (unter der Kern-Sperre, leitung.c)
uint8_t muehle_anzeige_stand(void *ctx)
{
    (void)ctx;
    if (!s_sperre) return 0;
    sperren();
    const uint8_t s = nmu_anzeige(&s_m, jetzt(), eingerichtet());
    freigeben();
    return s;
}

uint8_t muehle_matter_stand(void)
{
    if (!s_sperre) return 0;
    sperren();
    // Eine Matter-Steckdose hängt schon selbst in Apple Home und wäre dort sonst doppelt
    const uint8_t s = nmu_matter(&s_m, jetzt(), eingerichtet() && s_k.typ != NMU_T_MATTER);
    freigeben();
    return s;
}

void muehle_anzeige_taste(void *ctx)
{
    (void)ctx;
    if (!s_sperre) return;
    sperren();
    if (eingerichtet()) nmu_hand(&s_m, jetzt(), nmu_anzeige(&s_m, jetzt(), true) != 2, NMU_Q_DISPLAY);
    freigeben();
}

// ------------------------------------------------------------------ REST: /api/v1/muehle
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
    n_json_t anl;
    nj_init(&anl, 512);
    manl_json(&anl, zugang_angemeldet(req));                 // Netze in der Nähe nur für Angemeldete
    cJSON *j = cJSON_CreateObject();
    sperren();
    cJSON_AddBoolToObject(j, "eingerichtet", eingerichtet());
    cJSON_AddBoolToObject(j, "erreichbar", eingerichtet() && s_m.erreichbar);
    if (s_m.ist < 0 || !s_m.erreichbar || !eingerichtet()) cJSON_AddNullToObject(j, "an");
    else cJSON_AddBoolToObject(j, "an", s_m.ist == 1);
    cJSON_AddNumberToObject(j, "anzeige", nmu_anzeige(&s_m, jetzt(), eingerichtet()));
    cJSON_AddStringToObject(j, "typ", nmu_typ_text(s_k.typ));
    cJSON_AddStringToObject(j, "adresse", s_k.ip);
    cJSON_AddStringToObject(j, "name", s_k.name);
    cJSON_AddBoolToObject(j, "schluessel_da", s_k.schluessel[0] != 0);
    cJSON_AddBoolToObject(j, "passwort_da", s_k.passwort[0] != 0);
    cJSON_AddBoolToObject(j, "schluessel_falsch", s_m.schluessel_falsch);
    cJSON_AddBoolToObject(j, "sucht", s_suche != 0);
    // Kleinster freier Stapel der Mühlen-Aufgabe seit ihrem Start in Byte, null = sie läuft nicht
    if (s_aufgabe) cJSON_AddNumberToObject(j, "stapel_frei", uxTaskGetStackHighWaterMark(s_aufgabe));
    else cJSON_AddNullToObject(j, "stapel_frei");
    cJSON *mt = cJSON_AddObjectToObject(j, "matter");
    cJSON_AddBoolToObject(mt, "laeuft", s_mt.laeuft);
    if (s_mt.laeuft && s_mt.schritt) cJSON_AddStringToObject(mt, "schritt", s_mt.schritt);
    else cJSON_AddNullToObject(mt, "schritt");
    if (s_mt.fehler) cJSON_AddStringToObject(mt, "fehler", s_mt.fehler);
    else cJSON_AddNullToObject(mt, "fehler");
    if (s_mt.gemessen) {                                     // die letzte Kopplung seit dem Start
        cJSON *w = cJSON_AddObjectToObject(mt, "messung");
        cJSON_AddNumberToObject(w, "frei_vorher", s_mt.vorher);
        cJSON_AddNumberToObject(w, "block_vorher", s_mt.block);
        cJSON_AddNumberToObject(w, "frei_tiefstwert", s_mt.tief);
        cJSON_AddNumberToObject(w, "stapel_frei", s_mt.stapel);
    } else {
        cJSON_AddNullToObject(mt, "messung");
    }
    cJSON *f = cJSON_AddArrayToObject(j, "gefunden");
    for (int i = 0; i < s_funde_n; i++) {
        cJSON *e = cJSON_CreateObject();
        const char *kennung = s_funde[i].kennung[0] ? s_funde[i].kennung : s_funde[i].mac;   // enden bei Meross gleich
        const size_t l = strlen(kennung);
        const bool gemerkt = nmu_selbe_dose(s_k.typ, s_k.kennung, &s_funde[i]);
        cJSON_AddStringToObject(e, "typ", nmu_typ_text(s_funde[i].typ));
        cJSON_AddStringToObject(e, "adresse", s_funde[i].ip);
        cJSON_AddStringToObject(e, "kennung", kennung + (l > 6 ? l - 6 : 0));
        cJSON_AddStringToObject(e, "name", s_funde[i].name[0] ? s_funde[i].name : gemerkt ? s_k.name : "");
        cJSON_AddBoolToObject(e, "gemerkt", gemerkt);
        cJSON_AddItemToArray(f, e);
    }
    freigeben();
    if (!anl.fehler) cJSON_AddRawToObject(j, "anlernen", anl.p);
    nj_frei(&anl);
    char *t = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!t) return ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    const esp_err_t e = antworten(req, "200 OK", t);
    free(t);
    return e;
}

static esp_err_t api_lesen(httpd_req_t *req) { return web_erlaubt(req, WEB_NACH_WEG) ? stand_senden(req) : ESP_OK; }

// Kopplung abbrechen oder ihr Ergebnis verwerfen
static void matter_aufhoeren(void)
{
    sperren();
    const bool l = s_mt.laeuft;
    s_mt.abbruch = l;
    s_mt.fehler = NULL;
    freigeben();
    if (l) mdo_abbrechen();
}

// Nur anstoßen: Suche und Kopplung laufen im Matter-Faden, verfolgt von der Mühlen-Aufgabe
static esp_err_t koppeln(httpd_req_t *req, const cJSON *b)
{
    const char *code = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "code"));
    np_sperren();
    const bool ruhig = nmu_kern_ruhig(g_kern);
    np_freigeben();
    sperren();
    const bool laeuft = s_mt.laeuft, schon = s_k.typ == NMU_T_MATTER && eingerichtet();
    freigeben();
    if (!code || !code[0]) return ablehnen(req, "422 Unprocessable Entity", "Der Kopplungscode stimmt nicht", "code");
    if (laeuft || muehle_anlernen_laeuft()) return ablehnen(req, "409 Conflict", "Es läuft schon eine Kopplung", "laeuft");
    if (schon) return ablehnen(req, "409 Conflict", "Erst die eingerichtete Steckdose entfernen", "schon");
    if (!ruhig) return ablehnen(req, "409 Conflict", "Gerade nicht möglich. Bezug oder Update beenden", "belegt");
    if (!geraet_wlan_ok()) return ablehnen(req, "409 Conflict", "Dafür muss der ESP in deinem WLAN sein", "wlan");
    const uint32_t frei = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const uint32_t block = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    sperren();
    const bool platz = frei >= MATTER_FREI_MIN && block >= MATTER_BLOCK_MIN &&
                       heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= MATTER_PSRAM_MIN && aufgabe_anlegen(false);
    freigeben();
    if (!platz) return ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    // Ab hier zählt der Tiefstwert neu: So steht in der Diagnose, was die Kopplung gebraucht hat
    heap_caps_monitor_local_minimum_free_size_start();
    const mdo_ergebnis_t e = mdo_koppeln(code);
    if (e != MDO_OK) {
        heap_caps_monitor_local_minimum_free_size_stop();
        const char *f = matter_fehler(e);
        return e == MDO_CODE ? ablehnen(req, "422 Unprocessable Entity", "Der Kopplungscode stimmt nicht", f)
                             : ablehnen(req, "409 Conflict", "Gerade nicht möglich", f);
    }
    sperren();
    s_mt.laeuft = true;
    s_mt.abbruch = s_mt.gemessen = false;
    s_mt.schritt = "sucht";
    s_mt.fehler = NULL;
    s_mt.vorher = frei;
    s_mt.block = block;
    const bool da = aufgabe_anlegen(false);                  // sie kann sich inzwischen beendet haben
    if (!da) s_mt.laeuft = false;
    freigeben();
    if (da) return antworten(req, "202 Accepted", "{\"ok\":true}");
    mdo_abbrechen();
    heap_caps_monitor_local_minimum_free_size_stop();
    return ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
}

// Ein Textfeld der Einrichtung: fehlt = bleibt. false = ungültig (ab = kleinstes erlaubtes Zeichen)
static esp_err_t einrichten(httpd_req_t *req, const cJSON *b)
{
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    s_entwurf = s_k;
    uint8_t ip[4], maske[4];
    const bool netz = muehle_netz(ip, maske);
    sperren();
    const char *falsch = nmu_entwerfen(b, &s_entwurf, netz ? ip : NULL, netz ? maske : NULL, s_funde, s_funde_n);
    freigeben();
    bool ok = !falsch && speichern(&s_entwurf), platz = true;
    if (ok) {
        sperren();
        s_k = s_entwurf;
        s_k_nr++;
        if (eingerichtet()) platz = aufgabe_anlegen(false);
        nmu_neu_verbinden(&s_m);
        merken("Mühle: Steckdose eingerichtet");
        freigeben();
    }
    memset(&s_entwurf, 0, sizeof s_entwurf);
    xSemaphoreGive(s_ablage);
    if (ok) {
        manl_ruhen();
        matter_aufhoeren();
    }
    if (!platz) return ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    if (ok) return stand_senden(req);
    if (!falsch) return ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
    if (!strcmp(falsch, "wlan")) return ablehnen(req, "409 Conflict", "Kein WLAN", "wlan");
    return ablehnen(req, "422 Unprocessable Entity",
                    !strcmp(falsch, "adresse") ? "Keine Adresse im eigenen Netz" : "Eingabe ungültig", falsch);
}

static esp_err_t anlernen_beginnen(httpd_req_t *req, const cJSON *b, bool noch_einmal)
{
    const cJSON *netz = cJSON_GetObjectItemCaseSensitive(b, "netz");
    const char *f = netz && !cJSON_IsString(netz) ? "eingabe" : NULL;
    sperren();
    if (s_mt.laeuft) f = "laeuft";
    const bool platz = aufgabe_anlegen(false);
    freigeben();
    if (!platz) f = "speicher";
    if (!f) f = noch_einmal ? manl_noch_einmal() : manl_beginnen(cJSON_GetStringValue(netz));
    if (!f) {
        sperren();
        const bool da = aufgabe_anlegen(false);              // sie kann sich inzwischen beendet haben
        freigeben();
        if (!da) manl_zuruecknehmen();
        return da ? antworten(req, "202 Accepted", "{\"ok\":true}") : ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    }
    if (!strcmp(f, "laeuft")) return ablehnen(req, "409 Conflict", "Das Anlernen läuft schon", f);
    if (!strcmp(f, "belegt")) return ablehnen(req, "409 Conflict", "Gerade nicht möglich. Bezug oder Update beenden", f);
    if (!strcmp(f, "wlan")) return ablehnen(req, "409 Conflict", "Dafür muss der ESP in deinem WLAN sein", f);
    if (!strcmp(f, "eingabe")) return ablehnen(req, "422 Unprocessable Entity", "Der Name beginnt mit Meross_", f);
    if (!strcmp(f, "nichts")) return ablehnen(req, "409 Conflict", "Keine angelernte Steckdose vorgemerkt", f);
    return ablehnen(req, "503 Service Unavailable", "Kein Speicher", f);
}

static esp_err_t entfernen(httpd_req_t *req)
{
    if (muehle_anlernen_laeuft()) return ablehnen(req, "409 Conflict", "Das Anlernen läuft schon", "laeuft");
    manl_vergessen();
    matter_aufhoeren();
    xSemaphoreTake(s_ablage, portMAX_DELAY);
    memset(&s_entwurf, 0, sizeof s_entwurf);
    const bool ok = speichern(&s_entwurf);
    if (ok) {
        sperren();
        s_k = s_entwurf;
        s_k_nr++;
        s_suche = 0;               // Treffer bleiben: Wer eben erst gefragt wurde, wird bei der nächsten Suche nicht gefragt
        s_m.offen = false;
        nmu_neu_verbinden(&s_m);
        if (s_aufgabe) merken("Mühle: Steckdose entfernt");   // danach beendet sie sich
        freigeben();
    }
    xSemaphoreGive(s_ablage);
    return ok ? stand_senden(req) : ablehnen(req, "500 Internal Server Error", "Nicht gespeichert", "speicher");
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
    size_t da = 0;
    while (da < req->content_len) {
        const int r = web_empfangen(req, koerper + da, req->content_len - da);
        if (r <= 0) {
            nmu_wischen(koerper, sizeof koerper);
            return ESP_FAIL;
        }
        da += (size_t)r;
    }
    cJSON *b = cJSON_ParseWithLength(koerper, da);
    nmu_wischen(koerper, sizeof koerper);   // kann Schlüssel oder Passwort enthalten
    const char *aktion = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "aktion"));
    esp_err_t e;
    if (aktion && !strcmp(aktion, "schalten")) {
        const cJSON *an = cJSON_GetObjectItemCaseSensitive(b, "an");
        if (!cJSON_IsBool(an)) {
            e = ablehnen(req, "400 Bad Request", "„an“ fehlt", "eingabe");
        } else {
            sperren();
            const bool da_ = eingerichtet();
            if (da_) nmu_hand(&s_m, jetzt(), cJSON_IsTrue(an), NMU_Q_WEB);
            freigeben();
            e = da_ ? antworten(req, "202 Accepted", "{\"ok\":true}")
                    : ablehnen(req, "409 Conflict", "Keine Steckdose eingerichtet", "nicht_eingerichtet");
        }
    } else if (!web_erlaubt(req, WEB_EINRICHTEN)) {   // schalten darf jeder, die Steckdose einrichten nur angemeldet
        e = ESP_OK;
    } else if (aktion && !strcmp(aktion, "einrichten")) {
        e = einrichten(req, b);
    } else if (aktion && !strcmp(aktion, "suchen")) {
        sperren();
        const bool platz = aufgabe_anlegen(false);
        if (platz && !s_suche) suche_beginnen();
        freigeben();
        e = platz ? antworten(req, "202 Accepted", "{\"ok\":true}")
                  : ablehnen(req, "503 Service Unavailable", "Kein Speicher", "speicher");
    } else if (aktion && !strcmp(aktion, "anlernen")) {
        e = anlernen_beginnen(req, b, false);
    } else if (aktion && !strcmp(aktion, "anlernen_suchen")) {
        e = anlernen_beginnen(req, b, true);
    } else if (aktion && !strcmp(aktion, "anlernen_abbrechen")) {
        manl_abbrechen();
        e = antworten(req, "202 Accepted", "{\"ok\":true}");
    } else if (aktion && !strcmp(aktion, "koppeln")) {
        e = koppeln(req, b);
    } else if (aktion && !strcmp(aktion, "koppeln_abbrechen")) {
        matter_aufhoeren();
        e = antworten(req, "202 Accepted", "{\"ok\":true}");
    } else if (aktion && !strcmp(aktion, "entfernen")) {
        e = entfernen(req);
    } else {
        e = ablehnen(req, "400 Bad Request", "Unbekannte Aktion", "eingabe");
    }
    for (cJSON *t = b ? b->child : NULL; t; t = t->next)     // cJSON gibt Geheimes frei, ohne es zu überschreiben
        if (cJSON_IsString(t)) nmu_wischen(t->valuestring, strlen(t->valuestring));
    cJSON_Delete(b);
    return e;
}

static bool hand(bool an, nmu_quelle_t quelle)   // wie ein Tipp in der App
{
    if (!s_sperre) return false;
    sperren();
    const bool da = eingerichtet();
    if (da) nmu_hand(&s_m, jetzt(), an, quelle);
    freigeben();
    return da;
}
bool muehle_mqtt_schalten(bool an) { return hand(an, NMU_Q_MQTT); }       // aus der MQTT-Aufgabe (mqtt_n.h)
bool muehle_matter_schalten(bool an) { return hand(an, NMU_Q_MATTER); }   // aus dem Matter-Faden (matter_n.cpp)

// web.c ruft das vor der allgemeinen API auf (dort schwach vorbelegt), damit diese Wege Vorrang haben
void muehle_web(httpd_handle_t server)
{
    if (!s_sperre) return;
    const httpd_uri_t wege[] = {
        {.uri = "/api/v1/muehle", .method = HTTP_GET, .handler = api_lesen},
        {.uri = "/api/v1/muehle", .method = HTTP_POST, .handler = api_schreiben},
    };
    for (size_t i = 0; i < sizeof wege / sizeof *wege; i++) httpd_register_uri_handler(server, &wege[i]);
}

// ------------------------------------------------------------------ Start (nach Matter, vor dem Web)
void muehle_start(void)
{
    s_ablage = xSemaphoreCreateMutex();
    SemaphoreHandle_t sperre = xSemaphoreCreateMutex();
    if (!s_ablage || !sperre) {
        ESP_LOGE(TAG, "kein Speicher");
        return;
    }
    nmu_init(&s_m);
    manl_start();
    laden();
    s_sperre = sperre;
    sperren();
    if (eingerichtet() || matter_rest() || manl_zu_tun(true)) aufgabe_anlegen(true);
    freigeben();
}
