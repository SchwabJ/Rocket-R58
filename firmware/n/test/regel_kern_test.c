// Host-Test: Quelle „Regelrechner“ im Kern (n_regel_kern.c, n_regel_api.c) gegen einen simulierten STM32.
// Der Kern bekommt keine Display-Leitung. Alles kommt als Rahmen des STM32 über n_regel. Aufruf: regel_kern_test <protokoll.json>
// Prüft: Werte im Zustand-JSON (bestehende Wert-IDs), Verbindung still/ok, Fehler mit Regel-Texten, Absichten
// (ein, standby, Sollwert, Dampfkessel, Eco) als BEFEHL/EINST_SCHREIBEN mit Bestätigung durch Beobachtung, REST.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"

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
static int64_t g_netz_ein;   // wann die Hauptplatine gestartet ist (g_mono)
static rr_empfang_t g_emp;
static int32_t g_einst[RR_E_ANZAHL];
static rr_status_t g_st;
static bool g_lebt = true;
static int g_befehle[64], g_n_befehle;
static int g_einst_schreiben;
static int g_status_alle_ms = 100;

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
    s.laufzeit_ms = (uint32_t)(g_mono - g_netz_ein);
    s.flags = RR_FL_VERBINDUNG | RR_FL_KENNLINIE | RR_FL_SELBSTTEST_OK;
    s.soll_kaffee = (int16_t)g_einst[RR_E_SOLL_KAFFEE];
    s.soll_dampf = (int16_t)g_einst[RR_E_SOLL_DAMPF];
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

static bool wert_text(const char *id, const char *erw)
{
    cJSON *z = zustand();
    const cJSON *w = wert_obj(z, id);
    bool b = cJSON_IsString(w) && strcmp(w->valuestring, erw) == 0;
    cJSON_Delete(z);
    return b;
}

static bool wert_enthaelt(const char *id, const char *teil)
{
    cJSON *z = zustand();
    const cJSON *w = wert_obj(z, id);
    bool b = cJSON_IsString(w) && strstr(w->valuestring, teil);
    cJSON_Delete(z);
    return b;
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
static int job_ergebnis(cJSON **aus)
{
    uint32_t id = n_kern_regel_job(K);
    n_json_t j;
    nj_init(&j, 256);
    int s = 0;
    for (int i = 0; i < 100 && !s; i++) {
        tick(10);
        s = n_kern_regel_job_antwort(K, id, &j);
    }
    *aus = cJSON_Parse(j.p);
    nj_frei(&j);
    return s;
}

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

static const char *absicht_zustand(const char *art)
{
    // letzte Absicht der Art aus zustand.laufend
    static char t[24];
    t[0] = 0;
    cJSON *z = zustand();
    const cJSON *l = cJSON_GetObjectItemCaseSensitive(z, "laufend"), *e;
    cJSON_ArrayForEach(e, l)
    {
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(e, "art"), *zu = cJSON_GetObjectItemCaseSensitive(e, "zustand");
        if (cJSON_IsString(a) && strcmp(a->valuestring, art) == 0 && cJSON_IsString(zu)) snprintf(t, sizeof t, "%s", zu->valuestring);
    }
    cJSON_Delete(z);
    return t;
}

// ---------------------------------------------------------------- Tests
static void test_werte(void)
{
    // vor dem ersten STATUS: nichts bekannt, Maschine „aus“ (keine Verbindung)
    g_lebt = false;
    tick(400);
    g_lebt = true;
    PRUEFE(wert_text("maschine.zustand", "aus"));
    PRUEFE(wert_ist_null("kessel.kaffee.ist"));
    // STM32 läuft: Standby, 21 °C
    g_st.zustand = RR_Z_STANDBY;
    g_st.t_kaffee = 2100;
    g_st.t_dampf = 2250;
    g_st.t_ntc3 = RR_T_UNGUELTIG;
    g_st.t_platine = 3150;
    g_st.druck[0] = g_st.druck[1] = g_st.druck[2] = RR_T_UNGUELTIG;
    g_st.strom_maschine_ma = 1230;
    g_st.netz = RR_N_SCHALTER | RR_N_HR_SOLL;   // Schalter ein, Hauptrelais angesteuert, Rücklesen fehlt noch
    g_st.waage_cg = INT32_MIN;
    g_st.sonde_kessel = RR_S_NASS;
    tick(4000);
    PRUEFE(n_regel_bereit(&R));
    PRUEFE(wert_zahl("kessel.kaffee.ist") == 21.0);
    PRUEFE(wert_zahl("kessel.dampf.ist") == 22.5);
    PRUEFE(wert_zahl("maschine.standby") == 1);
    PRUEFE(wert_text("maschine.zustand", "standby"));
    PRUEFE(n_kern_ruhe_dunkel(K));                      // Standby: LED aus, DWIN dunkel
    PRUEFE(wert_zahl("kessel.kaffee.soll") == 93);      // aus dem Einstellungs-Cache
    PRUEFE(wert_zahl("kessel.dampf.soll") == 122);
    PRUEFE(wert_zahl("kessel.dampf.an") == 1);
    PRUEFE(wert_zahl("eco.einstellung") == 0);
    PRUEFE(wert_zahl("eco.an") == 0);                   // am Original „offen“, hier gemessen
    PRUEFE(wert_zahl("kessel.dampf.heizt") == 0);
    PRUEFE(wert_zahl("kessel.kaffee.heizt") == 0);
    PRUEFE(wert_zahl("bezug.laeuft") == 0);
    PRUEFE(wert_zahl("fehler.nummer") == 0);
    cJSON *z = zustand();
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(z, "verbindung");
    PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(v, "maschine")->valuestring, "ok") == 0);
    PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(v, "quelle")->valuestring, "regel") == 0);
    const cJSON *rg = cJSON_GetObjectItemCaseSensitive(z, "regel");
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(rg, "verbunden")));
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(rg, "einstellungen_komplett")));
    PRUEFE(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rg, "temperatur"), "platine")->valuedouble == 31.5);
    PRUEFE(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rg, "temperatur"), "ntc3")));
    PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rg, "sonden"), "kessel")->valuestring, "nass") == 0);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rg, "strom_ma"), "maschine")->valueint == 1230);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rg, "strom_ma"), "platine") == NULL);
    {
        const cJSON *nz = cJSON_GetObjectItemCaseSensitive(rg, "netz");
        PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(nz, "schalter")) && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(nz, "hauptrelais_soll")));
        PRUEFE(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(nz, "hauptrelais_ist")) && cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(nz, "lasten_frei")));
        PRUEFE(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rg, "eingaenge"), "strom") != NULL);
    }
    PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rg, "stm32"), "firmware")->valuestring, "1.0") == 0);
    cJSON_Delete(z);
    // die Absichten sind ohne Tastenweg verfügbar
    z = zustand();
    const cJSON *ab = cJSON_GetObjectItemCaseSensitive(z, "absichten");
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ab, "ein"), "verfuegbar")));
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ab, "soll_kaffee"), "verfuegbar")));
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ab, "dampfkessel"), "verfuegbar")));
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ab, "eco"), "verfuegbar")));
    cJSON_Delete(z);
}

