// Host-Test: REST der Originalplatine (n_api_platine.c) gegen eine nachgebaute Platine mit eigener Software.
// Aufruf: api_platine_test <protokoll.json> <docs/plans/2026-12-22-api-platine.json>
//
// Nachgebaut sind Leitung, Zustände, Service mit seinen Zeitgrenzen und zwei Kessel mit Fühlern. Welche Heizung welchen Kessel heizt
// und welcher Fühler in welchem Kessel steckt, ist frei wählbar: So lassen sich vertauschte Stecker durchspielen.
// Service, Zuordnung und Werkswert laufen zusätzlich gegen den echten Regelkern (gesamt_regler.c, firmware/original/kern): „echt“.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "gesamt_regler.h"
#include "n_api_flash.h"
#include "n_api_platine.h"
#include "n_fehler_hilfe.h"
#include "n_intern.h"
#include "n_lernen_ablauf.h"
#include "n_mini.h"
#include "probe_mitschnitt.h"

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
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *p = calloc((size_t)n + 1, 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    return p;
}

// ---------------------------------------------------------------- nachgebaute Platine
typedef struct {
    bool lebt, lader, hoert, stumm;    // stumm = führt aus, antwortet aber nicht
    int32_t einst[RR_E_ANZAHL];
    uint8_t zustand, reset_ursache, sonde, tank, leck, protokoll, eingaenge;
    uint32_t aktiv, verriegelt;
    bool anzeige, hebel;
    rr_diag_t diag;
    int64_t start;                     // g_mono beim Einschalten
    double takt;                       // Abweichung, 0,01 = 1 % zu schnell
    // Kessel: Wasser, was der Heizkörper gerade abgibt (0..1), Fühler
    double t[2], p[2], tf[2];
    int heizt[2];                      // Heizung h heizt Kessel …, -1 = tut nichts
    int misst[2];                      // Fühler f steckt in Kessel …
    double tau_h, tau_f, zug;          // Verzögerung Heizkörper und Fühler, Abkühlen in K/s
    int mitschnitt;                    // Fühler folgen probe_mitschnitt.h statt dem Modell: 1 je Heizung, 2 ganzer Durchlauf
    double seit[2], grund[2], versatz; // s seit dem Einschalten der Heizung (< 0 = noch nie), Wert davor, Verschiebung danach
    bool lief[2];
    // Service
    int an;                            // laufender Ausgang, -1 = keiner
    int64_t an_bis, konto_leer, letzter_rahmen;
    double konto[2];                   // verbrauchte Heizzeit in s
    int aus_verluste;                  // so viele AUS gehen verloren
    int befehle, befehl_letzter, service_ein, ausgang_ein, ausgang_aus, frei_geschrieben;
    double heizzeit[2];                // insgesamt, zum Prüfen
} platine_t;

static platine_t P;
static n_regel_t R;
static n_kern_t *K;
static int64_t g_mono, g_wand;
static bool g_echt;                    // statt des Nachbaus der echte Regelkern
static rr_empfang_t g_emp;
static char *g_vertrag, *g_nv;         // g_nv = zuletzt gesicherte Einstellungen
static int g_gesichert;
static n_system_info_t g_info;

static const double RATE[2] = {0.33, 0.16};   // K/s

static void vom_stm(uint8_t typ, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    const size_t l = rr_rahmen_bauen(typ, 0, nutz, n, b);
    n_regel_rein(&R, b, l, g_mono);
}

static void antwort(uint8_t typ, uint8_t folge, uint8_t erg)
{
    const rr_antwort_t a = {typ, folge, erg};
    uint8_t n[8];
    if (!P.stumm) vom_stm(RR_ANTWORT, n, rr_pack_antwort(&a, n));
}

static void einst_antwort(uint16_t s, uint8_t erg)
{
    const rr_einst_info_t *i = rr_einst_info(s);
    const rr_einst_wert_t w = {s, P.einst[s], i->min, i->max, erg};
    uint8_t n[32];
    if (!P.stumm) vom_stm(RR_EINST, n, rr_pack_einst_wert(&w, n));
}

static int16_t fuehler(int f)
{
    return isnan(P.tf[f]) ? RR_T_UNGUELTIG : (int16_t)lround(P.tf[f] * 100);
}

static void stm_status(void)
{
    rr_status_t s;
    memset(&s, 0, sizeof s);
    s.laufzeit_ms = (uint32_t)((double)(g_mono - P.start) * (1 + P.takt));
    s.zustand = P.zustand;
    s.flags = (uint8_t)(RR_FL_SELBSTTEST_OK | (P.hoert ? RR_FL_VERBINDUNG : 0) | (P.anzeige ? RR_FL_ANZEIGE : 0) |
                        (P.einst[RR_E_KENNLINIE_BELEGT] == 1 ? RR_FL_KENNLINIE : 0) | (P.zustand == RR_Z_SERVICE ? RR_FL_SERVICE : 0));
    s.fehler_aktiv = P.aktiv | (P.einst[RR_E_KENNLINIE_BELEGT] == 1 ? 0 : 1u << RR_F_KEINE_KENNLINIE);
    s.fehler_verriegelt = P.verriegelt;
    s.t_kaffee = fuehler(0);
    s.t_dampf = fuehler(1);
    s.t_ntc3 = s.t_platine = RR_T_UNGUELTIG;
    s.soll_kaffee = (int16_t)P.einst[RR_E_SOLL_KAFFEE];
    s.soll_dampf = (int16_t)P.einst[RR_E_SOLL_DAMPF];
    s.ausgaenge = P.an >= 0 ? (uint8_t)(1u << P.an) : 0;
    s.eingaenge = P.hebel ? 1u << RR_I_HEBEL : 0;
    s.sonde_kessel = P.sonde;
    s.sonde_tank = P.tank;
    s.leck = P.leck;
    s.druck[0] = s.druck[1] = s.druck[2] = RR_T_UNGUELTIG;
    s.strom_maschine_ma = RR_U16_UNGUELTIG;
    s.waage_cg = INT32_MIN;
    uint8_t n[RR_NUTZ_MAX];
    vom_stm(RR_STATUS, n, rr_pack_status(&s, n));
    if ((g_mono / 100) % 5) return;
    rr_roh_t r;
    memset(&r, 0, sizeof r);
    r.r_ntc[0] = isnan(P.tf[0]) ? UINT32_MAX : 50800;
    r.r_ntc[1] = isnan(P.tf[1]) ? 0 : 43800;
    r.sonde_hub[0] = 812;
    r.sonde_hub[1] = RR_U16_UNGUELTIG;
    vom_stm(RR_ROH, n, rr_pack_roh(&r, n));
}

static void lader_meldet(void)
{
    rr_lader_antwort_t a;
    memset(&a, 0, sizeof a);
    a.version = 1;
    uint8_t n[RR_NUTZ_MAX];
    vom_stm(RR_LADER_ANTWORT, n, rr_pack_lader_antwort(&a, n));
}

// Regeln von M1 für den Service: eine Last auf einmal, Heizung 2 s, sonst 5 s je Befehl, je Heizung höchstens 10 s bis 50 s Pause
static uint8_t ausgang(int nr, bool an)
{
    if (P.zustand != RR_Z_SERVICE) return RR_FALSCHER_ZUSTAND;
    if (!an) {
        P.ausgang_aus++;
        if (P.an == nr) P.an = -1;
        return RR_OK;
    }
    if (P.verriegelt) return RR_FEHLER_AKTIV;
    if (P.an >= 0 && P.an != nr) return RR_ABGELEHNT;
    if (P.hebel && nr != RR_A_PUMPE) return RR_URSACHE_BESTEHT;   // Pumpe: E61, H11
    if (nr >= RR_A_SSR_KAFFEE) {       // beide Fühler gültig und unter 90 °C: vertauscht gilt die Grenze so trotzdem
        for (int f = 0; f < 2; f++)
            if (isnan(P.tf[f]) || P.tf[f] >= 90) return RR_URSACHE_BESTEHT;
        if (P.sonde != RR_S_NASS) return RR_URSACHE_BESTEHT;
        if (P.konto[nr - RR_A_SSR_KAFFEE] >= 10) return RR_GRENZE;
    } else {
        const bool behaelter = P.einst[RR_E_WASSERQUELLE] == 1;
        if (nr == (behaelter ? RR_A_FESTWASSER : RR_A_TANKVENTIL)) return RR_ABGELEHNT;
        if (behaelter && P.tank != RR_S_NASS) return RR_URSACHE_BESTEHT;
        if (nr == RR_A_FUELLVENTIL && P.sonde != RR_S_TROCKEN) return RR_URSACHE_BESTEHT;
    }
    P.ausgang_ein++;
    P.an = nr;
    P.an_bis = g_mono + (nr >= RR_A_SSR_KAFFEE ? 2000 : 5000);
    return RR_OK;
}

static uint8_t stm_befehl(uint8_t b, int32_t a)
{
    P.befehle++;
    P.befehl_letzter = b;
    switch (b) {
    case RR_B_QUITTIEREN: {
        const uint32_t m = a ? 1u << a : ~0u;
        const bool besteht = P.aktiv & P.verriegelt & m;
        P.verriegelt &= ~(m & ~P.aktiv);
        if (!P.verriegelt && P.zustand == RR_Z_FEHLER) P.zustand = RR_Z_STANDBY;
        return besteht ? RR_URSACHE_BESTEHT : RR_OK;
    }
    case RR_B_SERVICE:
        if (a != 0 && a != 1) return RR_GRENZE;
        if (P.verriegelt) return RR_FEHLER_AKTIV;
        if (P.zustand != (a ? RR_Z_STANDBY : RR_Z_SERVICE)) return RR_FALSCHER_ZUSTAND;
        P.zustand = a ? RR_Z_SERVICE : RR_Z_STANDBY;
        P.an = -1;
        if (a) P.service_ein++;
        return RR_OK;
    case RR_B_AUSGANG: return ausgang(a >> 8, a & 1);
    case RR_B_WERKSEINSTELLUNG:
        if (P.zustand != RR_Z_STANDBY) return RR_FALSCHER_ZUSTAND;
        for (int i = 0; i < RR_E_ANZAHL; i++) P.einst[i] = rr_einst_info((uint16_t)i)->werk;
        return RR_OK;
    case RR_B_NEUSTART: P.start = g_mono; return RR_OK;
    default: return RR_OK;
    }
}

static void stm_verarbeiten(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    if (!P.lebt || P.lader || !P.hoert) return;
    P.letzter_rahmen = g_mono;
    if (typ == RR_HALLO) {
        antwort(RR_HALLO, folge, RR_OK);
        const rr_hallo_antwort_t h = {.fw_version = 0x0100, .bild_crc = 0x12345678, .reset_ursache = P.reset_ursache, .einst_version = 1,
                                      .protokoll = P.protokoll, .geraet = RR_G_ORIGINALPLATINE};
        uint8_t b[32];
        vom_stm(RR_HALLO_ANTWORT, b, rr_pack_hallo_antwort(&h, b));
    } else if (typ == RR_DIAG_LESEN) {
        uint8_t b[RR_NUTZ_MAX];
        vom_stm(RR_DIAG, b, rr_pack_diag(&P.diag, b));
    } else if (typ == RR_EINST_LESEN) {
        uint16_t s;
        rr_unpack_einst_lesen(nutz, n, &s);
        einst_antwort(s, RR_OK);
    } else if (typ == RR_EINST_SCHREIBEN) {
        uint16_t s;
        int32_t w;
        rr_unpack_einst_schreiben(nutz, n, &s, &w);
        const rr_einst_info_t *i = rr_einst_info(s);
        uint8_t erg = w < i->min || w > i->max ? RR_GRENZE : RR_OK;
        if (s == RR_E_KENNLINIE_BELEGT) {
            if (P.zustand != RR_Z_STANDBY) erg = RR_FALSCHER_ZUSTAND;   // or_einst.c
            if (w == 1) P.frei_geschrieben++;
        }
        if (erg == RR_OK) P.einst[s] = w;
        einst_antwort(s, erg);
    } else if (typ == RR_BEFEHL) {
        uint8_t b;
        int32_t a;
        rr_unpack_befehl(nutz, n, &b, &a);
        if (b == RR_B_AUSGANG && !(a & 1) && P.aus_verluste > 0) {
            P.aus_verluste--;
            return;
        }
        antwort(RR_BEFEHL, folge, stm_befehl(b, a));
    }
}

static void senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (g_echt) return regler_rein(d, n);
    for (size_t i = 0; i < n; i++)
        if (rr_empfang_byte(&g_emp, d[i])) {
            uint8_t nutz[RR_NUTZ_MAX];
            const uint8_t typ = g_emp.typ, folge = g_emp.folge;
            const size_t nn = g_emp.nutz_n;
            memcpy(nutz, g_emp.nutz, nn);
            stm_verarbeiten(typ, folge, nutz, nn);
        }
}

static void mitschnitt_folgen(double dt)
{
    typedef struct { const int16_t *d; int n; } spur_t;
    static const spur_t ALLE[2][2] = {
        {{PROBE_KAFFEE, sizeof PROBE_KAFFEE / 2}, {PROBE_DAMPF, sizeof PROBE_DAMPF / 2}},
        {{PROBE_GANZ_KAFFEE, sizeof PROBE_GANZ_KAFFEE / 2}, {PROBE_GANZ_DAMPF, sizeof PROBE_GANZ_DAMPF / 2}}};
    const spur_t *M = ALLE[P.mitschnitt - 1];
    for (int h = 0; h < 2; h++) {
        const bool an = P.an == RR_A_SSR_KAFFEE + (P.mitschnitt == 2 ? 0 : h) && P.heizt[h] >= 0;
        if (an && !P.lief[h] && (P.mitschnitt == 1 || P.seit[h] < 0)) {   // erneut geheizt: von hier aus
            P.grund[h] = P.tf[h];
            P.seit[h] = 0;
        }
        P.lief[h] = an;
        if (P.seit[h] < 0) continue;
        P.seit[h] += dt;
        const double s = P.seit[h] + (P.seit[h] > 25 ? P.versatz : 0);   // nach dem Höchstwert von Kaffee
        const int i = s < M[h].n - 1 ? (int)s : M[h].n - 1;
        P.tf[h] = P.grund[h] + M[h].d[i] / 100.0;
    }
}

static void kessel(double dt)
{
    if (P.an >= 0 && g_mono >= P.an_bis) P.an = -1;
    if (P.zustand == RR_Z_SERVICE && g_mono - P.letzter_rahmen > 1000) {
        P.zustand = RR_Z_STANDBY;
        P.an = -1;
    }
    double soll[2] = {0, 0};
    for (int h = 0; h < 2; h++) {
        const bool an = P.an == RR_A_SSR_KAFFEE + h;
        if (an) {
            P.heizzeit[h] += dt;
            P.konto[h] += dt;
            P.konto_leer = g_mono + 50000;
            if (P.konto[h] >= 10.05) P.an = -1;
            if (P.heizt[h] >= 0) soll[P.heizt[h]] = 1;
        }
    }
    if (P.an < 0 && g_mono >= P.konto_leer) P.konto[0] = P.konto[1] = 0;
    for (int i = 0; i < 2; i++) {
        P.p[i] += (soll[i] - P.p[i]) * dt / P.tau_h;
        P.t[i] += (RATE[i] * P.p[i] - P.zug) * dt;
    }
    if (P.mitschnitt) return mitschnitt_folgen(dt);
    for (int f = 0; f < 2; f++)
        if (!isnan(P.tf[f])) P.tf[f] += (P.t[P.misst[f]] - P.tf[f]) * dt / P.tau_f;
}

static void tick(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        g_mono += 10;
        g_wand += 10;
        if (g_echt) {
            uint8_t b[256];
            n_regel_rein(&R, b, regler_takt(b, sizeof b), g_mono);
        } else {
            kessel(0.01);
            if (P.lebt && P.lader && g_mono % 500 == 0) lader_meldet();
            if (P.lebt && !P.lader && g_mono % 100 == 0) stm_status();
        }
        n_regel_schritt(&R, g_mono);
        if (g_mono % 200 == 0) n_kern_schritt(K, g_wand);
    }
}

