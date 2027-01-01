// Host-Test: Diagnose, Bezug mit Waage, Energie je Bezug, Pflege nach Litern, Leck und Messfahrt (n_diag.c) gegen einen
// simulierten STM32. Gleicher Aufbau wie regel_kern_test.c. Aufruf: diag_test <protokoll.json>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "n_geraete.h"
#include "n_intern.h"
#include "n_waage_kern.h"
#include "n_wasser.h"
#include "../../original/test/bezug_messung.h"

static int fehler, pruefungen;
#define PRUEFE(x)                                                                     \
    do {                                                                              \
        pruefungen++;                                                                 \
        if (!(x)) {                                                                   \
            fehler++;                                                                 \
            printf("FEHLER %s:%d: %s\n", __FILE__, __LINE__, #x);                     \
        }                                                                             \
    } while (0)

static char *datei(const char *pfad)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *p = calloc((size_t)n + 1, 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    return p;
}

// ---------------------------------------------------------------- simulierter STM32
static n_regel_t R;
static n_kern_t *K;
static int64_t g_mono, g_wand;       // beide laufen gleich schnell
static rr_empfang_t g_emp;
static int32_t g_einst[RR_E_ANZAHL];
static rr_status_t g_st;
static bool g_lebt = true;
static int g_befehle[64], g_n_befehle;
static int g_einst_schreiben;
static int g_status_alle_ms = 100;
static int64_t g_laufzeit_abzug;
static int g_stopp_antwort;          // auf BEZUG_STOP: 0 = nur bestätigen, 1 = Bezug beenden, 2 = ablehnen, 3 = schweigen
static bool g_dampf_aus;              // wie die Originalplatine: Dampfkessel aus, Soll 0 im STATUS
static const char *g_vertrag;
static char g_gespeichert[16384];
static int g_gespeichert_n;          // Zahl der Schreibaufrufe der Einstellungen

static void vom_stm(uint8_t typ, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    size_t l = rr_rahmen_bauen(typ, 0, nutz, n, b);
    n_regel_rein(&R, b, l, g_mono);
}

static void antwort(uint8_t typ, uint8_t folge, uint8_t erg)
{
    rr_antwort_t a = {typ, folge, erg};
    uint8_t n[8];
    vom_stm(RR_ANTWORT, n, rr_pack_antwort(&a, n));
}

static void einst_antwort(uint16_t k, uint8_t erg)
{
    const rr_einst_info_t *i = rr_einst_info(k);
    rr_einst_wert_t w = {k, g_einst[k], i->min, i->max, erg};
    uint8_t n[32];
    vom_stm(RR_EINST, n, rr_pack_einst_wert(&w, n));
}

static void stm_status(void)
{
    rr_status_t s = g_st;
    s.laufzeit_ms = (uint32_t)(g_mono - g_laufzeit_abzug);
    s.flags = RR_FL_VERBINDUNG | RR_FL_KENNLINIE | RR_FL_SELBSTTEST_OK;
    s.soll_kaffee = (int16_t)g_einst[RR_E_SOLL_KAFFEE];
    s.soll_dampf = g_dampf_aus ? 0 : (int16_t)g_einst[RR_E_SOLL_DAMPF];
    uint8_t n[RR_NUTZ_MAX];
    vom_stm(RR_STATUS, n, rr_pack_status(&s, n));
}

static void stm_verarbeiten(const uint8_t typ, const uint8_t folge, const uint8_t *nutz, size_t n)
{
    if (!g_lebt) return;
    if (typ == RR_HALLO) {
        antwort(RR_HALLO, folge, RR_OK);
        rr_hallo_antwort_t h = {.fw_version = 0x0100, .bild_crc = 0x12345678, .reset_ursache = 1, .einst_version = 1, .protokoll = RR_VERSION};
        uint8_t b[32];
        vom_stm(RR_HALLO_ANTWORT, b, rr_pack_hallo_antwort(&h, b));
    } else if (typ == RR_EINST_LESEN) {
        uint16_t k;
        rr_unpack_einst_lesen(nutz, n, &k);
        einst_antwort(k, RR_OK);
    } else if (typ == RR_EINST_SCHREIBEN) {
        uint16_t k;
        int32_t w;
        rr_unpack_einst_schreiben(nutz, n, &k, &w);
        g_einst_schreiben++;
        const rr_einst_info_t *i = rr_einst_info(k);
        if (w < i->min || w > i->max) {
            einst_antwort(k, RR_GRENZE);
        } else {
            g_einst[k] = w;
            einst_antwort(k, RR_OK);
        }
    } else if (typ == RR_BEFEHL) {
        uint8_t b;
        int32_t a;
        rr_unpack_befehl(nutz, n, &b, &a);
        if (g_n_befehle < 64) g_befehle[g_n_befehle++] = b;
        uint8_t erg = RR_OK;
        if (b == RR_B_EIN) {
            if (g_st.zustand == RR_Z_STANDBY || g_st.zustand == RR_Z_ECO) g_st.zustand = RR_Z_AUFHEIZEN;
            else erg = RR_FALSCHER_ZUSTAND;
        } else if (b == RR_B_STANDBY) {
            g_st.zustand = RR_Z_STANDBY;
            g_st.stell_kaffee = g_st.stell_dampf = 0;
        }
        if (b == RR_B_BEZUG_STOP && g_stopp_antwort == 3) return;
        if (b == RR_B_BEZUG_STOP && g_stopp_antwort == 2) erg = RR_FALSCHER_ZUSTAND;
        if (b == RR_B_BEZUG_STOP && g_stopp_antwort == 1) {   // wie die Hauptplatine: gleich aus, der Hebel ist noch oben
            g_st.zustand = RR_Z_BEREIT;
            g_st.ausgaenge &= (uint16_t) ~(1u << RR_A_PUMPE);
        }
        antwort(RR_BEFEHL, folge, erg);
    }
}

static uint8_t g_stm_aus[RR_LEITUNG_MAX * 4];
static void senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    for (size_t i = 0; i < n; i++)
        if (rr_empfang_byte(&g_emp, d[i])) {
            uint8_t typ = g_emp.typ, folge = g_emp.folge, nutz[RR_NUTZ_MAX];
            size_t nn = g_emp.nutz_n;
            memcpy(nutz, g_emp.nutz, nn);
            stm_verarbeiten(typ, folge, nutz, nn);
        }
    (void)g_stm_aus;
}

// Zeit weiter: alle 10 ms Regel-Takt, alle 100 ms STATUS, alle 200 ms Kern
static void tick(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        g_mono += 10;
        g_wand += 10;
        if (g_lebt && g_mono % g_status_alle_ms == 0) stm_status();
        n_regel_schritt(&R, g_mono);
        if (g_mono % 200 == 0) n_kern_schritt(K, g_wand);
    }
}

// ---------------------------------------------------------------- Zugriff auf den Zustand
static cJSON *zustand(void)
{
    return cJSON_Parse(n_kern_zustand_web(K));
}

static const cJSON *wert_obj(const cJSON *z, const char *id)
{
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "werte"), id), "wert");
}

static bool wert_ist_null(const char *id)
{
    cJSON *z = zustand();
    bool b = cJSON_IsNull(wert_obj(z, id));
    cJSON_Delete(z);
    return b;
}

static double wert_zahl(const char *id)
{
    cJSON *z = zustand();
    const cJSON *w = wert_obj(z, id);
    double v = cJSON_IsNumber(w) ? w->valuedouble : cJSON_IsBool(w) ? (cJSON_IsTrue(w) ? 1 : 0) : NAN;
    cJSON_Delete(z);
    return v;
}

// REST über den Kern. Gibt den Status, aus dem Text kommt ein geparstes JSON (vom Aufrufer freizugeben)
static int rest(const char *methode, const char *pfad, const char *koerper, cJSON **aus)
{
    n_json_t j;
    nj_init(&j, 1024);
    int s = n_kern_api(K, methode, pfad, NULL, koerper, koerper ? strlen(koerper) : 0, "web", &j);
    *aus = cJSON_Parse(j.p);
    nj_frei(&j);
    return s;
}

// Auftrag zu Ende bringen: Zeit laufen lassen, dann Ergebnis holen
static int absicht(const char *art, const char *wert_json)
{
    char b[128];
    if (wert_json) snprintf(b, sizeof b, "{\"art\":\"%s\",\"wert\":%s}", art, wert_json);
    else snprintf(b, sizeof b, "{\"art\":\"%s\"}", art);
    cJSON *a;
    int s = rest("POST", "/api/v1/absicht", b, &a);
    if (s != 202) printf("  absicht %s: Status %d\n", art, s);
    cJSON_Delete(a);
    return s;
}

// ---------------------------------------------------------------- Hilfen
static void speichern_cb(void *ctx, const char *json)
{
    (void)ctx;
    g_gespeichert_n++;
    snprintf(g_gespeichert, sizeof g_gespeichert, "%s", json);
}

// Wert in einem JSON-Pfad „a.b.c“ (Zahl oder Bool), NAN = nicht da
static const cJSON *pfad(const cJSON *j, const char *p)
{
    char t[96];
    snprintf(t, sizeof t, "%s", p);
    for (char *s = strtok(t, "."); s && j; s = strtok(NULL, ".")) j = cJSON_GetObjectItemCaseSensitive(j, s);
    return j;
}
static double jz(const cJSON *j, const char *p)
{
    const cJSON *x = pfad(j, p);
    return cJSON_IsNumber(x) ? x->valuedouble : cJSON_IsBool(x) ? (cJSON_IsTrue(x) ? 1 : 0) : NAN;
}
static bool js(const cJSON *j, const char *p, const char *erw)
{
    const cJSON *x = pfad(j, p);
    return cJSON_IsString(x) && strcmp(x->valuestring, erw) == 0;
}
static cJSON *hole(const char *url)
{
    cJSON *a = NULL;
    int s = rest("GET", url, NULL, &a);
    if (s != 200) printf("  GET %s: Status %d\n", url, s);
    return a;
}
static bool meldung_da(const char *id)
{
    cJSON *z = zustand();
    const cJSON *m, *l = cJSON_GetObjectItemCaseSensitive(z, "meldungen");
    bool da = false;
    cJSON_ArrayForEach(m, l)
    {
        const cJSON *i = cJSON_GetObjectItemCaseSensitive(m, "id");
        if (cJSON_IsString(i) && strcmp(i->valuestring, id) == 0) da = true;
    }
    cJSON_Delete(z);
    return da;
}
static int befehle_zaehlen(int b)
{
    int n = 0;
    for (int i = 0; i < g_n_befehle; i++) n += g_befehle[i] == b;
    return n;
}
static void regel_setzen(const char *id, const char *wert)
{
    char b[160];
    snprintf(b, sizeof b, "{\"%s\": %s}", id, wert);
    cJSON *a;
    int s = rest("PUT", "/api/v1/regeln", b, &a);
    if (s != 200) printf("  Regel %s=%s: Status %d\n", id, wert, s);
    cJSON_Delete(a);
}

// ---------------------------------------------------------------- Tests
static void test_schaltspiele(void)
{
    g_st.zustand = RR_Z_BEREIT;
    tick(600);
    for (int i = 0; i < 3; i++) {
        g_st.ausgaenge |= 1u << RR_A_PUMPE;
        tick(300);
        g_st.ausgaenge &= (uint8_t)~(1u << RR_A_PUMPE);
        tick(300);
    }
    g_st.ausgaenge |= 1u << RR_A_FUELLVENTIL;   // K2 einmal
    tick(300);
    g_st.ausgaenge &= (uint8_t)~(1u << RR_A_FUELLVENTIL);
    g_st.ausgaenge |= 1u << RR_A_FESTWASSER;    // K3 zweimal (ein Relais, zwei Namen)
    tick(300);
    g_st.ausgaenge &= (uint8_t)~(1u << RR_A_FESTWASSER);
    tick(300);
    g_st.ausgaenge |= 1u << RR_A_TANKVENTIL;
    tick(300);
    g_st.ausgaenge = 0;
    g_st.netz = RR_N_SCHALTER | RR_N_HR_SOLL | RR_N_HR_IST | RR_N_LASTEN_FREI;   // K6 an
    tick(300);
    g_st.netz = RR_N_SCHALTER;
    tick(300);
    g_st.netz |= RR_N_HR_SOLL;
    tick(300);
    cJSON *a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "schaltspiele.pumpe_k1") == 3);
    PRUEFE(jz(a, "schaltspiele.fuellventil_k2") == 1);
    PRUEFE(jz(a, "schaltspiele.einlass_k3") == 2);
    PRUEFE(jz(a, "schaltspiele.hauptrelais_k6") == 2);
    PRUEFE(pfad(a, "schaltspiele.lebensdauer") && cJSON_IsNull(pfad(a, "schaltspiele.lebensdauer")));
    cJSON_Delete(a);
    g_st.netz = RR_N_SCHALTER;
    tick(300);
}

