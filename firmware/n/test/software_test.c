// REST und Ablage für die Software der Originalplatine (n_api_flash.c). Aufruf: software_test <vertrag>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_api_flash.h"
#include "n_intern.h"

#include "lader_abbild.h"

static int pruefungen, fehler;
#define PRUEFE(x)                                                                     \
    do {                                                                              \
        pruefungen++;                                                                 \
        if (!(x)) {                                                                   \
            if (++fehler <= 30) printf("FEHLER %s:%d: %s\n", __FILE__, __LINE__, #x); \
        }                                                                             \
    } while (0)

static nla_abbild_t abbild(uint8_t *d, size_t n, uint16_t version, unsigned saat)
{
    nla_abbild_t a;
    const char *grund = "";
    lader_abbild_bauen(d, n, version, saat);
    if (!nla_abbild_pruefen(d, n, &a, &grund)) exit(printf("künstliches Abbild wird abgelehnt: %s\n", grund));
    return a;
}

// ------------------------------------------------------------------ Flash mit Stromausfall
typedef struct {
    uint8_t d[NFA_GROESSE];
    long rest;                         // so viele Byte (Löschen: 1) gehen noch, dann ist der Strom weg
    long verbraucht;
    int kaputt;                        // das nächste Schreiben kippt ein Bit, ohne Fehler zu melden
} fl_t;

static bool fl_lesen(void *c, uint32_t v, void *d, uint32_t n)
{
    fl_t *f = c;
    if (v + n > sizeof f->d) return false;
    memcpy(d, f->d + v, n);
    return true;
}
static bool fl_schreiben(void *c, uint32_t v, const void *d, uint32_t n)
{
    fl_t *f = c;
    if (v + n > sizeof f->d) return false;
    for (uint32_t i = 0; i < n; i++) {
        if (f->rest <= 0) return false;
        f->rest--;
        f->verbraucht++;
        f->d[v + i] &= ((const uint8_t *)d)[i];    // NOR: nur 1 → 0
    }
    if (f->kaputt) {
        f->kaputt = 0;
        f->d[v + n / 2] ^= 1;
    }
    return true;
}
static bool fl_loeschen(void *c, uint32_t v)
{
    fl_t *f = c;
    if (v % NFA_SEKTOR || v + NFA_SEKTOR > sizeof f->d) return false;
    if (f->rest <= 0) return false;
    f->rest--;
    f->verbraucht++;
    memset(f->d + v, 0xFF, f->rest ? NFA_SEKTOR : NFA_SEKTOR / 2);   // der letzte Schritt vor dem Ausfall bleibt halb
    return f->rest > 0;
}

static fl_t F;
static const nfa_flash_t NF = {&F, NFA_GROESSE, fl_lesen, fl_schreiben, fl_loeschen};
static uint8_t A[NLA_ABBILD_MAX], B[NLA_ABBILD_MAX], C[NLA_ABBILD_MAX], L[NLA_ABBILD_MAX];

static bool steht(const uint8_t *d, uint32_t n, const char *name)
{
    uint32_t ln;
    char lname[NFA_NAME_MAX];
    return nfa_laden(&NF, L, &ln, lname) && ln == n && memcmp(L, d, n) == 0 && strcmp(lname, name) == 0;
}

static void ablage(void)
{
    uint32_t n;
    char name[NFA_NAME_MAX];
    memset(&F, 0xFF, sizeof F.d);
    F.rest = 1L << 30;
    F.kaputt = 0;
    PRUEFE(nfa_laden(&NF, L, &n, name) && n == 0);
    PRUEFE(nfa_ablegen(&NF, A, 900, "a.bin") && steht(A, 900, "a.bin"));
    PRUEFE(nfa_ablegen(&NF, B, sizeof B, "b.bin") && steht(B, sizeof B, "b.bin"));
    PRUEFE(!nfa_ablegen(&NF, B, NLA_ABBILD_MAX + 1, "x") && !nfa_ablegen(&NF, B, 0, "x"));
    const nfa_flash_t klein = {&F, NFA_GROESSE - 1, fl_lesen, fl_schreiben, fl_loeschen};
    PRUEFE(!nfa_ablegen(&klein, A, 900, "a") && !nfa_laden(&klein, L, &n, name));
    F.d[NFA_BANK + NFA_SEKTOR + 100] ^= 4;         // ein Bit der neueren Datei kippt: Es gilt wieder die ältere
    PRUEFE(steht(A, 900, "a.bin"));
    F.d[NFA_BANK + NFA_SEKTOR + 100] ^= 4;
    F.kaputt = 1;                                  // verfälscht geschrieben: fällt beim Zurücklesen auf
    PRUEFE(!nfa_ablegen(&NF, C, 700, "c.bin") && steht(B, sizeof B, "b.bin"));

    // Stromausfall an jeder Schreibstelle, in beide Bänke
    for (int runde = 0; runde < 2; runde++) {
        static uint8_t vorher[NFA_GROESSE];
        memset(F.d, 0xFF, sizeof F.d);
        F.rest = 1L << 30;
        PRUEFE(nfa_ablegen(&NF, A, 900, "a.bin"));
        if (runde) PRUEFE(nfa_ablegen(&NF, A, 900, "a.bin"));
        memcpy(vorher, F.d, sizeof vorher);
        F.verbraucht = 0;
        PRUEFE(nfa_ablegen(&NF, B, 700, "b.bin"));
        const long alles = F.verbraucht;
        int neu = 0;
        for (long s = 0; s <= alles; s++) {
            memcpy(F.d, vorher, sizeof vorher);
            F.rest = s;
            const bool gut = nfa_ablegen(&NF, B, 700, "b.bin");
            F.rest = 1L << 30;
            const bool ist_neu = steht(B, 700, "b.bin");
            neu += ist_neu;
            PRUEFE(ist_neu || steht(A, 900, "a.bin"));
            PRUEFE(!gut || ist_neu);
            PRUEFE(nfa_ablegen(&NF, C, 800, "c.bin") && steht(C, 800, "c.bin"));
        }
        PRUEFE(neu == 1);                          // erst mit dem letzten Byte des Kopfes
    }
}

// ------------------------------------------------------------------ REST
static n_kern_t *K;
static nla_t LA;
static n_flash_t FL;
static int64_t g_ms, g_wand;
static bool g_cnp, g_cnp_alt;

static bool raus(void *c, const uint8_t *d, size_t n) { (void)c; (void)d; (void)n; return true; }
static int g_blind;
static bool raus_blind(void *c, const uint8_t *d, size_t n) { g_blind++; return raus(c, d, n); }
static bool einstieg(void *c) { (void)c; return true; }
static void baud(void *c, uint32_t b) { (void)c; (void)b; }

static void cnp_json(void *c, n_json_t *j) { (void)c; nj_obj(j); nj_kb(j, "eingebaut", true); nj_obj_ende(j); }
static bool cnp_laeuft(void *c) { (void)c; return g_cnp; }
static bool cnp_lauf(void *c, n_json_t *j)
{
    (void)c;
    if (!g_cnp && !g_cnp_alt) return false;
    nj_obj(j);
    nj_ks(j, "art", "cnp_ansehen");
    nj_obj_ende(j);
    return true;
}

static void vom_chip(uint8_t typ, const uint8_t *p, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    nla_empfang(&LA, b, rr_rahmen_bauen(typ, 0, p, n, b));
}

static uint8_t g_zustand = RR_Z_STANDBY;
static uint32_t g_fehler;            // STATUS.fehler_aktiv
static uint16_t g_version = 0x0100;
static uint32_t g_crc = 0x11223344;

static void lebt(int ms)               // das Programm meldet sich
{
    uint8_t p[RR_NUTZ_MAX];
    for (int i = 0; i < ms; i += 100) {
        g_ms += 100;
        g_wand += 100;
        K->ms = g_wand;
        const rr_status_t s = {.zustand = g_zustand, .fehler_aktiv = g_fehler};
        const rr_hallo_antwort_t h = {.fw_version = g_version, .bild_crc = g_crc, .geraet = RR_G_ORIGINALPLATINE};
        nla_takt(&LA, g_ms);
        vom_chip(RR_STATUS, p, rr_pack_status(&s, p));
        vom_chip(RR_HALLO_ANTWORT, p, rr_pack_hallo_antwort(&h, p));
    }
}

static int rest(const char *methode, const char *pfad, const char *koerper, const char *quelle, cJSON **aus)
{
    n_json_t j;
    nj_init(&j, 1024);
    const int s = n_kern_api(K, methode, pfad, NULL, koerper, koerper ? strlen(koerper) : 0, quelle, &j);
    if (aus) *aus = cJSON_Parse(j.p);
    nj_frei(&j);
    return s;
}
static const cJSON *feld(const cJSON *j, const char *pfad)
{
    char p[64], *rest_s = p;
    snprintf(p, sizeof p, "%s", pfad);
    for (char *t; j && (t = strsep(&rest_s, "."));) j = cJSON_GetObjectItemCaseSensitive(j, t);
    return j;
}
static const char *wort(const cJSON *j, const char *pfad)
{
    const cJSON *x = feld(j, pfad);
    return cJSON_IsString(x) ? x->valuestring : "";
}

#define SW "/api/v1/platine/software"
static int los(const char *quelle_datei, const char *quelle)
{
    char b[64];
    snprintf(b, sizeof b, "{\"quelle\":\"%s\"}", quelle_datei);
    return rest("POST", SW "/aktualisieren", b, quelle, NULL);
}

static void kern_neu(const char *vt, bool ohne_senden)
{
    static const nla_rueckrufe_t R = {.raus = raus, .raus_blind = raus_blind, .baud = baud, .einstieg = einstieg, .s3_version = 1};
    n_plattform_t pf;
    char f[200] = "";
    memset(&pf, 0, sizeof pf);
    pf.ohne_senden = ohne_senden;
    n_kern_frei(K);
    K = n_kern_neu(vt, strlen(vt), "3", &pf, g_wand = 1798040000000LL, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        exit(2);
    }
    nla_init(&LA, &R);
    memset(&FL, 0, sizeof FL);
    FL.lader = &LA;
    FL.ablage = true;
    n_flash_anbinden(K, &FL);
    g_ms = 1000;
    g_cnp = g_cnp_alt = false;
    g_zustand = RR_Z_STANDBY;
    lebt(500);
}

// Hochladen wie die Plattform: vor, ablegen, nach
static int hochladen(const char *name, const uint8_t *d, size_t n, bool gespeichert, const char *quelle, cJSON **aus)
{
    n_json_t j;
    nj_init(&j, 256);
    int s = n_flash_datei_vor(K, name, d, n, quelle, &j);
    if (!s) {
        uint8_t *kopie = malloc(n);
        const uint8_t *frei = NULL;
        memcpy(kopie, d, n);
        s = n_flash_datei_nach(K, name, kopie, n, gespeichert, &frei, &j);
        free((void *)frei);
    }
    if (aus) *aus = cJSON_Parse(j.p);
    nj_frei(&j);
    return s;
}

// ------------------------------------------------------------------ Rettung: Der Wunsch übersteht das Ausschalten
static struct { bool da, kaputt; nfl_wunsch_t w; int geschrieben; } G;      // was im NVS steht
static bool w_lesen(void *c, nfl_wunsch_t *w) { (void)c; *w = G.w; return G.da; }
static bool w_schreiben(void *c, const nfl_wunsch_t *w)
{
    (void)c;
    G.geschrieben++;
    if (G.kaputt) return false;
    G.da = w != NULL;
    if (w) G.w = *w;
    return true;
}
// Was die Oberfläche nach dem Einschalten zur verfallenen Rettung sagt
static bool letztes_sagt(const char *t)
{
    cJSON *a;
    const bool ja = rest("GET", SW, NULL, "web", &a) == 200 && cJSON_IsFalse(feld(a, "letztes.ok")) && strstr(wort(a, "letztes.text"), t);
    if (!ja) printf("  letztes: %s\n", FL.letztes_da ? FL.letztes_text : "nichts");
    cJSON_Delete(a);
    return ja;
}
static void esp_start(const char *vt, bool ohne_senden, const nla_abbild_t *mit, const nla_abbild_t *datei)
{
    kern_neu(vt, ohne_senden);
    nla_init(&LA, &(nla_rueckrufe_t){.raus = raus, .raus_blind = raus_blind, .baud = baud, .einstieg = einstieg, .s3_version = 1});
    FL.eingebaut = *mit;
    if (datei) FL.datei = *datei;
    FL.wunsch_lesen = w_lesen;
    FL.wunsch_schreiben = w_schreiben;
    n_flash_anbinden(K, &FL);
    g_blind = 0;
}
static void still(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        g_ms += 10;
        nla_takt(&LA, g_ms);
    }
}

