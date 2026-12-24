// Ersatzplatine: Bezug mit Waage, Energie je Bezug, Pflege nach Litern, Leck und Diagnose (Schaltspiele der Relais,
// Heizstrom gegen Einstellung, Nullpunkt des Stromsensors, Neustarts, Fehlerzähler, Messfahrt für F16).
//
// Quelle der Daten ist der STATUS des Regelrechners. n_regel.c ruft ndg_status bei jedem gültigen STATUS (alle 100 ms)
// auf, damit kurze Schaltflanken und der Stopp bei Zielgewicht nicht erst im 200-ms-Takt des Kerns gesehen werden.
// ndg_schritt läuft im Kern-Takt (Regeln, Rezept, Meldungen, Signale).
//
// Dauerhaft (Einstellungen im NVS, Schlüssel "diagnose"): Schaltspiele, Fehlerzähler, Starts, Reset-Ursachen, Bezugsmenge
// in ml, Stand der Pflege nach Litern, Nullpunkt-Referenz, Ergebnis der letzten Messfahrt. Geschrieben wird sparsam:
// Fehler und Starts spätestens nach 30 s, alles andere nach 10 min, dazu bei n_kern_daten_sichern.
//
// Wasser im Dampfkessel (n_wasser.c): Füllventil hängt offen, Sonde meldet immer nass. Zwei Hinweise aus der Wärmebilanz.
// Wasserzufuhr (n_wasser.c): Kaffeetemperatur fällt in mehreren Bezügen nicht. Ein Hinweis.
//
// Warnungen (Heizstrom weicht vom gelernten ab, Nullpunkt-Drift, gehäufte Neustarts, gehäufte Fehler): Sie zeigen nur an
// (Meldung der Stufe „warnung“, Ton NG_SIG_ERINNERUNG, Journal „diagnose“) und schalten nichts ab, der Schutz bleibt allein beim
// Regelrechner. Schwellen sind Regeln diagnose.warn_* (Startwerte ohne Quelle). Zeitfenster der Neustarts und Fehler sind zwei
// kleine Ringe mit Zeitstempeln in Sekunden (Uhr von N), dauerhaft im Blob „diagnose“ und nur mit den ohnehin vorhandenen
// Schreibanlässen (merken) gesichert. Stand der Uhr unbekannt: Stempel 1, später mit der ersten gültigen Uhrzeit nachgetragen.
// Der Ton kommt einmal je Warnung (Nullpunkt, Neustarts, Fehler: gemerkt im NVS, kein Ton bei jedem Start); nachts gilt
// summer.lautstaerke_nacht in n_geraete.c (0 = stumm).
//
// Die Netzspannung wird nicht gemessen. Die Leistung aus dem Gesamtstrom rechnet mit der Nennspannung 230 V (NDG_NENN_V),
// das gilt als Annahme und steht so in der Oberfläche (Herkunft „abgeleitet“).
//
// Gesamtenergie für Matter (Endpunkt „Energie“, Electrical Energy Measurement, CumulativeEnergyImported): Gesamtstrom × 230 V
// über die Zeit, in mWh, aufsummiert über Neustarts. Sie zählt nur bei geschlossenem Hauptrelais K6 (Rücklesen RR_N_HR_IST):
// U14 liegt vor K6 und misst ohne K6 nichts (rk_kern.c strom_10ms, F17), das Rauschen des Sensors (60 mA eff., Q7) darf in
// Standby und bei Netzschalter aus keine Energie ergeben. Das Netzteil der Platine liegt nicht hinter U14 und fehlt in der Summe.
//
// Speichern der Gesamtenergie (Flash-Verschleiß): Der Zähler ist Teil der Einstellungen im NVS ("diagnose"), jeder Schreibvorgang
// sichert alle Einstellungen. Darum wird nur dann ein Schreiben angefordert, wenn seit der letzten Sicherung mindestens
// NDG_ENERGIE_SPEICHERN_MWH (50 Wh) dazugekommen sind (dann frühestens 10 min nach der letzten Sicherung, ndg_speichern_noetig),
// und beim Wechsel nach Standby, wenn überhaupt etwas Ungesichertes da ist (≥ 1 Wh, innerhalb von 30 s). In Standby und bei
// Netzschalter aus wächst der Zähler nicht, es gibt dort also keine Schreibvorgänge. Geplante Neustarts und Updates sichern über
// n_kern_daten_sichern. Bei Stromausfall mitten im Heizen gehen höchstens die letzten ≤ 10 min verloren (bei 1,4 kW etwa 230 Wh);
// 50 Wh sind bei 1,4 kW 2,1 min Heizen, das Schreiben alle 10 min ergibt höchstens 144 Schreibvorgänge je Tag.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_api_platine.h"
#include "n_lernen_ablauf.h"
#include "n_geraete.h"
#include "n_intern.h"
#include "n_wasser.h"

#define NDG_NENN_V 230.0            // Nennspannung für Leistung = Strom × Spannung (nicht gemessen)
#define NDG_ENERGIE_SPEICHERN_MWH 50000.0   // ab so viel Ungesichertem (50 Wh) wird ein Schreiben angefordert
#define NDG_ENERGIE_STANDBY_MWH 1000.0      // beim Wechsel nach Standby schon ab 1 Wh
#define NDG_RELAIS 4                // K1 Pumpe, K2 Füllventil, K3 Einlassventil, K6 Hauptrelais
#define NDG_BEZUEGE 20              // Bezüge mit Energie und Gewicht im RAM
#define NDG_FLUSS_N 12              // Gewichtsproben für g/s (≈ 1,1 s)
#define NDG_FAHRT_MAX 720           // Messfahrt: Proben (alle 5 s = 1 h)
#define NDG_FAHRT_TAKT_MS 5000
#define NDG_FAHRT_AUSGABE 240       // höchstens so viele Punkte in der Antwort
#define NDG_SPRUNG_VON_MS 1000      // Heizstrom: Mittelung ab 1,0 s nach dem Einschalten des SSR …
#define NDG_SPRUNG_BIS_MS 1400      // … bis 1,4 s (Wahl der Messung, keine Grenze aus einer Quelle)
#define NDG_NACH_MS 8000            // so lange nach dem Bezug wird das Gewicht noch nachgeführt (Nachtropfen)
#define NDG_RING_NEU 12             // Ring der unerwarteten Neustarts (Zeitfenster der Warnung)
#define NDG_RING_FEHLER 24          // Ring der Fehlerereignisse
#define NDG_ZAEHLWEISE 2            // Ringe einer älteren Zählweise verfallen: Sie zählte kurze Aussetzer, die Einrichtung und Updates mit
#define NDG_UHR_OK_MS 1577836800000LL   // ab 01.01.2020 gilt die Uhr von N als gestellt
#define NDG_NEU_STM 1               // Art im Ring der Neustarts
#define NDG_NEU_S3 2
enum { NDW_HEIZ_K = 0, NDW_HEIZ_D, NDW_NULL, NDW_NEU, NDW_FEHLER, NDW_VENTIL, NDW_SONDE, NDW_ZULAUF, NDW_ANZ };   // Warnungen; die Nummer steht im NVS (warn_gemeldet)
#define NDG_ALLE_AKTORIK 0x3Fu      // Ausgangsbits 0..5 (Pumpe, Ventile, SSR); 6 und 7 sind Lebenszeichen und LED

typedef struct {
    bool laeuft;
    int64_t ab_ms;
    int32_t vor_ma;
    uint8_t andere;
    double summe;
    uint16_t n;
    uint32_t mess_n;
    double mess_summe;
    int32_t letzt, min, max;
} ndg_sprung_t;

typedef struct {
    bool belegt;
    int64_t start_ms;              // Uhr von N
    double dauer_s;
    double wh;
    int32_t netto_cg, ziel_cg;     // 0,01 g, ziel 0 = keins
    uint8_t quelle;                // 0 keine, 1 Rezept, 2 Regel
    bool stopp, ziel_erreicht;
    uint16_t ml10;
} ndg_bezug_t;

typedef struct {
    uint32_t t;                    // Sekunden der Uhr von N; 0 = leer, 1 = Uhr war nicht gestellt
    uint8_t c;                     // Neustart: NDG_NEU_*, Fehler: F-Nummer
} ndg_ereignis_t;

typedef struct {
    int16_t t_platine;             // 0,01 °C, RR_T_UNGUELTIG
    uint16_t strom_ma;             // RR_U16_UNGUELTIG
    uint8_t zustand;
} ndg_probe_t;

enum { FAHRT_AUS = 0, FAHRT_WARTET, FAHRT_LAEUFT, FAHRT_FERTIG };

struct n_diag {
    // ---- dauerhaft
    uint32_t spiele[NDG_RELAIS];
    uint32_t fehler[RR_F_ANZAHL];
    uint32_t s3_starts, s3_unerwartet, stm_boots;
    uint32_t stm_ursache[6];
    uint64_t gesamt_ml, filter_ab_ml, entkalken_ab_ml;
    int32_t mitte_erst_mv, mitte_letzt_mv;      // -1 = keiner
    int64_t mitte_erst_ms;
    int32_t mitte_gespeichert_mv;
    bool fahrt_da;                               // Ergebnis der letzten Messfahrt gespeichert
    int64_t fahrt_ms;
    int32_t fahrt_dauer_s, fahrt_t_start, fahrt_t_max, fahrt_t_ende, fahrt_strom_max;
    char fahrt_grund[12];
    bool dirty, eilig;
    int64_t gespeichert_ms;
    int64_t fehler_eil_ms[RR_F_ANZAHL];          // k->ms beim letzten eiligen Sichern je Fehler, 0 = nie
    bool aus_laden;                              // aus dem NVS gelesen
    double energie_mwh;                          // Gesamtenergie Gesamtstrom × 230 V (nur bei geschlossenem K6), mWh
    double energie_gesichert_mwh;                // Stand beim letzten Sichern
    ndg_ereignis_t neu_ring[NDG_RING_NEU], f_ring[NDG_RING_FEHLER];
    nwa_t wasser;                                // Wasser im Dampfkessel
    nzl_t zulauf;                                // Wasserzufuhr im Bezug
    uint8_t warn_gemeldet;                       // Bit NDW_NULL, NDW_NEU, NDW_VENTIL, NDW_SONDE, NDW_ZULAUF (voll): Ton schon gegeben
    uint32_t warn_fehler_gemeldet;               // Bit n: Ton für Fehler Fn schon gegeben
    // ---- flüchtig: Warnungen
    uint8_t heiz_n[2];                           // Messungen in Folge über der Schwelle
    bool warn[NDW_ANZ];
    double heiz_abw[2];                          // jüngste Abweichung in Prozent (mit Vorzeichen)
    int64_t warn_seit_ms[NDW_ANZ];
    uint32_t warn_fehler_maske;                  // Fehler Fn mit zu vielen Ereignissen
    int warn_stm, warn_s3, warn_neu_h, warn_f_h, warn_f_anz;
    int32_t warn_drift_mv;
    bool warn_init;
    int64_t warn_pruef_ms;
    // ---- flüchtig: Status
    bool st_da;
    uint8_t aus_vor, netz_vor;
    uint32_t fehler_vor;
    uint32_t laufzeit_vor;
    int64_t st_ms;                               // Takt des letzten STATUS (monoton)
    uint8_t zustand_vor;                         // Zustand des Regelrechners im vorigen STATUS
    int32_t leistung_mw;                         // letzte Leistung (Strom × 230 V, nur bei geschlossenem K6), -1 = unbekannt
    // Neustart des Regelrechners
    bool ursache_offen;
    uint32_t hallo_bei, hallo_vor;
    int64_t ursache_ms;
    uint8_t letzte_ursache;
    bool letzte_ursache_da;
    // Heizstrom
    int32_t hist[4];
    uint8_t hist_n;
    ndg_sprung_t sprung[2];
    // Nullpunkt
    int64_t roh_gesehen;
    int32_t mitte_min, mitte_max, mitte_jetzt;
    uint32_t mitte_n;
    // Leck
    bool leck;
    int64_t leck_seit_ms;
    // Bezug mit Waage
    bool laeuft;
    int64_t b_start_ms, b_start_wand;
    double b_wh;
    bool w0_da;
    int32_t w0, netto, ziel_cg, vorlauf_cg;
    uint8_t ziel_quelle;
    double dosis_g;
    bool stop_an, stop_gesendet, ziel_gemeldet;
    uint32_t stop_job;
    bool stop_abgelehnt;
    uint16_t b_ml10;
    int64_t fl_ms[NDG_FLUSS_N];
    int32_t fl_cg[NDG_FLUSS_N];
    uint8_t fl_n;
    double fluss_gs;
    int64_t nach_bis_ms;
    ndg_bezug_t bezug[NDG_BEZUEGE];                // [0] = neuester
    // Pflege nach Litern
    bool liter_faellig_vor, wartung_faellig_vor;
    // Messfahrt
    uint8_t fahrt;
    ndg_probe_t *probe;
    uint16_t probe_n;
    int64_t fahrt_naechste_ms, fahrt_wand;
    bool fahrt_aufheizen_gesehen;
    char fahrt_ende[12];
};