static void platine_neu(void)          // fabrikneu bespielt, Kessel kalt und voll
{
    memset(&P, 0, sizeof P);
    P.lebt = P.hoert = P.anzeige = true;
    for (int i = 0; i < RR_E_ANZAHL; i++) P.einst[i] = rr_einst_info((uint16_t)i)->werk;
    P.zustand = RR_Z_STANDBY;
    P.reset_ursache = 1;
    P.protokoll = RR_VERSION;
    P.sonde = P.tank = RR_S_NASS;
    P.leck = RR_S_AUS;
    P.start = g_mono;
    P.t[0] = P.tf[0] = 22;
    P.t[1] = P.tf[1] = 23;
    P.heizt[0] = P.misst[0] = 0;
    P.heizt[1] = P.misst[1] = 1;
    P.tau_h = 8;
    P.tau_f = 4;
    P.an = -1;
    P.diag.takt_max_us = 5200;
    P.diag.stapel_frei = 420;
}

static void platine_neustart(void)     // Netz aus und an: Einstellungen und Kessel bleiben
{
    P.start = g_mono;
    P.zustand = RR_Z_STANDBY;
    P.an = -1;
}

// ---------------------------------------------------------------- ESP
static void sichern(void *ctx, const char *json)
{
    (void)ctx;
    free(g_nv);
    g_nv = strdup(json);
    g_gesichert++;
}
static void info(void *ctx, n_system_info_t *i)
{
    (void)ctx;
    *i = g_info;
}

static void esp_start(bool board)      // mit dem, was in g_nv steht
{
    n_kern_frei(K);
    n_regel_init(&R, senden, NULL, 0x0100, 10);
    if (board) R.geraet_vorgabe = RR_G_ORIGINALPLATINE;
    rr_empfang_init(&g_emp);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = n_kern_regel_sendeweg(&R);
    pf.einstellungen_speichern = sichern;
    pf.system_info = info;
    char f[200] = "";
    K = n_kern_neu(g_vertrag, strlen(g_vertrag), "3", &pf, g_wand, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        exit(2);
    }
    if (g_nv) {
        char *nv = strdup(g_nv);
        n_kern_einstellungen_laden(K, nv);
        free(nv);
    }
    n_kern_regel_anbinden(K, &R);
}

static void alles_neu(void)
{
    free(g_nv);
    g_nv = NULL;
    g_gesichert = 0;
    memset(&g_info, 0, sizeof g_info);
    g_info.platine_wahl = "auto";
    platine_neu();
    esp_start(true);
    tick(4000);
}

static void esp_neustart(void)         // geplant: vorher gesichert
{
    nk_einstellungen_speichern(K);
    esp_start(true);
}

static uint8_t echt_flags(void) { return R.status.flags; }

// ---------------------------------------------------------------- REST
static int g_status;
static char g_text[60000];
static cJSON *g_j;                     // letzte Antwort

// quelle NULL = web. Aufträge laufen bis zur Antwort durch, wie web.c es tut
static cJSON *rest_von(const char *quelle, const char *methode, const char *pfad, const char *koerper)
{
    char p[80];
    snprintf(p, sizeof p, "/api/v1/%s", pfad);
    n_json_t j;
    nj_init(&j, 1024);
    g_status = n_kern_api(K, methode, p, NULL, koerper, koerper ? strlen(koerper) : 0, quelle ? quelle : "web", &j);
    if (g_status == 202) {
        const uint32_t id = n_kern_regel_job(K);
        g_status = 0;
        for (int i = 0; i < 200 && !g_status; i++) {
            tick(10);
            g_status = n_kern_regel_job_antwort(K, id, &j);
        }
    }
    snprintf(g_text, sizeof g_text, "%s", j.p);
    nj_frei(&j);
    cJSON_Delete(g_j);
    return g_j = cJSON_Parse(g_text);
}
static cJSON *hole(const char *pfad) { return rest_von(NULL, "GET", pfad, NULL); }
static cJSON *sende(const char *pfad, const char *koerper) { return rest_von(NULL, "POST", pfad, koerper); }

static const cJSON *an(const cJSON *o, const char *pfad)   // „a.b.2“
{
    char t[120];
    snprintf(t, sizeof t, "%s", pfad);
    char *rest = t;
    for (char *s; o && (s = strsep(&rest, ".")) != NULL;)
        o = cJSON_IsArray(o) ? cJSON_GetArrayItem(o, atoi(s)) : cJSON_GetObjectItemCaseSensitive(o, s);
    return o;
}
static bool ist(const char *pfad, const char *text)
{
    const cJSON *x = an(g_j, pfad);
    return text ? cJSON_IsString(x) && strcmp(x->valuestring, text) == 0 : cJSON_IsNull(x);
}
static double zahl_an(const char *pfad)
{
    const cJSON *x = an(g_j, pfad);
    return cJSON_IsNumber(x) ? x->valuedouble : NAN;
}
static bool wahr(const char *pfad) { return cJSON_IsTrue(an(g_j, pfad)); }
static bool sagt(const char *teil)     // Fehlertext enthält
{
    const cJSON *x = an(g_j, "fehler");
    const bool ja = cJSON_IsString(x) && strstr(x->valuestring, teil);
    if (!ja) printf("  statt „%s“: %d %s\n", teil, g_status, g_text);
    return ja;
}

static const cJSON *der_fehler(int nr)
{
    hole("platine/fehler");
    const cJSON *x;
    cJSON_ArrayForEach(x, an(g_j, "fehler")) if ((int)an(x, "nr")->valuedouble == nr) return x;
    return NULL;
}
static bool fehler_ist(int nr, const char *zustand, int anzahl)
{
    const cJSON *x = der_fehler(nr);
    const bool ja = x && strcmp(an(x, "zustand")->valuestring, zustand) == 0 && (int)an(x, "anzahl")->valuedouble == anzahl;
    if (!ja) printf("  %d: %s, %g mal\n", nr, x ? an(x, "zustand")->valuestring : "fehlt", x ? an(x, "anzahl")->valuedouble : 0);
    return ja;
}
static bool verlauf_ist(int i, int nr, const char *art)
{
    const cJSON *x = cJSON_GetArrayItem(an(g_j, "verlauf"), i);
    return x && (int)an(x, "nr")->valuedouble == nr && strcmp(an(x, "art")->valuestring, art) == 0;
}

static const cJSON *der_schritt(const char *id)
{
    hole("platine/einrichtung");
    const cJSON *x;
    cJSON_ArrayForEach(x, an(g_j, "schritte")) if (strcmp(an(x, "id")->valuestring, id) == 0) return x;
    return NULL;
}
static bool schritt_ist(const char *id, const char *stand, const char *text)   // text NULL = egal
{
    const cJSON *x = der_schritt(id);
    const cJSON *t = x ? an(x, "text") : NULL;
    const bool ja = x && strcmp(an(x, "stand")->valuestring, stand) == 0 && (!text || (cJSON_IsString(t) && strstr(t->valuestring, text)));
    if (!ja) printf("  %s: %s, „%s“\n", id, x ? an(x, "stand")->valuestring : "fehlt", cJSON_IsString(t) ? t->valuestring : "null");
    return ja;
}
// Was die Seite im Schritt „ausgaenge“ abhakt: offen, geprueft oder voll; NULL = gibt es bei dieser Wasserquelle nicht
static bool geprueft_ist(const char *ausgang_name, const char *soll)
{
    const cJSON *x = der_schritt("ausgaenge");
    const cJSON *g = x ? cJSON_GetObjectItemCaseSensitive(an(x, "geprueft"), ausgang_name) : NULL;
    const bool ja = g && (soll ? cJSON_IsString(g) && strcmp(g->valuestring, soll) == 0 : cJSON_IsNull(g));
    if (!ja) printf("  geprueft.%s: %s\n", ausgang_name, cJSON_IsString(g) ? g->valuestring : g ? "null" : "fehlt");
    return ja;
}
static int einrichten(const char *id, const char *ergebnis)
{
    char b[96];
    snprintf(b, sizeof b, "{\"schritt\":\"%s\",\"ergebnis\":\"%s\"}", id, ergebnis);
    sende("platine/einrichtung", b);
    return g_status;
}
static int schalte(const char *ausgang_name, bool ein)
{
    char b[96];
    snprintf(b, sizeof b, "{\"ausgang\":\"%s\",\"an\":%s}", ausgang_name, ein ? "true" : "false");
    sende("platine/service/ausgang", b);
    return g_status;
}
static int service(bool ein)
{
    sende("platine/service", ein ? "{\"an\":true}" : "{\"an\":false}");
    return g_status;
}
static int quittiere(int nr)
{
    char b[32];
    snprintf(b, sizeof b, "{\"nr\":%d}", nr);
    sende("platine/fehler/quittieren", b);
    return g_status;
}

// ---------------------------------------------------------------- Vergleich mit der API-Datei
static int g_abw;
static bool g_laut;
static void abweichung(const char *pfad, const char *was)
{
    g_abw++;
    if (g_laut) printf("  %s: %s\n", pfad, was);
}

// Null steht nur für Werte, die es ohne Verbindung nicht gibt, und an diesen Stellen
static bool darf_null(const char *pfad, bool verbunden)
{
    static const char *const IMMER[] = {"display.rahmen", "schritt", "text", "zuletzt", "zeit", "roh.1", "grund_text", "abweichung_promille",
                                        "vorschlag", "korrektur",
                                        "laeuft", "grund", "modell", "alt", "wartet"};
    if (!verbunden && strncmp(pfad, "GET platine/diagnose", 20) == 0) return true;
    if (strcmp(pfad, "GET platine/mini.version") == 0 || strcmp(pfad, "GET platine/mini.ergebnis") == 0) return true;
    const size_t n = strlen(pfad);
    for (size_t i = 0; i < sizeof IMMER / sizeof IMMER[0]; i++) {
        const size_t m = strlen(IMMER[i]);
        if (n > m && strcmp(pfad + n - m, IMMER[i]) == 0 && pfad[n - m - 1] == '.') return true;
    }
    return false;
}

static void vergleiche(const cJSON *b, const cJSON *x, const char *pfad, bool verbunden)
{
    char p[200];
    if (cJSON_IsNull(x)) {
        if (!darf_null(pfad, verbunden)) abweichung(pfad, "null");
        return;
    }
    if (cJSON_IsNull(b)) {             // im Beispiel null: Text
        if (!cJSON_IsString(x)) abweichung(pfad, "kein Text");
        return;
    }
    if (cJSON_IsBool(b) ? !cJSON_IsBool(x) : (b->type & 0xFF) != (x->type & 0xFF)) {
        abweichung(pfad, "anderer Typ");
        return;
    }
    if (cJSON_IsNumber(b) && b->valuedouble == floor(b->valuedouble) && x->valuedouble != floor(x->valuedouble)) abweichung(pfad, "keine ganze Zahl");
    const cJSON *c;
    if (cJSON_IsObject(b)) {
        cJSON_ArrayForEach(c, b) {
            if (c->string[0] == '_') continue;
            snprintf(p, sizeof p, "%s.%s", pfad, c->string);
            const cJSON *y = cJSON_GetObjectItemCaseSensitive(x, c->string);
            if (y) vergleiche(c, y, p, verbunden);
            else if (!cJSON_GetObjectItemCaseSensitive(c, "_nur")) abweichung(p, "fehlt");
        }
        cJSON_ArrayForEach(c, x) {
            snprintf(p, sizeof p, "%s.%s", pfad, c->string);
            if (!cJSON_GetObjectItemCaseSensitive(b, c->string)) abweichung(p, "zu viel");
        }
    } else if (cJSON_IsArray(b)) {
        int i = 0;
        cJSON_ArrayForEach(c, x) {
            const cJSON *v = b->child, *y, *id = cJSON_GetObjectItemCaseSensitive(c, "id");
            cJSON_ArrayForEach(y, b) {   // Listen mit Kennung: gegen den Eintrag mit derselben
                const cJSON *z = cJSON_GetObjectItemCaseSensitive(y, "id");
                if (id && z && strcmp(z->valuestring, id->valuestring) == 0) v = y;
            }
            snprintf(p, sizeof p, "%s.%d", pfad, i++);
            if (v) vergleiche(v, c, p, verbunden);
        }
    }
}

static cJSON *g_api;
static int abweichungen(const char *weg, const cJSON *x, bool verbunden)
{
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(g_api, weg), "antwort");
    g_abw = 0;
    if (!b || !x) return 1000;
    vergleiche(b, x, weg, verbunden);
    return g_abw;
}
// Die Anfrage aus der API-Datei, ohne die Erklärungen
static const char *anfrage(const char *weg)
{
    static char t[200];
    cJSON *a = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(g_api, weg), "anfrage"), true);
    for (cJSON *c = a ? a->child : NULL, *n; c; c = n) {
        n = c->next;
        if (c->string[0] == '_') cJSON_Delete(cJSON_DetachItemViaPointer(a, c));
    }
    cJSON_PrintPreallocated(a, t, sizeof t, false);
    cJSON_Delete(a);
    return t;
}
#define WIE_API(weg, verb) (g_laut = true, abweichungen(weg, g_j, verb) == 0)