static void test_absichten(void)
{
    // Ein: BEFEHL EIN, Bestätigung durch maschine.standby == false
    g_n_befehle = 0;
    PRUEFE(absicht("ein", NULL) == 202);
    tick(1000);
    PRUEFE(g_n_befehle == 1 && g_befehle[0] == RR_B_EIN);
    PRUEFE(strcmp(absicht_zustand("ein"), "erledigt") == 0);
    PRUEFE(wert_zahl("maschine.standby") == 0);
    PRUEFE(wert_text("maschine.zustand", "aufheizen"));
    // Sollwert Kaffee 95 °C: EINST_SCHREIBEN 9500, Cache und Wert folgen, Bestätigung
    int e0 = g_einst_schreiben;
    PRUEFE(absicht("soll_kaffee", "95") == 202);
    tick(1000);
    PRUEFE(g_einst_schreiben == e0 + 1 && g_einst[RR_E_SOLL_KAFFEE] == 9500);
    PRUEFE(wert_zahl("kessel.kaffee.soll") == 95);
    PRUEFE(strcmp(absicht_zustand("soll_kaffee"), "erledigt") == 0);
    // Sollwert Dampf 120
    PRUEFE(absicht("soll_dampf", "120") == 202);
    tick(1000);
    PRUEFE(g_einst[RR_E_SOLL_DAMPF] == 12000 && wert_zahl("kessel.dampf.soll") == 120);
    // Dampfkessel aus, Eco an (Einstellungen)
    PRUEFE(absicht("dampfkessel", "false") == 202);
    PRUEFE(absicht("eco", "true") == 202);
    tick(1500);
    PRUEFE(g_einst[RR_E_DAMPF_AN] == 0 && wert_zahl("kessel.dampf.an") == 0);
    PRUEFE(g_einst[RR_E_ECO_AN] == 1 && wert_zahl("eco.einstellung") == 1);
    PRUEFE(strcmp(absicht_zustand("dampfkessel"), "erledigt") == 0);
    PRUEFE(strcmp(absicht_zustand("eco"), "erledigt") == 0);
    g_einst[RR_E_DAMPF_AN] = 1;   // zurück (nur im Simulator), N erfährt es mit dem nächsten Einlesen
    g_einst[RR_E_ECO_AN] = 0;
    // Wirksamer Soll im Status weicht ab (Eco): kessel.*.soll bleibt die Einstellung
    g_st.soll_kaffee = 7500;
    tick(300);
    PRUEFE(wert_zahl("kessel.kaffee.soll") == 95);
    // Standby
    g_n_befehle = 0;
    PRUEFE(absicht("standby", NULL) == 202);
    tick(1000);
    PRUEFE(g_n_befehle == 1 && g_befehle[0] == RR_B_STANDBY);
    PRUEFE(wert_zahl("maschine.standby") == 1);
    PRUEFE(strcmp(absicht_zustand("standby"), "erledigt") == 0);
    // Sollwert außerhalb des Bereichs der Absicht: der Kern lehnt ab (400), der STM32 bekommt nichts
    e0 = g_einst_schreiben;
    cJSON *a;
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"soll_kaffee\",\"wert\":150}", &a) == 400);
    cJSON_Delete(a);
    tick(300);
    PRUEFE(g_einst_schreiben == e0);
    // Ein wird vom STM32 abgelehnt (falscher Zustand): nicht erledigt, Journal nennt den Grund
    g_st.zustand = RR_Z_EINRICHTUNG;
    g_st.schritt = RR_ES_KEINER;
    tick(400);
    PRUEFE(wert_zahl("maschine.standby") == 1);   // Einrichtung ohne laufenden Schritt: Heizen gesperrt
}

// N9: F04, F05, F10, F11 setzen maschine.gefahr. Apple Home bekommt das nicht mehr
static void test_gefahr(void)
{
    for (int e = 1; e <= NV_MAX_ENDPUNKTE; e++) PRUEFE(!n_kern_matter_ruhe(K, e));   // kein Kontakt meldet durch Öffnen
    static const int GEFAHR[] = {RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF, RR_F_SSR_KLEBT_KAFFEE, RR_F_SSR_KLEBT_DAMPF};
    const n_wert_t *w = &K->wert[RP_W_MASCHINE_GEFAHR];
    tick(500);
    PRUEFE(w->art == NW_BOOL && !w->b);
    for (int i = 0; i < 8; i++) {
        *(i % 2 ? &g_st.fehler_verriegelt : &g_st.fehler_aktiv) = 1u << GEFAHR[i / 2];
        tick(500);
        PRUEFE(w->art == NW_BOOL && w->b);
        g_st.fehler_aktiv = g_st.fehler_verriegelt = 0;
        tick(500);
        PRUEFE(w->art == NW_BOOL && !w->b);
    }
    g_st.fehler_aktiv = 1u << RR_F_NTC_KAFFEE;   // Gegenprobe: ein anderer Fehler setzt es nicht
    tick(500);
    PRUEFE(w->art == NW_BOOL && !w->b);
    g_st.fehler_aktiv = 0;
    tick(500);
}

static void test_bezug_fehler(void)
{
    g_st.zustand = RR_Z_BEZUG;
    g_st.bezug_ds = 123;
    g_st.stell_kaffee = 100;
    tick(600);
    PRUEFE(wert_zahl("bezug.laeuft") == 1);
    PRUEFE(fabs(wert_zahl("bezug.dauer_s") - 12.3) < 1e-9);
    PRUEFE(wert_zahl("kessel.kaffee.heizt") == 1);
    PRUEFE(wert_text("maschine.zustand", "bezug"));
    g_st.zustand = RR_Z_BEREIT;
    g_st.stell_kaffee = 0;
    tick(600);
    PRUEFE(wert_zahl("bezug.laeuft") == 0);
    PRUEFE(!n_kern_ruhe_dunkel(K));                     // Betrieb mit Schalter ein: hell
    g_st.netz = 0;                                      // Netzschalter aus (Regelrechner meldet dann gleich Standby)
    tick(600);
    PRUEFE(n_kern_ruhe_dunkel(K));
    g_st.netz = RR_N_SCHALTER | RR_N_HR_SOLL | RR_N_HR_IST | RR_N_LASTEN_FREI;
    tick(600);
    PRUEFE(!n_kern_ruhe_dunkel(K));
    // Meldung ohne Abschaltung (F20) macht die Maschine nicht zum Fehler
    g_st.fehler_verriegelt = 1u << RR_F_NEUSTART;
    g_st.fehler_aktiv = 0;
    tick(600);
    PRUEFE(wert_zahl("fehler.nummer") == 0);
    PRUEFE(!wert_text("maschine.zustand", "fehler"));
    cJSON *z = zustand();
    const cJSON *fl = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "regel"), "fehler");
    PRUEFE(cJSON_GetArraySize(fl) == 1 && cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(fl, 0), "nr")->valueint == RR_F_NEUSTART);
    cJSON_Delete(z);
    // Abschaltender Fehler: Zustand fehler, Text der Regel-Fehlertabelle (nicht der des Originals)
    g_st.zustand = RR_Z_FEHLER;
    g_st.fehler_verriegelt = 1u << RR_F_FUELLZEIT;
    g_st.fehler_aktiv = 1u << RR_F_FUELLZEIT;
    tick(600);
    PRUEFE(wert_zahl("fehler.nummer") == RR_F_FUELLZEIT);
    PRUEFE(wert_text("maschine.zustand", "fehler"));
    PRUEFE(wert_enthaelt("fehler.text", rr_fehler_text(RR_F_FUELLZEIT)));
    // Mehrere zugleich: genannt wird der, bei dem man zuerst handeln muss, nicht die kleinste Nummer (Rang wie or_merk_nr)
    const uint32_t heiss = 1u << RR_F_NTC_KAFFEE | 1u << RR_F_UEBERTEMP_KAFFEE;
    g_st.fehler_verriegelt = g_st.fehler_aktiv = heiss | 1u << RR_F_SSR_KLEBT_KAFFEE;
    tick(600);
    PRUEFE(wert_zahl("fehler.nummer") == RR_F_SSR_KLEBT_KAFFEE);
    PRUEFE(wert_enthaelt("fehler.text", rr_fehler_text(RR_F_SSR_KLEBT_KAFFEE)));
    g_st.fehler_verriegelt = g_st.fehler_aktiv = heiss;
    tick(600);
    PRUEFE(wert_zahl("fehler.nummer") == RR_F_UEBERTEMP_KAFFEE);
    // Fehler weg
    g_st.zustand = RR_Z_STANDBY;
    g_st.fehler_verriegelt = g_st.fehler_aktiv = 0;
    tick(600);
    PRUEFE(wert_zahl("fehler.nummer") == 0);
    // Wassermangel (Bit 19)
    g_st.fehler_aktiv = 1u << RR_F_WASSERMANGEL;
    tick(400);
    PRUEFE(wert_zahl("maschine.wasser_niedrig") == 1);
    g_st.fehler_aktiv = 0;
    tick(400);
}