static void test_leck_fehler(void)
{
    g_st.leck = RR_S_TROCKEN;
    tick(400);
    PRUEFE(wert_zahl("maschine.leck") == 0);
    PRUEFE(!meldung_da("leck"));
    g_st.leck = RR_S_NASS;
    g_st.fehler_aktiv = 1u << RR_F_LECK;
    tick(600);
    PRUEFE(wert_zahl("maschine.leck") == 1);
    PRUEFE(meldung_da("leck"));
    int32_t z;
    bool b = false;
    PRUEFE(n_kern_matter_wert(K, 8, &z, &b) && b);   // Endpunkt 8: Wassermelder, wahr = Wasser
    PRUEFE(n_kern_matter_anlegen(K, 8));
    g_st.leck = RR_S_TROCKEN;
    g_st.fehler_aktiv = 0;
    tick(600);
    PRUEFE(wert_zahl("maschine.leck") == 0);
    PRUEFE(!meldung_da("leck"));
    PRUEFE(n_kern_matter_wert(K, 8, &z, &b) && !b);
    g_st.leck = RR_S_NASS;
    g_st.fehler_aktiv = 1u << RR_F_LECK;
    tick(300);
    g_st.fehler_aktiv = 0;
    g_st.leck = RR_S_TROCKEN;
    tick(300);
    g_st.leck = RR_S_AUS;   // Sensor aus: unbekannt
    tick(400);
    PRUEFE(wert_ist_null("maschine.leck"));
    PRUEFE(!(n_kern_matter_wert(K, 8, &z, &b)));
    cJSON *a = hole("/api/v1/regel/diagnose");
    bool f14 = false;
    const cJSON *e;
    cJSON_ArrayForEach(e, pfad(a, "fehler")) if (jz(e, "nr") == RR_F_LECK) f14 = jz(e, "anzahl") == 2;
    PRUEFE(f14);
    cJSON_Delete(a);
}

static void test_heizstrom(void)
{
    g_st.strom_maschine_ma = 1000;
    tick(1000);
    g_st.ausgaenge |= 1u << RR_A_SSR_KAFFEE;
    g_st.strom_maschine_ma = 5100;
    tick(2500);
    g_st.ausgaenge = 0;
    g_st.strom_maschine_ma = 1000;
    tick(1000);
    cJSON *a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "heizleistung.kaffee.messungen") == 1);
    PRUEFE(jz(a, "heizleistung.kaffee.letzt_ma") == 4100);
    PRUEFE(jz(a, "heizleistung.kaffee.soll_ma") == 4000);
    PRUEFE(fabs(jz(a, "heizleistung.kaffee.abweichung_prozent") - 2.5) < 0.01);
    PRUEFE(isnan(jz(a, "heizleistung.dampf.letzt_ma")));
    cJSON_Delete(a);
    // kurzer Impuls (unter 1,4 s) und gleichzeitiges Schalten der Pumpe zählen nicht
    g_st.ausgaenge |= 1u << RR_A_SSR_DAMPF;
    g_st.strom_maschine_ma = 5000;
    tick(700);
    g_st.ausgaenge = 0;
    tick(500);
    g_st.ausgaenge |= (1u << RR_A_SSR_DAMPF);
    tick(500);
    g_st.ausgaenge |= 1u << RR_A_PUMPE;
    tick(1500);
    g_st.ausgaenge = 0;
    g_st.strom_maschine_ma = 1000;
    tick(600);
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "heizleistung.dampf.messungen") == 0);
    cJSON_Delete(a);
    // Leistung aus dem Strom: Herkunft „abgeleitet“, Wert = Strom × 230 V
    g_st.strom_maschine_ma = 2000;
    tick(600);
    PRUEFE(fabs(wert_zahl("netz.leistung_w") - 460.0) < 0.5);
    g_st.strom_maschine_ma = 1000;
    tick(400);
}

static void hebel(bool auf)
{
    if (auf) {
        g_st.eingaenge |= (uint16_t)(1u << RR_I_HEBEL);
        g_st.ausgaenge |= (uint16_t)(1u << RR_A_PUMPE);
        g_st.zustand = RR_Z_BEZUG;
    } else {
        g_st.eingaenge &= (uint16_t) ~(1u << RR_I_HEBEL);
        g_st.ausgaenge &= (uint16_t) ~(1u << RR_A_PUMPE);
        g_st.zustand = RR_Z_BEREIT;
    }
}

static void test_waage_bezug(void)
{
    regel_setzen("shot.ausbeute_g", "36");
    regel_setzen("shot.dosis_doppelt_g", "18");
    regel_setzen("shot.ende_art", "\"gewicht\"");
    g_st.waage_cg = 15000;   // Becher auf der Waage, nicht tariert
    g_st.strom_maschine_ma = 5000;
    hebel(false);
    tick(1500);
    cJSON *w = hole("/api/v1/regel/waage");
    PRUEFE(jz(w, "ziel_g") == 36 && js(w, "ziel_quelle", "regel") && jz(w, "beenden") == 1 && jz(w, "dosis_g") == 18);
    PRUEFE(jz(w, "ziel_verhaeltnis") == 2);
    cJSON_Delete(w);
    int stop0 = befehle_zaehlen(RR_B_BEZUG_STOP);
    hebel(true);
    g_st.bezug_ml10 = 0;
    int i;
    for (i = 0; i < 20; i++) {   // 20 × 1 g = 20 g: noch kein Stopp
        g_st.waage_cg += 100;
        g_st.bezug_ml10 += 1000;
        tick(100);
    }
    w = hole("/api/v1/regel/waage");
    PRUEFE(jz(w, "bezug") == 1);
    PRUEFE(fabs(jz(w, "netto_g") - 20.0) < 1.5);
    PRUEFE(fabs(jz(w, "fluss_gs") - 10.0) < 1.0);
    PRUEFE(fabs(jz(w, "verhaeltnis") - 20.0 / 18.0) < 0.1);
    PRUEFE(jz(w, "stopp_gesendet") == 0 && jz(w, "ziel_erreicht") == 0);
    cJSON_Delete(w);
    PRUEFE(befehle_zaehlen(RR_B_BEZUG_STOP) == stop0);
    for (; i < 40; i++) {
        g_st.waage_cg += 100;
        g_st.bezug_ml10 += 1000;
        tick(100);
    }
    PRUEFE(befehle_zaehlen(RR_B_BEZUG_STOP) == stop0 + 1);   // so viel vor 36 g, wie noch nachläuft, nur einmal
    w = hole("/api/v1/regel/waage");
    PRUEFE(jz(w, "stopp_gesendet") == 1 && jz(w, "ziel_erreicht") == 1);   // Becher läuft im Test weiter bis über 36 g
    cJSON_Delete(w);
    tick(300);             // nach dem Stopp steht der Hebel noch oben
    hebel(false);
    g_st.waage_cg += 80;   // Nachtropfen
    tick(1500);
    cJSON *b = hole("/api/v1/regel/bezug_plus");
    const cJSON *e0 = cJSON_GetArrayItem(pfad(b, "bezuege"), 0);
    PRUEFE(e0 != NULL);
    PRUEFE(fabs(jz(e0, "netto_g") - 40) < 0.5);   // 40 × 1 g gegen die Tasse vor dem Hebel. Was nach „Hebel runter“ kommt, zählt nicht
    PRUEFE(jz(e0, "ziel_g") == 36 && jz(e0, "stopp") == 1);
    PRUEFE(jz(e0, "energie_wh") > 1.0 && jz(e0, "energie_wh") < 1.6);   // 5 A × 230 V × 4 s / 3600 ≈ 1,28 Wh
    PRUEFE(cJSON_IsNull(pfad(e0, "kosten_ct")));                         // ohne Strompreis keine Kosten
    PRUEFE(!isnan(jz(e0, "nr")));
    cJSON_Delete(b);
    regel_setzen("energie.preis_ct_kwh", "30");
    b = hole("/api/v1/regel/bezug_plus");
    e0 = cJSON_GetArrayItem(pfad(b, "bezuege"), 0);
    PRUEFE(fabs(jz(e0, "kosten_ct") - jz(e0, "energie_wh") * 0.03) < 0.01);
    cJSON_Delete(b);
    cJSON *en = hole("/api/v1/energie");
    PRUEFE(js(en, "herkunft", "abgeleitet"));
    cJSON_Delete(en);
    // Stopp bleibt aus, wenn die Regel aus ist: ein zweiter Bezug mit 40 g
    regel_setzen("shot.ende_art", "\"aus\"");
    tick(400);
    int stop1 = befehle_zaehlen(RR_B_BEZUG_STOP);
    g_st.waage_cg = 15000;
    tick(1500);
    hebel(true);
    tick(500);             // Kaffee kommt nicht sofort mit dem Hebel
    for (i = 0; i < 40; i++) {
        g_st.waage_cg += 100;
        tick(100);
    }
    PRUEFE(befehle_zaehlen(RR_B_BEZUG_STOP) == stop1);
    w = hole("/api/v1/regel/waage");
    PRUEFE(jz(w, "ziel_erreicht") == 1 && jz(w, "stopp_gesendet") == 0);
    cJSON_Delete(w);
    hebel(false);
    g_st.bezug_ml10 = 0;
    tick(600);
    // ohne Zielgewicht: weder Meldung noch Stopp
    regel_setzen("shot.ende_art", "\"gewicht\"");
    regel_setzen("shot.ausbeute_g", "null");
    tick(400);
    int stop2 = befehle_zaehlen(RR_B_BEZUG_STOP);
    hebel(true);
    for (i = 0; i < 30; i++) {
        g_st.waage_cg += 100;
        tick(100);
    }
    PRUEFE(befehle_zaehlen(RR_B_BEZUG_STOP) == stop2);
    hebel(false);
    g_st.strom_maschine_ma = 1000;
    tick(600);
}

// ---------------------------------------------------------------- Funkwaage: Werte kommen vom Treiber, nicht aus dem STATUS
static struct {
    bool an, da, aus;
    uint32_t start, nr;
    double null;
    double g, nach;                  // auf der Waage; so viel läuft nach dem Pumpenstopp noch
    double fluss;
    bool vorbei;
    int voraus, spaet;               // ms: Stempel vor dem Takt des Kerns, oder so lange beim Treiber liegen geblieben
} FW;

static void fw_takt(int ms)          // Kaffee läuft und die Waage meldet alle 250 ms
{
    for (int t = 0; t < ms; t += 50) {
        // „Hebel runter“ entlastet die Brühgruppe, ohne Druck läuft kaum noch Kaffee (an der R58: 0,6 g in 3 s)
        if (!(g_st.eingaenge >> RR_I_HEBEL & 1u) && FW.nach > 0.3) FW.nach = 0.3;
        if (g_st.ausgaenge >> RR_A_PUMPE & 1u) {
            if (FW.fluss > 0 && g_st.bezug_ds >= 50) FW.g += FW.fluss * 0.05;
            g_st.bezug_ds = (uint16_t)(g_st.bezug_ds + (g_mono % 100 == 0));
        } else if (FW.nach > 0 && g_st.bezug_ds >= 50) {
            FW.g += 0.05;
            FW.nach -= 0.05;
        }
        static nwg_probe_t p;
        static int64_t stempel;
        if (FW.an && FW.da && g_mono % 250 == 0) {
            p = (nwg_probe_t){.start = FW.start, .nr = ++FW.nr, .ms = (uint32_t)g_mono, .cg = (int32_t)lround((FW.g - FW.null) * 100), .ok = true};
            if (FW.aus) p = (nwg_probe_t){.start = FW.start, .nr = FW.nr, .ms = p.ms, .grund = NWG_G_AUS};
            stempel = g_mono + FW.voraus;
        }
        if (FW.an && FW.da && g_mono % 250 == FW.spaet) n_waage_probe(K, stempel, &p);
        tick(50);
    }
}

static void fw_netz(bool da)
{
    FW.da = da;
    nwk_netz_t n = {.eingerichtet = FW.an, .verbunden = FW.an && da, .modell = "nachgemacht"};
    n_waage_netz(K, &n);
}

static void fw_hebel(void)
{
    fw_takt(2000);
    g_st.bezug_ds = 0;
    FW.nach = 8.0;                   // an der R58 gemessen: 9 g
    hebel(true);
}