typedef struct n_diag ndg_t;

// ------------------------------------------------------------------ Leben
void ndg_neu(n_kern_t *k)
{
    npl_neu(k);
    nla_neu(k);
    ndg_t *d = (ndg_t *)calloc(1, sizeof(ndg_t));
    k->dg = d;
    if (!d) return;
    d->mitte_erst_mv = d->mitte_letzt_mv = d->mitte_gespeichert_mv = -1;
    d->mitte_erst_ms = N_KEINE;
    d->leck_seit_ms = N_KEINE;
    d->gespeichert_ms = N_KEINE;
    d->mitte_min = d->mitte_max = d->mitte_jetzt = -1;
    d->leistung_mw = -1;
    nwa_neu(&d->wasser);
    nzl_neu(&d->zulauf);
}

void ndg_frei(n_kern_t *k)
{
    npl_frei(k);
    nla_frei(k);
    if (!k->dg) return;
    free(k->dg->probe);
    free(k->dg);
    k->dg = NULL;
}

static void merken(ndg_t *d, bool eilig)
{
    d->dirty = true;
    if (eilig) d->eilig = true;
}

// Ereignis in den Ring: freien Platz nehmen, sonst den ältesten überschreiben. Ohne gestellte Uhr gilt der Stempel 1.
static void ereignis_ablegen(const n_kern_t *k, ndg_ereignis_t *ring, int n, uint8_t art)
{
    int w = 0;
    for (int i = 1; i < n; i++)
        if (ring[i].t < ring[w].t) w = i;
    ring[w].t = k->ms >= NDG_UHR_OK_MS ? (uint32_t)(k->ms / 1000) : 1u;
    ring[w].c = art;
}

// Ereignisse im Fenster (Stunden) zählen, art 0 = alle. Ohne gestellte Uhr zählen nur Ereignisse ohne Zeit (Stempel 1).
static int ereignisse_zaehlen(const n_kern_t *k, const ndg_ereignis_t *ring, int n, uint8_t art, int stunden)
{
    const bool uhr = k->ms >= NDG_UHR_OK_MS;
    const int64_t ab = uhr ? k->ms / 1000 - (int64_t)stunden * 3600 : 0;
    int z = 0;
    for (int i = 0; i < n; i++) {
        if (!ring[i].t || (art && ring[i].c != art)) continue;
        if (uhr ? ring[i].t >= ab : ring[i].t == 1) z++;
    }
    return z;
}

// ------------------------------------------------------------------ Speichern
bool ndg_speichern_noetig(n_kern_t *k)
{
    if (npl_speichern_noetig(k)) return true;
    const ndg_t *d = k->dg;
    if (!d || !d->dirty) return false;
    if (d->gespeichert_ms == N_KEINE || k->ms < d->gespeichert_ms) return true;
    return k->ms - d->gespeichert_ms >= (d->eilig ? 30000 : 600000);
}

void ndg_sichern(n_kern_t *k)
{
    if ((k->dg && k->dg->dirty) || npl_ungesichert(k)) nk_einstellungen_speichern(k);
}

// Ring als flache Liste [Zeit, Art, Zeit, Art, …], nur belegte Plätze
static void ring_json(n_json_t *j, const char *name, const ndg_ereignis_t *r, int n)
{
    nj_key(j, name);
    nj_arr(j);
    for (int i = 0; i < n; i++) {
        if (!r[i].t) continue;
        nj_int(j, r[i].t);
        nj_int(j, r[i].c);
    }
    nj_arr_ende(j);
}

void ndg_json_speichern(n_kern_t *k, n_json_t *j)
{
    npl_json_speichern(k, j);
    nla_json_speichern(k, j);
    ndg_t *d = k->dg;
    if (!d || (!k->rg && !d->aus_laden)) return;
    d->dirty = d->eilig = false;
    d->gespeichert_ms = k->ms;
    d->mitte_gespeichert_mv = d->mitte_letzt_mv;
    d->energie_gesichert_mwh = d->energie_mwh;
    nj_key(j, "diagnose");
    nj_obj(j);
    nj_key(j, "spiele");
    nj_arr(j);
    for (int i = 0; i < NDG_RELAIS; i++) nj_int(j, d->spiele[i]);
    nj_arr_ende(j);
    nj_key(j, "fehler");
    nj_arr(j);
    for (int i = 0; i < RR_F_ANZAHL; i++) nj_int(j, d->fehler[i]);
    nj_arr_ende(j);
    nj_ki(j, "s3_starts", d->s3_starts);
    nj_ki(j, "s3_unerwartet", d->s3_unerwartet);
    nj_ki(j, "stm_boots", d->stm_boots);
    nj_key(j, "ursachen");
    nj_arr(j);
    for (int i = 0; i < 6; i++) nj_int(j, d->stm_ursache[i]);
    nj_arr_ende(j);
    nj_ki(j, "gesamt_ml", (int64_t)d->gesamt_ml);
    nj_ki(j, "filter_ab_ml", (int64_t)d->filter_ab_ml);
    nj_ki(j, "entkalken_ab_ml", (int64_t)d->entkalken_ab_ml);
    nj_ki(j, "energie_mwh", (int64_t)d->energie_mwh);
    nj_ki(j, "mitte_erst_mv", d->mitte_erst_mv);
    nj_ki(j, "mitte_letzt_mv", d->mitte_letzt_mv);
    nj_kms(j, "mitte_erst_ms", d->mitte_erst_ms);
    nj_ki(j, "warn_gemeldet", d->warn_gemeldet);
    nj_ki(j, "warn_fehler_gemeldet", d->warn_fehler_gemeldet);
    nj_ki(j, "zaehlweise", NDG_ZAEHLWEISE);
    const nwa_t *w = &d->wasser;
    const double wasser[6] = {w->verdampft_g, w->kalt, w->groesste_g, w->laengste_s * 10, w->bezug_ks * 1000, w->fuellung_ks * 1000};
    nj_key(j, "dampfwasser");   // ml, Bezüge, ml, 0,1 s, mK/s, mK/s
    nj_arr(j);
    for (int i = 0; i < 6; i++) nj_int(j, wasser[i] > 0 ? lround(wasser[i]) : 0);
    nj_arr_ende(j);
    nj_ki(j, "zulauf", d->zulauf.trocken);   // Bezüge in Folge ohne Temperatursturz
    ring_json(j, "neu_ereignisse", d->neu_ring, NDG_RING_NEU);
    ring_json(j, "fehler_ereignisse", d->f_ring, NDG_RING_FEHLER);
    if (d->fahrt_da) {
        nj_key(j, "fahrt");
        nj_obj(j);
        nj_ki(j, "ms", d->fahrt_ms);
        nj_ki(j, "dauer_s", d->fahrt_dauer_s);
        nj_ki(j, "t_start", d->fahrt_t_start);
        nj_ki(j, "t_max", d->fahrt_t_max);
        nj_ki(j, "t_ende", d->fahrt_t_ende);
        nj_ki(j, "strom_max", d->fahrt_strom_max);
        nj_ks(j, "grund", d->fahrt_grund);
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
}

static bool ganz_zahl(const cJSON *x, int64_t *aus)
{
    if (!cJSON_IsNumber(x) || x->valuedouble != (double)(int64_t)x->valuedouble || x->valuedouble < 0) return false;
    *aus = (int64_t)x->valuedouble;
    return true;
}

static void zahlen_laden(const cJSON *a, uint32_t *ziel, int n)
{
    for (int i = 0; i < n; i++) {
        int64_t v;
        if (ganz_zahl(cJSON_GetArrayItem(a, i), &v) && v <= UINT32_MAX) ziel[i] = (uint32_t)v;
    }
}

static void ring_laden(const cJSON *a, ndg_ereignis_t *r, int n)
{
    int w = 0;
    for (int i = 0; i + 1 < cJSON_GetArraySize(a) && w < n; i += 2) {
        int64_t t, c;
        if (ganz_zahl(cJSON_GetArrayItem(a, i), &t) && ganz_zahl(cJSON_GetArrayItem(a, i + 1), &c) && t > 0 && t <= UINT32_MAX && c <= 255) {
            r[w].t = (uint32_t)t;
            r[w].c = (uint8_t)c;
            w++;
        }
    }
}

// Beim Laden der Einstellungen (vor dem Anbinden des Regelrechners). Jeder Start von N zählt.
void ndg_laden(n_kern_t *k, const cJSON *dat)
{
    npl_laden(k, dat);
    nla_laden(k, dat);
    ndg_t *d = k->dg;
    if (!d) return;
    const cJSON *x = dat ? cJSON_GetObjectItemCaseSensitive(dat, "diagnose") : NULL;
    int64_t v;
    if (cJSON_IsObject(x)) {
        d->aus_laden = true;
        zahlen_laden(cJSON_GetObjectItemCaseSensitive(x, "spiele"), d->spiele, NDG_RELAIS);
        zahlen_laden(cJSON_GetObjectItemCaseSensitive(x, "fehler"), d->fehler, RR_F_ANZAHL);
        zahlen_laden(cJSON_GetObjectItemCaseSensitive(x, "ursachen"), d->stm_ursache, 6);
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "s3_starts"), &v)) d->s3_starts = (uint32_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "s3_unerwartet"), &v)) d->s3_unerwartet = (uint32_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "stm_boots"), &v)) d->stm_boots = (uint32_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "gesamt_ml"), &v)) d->gesamt_ml = (uint64_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "filter_ab_ml"), &v)) d->filter_ab_ml = (uint64_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "entkalken_ab_ml"), &v)) d->entkalken_ab_ml = (uint64_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "energie_mwh"), &v) && v < ((int64_t)1 << 53)) {
            d->energie_mwh = (double)v;
            d->energie_gesichert_mwh = d->energie_mwh;
        }
        if (d->filter_ab_ml > d->gesamt_ml) d->filter_ab_ml = d->gesamt_ml;
        if (d->entkalken_ab_ml > d->gesamt_ml) d->entkalken_ab_ml = d->gesamt_ml;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "mitte_erst_mv"), &v) && v < 5000) d->mitte_erst_mv = (int32_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "mitte_letzt_mv"), &v) && v < 5000) {
            d->mitte_letzt_mv = (int32_t)v;
            d->mitte_gespeichert_mv = (int32_t)v;
        }
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "mitte_erst_ms"), &v)) d->mitte_erst_ms = v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "warn_gemeldet"), &v) && v <= 255) d->warn_gemeldet = (uint8_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "warn_fehler_gemeldet"), &v) && v <= UINT32_MAX) d->warn_fehler_gemeldet = (uint32_t)v;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "zulauf"), &v) && v <= 255) d->zulauf.trocken = (uint8_t)v;
        uint32_t wasser[6] = {0};
        zahlen_laden(cJSON_GetObjectItemCaseSensitive(x, "dampfwasser"), wasser, 6);
        d->wasser.verdampft_g = (float)wasser[0];
        d->wasser.kalt = wasser[1] > 255 ? 255 : (uint8_t)wasser[1];
        d->wasser.groesste_g = (float)wasser[2];
        d->wasser.laengste_s = (float)wasser[3] / 10;
        d->wasser.bezug_ks = (float)wasser[4] / 1000;
        d->wasser.fuellung_ks = (float)wasser[5] / 1000;
        if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(x, "zaehlweise"), &v) && v == NDG_ZAEHLWEISE) {
            ring_laden(cJSON_GetObjectItemCaseSensitive(x, "neu_ereignisse"), d->neu_ring, NDG_RING_NEU);
            ring_laden(cJSON_GetObjectItemCaseSensitive(x, "fehler_ereignisse"), d->f_ring, NDG_RING_FEHLER);
        }
        const cJSON *f = cJSON_GetObjectItemCaseSensitive(x, "fahrt");
        if (cJSON_IsObject(f)) {
            const cJSON *t;
            int64_t ms;
            if (ganz_zahl(cJSON_GetObjectItemCaseSensitive(f, "ms"), &ms)) {
                d->fahrt_da = true;
                d->fahrt_ms = ms;
                if ((t = cJSON_GetObjectItemCaseSensitive(f, "dauer_s")) && cJSON_IsNumber(t)) d->fahrt_dauer_s = (int32_t)t->valuedouble;
                if ((t = cJSON_GetObjectItemCaseSensitive(f, "t_start")) && cJSON_IsNumber(t)) d->fahrt_t_start = (int32_t)t->valuedouble;
                if ((t = cJSON_GetObjectItemCaseSensitive(f, "t_max")) && cJSON_IsNumber(t)) d->fahrt_t_max = (int32_t)t->valuedouble;
                if ((t = cJSON_GetObjectItemCaseSensitive(f, "t_ende")) && cJSON_IsNumber(t)) d->fahrt_t_ende = (int32_t)t->valuedouble;
                if ((t = cJSON_GetObjectItemCaseSensitive(f, "strom_max")) && cJSON_IsNumber(t)) d->fahrt_strom_max = (int32_t)t->valuedouble;
                t = cJSON_GetObjectItemCaseSensitive(f, "grund");
                if (cJSON_IsString(t)) n_kopieren(d->fahrt_grund, sizeof d->fahrt_grund, t->valuestring);
            }
        }
    }
    d->s3_starts++;
    merken(d, true);
}