static void test_rest(void)
{
    cJSON *a;
    // alle Einstellungen
    PRUEFE(rest("GET", "/api/v1/regel/einstellungen", NULL, &a) == 200);
    const cJSON *l = cJSON_GetObjectItemCaseSensitive(a, "einstellungen");
    PRUEFE(cJSON_GetArraySize(l) == RR_E_ANZAHL);
    const cJSON *e0 = cJSON_GetArrayItem(l, RR_E_SOLL_KAFFEE);
    PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(e0, "name")->valuestring, "soll_kaffee") == 0);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(e0, "wert")->valueint == 9500);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(e0, "min")->valueint == rr_einst_info(RR_E_SOLL_KAFFEE)->min && cJSON_GetObjectItemCaseSensitive(e0, "max")->valueint == rr_einst_info(RR_E_SOLL_KAFFEE)->max);
    PRUEFE(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(e0, "sicher")));
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(l, RR_E_OFFSET_KAFFEE), "sicher")));
    cJSON_Delete(a);
    PRUEFE(rest("GET", "/api/v1/regel/einstellungen/dampf_kp", NULL, &a) == 200);
    cJSON_Delete(a);
    PRUEFE(rest("GET", "/api/v1/regel/einstellungen/gibt_es_nicht", NULL, &a) == 404);
    cJSON_Delete(a);
    // PUT: 202 mit Job, dann Ergebnis des STM32
    PRUEFE(rest("PUT", "/api/v1/regel/einstellungen/soll_kaffee", "{\"wert\": 9400}", &a) == 202);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(a, "job")->valueint > 0);
    cJSON_Delete(a);
    PRUEFE(job_ergebnis(&a) == 200);
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(a, "ok")) && cJSON_GetObjectItemCaseSensitive(a, "wert")->valueint == 9400);
    cJSON_Delete(a);
    tick(300);
    PRUEFE(wert_zahl("kessel.kaffee.soll") == 94);
    // außerhalb der Grenzen: sofort 422
    PRUEFE(rest("PUT", "/api/v1/regel/einstellungen/soll_kaffee", "{\"wert\": 12000}", &a) == 422);
    cJSON_Delete(a);
    PRUEFE(rest("PUT", "/api/v1/regel/einstellungen/soll_kaffee", "{\"wert\": 93.5}", &a) == 400);
    cJSON_Delete(a);
    PRUEFE(rest("PUT", "/api/v1/regel/einstellungen/soll_kaffee", "{}", &a) == 400);
    cJSON_Delete(a);
    // Ablehnung durch den STM32 kommt mit seinem Ergebnis zurück
    g_einst[RR_E_SOLL_KAFFEE] = 9400;
    // Befehle
    g_n_befehle = 0;
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"quittieren\",\"fehler\":12}", &a) == 202);
    cJSON_Delete(a);
    PRUEFE(job_ergebnis(&a) == 200);
    cJSON_Delete(a);
    PRUEFE(g_n_befehle == 1 && g_befehle[0] == RR_B_QUITTIEREN);
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"ein\"}", &a) == 202);   // Zustand Standby: wird angenommen
    cJSON_Delete(a);
    PRUEFE(job_ergebnis(&a) == 200);
    cJSON_Delete(a);
    g_st.zustand = RR_Z_BEREIT;
    tick(300);
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"ein\"}", &a) == 202);   // der STM32 lehnt ab
    cJSON_Delete(a);
    PRUEFE(job_ergebnis(&a) == 409);
    PRUEFE(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(a, "ok")));
    PRUEFE(cJSON_GetObjectItemCaseSensitive(a, "code")->valueint == RR_FALSCHER_ZUSTAND);
    cJSON_Delete(a);
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"ausgang\",\"ausgang\":\"pumpe\",\"an\":true}", &a) == 202);
    cJSON_Delete(a);
    PRUEFE(job_ergebnis(&a) == 200);
    cJSON_Delete(a);
    PRUEFE(g_befehle[g_n_befehle - 1] == RR_B_AUSGANG);
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"ausgang\",\"ausgang\":\"gibtsnicht\"}", &a) == 422);
    cJSON_Delete(a);
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"einrichtung\",\"schritt\":\"ntc_kalt\"}", &a) == 202);
    cJSON_Delete(a);
    PRUEFE(job_ergebnis(&a) == 200);
    cJSON_Delete(a);
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"werkseinstellung\"}", &a) == 422);   // ohne Bestätigung
    cJSON_Delete(a);
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"tanzen\"}", &a) == 400);
    cJSON_Delete(a);
    // Fern-Ein „A“: Befehle, die Heizung, Pumpe oder Ausgänge starten, brauchen wie die Absicht „ein“ die
    // Freigabe am Gerät; Ausschalten, Abbrechen und Quittieren gehen immer (Sicherheitsprüfung)
    {
        int ri = -1;
        PRUEFE(nv_regel(&K->v, "fern_ein.modus", &ri) != NULL && ri >= 0);
        snprintf(K->regel[ri].t, sizeof K->regel[ri].t, "A");
        K->wert[RP_W_BOX_FREIGABE].art = NW_TEXT;
        snprintf(K->wert[RP_W_BOX_FREIGABE].t, sizeof K->wert[RP_W_BOX_FREIGABE].t, "aus");
        static const char *const gesperrt[] = {
            "{\"befehl\":\"ein\"}", "{\"befehl\":\"eco\",\"an\":false}", "{\"befehl\":\"spuelen\"}",
            "{\"befehl\":\"entkalken\"}", "{\"befehl\":\"einrichtung\",\"schritt\":\"ntc_sieden\"}",
            "{\"befehl\":\"eingabe\",\"wert\":1}", "{\"befehl\":\"abstimmen\",\"kessel\":\"kaffee\"}",
            "{\"befehl\":\"service\",\"an\":true}", "{\"befehl\":\"ausgang\",\"ausgang\":\"ssr_kaffee\",\"an\":true}"};
        int n_vorher = g_n_befehle;
        for (size_t i = 0; i < sizeof gesperrt / sizeof gesperrt[0]; i++) {
            PRUEFE(rest("POST", "/api/v1/regel/befehl", gesperrt[i], &a) == 403);
            PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(a, "code")->valuestring, "fern_ein") == 0);
            cJSON_Delete(a);
        }
        tick(300);
        PRUEFE(g_n_befehle == n_vorher);   // nichts ging an den STM32
        static const char *const frei[] = {
            "{\"befehl\":\"standby\"}", "{\"befehl\":\"abbruch\"}", "{\"befehl\":\"quittieren\"}",
            "{\"befehl\":\"eco\",\"an\":true}", "{\"befehl\":\"service\",\"an\":false}",
            "{\"befehl\":\"ausgang\",\"ausgang\":\"pumpe\",\"an\":false}"};
        for (size_t i = 0; i < sizeof frei / sizeof frei[0]; i++) {
            PRUEFE(rest("POST", "/api/v1/regel/befehl", frei[i], &a) == 202);
            cJSON_Delete(a);
            PRUEFE(job_ergebnis(&a) > 0);
            cJSON_Delete(a);
        }
        K->wert[RP_W_BOX_FREIGABE].art = NW_TEXT;   // der Kern setzt den Wert je Takt neu; hier direkt davor
        snprintf(K->wert[RP_W_BOX_FREIGABE].t, sizeof K->wert[RP_W_BOX_FREIGABE].t, "scharf");
        PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"ein\"}", &a) == 202);   // mit Freigabe
        cJSON_Delete(a);
        PRUEFE(job_ergebnis(&a) > 0);
        cJSON_Delete(a);
        snprintf(K->regel[ri].t, sizeof K->regel[ri].t, "frei");
        K->wert[RP_W_BOX_FREIGABE].art = NW_NULL;
        g_st.zustand = RR_Z_BEREIT;   // der simulierte STM32 hat „standby“ ausgeführt
        tick(300);
    }
    // Status roh, Rohwerte
    PRUEFE(rest("GET", "/api/v1/regel/status", NULL, &a) == 200);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(a, "t_kaffee")->valuedouble == 21.0);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(a, "zustand")->valueint == RR_Z_BEREIT);
    cJSON_Delete(a);
    PRUEFE(rest("GET", "/api/v1/regel/roh", NULL, &a) == 200);
    PRUEFE(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(a, "da")));
    cJSON_Delete(a);
    rr_roh_t roh = {.r_ntc = {3300, 3400, UINT32_MAX}, .r_platine = 10000, .sonde_hub = {5000, RR_U16_UNGUELTIG}, .leck_promille = 990,
                    .druck_mv = {500, 0, 0}, .vdda_mv = 3300, .strom_ma = 30, .strom_mitte_mv = 1502, .fluss_impulse = 7, .waage_roh = INT32_MIN,
                    .hebel_roh = 1, .leck_roh = 31000, .pid_p = {120, -40}, .pid_i = {300, 55}, .pid_d = {-15, 0}, .pid_vor = {0, 250},
                    .at_kessel = 2, .at_zyklus = 1, .at_amplitude = 123, .at_periode = 4567, .at_rest_s = 2300, .es_phase = 3};
    uint8_t rn[RR_NUTZ_MAX];
    vom_stm(RR_ROH, rn, rr_pack_roh(&roh, rn));
    PRUEFE(rest("GET", "/api/v1/regel/roh", NULL, &a) == 200);
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(a, "da")));
    PRUEFE(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(a, "r_ntc_ohm"), 0)->valueint == 3300);
    PRUEFE(cJSON_IsNull(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(a, "sonde_hub"), 1)));
    PRUEFE(cJSON_GetObjectItemCaseSensitive(a, "strom_ma")->valueint == 30 && cJSON_GetObjectItemCaseSensitive(a, "strom_mitte_mv")->valueint == 1502);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(a, "hebel_roh")->valueint == 1 && cJSON_GetObjectItemCaseSensitive(a, "leck_roh")->valueint == 31000 &&
           cJSON_GetObjectItemCaseSensitive(a, "es_phase")->valueint == 3);
    {   // PID-Anteile in % und Fortschritt der Selbstabstimmung
        const cJSON *pid = cJSON_GetObjectItemCaseSensitive(a, "pid"), *at = cJSON_GetObjectItemCaseSensitive(a, "abstimmung");
        const cJSON *kf = cJSON_GetObjectItemCaseSensitive(pid, "kaffee"), *dp = cJSON_GetObjectItemCaseSensitive(pid, "dampf");
        PRUEFE(cJSON_GetObjectItemCaseSensitive(kf, "p")->valuedouble == 12.0 && cJSON_GetObjectItemCaseSensitive(kf, "i")->valuedouble == 30.0 &&
               cJSON_GetObjectItemCaseSensitive(kf, "d")->valuedouble == -1.5);
        PRUEFE(cJSON_GetObjectItemCaseSensitive(dp, "p")->valuedouble == -4.0 && cJSON_GetObjectItemCaseSensitive(dp, "vor")->valuedouble == 25.0);
        PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(at, "kessel")->valuestring, "dampf") == 0 &&
               cJSON_GetObjectItemCaseSensitive(at, "zyklus")->valueint == 1 && cJSON_GetObjectItemCaseSensitive(at, "zyklen")->valueint == RR_AT_ZYKLEN &&
               cJSON_GetObjectItemCaseSensitive(at, "amplitude_k")->valuedouble == 1.23 && cJSON_GetObjectItemCaseSensitive(at, "periode_s")->valuedouble == 456.7 &&
               cJSON_GetObjectItemCaseSensitive(at, "rest_s")->valueint == 2300);
    }
    cJSON_Delete(a);
    PRUEFE(rest("GET", "/api/v1/regel", NULL, &a) == 200);
    PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(a, "abstimmung"), "kaffee"), "stand")->valuestring, "keine") == 0);
    cJSON_Delete(a);
    // Selbstabstimmung: N merkt die Reglerwerte vor dem Start (nicht nur der Browser)
    {
        const int st = rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"abstimmen\",\"kessel\":\"kaffee\"}", &a);
        PRUEFE(st == 200 || st == 202 || st == 409);
        cJSON_Delete(a);
        PRUEFE(rest("GET", "/api/v1/regel", NULL, &a) == 200);
        const cJSON *k = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(a, "abstimmung"), "kaffee");
        PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(k, "stand")->valuestring, "laeuft") == 0);
        const cJSON *alt = cJSON_GetObjectItemCaseSensitive(k, "alt");
        PRUEFE(cJSON_IsArray(alt) && cJSON_GetArraySize(alt) == 3 && cJSON_GetArrayItem(alt, 0)->valueint > 0);
        PRUEFE(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(a, "abstimmung"), "dampf"), "alt")));
        cJSON_Delete(a);
    }
    PRUEFE(rest("GET", "/api/v1/regel/stm32", NULL, &a) == 200);
    cJSON_Delete(a);
    PRUEFE(rest("POST", "/api/v1/regel/stm32/update", "{}", &a) == 409);   // kein Abbild eingebettet
    cJSON_Delete(a);
    // Ohne Verbindung: 503
    g_lebt = false;
    tick(1500);
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"tara\"}", &a) == 503);
    cJSON_Delete(a);
    PRUEFE(rest("PUT", "/api/v1/regel/einstellungen/soll_kaffee", "{\"wert\": 9400}", &a) == 503);
    cJSON_Delete(a);
    g_lebt = true;
}