static void test_api_datei(void)
{
    alles_neu();
    P.aktiv = P.verriegelt = 1u << RR_F_NTC_KAFFEE;
    tick(12000);
    uint8_t seite[8];                  // die Nachbau-Platine meldet die Seite nicht von selbst
    const rr_anzeige_t z = {RR_ANZ_SEITE, 7, 0};
    vom_stm(RR_ANZEIGE, seite, rr_pack_anzeige(&z, seite));
    hole("platine/diagnose");
    PRUEFE(g_status == 200 && WIE_API("GET platine/diagnose", true));
    // Gegenprobe: Der Vergleich findet fehlende, überzählige und falsche Felder
    g_laut = false;
    cJSON *x = cJSON_Duplicate(g_j, true);
    cJSON_DeleteItemFromObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(x, "reset"), "zahl");
    PRUEFE(abweichungen("GET platine/diagnose", x, true) == 1);
    cJSON_AddNumberToObject(cJSON_GetObjectItemCaseSensitive(x, "reset"), "zahl", 1.5);
    PRUEFE(abweichungen("GET platine/diagnose", x, true) == 1);
    cJSON_ReplaceItemInObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(x, "reset"), "zahl", cJSON_CreateString("1"));
    PRUEFE(abweichungen("GET platine/diagnose", x, true) == 1);
    cJSON_ReplaceItemInObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(x, "reset"), "zahl", cJSON_CreateNull());
    PRUEFE(abweichungen("GET platine/diagnose", x, true) == 1 && abweichungen("GET platine/diagnose", x, false) == 0);
    cJSON_AddTrueToObject(x, "neu");
    PRUEFE(abweichungen("GET platine/diagnose", x, true) == 2);
    cJSON_Delete(x);

    // Ohne Sender (hier läuft leitung.c nicht) gibt es keine Auskunft, mit ihm eine wie in der Datei
    hole("platine/mini");
    PRUEFE(g_status == 503);
    nmi_t *mini = nmi_neu(K, &R);
    hole("platine/mini");
    PRUEFE(g_status == 200 && WIE_API("GET platine/mini", true));
    sende("platine/mini", anfrage("POST platine/mini"));
    PRUEFE(g_status == 409);
    nmi_frei(mini);
    hole("platine/mini");
    PRUEFE(g_status == 503);

    hole("platine/fehler");
    PRUEFE(g_status == 200 && WIE_API("GET platine/fehler", true));
    P.aktiv = 0;
    tick(300);
    sende("platine/fehler/quittieren", anfrage("POST platine/fehler/quittieren"));
    PRUEFE(g_status == 200 && WIE_API("POST platine/fehler/quittieren", true));
    P.verriegelt = 0;
    tick(300);
    sende("platine/service", anfrage("POST platine/service"));
    PRUEFE(g_status == 200 && wahr("an") && WIE_API("POST platine/service", true));
    sende("platine/service/ausgang", anfrage("POST platine/service/ausgang"));
    PRUEFE(g_status == 200 && zahl_an("rest_ms") == 5000 && WIE_API("POST platine/service/ausgang", true));
    PRUEFE(service(false) == 200 && WIE_API("POST platine/service", true));
    hole("platine/einrichtung");
    PRUEFE(g_status == 200 && WIE_API("GET platine/einrichtung", true));
    PRUEFE(cJSON_GetArraySize(an(g_j, "schritte")) == 8);
    sende("platine/einrichtung", anfrage("POST platine/einrichtung"));
    PRUEFE(g_status == 200 && WIE_API("POST platine/einrichtung", true));

    // Ohne Verbindung: überall 200 mit null, keine Felder weniger
    P.lebt = false;
    tick(3000);
    hole("platine/diagnose");
    PRUEFE(g_status == 200 && WIE_API("GET platine/diagnose", false));
    PRUEFE(ist("laufzeit_s", NULL) && ist("tank", NULL) && ist("fuehler.0.grad", NULL) && !wahr("esp.verbunden"));
    hole("platine/fehler");
    PRUEFE(g_status == 200 && WIE_API("GET platine/fehler", false));
    hole("platine/einrichtung");
    PRUEFE(g_status == 200 && WIE_API("GET platine/einrichtung", false));
    PRUEFE(service(true) == 503 && quittiere(0) == 503 && schalte("pumpe", true) == 503);

    // Falsche Anfragen
    P.lebt = true;
    tick(3000);
    static const char *const FALSCH[][2] = {
        {"platine/fehler/quittieren", "{}"}, {"platine/fehler/quittieren", "{\"nr\":28}"}, {"platine/fehler/quittieren", "{\"nr\":108}"},
        {"platine/fehler/quittieren", "{\"nr\":-1}"}, {"platine/fehler/quittieren", "{\"nr\":1.5}"}, {"platine/fehler/quittieren", "[1]"},
        {"platine/service", "{}"}, {"platine/service", "{\"an\":1}"}, {"platine/service", NULL},
        {"platine/service/ausgang", "{\"an\":true}"}, {"platine/service/ausgang", "{\"ausgang\":\"tuer\",\"an\":true}"},
        {"platine/service/ausgang", "{\"ausgang\":\"pumpe\"}"}, {"platine/takt", "{\"uebernehmen\":false}"}, {"platine/takt", "{}"},
        {"platine/einrichtung", "{\"schritt\":\"x\",\"ergebnis\":\"fertig\"}"}, {"platine/einrichtung", "{\"schritt\":\"display\"}"},
        {"platine/einrichtung", "{\"schritt\":\"display\",\"ergebnis\":\"starten\"}"}};
    const int vor = P.befehle;
    for (size_t i = 0; i < sizeof FALSCH / sizeof FALSCH[0]; i++) {
        sende(FALSCH[i][0], FALSCH[i][1]);
        if (g_status != 400 || !an(g_j, "fehler")) printf("  %s %s: %d\n", FALSCH[i][0], FALSCH[i][1] ? FALSCH[i][1] : "-", g_status);
        PRUEFE(g_status == 400 && cJSON_IsString(an(g_j, "fehler")));
    }
    PRUEFE(P.befehle == vor);
    rest_von(NULL, "POST", "platine/diagnose", "{}");
    PRUEFE(g_status == 405);
    hole("platine/service");
    PRUEFE(g_status == 405);
    hole("platine/quatsch");
    PRUEFE(g_status == 404);
}

// ---------------------------------------------------------------- Fehler
static void test_kernfehler(void)
{
    alles_neu();
    const int64_t jetzt = g_wand / 1000;
    for (int nr = 1; nr <= 27; nr++) {
        const n_fehler_hilfe_t *h = n_fehler_hilfe(nr);
        if (nr == RR_F_KEINE_KENNLINIE) continue;   // steht ab Werk an, siehe unten
        const cJSON *x = der_fehler(nr);
        PRUEFE(h->moeglich ? x != NULL && fehler_ist(nr, "frei", 0) && cJSON_IsNull(an(der_fehler(nr), "zuletzt")) : x == NULL);
        P.aktiv = P.verriegelt = 1u << nr;
        tick(300);
        PRUEFE(fehler_ist(nr, "aktiv", 1) && verlauf_ist(0, nr, "gekommen"));
        x = der_fehler(nr);
        PRUEFE(an(x, "zuletzt")->valuedouble >= (double)jetzt && cJSON_IsTrue(an(x, "quittierbar")) == h->quittierbar);
        int n = 0;
        while (h->werte[n]) n++;
        PRUEFE(cJSON_GetArraySize(an(x, "werte")) == n || nr == RR_F_NEUSTART);
        PRUEFE(quittiere(nr) == 200 && !wahr("quittiert") && cJSON_GetArraySize(an(g_j, "noch_aktiv")) == 1 && zahl_an("noch_aktiv.0") == nr);
        P.aktiv = 0;
        tick(300);
        PRUEFE(fehler_ist(nr, "verriegelt", 1));
        PRUEFE(quittiere(nr) == 200 && wahr("quittiert") && cJSON_GetArraySize(an(g_j, "noch_aktiv")) == 0);
        tick(300);
        PRUEFE(fehler_ist(nr, "frei", 1) && verlauf_ist(0, nr, "quittiert"));
    }
    // F21 ist ab Werk aktiv und geht mit der Freigabe von selbst
    PRUEFE(fehler_ist(RR_F_KEINE_KENNLINIE, "aktiv", 1));
    // Zwei zugleich, alle quittieren: Was bleibt, steht da
    P.aktiv = 1u << RR_F_NTC_DAMPF;
    P.verriegelt = 1u << RR_F_NTC_DAMPF | 1u << RR_F_FUELLZEIT;
    tick(300);
    PRUEFE(quittiere(0) == 200 && !wahr("quittiert") && zahl_an("noch_aktiv.0") == RR_F_NTC_DAMPF);
    tick(300);
    PRUEFE(fehler_ist(RR_F_FUELLZEIT, "frei", 2) && fehler_ist(RR_F_NTC_DAMPF, "aktiv", 2));

    // Neustart des ESP: Anzahl und Verlauf bleiben, der stehende Fehler zählt nicht noch einmal
    esp_neustart();
    tick(4000);
    PRUEFE(fehler_ist(RR_F_NTC_DAMPF, "aktiv", 2) && fehler_ist(RR_F_FUELLZEIT, "frei", 2) && verlauf_ist(0, RR_F_FUELLZEIT, "quittiert"));
    // Neustart der Platine: Der Fehler ist nicht quittiert worden, er ist gegangen
    P.aktiv = P.verriegelt = 0;
    platine_neustart();
    tick(2000);
    PRUEFE(fehler_ist(RR_F_NTC_DAMPF, "frei", 2) && verlauf_ist(0, RR_F_NTC_DAMPF, "gegangen"));

    // Flattern: Der Verlauf bleibt begrenzt, der Flash wird geschont, die Antwort bleibt vollständig
    // Eine Stunde dasselbe Flattern: ein eiliges Sichern, sonst alle 10 min (Platinen-API und Diagnose zusammen)
    g_gesichert = 0;
    for (int i = 0; i < 1800; i++) {
        P.aktiv = P.verriegelt = i % 2 ? 0 : 1u << RR_F_SONDE;
        tick(2000);
    }
    PRUEFE(g_gesichert >= 5 && g_gesichert <= 8);
    PRUEFE(der_fehler(RR_F_SONDE) && an(der_fehler(RR_F_SONDE), "anzahl")->valuedouble == 901);
    PRUEFE(cJSON_GetArraySize(an(g_j, "verlauf")) == 48);
}

static const char *warnung(const char *id)   // Text der Warnung oder NULL
{
    hole("regel/diagnose");
    const cJSON *x;
    cJSON_ArrayForEach(x, an(g_j, "warnungen")) if (!strcmp(an(x, "id")->valuestring, id)) return an(x, "text")->valuestring;
    return NULL;
}
// an der Maschine: „F01 8 ×, F02 8 ×, F21 4 ×“ und „Regelrechner 7“ aus kurzen Aussetzern, Einrichtung und Updates
static void test_warnungen(void)
{
    const uint32_t ntc = 1u << RR_F_NTC_KAFFEE | 1u << RR_F_NTC_DAMPF;
    alles_neu();
    for (int i = 0; i < 6; i++) {          // ein Aussetzer unter 0,5 s verriegelt nicht: nur im Verlauf
        P.aktiv = ntc;
        tick(100);
        P.aktiv = 0;
        P.einst[RR_E_KENNLINIE_BELEGT] = i % 2;
        tick(2000);
    }
    PRUEFE(!warnung("diag_fehler") && fehler_ist(RR_F_NTC_KAFFEE, "frei", 6));
    for (int i = 0; i < 4; i++) {
        PRUEFE(!warnung("diag_fehler"));
        P.aktiv = ntc;
        tick(300);
        P.verriegelt = ntc;
        tick(300);
        P.aktiv = P.verriegelt = 0;
        tick(2000);
    }
    const char *t = warnung("diag_fehler");
    printf("  %s\n", t ? t : "keine Warnung");
    PRUEFE(t && strstr(t, "F01 4 ×") && strstr(t, "F02 4 ×") && !strstr(t, "F21") && !strstr(t, "Regelrechner") && strlen(t) < 110);

    alles_neu();
    P.reset_ursache = 4;                   // Update oder Neustart auf Befehl
    for (int i = 0; i < 5; i++) {
        P.lebt = false;                    // während des Updates still
        tick(4000);
        P.lebt = true;
        platine_neustart();
        tick(15000);
    }
    PRUEFE(!warnung("diag_neustarts"));
    hole("regel/diagnose");
    PRUEFE(zahl_an("neustarts.stm32_ursachen.software") == 5 && zahl_an("neustarts.stm32_ursachen.unbekannt") == 0);
    P.reset_ursache = 3;                   // Watchdog
    for (int i = 0; i < 4; i++) {
        PRUEFE(!warnung("diag_neustarts"));
        P.lebt = false;                    // während des Updates still
        tick(4000);
        P.lebt = true;
        platine_neustart();
        tick(15000);
    }
    t = warnung("diag_neustarts");
    printf("  %s\n", t ? t : "keine Warnung");
    PRUEFE(t && strstr(t, "Hauptplatine") && strstr(t, "4-mal") && !strstr(t, "rechner") && strlen(t) < 110);
    esp_neustart();                        // bleibt über den Neustart des ESP
    tick(4000);
    PRUEFE(warnung("diag_neustarts") != NULL);
}

static void test_ohne_uhr(void)
{
    const int64_t wand = g_wand;
    g_wand = 5000;                     // noch keine NTP-Zeit
    alles_neu();
    P.aktiv = P.verriegelt = 1u << RR_F_NTC_KAFFEE;
    tick(1000);
    PRUEFE(cJSON_IsNull(an(der_fehler(RR_F_NTC_KAFFEE), "zuletzt")) && an(g_j, "verlauf.0") && ist("verlauf.0.zeit", NULL));
    tick(60000);
    g_wand = wand;
    tick(1000);
    const double z = an(der_fehler(RR_F_NTC_KAFFEE), "zuletzt")->valuedouble;
    PRUEFE(fabs(z - (double)(wand / 1000 - 61)) <= 2);   // nachgetragen, und der Sprung zählt nicht als Laufzeit
    PRUEFE(fehler_ist(NFH_E_KEINE_VERBINDUNG, "frei", 0));
}

static void test_neustartgrund(void)
{
    alles_neu();
    P.reset_ursache = 3;
    P.aktiv = P.verriegelt = 1u << RR_F_NEUSTART;
    for (int g = 0; g <= 18; g++) {
        P.diag.grund = (uint8_t)g;
        P.diag.abschaltungen = 1;
        esp_start(true);
        tick(12000);
        const n_fehler_hilfe_t *h = n_fehler_hilfe_grund(g);
        PRUEFE((h != NULL) == (g <= NFH_G_UEBERGABE));
        const cJSON *x = der_fehler(RR_F_NEUSTART);
        char zahl[8];
        snprintf(zahl, sizeof zahl, "%d", g);
        PRUEFE(h ? strcmp(an(x, "bedeutung")->valuestring, h->bedeutung) == 0 : strstr(an(x, "bedeutung")->valuestring, zahl) != NULL);
        PRUEFE(cJSON_GetArraySize(an(x, "ursachen")) > 0 && cJSON_GetArraySize(an(x, "pruefen")) > 0);
        g_laut = true;
        PRUEFE(abweichungen("GET platine/fehler", g_j, true) == 0);
        hole("platine/diagnose");
        PRUEFE(zahl_an("reset.grund") == g && zahl_an("reset.zahl") == 1 && ist("reset.text", "Watchdog oder Störung"));
        if (h) PRUEFE(ist("reset.grund_text", h->name));
        else PRUEFE(strstr(an(g_j, "reset.grund_text")->valuestring, zahl));
    }
    // Der Grund bleibt, auch wenn die Platine ihn nach dem Ausschalten nicht mehr weiß
    P.diag.grund = NFH_G_ZEIT;
    esp_start(true);
    tick(12000);
    P.lebt = false;
    esp_neustart();
    tick(2000);
    PRUEFE(strcmp(an(der_fehler(RR_F_NEUSTART), "bedeutung")->valuestring, n_fehler_hilfe_grund(NFH_G_ZEIT)->bedeutung) == 0);
    // Gewollter Neustart: kein Grund zu nennen
    P.lebt = true;
    P.reset_ursache = 4;
    P.aktiv = P.verriegelt = 0;
    P.diag.grund = 0;
    esp_start(true);
    tick(12000);
    hole("platine/diagnose");
    PRUEFE(ist("reset.text", "Neustart auf Befehl") && ist("reset.grund_text", NULL));
}