// Aus n_kern_bootschutz_start: unerwartete Neustarts von N (Absturz, Watchdog, Brownout) zählen für sich
void ndg_s3_start(n_kern_t *k, bool unerwartet)
{
    if (!k->dg || !unerwartet) return;
    k->dg->s3_unerwartet++;
    ereignis_ablegen(k, k->dg->neu_ring, NDG_RING_NEU, NDG_NEU_S3);
    merken(k->dg, true);
}

// ------------------------------------------------------------------ Anbinden
void ndg_anbinden(n_kern_t *k)
{
    ndg_t *d = k->dg;
    if (!d || !k->rg) return;
    k->rg->status_hook = ndg_status;
    k->rg->status_hook_ctx = k;
    d->st_da = false;
}

// Regelrechner weg (Trägerplatine: die Originalsoftware läuft wieder). Die dauerhaften Zähler bleiben, auch im Speicher
// (aus_laden: ndg_json_speichern schreibt sie weiter mit). Eine Messfahrt und ein Bezug enden ohne Ergebnis.
void ndg_loesen(n_kern_t *k)
{
    ndg_t *d = k->dg;
    if (!d) return;
    d->aus_laden = true;
    d->st_da = d->leck = d->laeuft = d->w0_da = false;
    d->leistung_mw = -1;
    d->ursache_offen = d->letzte_ursache_da = false;
    d->hist_n = 0;
    memset(d->sprung, 0, sizeof d->sprung);
    nwa_neu(&d->wasser);
    nzl_neu(&d->zulauf);
    memset(d->heiz_n, 0, sizeof d->heiz_n);
    memset(d->warn, 0, sizeof d->warn);
    d->warn_init = false;
    d->roh_gesehen = 0;
    d->nach_bis_ms = 0;
    d->stop_job = 0;
    d->stop_gesendet = d->ziel_gemeldet = d->stop_abgelehnt = false;
    if (d->fahrt == FAHRT_WARTET || d->fahrt == FAHRT_LAEUFT) d->fahrt = FAHRT_AUS;
}

// ------------------------------------------------------------------ Hilfen
static const char *const RELAIS_NAME[NDG_RELAIS] = {"pumpe_k1", "fuellventil_k2", "einlass_k3", "hauptrelais_k6"};
static const char *const URSACHE_NAME[6] = {"unbekannt", "netz_ein", "reset_pin", "watchdog", "software", "unterspannung"};

static uint8_t relais_bits(const rr_status_t *s)
{
    uint8_t b = 0;
    if (s->ausgaenge & (1u << RR_A_PUMPE)) b |= 1;
    if (s->ausgaenge & (1u << RR_A_FUELLVENTIL)) b |= 2;
    if (s->ausgaenge & ((1u << RR_A_FESTWASSER) | (1u << RR_A_TANKVENTIL))) b |= 4;   // K3: ein Relais, zwei Namen
    if (s->netz & RR_N_HR_SOLL) b |= 8;
    return b;
}

static void signal_geraete(n_kern_t *k, int art) { n_geraete_signal(k, art); }

static double regel_g(const n_kern_t *k, const char *id, double standard) { return nk_regel_zahl(k, id, standard); }

// ------------------------------------------------------------------ Warnungen (nur anzeigen, nie abschalten)
static const char *const WARN_ID[NDW_ANZ] = {"diag_heiz_kaffee", "diag_heiz_dampf", "diag_nullpunkt", "diag_neustarts", "diag_fehler",
                                             "diag_fuellventil", "diag_nachfuellen", "diag_zulauf"};

static bool warn_regel_an(const n_kern_t *k, const char *id) { return strcmp(nk_regel_text(k, id, "an"), "an") == 0; }

// Zahlenregel mit den Grenzen der Regel (Standardwerte wie in protokoll.yaml)
static double warn_zahl(const n_kern_t *k, const char *id, double standard, double lo, double hi)
{
    double v = nk_regel_zahl(k, id, standard);
    if (isnan(v)) v = standard;
    return v < lo ? lo : v > hi ? hi : v;
}

#define WARN_HEIZ_PROZENT(k) warn_zahl(k, "diagnose.warn_heizstrom_prozent", 25, 5, 100)
#define WARN_HEIZ_MESSUNGEN(k) ((int)warn_zahl(k, "diagnose.warn_heizstrom_messungen", 3, 2, 10))
#define WARN_NULL_MV(k) warn_zahl(k, "diagnose.warn_nullpunkt_mv", 100, 10, 500)
#define WARN_NEU_ANZAHL(k) ((int)warn_zahl(k, "diagnose.warn_neustarts_anzahl", 3, 1, 10))
#define WARN_NEU_STUNDEN(k) ((int)warn_zahl(k, "diagnose.warn_neustarts_stunden", 24, 1, 168))
#define WARN_F_ANZAHL(k) ((int)warn_zahl(k, "diagnose.warn_fehler_anzahl", 3, 1, 10))
#define WARN_F_STUNDEN(k) ((int)warn_zahl(k, "diagnose.warn_fehler_stunden", 24, 1, 168))
#define WARN_VENTIL_BEZUEGE(k) ((int)warn_zahl(k, "diagnose.warn_fuellventil_bezuege", 3, 2, 10))
#define WARN_VENTIL_KS(k) (warn_zahl(k, "diagnose.warn_fuellventil_k_min", 9, 4, 60) / 60)
#define WARN_NACH_ML(k) warn_zahl(k, "diagnose.warn_nachfuellen_ml", 400, 200, 1500)

// Text der Warnung mit Hinweis, was zu tun ist
static void warn_text(const n_kern_t *k, const ndg_t *d, int i, char *t, size_t max)
{
    static const char *const ENDE = " Die Maschine schaltet deshalb nichts ab; der Schutz bleibt beim Regelrechner.";
    t[0] = 0;
    if (!nrk_ersatz(k) && i == NDW_NEU) {
        if (d->warn_stm) snprintf(t, max, "Hauptplatine in %d Stunden %d-mal neu gestartet.", d->warn_neu_h, d->warn_stm);
        if (d->warn_s3) {
            const size_t n = strlen(t);
            snprintf(t + n, max - n, "%sESP in %d Stunden %d-mal neu gestartet.", n ? " " : "", d->warn_neu_h, d->warn_s3);
        }
        n_anhaengen(t, max, " Versorgung und Stecker prüfen.");
    } else if (i == NDW_VENTIL) {
        snprintf(t, max, "Im Bezug läuft vermutlich Wasser in den Dampfkessel. Bei %d Bezügen in Folge verlor er so viel Wärme wie beim "
                 "Nachfüllen. Vermutlich schließt das Füllventil nicht mehr. Bis es geprüft ist, keinen Kaffee beziehen: Der Kessel "
                 "läuft sonst über, aus der Dampflanze kommt Wasser.", d->wasser.kalt);
    } else if (i == NDW_ZULAUF) {
        snprintf(t, max, "In %d Bezügen in Folge ist die Kaffeetemperatur kaum gefallen. Vermutlich fließt kein Wasser: "
                 "Wasserhahn und Zulauf prüfen.", d->zulauf.trocken);
    } else if (i == NDW_SONDE) {
        snprintf(t, max, "Der Dampfkessel wurde lange nicht nachgefüllt. Seitdem sind etwa %.0f ml Wasser verdampft. Vermutlich meldet "
                 "die Füllstandssonde Wasser, wo keins mehr ist (Kalk, Feuchte am Stecker). Dampfkessel ausschalten, abkühlen lassen, "
                 "Sonde und Stecker prüfen.", (double)d->wasser.verdampft_g);
    } else if (i == NDW_HEIZ_K || i == NDW_HEIZ_D) {
        snprintf(t, max, "Heizstrom %s weicht ab: zuletzt %+.0f %% gegen den gelernten Heizstrom (%d Messungen in Folge über %.0f %%). "
                 "Heizelement, Anschlüsse und Halbleiterrelais prüfen; nach einem Tausch der Heizung den Heizstrom in der Einrichtung neu lernen.%s",
                 i == NDW_HEIZ_K ? "Kaffeekessel" : "Dampfkessel", d->heiz_abw[i], d->heiz_n[i] ? d->heiz_n[i] : WARN_HEIZ_MESSUNGEN(k),
                 WARN_HEIZ_PROZENT(k), ENDE);
    } else if (i == NDW_NULL) {
        snprintf(t, max, "Nullpunkt des Stromsensors (U14) wandert: %+d mV gegen die erste Messung (Warnung ab %.0f mV). "
                 "Die Strommessung wird ungenau; Sensor, 5-V-Versorgung und Masse prüfen.%s",
                 (int)d->warn_drift_mv, WARN_NULL_MV(k), ENDE);
    } else if (i == NDW_NEU) {
        snprintf(t, max, "Gehäufte Neustarts in %d Stunden: Regelrechner %d, Netzrechner %d (Warnung ab mehr als %d). "
                 "Spannungsversorgung, Steckverbindungen und Masse prüfen; Ursachen unter Mehr › Diagnose.%s",
                 d->warn_neu_h, d->warn_stm, d->warn_s3, WARN_NEU_ANZAHL(k), ENDE);
    } else if (i == NDW_FEHLER) {
        char l[120];
        l[0] = 0;
        for (int n = 1; n < RR_F_ANZAHL; n++)
            if (d->warn_fehler_maske & (1u << n)) {
                char e[24];
                snprintf(e, sizeof e, "%sF%02d %d ×", l[0] ? ", " : "", n, ereignisse_zaehlen(k, d->f_ring, NDG_RING_FEHLER, (uint8_t)n, d->warn_f_h));
                n_anhaengen(l, sizeof l, e);
            }
        if (!nrk_ersatz(k)) snprintf(t, max, "%s in %d Stunden. Was zu tun ist, steht unter Fehler.", l, d->warn_f_h);
        else snprintf(t, max, "Gehäufte Fehler in %d Stunden: %s (Warnung ab mehr als %d). Ursache des Fehlers beheben%s.%s",
                 d->warn_f_h, l, d->warn_f_anz, ", Handbuch und Diagnose zeigen den Weg", ENDE);
    }
}