static void test_verlust(void)
{
    // STM32 schweigt: nach 3 s „still“ → Zustand „aus“, Temperaturen unbekannt; kommt er wieder, ist alles wieder da
    g_st.zustand = RR_Z_BEREIT;
    g_lebt = true;
    tick(1000);
    PRUEFE(wert_zahl("kessel.kaffee.ist") == 21.0);
    g_lebt = false;
    tick(4000);
    PRUEFE(wert_text("maschine.zustand", "aus"));
    PRUEFE(wert_ist_null("kessel.kaffee.ist"));
    PRUEFE(wert_ist_null("maschine.standby"));
    int h0 = (int)R.hallos;
    g_lebt = true;
    tick(4000);
    PRUEFE((int)R.hallos > h0 || R.stufe >= NRG_LESEN);
    PRUEFE(wert_zahl("kessel.kaffee.ist") == 21.0);
    PRUEFE(!wert_text("maschine.zustand", "aus"));
}

static void test_sendeweg_aus(void)
{
    // Selbsttest-Zustand: Verbindung „start“ → Zustand „start“
    g_st.zustand = RR_Z_SELBSTTEST;
    tick(600);
    PRUEFE(wert_text("maschine.zustand", "start"));
    g_st.zustand = RR_Z_STANDBY;
    tick(400);
}

