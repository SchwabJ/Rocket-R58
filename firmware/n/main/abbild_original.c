// Software der Originalplatine: mitgeliefertes Abbild, Partition „platine“ und POST /api/v1/platine/software/datei
#include "abbild_original.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "nvs.h"

#include "n_api_flash.h"
#include "n_display_roh.h"
#include "n_json.h"
#include "plattform.h"

static const char *TAG = "abbild";

static n_flash_t s_fl;
static nfa_flash_t s_ablage;

#ifdef N_ORIGINAL_IM_CNP                // steht im Abbild für CNP nach dessen Kopf (CMakeLists.txt)
extern const uint8_t cnp_bild[] asm("_binary_cnp_abbild_bin_start");
#define original_start (cnp_bild + 64)
#define original_ende (original_start + N_ORIGINAL_IM_CNP)
#elif defined N_ORIGINAL_ABBILD
extern const uint8_t original_start[] asm("_binary_rocket_app_bin_start");
extern const uint8_t original_ende[] asm("_binary_rocket_app_bin_end");
#endif

static bool fl_lesen(void *p, uint32_t versatz, void *d, uint32_t n) { return esp_partition_read(p, versatz, d, n) == ESP_OK; }
static bool fl_schreiben(void *p, uint32_t versatz, const void *d, uint32_t n)
{
    return esp_partition_write(p, versatz, d, n) == ESP_OK;
}
static bool fl_loeschen(void *p, uint32_t versatz) { return esp_partition_erase_range(p, versatz, NFA_SEKTOR) == ESP_OK; }

static uint8_t *puffer(size_t n)
{
    uint8_t *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    return p ? p : malloc(n);
}

// Was in der Partition liegt, gilt nur, wenn es als Abbild durchgeht
static void datei_laden(void)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "platine");
    if (!p || p->size < NFA_GROESSE) {
        ESP_LOGW(TAG, "Keine Partition „platine“: Hochladen geht erst nach einem Aufspielen per USB");
        return;
    }
    s_ablage = (nfa_flash_t){(void *)p, p->size, fl_lesen, fl_schreiben, fl_loeschen};
    s_fl.ablage = true;
    uint8_t *d = puffer(NLA_ABBILD_MAX);
    uint32_t n = 0;
    const char *grund = "";
    if (d && nfa_laden(&s_ablage, d, &n, s_fl.datei_name) && n && nla_abbild_pruefen(d, n, &s_fl.datei, &grund)) return;
    memset(&s_fl.datei, 0, sizeof s_fl.datei);
    s_fl.datei_name[0] = 0;
    free(d);
}

// Rettung (n_api_flash.h): NVS-Bereich „n_start“, Schlüssel „rettung“
static bool wunsch_lesen(void *ctx, nfl_wunsch_t *w)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open("n_start", NVS_READONLY, &h) != ESP_OK) return false;
    size_t n = sizeof *w;
    const bool da = nvs_get_blob(h, "rettung", w, &n) == ESP_OK && n == sizeof *w;
    nvs_close(h);
    return da;
}
static bool wunsch_schreiben(void *ctx, const nfl_wunsch_t *w)
{
    (void)ctx;
    // Gleich geht der Strom weg. Eine noch unbestätigte Firmware fiele dabei auf die alte zurück, und deren Abbild passt nicht zum Wunsch.
    // starts 0 = eben über das Web bestellt, also ist sie erreichbar
    if (w && !w->starts) esp_ota_mark_app_valid_cancel_rollback();
    nvs_handle_t h;
    if (nvs_open("n_start", NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "Rettung: NVS geht nicht auf");
        return false;
    }
    const esp_err_t e = w ? nvs_set_blob(h, "rettung", w, sizeof *w) : nvs_erase_key(h, "rettung");
    const bool gut = (e == ESP_OK || (!w && e == ESP_ERR_NVS_NOT_FOUND)) && nvs_commit(h) == ESP_OK;
    if (!gut) ESP_LOGE(TAG, "Rettung: NVS nimmt den Wunsch nicht an");
    nvs_close(h);
    return gut;
}