static void warn_melden(n_kern_t *k, const ndg_t *d, int i)
{
    char t[400];
    warn_text(k, d, i, t, sizeof t);
    nk_journal(k, "diagnose", t);
}

// Heizstrom: nach jeder neuen Messung. Warnung nach N Messungen in Folge über der Schwelle, weg erst unter der halben Schwelle.
static void heiz_bewerten(n_kern_t *k, ndg_t *d, int h)
{
    if (!k->rg) return;
    const ndg_sprung_t *x = &d->sprung[h];
    const nrg_einst_t *e = n_regel_einst(k->rg, h == 0 ? RR_E_I_HEIZ_K_MA : RR_E_I_HEIZ_D_MA);
    const int32_t soll = e && e->gueltig ? e->wert : 0;
    if (soll <= 0 || !warn_regel_an(k, "diagnose.warn_heizstrom")) {
        d->heiz_n[h] = 0;
        d->warn[NDW_HEIZ_K + h] = false;
        return;
    }
    d->heiz_abw[h] = (x->letzt - soll) * 100.0 / soll;
    const double grenze = WARN_HEIZ_PROZENT(k), abw = fabs(d->heiz_abw[h]);
    if (abw > grenze) {
        if (d->heiz_n[h] < 255) d->heiz_n[h]++;
        if (!d->warn[NDW_HEIZ_K + h] && d->heiz_n[h] >= WARN_HEIZ_MESSUNGEN(k)) {
            d->warn[NDW_HEIZ_K + h] = true;
            d->warn_seit_ms[NDW_HEIZ_K + h] = k->ms;
            warn_melden(k, d, NDW_HEIZ_K + h);
            signal_geraete(k, NG_SIG_ERINNERUNG);
        }
    } else {
        d->heiz_n[h] = 0;
        if (abw < grenze / 2.0) d->warn[NDW_HEIZ_K + h] = false;
    }
}

// Nullpunkt, Neustarts, Fehler: im Takt des Kerns (höchstens einmal je Sekunde)
static void warnungen(n_kern_t *k, ndg_t *d)
{
    if (d->warn_init && k->ms >= d->warn_pruef_ms && k->ms - d->warn_pruef_ms < 1000) return;
    d->warn_pruef_ms = k->ms;
    const bool uhr = k->ms >= NDG_UHR_OK_MS;
    if (uhr) {   // Ereignisse aus der Zeit ohne gestellte Uhr bekommen jetzt ihren Stempel
        for (int i = 0; i < NDG_RING_NEU; i++)
            if (d->neu_ring[i].t == 1) {
                d->neu_ring[i].t = (uint32_t)(k->ms / 1000);
                merken(d, false);
            }
        for (int i = 0; i < NDG_RING_FEHLER; i++)
            if (d->f_ring[i].t == 1) {
                d->f_ring[i].t = (uint32_t)(k->ms / 1000);
                merken(d, false);
            }
    }
    bool ton = false;
    for (int h = 0; h < 2; h++)
        if (!warn_regel_an(k, "diagnose.warn_heizstrom")) {
            d->heiz_n[h] = 0;
            d->warn[NDW_HEIZ_K + h] = false;
        }
    // Nullpunkt: Betrag der Drift über der Schwelle, weg erst unter der halben Schwelle
    if (!d->warn_init) d->warn[NDW_NULL] = (d->warn_gemeldet & (1u << NDW_NULL)) != 0;
    bool akt = false;
    if (warn_regel_an(k, "diagnose.warn_nullpunkt") && d->mitte_erst_mv >= 0 && d->mitte_letzt_mv >= 0) {
        d->warn_drift_mv = d->mitte_letzt_mv - d->mitte_erst_mv;
        const double a = abs(d->warn_drift_mv), grenze = WARN_NULL_MV(k);
        akt = a > grenze || (d->warn[NDW_NULL] && a >= grenze / 2.0);
    }
    // Neustarts: je Rechner mehr als X im Fenster
    d->warn_neu_h = WARN_NEU_STUNDEN(k);
    d->warn_stm = ereignisse_zaehlen(k, d->neu_ring, NDG_RING_NEU, NDG_NEU_STM, d->warn_neu_h);
    d->warn_s3 = ereignisse_zaehlen(k, d->neu_ring, NDG_RING_NEU, NDG_NEU_S3, d->warn_neu_h);
    const bool neu_akt = warn_regel_an(k, "diagnose.warn_neustarts") && (d->warn_stm > WARN_NEU_ANZAHL(k) || d->warn_s3 > WARN_NEU_ANZAHL(k));
    // Fehler: derselbe F-Code mehr als X-mal im Fenster
    d->warn_f_h = WARN_F_STUNDEN(k);
    d->warn_f_anz = WARN_F_ANZAHL(k);
    uint32_t maske = 0;
    if (warn_regel_an(k, "diagnose.warn_fehler"))
        for (int n = 1; n < RR_F_ANZAHL; n++)
            if (ereignisse_zaehlen(k, d->f_ring, NDG_RING_FEHLER, (uint8_t)n, d->warn_f_h) > d->warn_f_anz) maske |= 1u << n;
    d->warn_fehler_maske = maske;
    // Dampfkessel: Bekommt er mit jedem Bezug kaltes Wasser, sieht das auch nach Dampf aus. Dann gilt nur der erste Hinweis
    const bool ventil = d->wasser.kalt >= WARN_VENTIL_BEZUEGE(k), leer = !ventil && d->wasser.verdampft_g >= WARN_NACH_ML(k);
    const bool bit_akt[NDW_ANZ] = {false, false, akt, neu_akt, maske != 0, ventil && warn_regel_an(k, "diagnose.warn_fuellventil"),
                                   leer && warn_regel_an(k, "diagnose.warn_nachfuellen"),
                                   d->zulauf.trocken >= NZL_BEZUEGE && warn_regel_an(k, "diagnose.warn_zulauf")};
    for (int i = NDW_NULL; i < NDW_ANZ; i++) {
        if (bit_akt[i] && !d->warn[i]) d->warn_seit_ms[i] = k->ms;
        d->warn[i] = bit_akt[i];
    }
    // Ton und Journal einmal je Warnung, gemerkt im NVS (kein Ton bei jedem Neustart); gelöscht wird nur mit gestellter Uhr
    for (int i = NDW_NULL; i < NDW_ANZ; i++) {
        if (i == NDW_FEHLER) continue;   // je Fehler für sich, siehe unten
        const uint8_t bit = (uint8_t)(1u << i);
        if (d->warn[i] && !(d->warn_gemeldet & bit)) {
            d->warn_gemeldet |= bit;
            merken(d, false);
            warn_melden(k, d, i);
            ton = true;
        } else if (!d->warn[i] && (d->warn_gemeldet & bit) && (uhr || i != NDW_NEU)) {
            d->warn_gemeldet &= (uint8_t)~bit;
            merken(d, false);
        }
    }
    const uint32_t neue = maske & ~d->warn_fehler_gemeldet;
    if (neue) {
        d->warn_fehler_gemeldet |= neue;
        merken(d, false);
        warn_melden(k, d, NDW_FEHLER);
        ton = true;
    }
    if (uhr && (d->warn_fehler_gemeldet & ~maske)) {
        d->warn_fehler_gemeldet &= maske;
        merken(d, false);
    }
    d->warn_init = true;
    if (ton) signal_geraete(k, NG_SIG_ERINNERUNG);
}

// ------------------------------------------------------------------ Bezug: Ergebnis ablegen
static void bezug_ablegen(n_kern_t *k, ndg_t *d, int64_t ms)
{
    memmove(&d->bezug[1], &d->bezug[0], sizeof d->bezug[0] * (NDG_BEZUEGE - 1));
    ndg_bezug_t *e = &d->bezug[0];
    memset(e, 0, sizeof *e);
    e->belegt = true;
    e->start_ms = d->b_start_wand;
    e->dauer_s = (double)(ms - d->b_start_ms) / 1000.0;
    e->wh = d->b_wh;
    e->netto_cg = d->w0_da ? d->netto : INT32_MIN;
    e->ziel_cg = d->ziel_cg;
    e->quelle = d->ziel_quelle;
    e->stopp = d->stop_gesendet;
    e->ziel_erreicht = d->ziel_gemeldet;
    e->ml10 = d->b_ml10;
    if (d->b_ml10) {
        d->gesamt_ml += d->b_ml10 / 10u;
        merken(d, false);
    }
    d->nach_bis_ms = d->w0_da ? ms + NDG_NACH_MS : 0;
    (void)k;
}

// ------------------------------------------------------------------ Messfahrt
static void fahrt_ende(n_kern_t *k, ndg_t *d, const char *grund)
{
    if (d->fahrt != FAHRT_LAEUFT) return;
    d->fahrt = FAHRT_FERTIG;
    n_kopieren(d->fahrt_ende, sizeof d->fahrt_ende, grund);
    // Ergebnis für die Speicherung
    int32_t t_start = INT32_MIN, t_max = INT32_MIN, t_ende = INT32_MIN, s_max = 0;
    for (uint16_t i = 0; i < d->probe_n; i++) {
        const ndg_probe_t *p = &d->probe[i];
        if (p->t_platine != RR_T_UNGUELTIG) {
            if (t_start == INT32_MIN) t_start = p->t_platine;
            if (p->t_platine > t_max) t_max = p->t_platine;
            t_ende = p->t_platine;
        }
        if (p->strom_ma != RR_U16_UNGUELTIG && p->strom_ma > s_max) s_max = p->strom_ma;
    }
    d->fahrt_da = true;
    d->fahrt_ms = k->ms;
    d->fahrt_dauer_s = (int32_t)(d->probe_n * (NDG_FAHRT_TAKT_MS / 1000));
    d->fahrt_t_start = t_start;
    d->fahrt_t_max = t_max;
    d->fahrt_t_ende = t_ende;
    d->fahrt_strom_max = s_max;
    n_kopieren(d->fahrt_grund, sizeof d->fahrt_grund, grund);
    merken(d, true);
    char t[160];
    if (t_start != INT32_MIN)
        snprintf(t, sizeof t, "Messfahrt Platinentemperatur beendet (%s): %.1f °C → höchstens %.1f °C, %d s", grund, t_start / 100.0,
                 t_max / 100.0, (int)d->fahrt_dauer_s);
    else
        snprintf(t, sizeof t, "Messfahrt Platinentemperatur beendet (%s): kein gültiger Messwert", grund);
    nk_journal(k, "regel", t);
}

