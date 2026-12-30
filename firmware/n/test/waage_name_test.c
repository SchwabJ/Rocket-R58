// Host-Test: main/waage_name.c, der Name geht an die Waage selbst. Uhr, mDNS und Verbindung sind nachgestellt (waage_name_nachbau.h):
// Eine Suche läuft wie auf dem ESP immer bis zum Ende, vorher löschen gibt nichts frei (mdns_querier.c).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "waage_netz.h"
#include "waage_tcp.h"

static int fehler, pruefungen;
#define PRUEFE(x, ...)                                          \
    do {                                                        \
        pruefungen++;                                           \
        if (!(x)) {                                             \
            fehler++;                                           \
            printf("FEHLER %s:%d: %s ", __FILE__, __LINE__, #x); \
            printf("" __VA_ARGS__);                             \
            printf("\n");                                       \
        }                                                       \
    } while (0)

struct mdns_search_once_s {
    char host[40];
    int64_t ende;
};
static struct {
    const char *heisst, *neu;         // so heißt sie im WLAN, so nach dem POST. NULL = nicht im WLAN
    char name[80], ziel[40];          // in der App vergeben, gemerkte Adresse
    bool ruht, stumm;                 // stumm: antwortet nie auf den POST
    int post, fertig;
} g[2];
static int64_t uhr_ms;
static nwk_maschine_t masch;
static bool wlan, sperre_belegt, sperre_wechselt;
static int sperre_nr, suchen, speicher, an;   // an: welche Waage der letzte POST trifft
static size_t frei;
n_kern_t *g_kern;

int64_t esp_timer_get_time(void) { return uhr_ms * 1000; }
void *heap_caps_malloc(size_t n, int art) { (void)art; speicher++; return malloc(n); }
void heap_caps_free(void *p) { if (p) speicher--, free(p); }
size_t heap_caps_get_free_size(int art) { (void)art; return frei; }
bool np_versuchen(void) { return !(sperre_belegt || (sperre_wechselt && sperre_nr++ % 3)); }
void np_freigeben(void) {}
bool n_waage_maschine(n_kern_t *k, nwk_maschine_t *m) { (void)k; *m = masch; return true; }
bool geraet_wlan_ok(void) { return wlan; }
bool funk_fremd(void) { return false; }
bool muehle_anlernen_laeuft(void) { return false; }

mdns_search_once_t *mdns_query_async_new(const char *host, const char *d, const char *p, uint16_t art, uint32_t ms, size_t max, void *ruf)
{
    (void)d, (void)p, (void)art, (void)max, (void)ruf;
    mdns_search_once_t *s = calloc(1, sizeof *s);
    snprintf(s->host, sizeof s->host, "%s", host);
    bool da = false;
    for (int i = 0; i < 2; i++) da |= g[i].heisst && !strcasecmp(g[i].heisst, host);
    s->ende = uhr_ms + (da ? 200 : ms);
    suchen++;
    return s;
}
bool mdns_query_async_get_results(mdns_search_once_t *s, uint32_t ms, mdns_result_t **r, uint8_t *n)
{
    (void)ms, (void)n;
    if (uhr_ms < s->ende) return false;
    for (int i = 0; i < 2; i++)
        if (g[i].heisst && !strcasecmp(g[i].heisst, s->host)) *r = calloc(1, sizeof **r), (*r)->ip = i ? "10.0.0.2" : "10.0.0.1";
    return true;
}
int mdns_query_async_delete(mdns_search_once_t *s)
{
    if (uhr_ms < s->ende) return 1;
    suchen--;
    free(s);
    return 0;
}
void mdns_query_results_free(mdns_result_t *r) { free(r); }
bool waage_v4(const mdns_result_t *r, char ip[16]) { strcpy(ip, r->ip); return true; }
bool waage_adresse_ok(const char *t, uint8_t ip[4]) { return sscanf(t, "%hhu.%hhu.%hhu.%hhu", ip, ip + 1, ip + 2, ip + 3) == 4; }

bool wtcp_name_start(wtcp_abruf_t *a, const uint8_t ip[4], uint16_t port, int64_t ms, const char *name, char *puffer, size_t max)
{
    (void)a, (void)port, (void)ms, (void)max, (void)name;
    an = ip[3] - 1;
    g[an].post++;
    puffer[0] = 0;
    if (!g[an].stumm) strcpy(puffer, "HTTP/1.1 200 OK\r\n\r\nok"), g[an].heisst = g[an].neu;
    return true;
}
int wtcp_abruf_schritt(wtcp_abruf_t *a, int64_t ms) { (void)a, (void)ms; return g[an].stumm ? -1 : 1; }
void wtcp_abruf_ende(wtcp_abruf_t *a) { (void)a; }
bool wtcp_antwort_ok(const char *puffer) { return !strncmp(puffer, "HTTP/1.1 200", 12); }

static bool offen(int i, waage_auftrag_t *a)
{
    *a = (waage_auftrag_t){.port = 80};
    nww_geraetename(a->geraet, g[i].name);
    nww_netzname(a->netz, a->geraet);
    strcpy(a->host, g[i].ziel);
    return g[i].name[0] && strcmp(a->netz, a->host);
}
static bool offen0(waage_auftrag_t *a) { return offen(0, a); }
static bool offen1(waage_auftrag_t *a) { return offen(1, a); }
static bool ruht0(void) { return g[0].ruht; }
static bool ruht1(void) { return g[1].ruht; }
static void fertig0(const waage_auftrag_t *a) { g[0].fertig++, strcpy(g[0].ziel, a->netz); }
static void fertig1(const waage_auftrag_t *a) { g[1].fertig++, strcpy(g[1].ziel, a->netz); }
const waage_benennen_t waage_benennen_tasse = {offen0, ruht0, fertig0}, waage_benennen_sieb = {offen1, ruht1, fertig1};

static void laufen(int64_t ms)
{
    for (const int64_t bis = uhr_ms + ms; uhr_ms < bis; uhr_ms += 50) waage_name_takt();
}

// Alles in Ruhe, nichts offen. Der Ablauf davor läuft dabei aus, danach darf nichts mehr belegt sein
static void anfang(void)
{
    memset(g, 0, sizeof g);
    masch = (nwk_maschine_t){.bekannt = true};
    wlan = true, sperre_belegt = sperre_wechselt = false, frei = 60000;
    laufen(70000);
    PRUEFE(!suchen && !speicher, "%d Suchen, %d Puffer", suchen, speicher);
    laufen(100);
}
static void eine(int i, const char *heisst, const char *ziel)
{
    g[i].heisst = heisst, g[i].neu = "waage-gross", g[i].ruht = true;
    strcpy(g[i].name, "Waage groß");
    strcpy(g[i].ziel, ziel);
}

int main(void)
{
    anfang();                         // zehn Sekunden Ruhe, dann einmal, danach nie wieder
    eine(1, "waage", "waage");
    laufen(9900);
    PRUEFE(!g[1].post);
    laufen(1500);
    PRUEFE(g[1].post == 1 && g[1].fertig == 1 && !strcmp(g[1].ziel, "waage-gross"), "%d %d %s", g[1].post, g[1].fertig, g[1].ziel);
    laufen(300000);
    PRUEFE(g[1].post == 1 && g[1].fertig == 1);

    anfang();                         // die Sperre des Kerns ist oft kurz belegt: Das ist kein Bezug
    eine(1, "waage", "waage");
    sperre_wechselt = true;
    laufen(12000);
    PRUEFE(g[1].fertig == 1, "%d", g[1].post);

    for (int k = 0; k < 4; k++) {     // Hebel, Bezug, Nachtropfen, Hauptplatine stumm: nichts, danach zehn Sekunden Ruhe
        anfang();
        eine(1, "waage", "waage");
        masch = (nwk_maschine_t){.bekannt = k != 3, .hebel = k == 0, .bezug = k == 1, .misst = k == 2};
        laufen(120000);
        PRUEFE(!g[1].post && !suchen, "%d", k);
        masch = (nwk_maschine_t){.bekannt = true};
        laufen(9000);
        PRUEFE(!g[1].post, "%d", k);
        laufen(2500);
        PRUEFE(g[1].fertig == 1, "%d", k);
    }

    for (int64_t t = 10000; t < 12500; t += 50) {   // jemand nimmt sie mitten in der Suche: kein POST danach, kein Speicher bleibt liegen
        anfang();
        eine(1, NULL, "waage");
        laufen(t);
        g[1].ruht = false, g[1].heisst = "waage";
        laufen(5000);
        PRUEFE(!g[1].post && !suchen && !speicher, "%d: %d %d %d", (int)t, g[1].post, suchen, speicher);
    }

    anfang();                         // sie heißt schon so, nur ihre Antwort ging verloren
    eine(1, "waage-gross", "waage");
    laufen(15000);
    PRUEFE(!g[1].post && g[1].fertig == 1);

    anfang();                         // nicht im WLAN: jede Minute ein Versuch. Umbenennen versucht es sofort
    eine(1, NULL, "waage");
    laufen(20000);
    PRUEFE(!g[1].post && !g[1].fertig && !suchen);
    g[1].heisst = "waage";
    laufen(20000);
    PRUEFE(!g[1].post);
    waage_name_bald();
    laufen(1000);
    PRUEFE(g[1].fertig == 1);

    anfang();                         // keine Antwort: nicht fertig, und die andere Waage kommt trotzdem dran
    eine(0, "nano", "nano");
    eine(1, "waage", "waage");
    strcpy(g[0].name, "Waage klein");
    g[0].stumm = true;
    laufen(150000);
    PRUEFE(g[0].post >= 1 && g[0].post <= 3 && !g[0].fertig && g[1].fertig == 1, "%d %d %d", g[0].post, g[0].fertig, g[1].fertig);

    anfang();                         // ohne WLAN oder mit knappem Speicher gar nicht erst anfangen
    eine(1, "waage", "waage");
    frei = AKKU_FREI_MIN - 1;
    laufen(30000);
    frei = 60000, wlan = false;
    laufen(30000);
    PRUEFE(!g[1].post && !suchen);
    anfang();

    printf("waage_name_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler != 0;
}