static cJSON *waage(void) { return hole("/api/v1/regel/waage"); }
static int stopps(void) { return befehle_zaehlen(RR_B_BEZUG_STOP); }

static cJSON *letzter_eintrag(void)
{
    cJSON *l = hole("/api/v1/logbuch"), *e = cJSON_DetachItemFromArray(cJSON_GetObjectItemCaseSensitive(l, "eintraege"), 0);
    cJSON_Delete(l);
    return e;
}

static int dosis(const char *g)
{
    char t[64];
    cJSON *a;
    snprintf(t, sizeof t, "{\"aktion\":\"dosis\",\"g\":%s}", g);
    const int c = rest("POST", "/api/v1/regel/waage", t, &a);
    cJSON_Delete(a);
    return c;
}

static bool steht(double ziel, const char *quelle, double dosis_g, bool gemessen)
{
    cJSON *w = waage();
    const bool ok = jz(w, "ziel_g") == ziel && js(w, "ziel_quelle", quelle) && jz(w, "dosis_g") == dosis_g && jz(w, "dosis_gemessen") == gemessen;
    if (!ok) printf("  Ziel %.1f %s, Dosis %.1f, gemessen %.0f\n", jz(w, "ziel_g"), cJSON_GetStringValue(pfad(w, "ziel_quelle")), jz(w, "dosis_g"), jz(w, "dosis_gemessen"));
    cJSON_Delete(w);
    return ok;
}

static void zug(int ms)
{
    fw_hebel();
    fw_takt(ms);
    hebel(false);
    fw_takt(20000);
}

// Gewogenes Kaffeemehl: Ziel in der Tasse = gewogene Menge × Verhältnis (hier 36 : 18). Gilt für den nächsten Kaffee, danach wieder der Standard
static void test_brew_ratio(void)
{
    cJSON *a, *e;
    // „Gewicht“ ist ein festes Ziel: Die gewogene Menge zählt nur fürs angezeigte Verhältnis
    PRUEFE(steht(36, "regel", 18, false));
    PRUEFE(dosis("18.6") == 200 && steht(36, "regel", 18.6, true));
    regel_setzen("shot.ende_art", "\"zuerst\"");
    fw_takt(1500);
    PRUEFE(steht(36, "regel", 18.6, true));
    regel_setzen("shot.ende_art", "\"verhaeltnis\"");
    fw_takt(1500);
    PRUEFE(steht(37.2, "dosis", 18.6, true));
    cJSON *w = waage();
    PRUEFE(js(w, "ende.art", "verhaeltnis") && jz(w, "beim_bezug") == 1 && jz(w, "beenden") == 1);
    PRUEFE(jz(w, "ziel_verhaeltnis") == 2);
    cJSON_Delete(w);
    // Spülen und Rückspülen verbrauchen die Menge nicht
    zug(5000);
    PRUEFE(steht(37.2, "dosis", 18.6, true));
    K->l.reinigung_an = true;
    zug(12000);
    K->l.reinigung_an = false;
    PRUEFE(steht(37.2, "dosis", 18.6, true));
    // Ein von Hand gestelltes Ziel geht vor, die gewogene Menge bleibt für das Verhältnis
    PRUEFE(rest("POST", "/api/v1/regel/waage", "{\"aktion\":\"ziel\",\"ziel_g\":30}", &a) == 200);
    cJSON_Delete(a);
    PRUEFE(steht(30, "bezug", 18.6, true));
    PRUEFE(rest("POST", "/api/v1/regel/waage", "{\"aktion\":\"ziel\",\"ziel_g\":null}", &a) == 200);
    cJSON_Delete(a);
    PRUEFE(steht(37.2, "dosis", 18.6, true));
    // Der Kaffee: Im Bezug ändert sich nichts mehr, danach gilt der Standard
    const double leer = FW.g;
    fw_hebel();
    fw_takt(9000);
    PRUEFE(dosis("17.5") == 400 && dosis("null") == 400 && steht(37.2, "dosis", 18.6, true));
    for (int t = 0; t < 40000 && g_st.zustand == RR_Z_BEZUG; t += 50) fw_takt(50);
    fw_takt(3000);
    hebel(false);
    fw_takt(12000);
    PRUEFE(fabs(FW.g - leer - 37.2) < 1);
    e = letzter_eintrag();
    PRUEFE(e && js(e, "waage.ende_art", "verhaeltnis") && js(e, "waage.beendet", "gewicht") && jz(e, "waage.ziel_g") == 37.2 && jz(e, "waage.dosis_g") == 18.6 && jz(e, "waage.dosis_gewogen") == 1 && fabs(jz(e, "waage.verhaeltnis") - 2) < 0.06);
    cJSON_Delete(e);
    PRUEFE(steht(36, "regel", 18, false));
    // Weit neben der eingestellten Menge ist es ein Messfehler
    PRUEFE(dosis("9") == 400 && dosis("26") == 400 && dosis("0") == 400 && dosis("\"18\"") == 400 && steht(36, "regel", 18, false));
    PRUEFE(dosis("19.2") == 200 && steht(38.4, "dosis", 19.2, true));
    regel_setzen("shot.dosis_doppelt_g", "14");      // andere Menge gewählt: die gewogene passt nicht mehr dazu
    fw_takt(1500);
    PRUEFE(steht(36, "regel", 14, false));
    regel_setzen("shot.dosis_doppelt_g", "18");
    fw_takt(1500);
    PRUEFE(steht(38.4, "dosis", 19.2, true));
    PRUEFE(dosis("null") == 200 && steht(36, "regel", 18, false));
    // Ausschalten verwirft sie
    PRUEFE(dosis("18.3") == 200 && steht(36.6, "dosis", 18.3, true));
    g_st.zustand = RR_Z_STANDBY;
    fw_takt(1000);
    PRUEFE(steht(36, "regel", 18, false));
    g_st.zustand = RR_Z_BEREIT;
    fw_takt(1000);
    PRUEFE(steht(36, "regel", 18, false));
    regel_setzen("shot.ende_art", "\"gewicht\"");
    fw_takt(1500);
}