static void test_espfehler(void)
{
    alles_neu();
    for (int nr = 101; nr < NFH_E_ENDE; nr++) PRUEFE(fehler_ist(nr, "frei", 0));
    // 101 keine Verbindung
    P.lebt = false;
    tick(8000);
    PRUEFE(fehler_ist(101, "frei", 0));
    tick(5000);
    PRUEFE(fehler_ist(101, "aktiv", 1));
    PRUEFE(quittiere(101) == 200 && !wahr("quittiert") && zahl_an("noch_aktiv.0") == 101);
    esp_neustart();
    tick(15000);
    PRUEFE(fehler_ist(101, "aktiv", 1));   // steht noch, zählt nicht doppelt
    P.lebt = true;
    tick(3000);
    PRUEFE(fehler_ist(101, "frei", 1) && verlauf_ist(0, 101, "gegangen"));
    PRUEFE(quittiere(101) == 200 && wahr("quittiert") && cJSON_GetArraySize(an(g_j, "noch_aktiv")) == 0);
    // 102 Lader, dabei nicht auch noch 101
    P.lader = true;
    tick(15000);
    PRUEFE(fehler_ist(102, "aktiv", 1) && fehler_ist(101, "frei", 1));
    PRUEFE(service(true) == 409 && sagt("wartet auf ihre Software"));
    PRUEFE(schritt_ist("verbindung", "offen", "wartet auf ihre Software"));
    //     … auch während n_lader die Leitung hält (n_cn4.c), ein laufendes Update dagegen ist kein Fehler
    R.flash_ruhe = true;
    R.ruhe_lage = NRG_L_LADER;
    tick(3000);
    PRUEFE(fehler_ist(102, "aktiv", 1));
    R.ruhe_lage = NRG_L_UPDATE;
    tick(30000);
    PRUEFE(fehler_ist(101, "frei", 1) && fehler_ist(103, "frei", 0));
    PRUEFE(service(true) == 409 && sagt("Update") && quittiere(1) == 409);
    R.ruhe_lage = NRG_L_STILL;
    tick(15000);
    PRUEFE(fehler_ist(101, "aktiv", 2));
    R.flash_ruhe = false;
    P.lader = false;
    tick(3000);
    PRUEFE(fehler_ist(102, "frei", 1) && fehler_ist(101, "frei", 2));
    // 103 falsche Software: Rockets Rahmen, wo unsere laufen soll
    P.lebt = false;
    for (int i = 0; i < 15; i++) {
        g_info.platine_rahmen_original++;
        tick(1000);
    }
    PRUEFE(fehler_ist(103, "aktiv", 1) && fehler_ist(101, "frei", 2));
    P.lebt = true;
    tick(6000);
    PRUEFE(fehler_ist(103, "frei", 1));
    //     … und unsere in einer anderen Protokollfassung
    P.protokoll = RR_VERSION + 1;
    esp_neustart();
    tick(4000);
    PRUEFE(fehler_ist(103, "aktiv", 2));
    P.protokoll = RR_VERSION;
    esp_neustart();
    tick(4000);
    PRUEFE(fehler_ist(103, "frei", 2));
    // 104 nur eine Richtung
    P.hoert = false;
    tick(7000);
    PRUEFE(fehler_ist(104, "aktiv", 1) && schritt_ist("verbindung", "offen", "hört den ESP nicht"));
    P.hoert = true;
    tick(3000);
    PRUEFE(fehler_ist(104, "frei", 1));
    // 105 Display stumm
    P.anzeige = false;
    tick(17000);
    PRUEFE(fehler_ist(105, "aktiv", 1));
    P.anzeige = true;
    tick(300);
    PRUEFE(fehler_ist(105, "frei", 1));
    // 106 Takt: 2,5 % daneben, und Korrektur im Chip verworfen
    P.takt = 0.025;
    platine_neustart();
    tick(200000);
    PRUEFE(fehler_ist(106, "aktiv", 1));
    P.takt = 0.001;
    platine_neustart();
    tick(200000);
    PRUEFE(fehler_ist(106, "frei", 1));
    P.diag.eeprom = 8;
    tick(12000);
    PRUEFE(fehler_ist(106, "aktiv", 2));
    P.diag.eeprom = 0;
    tick(200000);
    PRUEFE(fehler_ist(106, "frei", 2));
    // 107 Speicher: die Plattform meldet es, oder ein Bereich im Flash hat Fehler gezählt
    npl_speicher_melden(K, true);
    tick(400);
    PRUEFE(fehler_ist(107, "aktiv", 1));
    npl_speicher_melden(K, false);
    tick(400);
    PRUEFE(fehler_ist(107, "frei", 1));
    K->sp.b[0].fehler = 1;
    tick(400);
    PRUEFE(fehler_ist(107, "aktiv", 2));
}

static void test_vor_dem_aufspielen(void)
{
    // Rockets Software läuft zu Recht: kein Fehler. Ein Board ohne Umschaltung kennt die Endpunkte nicht
    alles_neu();
    free(g_nv);
    g_nv = NULL;
    P.lebt = false;
    esp_start(true);
    for (int i = 0; i < 20; i++) {
        g_info.platine_rahmen_original++;
        tick(1000);
    }
    PRUEFE(fehler_ist(101, "frei", 0) && fehler_ist(103, "frei", 0));
    g_info.platine_wahl = "eigen";     // die Einstellung lässt nur unsere gelten
    for (int i = 0; i < 5; i++) {
        g_info.platine_rahmen_original++;
        tick(1000);
    }
    PRUEFE(fehler_ist(103, "aktiv", 1));
    memset(&g_info, 0, sizeof g_info);
    esp_start(false);
    tick(1000);
    hole("platine/fehler");
    PRUEFE(g_status == 404 && ist("code", "keine_platine"));
    PRUEFE(service(true) == 404);
}

static void test_kaputter_speicher(void)
{
    static const char *const NV[] = {
        "{\"schema\":2,\"platine\":7}", "{\"schema\":2,\"platine\":{}}",
        "{\"schema\":2,\"platine\":{\"zaehler\":[1,2],\"verlauf\":[1,99,0,5,1,9,\"x\",1,1],\"schritte\":[9,-1,\"a\"],\"esp\":4096,\"z_ergebnis\":77,\"z_k\":[1e9]}}",
        "{\"schema\":2,\"platine\":{\"zaehler\":{\"a\":1},\"verlauf\":\"nein\",\"schritte\":null,\"z_k\":{},\"freigabe\":1}}"};
    for (size_t i = 0; i < sizeof NV / sizeof NV[0]; i++) {
        alles_neu();
        free(g_nv);
        g_nv = strdup(NV[i]);
        esp_start(true);
        tick(4000);
        // Aus dem kaputten Stand kommt nichts durch. Das F21 der Platine steht wirklich an und wird neu eingetragen
        PRUEFE(fehler_ist(1, "frei", 0) && cJSON_GetArraySize(an(g_j, "verlauf")) == 1 && verlauf_ist(0, RR_F_KEINE_KENNLINIE, "gekommen"));
        PRUEFE(schritt_ist("fuehler", "offen", NULL) && schritt_ist("zuordnung", "offen", NULL));
        tick(5000);
        PRUEFE(P.einst[RR_E_KENNLINIE_BELEGT] == 0 && P.frei_geschrieben == 0);
    }
}

// ---------------------------------------------------------------- Diagnose
static void test_diagnose(void)
{
    alles_neu();
    P.tf[0] = NAN;
    P.tank = RR_S_AUS;
    P.hebel = true;
    P.diag.fehler_esp = 2;
    P.diag.fehler_anzeige = 3;
    tick(12000);
    const rr_anzeige_t z = {RR_ANZ_SEITE, 7, 0};
    uint8_t n[8];
    vom_stm(RR_ANZEIGE, n, rr_pack_anzeige(&z, n));
    hole("platine/diagnose");
    PRUEFE(ist("fuehler.0.text", "offen, Stecker oder Kabel") && ist("fuehler.0.grad", NULL) && ist("fuehler.0.roh", NULL));
    PRUEFE(ist("fuehler.1.text", "in Ordnung") && zahl_an("fuehler.1.grad") == 23 && zahl_an("fuehler.1.roh") == 43800);
    PRUEFE(ist("leck", "aus") && ist("tank", "Festwasser") && ist("sonde.zustand", "nass") && zahl_an("sonde.roh.0") == 812 && ist("sonde.roh.1", NULL));
    PRUEFE(wahr("hebel") && wahr("esp.verbunden") && zahl_an("esp.fehler") == 2 && zahl_an("esp.rahmen") > 100 && zahl_an("esp.crc") == 0);
    PRUEFE(wahr("display.verbunden") && zahl_an("display.fehler") == 3 && zahl_an("display.seite") == 7);
    PRUEFE(ist("reset.text", "Eingeschaltet") && ist("reset.grund_text", NULL));
    PRUEFE(zahl_an("speicher.stapel_frei") == 420 && zahl_an("speicher.takt_max_us") == 5200);
    P.tf[0] = 22;
    P.tf[1] = NAN;
    P.tank = RR_S_TROCKEN;
    P.leck = RR_S_NASS;
    P.sonde = RR_S_TROCKEN;
    P.hebel = false;
    tick(6000);
    hole("platine/diagnose");
    PRUEFE(ist("fuehler.1.text", "Kurzschluss") && ist("leck", "nass") && ist("tank", "leer") && ist("sonde.zustand", "trocken") && !wahr("hebel"));
    P.tf[1] = 23;
    P.tank = P.sonde = RR_S_NASS;
    P.leck = RR_S_AUS;
    tick(1000);
    static const char *const NAME[] = {"ssr_kaffee", "ssr_dampf", "pumpe", "ventil_netz"};
    PRUEFE(service(true) == 200);
    for (size_t i = 0; i < 4; i++) {
        PRUEFE(schalte(NAME[i], true) == 200);
        tick(200);
        hole("platine/diagnose");
        for (size_t x = 0; x < 4; x++) {
            char p[40];
            snprintf(p, sizeof p, "ausgaenge.%s", NAME[x]);
            PRUEFE(wahr(p) == (x == i));
        }
        PRUEFE(schalte(NAME[i], false) == 200);
        tick(200);
    }
}

// ---------------------------------------------------------------- Service
static void test_service(void)
{
    alles_neu();
    PRUEFE(schalte("pumpe", true) == 409 && sagt("Erst den Service einschalten"));
    const int vor = P.befehle;
    PRUEFE(service(false) == 200 && !wahr("an") && P.befehle == vor + 1);   // AUS geht immer raus, der STATUS kann alt sein
    PRUEFE(service(true) == 200 && service(true) == 200 && P.service_ein == 1);
    PRUEFE(schalte("ssr_kaffee", true) == 200 && zahl_an("rest_ms") == 2000);
    PRUEFE(schalte("ssr_kaffee", true) == 409);   // kein Verlängern durch Wiederholen
    PRUEFE(schalte("pumpe", true) == 409 && sagt("anderer Ausgang"));
    PRUEFE(schalte("ssr_kaffee", false) == 200 && !wahr("an") && zahl_an("rest_ms") == 0);
    PRUEFE(P.an == -1);
    // Totmann: Der Client verschwindet, der Ausgang geht trotzdem aus, auch wenn die Platine ihn hängen ließe
    PRUEFE(schalte("pumpe", true) == 200);
    P.an_bis = INT64_MAX;
    tick(4500);
    PRUEFE(P.an == RR_A_PUMPE);
    tick(1500);
    PRUEFE(P.an == -1);
    // Verlängern geht bei Pumpe und Ventilen (Kessel füllen)
    P.sonde = RR_S_TROCKEN;
    tick(200);
    PRUEFE(schalte("ventil_kessel", true) == 200);
    tick(3000);
    PRUEFE(schalte("ventil_kessel", true) == 200);
    tick(3000);
    PRUEFE(P.an == RR_A_FUELLVENTIL);
    P.sonde = RR_S_NASS;
    // AUS geht verloren: wird wiederholt, bis die Platine es bestätigt
    P.aus_verluste = 7;
    P.an_bis = INT64_MAX;
    PRUEFE(schalte("ventil_kessel", false) == 503);
    tick(3000);
    PRUEFE(P.an == -1 && P.aus_verluste == 0);
    // Ablehnungen mit dem Grund, der wirklich vorliegt
    PRUEFE(schalte("ventil_kessel", true) == 409 && sagt("Kessel ist voll"));
    P.hebel = true;
    tick(200);
    PRUEFE(schalte("ventil_kessel", true) == 409 && sagt("Hebel"));
    PRUEFE(schalte("pumpe", true) == 200 && schalte("pumpe", false) == 200);
    const uint8_t tank = P.tank;                   // der Hebel stört die Pumpe nicht: genannt wird, was sie wirklich sperrt
    const int32_t quelle = P.einst[RR_E_WASSERQUELLE];
    P.einst[RR_E_WASSERQUELLE] = 1;
    P.tank = RR_S_TROCKEN;
    tick(200);
    PRUEFE(schalte("pumpe", true) == 409 && sagt("Tank ist leer") && !sagt("Hebel"));
    P.einst[RR_E_WASSERQUELLE] = quelle;
    P.tank = tank;
    P.hebel = false;
    P.t[0] = P.tf[0] = 95;
    tick(200);
    PRUEFE(schalte("ssr_kaffee", true) == 409 && sagt("90 °C"));
    P.t[0] = P.tf[0] = 25;
    P.sonde = RR_S_TROCKEN;
    tick(200);
    PRUEFE(schalte("ssr_dampf", true) == 409 && sagt("nicht nass"));
    P.sonde = RR_S_NASS;
    P.tank = RR_S_TROCKEN;
    P.einst[RR_E_WASSERQUELLE] = 1;
    tick(200);
    PRUEFE(schalte("pumpe", true) == 409 && sagt("Tank ist leer"));
    PRUEFE(schalte("ventil_netz", true) == 409);
    P.tank = RR_S_NASS;
    P.einst[RR_E_WASSERQUELLE] = 0;
    P.konto[1] = 10;
    P.konto_leer = g_mono + 50000;
    tick(200);
    PRUEFE(schalte("ssr_dampf", true) == 409 && sagt("Minute warten"));
    // Gesperrt, sicherer Modus und Fern-Ein: Einschalten nein, Ausschalten immer
    PRUEFE(schalte("pumpe", true) == 200);
    P.an_bis = INT64_MAX;
    K->sperre = true;
    PRUEFE(schalte("ventil_netz", true) == 423 && quittiere(0) == 423 && einrichten("display", "fertig") == 423);
    PRUEFE(schalte("pumpe", false) == 200 && P.an == -1);
    K->sperre = false;
    PRUEFE(schalte("pumpe", true) == 200);
    P.an_bis = INT64_MAX;
    K->bs_aktiv = true;
    PRUEFE(schalte("ventil_netz", true) == 423 && schalte("pumpe", false) == 200 && P.an == -1);
    PRUEFE(service(false) == 200 && P.zustand == RR_Z_STANDBY && service(true) == 423);
    K->bs_aktiv = false;
    int ri = -1;
    PRUEFE(nv_regel(&K->v, "fern_ein.modus", &ri) != NULL && ri >= 0);
    snprintf(K->regel[ri].t, sizeof K->regel[ri].t, "A");
    K->wert[RP_W_BOX_FREIGABE].art = NW_TEXT;
    snprintf(K->wert[RP_W_BOX_FREIGABE].t, sizeof K->wert[RP_W_BOX_FREIGABE].t, "aus");
    PRUEFE(service(true) == 403 && service(false) == 200);
    rest_von("lokal", "POST", "platine/service", "{\"an\":true}");
    PRUEFE(g_status == 200);
    snprintf(K->regel[ri].t, sizeof K->regel[ri].t, "frei");
    PRUEFE(service(false) == 200);
    // Verriegelter Fehler: mit Namen. F21 allein sperrt nicht
    P.aktiv = P.verriegelt = 1u << RR_F_FUELLZEIT;
    P.zustand = RR_Z_FEHLER;
    tick(300);
    PRUEFE(service(true) == 409 && sagt("F12"));
    PRUEFE(service(false) == 200);
    P.aktiv = 0;
    PRUEFE(quittiere(0) == 200 && service(true) == 200);
    // Läuft die Maschine, gibt es keinen Service
    PRUEFE(service(false) == 200);
    P.zustand = RR_Z_BEREIT;
    tick(300);
    PRUEFE(service(true) == 409 && sagt("Standby") && P.zustand == RR_Z_BEREIT);
    PRUEFE(schalte("ssr_kaffee", false) == 200);
    // Alte Software ohne Service: verständlich, nicht als Fehler 500
    P.zustand = RR_Z_STANDBY;
    P.stumm = true;
    tick(300);
    PRUEFE(service(true) == 503 && sagt("nicht geantwortet"));
}

static void test_takt(void)
{
    alles_neu();
    sende("platine/takt", "{\"uebernehmen\":true}");
    PRUEFE(g_status == 409 && sagt("Noch nicht genau genug"));
    PRUEFE(schritt_ist("takt", "offen", NULL));
    PRUEFE(einrichten("verbindung", "fertig") == 200 && schritt_ist("takt", "laeuft", "Misst"));
    P.takt = 0.012;
    platine_neustart();
    tick(200000);
    PRUEFE(schritt_ist("takt", "offen", "1,2 %") && einrichten("takt", "fertig") == 409);
    hole("platine/diagnose");
    PRUEFE(zahl_an("takt.abweichung_promille") == 12 && zahl_an("takt.gemessen_s") >= 120 && zahl_an("takt.vorschlag") == -12);
    sende("platine/takt", anfrage("POST platine/takt"));
    PRUEFE(g_status == 200 && WIE_API("POST platine/takt", true) && zahl_an("korrektur") == -12 && P.einst[RR_E_TAKT_KORREKTUR] == -12);
    hole("platine/diagnose");
    PRUEFE(wahr("takt.neustart_noetig"));
    PRUEFE(schritt_ist("takt", "offen", "neu starten"));
    sende("platine/takt", "{\"uebernehmen\":true}");
    PRUEFE(g_status == 409 && sagt("Neustart"));
    P.takt = 0.0001;
    platine_neustart();
    tick(200000);
    hole("platine/diagnose");
    PRUEFE(cJSON_IsFalse(an(g_j, "takt.neustart_noetig")));
    PRUEFE(schritt_ist("takt", "offen", "0,0 %") && einrichten("takt", "fertig") == 200 && schritt_ist("takt", "fertig", "Abweichung"));
    sende("platine/takt", "{\"uebernehmen\":true}");
    PRUEFE(g_status == 409 && sagt("nichts zu korrigieren"));
}