static void fahrt_schritt(n_kern_t *k, ndg_t *d, const rr_status_t *s, int64_t ms)
{
    if (d->fahrt != FAHRT_WARTET && d->fahrt != FAHRT_LAEUFT) return;
    const bool heizt = s->zustand == RR_Z_FUELLEN || (s->zustand == RR_Z_AUFHEIZEN && !nk_kuehlt(k));
    if (d->fahrt == FAHRT_WARTET && heizt) {
        d->fahrt = FAHRT_LAEUFT;
        d->fahrt_aufheizen_gesehen = true;
    }
    if (ms < d->fahrt_naechste_ms) {
        // auch zwischen den Proben das Ende erkennen
    } else {
        d->fahrt_naechste_ms = ms + NDG_FAHRT_TAKT_MS;
        if (d->probe_n < NDG_FAHRT_MAX) {
            ndg_probe_t *p = &d->probe[d->probe_n++];
            p->t_platine = s->t_platine;
            p->strom_ma = s->strom_maschine_ma;
            p->zustand = s->zustand;
        }
    }
    if (d->fahrt == FAHRT_LAEUFT) {
        if (s->zustand == RR_Z_BEREIT) fahrt_ende(k, d, "bereit");
        else if (s->zustand == RR_Z_STANDBY || s->zustand == RR_Z_ECO || s->zustand == RR_Z_EINRICHTUNG) fahrt_ende(k, d, "standby");
        else if (s->zustand == RR_Z_FEHLER) fahrt_ende(k, d, "fehler");
        else if (d->probe_n >= NDG_FAHRT_MAX) fahrt_ende(k, d, "voll");
    }
}

static int fahrt_start(n_kern_t *k, ndg_t *d)
{
    if (d->fahrt == FAHRT_WARTET || d->fahrt == FAHRT_LAEUFT) return 409;
    if (!d->probe) d->probe = (ndg_probe_t *)calloc(NDG_FAHRT_MAX, sizeof(ndg_probe_t));
    if (!d->probe) return 503;
    d->probe_n = 0;
    d->fahrt = FAHRT_WARTET;
    d->fahrt_aufheizen_gesehen = false;
    d->fahrt_naechste_ms = 0;
    d->fahrt_wand = k->ms;
    d->fahrt_ende[0] = 0;
    nk_journal(k, "regel", "Messfahrt Platinentemperatur gestartet");
    const n_regel_t *r = k->rg;
    if (r && r->status_da) fahrt_schritt(k, d, &r->status, r->jetzt_ms);
    return 202;
}

// ------------------------------------------------------------------ STATUS (100 ms)
static void heiz_bewerten(n_kern_t *k, ndg_t *d, int h);

static void heizstrom(n_kern_t *k, ndg_t *d, const rr_status_t *s, int64_t ms)
{
    const bool ok = s->strom_maschine_ma != RR_U16_UNGUELTIG;
    for (int h = 0; h < 2; h++) {
        ndg_sprung_t *x = &d->sprung[h];
        const uint8_t bit = (uint8_t)(1u << (RR_A_SSR_KAFFEE + h));
        const bool an = (s->ausgaenge & bit) != 0, war = (d->aus_vor & bit) != 0;
        const uint8_t rest = (uint8_t)(s->ausgaenge & NDG_ALLE_AKTORIK & ~bit);
        if (an && !war && d->st_da && d->hist_n >= 4 && !x->laeuft) {
            x->laeuft = true;
            x->ab_ms = ms;
            x->vor_ma = (d->hist[1] + d->hist[2] + d->hist[3]) / 3;   // die drei Proben vor der jüngsten
            x->andere = rest;
            x->summe = 0;
            x->n = 0;
        } else if (x->laeuft) {
            if (!an || rest != x->andere) {
                x->laeuft = false;   // verworfen: SSR schon wieder aus oder ein anderer Verbraucher schaltet mit
            } else if (ms - x->ab_ms >= NDG_SPRUNG_VON_MS && ms - x->ab_ms <= NDG_SPRUNG_BIS_MS && ok) {
                x->summe += s->strom_maschine_ma;
                x->n++;
            } else if (ms - x->ab_ms > NDG_SPRUNG_BIS_MS) {
                if (x->n >= 3) {
                    const int32_t sprung = (int32_t)lround(x->summe / x->n) - x->vor_ma;
                    x->letzt = sprung;
                    if (x->mess_n == 0 || sprung < x->min) x->min = sprung;
                    if (x->mess_n == 0 || sprung > x->max) x->max = sprung;
                    x->mess_n++;
                    x->mess_summe += sprung;
                    heiz_bewerten(k, d, h);
                }
                x->laeuft = false;
            }
        }
    }
    // Verlauf der letzten Proben (neueste zuerst); ungültiger Wert löscht den Vorlauf
    if (ok) {
        memmove(&d->hist[1], &d->hist[0], sizeof d->hist[0] * 3);
        d->hist[0] = s->strom_maschine_ma;
        if (d->hist_n < 4) d->hist_n++;
    } else {
        d->hist_n = 0;
    }
}

static void waage_status(n_kern_t *k, ndg_t *d, const rr_status_t *s, int64_t ms, double dt_s)
{
    n_regel_t *r = k->rg;
    const bool bezug = s->zustand == RR_Z_BEZUG;
    if (bezug && !d->laeuft) {
        d->laeuft = true;
        d->b_start_ms = ms;
        d->b_start_wand = k->ms;
        d->b_wh = 0;
        d->w0_da = false;
        d->netto = 0;
        d->stop_gesendet = d->ziel_gemeldet = d->stop_abgelehnt = false;
        d->stop_job = 0;
        d->b_ml10 = 0;
        d->fl_n = 0;
        d->fluss_gs = NAN;
        d->nach_bis_ms = 0;
    } else if (!bezug && d->laeuft) {
        d->laeuft = false;
        bezug_ablegen(k, d, ms);
    }
    if (!bezug) {
        // nach dem Bezug: Nachtropfen noch eine Weile mitschreiben
        if (d->nach_bis_ms && ms < d->nach_bis_ms && d->w0_da && s->waage_cg != INT32_MIN && d->bezug[0].belegt) {
            d->netto = s->waage_cg - d->w0;
            d->bezug[0].netto_cg = d->netto;
        } else {
            d->nach_bis_ms = 0;
        }
        return;
    }
    // Energie: Strom × Nennspannung (Annahme, nicht gemessen)
    if (s->strom_maschine_ma != RR_U16_UNGUELTIG) d->b_wh += (s->strom_maschine_ma / 1000.0) * NDG_NENN_V * dt_s / 3600.0;
    if (s->bezug_ml10 > d->b_ml10) d->b_ml10 = s->bezug_ml10;
    if (s->waage_cg == INT32_MIN) return;
    if (!d->w0_da) {
        d->w0_da = true;
        d->w0 = s->waage_cg;
    }
    d->netto = s->waage_cg - d->w0;
    // g/s aus den letzten Proben
    if (d->fl_n == NDG_FLUSS_N) {
        memmove(&d->fl_ms[0], &d->fl_ms[1], sizeof d->fl_ms[0] * (NDG_FLUSS_N - 1));
        memmove(&d->fl_cg[0], &d->fl_cg[1], sizeof d->fl_cg[0] * (NDG_FLUSS_N - 1));
        d->fl_n--;
    }
    d->fl_ms[d->fl_n] = ms;
    d->fl_cg[d->fl_n] = d->netto;
    d->fl_n++;
    if (d->fl_n >= 5 && d->fl_ms[d->fl_n - 1] > d->fl_ms[0])
        d->fluss_gs = (d->fl_cg[d->fl_n - 1] - d->fl_cg[0]) / 100.0 / ((d->fl_ms[d->fl_n - 1] - d->fl_ms[0]) / 1000.0);
    if (d->ziel_cg <= 0) return;
    char t[160];
    if (!d->ziel_gemeldet && d->netto >= d->ziel_cg) {
        d->ziel_gemeldet = true;
        snprintf(t, sizeof t, "Zielgewicht erreicht: %.1f g von %.1f g", d->netto / 100.0, d->ziel_cg / 100.0);
        nk_journal(k, "bezug", t);
        signal_geraete(k, NG_SIG_ZIEL_ERREICHT);
    }
    if (d->stop_an && !d->stop_gesendet && !d->stop_abgelehnt && d->netto >= d->ziel_cg - d->vorlauf_cg && r) {
        const uint32_t job = n_regel_befehl(r, RR_B_BEZUG_STOP, 0, 0);
        if (job) {
            d->stop_gesendet = true;
            d->stop_job = job;
            snprintf(t, sizeof t, "Bezug bei Zielgewicht beendet: %.1f g von %.1f g, Vorlauf %.1f g", d->netto / 100.0, d->ziel_cg / 100.0,
                     d->vorlauf_cg / 100.0);
            nk_journal(k, "bezug", t);
        }
    }
}

static void energie_status(ndg_t *d, const rr_status_t *s, double dt_s);

// Was als Fehler zählt. Originalplatine: F21 heißt nur „noch nicht eingerichtet“, und ein Fühler ist erst defekt, wenn die Platine
// verriegelt (0,5 s). Kürzere Aussetzer verwirft sie selbst, sie stehen nur im Fehlerverlauf
static uint32_t zaehlbar(const n_kern_t *k, const rr_status_t *s)
{
    const uint32_t alle = s->fehler_aktiv | s->fehler_verriegelt;
    if (nrk_ersatz(k)) return alle;
    const uint32_t ntc = 1u << RR_F_NTC_KAFFEE | 1u << RR_F_NTC_DAMPF;
    return alle & ~(1u << RR_F_KEINE_KENNLINIE) & ~(ntc & ~s->fehler_verriegelt);
}