static void test_waage_funk(void)
{
    cJSON *w, *a;
    g_st.waage_cg = INT32_MIN;
    memset(&FW, 0, sizeof FW);
    g_st.bezug_ds = 0;
    hebel(false);
    // Ohne Waage und ohne Regel bleibt alles, wie es war
    tick(5000);
    w = waage();
    PRUEFE(cJSON_IsNull(pfad(w, "quelle")) && cJSON_IsNull(pfad(w, "stand")) && jz(w, "da") == 0 && js(w, "ende.art", "gewicht"));
    cJSON_Delete(w);
    regel_setzen("shot.ende_art", "\"gewicht\"");
    regel_setzen("shot.ausbeute_g", "36");
    FW.an = true;
    FW.start = 1;
    FW.g = 212.4;                    // Tasse
    FW.fluss = 2.0;
    fw_netz(true);
    g_n_befehle = 0;

    // Bezug nach Gewicht: genau ein Stopp, die Hauptplatine beendet, es tropft nach
    g_stopp_antwort = 1;
    for (int n = 0; n < 4; n++) {
        const double leer = FW.g;
        g_n_befehle = 0;
        fw_hebel();
        int t = 0;
        for (; t < 60000 && g_st.zustand == RR_Z_BEZUG; t += 50) fw_takt(50);
        PRUEFE(t < 30000);
        PRUEFE(stopps() == 1);
        fw_takt(3000);               // Hebel noch oben: nichts läuft wieder an
        PRUEFE(g_st.zustand == RR_Z_BEREIT && stopps() == 1);
        hebel(false);
        fw_takt(300);
        const double wasser = n == 3 ? 2.5 : 0;   // aus der Brühgruppe auf den Träger: zählt nicht, steht aber im Journal
        FW.g += wasser;
        fw_takt(12000);
        printf("  Funkwaage: %.1f g nach Stopp und Nachtropfen\n", FW.g - leer - wasser);
        PRUEFE(fabs(FW.g - leer - wasser - 36) < (n ? 1.0 : 6));   // ab Werk rechnet er mit 9 g Nachtropfen, hier sind es 3
        w = waage();
        PRUEFE(js(w, "quelle", "funk") && js(w, "stand", "an") && jz(w, "gelernt_aus") == n + 1);
        PRUEFE(fabs(jz(w, "letzter.netto_g") - (FW.g - leer - wasser)) < 0.4 && jz(w, "letzter.stopp") == 1);
        cJSON_Delete(w);
    }
    // Journal: wie gut die Werte im Bezug ankamen
    a = hole("/api/v1/journal");
    char *jt = cJSON_PrintUnformatted(a);
    PRUEFE(jt && strstr(jt, "Verzug meist bis 0 ms, höchstens 0 ms, längste Pause 250 ms"));
    PRUEFE(jt && strstr(jt, "Danach kamen 2.") && strstr(jt, "sie zählen nicht"));
    free(jt);
    cJSON_Delete(a);
    // Logbuch: gewogenes Gewicht neben der von Hand eingetragenen Ausbeute, dazu die Kurve
    cJSON *e = letzter_eintrag();
    PRUEFE(e && fabs(jz(e, "waage.gewicht_g") - 36) < 1 && jz(e, "waage.ziel_g") == 36 && jz(e, "waage.dosis_g") == 18 && jz(e, "waage.dosis_gewogen") == 0);   // 18 g sind nur eingestellt
    PRUEFE(js(e, "waage.beendet", "gewicht") && js(e, "waage.ende_art", "gewicht") && jz(e, "waage.gelernt") == 1 && jz(e, "waage.kurve") == 1);
    PRUEFE(cJSON_IsNull(pfad(e, "ausbeute_g")) && fabs(jz(e, "waage.verhaeltnis") - 2) < 0.06);
    PRUEFE(fabs(jz(e, "waage.fluss_gs") - 2) < 0.2 && fabs(jz(e, "waage.tropfen_s") - 5.5) < 1);
    char url[80];
    snprintf(url, sizeof url, "/api/v1/logbuch/%d/kurve", (int)jz(e, "nr"));
    a = hole(url);
    const cJSON *kurve = pfad(a, "gewicht_g");
    const int punkte = cJSON_GetArraySize(kurve);
    PRUEFE(jz(a, "abstand_s") == 0.5 && punkte > 40 && punkte <= 120);
    PRUEFE(cJSON_GetArrayItem(kurve, 0)->valuedouble == 0 && fabs(cJSON_GetArrayItem(kurve, punkte - 1)->valuedouble - jz(e, "waage.gewicht_g")) < 0.5);   // der letzte Punkt ist bis zu 0,5 s älter
    cJSON_Delete(a);
    cJSON_Delete(e);

    // Der Treiber stempelt beim Empfang: bis zu 30 ms nach dem letzten Takt des Kerns, oder 200 ms liegen geblieben, weil der Kern
    // gerade belegt war. Am Stopp ändert das nichts
    for (int n = 0; n < 2; n++) {
        FW.voraus = n ? 0 : 30;
        FW.spaet = n ? 200 : 0;
        const double leer = FW.g;
        g_n_befehle = 0;
        fw_hebel();
        for (int t = 0; t < 60000 && g_st.zustand == RR_Z_BEZUG; t += 50) {
            fw_takt(50);
            if (t % 5000 == 0) {
                w = waage();
                PRUEFE(jz(w, "da") == 1 && cJSON_IsNull(pfad(w, "gewicht_zaehlt_nicht")));
                cJSON_Delete(w);
            }
        }
        PRUEFE(stopps() == 1);
        fw_takt(3000);
        hebel(false);
        fw_takt(12000);
        printf("  Funkwaage, Stempel %s: %.1f g\n", n ? "200 ms alt" : "30 ms voraus", FW.g - leer);
        PRUEFE(fabs(FW.g - leer - 36) < 1);
    }
    FW.voraus = FW.spaet = 0;

    // Abgelehnt: nie wiederholt, der Bezug läuft von Hand weiter und wird auch nach Zeit nicht mehr beendet
    regel_setzen("shot.ende_art", "\"zuerst\"");
    regel_setzen("shot.ende_s", "40");
    g_stopp_antwort = 2;
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(60000);
    PRUEFE(stopps() == 1 && g_st.zustand == RR_Z_BEZUG);
    w = waage();
    PRUEFE(jz(w, "stopp_abgelehnt") == 1 && js(w, "gewicht_zaehlt_nicht", "abgelehnt"));
    cJSON_Delete(w);
    hebel(false);
    fw_takt(20000);
    // Keine Antwort: ebenso
    g_stopp_antwort = 3;
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(60000);
    w = waage();
    PRUEFE(jz(w, "stopp_abgelehnt") == 1);
    cJSON_Delete(w);
    printf("  ohne Antwort: %d-mal gesendet\n", stopps());
    hebel(false);
    fw_takt(20000);

    // Funk weg im Bezug: Das Gewicht beendet nichts, die Zeit schon. Nie vor der Zeit
    g_stopp_antwort = 1;
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(10000);
    fw_netz(false);
    fw_takt(25000);
    PRUEFE(g_st.zustand == RR_Z_BEZUG && stopps() == 0);
    w = waage();
    PRUEFE(js(w, "stand", "getrennt") && js(w, "gewicht_zaehlt_nicht", "waage_weg"));
    cJSON_Delete(w);
    fw_takt(8000);
    PRUEFE(g_st.zustand == RR_Z_BEREIT && stopps() == 1);
    hebel(false);
    fw_netz(true);
    fw_takt(20000);
    e = letzter_eintrag();
    PRUEFE(js(e, "waage.beendet", "zeit") && js(e, "waage.ende_art", "zuerst"));
    cJSON_Delete(e);

    // Nur Gewicht, Funk bleibt weg: läuft bis zum Hebel
    regel_setzen("shot.ende_art", "\"gewicht\"");
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(10000);
    fw_netz(false);
    fw_takt(80000);
    PRUEFE(g_st.zustand == RR_Z_BEZUG && stopps() == 0);
    hebel(false);
    fw_netz(true);
    fw_takt(20000);

    // „Diesen Bezug von Hand“, auch mitten im Bezug; der nächste zählt wieder
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(8000);
    PRUEFE(rest("POST", "/api/v1/regel/waage", "{\"aktion\":\"von_hand\",\"an\":true}", &a) == 200);
    cJSON_Delete(a);
    fw_takt(40000);
    PRUEFE(g_st.zustand == RR_Z_BEZUG && stopps() == 0);
    hebel(false);
    fw_takt(20000);
    w = waage();
    PRUEFE(jz(w, "von_hand") == 0 && jz(w, "beenden") == 1);
    cJSON_Delete(w);

    // Hebel weit vor dem Zielgewicht von Hand runter: keine Bewertung, auch nicht in den Sekunden, bis die Wiegung im Logbuch steht.
    // Kurz vor dem Ziel oder zu lang gilt die Zeit wie sonst
    static const struct { int ms; const char *bis; uint8_t soll; } HAND[] = {{15000, "30", NLB_KEINE}, {21000, "30", NLB_ZIEL}, {15000, "12", NLB_LANG}};
    regel_setzen("shot.ziel_von_s", "10");
    for (int n = 0; n < 3; n++) {
        regel_setzen("shot.ziel_bis_s", HAND[n].bis);
        fw_hebel();
        fw_takt(HAND[n].ms);
        PRUEFE(g_st.zustand == RR_Z_BEZUG);
        hebel(false);
        for (int t = 0; t < 2; t++) {
            fw_takt(t ? 20000 : 600);
            const nl_bezug_t *b = nl_bezug_nr(&K->l, 0);
            PRUEFE(b && b->klasse == NLK_BEZUG && b->bewertung == HAND[n].soll);
        }
    }
    regel_setzen("shot.ziel_bis_s", "null");
    regel_setzen("shot.ziel_von_s", "null");

    // Ziel nur für diesen Bezug
    PRUEFE(rest("POST", "/api/v1/regel/waage", "{\"aktion\":\"ziel\",\"ziel_g\":25}", &a) == 200);
    cJSON_Delete(a);
    double leer = FW.g;
    fw_hebel();
    for (int t = 0; t < 40000 && g_st.zustand == RR_Z_BEZUG; t += 50) fw_takt(50);
    fw_takt(3000);
    hebel(false);
    fw_takt(12000);
    PRUEFE(fabs(FW.g - leer - 25) < 1);
    w = waage();
    PRUEFE(jz(w, "ziel_g") == 36 && js(w, "ziel_quelle", "regel") && jz(w, "letzter.ziel_g") == 25);
    cJSON_Delete(w);
    test_brew_ratio();
    static const char *const FALSCH[] = {"{\"aktion\":\"ziel\",\"ziel_g\":4}", "{\"aktion\":\"ziel\"}", "{\"aktion\":\"von_hand\"}", "{\"aktion\":\"los\"}", "[]"};
    for (int i = 0; i < 5; i++) {
        PRUEFE(rest("POST", "/api/v1/regel/waage", FALSCH[i], &a) == 400);
        cJSON_Delete(a);
    }

    // Rückspülen am Display: nichts wird beendet, auch nicht nach Zeit
    regel_setzen("shot.ende_art", "\"zuerst\"");
    regel_setzen("shot.ende_s", "10");
    K->l.reinigung_an = true;
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(45000);
    PRUEFE(g_st.zustand == RR_Z_BEZUG && stopps() == 0);
    hebel(false);
    K->l.reinigung_an = false;
    fw_takt(20000);

    // Die Waage ist zwischen den Bezügen aus und geht erst mit dem Hebel an: Das ist kein Fehler, steht nicht im Journal, und das
    // Gewicht gilt trotzdem. Ein- und Ausschalten allein schreibt nichts
    regel_setzen("shot.ende_art", "\"gewicht\"");
    for (int n = 0; n < 3; n++) {
        const int an_nach = n == 2 ? 7000 : 2000 + 1500 * n;   // 7 s: zu spät für den Nullwert
        const uint32_t vor = K->journal_id;
        for (int i = 0; i < 3; i++) {
            FW.aus = i != 1;
            fw_takt(3000);
        }
        w = waage();
        PRUEFE(js(w, "stand", "aus") && jz(w, "da") == 0 && cJSON_IsNull(pfad(w, "gewicht_zaehlt_nicht")));
        cJSON_Delete(w);
        PRUEFE(K->journal_id == vor);
        nwk_maschine_t m;
        PRUEFE(n_waage_maschine(K, &m) && !m.bezug && !m.misst && m.aus_nach_min == 2);
        g_n_befehle = 0;
        fw_hebel();
        for (int t = 0; t < an_nach; t += 500) {
            fw_takt(500);
            w = waage();
            const bool spaet = t + 500 > NWG_WARTE_MS;
            PRUEFE(js(w, "stand", "aus") && (js(w, "gewicht_zaehlt_nicht", "waage_weg") == spaet || t + 500 == NWG_WARTE_MS));
            PRUEFE(cJSON_IsNull(pfad(w, "netto_g")));
            cJSON_Delete(w);
        }
        PRUEFE(n_waage_maschine(K, &m) && m.bezug && m.misst);
        FW.aus = false;
        FW.null = FW.g;              // beim Einschalten nullt sie sich
        const double tasse = FW.g;
        fw_takt(n == 2 ? 30000 : 1000);
        w = waage();
        PRUEFE(js(w, "stand", "an") && cJSON_IsNull(pfad(w, "netto_g")) == (n == 2));
        cJSON_Delete(w);
        for (int t = 0; n < 2 && t < 40000 && g_st.zustand == RR_Z_BEZUG; t += 50) fw_takt(50);
        PRUEFE(stopps() == (n < 2));
        PRUEFE(n_waage_maschine(K, &m) && m.misst);
        fw_takt(3000);
        hebel(false);
        fw_takt(20000);
        PRUEFE(n_waage_maschine(K, &m) && !m.misst);
        if (n < 2) PRUEFE(fabs(FW.g - tasse - 36) < 1.2);
        e = letzter_eintrag();
        if (n < 2) PRUEFE(js(e, "waage.beendet", "gewicht") && cJSON_IsNull(pfad(e, "waage.gewicht_zaehlt_nicht")));
        else PRUEFE(cJSON_IsNull(pfad(e, "waage.gewicht_g")) && js(e, "waage.gewicht_zaehlt_nicht", "waage_weg"));
        cJSON_Delete(e);
    }
    FW.null = 0;
    // Eine HDS meldet nicht, dass sie aus ist. Der Treiber weiß es
    FW.an = false;
    fw_takt(3000);
    FW.an = true;
    for (int i = 0; i < 2; i++) {
        n_waage_netz(K, &(nwk_netz_t){.eingerichtet = true, .verbunden = true, .schlaeft = i});
        FW.da = false;
        fw_takt(3000);
        w = waage();
        PRUEFE(js(w, "stand", i ? "aus" : "still"));
        cJSON_Delete(w);
    }
    fw_netz(true);

    // Nach Zeit, ganz ohne Waage
    FW.an = false;
    fw_netz(false);
    regel_setzen("shot.ende_art", "\"zeit\"");
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(9500);
    PRUEFE(g_st.zustand == RR_Z_BEZUG);
    fw_takt(1000);
    PRUEFE(g_st.zustand == RR_Z_BEREIT && stopps() == 1);
    hebel(false);
    fw_takt(20000);
    e = letzter_eintrag();
    PRUEFE(js(e, "waage.beendet", "zeit") && cJSON_IsNull(pfad(e, "waage.gewicht_g")));
    cJSON_Delete(e);

    // Brew Ratio ganz ohne Waage: Dann beendet die Zeit. „Gewicht“ wartet weiter auf den Hebel
    for (int i = 0; i < 2; i++) {
        regel_setzen("shot.ende_art", i ? "\"gewicht\"" : "\"verhaeltnis\"");
        g_n_befehle = 0;
        fw_hebel();
        fw_takt(9500);
        PRUEFE(g_st.zustand == RR_Z_BEZUG && stopps() == 0);
        fw_takt(1000);
        PRUEFE(stopps() == !i && g_st.zustand == (i ? RR_Z_BEZUG : RR_Z_BEREIT));
        hebel(false);
        fw_takt(20000);
        e = letzter_eintrag();
        PRUEFE(js(e, "waage.ende_art", i ? "gewicht" : "verhaeltnis") && (i || js(e, "waage.beendet", "zeit")));
        cJSON_Delete(e);
    }
    regel_setzen("shot.ende_art", "\"zeit\"");

    // Verbindung zur Hauptplatine weg im Bezug: Danach gilt der Bezug als schon gelaufen
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(4000);
    n_kern_regel_anbinden(K, NULL);
    fw_takt(3000);
    n_kern_regel_anbinden(K, &R);
    fw_takt(20000);
    PRUEFE(stopps() == 0);
    hebel(false);
    fw_takt(3000);

    // Rezept legt das Ende selbst fest
    PRUEFE(rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Kurz\",\"ende_art\":\"zeit\",\"ende_s\":6}", &a) == 201);
    const int id = (int)jz(a, "id");
    PRUEFE(js(a, "ende_art", "zeit") && jz(a, "ende_s") == 6);
    cJSON_Delete(a);
    snprintf(url, sizeof url, "{\"id\":%d}", id);
    PRUEFE(rest("PUT", "/api/v1/rezepte/aktiv", url, &a) == 200);
    cJSON_Delete(a);
    fw_takt(1000);
    w = waage();
    PRUEFE(js(w, "ende.quelle", "rezept") && js(w, "ende.art", "zeit") && jz(w, "ende.zeit_s") == 6);
    cJSON_Delete(w);
    g_n_befehle = 0;
    fw_hebel();
    fw_takt(5500);
    PRUEFE(stopps() == 0);
    fw_takt(1000);
    PRUEFE(stopps() == 1);
    hebel(false);
    fw_takt(3000);
    PRUEFE(rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":null}", &a) == 200);
    cJSON_Delete(a);

    // Gelerntes steht in den Einstellungen und kommt genauso zurück
    fw_takt(130000);
    {
        cJSON *g = cJSON_Parse(g_gespeichert);
        PRUEFE(g && jz(g, "waage.bezuege") >= 4);
        w = waage();
        const double vorlauf = jz(w, "vorlauf_g"), n = jz(w, "gelernt_aus");
        cJSON_Delete(w);
        PRUEFE(rest("POST", "/api/v1/regel/waage", "{\"aktion\":\"lernen_loeschen\"}", &a) == 200);
        cJSON_Delete(a);
        w = waage();
        PRUEFE(jz(w, "gelernt_aus") == 0 && jz(w, "vorlauf_g") == 8.0);
        cJSON_Delete(w);
        nwk_laden(K, g);
        w = waage();
        PRUEFE(jz(w, "gelernt_aus") == n && jz(w, "vorlauf_g") == vorlauf);
        cJSON_Delete(w);
        cJSON_Delete(g);
        g = cJSON_Parse("{\"waage\":{\"fassung\":1,\"bezuege\":-5,\"werte\":[1e300,null,\"x\"],\"rezepte\":[1e30,-1,1e30]}}");
        nwk_laden(K, g);             // Unsinn ändert nichts
        cJSON_Delete(g);
        w = waage();
        PRUEFE(jz(w, "gelernt_aus") == n);
        cJSON_Delete(w);
    }
    regel_setzen("shot.ende_art", "\"aus\"");
    regel_setzen("shot.ende_s", "35");
    regel_setzen("shot.ausbeute_g", "null");
    g_stopp_antwort = 0;
    g_st.bezug_ds = 0;
    g_st.zustand = RR_Z_BEREIT;
    g_st.strom_maschine_ma = 1000;
    tick(600);
}