static void rettung(const char *vt)
{
    const nla_abbild_t mit = abbild(C, sizeof C, 0x0101, 9), datei = abbild(B, 900, 0x0102, 4);
    cJSON *a;
    memset(&G, 0, sizeof G);
    // Ohne Wunsch sendet er nach dem Start nichts von selbst
    esp_start(vt, false, &mit, &datei);
    n_flash_fortsetzen(K);
    still(3000);
    PRUEFE(!nla_laeuft(&LA) && g_blind == 0 && G.geschrieben == 0);
    // Es ist nichts zu hören: Der Benutzer startet, die Oberfläche erfährt, dass er ausschalten soll
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && !strcmp(wort(a, "modus"), "unbekannt") && cJSON_IsTrue(feld(a, "update.moeglich")));
    cJSON_Delete(a);
    PRUEFE(los("datei", "web") == 200 && G.da && G.w.crc == datei.crc && G.w.starts == 0);
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && cJSON_IsTrue(feld(a, "lauf.einschalten")));
    cJSON_Delete(a);
    still(100);
    PRUEFE(g_blind >= 9);
    // Strom weg, beide gehen aus. Danach sendet er gleich im ersten Takt wieder, mit derselben Datei
    esp_start(vt, false, &mit, &datei);
    n_flash_fortsetzen(K);
    PRUEFE(nla_wartet(&LA) && LA.a.crc == datei.crc && G.da && G.w.starts == 1);
    still(10);
    PRUEFE(g_blind == 1);
    // Abbruch und Zeitablauf löschen ihn
    PRUEFE(rest("POST", SW "/abbrechen", "{}", "web", NULL) == 200);
    still(20);
    PRUEFE(!nla_laeuft(&LA) && !G.da);
    PRUEFE(los("mitgeliefert", "web") == 200 && G.da && G.w.crc == mit.crc);
    still(181000);
    PRUEFE(!nla_laeuft(&LA) && !G.da);
    // Höchstens drei Starts, dann ist Schluss
    PRUEFE(los("mitgeliefert", "web") == 200);
    for (int i = 1; i <= 4; i++) {
        esp_start(vt, false, &mit, NULL);
        n_flash_fortsetzen(K);
        PRUEFE(nla_wartet(&LA) == (i <= 3) && G.da == (i <= 3));
        if (i == 4) PRUEFE(letztes_sagt("Dreimal"));
    }
    // Andere oder keine Datei, keine Sendefreigabe, sicherer Modus: nichts senden und den Wunsch vergessen
    for (int fall = 0; fall < 3; fall++) {
        esp_start(vt, false, &mit, NULL);
        PRUEFE(los("mitgeliefert", "web") == 200 && G.da);
        esp_start(vt, fall == 1, fall == 0 ? &datei : &mit, NULL);
        K->bs_aktiv = fall == 2;
        n_flash_fortsetzen(K);
        still(1000);
        PRUEFE(!nla_laeuft(&LA) && g_blind == 0 && !G.da);
        PRUEFE(letztes_sagt(fall == 0 ? "andere Software" : fall == 1 ? "nicht freigegeben" : "sicheren Modus"));
    }
    // Der Speicher nimmt den Wunsch nicht an: gar nicht erst zum Ausschalten auffordern, danach käme nichts mehr
    esp_start(vt, false, &mit, NULL);
    G.kaputt = true;
    PRUEFE(los("mitgeliefert", "web") == 500 && !G.da);
    still(200);
    PRUEFE(!nla_laeuft(&LA));
    // … oder er lässt ihn nicht los: beim nächsten Ende noch einmal versuchen, sonst gälte er beim nächsten Start wieder
    G.kaputt = false;
    PRUEFE(los("mitgeliefert", "web") == 200 && G.da);
    G.kaputt = true;
    PRUEFE(rest("POST", SW "/abbrechen", "{}", "web", NULL) == 200);
    still(20);
    PRUEFE(!nla_laeuft(&LA) && G.da);
    G.kaputt = false;
    lebt(500);
    PRUEFE(los("mitgeliefert", "web") == 200 && !G.da);
    // Der normale Weg aus dem laufenden Programm hinterlässt keinen Wunsch
    esp_start(vt, false, &mit, NULL);
    lebt(500);
    G.geschrieben = 0;
    PRUEFE(los("mitgeliefert", "web") == 200 && nla_laeuft(&LA) && !G.da && G.geschrieben == 0);
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && cJSON_IsFalse(feld(a, "lauf.einschalten")));
    cJSON_Delete(a);
    // Ohne Rückrufe (anderes Board) geht alles wie bisher
    esp_start(vt, false, &mit, NULL);
    FL.wunsch_lesen = NULL;
    FL.wunsch_schreiben = NULL;
    n_flash_fortsetzen(K);
    PRUEFE(!nla_laeuft(&LA) && los("mitgeliefert", "web") == 200);
}