// Fremde Webseiten dürfen über den Browser im Heimnetz nichts auslösen (Origin), auch nicht über einen umgebogenen Namen (Host)
static void test_zugriff(void)
{
    PRUEFE(n_web_schreiben_erlaubt("rocket.local", "http://rocket.local"));
    PRUEFE(n_web_schreiben_erlaubt("Rocket.local.", "http://rocket.local."));
    PRUEFE(n_web_schreiben_erlaubt("192.168.178.50", "http://192.168.178.50"));
    PRUEFE(n_web_schreiben_erlaubt("localhost:8080", "http://localhost:8080"));
    PRUEFE(n_web_schreiben_erlaubt("rocket.fritz.box", "http://rocket.fritz.box"));
    PRUEFE(n_web_schreiben_erlaubt("rocket.speedport.ip", "http://rocket.speedport.ip"));
    PRUEFE(n_web_schreiben_erlaubt("rocket.localdomain", "http://rocket.localdomain"));
    PRUEFE(n_web_schreiben_erlaubt("[fe80::1]", "http://[fe80::1]"));
    PRUEFE(n_web_schreiben_erlaubt("rocket", NULL));                    // curl, Skripte: ohne Origin
    PRUEFE(n_web_schreiben_erlaubt("", NULL));                          // HTTP/1.0 ohne Host
    PRUEFE(!n_web_schreiben_erlaubt("rocket.local", "http://boese.example"));
    PRUEFE(!n_web_schreiben_erlaubt("rocket.local", "null"));
    PRUEFE(!n_web_schreiben_erlaubt("rocket.local", "http://rocket.local.boese.example"));
    PRUEFE(!n_web_schreiben_erlaubt("rocket.local", "http://rocket.local:81"));
    PRUEFE(!n_web_schreiben_erlaubt("boese.example", "http://boese.example"));   // DNS zeigt auf die Adresse im Heimnetz
    PRUEFE(!n_web_schreiben_erlaubt("192.168.178.50.boese.example", NULL));
    PRUEFE(!n_web_schreiben_erlaubt("1.2.3.4x", NULL));
}

// Tief geschachteltes JSON darf den Stapel des Webservers nicht sprengen: Ablehnen vor dem Lesen
static void test_tiefe(void)
{
    static char t[8192];
    n_json_t aus;
    nj_init(&aus, 256);
    memset(t, '[', 4000);
    memset(t + 4000, ']', 4000);
    PRUEFE(n_kern_api(K, "POST", "/api/v1/regel/befehl", NULL, t, 8000, "web", &aus) == 400 && strstr(aus.p, "tief"));
    const char *text = "{\"befehl\":\"[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[\\\"{{{{{{{{\"}";   // Klammern im Text zählen nicht
    (void)n_kern_api(K, "POST", "/api/v1/regel/befehl", NULL, text, strlen(text), "web", &aus);
    PRUEFE(!strstr(aus.p, "tief"));
    nj_frei(&aus);
}

// Stromschätzung der Originalplatine: Stellgröße × Heizleistung, Pumpe und Grundlast (keine Strommessung)
static double strom_wh(void) { return K->l.energie_gesamt_wh; }

static void stell(uint8_t kaffee, uint8_t dampf, bool pumpe, int ms)
{
    g_st.stell_kaffee = kaffee, g_st.stell_dampf = dampf;
    g_st.ausgaenge = pumpe ? 1u << RR_A_PUMPE : 0;
    tick(ms);
}

static void test_strom(void)
{
    R.geraet_vorgabe = RR_G_ORIGINALPLATINE;
    g_lebt = true;
    g_st.strom_maschine_ma = RR_U16_UNGUELTIG;   // die Originalplatine misst keinen Strom
    g_st.fehler_aktiv = g_st.fehler_verriegelt = 0;
    n_kern_einstellungen_laden(K, "{\"regeln\":{\"energie.pumpe_w\":150,\"energie.grundlast_w\":3}}");
    g_st.zustand = RR_Z_STANDBY;
    stell(0, 0, false, 1000);
    PRUEFE(fabs(K->l.leistung_w - 3) < 0.01);                       // Standby: nur die Grundlast
    g_st.zustand = RR_Z_AUFHEIZEN;
    stell(11, 25, false, 1000);
    PRUEFE(fabs(K->l.leistung_w - (3 + 0.11 * 1400 + 0.25 * 1400)) < 0.01);
    stell(100, 100, false, 1000);
    PRUEFE(fabs(K->l.leistung_w - 2803) < 0.01);                    // beide zugleich: nichts gedeckelt
    stell(100, 0, true, 1000);
    PRUEFE(fabs(K->l.leistung_w - 1553) < 0.01);                    // Pumpe läuft
    stell(100, 0, false, 1000);
    double vorher = strom_wh();
    nl_tag_t *t = &K->l.tage[K->l.n_tage - 1];
    double auf = t->auf_wh, bez = t->bezug_wh, tag = t->energie_wh;
    stell(100, 0, false, 60000);
    PRUEFE(fabs(strom_wh() - vorher - 1403.0 / 60) < 0.3);
    PRUEFE(fabs(t->energie_wh - tag - 1403.0 / 60) < 0.3);
    PRUEFE(fabs(t->auf_wh - auf - 1403.0 / 60) < 0.3 && t->bezug_wh == bez);   // Phase „aufheizen“
    g_st.zustand = RR_Z_BEZUG;
    stell(40, 0, true, 1000);
    auf = t->auf_wh, bez = t->bezug_wh;
    stell(40, 0, true, 10000);
    PRUEFE(fabs(t->bezug_wh - bez - 713.0 / 360) < 0.1 && t->auf_wh == auf);   // Bezug: 3 + 560 + 150 W
    cJSON *a;
    PRUEFE(rest("GET", "/api/v1/energie", NULL, &a) == 200);
    PRUEFE(strcmp(cJSON_GetObjectItemCaseSensitive(a, "herkunft")->valuestring, "geschaetzt") == 0);
    PRUEFE(cJSON_GetObjectItemCaseSensitive(a, "leistung_w")->valuedouble == 713);
    const cJSON *tage = cJSON_GetObjectItemCaseSensitive(a, "tage");
    PRUEFE(cJSON_GetArraySize(tage) == 7);
    const cJSON *h = cJSON_GetArrayItem(tage, 6);                    // ältester zuerst, heute zuletzt
    PRUEFE(h && cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(h, "kwh")) &&
           cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(h, "aufheizen_kwh")) &&
           cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(h, "bezug_kwh")));
    PRUEFE(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(tage, 0), "kwh")));
    cJSON_Delete(a);
    g_st.zustand = RR_Z_AUFHEIZEN;
    stell(100, 0, false, 2000);
    // STATUS bleibt aus: nichts hochrechnen (höchstens die Gültigkeit des letzten STATUS)
    vorher = strom_wh();
    g_lebt = false;
    tick(60000);
    PRUEFE(isnan(K->l.leistung_w));
    PRUEFE(strom_wh() - vorher < 1403.0 * 3.5 / 3600);
    g_lebt = true;
    tick(2000);
    // Lücke im Takt (Uhr springt ohne Meldung): höchstens 5 s zählen
    vorher = strom_wh();
    g_wand += 100000;
    tick(200);
    PRUEFE(strom_wh() - vorher < 1403.0 * 5.5 / 3600);
    // Ersatzplatine mit Strommessung: unverändert Strom × 230 V
    R.geraet_vorgabe = RR_G_ERSATZPLATINE;
    g_st.strom_maschine_ma = 2000;
    stell(100, 0, false, 1000);
    PRUEFE(fabs(K->l.leistung_w - 460) < 0.01);
}