void ndg_status(void *ctx, const rr_status_t *s, int64_t ms)
{
    n_kern_t *k = (n_kern_t *)ctx;
    if (k) npl_status(k, s);
    if (k) nla_status(k, s);
    ndg_t *d = k ? k->dg : NULL;
    if (!d) return;
    const double dt_s = d->st_da && ms > d->st_ms ? (ms - d->st_ms > 500 ? 0.5 : (ms - d->st_ms) / 1000.0) : 0.0;
    if (d->st_da) {
        // Neustart des Regelrechners: Laufzeit springt zurück
        if (ntk_neustart(d->laufzeit_vor, s->laufzeit_ms)) {
            d->stm_boots++;
            d->ursache_offen = true;
            d->hallo_bei = d->hallo_vor;   // nach einem Update kommt die Antwort auf HALLO noch vor dem ersten STATUS
            d->ursache_ms = ms;
            merken(d, true);
            nk_journal(k, "regel", "Regelrechner hat neu gestartet");
        }
        const uint8_t vor = relais_bits(&(rr_status_t){.ausgaenge = d->aus_vor, .netz = d->netz_vor});
        const uint8_t jetzt = relais_bits(s);
        for (int i = 0; i < NDG_RELAIS; i++)
            if ((jetzt & (1u << i)) && !(vor & (1u << i))) {
                d->spiele[i]++;
                merken(d, false);
            }
        const uint32_t alle = zaehlbar(k, s), vorher = d->fehler_vor;
        for (int n = 1; n < RR_F_ANZAHL; n++)
            if ((alle & (1u << n)) && !(vorher & (1u << n))) {
                d->fehler[n]++;
                ereignis_ablegen(k, d->f_ring, NDG_RING_FEHLER, (uint8_t)n);
                // Ein flatternder Fehler drängt höchstens einmal je 10 min auf den Flash, gezählt wird im RAM weiter
                const bool neu = !d->fehler_eil_ms[n] || k->ms < d->fehler_eil_ms[n] || k->ms - d->fehler_eil_ms[n] >= 600000;
                if (neu) d->fehler_eil_ms[n] = k->ms;
                merken(d, neu);
            }
    } else if (s->laufzeit_ms < 60000u) {
        // Erster STATUS kurz nach dem Start des Regelrechners (beide Rechner schalten zusammen ein)
        d->stm_boots++;
        d->ursache_offen = true;
        d->hallo_bei = k->rg->hallo_da ? (k->rg->hallo_antworten > 0 ? k->rg->hallo_antworten - 1 : 0) : 0;
        d->ursache_ms = ms;
        merken(d, true);
    }
    // Leck (F14)
    const bool leck = (((s->fehler_aktiv | s->fehler_verriegelt) >> RR_F_LECK) & 1u) != 0;
    if (leck && !d->leck) {
        d->leck = true;
        d->leck_seit_ms = k->ms;
        nk_journal(k, "fehler", "LECK: Der Lecksensor meldet Wasser (F14). Netzstecker ziehen, Wasser suchen und die Ursache beheben.");
    } else if (!leck && d->leck) {
        d->leck = false;
        nk_journal(k, "fehler", "Leck: Der Lecksensor meldet nicht mehr Wasser (F14 gelöscht).");
    }
    energie_status(d, s, dt_s);
    heizstrom(k, d, s, ms);
    waage_status(k, d, s, ms, dt_s);
    fahrt_schritt(k, d, s, ms);
    nwa_status(&d->wasser, s, ms, nla_modell(k, 1), (float)WARN_VENTIL_KS(k));
    nzl_status(&d->zulauf, s, ms);
    if (d->zulauf.geaendert) {
        d->zulauf.geaendert = false;
        merken(d, true);
    }
    if (d->wasser.geaendert) {
        d->wasser.geaendert = false;
        merken(d, true);
    }
    d->st_da = true;
    d->aus_vor = s->ausgaenge;
    d->netz_vor = s->netz;
    d->fehler_vor = zaehlbar(k, s);
    d->hallo_vor = k->rg->hallo_antworten;
    d->laufzeit_vor = s->laufzeit_ms;
    d->st_ms = ms;
    d->zustand_vor = s->zustand;
}

// ------------------------------------------------------------------ Gesamtenergie (Matter)
// Wird in ndg_status aufgerufen, bevor d->zustand_vor und d->st_ms nachgeführt werden.
static void energie_status(ndg_t *d, const rr_status_t *s, double dt_s)
{
    const bool hr_zu = (s->netz & RR_N_HR_IST) != 0;
    if (s->strom_maschine_ma == RR_U16_UNGUELTIG) {
        d->leistung_mw = -1;                                       // Sensor ungültig: unbekannt, keine Energie dazu
    } else if (!hr_zu) {
        d->leistung_mw = 0;                                        // K6 offen: nichts fließt über die Maschine
    } else {
        d->leistung_mw = (int32_t)(s->strom_maschine_ma * NDG_NENN_V);   // mA × V = mW
        d->energie_mwh += d->leistung_mw * dt_s / 3600.0;
    }
    const double offen = d->energie_mwh - d->energie_gesichert_mwh;
    if (offen >= NDG_ENERGIE_SPEICHERN_MWH) merken(d, false);
    else if (s->zustand == RR_Z_STANDBY && d->zustand_vor != RR_Z_STANDBY && d->st_da && offen >= NDG_ENERGIE_STANDBY_MWH)
        merken(d, true);
}

// Für den Matter-Endpunkt „Energie“: Leistung in mW (INT64_MIN = unbekannt: kein frischer STATUS oder Sensor ungültig) und
// Gesamtenergie in mWh. false = es gibt keine Quelle (kein Regelrechner angebunden).
bool ndg_energie(const n_kern_t *k, int64_t *leistung_mw, int64_t *energie_mwh)
{
    const ndg_t *d = k ? k->dg : NULL;
    if (!d || !k->rg) return false;
    const int64_t alter = n_regel_status_alter(k->rg);
    const bool frisch = alter >= 0 && alter <= NRG_ENDE_STATUS_MS;
    *leistung_mw = frisch && d->st_da && d->leistung_mw >= 0 ? d->leistung_mw : INT64_MIN;
    *energie_mwh = (int64_t)d->energie_mwh;
    return true;
}

// ------------------------------------------------------------------ Takt des Kerns
static double liter_seit(const ndg_t *d, uint64_t ab) { return (double)(d->gesamt_ml - ab) / 1000.0; }

static bool liter_faellig(const n_kern_t *k, const ndg_t *d, const char *regel, uint64_t ab)
{
    const double grenze = nk_regel_zahl(k, regel, NAN);
    return !isnan(grenze) && grenze > 0 && liter_seit(d, ab) >= grenze;
}

void ndg_schritt(n_kern_t *k, int64_t ms)
{
    ndg_t *d = k->dg;
    n_regel_t *r = k->rg;
    if (!d || !r) return;
    (void)ms;
    warnungen(k, d);
    // Ziel und Regeln für den Bezug, solange keiner läuft (während des Bezugs gilt der Stand vom Beginn)
    if (!d->laeuft) {
        const nrz_rezept_t *rz = nrz_aktiv(k);
        d->ziel_cg = 0;
        d->ziel_quelle = 0;
        if (rz && rz->ausbeute) {
            d->ziel_cg = (int32_t)rz->ausbeute * 10;
            d->ziel_quelle = 1;
        } else {
            const double g = regel_g(k, "shot.ausbeute_g", NAN);
            if (!isnan(g)) {
                d->ziel_cg = (int32_t)lround(g * 100.0);
                d->ziel_quelle = 2;
            }
        }
        d->dosis_g = rz && rz->dosis ? rz->dosis / 10.0 : regel_g(k, "shot.dosis_doppelt_g", NAN);
        d->stop_an = regel_g(k, "shot.bei_ziel_beenden", 0) >= 0.5;
        d->vorlauf_cg = (int32_t)lround(regel_g(k, "shot.vorlauf_g", 0) * 100.0);
    }
    // Antwort auf BEZUG_STOP
    if (d->stop_job) {
        const nrg_job_t *j = n_regel_job(r, d->stop_job);
        if (!j) {
            d->stop_job = 0;
        } else if (j->stand == NRG_J_FERTIG) {
            if (j->ergebnis != RR_OK) {
                char t[120];
                snprintf(t, sizeof t, "Regelrechner lehnt den Stopp bei Zielgewicht ab: %s", n_regel_ergebnis_text(j->ergebnis));
                nk_journal(k, "bezug", t);
                d->stop_abgelehnt = true;   // nicht wiederholen
            }
            d->stop_job = 0;
        }
    }
    // Neustart des Regelrechners: Reset-Ursache aus dem nächsten HALLO_ANTWORT
    if (d->ursache_offen) {
        if (r->hallo_da && r->hallo_antworten > d->hallo_bei) {
            const uint8_t u = r->hallo.reset_ursache < 6 ? r->hallo.reset_ursache : 0;
            d->stm_ursache[u]++;
            // watchdog, unterspannung, unbekannt; „software“ ist bei der Originalplatine immer gewollt (Befehl oder Update)
            if (u == 0 || u == 3 || u == 5 || (u == 4 && nrk_ersatz(k))) ereignis_ablegen(k, d->neu_ring, NDG_RING_NEU, NDG_NEU_STM);
            d->letzte_ursache = u;
            d->letzte_ursache_da = true;
            d->ursache_offen = false;
            merken(d, true);
        } else if (d->st_ms && r->jetzt_ms - d->ursache_ms > 10000) {
            d->stm_ursache[0]++;
            ereignis_ablegen(k, d->neu_ring, NDG_RING_NEU, NDG_NEU_STM);
            d->letzte_ursache = 0;
            d->letzte_ursache_da = true;
            d->ursache_offen = false;
            merken(d, true);
        }
    }
    // Nullpunkt des Stromsensors: nur bei offenem Hauptrelais ist der Strom null
    if (r->roh_da && r->roh_ms != d->roh_gesehen) {
        d->roh_gesehen = r->roh_ms;
        const int32_t mv = r->roh.strom_mitte_mv;
        if (r->status_da && !(r->status.netz & RR_N_HR_SOLL) && mv > 0) {
            d->mitte_jetzt = mv;
            if (d->mitte_n == 0 || mv < d->mitte_min) d->mitte_min = mv;
            if (d->mitte_n == 0 || mv > d->mitte_max) d->mitte_max = mv;
            d->mitte_n++;
            if (d->mitte_erst_mv < 0) {
                d->mitte_erst_mv = mv;
                d->mitte_erst_ms = k->ms;
                merken(d, false);
            }
            d->mitte_letzt_mv = mv;
            if (d->mitte_gespeichert_mv < 0 || abs(mv - d->mitte_gespeichert_mv) >= 3) merken(d, false);
        }
    }
    // Pflege nach Litern und Erinnerung
    const bool lf = liter_faellig(k, d, "wartung.entkalken_liter", d->entkalken_ab_ml) ||
                    liter_faellig(k, d, "wartung.filter_liter", d->filter_ab_ml);
    const bool wf = k->w_meldung_ms != N_KEINE;
    if ((lf && !d->liter_faellig_vor) || (wf && !d->wartung_faellig_vor)) {
        if (lf && !d->liter_faellig_vor) nk_journal(k, "wartung", "Wartung nach Litern fällig");
        signal_geraete(k, NG_SIG_ERINNERUNG);
    }
    d->liter_faellig_vor = lf;
    d->wartung_faellig_vor = wf;
}

// Nach „erledigt“ (Absicht wartung_erledigt): Stand der Liter-Zählung zurücksetzen
void ndg_wartung_erledigt(n_kern_t *k, const char *art)
{
    ndg_t *d = k->dg;
    if (!d) return;
    if (strcmp(art, "entkalken") == 0) d->entkalken_ab_ml = d->gesamt_ml;
    else if (strcmp(art, "filter") == 0) d->filter_ab_ml = d->gesamt_ml;
    else return;
    merken(d, true);
}