static void api(const char *vt)
{
    cJSON *a;
    kern_neu(vt, false);
    nla_abbild_t alt = abbild(C, sizeof C, 0x0101, 9);
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200);
    PRUEFE(!strcmp(wort(a, "modus"), "programm") && !strcmp(wort(a, "laeuft.version"), "1.0") && !strcmp(wort(a, "laeuft.crc"), "11223344"));
    PRUEFE(cJSON_IsNull(feld(a, "mitgeliefert")) && cJSON_IsNull(feld(a, "datei")) && cJSON_IsNull(feld(a, "lauf")) && cJSON_IsNull(feld(a, "letztes")));
    PRUEFE(cJSON_IsFalse(feld(a, "update.moeglich")) && *wort(a, "update.grund") && cJSON_IsFalse(feld(a, "cnp.eingebaut")));
    PRUEFE(feld(a, "geraet") && feld(a, "geraet")->valueint == 2 && cJSON_IsTrue(feld(a, "verbunden")));
    cJSON_Delete(a);
    PRUEFE(los("mitgeliefert", "web") == 409 && los("irgendwas", "web") == 400 && los("datei", "web") == 409);
    PRUEFE(rest("POST", SW "/abbrechen", "{}", "web", NULL) == 409);
    PRUEFE(rest("GET", SW "x", NULL, "web", NULL) == 404 && rest("POST", SW, "{}", "web", NULL) == 405);

    PRUEFE(!n_flash_neuer(K));                    // kein Abbild
    FL.eingebaut = alt;
    PRUEFE(n_flash_neuer(K));                     // 1.1 gegen 1.0
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200);
    PRUEFE(cJSON_IsTrue(feld(a, "mitgeliefert.neuer")) && cJSON_IsTrue(feld(a, "update.moeglich")) && !strcmp(wort(a, "mitgeliefert.version"), "1.1"));
    cJSON_Delete(a);
    g_version = 0x0101;                            // gleiche Version: nicht „neuer“
    lebt(200);
    PRUEFE(!n_flash_neuer(K));
    g_version = 0x0200;                            // älter als die laufende
    lebt(200);
    PRUEFE(!n_flash_neuer(K));
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && cJSON_IsFalse(feld(a, "mitgeliefert.neuer")));
    cJSON_Delete(a);
    g_version = 0x0100;
    lebt(200);

    // Zugriff
    K->sperre = true;
    PRUEFE(los("mitgeliefert", "web") == 423 && rest("POST", SW "/abbrechen", "{}", "web", NULL) == 423);
    PRUEFE(hochladen("a.bin", A, sizeof A, true, "web", NULL) == 423 && rest("GET", SW, NULL, "web", NULL) == 200);
    K->sperre = false;
    K->bs_aktiv = true;
    PRUEFE(los("mitgeliefert", "web") == 423 && hochladen("a.bin", A, sizeof A, true, "web", NULL) == 423);
    K->bs_aktiv = false;

    // Falsche Datei: 4xx mit kurzem Text
    PRUEFE(hochladen("x.bin", (const uint8_t *)"S0030000FC", 10, true, "web", &a) == 400 && strstr(wort(a, "fehler"), "s19"));
    cJSON_Delete(a);
    memcpy(B, C, sizeof B);
    B[500] ^= 1;
    PRUEFE(hochladen("x.bin", B, sizeof B, true, "web", &a) == 400 && *wort(a, "fehler") && !FL.datei.d && !FL.legt_ab);
    cJSON_Delete(a);
    PRUEFE(hochladen("ü.bin", C, sizeof C, true, "web", NULL) == 400);
    FL.ablage = false;
    PRUEFE(hochladen("a.bin", C, sizeof C, true, "web", NULL) == 409);
    FL.ablage = true;
    PRUEFE(hochladen("a.bin", C, sizeof C, false, "web", NULL) == 500 && !FL.datei.d && !FL.legt_ab);
    PRUEFE(hochladen("rocket_app.bin", C, sizeof C, true, "web", &a) == 200 && !strcmp(wort(a, "version"), "1.1") &&
           feld(a, "bytes")->valueint == (int)sizeof C);
    cJSON_Delete(a);
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && !strcmp(wort(a, "datei.name"), "rocket_app.bin"));
    cJSON_Delete(a);
    // Solange eine Datei gespeichert wird, beginnt nichts und kommt keine zweite
    n_json_t j;
    nj_init(&j, 64);
    PRUEFE(n_flash_datei_vor(K, "a", C, sizeof C, "web", &j) == 0);
    PRUEFE(los("mitgeliefert", "web") == 409 && n_flash_datei_vor(K, "b", C, sizeof C, "web", &j) == 409);
    FL.legt_ab = false;
    nj_frei(&j);

    // F04, F05, F10, F11: GET sagt schon vorher, dass es nicht geht, mit dem Fehler (der Knopf bleibt aus)
    static const int HEISS[] = {RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF, RR_F_SSR_KLEBT_KAFFEE, RR_F_SSR_KLEBT_DAMPF};
    g_zustand = RR_Z_FEHLER;
    for (int i = 0; i < 4; i++) {
        char nummer[8];
        snprintf(nummer, sizeof nummer, "F%02d", HEISS[i]);
        g_fehler = 1u << HEISS[i];
        lebt(200);
        PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && cJSON_IsFalse(feld(a, "update.moeglich")) && strstr(wort(a, "update.grund"), nummer));
        cJSON_Delete(a);
        PRUEFE(los("mitgeliefert", "web") == 409);
    }
    g_fehler = 0;
    g_zustand = RR_Z_STANDBY;
    lebt(200);
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && cJSON_IsTrue(feld(a, "update.moeglich")));
    cJSON_Delete(a);

    // CNP hat Vorrang
    FL.cnp = (nfl_cnp_t){.json = cnp_json, .lauf_json = cnp_lauf, .laeuft = cnp_laeuft};
    PRUEFE(!n_flash_cnp_am_zug(K));
    g_cnp = true;
    PRUEFE(n_flash_cnp_am_zug(K));
    PRUEFE(n_flash_belegt(&FL) && los("mitgeliefert", "web") == 409 && rest("POST", SW "/abbrechen", "{}", "web", NULL) == 409);
    PRUEFE(rest("POST", "/api/v1/matter", "{\"aktion\":\"zuruecksetzen\"}", "web", NULL) == 409);      // startet danach neu
    PRUEFE(hochladen("a.bin", C, sizeof C, true, "web", NULL) == 409);
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && !strcmp(wort(a, "lauf.art"), "cnp_ansehen") && cJSON_IsTrue(feld(a, "cnp.eingebaut")));
    cJSON_Delete(a);
    g_cnp = false;

    // Start, Lauf, Abbruch
    g_zustand = RR_Z_BEZUG;
    lebt(200);
    PRUEFE(los("mitgeliefert", "web") == 409);
    g_zustand = RR_Z_STANDBY;
    lebt(200);
    g_cnp_alt = true;                              // ein alter CNP-Lauf verdeckt das neue Update nicht
    PRUEFE(los("datei", "web") == 200 && n_flash_belegt(&FL));
    PRUEFE(los("datei", "web") == 409 && hochladen("a.bin", C, sizeof C, true, "web", NULL) == 409);
    // Ein Neustart des ESP mitten darin ließe die Platine ohne Programm zurück
    PRUEFE(rest("POST", "/api/v1/admin/neustart", "{}", "web", &a) == 409 && *wort(a, "fehler") && !n_kern_neustart_angefordert(K));
    cJSON_Delete(a);
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200 && !strcmp(wort(a, "lauf.art"), "update") && *wort(a, "lauf.schritt") &&
           cJSON_IsNull(feld(a, "lauf.fehler")) && cJSON_IsFalse(feld(a, "update.moeglich")));
    cJSON_Delete(a);
    PRUEFE(rest("POST", SW "/abbrechen", "{}", "web", &a) == 200 && cJSON_IsTrue(feld(a, "abgebrochen")));
    cJSON_Delete(a);
    lebt(1000);
    PRUEFE(rest("GET", SW, NULL, "web", &a) == 200);
    PRUEFE(!strcmp(wort(a, "lauf.schritt"), "fehler") && !strcmp(wort(a, "lauf.fehler"), "Abgebrochen"));
    PRUEFE(cJSON_IsFalse(feld(a, "letztes.ok")) && !strcmp(wort(a, "letztes.art"), "update") && feld(a, "letztes.zeit")->valuedouble >= 1798040000);
    cJSON_Delete(a);

    PRUEFE(rest("POST", "/api/v1/admin/neustart", "{}", "web", NULL) == 200 && n_kern_neustart_angefordert(K));

    // Ohne Sendefreigabe und ohne CN4
    kern_neu(vt, true);
    FL.eingebaut = alt;
    PRUEFE(los("mitgeliefert", "web") == 409 && rest("GET", SW, NULL, "web", &a) == 200 && cJSON_IsFalse(feld(a, "update.moeglich")));
    cJSON_Delete(a);
    FL.lader = NULL;
    PRUEFE(los("mitgeliefert", "lokal") == 409 && rest("GET", SW, NULL, "web", &a) == 200 && !strcmp(wort(a, "modus"), "unbekannt"));
    cJSON_Delete(a);
    K->fl = NULL;
    PRUEFE(rest("GET", SW, NULL, "web", NULL) == 404);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    FILE *d = fopen(argv[1], "rb");
    if (!d) return 2;
    static char vt[1 << 20];
    const size_t n = fread(vt, 1, sizeof vt - 1, d);
    fclose(d);
    vt[n] = 0;
    abbild(A, sizeof A, 0x0100, 1);
    abbild(B, sizeof B, 0x0200, 2);
    abbild(C, sizeof C, 0x0201, 3);
    ablage();
    api(vt);
    rettung(vt);
    n_kern_frei(K);
    printf("Software der Platine: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler != 0;
}