// ---------------------------------------------------------------- Einrichtung
static int ausgaenge_fertig(const char *wasser)
{
    char b[128];
    snprintf(b, sizeof b, "{\"schritt\":\"ausgaenge\",\"ergebnis\":\"fertig\",\"wasser_kommt\":%s,\"pumpe_still\":true}", wasser);
    sende("platine/einrichtung", b);
    return g_status;
}

static void bis_zuordnung(void)
{
    PRUEFE(einrichten("verbindung", "fertig") == 200 && ist("schritt", "takt"));
    PRUEFE(einrichten("takt", "ueberspringen") == 200 && ist("schritt", "display"));
    PRUEFE(einrichten("display", "fertig") == 200 && ist("schritt", "fuehler"));
    PRUEFE(einrichten("fuehler", "fertig") == 200 && ist("schritt", "wasser"));
    PRUEFE(einrichten("wasser", "fertig") == 409 && sagt("Hebel einmal nach oben"));
    P.hebel = true;
    tick(300);
    PRUEFE(einrichten("wasser", "fertig") == 409 && sagt("wieder nach unten"));
    P.hebel = false;
    tick(300);
    PRUEFE(einrichten("wasser", "fertig") == 200 && ist("schritt", "ausgaenge"));
    PRUEFE(geprueft_ist("pumpe", "offen") && geprueft_ist("ventil_kessel", "offen") && geprueft_ist("ventil_netz", "offen"));
    PRUEFE(service(true) == 200);
    PRUEFE(schalte("pumpe", true) == 200 && schalte("pumpe", false) == 200);
    PRUEFE(geprueft_ist("pumpe", "geprueft") && geprueft_ist("ventil_netz", "offen"));
    PRUEFE(schalte("ventil_netz", true) == 200 && schalte("ventil_netz", false) == 200);
    PRUEFE(einrichten("ausgaenge", "fertig") == 409 && sagt("Ventil Kessel"));
    PRUEFE(schalte("ventil_kessel", true) == 409);   // Kessel voll: nicht prüfbar, aber keine Sackgasse
    PRUEFE(schritt_ist("ausgaenge", "offen", "Ventil Kessel ungeprüft"));
    PRUEFE(geprueft_ist("ventil_kessel", "voll") && geprueft_ist("ventil_netz", "geprueft"));   // die Seite hakt danach ab
    PRUEFE(einrichten("ausgaenge", "fertig") == 409 && sagt("Brühgruppe"));   // H11: ohne Bestätigung nicht
    PRUEFE(ausgaenge_fertig("false") == 409 && ausgaenge_fertig("1") == 409);
    // N4: Ein klebendes Pumpenrelais sieht die Software nicht, das hört nur ein Mensch
    sende("platine/einrichtung", "{\"schritt\":\"ausgaenge\",\"ergebnis\":\"fertig\",\"wasser_kommt\":true}");
    PRUEFE(g_status == 409 && ist("code", "pumpe_still"));
    PRUEFE(ausgaenge_fertig("true") == 200 && ist("schritt", "zuordnung"));
    PRUEFE(service(false) == 200);
}

static int probe(void)                 // startet und wartet auf das Ende, gibt die Dauer in s zurück
{
    PRUEFE(einrichten("zuordnung", "starten") == 200);
    if (g_status != 200) printf("  starten: %d %s\n", g_status, g_text);
    for (int s = 0; s < 1200; s++) {
        if (strcmp(an(der_schritt("zuordnung"), "stand")->valuestring, "laeuft") != 0) return s;
        tick(1000);
    }
    return -1;
}

static void eingerichtet(void)         // frisch bis zur bestätigten Freigabe
{
    alles_neu();
    bis_zuordnung();
    PRUEFE(probe() > 0);
    tick(3000);
    PRUEFE(P.einst[RR_E_KENNLINIE_BELEGT] == 1 && P.frei_geschrieben == 1);
}

static void test_assistent(void)
{
    alles_neu();
    PRUEFE(P.einst[RR_E_KENNLINIE_BELEGT] == 0 && schritt_ist("verbindung", "offen", "Eigene Software 1.0"));
    // Am Tisch ohne Fühler und ohne 230 V: Verbindung, Takt und Display gehen, mehr nicht
    P.tf[0] = P.tf[1] = NAN;
    P.aktiv = P.verriegelt = 1u << RR_F_NTC_KAFFEE | 1u << RR_F_NTC_DAMPF | 1u << RR_F_EINSTELLUNGEN;
    P.aktiv &= ~(1u << RR_F_EINSTELLUNGEN);
    P.sonde = RR_S_UNBEKANNT;
    tick(300);
    PRUEFE(einrichten("verbindung", "fertig") == 200);
    tick(500);
    PRUEFE(!(P.verriegelt >> RR_F_EINSTELLUNGEN & 1u));   // F22 des ersten Starts ist damit erledigt
    PRUEFE(einrichten("takt", "ueberspringen") == 200 && schritt_ist("takt", "offen", "Übersprungen"));
    PRUEFE(einrichten("display", "fertig") == 200 && ist("schritt", "fuehler"));
    static const char *const PFLICHT[] = {"fuehler", "wasser", "ausgaenge", "zuordnung"};
    for (int i = 0; i < 4; i++) {
        PRUEFE(einrichten(PFLICHT[i], "ueberspringen") == 409 && sagt("nicht überspringen"));
        PRUEFE(einrichten(PFLICHT[i], "fertig") == 409);
    }
    PRUEFE(einrichten("zuordnung", "starten") == 409 && sagt("Temperaturfühler"));
    PRUEFE(einrichten("heizen", "fertig") == 409);
    // Der Stand übersteht den Umbau in die Maschine
    P.lebt = false;
    esp_neustart();
    tick(5000);
    PRUEFE(schritt_ist("display", "fertig", NULL) && schritt_ist("fuehler", "offen", "Keine Verbindung"));
    P.lebt = true;
    P.tf[0] = P.tf[1] = 22;
    P.aktiv = 0;
    P.sonde = RR_S_TROCKEN;
    platine_neustart();
    tick(3000);
    PRUEFE(einrichten("fuehler", "fertig") == 409 && sagt("quittieren") && quittiere(0) == 200);
    tick(300);
    PRUEFE(einrichten("fuehler", "fertig") == 200);
    // Leerer Kessel: F12 kam, dann im Service füllen. Dabei gilt das Kesselventil schon als geprüft
    P.verriegelt = P.aktiv = 1u << RR_F_FUELLZEIT;
    tick(300);
    PRUEFE(schritt_ist("wasser", "offen", "F12 quittieren"));
    P.aktiv = 0;
    PRUEFE(quittiere(RR_F_FUELLZEIT) == 200);
    tick(300);
    PRUEFE(schritt_ist("wasser", "offen", "Im Service mit dem Kesselventil füllen"));
    PRUEFE(service(true) == 200 && schalte("ventil_kessel", true) == 200);
    tick(2000);
    P.sonde = RR_S_NASS;
    P.an = -1;
    P.hebel = true;
    tick(300);
    P.hebel = false;
    tick(300);
    PRUEFE(einrichten("wasser", "fertig") == 200);
    PRUEFE(schalte("pumpe", true) == 200 && schalte("pumpe", false) == 200);
    PRUEFE(schalte("ventil_netz", true) == 200 && schalte("ventil_netz", false) == 200);
    PRUEFE(schritt_ist("ausgaenge", "offen", "beide Ventile") && ausgaenge_fertig("true") == 200);
    // Probe direkt aus dem Service, im Stand bleibt nichts an
    PRUEFE(einrichten("zuordnung", "fertig") == 409 && sagt("Erst die Probe starten"));
    PRUEFE(P.frei_geschrieben == 0);
    PRUEFE(probe() > 60);
    PRUEFE(schritt_ist("zuordnung", "fertig", "richtig zugeordnet"));
    PRUEFE(g_j && WIE_API("GET platine/einrichtung", true));
    PRUEFE(an(der_schritt("zuordnung"), "werte") != NULL);
    // Nach der Probe stehen beide Messungen da, auch für eine neu geladene Seite
    PRUEFE(an(der_schritt("zuordnung"), "werte.beide.kaffee.kaffee_k")->valuedouble > 0.5 && an(der_schritt("zuordnung"), "werte.beide.dampf.dampf_k")->valuedouble > 0.5);
    tick(3000);
    PRUEFE(P.zustand == RR_Z_STANDBY && P.an == -1);
    PRUEFE(P.heizzeit[0] > 9 && P.heizzeit[0] <= 10.3 && P.heizzeit[1] > 9 && P.heizzeit[1] <= 10.3);
    PRUEFE(P.einst[RR_E_KENNLINIE_BELEGT] == 1 && P.frei_geschrieben == 1);
    PRUEFE(schritt_ist("heizen", "offen", "Maschine einschalten"));
    // F06 beim ersten Aufheizen: Standby gibt es erst nach dem Quittieren, und das geht erst nach 30 min am Strom. Genau das sagt die Antwort
    P.zustand = RR_Z_FEHLER;
    P.aktiv = P.verriegelt = 1u << RR_F_KEIN_ANSTIEG_KAFFEE;
    tick(300);
    PRUEFE(einrichten("ausgaenge", "neu") == 409 && sagt("F06") && sagt("30 Minuten"));
    P.aktiv = P.verriegelt = 0;
    P.zustand = RR_Z_STANDBY;
    tick(300);
    P.zustand = RR_Z_AUFHEIZEN;
    tick(300);
    PRUEFE(schritt_ist("heizen", "laeuft", "Kaffee") && einrichten("heizen", "fertig") == 409);
    P.zustand = RR_Z_BEREIT;
    tick(300);
    PRUEFE(einrichten("heizen", "fertig") == 200 && ist("schritt", NULL));
    hole("platine/einrichtung");
    PRUEFE(!wahr("fertig") || ist("schritt", NULL));
    PRUEFE(wahr("fertig"));
    // Wiederholen einzelner Schritte: freie sofort, Pflichtschritte nehmen die Freigabe zurück, und das geht nur im Standby
    PRUEFE(einrichten("display", "neu") == 200 && ist("schritt", "display") && P.einst[RR_E_KENNLINIE_BELEGT] == 1);
    PRUEFE(einrichten("wasser", "neu") == 409 && schritt_ist("wasser", "fertig", NULL) && P.einst[RR_E_KENNLINIE_BELEGT] == 1);
    P.zustand = RR_Z_STANDBY;
    tick(300);
    PRUEFE(einrichten("wasser", "neu") == 200 && P.einst[RR_E_KENNLINIE_BELEGT] == 0);
    PRUEFE(schritt_ist("wasser", "offen", NULL) && schritt_ist("fuehler", "fertig", NULL) && schritt_ist("ausgaenge", "fertig", NULL));
    PRUEFE(schritt_ist("zuordnung", "offen", NULL) && schritt_ist("heizen", "offen", NULL));
    tick(20000);
    PRUEFE(P.einst[RR_E_KENNLINIE_BELEGT] == 0 && P.frei_geschrieben == 1);
}

typedef struct {
    const char *was, *stand, *text;
    int heizt[2], misst[2];
} fall_t;

static void test_probe(void)
{
    static const fall_t F[] = {
        {"richtig", "fertig", "richtig zugeordnet", {0, 1}, {0, 1}},
        {"Heizungen vertauscht", "fehler", "vertauscht", {1, 0}, {0, 1}},
        {"Fühler vertauscht", "fehler", "vertauscht", {0, 1}, {1, 0}},
        {"beides vertauscht", "fehler", "beide vertauscht", {1, 0}, {1, 0}},
        {"Heizung Kaffee tot", "fehler", "Heizung Kaffee ohne Wirkung. Stecker CN8", {-1, 1}, {0, 1}},   // CN8 SSR COFFEE
        {"Heizung Dampf tot", "fehler", "Heizung Dampf ohne Wirkung. Stecker CN7", {0, -1}, {0, 1}},     // CN7 SSR STEAM
        {"beide tot", "fehler", "Beide Heizungen ohne Wirkung", {-1, -1}, {0, 1}},
        {"beide auf einem Kessel", "fehler", "denselben Fühler", {0, 0}, {0, 1}},
    };
    static const double TAU[][3] = {{8, 4, 0}, {3, 2, 0}, {20, 12, 0}, {8, 4, 0.004}, {30, 6, 0.002}};   // dazu abkühlende Kessel
    int dauer = 0;
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++)
        for (size_t t = 0; t < sizeof TAU / sizeof TAU[0]; t++) {
            alles_neu();
            memcpy(P.heizt, F[i].heizt, sizeof P.heizt);
            memcpy(P.misst, F[i].misst, sizeof P.misst);
            P.tau_h = TAU[t][0];
            P.tau_f = TAU[t][1];
            P.zug = TAU[t][2];
            P.t[0] = P.t[1] = P.tf[0] = P.tf[1] = P.zug > 0 ? 70 : 22;
            bis_zuordnung();
            const int d = probe();
            if (d > dauer) dauer = d;
            const bool ok = schritt_ist("zuordnung", F[i].stand, F[i].text);
            if (!ok) printf("  Fall „%s“, Zeiten %zu\n", F[i].was, t);
            PRUEFE(d > 0 && ok);
            tick(5000);
            PRUEFE(P.einst[RR_E_KENNLINIE_BELEGT] == (i == 0) && P.frei_geschrieben == (i == 0));
            PRUEFE(P.an == -1 && P.zustand == RR_Z_STANDBY && P.heizzeit[0] <= 10.3 && P.heizzeit[1] <= 10.3);
        }
    printf("  längste Probe: %d s\n", dauer);
    PRUEFE(dauer < 600);
}

// Was die Maschine wirklich gemessen hat
static void mitschnitt_neu(void)
{
    alles_neu();
    bis_zuordnung();
    P.mitschnitt = 1;
    P.seit[0] = P.seit[1] = -1;
    P.tf[0] = P.grund[0] = 25.8;
    P.tf[1] = P.grund[1] = 27.1;
}