static void test_pflege_liter(void)
{
    // Bezüge oben: 2 × 2,0 l gemessen (zwei Bezüge mit bezug_ml10 = 20000 am Ende zählen je 2000 ml; der erste Bezug hatte 4 l)
    cJSON *a = hole("/api/v1/regel/diagnose");
    const double l0 = jz(a, "pflege.liter_gesamt");
    PRUEFE(l0 >= 4.0);   // erster Bezug 40 × 1000 = 40000 → 4,0 l
    PRUEFE(jz(a, "pflege.durchflussmesser") == 0);   // fluss_impulse_pro_l = 0 im Test
    PRUEFE(cJSON_IsNull(pfad(a, "pflege.entkalken.intervall_l")));
    cJSON_Delete(a);
    PRUEFE(!meldung_da("wartung_liter"));
    regel_setzen("wartung.entkalken_liter", "3");
    tick(600);
    PRUEFE(meldung_da("wartung_liter"));
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "pflege.entkalken.faellig") == 1 && jz(a, "pflege.filter.faellig") == 0);
    cJSON_Delete(a);
    absicht("wartung_erledigt", "\"entkalken\"");
    tick(1000);
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "pflege.entkalken.faellig") == 0);
    PRUEFE(jz(a, "pflege.entkalken.seit_l") < 0.5);
    PRUEFE(jz(a, "pflege.liter_gesamt") == l0);
    cJSON_Delete(a);
    PRUEFE(!meldung_da("wartung_liter"));
}

static void test_nullpunkt_neustart(void)
{
    rr_roh_t x;
    memset(&x, 0, sizeof x);
    x.strom_mitte_mv = 1500;
    x.waage_roh = INT32_MIN;
    uint8_t n[RR_NUTZ_MAX];
    g_st.netz = RR_N_SCHALTER;   // Hauptrelais offen: Strom null, Nullpunkt gilt
    vom_stm(RR_ROH, n, rr_pack_roh(&x, n));
    tick(400);
    x.strom_mitte_mv = 1512;
    vom_stm(RR_ROH, n, rr_pack_roh(&x, n));
    tick(400);
    cJSON *a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "nullpunkt.erst_mv") == 1500 && jz(a, "nullpunkt.letzt_mv") == 1512 && jz(a, "nullpunkt.drift_mv") == 12);
    PRUEFE(jz(a, "nullpunkt.min_mv") == 1500 && jz(a, "nullpunkt.max_mv") == 1512);
    const double boots = jz(a, "neustarts.stm32_beobachtet"), unb = jz(a, "neustarts.stm32_ursachen.unbekannt");
    const double s3 = jz(a, "neustarts.s3_starts");
    PRUEFE(boots >= 1 && s3 >= 1);
    cJSON_Delete(a);
    // Laufzeit des Regelrechners springt zurück: Neustart; ohne neues HALLO gilt die Ursache nach 10 s als unbekannt
    g_laufzeit_abzug = g_mono - 100;
    tick(1000);
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "neustarts.stm32_beobachtet") == boots + 1);
    cJSON_Delete(a);
    tick(11000);
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "neustarts.stm32_beobachtet") == boots + 1);
    PRUEFE(jz(a, "neustarts.stm32_ursachen.unbekannt") == unb + 1);
    cJSON_Delete(a);
    // Überlauf der Laufzeit nach 49,7 Tagen ist kein Neustart
    g_laufzeit_abzug = g_mono - 0xFFFFF000LL;
    tick(8000);
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "neustarts.stm32_beobachtet") == boots + 1);
    cJSON_Delete(a);
    // Ein echter nach 40 Tagen Dauerlauf schon
    g_laufzeit_abzug = g_mono - 40LL * 86400000;
    tick(1000);
    g_laufzeit_abzug = g_mono - 100;
    tick(12000);
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(jz(a, "neustarts.stm32_beobachtet") == boots + 2);
    cJSON_Delete(a);
}

static void test_messfahrt(void)
{
    g_st.zustand = RR_Z_STANDBY;
    g_st.t_platine = 3000;
    g_st.strom_maschine_ma = 800;
    tick(600);
    cJSON *a;
    PRUEFE(rest("POST", "/api/v1/regel/diagnose/messfahrt", "{\"aktion\":\"stopp\"}", &a) == 409);
    cJSON_Delete(a);
    PRUEFE(rest("POST", "/api/v1/regel/diagnose/messfahrt", "{\"aktion\":\"start\"}", &a) == 200);
    cJSON_Delete(a);
    PRUEFE(rest("POST", "/api/v1/regel/diagnose/messfahrt", "{\"aktion\":\"start\"}", &a) == 409);
    cJSON_Delete(a);
    tick(5000);
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(js(a, "messfahrt.zustand", "wartet"));
    cJSON_Delete(a);
    g_st.zustand = RR_Z_AUFHEIZEN;
    for (int i = 0; i < 5; i++) {
        g_st.t_platine = (int16_t)(3000 + 600 * (i + 1));
        g_st.strom_maschine_ma = (uint16_t)(6000 + 100 * i);
        tick(5000);
    }
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(js(a, "messfahrt.zustand", "laeuft"));
    cJSON_Delete(a);
    g_st.zustand = RR_Z_BEREIT;
    tick(5200);
    a = hole("/api/v1/regel/diagnose");
    PRUEFE(js(a, "messfahrt.zustand", "fertig") && js(a, "messfahrt.ende", "bereit"));
    PRUEFE(jz(a, "messfahrt.t_start") == 30 && jz(a, "messfahrt.t_max") == 60);
    PRUEFE(jz(a, "messfahrt.anstieg_k") == 30 && jz(a, "messfahrt.strom_max_ma") == 6400);
    PRUEFE(cJSON_GetArraySize(pfad(a, "messfahrt.punkte")) >= 6);
    PRUEFE(jz(a, "messfahrt.letzte.t_max") == 60);
    cJSON_Delete(a);
    // die Grenzen F16 bleiben unberührt: keine Einstellung wurde geschrieben
    PRUEFE(rest("POST", "/api/v1/regel/diagnose/messfahrt", "{\"aktion\":\"verwerfen\"}", &a) == 200);
    cJSON_Delete(a);
}

// Gesamtenergie für den Matter-Endpunkt 9 (Energiesensor): Strom × 230 V nur bei geschlossenem K6, nicht bei ungültigem
// Sensor, Speichern sparsam (≥ 50 Wh und frühestens 10 min nach der letzten Sicherung, beim Wechsel nach Standby ≥ 1 Wh),
// Rundlauf durch das gespeicherte JSON.
static int64_t energie_mwh(void)
{
    int64_t e = -1;
    PRUEFE(n_kern_matter_energie(K, 9, &e));
    return e;
}

static void test_gesamtenergie(void)
{
    int32_t mw = -1;
    bool b = false;
    PRUEFE(n_kern_matter_anlegen(K, 9));   // mit Regelrechner angelegt
    // K6 offen (Standby, Netzschalter aus): kein Strom über U14 gerechnet, auch wenn der Sensor rauscht
    g_st.zustand = RR_Z_STANDBY;
    g_st.netz = RR_N_SCHALTER;
    g_st.strom_maschine_ma = 80;
    tick(2000);
    const int64_t e_aus = energie_mwh();
    tick(10000);
    PRUEFE(energie_mwh() == e_aus);
    PRUEFE(n_kern_matter_wert(K, 9, &mw, &b) && mw == 0);
    // K6 zu: 5 A × 230 V = 1150 W = 1 150 000 mW
    g_st.zustand = RR_Z_BEREIT;
    g_st.netz = RR_N_SCHALTER | RR_N_HR_SOLL | RR_N_HR_IST | RR_N_LASTEN_FREI;
    g_st.strom_maschine_ma = 5000;
    tick(1000);
    PRUEFE(n_kern_matter_wert(K, 9, &mw, &b) && mw == 1150000);
    n_kern_daten_sichern(K);   // ab hier zählen die Schreibvorgänge; Relais K6 ist schon als geschaltet gezählt
    const int s0 = g_gespeichert_n;
    const int64_t e0 = energie_mwh();
    tick(36000);               // 5 A × 230 V × 36 s / 3600 = 11,5 Wh
    int64_t d = energie_mwh() - e0;
    PRUEFE(d > 11400 && d < 11600);
    PRUEFE(g_gespeichert_n == s0);   // unter 50 Wh: kein Schreiben
    // Sensor ungültig: Leistung unbekannt, Energie bleibt stehen
    const int64_t e1 = energie_mwh();
    g_st.strom_maschine_ma = RR_U16_UNGUELTIG;
    tick(5000);
    PRUEFE(energie_mwh() == e1);
    PRUEFE(!n_kern_matter_wert(K, 9, &mw, &b));
    g_st.strom_maschine_ma = 5000;
    tick(1000);
    // über 50 Wh: Schreiben ist nötig, kommt aber erst 10 min nach der letzten Sicherung
    tick(120000);
    PRUEFE(energie_mwh() - e0 > 50000);
    PRUEFE(g_gespeichert_n == s0);
    tick(480000);
    PRUEFE(g_gespeichert_n == s0 + 1);
    {
        cJSON *j = cJSON_Parse(g_gespeichert);
        const double gesichert = jz(j, "diagnose.energie_mwh");
        PRUEFE(gesichert > 50000 && gesichert <= (double)energie_mwh());
        cJSON_Delete(j);
    }
    // Wechsel nach Standby mit Ungesichertem (> 1 Wh): Schreiben innerhalb von 30 s
    tick(10000);               // etwa 17 Wh ungesichert (Sicherung bei 600 s, jetzt 652 s), unter 50 Wh
    PRUEFE(g_gespeichert_n == s0 + 1);
    g_st.zustand = RR_Z_STANDBY;
    g_st.netz = RR_N_SCHALTER;
    g_st.strom_maschine_ma = 80;
    tick(2000);                // eilig: die letzte Sicherung liegt mehr als 30 s zurück, also sofort
    PRUEFE(g_gespeichert_n == s0 + 2);
    const int64_t e2 = energie_mwh();
    tick(700000);              // Standby: der Zähler steht, es wird nichts mehr geschrieben
    PRUEFE(energie_mwh() == e2 && g_gespeichert_n == s0 + 2);
    // Endpunkt 9 in der REST-Antwort: Leistung in mW, kein "gleich"
    g_st.zustand = RR_Z_BEREIT;
    g_st.netz = RR_N_SCHALTER | RR_N_HR_SOLL | RR_N_HR_IST | RR_N_LASTEN_FREI;
    g_st.strom_maschine_ma = 2000;
    tick(1000);
    cJSON *m = hole("/api/v1/matter");
    const cJSON *e9 = NULL, *ep;
    cJSON_ArrayForEach(ep, cJSON_GetObjectItemCaseSensitive(m, "endpunkte")) if (jz(ep, "id") == 9) e9 = ep;
    PRUEFE(e9 && jz(e9, "id") == 9 && js(e9, "typ", "energiesensor") && js(e9, "geraetetyp", "0x0510"));
    PRUEFE(js(e9, "cluster", "0x0090") && js(e9, "attribut", "ActivePower") && js(e9, "zustand", "aktiv"));
    PRUEFE(jz(e9, "matter_wert") == 460000 && pfad(e9, "gleich") == NULL);
    cJSON_Delete(m);
    // Rundlauf: gespeichert, in einen frischen Kern geladen, wieder gespeichert
    n_kern_daten_sichern(K);
    cJSON *j = cJSON_Parse(g_gespeichert);
    const double soll = jz(j, "diagnose.energie_mwh");
    cJSON_Delete(j);
    PRUEFE(soll >= (double)e2 && soll <= (double)energie_mwh());
    char *kopie = strdup(g_gespeichert);
    char f[200];
    char *vt = datei(g_vertrag);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.einstellungen_speichern = speichern_cb;
    n_kern_t *k2 = vt ? n_kern_neu(vt, strlen(vt), "3", &pf, g_wand, f, sizeof f) : NULL;
    PRUEFE(k2 != NULL);
    if (k2) {
        PRUEFE(!n_kern_matter_anlegen(k2, 9));   // ohne Regelrechner (Variante Original) gibt es den Endpunkt nicht
        n_kern_einstellungen_laden(k2, kopie);
        n_kern_daten_sichern(k2);
        j = cJSON_Parse(g_gespeichert);
        PRUEFE(jz(j, "diagnose.energie_mwh") == soll);
        cJSON_Delete(j);
        n_kern_frei(k2);
    }
    free(vt);
    free(kopie);
}

