// Der in der App vergebene Name geht auch an die Waage selbst, wenn sie die eigene Software hat (POST /name): Dann heißt sie überall gleich,
// und ihre Seite öffnet sich unter dem neuen Namen. Die Waage startet dabei neu und bekommt eine neue Adresse im WLAN. Deshalb nur, wenn sie
// seit RUHE_MS niemand braucht, und die Rocket merkt sich danach die neue Adresse.
// Offen ist die Übergabe, solange die gemerkte Adresse nicht zum Namen passt. Das gilt auch nach einem Neustart und für Namen, die schon
// früher vergeben wurden. Ist die Waage gerade nicht im WLAN (die im Direktfunk ist es nur kurz nach dem Einstecken), geht es später weiter.
// Läuft im Takt von main.cpp: Kein Schritt wartet auf das Netz.
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "mdns.h"

#include "cnp.h"
#include "muehle_anlernen.h"
#include "n_waage_kern.h"
#include "plattform.h"
#include "waage_netz.h"
#include "waage_tcp.h"

static const char *TAG = "waage_name";

#define RUHE_MS 10000                 // so lange unbenutzt, bevor sie neu starten darf: Ihr Ausschalten dauert selbst einige Sekunden
#define NOCHMAL_MS 60000
#define FRAGE_MS 2000

static const waage_benennen_t *const WAAGEN[] = {&waage_benennen_tasse, &waage_benennen_sieb};
static bool s_bald;                   // gerade umbenannt: nicht erst nach NOCHMAL_MS

static struct {
    enum { WARTET, SUCHT_ALT, SUCHT_NEU, SENDET } schritt;
    int nr;                           // welche Waage
    int64_t frei_seit[2], weiter;
    waage_auftrag_t a;
    mdns_search_once_t *frage;
    wtcp_abruf_t abruf;
    char *antwort;
} s;

void waage_name_bald(void) { s_bald = true; }

// Bezug, Hebel, Nachtropfen oder unbekannt: Finger weg. Ist der Kern gerade belegt, gilt der letzte Stand, sonst käme nie genug Ruhe zusammen
static bool maschine_frei(void)
{
    static bool frei;
    nwk_maschine_t m;
    if (!np_versuchen()) return frei;
    const bool da = n_waage_maschine(g_kern, &m);
    np_freigeben();
    return frei = da && m.bekannt && !m.hebel && !m.bezug && !m.misst;
}

static void spaeter(int64_t ms)
{
    wtcp_abruf_ende(&s.abruf);
    heap_caps_free(s.antwort);
    s.antwort = NULL;
    s.schritt = WARTET;
    s.weiter = ms + NOCHMAL_MS;
}

static bool fragen(const char *host)
{
    s.frage = mdns_query_async_new(host, NULL, NULL, MDNS_TYPE_A, FRAGE_MS, 1, NULL);
    return s.frage != NULL;
}

// −1 läuft noch, 0 keine Antwort, 1 ip
static int gefunden(char ip[16])
{
    mdns_result_t *r = NULL;
    if (!mdns_query_async_get_results(s.frage, 0, &r, NULL)) return -1;
    uint8_t egal[4];
    bool da = false;
    for (const mdns_result_t *e = r; e && !da; e = e->next) da = waage_v4(e, ip) && waage_adresse_ok(ip, egal);
    mdns_query_results_free(r);
    mdns_query_async_delete(s.frage);
    s.frage = NULL;
    return da;
}

static bool senden(const char *ip, int64_t ms)
{
    uint8_t roh[4];
    s.antwort = heap_caps_malloc(AKKU_ANTWORT_MAX, MALLOC_CAP_SPIRAM);
    s.schritt = SENDET;
    return s.antwort && waage_adresse_ok(ip, roh) && wtcp_name_start(&s.abruf, roh, s.a.port, ms, s.a.geraet, s.antwort, AKKU_ANTWORT_MAX);
}

static void anfangen(int64_t ms)
{
    for (int i = 0; i < 2; i++) {
        const int nr = (s.nr + 1 + i) % 2;   // abwechselnd: Eine Waage, die nie antwortet, hält die andere nicht auf
        if (!s.frei_seit[nr] || ms - s.frei_seit[nr] < RUHE_MS || !WAAGEN[nr]->offen(&s.a)) continue;
        s.nr = nr;
        s.schritt = SUCHT_ALT;
        if (!(s.a.ip[0] ? senden(s.a.ip, ms) : fragen(s.a.host))) spaeter(ms);
        return;
    }
}

void waage_name_takt(void)
{
    const int64_t ms = esp_timer_get_time() / 1000;
    const bool frei = maschine_frei() && geraet_wlan_ok() && !funk_fremd() && !muehle_anlernen_laeuft();
    for (int i = 0; i < 2; i++) {
        const bool ruht = frei && WAAGEN[i]->ruht();
        if (!ruht) s.frei_seit[i] = 0;
        else if (!s.frei_seit[i]) s.frei_seit[i] = ms;
    }
    if (s.schritt == WARTET) {
        if (s_bald) s_bald = false, s.weiter = 0;
        if (ms >= s.weiter && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= AKKU_FREI_MIN) anfangen(ms);
        return;
    }
    if (s.schritt == SENDET) {
        const int r = wtcp_abruf_schritt(&s.abruf, ms);
        if (!r) return;
        if (r == 1 && wtcp_antwort_ok(s.antwort)) {
            ESP_LOGI(TAG, "Waage heißt jetzt „%s“ (%s.local)", s.a.geraet, s.a.netz);
            WAAGEN[s.nr]->fertig(&s.a);
        }
        spaeter(ms);
        return;
    }
    char ip[16];
    const int da = gefunden(ip);
    if (da < 0) return;               // eine laufende Suche lässt sich nicht abbrechen, der Speicher bliebe belegt
    if (!s.frei_seit[s.nr]) {         // inzwischen braucht sie jemand
        spaeter(ms);
        return;
    }
    if (da && s.schritt == SUCHT_ALT) {
        if (!senden(ip, ms)) spaeter(ms);
    } else if (da) {                  // sie heißt schon so: Beim letzten Mal ging nur ihre Antwort verloren
        WAAGEN[s.nr]->fertig(&s.a);
        spaeter(ms);
    } else if (s.schritt == SUCHT_ALT && fragen(s.a.netz)) {
        s.schritt = SUCHT_NEU;
    } else spaeter(ms);
}