static int vorbrueht(void)   // regel.bezug.vorbrueht für die App, -1 = fehlt
{
    cJSON *z = zustand();
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "regel"), "bezug"), "vorbrueht");
    const int w = cJSON_IsBool(v) ? cJSON_IsTrue(v) : -1;
    cJSON_Delete(z);
    return w;
}

// Hauptplatine ab 1.12: bezug_ds bleibt 0, bis Vorbrühen und Pause zu Ende sind. Hier zuletzt, es lässt einen Bezug zurück
static void test_vorbruehen(void)
{
    g_st.zustand = RR_Z_BEREIT;
    g_st.fehler_verriegelt = g_st.fehler_aktiv = 0;
    g_st.bezug_ds = 0;
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 1, 0));
    tick(30000);
    // ohne Vorbrühen der Einstellung wäre bezug_ds 0 nur der erste Augenblick
    g_st.zustand = RR_Z_BEZUG;
    tick(5000);
    PRUEFE(vorbrueht() == 1);
    PRUEFE(wert_zahl("bezug.laeuft") == 1 && wert_zahl("bezug.dauer_s") == 0);
    for (int ds = 1; ds <= 270; ds++) g_st.bezug_ds = (uint16_t)ds, tick(100);
    PRUEFE(vorbrueht() == 0);
    g_st.zustand = RR_Z_BEREIT;
    tick(600);
    PRUEFE(vorbrueht() == 0);
    const nl_bezug_t *b = nl_bezug_nr(&K->l, 0);
    PRUEFE(b && b->dauer_s == 27.0 && b->klasse == NLK_BEZUG);
    PRUEFE(b && b->n_kurve >= 27 && b->n_kurve <= 29);                        // die Kurve beginnt mit der Zeit, nicht am Hebel
    PRUEFE(b && llabs(K->l.letztes_bezug_ende_ms - b->start_ms - 27000) < 500);   // Beginn + Dauer = Ende
    // Hebel im Vorbrühen wieder unten: keine Zeit, kein Bezug
    const int32_t gesamt = K->l.gesamt;
    g_st.bezug_ds = 0;
    g_st.zustand = RR_Z_BEZUG;
    tick(4000);
    g_st.zustand = RR_Z_BEREIT;
    tick(600);
    b = nl_bezug_nr(&K->l, 0);
    PRUEFE(b->dauer_s == 0 && b->klasse == NLK_GESTE && K->l.gesamt == gesamt);
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 0, 0));
    tick(1000);
    g_st.zustand = RR_Z_BEZUG;
    tick(400);
    PRUEFE(vorbrueht() == 0);
    g_st.zustand = RR_Z_BEREIT;
    tick(600);
}

// „Als Rezept speichern“ nimmt das Vorbrühen vom Bezugsstart, nicht das gerade eingestellte
static void test_rezept_aus_shot(void)
{
    g_st.zustand = RR_Z_BEREIT;
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 1, 0));
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_MS, 3500, 0));
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_PAUSE, 4500, 0));
    tick(30000);
    g_st.zustand = RR_Z_BEZUG;
    g_st.bezug_ds = 0;
    tick(2000);
    for (int ds = 1; ds <= 270; ds++) g_st.bezug_ds = (uint16_t)ds, tick(100);
    g_st.zustand = RR_Z_BEREIT;
    tick(600);
    const nl_bezug_t *b = nl_bezug_nr(&K->l, 0);
    PRUEFE(b && b->klasse == NLK_BEZUG);
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 0, 0));   // danach verstellt
    tick(1000);
    char p[64];
    snprintf(p, sizeof p, "/api/v1/logbuch/%d/rezept", b ? (int)b->nr : 0);
    cJSON *o;
    PRUEFE(rest("POST", p, NULL, &o) == 201);
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "vorbruehen_an")) &&
           cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(o, "vorbruehen_ms")) == 3500 &&
           cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(o, "vorbruehen_pause_ms")) == 4500);
    cJSON_Delete(o);
}

// ---------------------------------------------------------------- Rezept anwenden (n_rezepte.c): „aktiv setzen“ stellt alles um
static cJSON *g_rz;
static const cJSON *rz_get(void)
{
    cJSON_Delete(g_rz);
    PRUEFE(rest("GET", "/api/v1/rezepte", NULL, &g_rz) == 200);
    return g_rz;
}
static double rz_zahl(const char *name)
{
    const cJSON *x = cJSON_GetObjectItem(rz_get(), name);
    return cJSON_IsNumber(x) ? x->valuedouble : -1;
}
static bool anw_ist(const cJSON *o, const char *stand)
{
    const cJSON *a = cJSON_GetObjectItem(o, "anwenden"), *s = cJSON_GetObjectItem(a, "stand");
    return cJSON_IsString(s) && strcmp(s->valuestring, stand) == 0;
}
static bool teil_ist(const cJSON *o, const char *teil, const char *stand)
{
    const cJSON *a = cJSON_GetObjectItem(o, "anwenden"), *t;
    cJSON_ArrayForEach(t, cJSON_GetObjectItem(a, "teile"))
        if (strcmp(cJSON_GetObjectItem(t, "teil")->valuestring, teil) == 0)
            return strcmp(cJSON_GetObjectItem(t, "stand")->valuestring, stand) == 0;
    return false;
}
static int rz_neu(const char *koerper)
{
    cJSON *o;
    int st = rest("POST", "/api/v1/rezepte", koerper, &o);
    PRUEFE(st == 201);
    int id = st == 201 ? (int)cJSON_GetObjectItem(o, "id")->valuedouble : 0;
    cJSON_Delete(o);
    return id;
}
static cJSON *rz_put(const char *was, int id)
{
    char p[64], t[32];
    snprintf(p, sizeof p, "/api/v1/rezepte/%s", was);
    if (id) snprintf(t, sizeof t, "{\"id\":%d}", id);
    else snprintf(t, sizeof t, "{\"id\":null}");
    cJSON *o;
    PRUEFE(rest("PUT", p, t, &o) == 200);
    return o;
}
#define ZIEL(i) nk_regel_zahl(K, NL_ZIEL_ID[i], -1)