// ---------------------------------------------------------------- Warnungen
static int64_t g_gm = 1000000;   // Laufzeit für n_geraete_schritt
// Summer eine Weile mitlaufen lassen; wahr, wenn der Ton in dieser Zeit an war
static bool ton_hoeren(int ms)
{
    ng_aus_t a;
    bool ton = false;
    for (int t = 0; t < ms; t += 20) {
        g_gm += 20;
        n_geraete_schritt(K, g_gm, true, &a);
        if (a.ton_an) ton = true;
    }
    return ton;
}
// Nacht (anzeige.nacht_von/bis) um die aktuelle Ortszeit legen oder davon weg
static void nacht_setzen(bool nacht)
{
    time_t t = (time_t)(g_wand / 1000);
    struct tm tm;
    localtime_r(&t, &tm);
    char von[16], bis[16];
    snprintf(von, sizeof von, "\"%02d:00\"", (tm.tm_hour + (nacht ? 23 : 2)) % 24);
    snprintf(bis, sizeof bis, "\"%02d:00\"", (tm.tm_hour + (nacht ? 1 : 3)) % 24);
    regel_setzen("anzeige.nacht_von", von);
    regel_setzen("anzeige.nacht_bis", bis);
    ton_hoeren(600);   // Regeln werden nur alle 250 ms neu gelesen
}
static void heizzyklus(int strom_ma)
{
    g_st.ausgaenge |= 1u << RR_A_SSR_KAFFEE;
    g_st.strom_maschine_ma = (uint16_t)strom_ma;
    tick(2500);
    g_st.ausgaenge = 0;
    g_st.strom_maschine_ma = 1000;
    tick(1000);
}
static void nullpunkt_senden(int mv)
{
    rr_roh_t x;
    memset(&x, 0, sizeof x);
    x.strom_mitte_mv = (uint16_t)mv;
    x.waage_roh = INT32_MIN;
    uint8_t n[RR_NUTZ_MAX];
    g_st.netz = RR_N_SCHALTER;
    vom_stm(RR_ROH, n, rr_pack_roh(&x, n));
    tick(1400);
}
static bool warnung_da(const char *id)
{
    cJSON *a = hole("/api/v1/regel/diagnose");
    bool da = false;
    const cJSON *e;
    cJSON_ArrayForEach(e, pfad(a, "warnungen")) if (js(e, "id", id)) da = true;
    cJSON_Delete(a);
    return da;
}
static bool meldung_warnung(const char *id)
{
    cJSON *z = zustand();
    const cJSON *m;
    bool da = false;
    cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(z, "meldungen")) if (js(m, "id", id) && js(m, "stufe", "warnung")) da = true;
    cJSON_Delete(z);
    return da;
}

static void test_warnungen(void)
{
    const int befehle0 = g_n_befehle - befehle_zaehlen(RR_B_ZEIT), einst0 = g_einst_schreiben;
    const uint8_t zustand0 = g_st.zustand;
    nacht_setzen(false);
    ton_hoeren(8000);

    // 1. Heizstrom: erst nach 3 Messungen in Folge über 25 %, Hysterese
    heizzyklus(7000);   // +50 %
    heizzyklus(7000);
    PRUEFE(!warnung_da("diag_heiz_kaffee"));
    heizzyklus(4000 + 1000);   // 4000 mA Sprung = 0 %: unterbricht die Folge
    heizzyklus(7000);
    heizzyklus(7000);
    PRUEFE(!warnung_da("diag_heiz_kaffee"));   // erst zwei in Folge
    PRUEFE(!ton_hoeren(2000));
    heizzyklus(7000);
    PRUEFE(warnung_da("diag_heiz_kaffee") && meldung_warnung("diag_heiz_kaffee"));
    PRUEFE(!warnung_da("diag_heiz_dampf"));
    PRUEFE(ton_hoeren(3000));   // Tag: Erinnerungston
    heizzyklus(1000 + 4800);    // +20 %: unter der Schwelle, über der halben: bleibt
    PRUEFE(warnung_da("diag_heiz_kaffee"));
    heizzyklus(1000 + 4200);    // +5 %: deutlich darunter, weg
    PRUEFE(!warnung_da("diag_heiz_kaffee") && !meldung_warnung("diag_heiz_kaffee"));
    // Regel aus: keine Warnung, auch nicht bei Abweichung
    regel_setzen("diagnose.warn_heizstrom", "\"aus\"");
    heizzyklus(7000);
    heizzyklus(7000);
    heizzyklus(7000);
    PRUEFE(!warnung_da("diag_heiz_kaffee"));
    regel_setzen("diagnose.warn_heizstrom", "\"an\"");
    heizzyklus(1000 + 4000);

    // 2. Nullpunkt: Drift gegen die erste Messung (1500 mV), Schwelle 100 mV, weg unter 50 mV; nachts kein Ton
    nullpunkt_senden(1590);
    PRUEFE(!warnung_da("diag_nullpunkt"));
    ton_hoeren(8000);
    nacht_setzen(true);
    nullpunkt_senden(1620);
    PRUEFE(warnung_da("diag_nullpunkt") && meldung_warnung("diag_nullpunkt"));
    PRUEFE(!ton_hoeren(4000));   // summer.lautstaerke_nacht = 0
    nullpunkt_senden(1560);      // Drift 60: bleibt
    PRUEFE(warnung_da("diag_nullpunkt"));
    nullpunkt_senden(1530);      // Drift 30: weg
    PRUEFE(!warnung_da("diag_nullpunkt"));
    nacht_setzen(false);
    nullpunkt_senden(1512);

    // 3. Gehäufte Neustarts des Netzrechners: mehr als 3 in 24 h
    for (int i = 0; i < 3; i++) ndg_s3_start(K, true);
    tick(1400);
    PRUEFE(!warnung_da("diag_neustarts"));
    ton_hoeren(8000);
    ndg_s3_start(K, true);
    ndg_s3_start(K, false);   // erwartet: zählt nicht
    tick(1400);
    PRUEFE(warnung_da("diag_neustarts") && meldung_warnung("diag_neustarts"));
    PRUEFE(ton_hoeren(3000));
    {
        cJSON *a = hole("/api/v1/regel/diagnose");
        const cJSON *w;
        bool text = false;
        cJSON_ArrayForEach(w, pfad(a, "warnungen")) if (js(w, "id", "diag_neustarts")) {
            const cJSON *t = cJSON_GetObjectItemCaseSensitive(w, "text");
            text = cJSON_IsString(t) && strstr(t->valuestring, "Netzrechner 4") && strstr(t->valuestring, "nichts ab");
        }
        PRUEFE(text);
        cJSON_Delete(a);
    }
    // gesichert: Ring und gemeldeter Ton, damit ein Neustart nicht erneut piept
    n_kern_daten_sichern(K);
    {
        cJSON *d = cJSON_Parse(g_gespeichert);
        const cJSON *dg = cJSON_GetObjectItemCaseSensitive(d, "diagnose");
        PRUEFE(jz(dg, "warn_gemeldet") >= 8);
        PRUEFE(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(dg, "neu_ereignisse")) >= 8);
        cJSON_Delete(d);
    }
    // Zeitfenster: nach 25 Stunden sind die Ereignisse aus dem Fenster, ohne zusätzliches Schreiben für das bloße Altern
    g_wand += 25LL * 3600 * 1000;
    tick(3000);
    PRUEFE(!warnung_da("diag_neustarts"));
    n_kern_daten_sichern(K);
    const int s0 = g_gespeichert_n;
    tick(5000);
    PRUEFE(g_gespeichert_n == s0 && !ndg_speichern_noetig(K));
    // Neustarts des Regelrechners (Ursache unbekannt) zählen für sich
    for (int i = 0; i < 4; i++) {
        g_laufzeit_abzug = g_mono - 100;
        tick(1000);
        tick(11000);
    }
    PRUEFE(warnung_da("diag_neustarts"));
    g_wand += 25LL * 3600 * 1000;
    tick(3000);
    PRUEFE(!warnung_da("diag_neustarts"));

    // 4. Gehäufte Fehler: derselbe F-Code mehr als 3-mal in 24 h
    nacht_setzen(false);   // die Uhr ist um 50 Stunden gesprungen: Tag neu um die Ortszeit legen
    for (int i = 0; i < 3; i++) {
        g_st.fehler_aktiv = 1u << 5;
        tick(400);
        g_st.fehler_aktiv = 0;
        tick(400);
    }
    PRUEFE(!warnung_da("diag_fehler"));
    ton_hoeren(8000);
    g_st.fehler_aktiv = 1u << 5;
    tick(400);
    g_st.fehler_aktiv = 0;
    tick(1400);
    PRUEFE(warnung_da("diag_fehler") && meldung_warnung("diag_fehler"));
    PRUEFE(ton_hoeren(3000));
    regel_setzen("diagnose.warn_fehler_anzahl", "5");   // Schwelle einstellbar: 4 Ereignisse sind nicht mehr als 5
    tick(1400);
    PRUEFE(!warnung_da("diag_fehler"));
    regel_setzen("diagnose.warn_fehler_anzahl", "3");
    tick(1400);
    PRUEFE(warnung_da("diag_fehler"));
    g_wand += 25LL * 3600 * 1000;
    tick(3000);
    PRUEFE(!warnung_da("diag_fehler"));

    // Warnungen schalten nichts ab und schreiben nichts in den Regelrechner
    PRUEFE(g_n_befehle - befehle_zaehlen(RR_B_ZEIT) == befehle0 && g_einst_schreiben == einst0);   // nur ZEIT darf dazukommen
    PRUEFE(g_st.zustand == zustand0);
}

static void test_speichern(void)
{
    n_kern_daten_sichern(K);
    cJSON *d = cJSON_Parse(g_gespeichert);
    PRUEFE(d != NULL);
    const cJSON *dg = cJSON_GetObjectItemCaseSensitive(d, "diagnose");
    PRUEFE(dg != NULL);
    PRUEFE(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(dg, "spiele"), 0)->valuedouble == 7);   // 3 + 1 in test_heizstrom + 3 Bezüge in test_waage_bezug
    PRUEFE(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(dg, "fehler"), RR_F_LECK)->valuedouble == 2);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(dg, "gesamt_ml")->valuedouble >= 4000);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(dg, "fahrt") != NULL);
    // zurückladen in einen frischen Kern
    char f[200];
    char *vt = datei(g_vertrag);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    n_kern_t *k2 = n_kern_neu(vt, strlen(vt), "3", &pf, g_wand, f, sizeof f);
    PRUEFE(k2 != NULL);
    if (k2) {
        n_kern_einstellungen_laden(k2, g_gespeichert);
        n_kern_daten_sichern(k2);   // keine Speicherfunktion: nichts schreiben, nicht abstürzen
        n_kern_frei(k2);
    }
    free(vt);
    cJSON_Delete(d);
}

// Ein flatternder Fehler darf den Flash nicht verschleißen: eine Stunde lang alle 4 s derselbe Fehler
static void test_flattern(void)
{
    n_kern_daten_sichern(K);
    const int s0 = g_gespeichert_n;
    for (int i = 0; i < 900; i++) {
        g_st.fehler_aktiv = 1u << RR_F_SONDE;
        tick(2000);
        g_st.fehler_aktiv = 0;
        tick(2000);
    }
    printf("  flatternd: %d Mal in 1 h gesichert\n", g_gespeichert_n - s0);
    PRUEFE(g_gespeichert_n - s0 >= 5 && g_gespeichert_n - s0 <= 8);
    cJSON *a = hole("/api/v1/regel/diagnose");
    const cJSON *e;
    int anzahl = 0;
    cJSON_ArrayForEach(e, pfad(a, "fehler")) if (jz(e, "nr") == RR_F_SONDE) anzahl = (int)jz(e, "anzahl");
    PRUEFE(anzahl == 900);             // im RAM zählt jedes Mal
    cJSON_Delete(a);
    // Ein anderer Fehler ist trotzdem nach höchstens 30 s gesichert
    n_kern_daten_sichern(K);
    const int s1 = g_gespeichert_n;
    g_st.fehler_aktiv = 1u << RR_F_FUELLZEIT;
    tick(31000);
    PRUEFE(g_gespeichert_n > s1);
    g_st.fehler_aktiv = 0;
    tick(1000);
}