// ------------------------------------------------------------------ Meldungen
void ndg_meldungen_json(n_kern_t *k, n_json_t *j, int rang)
{
    const ndg_t *d = k->dg;
    if (!d || !k->rg) return;
    if (rang == 0 && d->leck) {
        nj_obj(j);
        nj_ks(j, "id", "leck");
        nj_ks(j, "stufe", "stoerung");
        nj_ks(j, "text", "Wasser im Gerät: Der Lecksensor meldet Wasser (F14). Netzstecker ziehen, Wasser suchen, Ursache beheben.");
        nj_kms(j, "seit_ms", d->leck_seit_ms);
        nj_obj_ende(j);
    }
    if (rang == 1) {
        char t[400];
        for (int i = 0; i < NDW_ANZ; i++) {
            if (!d->warn[i]) continue;
            warn_text(k, d, i, t, sizeof t);
            nj_obj(j);
            nj_ks(j, "id", WARN_ID[i]);
            nj_ks(j, "stufe", "warnung");
            nj_ks(j, "text", t);
            nj_ki(j, "seit_ms", d->warn_seit_ms[i]);
            nj_obj_ende(j);
        }
    }
    if (rang == 2) {
        char t[200];
        t[0] = 0;
        if (liter_faellig(k, d, "wartung.entkalken_liter", d->entkalken_ab_ml))
            snprintf(t, sizeof t, "Entkalken fällig: %.0f Liter seit dem letzten Mal", liter_seit(d, d->entkalken_ab_ml));
        if (liter_faellig(k, d, "wartung.filter_liter", d->filter_ab_ml)) {
            char u[100];
            snprintf(u, sizeof u, "Wasserfilter fällig: %.0f Liter seit dem letzten Mal", liter_seit(d, d->filter_ab_ml));
            if (t[0]) n_anhaengen(t, sizeof t, ". ");
            n_anhaengen(t, sizeof t, u);
        }
        if (t[0]) {
            nj_obj(j);
            nj_ks(j, "id", "wartung_liter");
            nj_ks(j, "stufe", "hinweis");
            nj_ks(j, "text", t);
            nj_ki(j, "seit_ms", k->ms);
            nj_obj_ende(j);
        }
    }
}

bool ndg_leck(const n_kern_t *k) { return k->dg && k->dg->leck; }

// ------------------------------------------------------------------ JSON
static void kosten_json(const n_kern_t *k, n_json_t *j, double wh)
{
    const double preis = nk_regel_zahl(k, "energie.preis_ct_kwh", NAN);
    nj_key(j, "kosten_ct");
    if (isnan(preis)) nj_null(j);
    else nj_rund(j, wh / 1000.0 * preis, 2);
}

static void bezug_eintrag_json(const n_kern_t *k, n_json_t *j, const ndg_bezug_t *e);

// Block „waage“ im Zustand (regel.waage): Zielgewicht, Verhältnis, g/s, Stopp; zuletzt beendeter Bezug
void ndg_waage_json(n_kern_t *k, n_json_t *j)
{
    const ndg_t *d = k->dg;
    nj_obj(j);
    if (!d) {
        nj_obj_ende(j);
        return;
    }
    const n_regel_t *r = k->rg;
    const bool da = r && r->status_da && r->status.waage_cg != INT32_MIN;
    nj_kb(j, "da", da);
    nj_kb(j, "bezug", d->laeuft);
    nj_key(j, "netto_g");
    if (da && (d->laeuft ? d->w0_da : d->w0_da && d->nach_bis_ms)) nj_rund(j, d->netto / 100.0, 2);
    else nj_null(j);
    nj_key(j, "ziel_g");
    if (d->ziel_cg > 0) nj_rund(j, d->ziel_cg / 100.0, 2);
    else nj_null(j);
    nj_ks(j, "ziel_quelle", d->ziel_quelle == 1 ? "rezept" : d->ziel_quelle == 2 ? "regel" : NULL);
    nj_key(j, "dosis_g");
    if (isnan(d->dosis_g)) nj_null(j);
    else nj_rund(j, d->dosis_g, 1);
    nj_key(j, "verhaeltnis");   // Ausbeute zu Dosis (1 : x), live
    if (d->laeuft && d->w0_da && !isnan(d->dosis_g) && d->dosis_g > 0) nj_rund(j, d->netto / 100.0 / d->dosis_g, 2);
    else nj_null(j);
    nj_key(j, "ziel_verhaeltnis");
    if (d->ziel_cg > 0 && !isnan(d->dosis_g) && d->dosis_g > 0) nj_rund(j, d->ziel_cg / 100.0 / d->dosis_g, 2);
    else nj_null(j);
    nj_key(j, "fluss_gs");
    if (d->laeuft && !isnan(d->fluss_gs)) nj_rund(j, d->fluss_gs, 1);
    else nj_null(j);
    nj_kb(j, "beenden", d->stop_an);
    nj_key(j, "vorlauf_g");
    nj_rund(j, d->vorlauf_cg / 100.0, 2);
    nj_kb(j, "stopp_gesendet", d->laeuft && d->stop_gesendet);
    nj_kb(j, "stopp_abgelehnt", d->laeuft && d->stop_abgelehnt);
    nj_kb(j, "ziel_erreicht", d->laeuft && d->ziel_gemeldet);
    nj_key(j, "energie_wh");   // laufender Bezug: Strom × 230 V (Nennspannung), nicht gemessen
    if (d->laeuft) nj_rund(j, d->b_wh, 2);
    else nj_null(j);
    nj_key(j, "letzter");
    if (d->bezug[0].belegt) {
        bezug_eintrag_json(k, j, &d->bezug[0]);
    } else {
        nj_null(j);
    }
    nj_obj_ende(j);
}

static void bezug_eintrag_json(const n_kern_t *k, n_json_t *j, const ndg_bezug_t *e)
{
    nj_obj(j);
    nj_ki(j, "start_ms", e->start_ms);
    nj_key(j, "nr");   // Nummer des Bezugs im Kern (über die Startzeit zugeordnet), null = nicht (mehr) gefunden
    int nr = -1;
    for (int i = 0; i < NL_BEZUEGE; i++) {
        const nl_bezug_t *b = nl_bezug_nr(&k->l, i);
        if (!b) break;
        if (llabs(b->start_ms - e->start_ms) <= 5000) {
            nr = b->nr;
            break;
        }
    }
    if (nr >= 0) nj_int(j, nr);
    else nj_null(j);
    nj_key(j, "dauer_s");
    nj_rund(j, e->dauer_s, 1);
    nj_key(j, "energie_wh");
    nj_rund(j, e->wh, 2);
    kosten_json(k, j, e->wh);
    nj_key(j, "ml");
    if (e->ml10) nj_rund(j, e->ml10 / 10.0, 1);
    else nj_null(j);
    nj_key(j, "netto_g");
    if (e->netto_cg == INT32_MIN) nj_null(j);
    else nj_rund(j, e->netto_cg / 100.0, 2);
    nj_key(j, "ziel_g");
    if (e->ziel_cg > 0) nj_rund(j, e->ziel_cg / 100.0, 2);
    else nj_null(j);
    nj_ks(j, "ziel_quelle", e->quelle == 1 ? "rezept" : e->quelle == 2 ? "regel" : NULL);
    nj_kb(j, "stopp", e->stopp);
    nj_kb(j, "ziel_erreicht", e->ziel_erreicht);
    nj_obj_ende(j);
}

static void heiz_json(const n_kern_t *k, n_json_t *j, int h)
{
    const ndg_sprung_t *x = &k->dg->sprung[h];
    const nrg_einst_t *e = k->rg ? n_regel_einst(k->rg, h == 0 ? RR_E_I_HEIZ_K_MA : RR_E_I_HEIZ_D_MA) : NULL;
    const int32_t soll = e && e->gueltig ? e->wert : 0;
    nj_obj(j);
    nj_ki(j, "messungen", x->mess_n);
    nj_key(j, "soll_ma");
    if (soll > 0) nj_int(j, soll);
    else nj_null(j);
    nj_key(j, "letzt_ma");
    if (x->mess_n) nj_int(j, x->letzt);
    else nj_null(j);
    nj_key(j, "mittel_ma");
    if (x->mess_n) nj_rund(j, x->mess_summe / x->mess_n, 0);
    else nj_null(j);
    nj_key(j, "min_ma");
    if (x->mess_n) nj_int(j, x->min);
    else nj_null(j);
    nj_key(j, "max_ma");
    if (x->mess_n) nj_int(j, x->max);
    else nj_null(j);
    nj_key(j, "abweichung_prozent");   // jüngste Messung gegen die gelernte Einstellung
    if (x->mess_n && soll > 0) nj_rund(j, (x->letzt - soll) * 100.0 / soll, 1);
    else nj_null(j);
    nj_key(j, "abweichung_mittel_prozent");
    if (x->mess_n && soll > 0) nj_rund(j, (x->mess_summe / x->mess_n - soll) * 100.0 / soll, 1);
    else nj_null(j);
    nj_obj_ende(j);
}