static void test_rezept_anwenden(void)
{
    g_lebt = true;
    g_st.zustand = RR_Z_BEREIT;
    g_st.fehler_verriegelt = g_st.fehler_aktiv = 0;
    g_st.bezug_ds = 0;
    g_einst[RR_E_SOLL_KAFFEE] = 9300;
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 0, 0));
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_MS, 2000, 0));
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_PAUSE, 3000, 0));
    tick(20000);
    cJSON *o;
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"shot.ziel_von_s\":25,\"shot.ziel_bis_s\":30,\"shot.warn_ab_s\":35}", &o) == 200);
    cJSON_Delete(o);
    const int a = rz_neu("{\"kurzname\":\"A\",\"kaffee_soll\":94,\"dampf_soll\":122,\"ziel_von_s\":23,\"ziel_bis_s\":28,"
                         "\"vorbruehen_an\":true,\"vorbruehen_ms\":4000,\"vorbruehen_pause_ms\":6000}");
    const int b = rz_neu("{\"kurzname\":\"B\",\"kaffee_soll\":91,\"ziel_von_s\":36,\"ziel_bis_s\":40,\"vorbruehen_an\":false}");
    const int leer = rz_neu("{\"kurzname\":\"leer\"}");
    // ohne Stellwerte: nichts anzuwenden
    o = rz_put("aktiv", leer);
    PRUEFE(!cJSON_GetObjectItem(o, "anwenden"));
    cJSON_Delete(o);
    // alles in einem Schritt
    o = rz_put("aktiv", a);
    PRUEFE(anw_ist(o, "laeuft") && cJSON_GetArraySize(cJSON_GetObjectItem(cJSON_GetObjectItem(o, "anwenden"), "teile")) == 4);
    cJSON_Delete(o);
    tick(5000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9400 && g_einst[RR_E_SOLL_DAMPF] == 12200);
    PRUEFE(g_einst[RR_E_VORBRUEHEN_AN] == 1 && g_einst[RR_E_VORBRUEHEN_MS] == 4000 && g_einst[RR_E_VORBRUEHEN_PAUSE] == 6000);
    PRUEFE(ZIEL(0) == 23 && ZIEL(1) == 28 && ZIEL(2) == 35);
    const cJSON *g = rz_get();
    PRUEFE(cJSON_IsNull(cJSON_GetObjectItem(g, "anwenden")));   // alles angekommen: die Liste meldet nichts mehr
    // während eines Bezugs: nichts ändern, danach nachholen; „zu lang ab“ rückt hinter das neue Fenster
    g_st.zustand = RR_Z_BEZUG;
    g_st.bezug_ds = 0;
    tick(2000);
    g_st.bezug_ds = 100;
    tick(1000);
    const int n0 = g_einst_schreiben;
    o = rz_put("aktiv", b);
    PRUEFE(anw_ist(o, "wartet"));
    cJSON_Delete(o);
    tick(5000);
    PRUEFE(g_einst_schreiben == n0 && g_einst[RR_E_VORBRUEHEN_AN] == 1 && ZIEL(0) == 23);
    g_st.zustand = RR_Z_BEREIT;
    tick(5000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9100 && g_einst[RR_E_VORBRUEHEN_AN] == 0 && g_einst[RR_E_VORBRUEHEN_MS] == 4000);
    PRUEFE(ZIEL(0) == 36 && ZIEL(1) == 40 && ZIEL(2) == 47);
    PRUEFE(cJSON_IsNull(cJSON_GetObjectItem(rz_get(), "anwenden")));
    // Antwort bleibt aus: nach der Frist als Fehler gemeldet, nicht still
    o = rz_put("aktiv", a);
    g_lebt = false;
    cJSON_Delete(o);
    tick(60000);
    g = rz_get();
    PRUEFE(anw_ist(g, "fehler") && teil_ist(g, "vorbruehen", "fehler") && teil_ist(g, "zielfenster", "ok"));
    // Hauptplatine nicht erreichbar: sofort gemeldet
    o = rz_put("aktiv", b);
    PRUEFE(anw_ist(o, "fehler") && teil_ist(o, "kaffee_soll", "fehler") && teil_ist(o, "vorbruehen", "fehler"));
    cJSON_Delete(o);
    g_lebt = true;
    tick(30000);
    // Standardrezept: beim Einschalten wieder aktiv, wenn ein anderes gewählt war
    o = rz_put("standard", a);
    cJSON_Delete(o);
    o = rz_put("aktiv", b);
    cJSON_Delete(o);
    tick(5000);
    g_st.zustand = RR_Z_STANDBY;
    tick(3000);
    PRUEFE(rz_zahl("aktiv") == b);
    g_st.zustand = RR_Z_AUFHEIZEN;
    tick(8000);
    PRUEFE(rz_zahl("aktiv") == a && rz_zahl("standard") == a);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9400 && g_einst[RR_E_VORBRUEHEN_AN] == 1 && ZIEL(0) == 23);
    // von Hand geändert: gilt, bis wieder angewendet wird
    PRUEFE(absicht("soll_kaffee", "96") == 202);
    tick(3000);
    g_st.zustand = RR_Z_STANDBY;
    tick(3000);
    g_st.zustand = RR_Z_BEREIT;
    tick(8000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9600);
    // nach Netz-Ein (Kern neu: noch kein bekannter Zustand)
    o = rz_put("aktiv", b);
    cJSON_Delete(o);
    tick(5000);
    K->rz.war_an = false;
    tick(8000);
    PRUEFE(rz_zahl("aktiv") == a && g_einst[RR_E_SOLL_KAFFEE] == 9400);
    // Nur der ESP startet neu (Update), die Hauptplatine läuft weiter: Das gewählte Rezept bleibt
    o = rz_put("aktiv", b);
    cJSON_Delete(o);
    tick(5000);
    K->rz.war_an = K->rz.gesehen = false;
    PRUEFE(g_mono - g_netz_ein > 300000);
    tick(8000);
    PRUEFE(rz_zahl("aktiv") == b && g_einst[RR_E_SOLL_KAFFEE] == 9100);
    // Netz-Ein: beide starten zusammen
    K->rz.war_an = K->rz.gesehen = false;
    g_netz_ein = g_mono - 20000;
    tick(8000);
    PRUEFE(rz_zahl("aktiv") == a && g_einst[RR_E_SOLL_KAFFEE] == 9400);
    // ohne Standard bleibt alles wie gewählt
    o = rz_put("standard", 0);
    cJSON_Delete(o);
    o = rz_put("aktiv", b);
    cJSON_Delete(o);
    tick(5000);
    g_st.zustand = RR_Z_STANDBY;
    tick(3000);
    g_st.zustand = RR_Z_BEREIT;
    tick(8000);
    PRUEFE(rz_zahl("aktiv") == b && g_einst[RR_E_SOLL_KAFFEE] == 9100);
    cJSON_Delete(g_rz);
    g_rz = NULL;
}

// STANDBY und gleich EIN bei Hebel oben, bevor der neue STATUS da ist: EIN wird angenommen und geht danach hinaus
static void test_ein_gleich_nach_standby(void)
{
    g_lebt = true;
    g_st.zustand = RR_Z_BEREIT;
    g_st.eingaenge = 1u << RR_I_HEBEL;
    tick(1000);
    g_n_befehle = 0;
    PRUEFE(absicht("standby", NULL) == 202);
    tick(10);
    PRUEFE(absicht("ein", NULL) == 202);
    tick(2000);
    PRUEFE(g_n_befehle == 2 && g_befehle[0] == RR_B_STANDBY && g_befehle[1] == RR_B_EIN);
    PRUEFE(g_st.zustand == RR_Z_AUFHEIZEN);
    g_st.eingaenge = 0;
    tick(12000);   // über die Frist von 10 s: Keine der beiden meldet nachträglich „keine Bestätigung“
    PRUEFE(strcmp(absicht_zustand("standby"), "gescheitert") != 0);
    PRUEFE(strcmp(absicht_zustand("ein"), "erledigt") == 0);
}