static void test_probe_mitschnitt(void)
{
    // Kaffee schießt am Fühler um 11,9 K hoch, Dampf kriecht über Minuten
    mitschnitt_neu();
    const int d = probe();
    const cJSON *w = an(der_schritt("zuordnung"), "werte.beide");
    printf("  %d s, Kaffee %g/%g, Dampf %g/%g\n", d, an(w, "kaffee.kaffee_k")->valuedouble, an(w, "kaffee.dampf_k")->valuedouble,
           an(w, "dampf.kaffee_k")->valuedouble, an(w, "dampf.dampf_k")->valuedouble);
    PRUEFE(an(w, "kaffee.kaffee_k")->valuedouble > 11 && an(w, "dampf.dampf_k")->valuedouble > 1.8);
    PRUEFE(d > 0 && schritt_ist("zuordnung", "fertig", "richtig zugeordnet"));

    // Der ganze Durchlauf von 16:36: Kaffee kühlt nach seiner Heizung ab, während Dampf heizt
    for (int versatz = -10; versatz <= 10; versatz++) {   // wann die Ruhemessung beginnt, hängt an Sekunden
        mitschnitt_neu();
        P.mitschnitt = 2;
        P.versatz = versatz;
        PRUEFE(probe() > 0);
        w = an(der_schritt("zuordnung"), "werte.beide");
        const double fremd = an(w, "dampf.kaffee_k")->valuedouble;
        if (!versatz || fremd >= 0.2) printf("  ganz, %d s: Kaffee %g/%g, Dampf %g/%g\n", versatz, an(w, "kaffee.kaffee_k")->valuedouble,
                                             an(w, "kaffee.dampf_k")->valuedouble, fremd, an(w, "dampf.dampf_k")->valuedouble);
        PRUEFE(fremd < 0.2);
        PRUEFE(schritt_ist("zuordnung", "fertig", "richtig zugeordnet"));
    }

    // Gleich noch einmal: Dampf kriecht vom letzten Heizen noch hoch, während Kaffee heizt
    for (int ab = 60; ab <= 120; ab += 15) {
        mitschnitt_neu();
        P.seit[1] = ab;
        PRUEFE(probe() > 0);
        const char *stand = an(der_schritt("zuordnung"), "stand")->valuestring;
        if (strcmp(stand, "fertig")) printf("  Dampf %d s nach dem Heizen: %s\n", ab, an(der_schritt("zuordnung"), "text")->valuestring);
        PRUEFE(!strcmp(stand, "fertig"));
    }

    // Gleich nach einer Probe mit toter Heizung: Das Abflachen des Abkühlens ist kein Anstieg (gemeldet wurden 1,0 K)
    for (int ab = 9; ab <= 90; ab += 3) {
        mitschnitt_neu();
        P.heizt[0] = -1;
        P.seit[0] = ab;
        PRUEFE(probe() > 0);
        const bool ok = schritt_ist("zuordnung", "fehler", "Heizung Kaffee ohne Wirkung");
        if (!ok) printf("  tote Heizung %d s nach dem Heizen: %s\n", ab, an(der_schritt("zuordnung"), "text")->valuestring);
        PRUEFE(ok);
    }

    // Die Platine hat die 10 s fast verbraucht: zu kurz geheizt, das sagt nichts über die Heizung
    mitschnitt_neu();
    P.konto[0] = 8;
    P.konto_leer = g_mono + 50000;
    PRUEFE(probe() > 0);
    PRUEFE(schritt_ist("zuordnung", "fehler", "Eine Minute warten"));

    // „Steigt gerade schnell“ (nur aktiv) ist neben der Heizung normal, abgeschaltet (verriegelt) nicht
    for (int verriegelt = 0; verriegelt < 2; verriegelt++) {
        mitschnitt_neu();
        PRUEFE(einrichten("zuordnung", "starten") == 200);
        for (int s = 0; s < 60 && P.an < 0; s++) tick(1000);
        tick(9000);
        P.aktiv = 1u << RR_F_TROCKEN_KAFFEE;
        if (verriegelt) P.verriegelt = P.aktiv;
        tick(3000);
        PRUEFE(verriegelt ? schritt_ist("zuordnung", "fehler", "vermutlich") : schritt_ist("zuordnung", "laeuft", NULL));
        P.aktiv = P.verriegelt = 0;
    }
}

static void test_probe_abbruch(void)
{
    // Vor dem Start erkannt
    alles_neu();
    bis_zuordnung();
    P.sonde = RR_S_TROCKEN;
    tick(300);
    PRUEFE(einrichten("zuordnung", "starten") == 409 && sagt("trocken") && P.ausgang_ein == 2);
    P.sonde = RR_S_NASS;
    P.t[0] = P.tf[0] = 95;
    tick(300);
    PRUEFE(einrichten("zuordnung", "starten") == 409 && sagt("Unter 90 °C") && schritt_ist("zuordnung", "fehler", "Zu heiß"));
    P.t[0] = P.tf[0] = 22;
    // Mitten im Heizen
    struct { const char *was, *text; } const M[] = {
        {"sonde", "trocken"}, {"f10", "vermutlich"}, {"f01", "Fehler"}, {"leitung", "Verbindung"}, {"client", "Abgebrochen"}, {"ein", "Abgebrochen"}};
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) {
        tick(60000);
        PRUEFE(einrichten("zuordnung", "starten") == 200);
        for (int s = 0; s < 60 && P.an < 0; s++) tick(1000);
        tick(3000);
        PRUEFE(P.an == RR_A_SSR_KAFFEE && schritt_ist("zuordnung", "laeuft", "heizt noch"));
        PRUEFE(schalte("pumpe", true) == 409 && sagt("Probe"));
        PRUEFE(einrichten("zuordnung", "starten") == 409);
        switch (i) {
        case 0: P.sonde = RR_S_TROCKEN; break;
        case 1: P.verriegelt = 1u << RR_F_SSR_KLEBT_KAFFEE; P.zustand = RR_Z_FEHLER; P.an = -1; break;
        case 2: P.verriegelt = 1u << RR_F_NTC_KAFFEE; P.zustand = RR_Z_FEHLER; P.an = -1; break;
        case 3: P.lebt = false; break;
        case 4: PRUEFE(service(false) == 200); break;
        default: P.zustand = RR_Z_STANDBY; P.an = -1; tick(200); P.zustand = RR_Z_AUFHEIZEN; break;
        }
        tick(3000);
        PRUEFE(schritt_ist("zuordnung", i >= 4 ? "offen" : "fehler", M[i].text));
        P.lebt = true;
        tick(3000);
        PRUEFE(P.an == -1 && P.einst[RR_E_KENNLINIE_BELEGT] == 0);
        P.sonde = RR_S_NASS;
        P.verriegelt = 0;
        P.zustand = RR_Z_STANDBY;
    }
    // Ein Kessel wird von selbst wärmer: warten, dann abbrechen
    tick(60000);
    P.zug = -0.05;
    PRUEFE(probe() >= 180);   // PROBE_UNRUHE_MS = 180 s, geprüft am Ende der 30-s-Fenster: genau 180 s
    PRUEFE(schritt_ist("zuordnung", "fehler", "wärmer"));
    P.zug = 0;
    // Neustart des ESP mitten in der Probe: Die Platine schaltet selbst ab, der Schritt ist offen
    tick(60000);
    PRUEFE(einrichten("zuordnung", "starten") == 200);
    for (int s = 0; s < 60 && P.an < 0; s++) tick(1000);
    esp_neustart();
    tick(5000);
    PRUEFE(P.an == -1 && schritt_ist("zuordnung", "offen", NULL) && P.frei_geschrieben == 0);
}

// Die Freigabe gibt es nur nach bestandener Probe, nie von selbst wieder
static void pflicht_offen(void)
{
    static const char *const PFLICHT[] = {"fuehler", "wasser", "ausgaenge", "zuordnung", "heizen"};
    for (int i = 0; i < 5; i++) PRUEFE(schritt_ist(PFLICHT[i], "offen", NULL));
    PRUEFE(P.einst[RR_E_KENNLINIE_BELEGT] == 0 && P.frei_geschrieben == 1);
}

static void test_freigabe(void)
{
    PRUEFE(rr_einst_info(RR_E_KENNLINIE_BELEGT)->werk == 0);
    // Werkseinstellung nach bestandenem Assistenten
    eingerichtet();
    sende("regel/befehl", "{\"befehl\":\"werkseinstellung\",\"bestaetigt\":true}");
    if (g_status != 200) {             // Bestätigung heißt dort anders
        char b[96];
        snprintf(b, sizeof b, "{\"befehl\":\"werkseinstellung\",\"bestaetigung\":\"WERK\"}");
        sende("regel/befehl", b);
    }
    PRUEFE(g_status == 200 && P.einst[RR_E_KENNLINIE_BELEGT] == 0);
    tick(30000);
    pflicht_offen();
    PRUEFE(schritt_ist("verbindung", "fertig", NULL) && schritt_ist("display", "fertig", NULL));
    PRUEFE(einrichten("zuordnung", "starten") == 409);
    // … ein Neustart des ESP ändert daran nichts
    esp_neustart();
    tick(60000);
    pflicht_offen();

    // ESP kennt „fertig“, die Platine kommt mit 0 (Werkseinstellung, verlorenes EEPROM oder Update, während er aus war)
    eingerichtet();
    nk_einstellungen_speichern(K);
    P.einst[RR_E_KENNLINIE_BELEGT] = 0;
    platine_neustart();
    esp_start(true);
    tick(60000);
    pflicht_offen();
    esp_neustart();
    tick(60000);
    pflicht_offen();

    // Einzeln über die Einstellungen geht es auch nicht
    rest_von(NULL, "PUT", "regel/einstellungen/kennlinie_belegt", "{\"wert\":1}");
    PRUEFE(g_status == 409);
    pflicht_offen();

    // Freigabe unverändert: Neustart von ESP und Platine lassen alles stehen, ohne zu schreiben
    eingerichtet();
    esp_neustart();
    tick(30000);
    PRUEFE(schritt_ist("zuordnung", "fertig", "richtig zugeordnet") && P.frei_geschrieben == 1);
    P.lebt = false;
    tick(20000);
    P.lebt = true;
    platine_neustart();
    tick(30000);
    PRUEFE(schritt_ist("zuordnung", "fertig", NULL) && P.frei_geschrieben == 1 && P.einst[RR_E_KENNLINIE_BELEGT] == 1);

    // Neuer ESP an einer eingerichteten Platine: übernimmt, statt noch einmal zu verlangen
    free(g_nv);
    g_nv = NULL;
    esp_start(true);
    tick(10000);
    PRUEFE(schritt_ist("fuehler", "fertig", NULL) && schritt_ist("zuordnung", "fertig", "Auf der Platine schon bestätigt"));
    PRUEFE(P.frei_geschrieben == 1);

    // Probe bestanden, aber die Platine nimmt die Freigabe nicht an: Nach einer Minute gilt die Probe nicht mehr
    alles_neu();
    bis_zuordnung();
    PRUEFE(einrichten("zuordnung", "starten") == 200);
    while (strcmp(an(der_schritt("zuordnung"), "stand")->valuestring, "laeuft") == 0) tick(200);
    P.lebt = false;
    P.einst[RR_E_KENNLINIE_BELEGT] = 0;
    tick(70000);
    P.lebt = true;
    const int geschrieben = P.frei_geschrieben;
    tick(30000);
    PRUEFE(schritt_ist("zuordnung", "offen", NULL) && P.frei_geschrieben == geschrieben && P.einst[RR_E_KENNLINIE_BELEGT] == 0);
}

// Der echte Regelkern: Ab Werk und nach RR_B_WERKSEINSTELLUNG meldet er keine Freigabe
static int kern_flags(void)
{
    static rr_empfang_t e;
    rr_empfang_init(&e);
    int flags = -1;
    for (int t = 0; t < 3000; t += 10) {
        uint8_t b[256];
        const size_t n = regler_takt(b, sizeof b);
        for (size_t i = 0; i < n; i++) {
            rr_status_t s;
            if (rr_empfang_byte(&e, b[i]) && e.typ == RR_STATUS && rr_unpack_status(e.nutz, e.nutz_n, &s)) flags = s.flags;
        }
    }
    return flags;
}

static void test_werkswert(void)
{
    regler_neu(22, 23);                // setzt die Freigabe für den Gesamttest
    PRUEFE(kern_flags() >= 0 && (kern_flags() & RR_FL_KENNLINIE));
    PRUEFE(regler_befehl(RR_B_STANDBY, 0) == RR_OK);
    kern_flags();
    PRUEFE(regler_befehl(RR_B_WERKSEINSTELLUNG, RR_WERK_MAGIE) == RR_OK);
    const int f = kern_flags();
    PRUEFE(f >= 0 && !(f & RR_FL_KENNLINIE));
}

// ---------------------------------------------------------------- gegen den echten Regelkern
static void echt_start(bool tausch, bool tot_k, bool tot_d, bool behaelter)
{
    free(g_nv);
    g_nv = NULL;
    memset(&g_info, 0, sizeof g_info);
    g_info.platine_wahl = "auto";
    g_echt = true;
    regler_neu_frisch(22, 23);
    regler_fuehler_tausch(tausch);
    regler_heizung_defekt(0, tot_k);
    regler_heizung_defekt(1, tot_d);
    esp_start(true);
    tick(4000);
    if (behaelter) {                   // am Mainboard umgestellt, der ESP liest beim nächsten Start
        PRUEFE(regler_einst(RR_E_WASSERQUELLE, 1) == RR_OK);
        esp_start(true);
        tick(4000);
    }
}

static void echt_bis_zuordnung(bool behaelter)
{
    PRUEFE(einrichten("verbindung", "fertig") == 200);
    PRUEFE(einrichten("takt", "ueberspringen") == 200);
    PRUEFE(einrichten("display", "ueberspringen") == 200);   // am Prüfstand hängt kein Display
    tick(1000);
    PRUEFE(einrichten("fuehler", "fertig") == 200);
    regler_hebel(true);
    tick(500);
    regler_hebel(false);
    tick(500);
    PRUEFE(einrichten("wasser", "fertig") == 200);
    PRUEFE(service(true) == 200);
    PRUEFE(schalte("pumpe", true) == 200);
    tick(300);
    PRUEFE(regler_ausgaenge() != 0);
    PRUEFE(schalte("pumpe", false) == 200);
    tick(300);
    PRUEFE(regler_ausgaenge() == 0);
    if (behaelter) PRUEFE(schalte("ventil_netz", true) == 409 && geprueft_ist("ventil_netz", NULL));   // gibt es hier nicht
    else PRUEFE(schalte("ventil_netz", true) == 200 && schalte("ventil_netz", false) == 200);
    PRUEFE(schalte("ventil_kessel", true) == 409);   // Kessel voll
    PRUEFE(ausgaenge_fertig("true") == 200 && ist("schritt", "zuordnung"));
}

// Während CNP den Chip beschreibt, geht nichts an die Leitung zur Platine
static bool g_cnp_laeuft;
static bool cnp_laeuft_stub(void *c) { (void)c; return g_cnp_laeuft; }
static void cnp_json_stub(void *c, n_json_t *j) { (void)c; nj_obj(j); nj_obj_ende(j); }

static void test_cnp_und_klebt(void)
{
    static n_flash_t fl;
    alles_neu();
    memset(&fl, 0, sizeof fl);
    fl.cnp = (nfl_cnp_t){.json = cnp_json_stub, .laeuft = cnp_laeuft_stub};
    n_flash_anbinden(K, &fl);
    fl.cnp = (nfl_cnp_t){.json = cnp_json_stub, .laeuft = cnp_laeuft_stub};
    g_cnp_laeuft = true;
    PRUEFE(service(true) == 409 && sagt("CNP"));
    PRUEFE(quittiere(0) == 409 && sagt("CNP"));
    cJSON_Delete(g_j);
    g_j = NULL;
    static const char *const WEG[][2] = {{"PUT", "regel/einstellungen/soll_kaffee"}, {"POST", "regel/befehl"}};
    for (int i = 0; i < 2; i++) {
        char pfad[80];
        snprintf(pfad, sizeof pfad, "/api/v1/%s", WEG[i][1]);
        n_json_t a;
        nj_init(&a, 256);
        PRUEFE(n_kern_api(K, WEG[i][0], pfad, NULL, "{\"wert\": 9400, \"befehl\": \"ein\"}", strlen("{\"wert\": 9400, \"befehl\": \"ein\"}"), "web", &a) == 409 && strstr(a.p, "CNP"));
        nj_frei(&a);
    }
    g_cnp_laeuft = false;
    PRUEFE(service(true) == 200 && service(false) == 200);   // Gegenprobe
    K->fl = NULL;

    // F10/F11: Grund und nächster Schritt, quittierbar erst nach Netz-Aus
    alles_neu();
    P.aktiv = P.verriegelt = 1u << RR_F_SSR_KLEBT_DAMPF;
    P.zustand = RR_Z_FEHLER;
    tick(500);
    PRUEFE(service(true) == 409 && sagt("F11") && sagt("Netzstecker ziehen"));
    P.aktiv = P.verriegelt = 0;
    P.zustand = RR_Z_STANDBY;
    tick(500);
}