// ---------------------------------------------------------------- Wasser im Dampfkessel (n_wasser.c)
// Kessel wie gemessen (lernen_messung.h): 0,42 K/s bei voller Leistung, 4 s Verzug, 6,2 % zum Halten. Mit 1400 W (Datenblatt
// Rocket) sind das 3333 J/K. Kaltes Wasser 15 °C, Verdampfen 2196 J/g.
#define DK_JK (1400.0 / 0.42)
static struct {
    double t, fuehler, heiz, u;       // Wasser, Fühler, Wärme, die gerade ankommt, Stellgröße
    double kalt_ml_s, dampf_gs;       // Zufluss durch ein hängendes Füllventil (nur mit Pumpe), Entnahme
    double verdampft, fehlt;          // g seit Beginn, ml unter der Sonde
    double nachfuellen_ab;            // so viel darf fehlen, dann füllt die Platine nach
    bool nass, aus;                   // Sonde meldet immer nass; Heizung aus (Standby, Dampfkessel aus)
    int fuellt_ms;
} DK;
static double dk_soll(void) { return g_einst[RR_E_SOLL_DAMPF] / 100.0; }
static double dk_halten(void) { return 6.2 * (dk_soll() - 22) / 100; }   // gemessen bei 122 °C, weniger warm verliert der Kessel weniger
static nwa_t *g_neben;                // zweite Rechnung mit einem anderen gelernten Modell
static nln_modell_t g_neben_m;
static void dk_neu(void)
{
    memset(&DK, 0, sizeof DK);
    DK.t = DK.fuehler = dk_soll();
    DK.u = DK.heiz = dk_halten();
    DK.nachfuellen_ab = 90;
    g_st.zustand = RR_Z_BEREIT;
    g_st.ausgaenge = 0;
    g_st.sonde_kessel = RR_S_NASS;
    g_dampf_aus = false;
}
static void dk_takt(void)             // 100 ms
{
    const double dt = 0.1;
    const bool pumpe = g_st.zustand == RR_Z_BEZUG;
    if (!DK.fuellt_ms && !DK.nass && !pumpe && !DK.aus && DK.fehlt >= DK.nachfuellen_ab) DK.fuellt_ms = 3000;
    const bool fuellt = DK.fuellt_ms > 0;
    double w = DK.heiz / 100 * 1400 - 0.062 * 1400 * (DK.t - 22) / 100 - DK.dampf_gs * 2196;
    const double kalt = fuellt ? DK.nachfuellen_ab / 3 : pumpe ? DK.kalt_ml_s : 0;
    w -= kalt * (DK.t - 15) * 4.19;
    DK.t += w / DK_JK * dt;
    DK.fuehler += (DK.t - DK.fuehler) * dt / 2;
    DK.verdampft += DK.dampf_gs * dt;
    DK.fehlt += (DK.dampf_gs - kalt) * dt;
    double u = DK.aus ? 0 : dk_halten() + 25 * (dk_soll() - DK.fuehler);
    DK.u = u < 0 ? 0 : u > 100 ? 100 : u;
    DK.heiz += (DK.u - DK.heiz) * dt / 2;
    if (fuellt) DK.fuellt_ms -= 100;
    g_st.t_dampf = (int16_t)lround(DK.fuehler * 100);
    g_st.stell_dampf = (uint8_t)lround(DK.u);
    g_st.sonde_kessel = !DK.nass && DK.fehlt >= DK.nachfuellen_ab ? RR_S_TROCKEN : RR_S_NASS;
    g_st.ausgaenge = (uint8_t)((pumpe || fuellt ? 1u << RR_A_PUMPE | 1u << RR_A_FESTWASSER : 0) | (fuellt ? 1u << RR_A_FUELLVENTIL : 0));
    if (g_neben) {
        rr_status_t s = g_st;
        s.soll_dampf = (int16_t)g_einst[RR_E_SOLL_DAMPF];
        nwa_status(g_neben, &s, g_mono, &g_neben_m, 0.15f);
    }
    tick(100);
}
static void dk(double s)
{
    for (int i = 0; i < (int)lround(s * 10); i++) dk_takt();
}
static void dk_bezug(double s, double danach)
{
    g_st.zustand = RR_Z_BEZUG;
    dk(s);
    g_st.zustand = RR_Z_BEREIT;
    dk(danach);
}
static void dk_dampf(double g_s, double s, double danach)
{
    DK.dampf_gs = g_s;
    dk(s);
    DK.dampf_gs = 0;
    dk(danach);
}
static void dk_fuellen(void)          // die Platine füllt einmal nach und der Kessel wird wieder warm
{
    const bool nass = DK.nass;
    DK.nass = false;
    DK.fehlt = DK.nachfuellen_ab;
    dk(5);
    DK.nass = nass;
    DK.fehlt = 0;
    dk(180);
}
static double dk_json(const char *p)
{
    cJSON *a = hole("/api/v1/regel/diagnose");
    char t[64];
    snprintf(t, sizeof t, "dampfwasser.%s", p);
    const double v = jz(a, t);
    cJSON_Delete(a);
    return v;
}
#define VENTIL warnung_da("diag_fuellventil")
#define SONDE warnung_da("diag_nachfuellen")

static void test_fuellventil(void)
{
    dk_neu();
    dk(60);
    // Gegenfälle ohne Hinweis
    for (int i = 0; i < 10; i++) dk_bezug(28, 60);
    PRUEFE(!VENTIL && dk_json("bezuege_kalt") == 0 && fabs(dk_json("bezug_k_min")) < 3);
    for (int i = 0; i < 6; i++) dk_bezug(28, 8);                 // dicht hintereinander
    PRUEFE(!VENTIL);
    dk(120);
    for (int i = 0; i < 6; i++) {                                // Milch schäumen, während der Kaffee läuft; die Platine füllt normal nach
        g_st.zustand = RR_Z_BEZUG;
        dk(6);
        dk_dampf(1.5, 18, 4);
        g_st.zustand = RR_Z_BEREIT;
        dk(120);
    }
    PRUEFE(!VENTIL && !SONDE);
    for (int i = 0; i < 4; i++) {                                // Dampf vor dem Bezug, danach und gleich nach dem Nachfüllen
        dk_dampf(1.5, 20, 3);
        dk_bezug(28, 10);
        dk_dampf(1.5, 20, 60);
        dk_fuellen();
        dk_fuellen();
        dk_bezug(28, 60);
        DK.fehlt = DK.nachfuellen_ab;
        dk(8);
        dk_bezug(28, 60);
    }
    PRUEFE(!VENTIL);
    dk_neu();                                                    // Aufheizen: Bezüge in den kalten Kessel
    DK.t = DK.fuehler = 60;
    g_st.zustand = RR_Z_AUFHEIZEN;
    for (int i = 0; i < 5; i++) dk_bezug(28, 25);
    PRUEFE(!VENTIL);
    dk_neu();                                                    // Dampfkessel ausgeschaltet
    DK.aus = g_dampf_aus = true;
    for (int i = 0; i < 5; i++) dk_bezug(28, 60);
    PRUEFE(!VENTIL);
    dk_neu();
    dk(60);
    DK.kalt_ml_s = 5;                                            // Aussetzer mitten im Bezug: nicht bewertet
    for (int i = 0; i < 4; i++) {
        g_st.zustand = RR_Z_BEZUG;
        dk(12);
        g_lebt = false;
        dk(3);
        g_lebt = true;
        dk(12);
        g_st.zustand = RR_Z_BEREIT;
        dk(120);
    }
    PRUEFE(!VENTIL);
    for (int i = 0; i < 6; i++) dk_bezug(6, 60);                 // Spülen: zu kurz
    PRUEFE(!VENTIL);

    // Das Ventil hängt offen: Hinweis nach dem dritten Bezug
    for (double fluss = 1.6; fluss < 12; fluss += 3.4) {
        dk_neu();
        dk(60);
        dk_bezug(28, 60);
        PRUEFE(!VENTIL && dk_json("bezuege_kalt") == 0);
        DK.kalt_ml_s = fluss;
        dk_bezug(28, 90);
        dk_bezug(25, 90);
        PRUEFE(!VENTIL && dk_json("bezuege_kalt") == 2);
        dk_bezug(6, 60);                                         // Spülen dazwischen ändert nichts
        dk_bezug(30, 25);
        PRUEFE(VENTIL && meldung_warnung("diag_fuellventil"));
        PRUEFE(dk_json("bezug_k_min") > 9);
        PRUEFE(!SONDE);
        n_kern_daten_sichern(K);
        cJSON *j = cJSON_Parse(g_gespeichert);
        PRUEFE(cJSON_GetArrayItem(pfad(j, "diagnose.dampfwasser"), 1)->valuedouble == 3);
        cJSON_Delete(j);
        if (fluss < 2) {                                         // wieder dicht: ein gewöhnlicher Bezug löscht ihn
            DK.kalt_ml_s = 0;
            dk(120);
            dk_bezug(28, 60);
        } else dk_fuellen();                                     // Die Sonde war trocken, also ist nichts zu viel im Kessel
        PRUEFE(!VENTIL && !meldung_warnung("diag_fuellventil"));
    }
    regel_setzen("diagnose.warn_fuellventil", "\"aus\"");
    DK.kalt_ml_s = 5;
    for (int i = 0; i < 4; i++) dk_bezug(28, 90);
    PRUEFE(!VENTIL);
    regel_setzen("diagnose.warn_fuellventil", "\"an\"");
    tick(1400);
    PRUEFE(VENTIL);
    DK.kalt_ml_s = 0;
    dk_fuellen();
}

// ---------------------------------------------------------------- Wasserzufuhr
#define ZULAUF warnung_da("diag_zulauf")
// Bezug mit linearem Verlauf der Kaffeetemperatur von t0 bis t1, Pumpe die ganze Zeit
static void zl_bezug(double s, double t0, double t1)
{
    g_st.t_kaffee = (int16_t)lround(t0 * 100);
    tick(1000);
    g_st.zustand = RR_Z_BEZUG;
    g_st.ausgaenge = 1u << RR_A_PUMPE | 1u << RR_A_FESTWASSER;
    const int n = (int)lround(s * 10);
    for (int i = 0; i < n; i++) {
        g_st.t_kaffee = (int16_t)lround((t0 + (t1 - t0) * i / n) * 100);
        tick(100);
    }
    g_st.zustand = RR_Z_BEREIT;
    g_st.ausgaenge = 0;
    tick(2000);
}
static void zl_trocken(void) { zl_bezug(28, 96, 96.5); }
static void zl_echt(void)             // der gemessene Bezug, Hebel oben von 1,0 bis 28,5 s
{
    const int n = sizeof BEZUG_MESSUNG / sizeof BEZUG_MESSUNG[0];
    for (int z = 0, i = 0; z <= 400; z++) {
        while (i + 1 < n && BEZUG_MESSUNG[i + 1][0] <= z) i++;
        g_st.t_kaffee = BEZUG_MESSUNG[i][1];
        const bool oben = z >= 10 && z < 285;
        g_st.zustand = oben ? RR_Z_BEZUG : RR_Z_BEREIT;
        g_st.ausgaenge = oben ? 1u << RR_A_PUMPE | 1u << RR_A_FESTWASSER : 0;
        tick(100);
    }
}