void abbild_original_start(n_kern_t *k, nla_t *l)
{
    s_fl.lader = l;
    s_fl.wunsch_lesen = wunsch_lesen;
    s_fl.wunsch_schreiben = wunsch_schreiben;
#ifdef N_ORIGINAL_ABBILD
    const char *grund = "";
    if (!nla_abbild_pruefen(original_start, (size_t)(original_ende - original_start), &s_fl.eingebaut, &grund)) {
        ESP_LOGE(TAG, "Mitgeliefertes Abbild abgelehnt: %s", grund);
        memset(&s_fl.eingebaut, 0, sizeof s_fl.eingebaut);
    }
#endif
    datei_laden();
    np_sperren();
    n_flash_anbinden(k, &s_fl);
    n_flash_fortsetzen(k);
    np_freigeben();
}

const char *web_belegt_grund(void)
{
    np_sperren();
    const char *grund = n_kern_belegt(g_kern);   // feste Texte: auch nach dem Freigeben gültig
    np_freigeben();
    return grund;
}

bool web_platine_belegt(void) { return web_belegt_grund() != NULL; }

// ------------------------------------------------------------------ Hochladen
static esp_err_t senden(httpd_req_t *req, int status, const n_json_t *j)
{
    httpd_resp_set_status(req, status == 200   ? "200 OK"
                               : status == 400 ? "400 Bad Request"
                               : status == 403 ? "403 Forbidden"
                               : status == 404 ? "404 Not Found"
                               : status == 409 ? "409 Conflict"
                               : status == 423 ? "423 Locked"
                                               : "500 Internal Server Error");
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, j->fehler || !j->p ? "{\"fehler\": \"Kein Speicher\", \"code\": \"speicher\"}" : j->p);
}

static esp_err_t ablehnen(httpd_req_t *req, int status, const char *text, const char *code)
{
    n_json_t j;
    nj_init(&j, 160);
    nj_obj(&j);
    nj_ks(&j, "fehler", text);
    nj_ks(&j, "code", code);
    nj_obj_ende(&j);
    const esp_err_t e = senden(req, status, &j);
    nj_frei(&j);
    return e;
}

// Körper: die Bytes von rocket_app.bin, Kopfzeile X-Dateiname (ASCII)
static esp_err_t hochladen(httpd_req_t *req)
{
    char name[NFA_NAME_MAX] = "";
    if (!web_erlaubt(req, WEB_EINRICHTEN)) return ESP_OK;
    if (httpd_req_get_hdr_value_str(req, "X-Dateiname", name, sizeof name) == ESP_ERR_HTTPD_RESULT_TRUNC)
        return ablehnen(req, 400, "Der Dateiname ist zu lang", "name");
    const size_t n = req->content_len;
    if (!n || n > NLA_ABBILD_MAX) return ablehnen(req, 400, "Die Datei passt nicht auf den Chip (rocket_app.bin)", "datei");
    uint8_t *d = puffer(n);
    if (!d) return ablehnen(req, 500, "Kein Speicher", "speicher");
    for (size_t da = 0; da < n;) {
        const int r = web_empfangen(req, (char *)d + da, n - da);
        if (r <= 0) {
            free(d);
            return ESP_FAIL;
        }
        da += (size_t)r;
    }
    n_json_t j;
    nj_init(&j, 256);
    np_sperren();
    int status = n_flash_datei_vor(g_kern, name, d, n, "web", &j);
    np_freigeben();
    if (status) {
        free(d);
    } else {
        const bool ok = nfa_ablegen(&s_ablage, d, (uint32_t)n, name);   // ohne Kern-Sperre: Flash braucht Zeit
        const uint8_t *frei = NULL;
        np_sperren();
        status = n_flash_datei_nach(g_kern, name, d, n, ok, &frei, &j);
        np_freigeben();
        free((void *)frei);
    }
    const esp_err_t e = senden(req, status, &j);
    nj_frei(&j);
    return e;
}

// Ersetzt die schwache Funktion in web.c: vor „/api/*“ angemeldet
void web_zusatz(httpd_handle_t server)
{
    const httpd_uri_t u = {.uri = "/api/v1/platine/software/datei", .method = HTTP_POST, .handler = hochladen};
    httpd_register_uri_handler(server, &u);
    anzeige_roh_web(server);
}