static void test_echt_service(void)
{
    echt_start(false, false, false, false);
    {   // Dampf-Soll: höchstens 126 °C, die Ablehnung nennt die Grenze der Platine
        n_json_t a;
        nj_init(&a, 256);
        n_kern_api(K, "GET", "/api/v1/regel/einstellungen/soll_dampf", NULL, NULL, 0, "web", &a);
        tick(1000);
        nj_leeren(&a);
        PRUEFE(n_kern_api(K, "PUT", "/api/v1/regel/einstellungen/soll_dampf", NULL, "{\"wert\": 12700}", 15, "web", &a) == 422 && strstr(a.p, "12600"));
        nj_frei(&a);
    }
    PRUEFE(service(false) == 200 && schalte("pumpe", false) == 200);   // AUS ohne Service
    PRUEFE(schalte("pumpe", true) == 409 && sagt("Erst den Service einschalten"));
    PRUEFE(service(true) == 200 && service(true) == 200);
    PRUEFE(schalte("ssr_kaffee", true) == 200);
    PRUEFE(schalte("pumpe", true) == 409 && sagt("anderer Ausgang"));
    PRUEFE(schalte("ssr_kaffee", false) == 200);
    PRUEFE(schalte("pumpe", true) == 200);
    tick(6000);                        // Frist der Platine
    PRUEFE(regler_ausgaenge() == 0);
    // Hebel oben: Füllventil und Heizungen bleiben gesperrt. Die Pumpe läuft, nur so kommt vorne Wasser (H11)
    regler_hebel(true);
    tick(300);
    PRUEFE(schalte("ventil_kessel", true) == 409 && schalte("ssr_kaffee", true) == 409);
    PRUEFE(schalte("pumpe", true) == 200);
    PRUEFE(schalte("pumpe", false) == 200);
    regler_hebel(false);
    tick(300);
    PRUEFE(service(false) == 200);

    // Die Platine lehnt SERVICE selbst ab: bei verriegeltem Fehler und außerhalb Standby. Der ESP prüft das nicht mehr vorab
    regler_fuehler_ab(true);
    tick(2000);
    PRUEFE(regler_befehl(RR_B_SERVICE, 1) == RR_FEHLER_AKTIV);
    PRUEFE(service(true) == 409 && sagt("F01") && service(false) == 200);
    regler_fuehler_ab(false);
    tick(2000);
    PRUEFE(quittiere(0) == 200);
    tick(500);
    PRUEFE(regler_einst(RR_E_KENNLINIE_BELEGT, 1) == RR_OK && regler_befehl(RR_B_EIN, 0) == RR_OK);
    tick(1000);
    PRUEFE(regler_befehl(RR_B_SERVICE, 1) == RR_FALSCHER_ZUSTAND);
    PRUEFE(service(true) == 409 && sagt("Standby"));
}

static void test_echt_zuordnung(void)
{
    static const struct { bool tausch, k, d; const char *stand, *text; } F[] = {
        {false, false, false, "fertig", "richtig zugeordnet"},
        {true, false, false, "fehler", "vertauscht"},
        {false, true, false, "fehler", "Heizung Kaffee ohne Wirkung"},
        {false, false, true, "fehler", "Heizung Dampf ohne Wirkung"},
        {false, true, true, "fehler", "Beide Heizungen ohne Wirkung"},
    };
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) {
        echt_start(F[i].tausch, F[i].k, F[i].d, false);
        echt_bis_zuordnung(false);
        PRUEFE(probe() > 0);
        PRUEFE(schritt_ist("zuordnung", F[i].stand, F[i].text));
        const cJSON *w = an(der_schritt("zuordnung"), "werte");
        if (w) printf("  Fall %zu: kaffee_k %g, dampf_k %g\n", i, an(w, "kaffee_k")->valuedouble, an(w, "dampf_k")->valuedouble);
        tick(5000);
        PRUEFE(!!(echt_flags() & RR_FL_KENNLINIE) == (i == 0));
        PRUEFE(regler_ausgaenge() == 0);
    }
    echt_start(false, false, false, true);    // Behälterbetrieb: ohne Festwasserventil kein toter Punkt
    echt_bis_zuordnung(true);
    g_echt = false;
}

// ---------------------------------------------------------------- Selbstlernender Regler (n_lernen_ablauf.c) gegen den echten Regelkern
static int lernen(const char *koerper) { sende("platine/lernen", koerper); return g_status; }
static bool lern_schritt(const char *s)
{
    hole("platine/lernen");
    return s ? ist("laeuft.schritt", s) : cJSON_IsNull(an(g_j, "laeuft"));
}
static bool bis_schritt(const char *s, int sek)
{
    for (int i = 0; i < sek; i++) {
        if (lern_schritt(s)) return true;
        tick(1000);
    }
    return false;
}
static int32_t platine_einst(uint16_t s) { const nrg_einst_t *e = n_regel_einst(&R, s); return e && e->gueltig ? e->wert : -1; }
static bool pid_ist(int kessel, int32_t kp, int32_t ki, int32_t kd)
{
    const uint16_t s = kessel ? RR_E_D_KP : RR_E_K_KP;
    return platine_einst(s) == kp && platine_einst((uint16_t)(s + 1)) == ki && platine_einst((uint16_t)(s + 2)) == kd;
}

// Eingerichtete, heiße Maschine, eingeschaltet
static void lern_start(double tk, double td, bool selbst)
{
    free(g_nv);
    g_nv = NULL;
    memset(&g_info, 0, sizeof g_info);
    g_info.platine_wahl = "auto";
    g_echt = true;
    regler_neu(tk, td);
    regler_kessel(1, 0.42, 4.5, 6);
    regler_kessel(0, 0.59, 8, 10);
    esp_start(true);
    tick(6000);
    if (!selbst) PRUEFE(lernen("{\"aktion\":\"auto\",\"an\":false}") == 200);
    PRUEFE(regler_befehl(RR_B_EIN, 0) == RR_OK);
    tick(2000);
}

static void test_lernen(void)
{
    lern_start(94, 121, false);
    hole("platine/lernen");
    PRUEFE(g_status == 200 && !wahr("auto") && lern_schritt(NULL) && ist("kessel.0.stand", "keine"));
    PRUEFE(lernen("{\"aktion\":\"starten\"}") == 400 && lernen("{\"aktion\":\"tanzen\"}") == 400 && lernen("{}") == 400);
    PRUEFE(lernen("{\"aktion\":\"zurueck\",\"kessel\":\"kaffee\"}") == 409);
    const int32_t ks = platine_einst(RR_E_SOLL_KAFFEE), ds = platine_einst(RR_E_SOLL_DAMPF);
    const int32_t kp = platine_einst(RR_E_K_KP), ki = platine_einst(RR_E_K_KI), kd = platine_einst(RR_E_K_KD);
    PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"beide\"}") == 200 && ist("laeuft.kessel", "kaffee"));
    PRUEFE(WIE_API("GET platine/lernen", true));
    PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"beide\"}") == 409);
    double hoch[2] = {0, 0}, tief[2] = {200, 200}, p_vor = 0;
    bool eins = false, vor_ok = true;
    int s = 0;
    for (; s < 3000 && !lern_schritt(NULL); s++) {
        const double p = zahl_an("laeuft.prozent");
        if (ist("laeuft.kessel", "dampf") != eins) p_vor = 0, eins = !eins;
        if (p < p_vor && p < 90) vor_ok = false;
        p_vor = p;
        tick(1000);
        for (int i = 0; i < 2; i++) {
            const double t = regler_ist(i);
            if (t > hoch[i]) hoch[i] = t;
            if (t < tief[i]) tief[i] = t;
        }
    }
    printf("  Lauf %d s, Kaffee %.1f bis %.1f, Dampf %.1f bis %.1f\n", s, tief[0], hoch[0], tief[1], hoch[1]);
    PRUEFE(s < 3000 && vor_ok);
    hole("platine/lernen");
    PRUEFE(ist("kessel.0.stand", "fertig") && ist("kessel.1.stand", "fertig"));
    PRUEFE(WIE_API("GET platine/lernen", true));
    printf("  Kaffee %.2f K/s %.1f s, Dampf %.2f K/s %.1f s, Kaffee Kp %d Ki %d Kd %d, Dampf Kp %d Ki %d Kd %d\n", zahl_an("kessel.0.modell.tempo"),
           zahl_an("kessel.0.modell.verzug_s"), zahl_an("kessel.1.modell.tempo"), zahl_an("kessel.1.modell.verzug_s"), platine_einst(RR_E_K_KP),
           platine_einst(RR_E_K_KI), platine_einst(RR_E_K_KD), platine_einst(RR_E_D_KP), platine_einst(RR_E_D_KI), platine_einst(RR_E_D_KD));
    PRUEFE(fabs(zahl_an("kessel.0.modell.tempo") - 0.59) < 0.09 && fabs(zahl_an("kessel.0.modell.verzug_s") - 8) < 2);
    PRUEFE(!pid_ist(0, kp, ki, kd) && platine_einst(RR_E_K_KP) == regler_einst_lesen(RR_E_K_KP));
    PRUEFE(platine_einst(RR_E_SOLL_KAFFEE) == ks && platine_einst(RR_E_SOLL_DAMPF) == ds);
    PRUEFE(hoch[0] < ks / 100.0 + 2 && hoch[1] < ds / 100.0 + 2);       // nie weit über das Soll
    PRUEFE(!regler_standby() && !regler_stoerung() && regler_sauber() == NULL);
    // Alte Werte zurück: trägt sie selbst ein und schaltet wieder ein
    PRUEFE(lernen("{\"aktion\":\"zurueck\",\"kessel\":\"kaffee\"}") == 200);
    PRUEFE(bis_schritt(NULL, 60) && pid_ist(0, kp, ki, kd) && !regler_standby());
    PRUEFE(cJSON_IsNull(an(g_j, "kessel.0.alt")) && cJSON_IsArray(an(g_j, "kessel.1.alt")));
    g_echt = false;
}

static void test_lernen_schwingt(void)
{
    // Nach dem Eintragen schwingt der Kessel (hier: heizt plötzlich sechsmal so stark und dreimal so träge; nur stärker hält der Regler seit 1.11 ruhig): alte Werte zurück, Maschine bleibt an
    lern_start(94, 121, false);
    const int32_t kp = platine_einst(RR_E_K_KP), ki = platine_einst(RR_E_K_KI), kd = platine_einst(RR_E_K_KD);
    PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"kaffee\"}") == 200);
    PRUEFE(bis_schritt("pruefen", 1500) && !pid_ist(0, kp, ki, kd));
    regler_kessel(0, 3.5, 24, 12);
    PRUEFE(bis_schritt(NULL, 400));
    PRUEFE(ist("kessel.0.stand", "abgebrochen") && ist("kessel.0.grund", "Neue Werte schwingen, alte gelten wieder"));
    PRUEFE(pid_ist(0, kp, ki, kd) && !regler_standby());
    g_echt = false;
}

static void test_lernen_pruefung(void)
{
    // Ein Bezug mitten in der Prüfung schaltet sie nicht ab, und wird die Maschine mit den neuen Werten nie bereit, gelten die alten wieder
    for (int f = 0; f < 3; f++) {
        lern_start(94, 121, false);
        const int32_t kp = platine_einst(RR_E_K_KP), ki = platine_einst(RR_E_K_KI), kd = platine_einst(RR_E_K_KD);
        PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"kaffee\"}") == 200);
        PRUEFE(bis_schritt("pruefen", 1500) && !pid_ist(0, kp, ki, kd));
        if (f == 0) {
            tick(5000);
            regler_hebel(true);
            tick(8000);
            PRUEFE(lern_schritt("pruefen"));
            regler_hebel(false);
            tick(3000);
            regler_kessel(0, 3.5, 24, 12);
            PRUEFE(bis_schritt(NULL, 600) && ist("kessel.0.grund", "Neue Werte schwingen, alte gelten wieder"));
        } else if (f == 1) {                     // Wirklich so schlechte Werte beendet der Regelkern vorher mit F04 oder F06: Hier meldet er nur nie „Bereit“
            int q = 0;
            for (; q < 700 && lern_schritt("pruefen"); q++) {
                tick(1000);
                rr_status_t st = R.status;
                st.zustand = RR_Z_AUFHEIZEN;
                nla_status(K, &st);
            }
            PRUEFE(q > 590 && q < 620);
            PRUEFE(bis_schritt(NULL, 60) && ist("kessel.0.grund", "Temperatur wurde nicht ruhig"));
        } else {                                 // Heizfehler in der Prüfung: eingetragen wird, sobald er quittiert ist
            regler_kessel(0, 0.004, 8, 10);
            regler_hebel(true);
            tick(60000);
            regler_hebel(false);
            PRUEFE(bis_schritt(NULL, 900) && regler_stoerung() && ist("kessel.0.grund", "Die Maschine meldet einen Fehler"));
            regler_kessel(0, 0.59, 8, 10);
            tick(2000);
            tick(1900000);                       // F06 lässt sich erst nach der Abkühlfrist quittieren
            PRUEFE(quittiere(0) == 200 && !regler_stoerung());
            tick(8000);
            PRUEFE(regler_befehl(RR_B_EIN, 0) == RR_OK);
            tick(2000);
        }
        hole("platine/lernen");
        PRUEFE(ist("kessel.0.stand", "abgebrochen") && pid_ist(0, kp, ki, kd) && !regler_standby());
    }
    g_echt = false;
}

static void test_lernen_abbruch(void)
{
    // Jeder Abbruch, auch mitten im gesenkten Soll, stellt das Soll zurück und lässt die Reglerwerte stehen
    static const char *const WAS[] = {"knopf", "hebel", "aus", "fuehler", "soll", "neustart", "stromlos"};
    for (size_t f = 0; f < sizeof WAS / sizeof WAS[0]; f++) {
        lern_start(93, 115, false);
        const int32_t ks = platine_einst(RR_E_SOLL_KAFFEE), kp = platine_einst(RR_E_K_KP), ki = platine_einst(RR_E_K_KI), kd = platine_einst(RR_E_K_KD);
        PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"kaffee\"}") == 200);
        for (int i = 0; i < 1500 && platine_einst(RR_E_SOLL_KAFFEE) == ks; i++) tick(1000);
        PRUEFE(platine_einst(RR_E_SOLL_KAFFEE) == ks - 400);
        tick(5000);
        int32_t soll = ks;
        switch (f) {
        case 0: PRUEFE(lernen("{\"aktion\":\"abbrechen\"}") == 200); break;
        case 1: regler_hebel(true); tick(3000); regler_hebel(false); break;
        case 2: PRUEFE(regler_befehl(RR_B_STANDBY, 0) == RR_OK); break;
        case 3: regler_fuehler_ab(true); tick(3000); regler_fuehler_ab(false); break;
        case 4:
            soll = ks - 100;
            char b[32];
            snprintf(b, sizeof b, "{\"wert\":%d}", soll);
            rest_von(NULL, "PUT", "regel/einstellungen/soll_kaffee", b);
            PRUEFE(g_status == 200);
            break;
        case 5: esp_start(true); break;      // ohne zu sichern: was in g_nv steht, muss reichen
        default: regler_neustart(); esp_start(true); break;
        }
        tick(15000);
        PRUEFE(lern_schritt(NULL));
        if (platine_einst(RR_E_SOLL_KAFFEE) != soll) printf("  %s: Soll %d statt %d\n", WAS[f], platine_einst(RR_E_SOLL_KAFFEE), soll);
        PRUEFE(platine_einst(RR_E_SOLL_KAFFEE) == soll && regler_einst_lesen(RR_E_SOLL_KAFFEE) == soll);
        PRUEFE(pid_ist(0, kp, ki, kd));
        if (f < 5) PRUEFE(ist("kessel.0.stand", "abgebrochen") && cJSON_IsString(an(g_j, "kessel.0.grund")));
        if (f == 2) PRUEFE(regler_standby());        // bleibt aus
        // Danach geht alles weiter: von Hand geändertes Soll bleibt stehen
        tick(5000);
        PRUEFE(platine_einst(RR_E_SOLL_KAFFEE) == soll);
    }
    // Ablehnungen: aus, Hebel oben
    lern_start(93, 115, false);
    regler_hebel(true);
    tick(500);
    PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"kaffee\"}") == 409 && sagt("Hebel"));
    regler_hebel(false);
    PRUEFE(regler_befehl(RR_B_STANDBY, 0) == RR_OK);
    tick(500);
    PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"kaffee\"}") == 409 && sagt("einschalten"));
    g_echt = false;
}