static void test_zulauf(void)
{
    dk_neu();
    const int16_t soll_vor = g_einst[RR_E_SOLL_KAFFEE];
    g_einst[RR_E_SOLL_KAFFEE] = 9600;
    g_st.t_kaffee = 9600;
    tick(2000);
    for (int i = 0; i < 4; i++) zl_echt();
    PRUEFE(!ZULAUF);

    // Ohne Durchfluss: erst der dritte Bezug in Folge
    zl_trocken();
    zl_trocken();
    PRUEFE(!ZULAUF);
    zl_bezug(8, 96, 96);                          // Rückspülen, kurz: zählt nicht und löscht nicht
    zl_trocken();
    PRUEFE(ZULAUF && meldung_warnung("diag_zulauf"));
    n_kern_daten_sichern(K);
    cJSON *j = cJSON_Parse(g_gespeichert);
    PRUEFE(pfad(j, "diagnose.zulauf") && pfad(j, "diagnose.zulauf")->valuedouble == 3);
    cJSON_Delete(j);
    zl_echt();                                    // Wasser ist wieder da
    PRUEFE(!ZULAUF);

    // Ein Ausreißer zwischen nassen Bezügen löst nichts aus
    for (int i = 0; i < 4; i++) {
        zl_trocken();
        zl_trocken();
        zl_bezug(25, 96, 92);
    }
    PRUEFE(!ZULAUF);
    for (int i = 0; i < 5; i++) zl_bezug(19, 96, 96);      // zu kurz
    for (int i = 0; i < 5; i++) zl_bezug(28, 70, 80);      // beim Aufheizen: nicht bewertbar
    for (int i = 0; i < 5; i++) zl_bezug(28, 100, 99);     // weit über dem Soll
    PRUEFE(!ZULAUF);
    for (int i = 0; i < 5; i++) {                          // Aussetzer der Leitung mitten im Bezug
        g_st.t_kaffee = 9600;
        g_st.zustand = RR_Z_BEZUG;
        g_st.ausgaenge = 1u << RR_A_PUMPE;
        tick(15000);
        g_lebt = false;
        tick(3000);
        g_lebt = true;
        tick(15000);
        g_st.zustand = RR_Z_BEREIT;
        g_st.ausgaenge = 0;
        tick(2000);
    }
    PRUEFE(!ZULAUF);
    for (int i = 0; i < 5; i++) {                          // Bezugszustand ohne Pumpe (Vorbrühpause)
        g_st.zustand = RR_Z_BEZUG;
        tick(30000);
        g_st.zustand = RR_Z_BEREIT;
        tick(2000);
    }
    PRUEFE(!ZULAUF);

    regel_setzen("diagnose.warn_zulauf", "\"aus\"");
    for (int i = 0; i < 4; i++) zl_trocken();
    PRUEFE(!ZULAUF);
    regel_setzen("diagnose.warn_zulauf", "\"an\"");
    tick(1400);
    PRUEFE(ZULAUF);
    zl_echt();
    g_einst[RR_E_SOLL_KAFFEE] = soll_vor;
}

static void test_nachfuellen(void)
{
    // Gegenfälle: viel Dampf, die Platine füllt nach
    dk_neu();
    dk(60);
    dk_fuellen();
    for (int i = 0; i < 25; i++) dk_dampf(1.5, 30, 90);
    PRUEFE(!SONDE && DK.verdampft > 1000);
    printf("  Dampfkessel: höchstens %.0f ml zwischen zwei Füllungen\n", dk_json("groesste_ml"));
    PRUEFE(dk_json("groesste_ml") > 60 && dk_json("groesste_ml") < 130);
    PRUEFE(fabs(dk_json("laengste_fuellung_s") - 3) < 0.5 && dk_json("fuellung_k_min") > 20);
    // Leerlauf, Bezüge, Aufheizen und Standby zählen nicht als Dampf
    dk_fuellen();
    DK.nass = true;
    dk(3 * 3600);
    for (int i = 0; i < 20; i++) dk_bezug(28, 60);
    for (int i = 0; i < 3; i++) {
        DK.aus = true;
        g_st.zustand = RR_Z_STANDBY;
        dk(3600);
        DK.aus = false;
        g_st.zustand = RR_Z_AUFHEIZEN;
        dk(400);
        g_st.zustand = RR_Z_BEREIT;
    }
    g_einst[RR_E_SOLL_DAMPF] += 300;                             // Soll verstellt
    dk(200);
    g_einst[RR_E_SOLL_DAMPF] -= 300;
    dk(300);
    PRUEFE(dk_json("verdampft_ml") < 8);
    // Die Sonde meldet immer nass: Hinweis zwischen 400 und 500 ml verdampftem Wasser
    dk_fuellen();
    DK.verdampft = 0;
    int n = 0;
    while (!SONDE && n < 40) {
        dk_dampf(1.5, 25, 90);
        if (n == 5) {                                            // gleich nach dem Schäumen aus: zählt trotzdem
            DK.dampf_gs = 1.5;
            dk(25);
            DK.dampf_gs = 0;
            DK.aus = true;
            g_st.zustand = RR_Z_STANDBY;
            dk(60);
            g_st.zustand = RR_Z_AUFHEIZEN;
            DK.aus = false;
            dk(120);
            g_st.zustand = RR_Z_BEREIT;
        }
        n++;
    }
    printf("  Sonde immer nass: Hinweis nach %d Kännchen, %.0f g verdampft, gerechnet %.0f\n", n, DK.verdampft, dk_json("verdampft_ml"));
    PRUEFE(SONDE && meldung_warnung("diag_nachfuellen") && !VENTIL);
    PRUEFE(DK.verdampft >= 400 && DK.verdampft <= 500);
    // Neustart des ESP: der Stand ist gesichert und kommt zurück
    n_kern_daten_sichern(K);
    char *kopie = strdup(g_gespeichert);
    char f[200], *vt = datei(g_vertrag);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.einstellungen_speichern = speichern_cb;
    n_kern_t *k2 = n_kern_neu(vt, strlen(vt), "3", &pf, g_wand, f, sizeof f);
    n_kern_einstellungen_laden(k2, kopie);
    n_kern_daten_sichern(k2);
    cJSON *a = cJSON_Parse(kopie), *b = cJSON_Parse(g_gespeichert);
    PRUEFE(cJSON_GetArrayItem(pfad(a, "diagnose.dampfwasser"), 0)->valuedouble >= 400);
    PRUEFE(cJSON_Compare(pfad(a, "diagnose.dampfwasser"), pfad(b, "diagnose.dampfwasser"), true));
    cJSON_Delete(a);
    cJSON_Delete(b);
    n_kern_frei(k2);
    free(vt);
    free(kopie);
    regel_setzen("diagnose.warn_nachfuellen_ml", "600");
    tick(1400);
    PRUEFE(!SONDE);
    regel_setzen("diagnose.warn_nachfuellen_ml", "400");
    tick(1400);
    PRUEFE(SONDE);
    dk_fuellen();
    PRUEFE(!SONDE && dk_json("verdampft_ml") == 0);
    // Einzelne Rahmen ohne Temperatur ändern nichts
    DK.nass = true;
    DK.dampf_gs = 1.5;
    for (int i = 0; i < 100; i++) {
        dk_takt();
        dk_takt();
        g_st.t_dampf = RR_T_UNGUELTIG;
        tick(100);
    }
    DK.dampf_gs = 0;
    dk(120);
    PRUEFE(dk_json("verdampft_ml") > 15 && dk_json("verdampft_ml") < 45);
    DK.nass = false;
    dk_fuellen();
}

// Dampf-Soll 40 bis 107 °C (heißes Wasser für Tee): Unter dem Siedepunkt gibt es weder Dampf noch Druck
static void test_warmwasser(void)
{
    const int32_t alt = g_einst[RR_E_SOLL_DAMPF];
    static const int SOLL[] = {40, 60, 95};
    for (int i = 0; i < 3; i++) {
        g_einst[RR_E_SOLL_DAMPF] = SOLL[i] * 100;
        tick(8000);
        dk_neu();
        dk_fuellen();
        for (int x = 0; x < 6; x++) dk_bezug(28, 60);
        DK.nass = true;                                          // was den Kessel hier auskühlt, ist kein Dampf
        for (int x = 0; x < 25; x++) dk_dampf(1.5, 30, 90);
        PRUEFE(!SONDE && dk_json("verdampft_ml") == 0);
        DK.nass = false;
        dk_fuellen();                                            // Heißwasser entnommen, die Platine füllt kalt nach
        for (int x = 0; x < 4; x++) {
            dk_fuellen();
            dk_bezug(28, 60);
        }
        PRUEFE(!VENTIL && !SONDE && dk_json("bezuege_kalt") == 0);
    }
    // Ein hängendes Füllventil fällt auch bei 60 °C auf
    g_einst[RR_E_SOLL_DAMPF] = 6000;
    tick(8000);
    dk_neu();
    dk(60);
    DK.kalt_ml_s = 5;
    for (int x = 0; x < 3; x++) dk_bezug(28, 90);
    printf("  Soll 60 °C, Füllventil 5 ml/s: %.1f K/min\n", dk_json("bezug_k_min"));
    PRUEFE(VENTIL);
    DK.kalt_ml_s = 0;
    dk_fuellen();
    PRUEFE(!VENTIL);

    // 122 → 60 → 122 °C mit Bezügen: Abkühlen und Aufheizen sind kein Dampf, der gezählte Stand bleibt
    g_einst[RR_E_SOLL_DAMPF] = 12200;
    tick(8000);
    dk_neu();
    dk_fuellen();
    DK.nass = true;
    for (int x = 0; x < 4; x++) dk_dampf(1.5, 25, 90);
    const double stand = dk_json("verdampft_ml");
    PRUEFE(stand > 100 && stand < 180);
    g_einst[RR_E_SOLL_DAMPF] = 6000;
    for (int x = 0; x < 45; x++) dk_bezug(x % 3 ? 0 : 28, 60);
    PRUEFE(DK.t < 100);
    g_einst[RR_E_SOLL_DAMPF] = 12200;
    for (int x = 0; x < 12; x++) dk_bezug(x % 3 ? 0 : 28, 60);
    PRUEFE(fabs(DK.t - 122) < 1 && !VENTIL && !SONDE && fabs(dk_json("verdampft_ml") - stand) < 5);
    // 105 °C ist Dampf, wenn auch wenig: das zählt
    g_einst[RR_E_SOLL_DAMPF] = 10500;
    dk(1500);
    const double vor = dk_json("verdampft_ml"), g = DK.verdampft;
    for (int x = 0; x < 5; x++) dk_dampf(0.4, 60, 90);          // kaum Druck, also wenig Dampf
    printf("  Soll 105 °C: %.0f g verdampft, gerechnet %.0f\n", DK.verdampft - g, dk_json("verdampft_ml") - vor);
    PRUEFE(fabs(dk_json("verdampft_ml") - vor - (DK.verdampft - g)) < 25 && !VENTIL);
    DK.nass = false;
    dk_fuellen();

    // Bei 60 °C gelernt (kleinere Halteleistung), dann 122 °C: Die Rechnung darf das nicht für Dampf halten
    g_einst[RR_E_SOLL_DAMPF] = 12200;
    tick(8000);
    dk_neu();
    static nwa_t w;
    memset(&w, 0, sizeof w);
    nwa_neu(&w);
    g_neben = &w;
    g_neben_m = (nln_modell_t){.tempo = 0.42f, .verzug = 4, .halten = 2.4f};
    DK.nass = true;
    for (int x = 0; x < 15; x++) dk_dampf(1.5, 25, 90);
    printf("  Bei 60 °C gelernt, Betrieb bei 122 °C: %.0f g verdampft, gerechnet %.0f\n", DK.verdampft, w.verdampft_g);
    PRUEFE(w.verdampft_g < DK.verdampft * 1.02);
    PRUEFE(w.verdampft_g > DK.verdampft * 0.75);
    g_neben = NULL;
    DK.nass = false;
    dk_fuellen();
    g_einst[RR_E_SOLL_DAMPF] = alt;
    tick(8000);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    g_vertrag = argv[1];
    char *vt = datei(argv[1]);
    if (!vt) return 2;
    for (int i = 0; i < RR_E_ANZAHL; i++) g_einst[i] = rr_einst_info((uint16_t)i)->werk;
    g_einst[RR_E_I_HEIZ_K_MA] = 4000;
    g_wand = 1796805720000LL;
    g_mono = 1000;
    n_regel_init(&R, senden, NULL, 0x0100, 10);
    rr_empfang_init(&g_emp);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = n_kern_regel_sendeweg(&R);
    pf.einstellungen_speichern = speichern_cb;
    char f[200] = "";
    K = n_kern_neu(vt, strlen(vt), "3", &pf, g_wand, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        return 2;
    }
    n_kern_einstellungen_laden(K, "{\"schema\":2}");   // wie nach einem Neustart von N: zählt einen Start
    n_kern_regel_anbinden(K, &R);
    g_st.zustand = RR_Z_STANDBY;
    g_st.strom_maschine_ma = 1000;
    g_st.druck[0] = g_st.druck[1] = g_st.druck[2] = RR_T_UNGUELTIG;
    g_st.t_kaffee = g_st.t_dampf = g_st.t_ntc3 = g_st.t_platine = 2100;
    g_st.waage_cg = INT32_MIN;
    g_st.pumpe_pwm = 0xFF;
    g_st.netz = RR_N_SCHALTER;
    tick(3000);
    test_schaltspiele();
    test_leck_fehler();
    test_heizstrom();
    test_waage_bezug();
    test_pflege_liter();
    test_nullpunkt_neustart();
    test_messfahrt();
    test_gesamtenergie();
    test_warnungen();
    test_speichern();
    test_flattern();
    test_fuellventil();
    test_zulauf();
    test_nachfuellen();
    test_warmwasser();
    test_waage_funk();
    printf("diag_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    n_kern_frei(K);
    free(vt);
    return fehler ? 1 : 0;
}