static void pflege_json(const n_kern_t *k, n_json_t *j)
{
    const ndg_t *d = k->dg;
    const nrg_einst_t *fm = k->rg ? n_regel_einst(k->rg, RR_E_FLUSS_IMP_PRO_L) : NULL;
    nj_obj(j);
    nj_kb(j, "durchflussmesser", fm && fm->gueltig && fm->wert > 0);
    nj_key(j, "liter_gesamt");
    nj_rund(j, d->gesamt_ml / 1000.0, 1);
    static const struct {
        const char *art, *regel;
    } L[2] = {{"entkalken", "wartung.entkalken_liter"}, {"filter", "wartung.filter_liter"}};
    for (int i = 0; i < 2; i++) {
        const uint64_t ab = i == 0 ? d->entkalken_ab_ml : d->filter_ab_ml;
        const double g = nk_regel_zahl(k, L[i].regel, NAN);
        nj_key(j, L[i].art);
        nj_obj(j);
        nj_key(j, "seit_l");
        nj_rund(j, liter_seit(d, ab), 1);
        nj_key(j, "intervall_l");
        if (isnan(g)) nj_null(j);
        else nj_rund(j, g, 0);
        nj_kb(j, "faellig", liter_faellig(k, d, L[i].regel, ab));
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
}

static void fahrt_json(const n_kern_t *k, n_json_t *j)
{
    const ndg_t *d = k->dg;
    static const char *const ZUSTAND[] = {"aus", "wartet", "laeuft", "fertig"};
    nj_obj(j);
    nj_ks(j, "zustand", ZUSTAND[d->fahrt & 3]);
    nj_ki(j, "proben", d->probe_n);
    nj_ki(j, "takt_s", NDG_FAHRT_TAKT_MS / 1000);
    nj_ki(j, "maximal", NDG_FAHRT_MAX);
    nj_kb(j, "aufheizen_gesehen", d->fahrt_aufheizen_gesehen);
    if (d->fahrt != FAHRT_AUS && d->probe) {
        // Werte der laufenden oder jüngsten Fahrt aus den Proben
        int32_t t0 = INT32_MIN, tm = INT32_MIN, te = INT32_MIN, sm = 0;
        int idx_max = -1;
        for (uint16_t i = 0; i < d->probe_n; i++) {
            const ndg_probe_t *p = &d->probe[i];
            if (p->t_platine != RR_T_UNGUELTIG) {
                if (t0 == INT32_MIN) t0 = p->t_platine;
                if (p->t_platine > tm) {
                    tm = p->t_platine;
                    idx_max = i;
                }
                te = p->t_platine;
            }
            if (p->strom_ma != RR_U16_UNGUELTIG && p->strom_ma > sm) sm = p->strom_ma;
        }
        nj_key(j, "t_start");
        if (t0 == INT32_MIN) nj_null(j);
        else nj_rund(j, t0 / 100.0, 2);
        nj_key(j, "t_max");
        if (tm == INT32_MIN) nj_null(j);
        else nj_rund(j, tm / 100.0, 2);
        nj_key(j, "t_max_nach_s");
        if (idx_max < 0) nj_null(j);
        else nj_int(j, idx_max * (NDG_FAHRT_TAKT_MS / 1000));
        nj_key(j, "t_jetzt");
        if (te == INT32_MIN) nj_null(j);
        else nj_rund(j, te / 100.0, 2);
        nj_key(j, "anstieg_k");
        if (t0 == INT32_MIN) nj_null(j);
        else nj_rund(j, (tm - t0) / 100.0, 2);
        nj_key(j, "anstieg_k_min");   // über die ganze Fahrt, vom Start bis zum Höchstwert
        if (t0 == INT32_MIN || idx_max <= 0) nj_null(j);
        else nj_rund(j, (tm - t0) / 100.0 / (idx_max * (NDG_FAHRT_TAKT_MS / 60000.0)), 3);
        nj_key(j, "strom_max_ma");
        nj_int(j, sm);
        nj_ks(j, "ende", d->fahrt == FAHRT_FERTIG ? d->fahrt_ende : NULL);
        // Punkte, bei Bedarf ausgedünnt
        const unsigned schritt = (unsigned)((d->probe_n + NDG_FAHRT_AUSGABE - 1) / NDG_FAHRT_AUSGABE);
        nj_key(j, "punkte");
        nj_arr(j);
        for (unsigned i = 0; i < d->probe_n; i += schritt ? schritt : 1) {
            const ndg_probe_t *p = &d->probe[i];
            nj_arr(j);
            nj_int(j, (int64_t)i * (NDG_FAHRT_TAKT_MS / 1000));
            if (p->t_platine == RR_T_UNGUELTIG) nj_null(j);
            else nj_rund(j, p->t_platine / 100.0, 2);
            if (p->strom_ma == RR_U16_UNGUELTIG) nj_null(j);
            else nj_int(j, p->strom_ma);
            nj_int(j, p->zustand);
            nj_arr_ende(j);
        }
        nj_arr_ende(j);
    }
    nj_key(j, "letzte");   // gespeichertes Ergebnis der letzten abgeschlossenen Fahrt
    if (d->fahrt_da) {
        nj_obj(j);
        nj_ki(j, "ms", d->fahrt_ms);
        nj_ki(j, "dauer_s", d->fahrt_dauer_s);
        nj_key(j, "t_start");
        if (d->fahrt_t_start == INT32_MIN) nj_null(j);
        else nj_rund(j, d->fahrt_t_start / 100.0, 2);
        nj_key(j, "t_max");
        if (d->fahrt_t_max == INT32_MIN) nj_null(j);
        else nj_rund(j, d->fahrt_t_max / 100.0, 2);
        nj_key(j, "t_ende");
        if (d->fahrt_t_ende == INT32_MIN) nj_null(j);
        else nj_rund(j, d->fahrt_t_ende / 100.0, 2);
        nj_ki(j, "strom_max_ma", d->fahrt_strom_max);
        nj_ks(j, "ende", d->fahrt_grund);
        nj_obj_ende(j);
    } else {
        nj_null(j);
    }
    nj_obj_ende(j);
}

static void diagnose_json(n_kern_t *k, n_json_t *j)
{
    const ndg_t *d = k->dg;
    const n_regel_t *r = k->rg;
    nj_obj(j);
    nj_key(j, "warnungen");   // aktive Warnungen, dieselben wie unter meldungen (Stufe „warnung“)
    nj_arr(j);
    for (int i = 0; i < NDW_ANZ; i++) {
        if (!d->warn[i]) continue;
        char t[400];
        warn_text(k, d, i, t, sizeof t);
        nj_obj(j);
        nj_ks(j, "id", WARN_ID[i]);
        nj_ks(j, "text", t);
        nj_ki(j, "seit_ms", d->warn_seit_ms[i]);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_key(j, "schaltspiele");
    nj_obj(j);
    for (int i = 0; i < NDG_RELAIS; i++) nj_ki(j, RELAIS_NAME[i], d->spiele[i]);
    // Lebensdauer des Relais G5RL: in den Projektquellen steht keine Zahl
    nj_kn(j, "lebensdauer");
    nj_ks(j, "hinweis", "Zählt Einschaltflanken seit dem ersten Start mit dieser Version. Eine Lebensdauerzahl der Relais steht nicht in den Projektquellen.");
    nj_obj_ende(j);
    nj_key(j, "heizleistung");
    nj_obj(j);
    nj_key(j, "kaffee");
    heiz_json(k, j, 0);
    nj_key(j, "dampf");
    heiz_json(k, j, 1);
    nj_ks(j, "verfahren", "Strom 1,0 bis 1,4 s nach dem Einschalten des SSR gegen den Strom davor; nur Einschaltphasen von mindestens 1,4 s, "
                          "ohne Schalten anderer Ausgänge. Soll = gelernter Heizstrom (Einrichtung).");
    nj_obj_ende(j);
    nj_key(j, "nullpunkt");
    nj_obj(j);
    nj_key(j, "aktuell_mv");
    if (d->mitte_n) nj_int(j, d->mitte_jetzt);
    else nj_null(j);
    nj_key(j, "min_mv");
    if (d->mitte_n) nj_int(j, d->mitte_min);
    else nj_null(j);
    nj_key(j, "max_mv");
    if (d->mitte_n) nj_int(j, d->mitte_max);
    else nj_null(j);
    nj_ki(j, "proben", d->mitte_n);
    nj_key(j, "erst_mv");
    if (d->mitte_erst_mv >= 0) nj_int(j, d->mitte_erst_mv);
    else nj_null(j);
    nj_kms(j, "erst_ms", d->mitte_erst_ms);
    nj_key(j, "letzt_mv");
    if (d->mitte_letzt_mv >= 0) nj_int(j, d->mitte_letzt_mv);
    else nj_null(j);
    nj_key(j, "drift_mv");   // letzter gemessener Wert gegen den ersten, beide bei offenem Hauptrelais
    if (d->mitte_erst_mv >= 0 && d->mitte_letzt_mv >= 0) nj_int(j, d->mitte_letzt_mv - d->mitte_erst_mv);
    else nj_null(j);
    nj_key(j, "soll_mv");   // laut Protokollbeschreibung 0,6 × V5 / 2
    if (r && r->status_da && r->status.v5_mv) nj_rund(j, 0.6 * r->status.v5_mv / 2.0, 0);
    else nj_null(j);
    nj_obj_ende(j);
    nj_key(j, "dampfwasser");   // geschätzt aus der Wärmebilanz (n_wasser.c), 1 K/min = 1/60 K/s
    nj_obj(j);
    const nwa_t *w = &d->wasser;
    nj_ki(j, "verdampft_ml", lroundf(w->verdampft_g));
    nj_ki(j, "groesste_ml", lroundf(w->groesste_g));
    nj_key(j, "laengste_fuellung_s");
    nj_rund(j, (double)w->laengste_s, 1);
    nj_ki(j, "bezuege_kalt", w->kalt);
    nj_key(j, "bezug_k_min");
    nj_rund(j, (double)w->bezug_ks * 60, 1);
    nj_key(j, "fuellung_k_min");
    nj_rund(j, (double)w->fuellung_ks * 60, 1);
    nj_obj_ende(j);
    nj_key(j, "neustarts");
    nj_obj(j);
    nj_ki(j, "s3_starts", d->s3_starts);
    nj_ki(j, "s3_unerwartet", d->s3_unerwartet);
    nj_ki(j, "stm32_beobachtet", d->stm_boots);
    nj_ks(j, "stm32_letzte_ursache", d->letzte_ursache_da ? URSACHE_NAME[d->letzte_ursache] : NULL);
    nj_key(j, "stm32_aktuelle_ursache");   // Ursache des laufenden Starts laut HALLO_ANTWORT
    if (r && r->hallo_da) nj_str(j, URSACHE_NAME[r->hallo.reset_ursache < 6 ? r->hallo.reset_ursache : 0]);
    else nj_null(j);
    nj_key(j, "stm32_ursachen");
    nj_obj(j);
    for (int i = 1; i < 6; i++) nj_ki(j, URSACHE_NAME[i], d->stm_ursache[i]);
    nj_ki(j, URSACHE_NAME[0], d->stm_ursache[0]);
    nj_obj_ende(j);
    nj_obj_ende(j);
    nj_key(j, "fehler");
    nj_arr(j);
    for (int n = 1; n < RR_F_ANZAHL; n++) {
        if (!d->fehler[n]) continue;
        nj_obj(j);
        nj_ki(j, "nr", n);
        nj_ks(j, "text", rr_fehler_text(n));
        nj_ki(j, "anzahl", d->fehler[n]);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_key(j, "pflege");
    pflege_json(k, j);
    nj_key(j, "messfahrt");
    fahrt_json(k, j);
    nj_key(j, "energie");
    nj_obj(j);
    nj_ks(j, "leistung_aus", "Gesamtstrom × 230 V (Nennspannung, Netzspannung wird nicht gemessen)");
    nj_ki(j, "nennspannung_v", (int64_t)NDG_NENN_V);
    nj_obj_ende(j);
    nj_obj_ende(j);
}

// Pfade unter /api/v1/regel/: diagnose, diagnose/messfahrt, waage, bezug_plus. -1 = nicht zuständig
int ndg_api(n_kern_t *k, const char *p, bool get, bool post, const cJSON *b, n_json_t *aus)
{
    ndg_t *d = k->dg;
    if (!d) return -1;
    if (get && strcmp(p, "diagnose") == 0) {
        diagnose_json(k, aus);
        return 200;
    }
    if (get && strcmp(p, "waage") == 0) {
        ndg_waage_json(k, aus);
        return 200;
    }
    if (get && strcmp(p, "bezug_plus") == 0) {
        nj_obj(aus);
        nj_key(aus, "bezuege");
        nj_arr(aus);
        for (int i = 0; i < NDG_BEZUEGE; i++)
            if (d->bezug[i].belegt) bezug_eintrag_json(k, aus, &d->bezug[i]);
        nj_arr_ende(aus);
        nj_ks(aus, "hinweis", "Energie = Gesamtstrom × 230 V (Nennspannung) über die Dauer des Bezugs, seit dem Neustart von N");
        nj_obj_ende(aus);
        return 200;
    }
    if (post && strcmp(p, "diagnose/messfahrt") == 0) {
        const cJSON *a = cJSON_IsObject(b) ? cJSON_GetObjectItemCaseSensitive(b, "aktion") : NULL;
        const char *akt = cJSON_IsString(a) ? a->valuestring : "";
        int st = 400;
        const char *fehler = "aktion: start, stopp oder verwerfen";
        if (strcmp(akt, "start") == 0) {
            st = fahrt_start(k, d);
            fehler = st == 409 ? "Eine Messfahrt läuft schon" : "Kein Speicher für die Messfahrt";
        } else if (strcmp(akt, "stopp") == 0) {
            if (d->fahrt == FAHRT_LAEUFT) {
                fahrt_ende(k, d, "manuell");
                st = 202;
            } else if (d->fahrt == FAHRT_WARTET) {
                d->fahrt = FAHRT_AUS;
                st = 202;
            } else {
                st = 409;
                fehler = "Keine Messfahrt aktiv";
            }
        } else if (strcmp(akt, "verwerfen") == 0) {
            if (d->fahrt == FAHRT_WARTET || d->fahrt == FAHRT_LAEUFT) {
                st = 409;
                fehler = "Messfahrt läuft: erst beenden";
            } else {
                d->fahrt = FAHRT_AUS;
                d->probe_n = 0;
                st = 202;
            }
        }
        nj_obj(aus);
        if (st == 202) {
            nj_kb(aus, "ok", true);
        } else {
            nj_kb(aus, "ok", false);
            nj_ks(aus, "fehler", fehler);
        }
        nj_obj_ende(aus);
        return st == 202 ? 200 : st;
    }
    return -1;
}