// Neustart aus eigenem Anlass (Bluetooth wieder bei Bedarf): nie im Bezug und nie mit dem Hebel oben
static void test_neustart_leise(void)
{
    g_lebt = true;
    g_st.zustand = RR_Z_BEZUG;
    g_st.eingaenge = 1u << RR_I_HEBEL;
    tick(1000);
    PRUEFE(!n_kern_neustart_leise(K, "x") && !n_kern_neustart_angefordert(K));
    g_st.zustand = RR_Z_BEREIT;      // beendet, der Hebel steht noch oben
    tick(1000);
    PRUEFE(!n_kern_neustart_leise(K, "x") && !n_kern_neustart_angefordert(K));
    g_st.zustand = RR_Z_BEZUG;       // Hebel unten, die Maschine meldet noch den Bezug
    g_st.eingaenge = 0;
    tick(1000);
    PRUEFE(!n_kern_neustart_leise(K, "x") && !n_kern_neustart_angefordert(K));
    g_st.zustand = RR_Z_BEREIT;
    g_lebt = false;                  // Verbindung weg: Ob jemand bezieht, weiß dann keiner
    tick(20000);
    PRUEFE(!n_kern_neustart_leise(K, "x") && !n_kern_neustart_angefordert(K));
    g_lebt = true;
    tick(3000);
    PRUEFE(n_kern_neustart_leise(K, "x") && n_kern_neustart_angefordert(K));
}

// Shot gleich nach „Verwenden“: Das Vorbrühen wartet auf das Ende, auch wenn der Bezug länger dauert als die Frist
static void test_rezept_dann_bezug(void)
{
    g_lebt = true;
    g_st.zustand = RR_Z_BEREIT;
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 0, 0));
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_MS, 2000, 0));
    tick(3000);
    const int id = rz_neu("{\"kurzname\":\"C\",\"vorbruehen_an\":true,\"vorbruehen_ms\":4500,\"vorbruehen_pause_ms\":5000}");
    cJSON *o = rz_put("aktiv", id);
    cJSON_Delete(o);
    g_st.zustand = RR_Z_BEZUG;
    g_st.bezug_ds = 0;
    stm_status();
    n_regel_schritt(&R, g_mono);
    for (int i = 0; i < 40; i++) {
        g_st.bezug_ds = (uint16_t)(i * 10);
        tick(1000);
    }
    PRUEFE(anw_ist(rz_get(), "laeuft") && g_einst[RR_E_VORBRUEHEN_AN] == 0);
    g_st.zustand = RR_Z_BEREIT;
    tick(5000);
    PRUEFE(g_einst[RR_E_VORBRUEHEN_AN] == 1 && g_einst[RR_E_VORBRUEHEN_MS] == 4500 && g_einst[RR_E_VORBRUEHEN_PAUSE] == 5000);
    PRUEFE(cJSON_IsNull(cJSON_GetObjectItem(rz_get(), "anwenden")));
    // Bricht die Verbindung mitten im Bezug ab, bleibt es nicht für immer offen
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 0, 0));
    tick(3000);
    PRUEFE(g_einst[RR_E_VORBRUEHEN_AN] == 0);
    o = rz_put("aktiv", id);
    cJSON_Delete(o);
    g_st.zustand = RR_Z_BEZUG;
    stm_status();
    tick(2000);
    g_lebt = false;
    tick(60000);
    PRUEFE(anw_ist(rz_get(), "fehler") && teil_ist(rz_get(), "vorbruehen", "fehler"));
    g_lebt = true;
    g_st.zustand = RR_Z_BEREIT;
    tick(30000);
    cJSON_Delete(g_rz);
    g_rz = NULL;
}

// Ein Vorbrühwert wartet noch auf das Ende des Bezugs, danach wird ein Rezept mit dem alten Wert gewählt: Das Rezept gilt.
// Dazu Zehntelsekunden, wie sie die App an der Maschine einstellt: auch als Rezept
static void test_rezept_nach_wartendem_wert(void)
{
    g_lebt = true;
    g_st.zustand = RR_Z_BEREIT;
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_AN, 1, 0));
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_MS, 2300, 0));
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_PAUSE, 3700, 0));
    tick(5000);
    const int id = rz_neu("{\"kurzname\":\"D\",\"vorbruehen_an\":true,\"vorbruehen_ms\":3000,\"vorbruehen_pause_ms\":3000}");
    PRUEFE(nrz_shots_uebernehmen(K, (uint32_t)id));
    g_st.zustand = RR_Z_BEZUG;
    g_st.bezug_ds = 50;
    tick(1000);
    PRUEFE(n_regel_einst_schreiben(&R, RR_E_VORBRUEHEN_MS, 6000, 0));
    tick(1000);
    cJSON *o = rz_put("aktiv", id);
    cJSON_Delete(o);
    tick(1000);
    PRUEFE(g_einst[RR_E_VORBRUEHEN_MS] == 2300);
    g_st.zustand = RR_Z_BEREIT;
    tick(8000);
    PRUEFE(g_einst[RR_E_VORBRUEHEN_MS] == 2300 && g_einst[RR_E_VORBRUEHEN_PAUSE] == 3700 && g_einst[RR_E_VORBRUEHEN_AN] == 1);
    cJSON_Delete(g_rz);
    g_rz = NULL;
}

// Vorbrühwert während eines Bezugs: Die Antwort sagt sofort „angenommen“, sonst meldet die App nach 10 s einen Fehler
static void test_vorbruehwert_im_bezug(void)
{
    g_st.zustand = RR_Z_BEZUG;
    tick(400);
    cJSON *a;
    PRUEFE(rest("PUT", "/api/v1/regel/einstellungen/vorbruehen_ms", "{\"wert\":3500}", &a) == 202);
    cJSON_Delete(a);
    const uint32_t job = n_kern_regel_job(K);
    n_json_t j;
    nj_init(&j, 512);
    PRUEFE(job && n_kern_regel_job_antwort(K, job, &j) == 202);
    cJSON *o = cJSON_Parse(j.p ? j.p : "");
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "ok")) && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "nach_bezug")));
    PRUEFE(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(o, "wert")) == 3500);
    cJSON_Delete(o);
    nj_frei(&j);
    g_st.zustand = RR_Z_BEREIT;
    tick(1000);
    PRUEFE(g_einst[RR_E_VORBRUEHEN_MS] == 3500);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    char *vt = datei(argv[1]);
    if (!vt) return 2;
    for (int i = 0; i < RR_E_ANZAHL; i++) g_einst[i] = rr_einst_info((uint16_t)i)->werk;
    g_wand = 1796805720000LL;
    g_mono = 1000;
    n_regel_init(&R, senden, NULL, 0x0100, 10);
    rr_empfang_init(&g_emp);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = n_kern_regel_sendeweg(&R);
    char f[200] = "";
    K = n_kern_neu(vt, strlen(vt), "3", &pf, g_wand, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        return 2;
    }
    n_kern_regel_anbinden(K, &R);
    test_werte();
    test_absichten();
    test_gefahr();
    test_bezug_fehler();
    test_rest();
    test_verlust();
    test_sendeweg_aus();
    test_zugriff();
    test_tiefe();
    test_strom();
    test_vorbruehen();
    test_rezept_aus_shot();
    test_rezept_anwenden();
    test_rezept_dann_bezug();
    test_rezept_nach_wartendem_wert();
    test_ein_gleich_nach_standby();
    test_neustart_leise();
    test_vorbruehwert_im_bezug();
    printf("regel_kern_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    n_kern_frei(K);
    free(vt);
    return fehler ? 1 : 0;
}