static void test_lernen_von_selbst(void)
{
    // Drei Mal kalt eingeschaltet: Danach passt sich der Regler an, beim nächsten Standby. Vorher ändert sich nichts
    lern_start(60, 80, true);
    const int32_t kp = platine_einst(RR_E_K_KP), ki = platine_einst(RR_E_K_KI), kd = platine_einst(RR_E_K_KD), dp = platine_einst(RR_E_D_KP);
    for (int n = 0; n < 3; n++) {
        for (int i = 0; i < 1200 && !regler_bereit(); i++) tick(1000);
        PRUEFE(regler_bereit());
        tick(90000);
        hole("platine/lernen");
        printf("  Aufheizen %d: gelernt Kaffee %g, Dampf %g\n", n + 1, zahl_an("kessel.0.aufheizen_gelernt"), zahl_an("kessel.1.aufheizen_gelernt"));
        if (n < 2) PRUEFE(zahl_an("kessel.1.aufheizen_gelernt") == n + 1);
        PRUEFE(pid_ist(0, kp, ki, kd) && platine_einst(RR_E_D_KP) == dp);      // im Betrieb nie
        esp_neustart();                                                      // Gelerntes überlebt
        tick(6000);
        PRUEFE(regler_befehl(RR_B_STANDBY, 0) == RR_OK);
        tick(n == 2 ? 20000 : 3000);
        PRUEFE(regler_standby());
        if (n == 2) break;
        regler_kalt(0, 60 + n);
        regler_kalt(1, 80 + n);
        tick(3000);
        PRUEFE(regler_befehl(RR_B_EIN, 0) == RR_OK);
        tick(2000);
    }
    printf("  Kaffee Kp %d Ki %d Kd %d, Dampf Kp %d Ki %d Kd %d\n", platine_einst(RR_E_K_KP), platine_einst(RR_E_K_KI), platine_einst(RR_E_K_KD),
           platine_einst(RR_E_D_KP), platine_einst(RR_E_D_KI), platine_einst(RR_E_D_KD));
    PRUEFE(platine_einst(RR_E_D_KP) > 15000 && platine_einst(RR_E_D_KP) < 23000);     // Werk 12; zu 0,42 K/s und 8 s gehört rund 19
    PRUEFE(regler_standby() && !regler_stoerung());
    // Ausgeschaltet lernt er nichts
    lern_start(60, 80, false);
    for (int i = 0; i < 1200 && !regler_bereit(); i++) tick(1000);
    tick(90000);
    hole("platine/lernen");
    PRUEFE(zahl_an("kessel.0.aufheizen_gelernt") == 0 && zahl_an("kessel.1.aufheizen_gelernt") == 0);
    g_echt = false;
}

static void test_lernen_aussetzer(void)
{
    // Kurzer Aussetzer des Fühlers (an der Maschine gesehen; ab 0,5 s verriegelt die Platine F01): Der Lauf geht weiter und misst dasselbe, in keiner Phase zu früh
    lern_start(94, 121, false);
    PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"kaffee\"}") == 200);
    const int32_t ks = platine_einst(RR_E_SOLL_KAFFEE);
    double tief = 200;
    int aus = 0, s = 0;
    for (; s < 1500 && !lern_schritt(NULL); s++) {
        if (s % 45 == 20 && !ist("laeuft.schritt", "eintragen")) {
            regler_fuehler_ab(true);
            tick(300);
            regler_fuehler_ab(false);
            tick(700);
            aus++;
        } else tick(1000);
        if (regler_ist(0) < tief) tief = regler_ist(0);
    }
    hole("platine/lernen");
    printf("  %d Aussetzer in %d s, tiefste %.2f, %s, %.2f K/s %.1f s\n", aus, s, tief, cJSON_IsString(an(g_j, "kessel.0.grund")) ? an(g_j, "kessel.0.grund")->valuestring : "fertig",
           zahl_an("kessel.0.modell.tempo"), zahl_an("kessel.0.modell.verzug_s"));
    PRUEFE(aus >= 4 && s < 1500 && ist("kessel.0.stand", "fertig") && tief < ks / 100.0 - 3.6);
    PRUEFE(fabs(zahl_an("kessel.0.modell.tempo") - 0.59) < 0.12 && fabs(zahl_an("kessel.0.modell.verzug_s") - 8) < 2.5);
    PRUEFE(platine_einst(RR_E_SOLL_KAFFEE) == ks && !regler_standby() && !regler_stoerung());
    g_echt = false;
}

static void test_lernen_nur_aus_ruhe(void)
{
    // Nach einem tiefen Bezug heizt der Kessel auch auf, aber mit kaltem Wasser und unbekannter Vorgeschichte: zählt nicht als Aufheizen
    lern_start(94, 121, true);
    for (int i = 0; i < 900 && !regler_bereit(); i++) tick(1000);
    tick(90000);
    hole("platine/lernen");
    const double k0 = zahl_an("kessel.0.aufheizen_gelernt"), d0 = zahl_an("kessel.1.aufheizen_gelernt");
    for (int n = 0; n < 2; n++) {
        regler_hebel(true);
        tick(12000);
        regler_kalt(0, platine_einst(RR_E_SOLL_KAFFEE) / 100.0 - 12);
        tick(1000);
        regler_hebel(false);
        for (int i = 0; i < 300 && !regler_bereit(); i++) tick(1000);
        tick(90000);
    }
    hole("platine/lernen");
    PRUEFE(zahl_an("kessel.0.aufheizen_gelernt") == k0 && zahl_an("kessel.1.aufheizen_gelernt") == d0);
    // Netzschalter: Die Platine heizt schon, wenn der ESP startet. Kalt genug zählt es, knapp unter dem Soll nicht
    for (int kalt = 0; kalt < 2; kalt++) {
        lern_start(kalt ? 60 : 82, kalt ? 80 : 110, true);
        tick(3000);
        esp_neustart();
        for (int i = 0; i < 1200 && !regler_bereit(); i++) tick(1000);
        tick(90000);
        hole("platine/lernen");
        PRUEFE(zahl_an("kessel.0.aufheizen_gelernt") == kalt && zahl_an("kessel.1.aufheizen_gelernt") == kalt);
    }
    g_echt = false;
}

// Ein Bezug von 25 s: Sturz unter das Soll und Überschwingen danach
static void bezug_messen(double *sturz, double *ueber)
{
    const double soll = platine_einst(RR_E_SOLL_KAFFEE) / 100.0;
    double lo = 200, hi = 0;
    regler_hebel(true);
    for (int i = 0; i < 145; i++) {
        if (i == 25) regler_hebel(false);
        tick(1000);
        const double t = regler_ist(0);
        if (t < lo && i < 60) lo = t, hi = 0;   // der Sturz kommt im Bezug. Sinkt es viel später noch einmal, war das Überschwingen trotzdem da
        if (t > hi) hi = t;
    }
    *sturz = soll - lo;
    *ueber = hi - soll;
}

static void test_lernen_bezug(void)
{
    lern_start(94, 121, true);
    for (int i = 0; i < 900 && !regler_bereit(); i++) tick(1000);
    tick(60000);
    const int32_t vor = platine_einst(RR_E_VORSTEUER_PROZENT);
    regler_hebel(true);
    tick(5000);                        // Spülen zählt nicht
    regler_hebel(false);
    tick(90000);
    PRUEFE(platine_einst(RR_E_VORSTEUER_PROZENT) == vor);
    // Fällt die Temperatur deutlich, heizt er beim nächsten Bezug mehr, bis der Sturz nicht mehr kleiner wird oder es überschwingt
    int32_t letzte = vor;
    bool klein = true;
    double sturz[8], ueber[8];
    regler_durchfluss(4);
    for (int n = 0; n < 8; n++) {
        bezug_messen(&sturz[n], &ueber[n]);
        const int32_t v = platine_einst(RR_E_VORSTEUER_PROZENT);
        if (abs(v - letzte) > 10) klein = false;
        printf("  Bezug %d mit %d %%: %.1f K Sturz, %.1f K darüber → %d %%\n", n + 1, letzte, sturz[n], ueber[n], v);
        letzte = v;
    }
    PRUEFE(letzte >= vor + 30 && sturz[7] < sturz[0] * 0.75 && ueber[7] < 2.5);
    PRUEFE(klein && letzte >= 0 && letzte <= 100 && !regler_stoerung());
    // Spülen ohne Kaffee: Die Heizung läuft voll und reicht trotzdem nicht. Mehr Vorsteuerung hülfe nicht, also bleibt sie
    regler_durchfluss(12);
    tick(60000);
    bezug_messen(&sturz[0], &ueber[0]);
    const int32_t vor_spuelen = platine_einst(RR_E_VORSTEUER_PROZENT);
    for (int n = 0; n < 3; n++) bezug_messen(&sturz[1], &ueber[1]);
    printf("  Spülen: %.1f K Sturz, %.1f K darüber → %d %%\n", sturz[1], ueber[1], platine_einst(RR_E_VORSTEUER_PROZENT));
    PRUEFE(platine_einst(RR_E_VORSTEUER_PROZENT) <= vor_spuelen);
    regler_durchfluss(2);
    for (int i = 0; i < 300 && !regler_bereit(); i++) tick(1000);
    // Zu viel davon: schießt nach dem Bezug über, also nimmt er sie zurück
    PRUEFE(regler_befehl(RR_B_STANDBY, 0) == RR_OK);
    tick(1000);
    PRUEFE(regler_einst(RR_E_K_KP, 60000) == RR_OK && regler_einst(RR_E_VORSTEUER_PROZENT, 100) == RR_OK && regler_befehl(RR_B_EIN, 0) == RR_OK);
    esp_neustart();
    tick(120000);
    for (int n = 0; n < 3; n++) {
        const int32_t alt = platine_einst(RR_E_VORSTEUER_PROZENT);
        bezug_messen(&sturz[n], &ueber[n]);
        const int32_t neu = platine_einst(RR_E_VORSTEUER_PROZENT);
        if (fabs(ueber[n] - 1.5) > 0.05) PRUEFE(neu == (ueber[n] > 1.5 ? alt - 10 : alt));   // genau an der Schwelle entscheidet das feinere Raster des ESP
        else PRUEFE(neu == alt || neu == alt - 10);
        printf("  Bezug %d mit zu viel: %.1f K Sturz, %.1f K darüber → %d %%\n", n + 1, sturz[n], ueber[n], platine_einst(RR_E_VORSTEUER_PROZENT));
    }
    PRUEFE(platine_einst(RR_E_VORSTEUER_PROZENT) <= 80);
    // Tiefer Sturz und Überschwingen zugleich, wie an der Maschine: hier ein zu großer I-Anteil. Mehr Vorsteuerung wäre falsch
    PRUEFE(regler_befehl(RR_B_STANDBY, 0) == RR_OK);
    tick(1000);
    PRUEFE(regler_einst(RR_E_K_KP, 30000) == RR_OK && regler_einst(RR_E_K_KI, 1600) == RR_OK && regler_einst(RR_E_VORSTEUER_PROZENT, 40) == RR_OK &&
           regler_befehl(RR_B_EIN, 0) == RR_OK);
    esp_neustart();
    regler_durchfluss(2);
    for (int i = 0; i < 400 && !regler_bereit(); i++) tick(1000);
    tick(90000);
    regler_durchfluss(5);
    bezug_messen(&sturz[0], &ueber[0]);
    printf("  Tief und danach zu hoch: %.1f K Sturz, %.1f K darüber, 40 → %d %%\n", sturz[0], ueber[0], platine_einst(RR_E_VORSTEUER_PROZENT));
    PRUEFE(sturz[0] > 4.5 && ueber[0] > 1.5 && ueber[0] < sturz[0] / 2 && platine_einst(RR_E_VORSTEUER_PROZENT) == 30);
    // Soll gleich nach dem Bezug gesenkt: Die hohe Temperatur ist dann kein Überschwingen
    const int32_t vor_soll = platine_einst(RR_E_VORSTEUER_PROZENT);
    regler_hebel(true);
    tick(25000);
    regler_hebel(false);
    tick(3000);
    PRUEFE(regler_einst(RR_E_SOLL_KAFFEE, 9000) == RR_OK);
    tick(120000);
    PRUEFE(platine_einst(RR_E_VORSTEUER_PROZENT) == vor_soll);
    g_echt = false;
}

// Heißes Wasser für Tee: Kaffee-Soll 60 °C. Der Abzug darf die Vorsteuerung für den Espresso nicht verstellen
static void test_lernen_warmwasser(void)
{
    lern_start(58, 121, true);
    PRUEFE(regler_einst(RR_E_SOLL_KAFFEE, 6000) == RR_OK);
    tick(400000);
    PRUEFE(fabs(regler_ist(0) - 60) < 1.5 && !regler_stoerung());
    const int32_t vor = platine_einst(RR_E_VORSTEUER_PROZENT);
    double sturz = 0, ueber = 0;
    regler_durchfluss(4);
    for (int n = 0; n < 4; n++) bezug_messen(&sturz, &ueber);
    printf("  Soll 60 °C: %.1f K Sturz, %.1f K darüber, Vorsteuerung %d → %d %%\n", sturz, ueber, vor, platine_einst(RR_E_VORSTEUER_PROZENT));
    PRUEFE(platine_einst(RR_E_VORSTEUER_PROZENT) == vor && sturz > 1.5);
    // Anlernen geht an die Grenze, die diese Platine meldet, nicht an die aus rr_einst.h (Software 1.6: Dampf ab 110 °C)
    lern_start(94, 111, false);
    PRUEFE(regler_einst(RR_E_SOLL_DAMPF, 11100) == RR_OK);
    esp_neustart();
    tick(6000);
    PRUEFE(platine_einst(RR_E_SOLL_DAMPF) == 11100);
    R.einst[RR_E_SOLL_DAMPF].min = 11000;
    PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"dampf\"}") == 409 && sagt("mindestens auf 112"));
    R.einst[RR_E_SOLL_DAMPF].min = 4000;
    PRUEFE(lernen("{\"aktion\":\"starten\",\"kessel\":\"dampf\"}") == 200);
    g_echt = false;
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    g_vertrag = datei(argv[1]);
    char *api = datei(argv[2]);
    g_api = api ? cJSON_Parse(api) : NULL;
    if (!g_vertrag || !g_api) return 2;
    g_wand = 1797000000000LL;
    g_mono = 1000;
    static const struct { const char *name; void (*f)(void); } T[] = {
        {"API-Datei", test_api_datei}, {"Fehler der Platine", test_kernfehler}, {"Warnungen", test_warnungen}, {"ohne Uhr", test_ohne_uhr}, {"Neustartgrund", test_neustartgrund},
        {"Fehler des ESP", test_espfehler}, {"vor dem Aufspielen", test_vor_dem_aufspielen}, {"kaputter Speicher", test_kaputter_speicher},
        {"Diagnose", test_diagnose}, {"Service", test_service}, {"Takt", test_takt}, {"Assistent", test_assistent}, {"Probe", test_probe}, {"Probe an der Maschine", test_probe_mitschnitt},
        {"Probe bricht ab", test_probe_abbruch}, {"Freigabe", test_freigabe}, {"Werkswert", test_werkswert}, {"CNP und F11", test_cnp_und_klebt},
        {"echt: Service", test_echt_service}, {"echt: Zuordnung", test_echt_zuordnung},
        {"Lernen", test_lernen}, {"Lernen: schwingt", test_lernen_schwingt}, {"Lernen: Prüfung", test_lernen_pruefung}, {"Lernen: Abbruch", test_lernen_abbruch}, {"Lernen: von selbst", test_lernen_von_selbst}, {"Lernen: Aussetzer", test_lernen_aussetzer}, {"Lernen: nur aus der Ruhe", test_lernen_nur_aus_ruhe}, {"Lernen: Bezug", test_lernen_bezug}, {"Lernen: Warmwasser", test_lernen_warmwasser}};
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        const int p = pruefungen, f = fehler;
        T[i].f();
        printf("%-20s %4d Prüfungen, %d Fehler\n", T[i].name, pruefungen - p, fehler - f);
    }
    n_kern_frei(K);
    cJSON_Delete(g_j);
    cJSON_Delete(g_api);
    free(api);
    free(g_vertrag);
    free(g_nv);
    printf("api_platine_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
