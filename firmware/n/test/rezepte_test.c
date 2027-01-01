// Rezepte und Shot-Logbuch (n_rezepte.c) am Mac, dieselben Fälle wie werkzeuge/simulator/tests/test_rezepte.py,
// dazu die Ablage im Flash (NOR wie in speicher_test.c): Neustart, letzte Fassung, Löschsätze, kaputter Satz, fremde
// Version, Umkopieren in die andere Bank, Stromausfall beim Umkopieren, volles Logbuch. Den Gleichstand mit dem
// Simulator prüft vergleich.py. pruefen.sh baut den Test zweimal: Standard (S3, Prüfstand) und mit den Werten für
// den kleinen Bau (ESP32-C3).
//
//   rezepte_test <protokoll.json>     → letzte Zeile "rezepte_test: N Prüfungen, 0 Fehler"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"
#include "n_waage.h"
#include "n_shots.h"

#ifndef GROESSE
#define GROESSE 0xDA000u            // Bereich auf dem S3 (218 Sektoren)
#endif
#define UHR 1765353600000LL         // 10.12.2025: Uhr gestellt
#define OHNE_UHR 36000000LL         // 1.1.1970 10:00: Uhr nicht gestellt

static uint8_t flash[GROESSE];
static long rest = -1;              // Bytes bis zum Stromausfall, -1 = unbegrenzt
static int pruefungen, fehler;
static uint32_t neu_ab = 0xFFFFFFFFu;   // Beginn der Bereiche Rezepte/Logbuch: Schreibzugriffe dorthin zählen
static int neu_schreibzugriffe;
static char *vertrag;
static size_t vertrag_len;

#define PRUEFE(b, ...)                                                                                                \
    do {                                                                                                              \
        pruefungen++;                                                                                                 \
        if (!(b)) {                                                                                                   \
            fehler++;                                                                                                 \
            printf("FEHLER %s:%d: ", __FILE__, __LINE__);                                                             \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

static bool lesen(void *c, uint32_t a, void *d, uint32_t n)
{
    (void)c;
    if (a + n > GROESSE) return false;
    memcpy(d, flash + a, n);
    return true;
}
static bool schreiben(void *c, uint32_t a, const void *d, uint32_t n)
{
    (void)c;
    if (a + n > GROESSE) return false;
    if (a + n > neu_ab) neu_schreibzugriffe++;
    uint32_t m = n;
    if (rest >= 0 && (long)m > rest) m = (uint32_t)rest;
    for (uint32_t i = 0; i < m; i++) flash[a + i] &= ((const uint8_t *)d)[i];
    if (rest >= 0) rest -= m;
    return m == n;
}
static bool loeschen(void *c, uint32_t a)
{
    (void)c;
    if (a % 4096 || a + 4096 > GROESSE || rest == 0) return false;
    if (a + 4096 > neu_ab) neu_schreibzugriffe++;
    memset(flash + a, 0xFF, 4096);
    return true;
}
static void info(void *c, n_system_info_t *i)
{
    (void)c;
    memset(i, 0, sizeof *i);
    i->fw = "rezepte_test";
    i->heap_frei = i->psram_frei = -1;
    i->ntp_letzte_ms = N_KEINE;
}

// mit_flash: Bereich wie auf dem Gerät; sonst wie der Prüfstand ohne „F“ (beide Bänke im RAM)
static n_kern_t *starten(bool mit_flash, int64_t ms)
{
    static n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.system_info = info;
    if (mit_flash) {
        pf.speicher_groesse = GROESSE;
        pf.speicher_lesen = lesen;
        pf.speicher_schreiben = schreiben;
        pf.speicher_loeschen = loeschen;
    }
    rest = -1;
    char f[200] = "";
    n_kern_t *k = n_kern_neu(vertrag, vertrag_len, "1a", &pf, ms, f, sizeof f);
    if (!k) {
        printf("Kern startet nicht: %s\n", f);
        exit(2);
    }
    return k;
}

static void flash_leeren(void) { memset(flash, 0xFF, sizeof flash); }

// API-Aufruf; Antwort als cJSON (vom Aufrufer freizugeben)
static int api(n_kern_t *k, const char *methode, const char *pfad, const char *query, const char *koerper,
               cJSON **antwort)
{
    char p[128];
    snprintf(p, sizeof p, "/api/v1/%s", pfad);
    n_json_t aus;
    nj_init(&aus, 256);
    int st = n_kern_api(k, methode, p, query, koerper, koerper ? strlen(koerper) : 0, "web", &aus);
    if (antwort) *antwort = cJSON_Parse(aus.p);
    nj_frei(&aus);
    return st;
}

static int api_frei(n_kern_t *k, const char *methode, const char *pfad, const char *koerper)
{
    return api(k, methode, pfad, NULL, koerper, NULL);
}

static double zahl(const cJSON *o, const char *name)
{
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(o, name);
    return cJSON_IsNumber(x) ? x->valuedouble : NAN;
}
static bool ist_null(const cJSON *o, const char *name) { return cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(o, name)); }
static const char *text(const cJSON *o, const char *name)
{
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(o, name);
    return cJSON_IsString(x) ? x->valuestring : "";
}
static const char *feld(const cJSON *o, const char *name)
{
    return text(cJSON_GetObjectItemCaseSensitive(o, "felder"), name);
}

static int anlegen(n_kern_t *k, const char *koerper)
{
    cJSON *o;
    int st = api(k, "POST", "rezepte", NULL, koerper, &o);
    int id = st == 201 ? (int)zahl(o, "id") : -st;
    cJSON_Delete(o);
    return id;
}

// Rohdaten des Logbuchs: GET logbuch (alle) als cJSON
static cJSON *logbuch(n_kern_t *k)
{
    cJSON *o;
    api(k, "GET", "logbuch", "anzahl=1000", NULL, &o);
    return cJSON_GetObjectItemCaseSensitive(o, "eintraege") ? o : o;
}
static const cJSON *eintraege(const cJSON *o) { return cJSON_GetObjectItemCaseSensitive(o, "eintraege"); }

static bool hat_nr(const cJSON *o, int nr)
{
    const cJSON *e;
    cJSON_ArrayForEach(e, eintraege(o)) if ((int)zahl(e, "nr") == nr) return true;
    return false;
}

// Bezug direkt in der Logik: dauer_s lang läuft er, danach Ruhe; soll NAN = unbekannt
static n_wert_t ein[RP_W_ANZAHL], aus_w[RP_W_ANZAHL];
static void eingang(bool laeuft, double dauer, double soll)
{
    for (int i = 0; i < RP_W_ANZAHL; i++) ein[i] = nw_null();
    ein[RP_W_KESSEL_KAFFEE_IST] = nw_zahl(96);
    ein[RP_W_KESSEL_DAMPF_IST] = nw_zahl(124);
    if (!isnan(soll)) ein[RP_W_KESSEL_KAFFEE_SOLL] = nw_zahl(soll);
    ein[RP_W_KESSEL_DAMPF_SOLL] = nw_zahl(124);
    ein[RP_W_KESSEL_DAMPF_AN] = nw_bool(true);
    ein[RP_W_BEZUG_LAEUFT] = nw_bool(laeuft);
    ein[RP_W_BEZUG_DAUER_S] = nw_zahl(dauer);
    ein[RP_W_FEHLER_NUMMER] = nw_zahl(0);
    ein[RP_W_MASCHINE_STANDBY] = nw_bool(false);
    ein[RP_W_ECO_AN] = nw_bool(false);
}
static void schritt(n_kern_t *k, int64_t ms)
{
    k->ms = ms;
    nl_schritt(k, ms, ein, "ok", aus_w);
}
static int64_t lauf(n_kern_t *k, int64_t ms, int dauer_s, double soll)
{
    for (int i = 0; i < dauer_s; i++) {
        eingang(true, i + 1, soll);
        schritt(k, ms + i * 1000);
    }
    int64_t ende = ms + dauer_s * 1000LL;
    eingang(false, 0, soll);
    schritt(k, ende);
    return ende;
}
static double g_heute(void) { return aus_w[RP_W_BEZUG_KAFFEE_G_HEUTE].art == NW_ZAHL ? aus_w[RP_W_BEZUG_KAFFEE_G_HEUTE].z : NAN; }
static const nl_bezug_t *letzter(n_kern_t *k) { return nl_bezug_nr(&k->l, 0); }

// ------------------------------------------------------------------ Task 1
static void anlegen_vergibt_id_und_laesst_leeres_null(void)
{
    n_kern_t *k = starten(false, UHR);
    cJSON *o;
    int st = api(k, "POST", "rezepte", NULL, "{\"kurzname\":\"Huila\",\"bohne\":\"\",\"dosis_g\":18}", &o);
    PRUEFE(st == 201 && zahl(o, "id") == 1 && strcmp(text(o, "kurzname"), "Huila") == 0 && zahl(o, "dosis_g") == 18,
           "anlegen %d", st);
    static const char *const leer[] = {"bohne",       "roester",     "roestdatum", "getraenk", "ausbeute_g",
                                       "ziel_von_s",  "ziel_bis_s",  "kaffee_soll", "dampf_soll", "mahlgrad",
                                       "notiz",       "bestes_nr"};
    for (size_t i = 0; i < sizeof leer / sizeof *leer; i++) PRUEFE(ist_null(o, leer[i]), "%s nicht null", leer[i]);
    cJSON_Delete(o);
    st = api(k, "GET", "rezepte", NULL, NULL, &o);
    PRUEFE(st == 200 && ist_null(o, "aktiv") && zahl(o, "rezepte_max") == NRZ_REZEPTE_MAX &&
               cJSON_GetArraySize(cJSON_GetObjectItem(o, "rezepte")) == 1,
           "GET rezepte");
    double em = zahl(o, "eintraege_max");
    PRUEFE(em == (NSP_S_LOGBUCH / 2 * 4096 - 16) / 48 || em == NRZ_EINTRAEGE_MAX, "eintraege_max %g", em);
    printf("Grenzen: rezepte_max %g, eintraege_max %g, Bytes Rezepte %g, Logbuch %g\n", zahl(o, "rezepte_max"), em,
           zahl(cJSON_GetObjectItem(o, "speicher"), "rezepte_bytes_max"),
           zahl(cJSON_GetObjectItem(o, "speicher"), "logbuch_bytes_max"));
    cJSON_Delete(o);
    st = api(k, "POST", "rezepte", NULL, "{\"bohne\":\"x\",\"farbe\":1,\"id\":7}", &o);
    PRUEFE(st == 400 && strcmp(feld(o, "farbe"), "unbekanntes Feld") == 0 &&
               strcmp(feld(o, "id"), "nicht änderbar") == 0 && strcmp(feld(o, "kurzname"), "Pflichtfeld") == 0,
           "Feldfehler %d", st);
    cJSON_Delete(o);
    PRUEFE(api_frei(k, "POST", "rezepte", "[1]") == 400, "Liste statt Objekt");
    n_kern_frei(k);
}

static void grenzen_kaffee_40_100_dampf_40_126(void)
{
    n_kern_t *k = starten(false, UHR);
    static const char *const schlecht[] = {"\"kaffee_soll\":39", "\"kaffee_soll\":101", "\"kaffee_soll\":94.5",
                                           "\"kaffee_soll\":true", "\"dampf_soll\":39", "\"dampf_soll\":127",
                                           "\"dosis_g\":0", "\"dosis_g\":18.25"};
    static const char *const gut[] = {"\"kaffee_soll\":40", "\"kaffee_soll\":100", "\"dampf_soll\":40",
                                      "\"dampf_soll\":126", "\"dosis_g\":18.3"};
    char b[96];
    for (size_t i = 0; i < sizeof schlecht / sizeof *schlecht; i++) {
        snprintf(b, sizeof b, "{\"kurzname\":\"a\",%s}", schlecht[i]);
        PRUEFE(anlegen(k, b) == -400, "%s angenommen", schlecht[i]);
    }
    for (size_t i = 0; i < sizeof gut / sizeof *gut; i++) {
        snprintf(b, sizeof b, "{\"kurzname\":\"a\",%s}", gut[i]);
        PRUEFE(anlegen(k, b) > 0, "%s abgelehnt", gut[i]);
    }
    n_kern_frei(k);
}

static void ziel_nur_paarweise_und_von_le_bis(void)
{
    n_kern_t *k = starten(false, UHR);
    cJSON *o;
    int st = api(k, "POST", "rezepte", NULL, "{\"kurzname\":\"a\",\"ziel_von_s\":27}", &o);
    PRUEFE(st == 400 && strcmp(feld(o, "ziel_bis_s"), "von und bis gemeinsam angeben") == 0, "nur von");
    cJSON_Delete(o);
    st = api(k, "POST", "rezepte", NULL, "{\"kurzname\":\"a\",\"ziel_von_s\":30,\"ziel_bis_s\":30}", &o);
    PRUEFE(st == 400 && strcmp(feld(o, "ziel_von_s"), "„von“ muss kleiner sein als „bis“") == 0, "von = bis");
    cJSON_Delete(o);
    st = api(k, "POST", "rezepte", NULL, "{\"kurzname\":\"a\",\"ziel_von_s\":9,\"ziel_bis_s\":61}", &o);
    PRUEFE(st == 400 && strcmp(feld(o, "ziel_von_s"), "10 bis 60 s") == 0 && strcmp(feld(o, "ziel_bis_s"), "10 bis 60 s") == 0,
           "Grenzen wie die Regeln");
    cJSON_Delete(o);
    int id = anlegen(k, "{\"kurzname\":\"a\",\"ziel_von_s\":27,\"ziel_bis_s\":30}");
    PRUEFE(id > 0, "Fenster abgelehnt");
    char p[32];
    snprintf(p, sizeof p, "rezepte/%d", id);
    PRUEFE(api_frei(k, "PUT", p, "{\"ziel_bis_s\":null}") == 400, "nur bis geleert");
    st = api(k, "PUT", p, NULL, "{\"ziel_von_s\":null,\"ziel_bis_s\":null}", &o);
    PRUEFE(st == 200 && ist_null(o, "ziel_von_s"), "beide geleert %d", st);
    cJSON_Delete(o);
    n_kern_frei(k);
}

static void umlaut_an_laengengrenze(void)
{
    n_kern_t *k = starten(false, UHR);
    char b40[64] = "", b[128];
    for (int i = 0; i < 39; i++) strcat(b40, "x");
    strcat(b40, "ä");
    snprintf(b, sizeof b, "{\"kurzname\":\"a\",\"bohne\":\"%s\"}", b40);
    cJSON *o;
    int st = api(k, "POST", "rezepte", NULL, b, &o);
    PRUEFE(st == 201 && strcmp(text(o, "bohne"), b40) == 0, "40 Zeichen mit ä: %d", st);
    cJSON_Delete(o);
    snprintf(b, sizeof b, "{\"kurzname\":\"a\",\"bohne\":\"%sä\"}", b40);
    st = api(k, "POST", "rezepte", NULL, b, &o);
    PRUEFE(st == 400 && strcmp(feld(o, "bohne"), "höchstens 40 Zeichen") == 0, "41 Zeichen: %d", st);
    cJSON_Delete(o);
    PRUEFE(anlegen(k, "{\"kurzname\":\"äääääääääääääääää\"}") == -400, "17 ä");
    PRUEFE(anlegen(k, "{\"kurzname\":\"a\",\"roestdatum\":\"2026-02-30\"}") == -400, "30. Februar");
    PRUEFE(anlegen(k, "{\"kurzname\":\"a\",\"roestdatum\":\"2026-12-01\"}") > 0, "Datum abgelehnt");
    n_kern_frei(k);
}

static void aktiv_geloescht_wird_null(void)
{
    n_kern_t *k = starten(false, UHR);
    int id = anlegen(k, "{\"kurzname\":\"a\"}");
    char b[48], p[48];
    snprintf(b, sizeof b, "{\"id\":%d}", id);
    cJSON *o;
    PRUEFE(api(k, "PUT", "rezepte/aktiv", NULL, b, &o) == 200 && zahl(o, "aktiv") == id, "aktiv setzen");
    cJSON_Delete(o);
    PRUEFE(api_frei(k, "PUT", "rezepte/aktiv", "{\"id\":99}") == 400, "unbekanntes Rezept aktiv");
    PRUEFE(api(k, "PUT", "rezepte/aktiv", NULL, "{}", &o) == 400 && strcmp(feld(o, "id"), "Pflichtfeld") == 0,
           "ohne id");
    cJSON_Delete(o);
    snprintf(p, sizeof p, "rezepte/%d/loeschen", id);
    PRUEFE(api_frei(k, "POST", p, NULL) == 200, "löschen");
    api(k, "GET", "rezepte", NULL, NULL, &o);
    PRUEFE(ist_null(o, "aktiv"), "aktiv nach dem Löschen nicht null");
    cJSON_Delete(o);
    PRUEFE(api_frei(k, "POST", p, NULL) == 404, "zweimal gelöscht");
    n_kern_frei(k);
}

static void id_nie_wiederverwendet(void)
{
    n_kern_t *k = starten(false, UHR);
    int a = anlegen(k, "{\"kurzname\":\"a\"}"), b = anlegen(k, "{\"kurzname\":\"b\"}");
    char p[48];
    snprintf(p, sizeof p, "rezepte/%d/loeschen", b);
    api_frei(k, "POST", p, NULL);
    PRUEFE(a == 1 && anlegen(k, "{\"kurzname\":\"c\"}") == b + 1, "id wiederverwendet");
    n_kern_frei(k);
}

// ------------------------------------------------------------------ Task 2: Ablage im Flash
static void c3_bereiche_beginnen_hinter_verlauf(void)
{
    n_kern_t *k = starten(true, UHR);
    const nsp_bereich_t *b = k->sp.b;
    uint32_t vorher = (uint32_t)(NSP_S_BEZUEGE + NSP_S_AUFHEIZUNGEN + NSP_S_TAGE + NSP_S_VERLAUF) * 4096u;
    PRUEFE(b[NSP_BEZUEGE].start == 0 && b[NSP_VERLAUF].start + b[NSP_VERLAUF].n * 4096u == vorher,
           "bestehende Bereiche verschoben");
    PRUEFE(b[NSP_REZEPTE].start == vorher && b[NSP_LOGBUCH].start == vorher + NSP_S_REZEPTE * 4096u, "Lage");
    PRUEFE(b[NSP_LOGBUCH].start + NSP_S_LOGBUCH * 4096u <= GROESSE && k->sp.aktiv, "passt nicht in den Bereich");
#if NSP_S_BEZUEGE == 4
    // Der kleine Bau (ESP32-C3): 0x3E0000 + 0x14000 = 0x3F4000 (Rezepte), Ende genau 0x400000
    PRUEFE(GROESSE == 0x20000u && vorher == 0x14000u && b[NSP_LOGBUCH].start + NSP_S_LOGBUCH * 4096u == 0x20000u,
           "C3: Ende 0x%lx", (unsigned long)(b[NSP_LOGBUCH].start + NSP_S_LOGBUCH * 4096u));
    printf("C3: Rezepte ab 0x%lx, Logbuch ab 0x%lx, Ende 0x%lx\n", 0x3E0000ul + b[NSP_REZEPTE].start,
           0x3E0000ul + b[NSP_LOGBUCH].start, 0x3E0000ul + b[NSP_LOGBUCH].start + NSP_S_LOGBUCH * 4096ul);
#endif
    n_kern_frei(k);
}

static char *stand(n_kern_t *k)
{
    // GET rezepte und logbuch als ein Text (zum Vergleich vor und nach dem Neustart)
    n_json_t a, b;
    nj_init(&a, 256);
    nj_init(&b, 256);
    n_kern_api(k, "GET", "/api/v1/rezepte", NULL, NULL, 0, "web", &a);
    n_kern_api(k, "GET", "/api/v1/logbuch", "anzahl=1000", NULL, 0, "web", &b);
    char *s = malloc(a.n + b.n + 2);
    snprintf(s, a.n + b.n + 2, "%s\n%s", a.p, b.p);
    nj_frei(&a);
    nj_frei(&b);
    return s;
}

static void rezepte_und_eintraege_ueberstehen_neustart(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    int a = anlegen(k, "{\"kurzname\":\"Huila\",\"bohne\":\"Huila\",\"ziel_von_s\":27,\"ziel_bis_s\":30}");
    int b = anlegen(k, "{\"kurzname\":\"Zweites\"}");
    char p[48], q[48];
    snprintf(p, sizeof p, "rezepte/%d", a);
    api_frei(k, "PUT", p, "{\"notiz\":\"feiner\"}");          // geaendertes_rezept_letzte_fassung_gilt
    snprintf(p, sizeof p, "rezepte/%d/loeschen", b);
    api_frei(k, "POST", p, NULL);                              // geloeschtes_rezept_bleibt_geloescht
    snprintf(q, sizeof q, "{\"id\":%d}", a);
    api_frei(k, "PUT", "rezepte/aktiv", q);
    nl_bezug_t bz = {.nr = 7, .start_ms = UHR, .dauer_s = 28.0, .klasse = NLK_BEZUG};
    nrz_bezug_fertig(k, &bz, (uint32_t)a, 94);
    api_frei(k, "PUT", "logbuch/7", "{\"bewertung\":5}");
    api_frei(k, "POST", "logbuch/7/bestes", NULL);
    char *vorher = stand(k);
    n_kern_frei(k);
    k = starten(true, UHR);
    char *nachher = stand(k);
    PRUEFE(strcmp(vorher, nachher) == 0, "nach dem Neustart anders:\n%s\n%s", vorher, nachher);
    PRUEFE(strstr(nachher, "\"notiz\":\"feiner\"") && strstr(nachher, "\"bestes_nr\":7") &&
               !strstr(nachher, "Zweites"),
           "Inhalt %s", nachher);
    PRUEFE(anlegen(k, "{\"kurzname\":\"c\"}") == b + 1, "id nach Neustart wiederverwendet");
    free(vorher);
    free(nachher);
    n_kern_frei(k);
}

// Erster Satz der Rezepte-Bank 0 (Meta) bleibt, im Rezept-Satz dahinter ein Bit kippen
static void kaputter_satz_nur_dieser_verworfen(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    anlegen(k, "{\"kurzname\":\"eins\"}");
    anlegen(k, "{\"kurzname\":\"zwei\"}");
    uint32_t start = k->sp.b[NSP_REZEPTE].start;
    n_kern_frei(k);
    // Bank 0: Kopf 16, Meta 20, Rezept „eins“ (Satz ab 36): Nutzlast ab 48, ein Byte der Texte verfälschen
    flash[start + 36 + 12 + 20] ^= 0x01;   // „eins“ → „dins“: Prüfsumme falsch
    k = starten(true, UHR);
    char *s = stand(k);
    PRUEFE(!strstr(s, "\"eins\"") && strstr(s, "\"zwei\""), "nur der kaputte Satz fällt weg: %s", s);
    PRUEFE(k->sp.b[NSP_REZEPTE].verworfen == 1, "verworfen %lu", (unsigned long)k->sp.b[NSP_REZEPTE].verworfen);
    PRUEFE(anlegen(k, "{\"kurzname\":\"drei\"}") == 3, "id nach kaputtem Satz");
    free(s);
    n_kern_frei(k);
}

static void alte_version_ohne_absturz(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    anlegen(k, "{\"kurzname\":\"eins\"}");
    uint32_t start = k->sp.b[NSP_REZEPTE].start;
    n_kern_frei(k);
    flash[start + 5] = 0;          // Bank-Kopf: Version 0 (fremd) → Bank ungültig, Rezepte leer
    k = starten(true, UHR);
    cJSON *o;
    PRUEFE(api(k, "GET", "rezepte", NULL, NULL, &o) == 200 && cJSON_GetArraySize(cJSON_GetObjectItem(o, "rezepte")) == 0,
           "fremde Version gelesen");
    cJSON_Delete(o);
    PRUEFE(anlegen(k, "{\"kurzname\":\"neu\"}") == 1, "nach fremder Version nicht schreibbar");
    n_kern_frei(k);
    k = starten(true, UHR);
    char *s = stand(k);
    PRUEFE(strstr(s, "\"neu\"") != NULL, "neu angelegtes fehlt: %s", s);
    free(s);
    n_kern_frei(k);
}

// Auf dem C3 lag hinter dem Verlauf bisher unbekannter Inhalt: Zufallsbytes dürfen weder abstürzen noch beim
// Laden geschrieben werden (kein Flash-Zugriff im Start-Task); das erste Rezept muss danach einen Neustart überstehen.
static void zufall_im_neuen_bereich(void)
{
    for (unsigned saat = 1; saat <= 20; saat++) {
        flash_leeren();
        n_kern_t *k = starten(true, UHR);
        uint32_t ab = k->sp.b[NSP_REZEPTE].start, bis = k->sp.b[NSP_LOGBUCH].start + NSP_S_LOGBUCH * 4096u;
        n_kern_frei(k);
        srand(saat);
        for (uint32_t i = ab; i < bis; i++) flash[i] = (uint8_t)(saat == 1 ? 0x00 : saat == 2 ? 0x5A : rand());
        neu_ab = ab;
        neu_schreibzugriffe = 0;
        k = starten(true, UHR);
        cJSON *o;
        PRUEFE(api(k, "GET", "rezepte", NULL, NULL, &o) == 200, "Saat %u: GET rezepte", saat);
        cJSON_Delete(o);
        PRUEFE(neu_schreibzugriffe == 0, "Saat %u: %d Schreibzugriffe beim Laden", saat, neu_schreibzugriffe);
        int id = anlegen(k, "{\"kurzname\":\"Probe\"}");
        char q[32];
        snprintf(q, sizeof q, "{\"id\":%d}", id);
        PRUEFE(id >= 1 && api_frei(k, "PUT", "rezepte/aktiv", q) == 200, "Saat %u: anlegen %d", saat, id);
        n_kern_frei(k);
        neu_ab = 0xFFFFFFFFu;
        k = starten(true, UHR);
        char *st = stand(k);
        PRUEFE(strstr(st, "\"Probe\"") && k->rz.aktiv == (uint32_t)id, "Saat %u: nach Neustart %s", saat, st);
        free(st);
        n_kern_frei(k);
    }
}

// Ablauf wie am C3: anlegen, aktiv, Neustart, Soll ändern, löschen, Neustart
static void ablauf_wie_am_geraet(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    int id = anlegen(k, "{\"kurzname\":\"Probe\"}");
    PRUEFE(api_frei(k, "PUT", "rezepte/aktiv", "{\"id\":1}") == 200, "aktiv");
    n_kern_frei(k);
    k = starten(true, UHR);
    cJSON *o;
    PRUEFE(api(k, "GET", "rezepte", NULL, NULL, &o) == 200 && zahl(o, "aktiv") == id, "aktiv nach Neustart");
    cJSON_Delete(o);
    PRUEFE(api_frei(k, "PUT", "rezepte/1", "{\"kaffee_soll\":95}") == 200, "Soll ändern");
    PRUEFE(api(k, "GET", "logbuch", "anzahl=20", NULL, &o) == 200, "logbuch");
    cJSON_Delete(o);
    PRUEFE(api_frei(k, "POST", "rezepte/1/loeschen", NULL) == 200, "löschen");
    n_kern_frei(k);
    k = starten(true, UHR);
    PRUEFE(api(k, "GET", "rezepte", NULL, NULL, &o) == 200 && cJSON_GetArraySize(cJSON_GetObjectItem(o, "rezepte")) == 0 &&
               ist_null(o, "aktiv"), "nach Löschen und Neustart nicht leer");
    cJSON_Delete(o);
    n_kern_frei(k);
}

// Viele Änderungen: Bänke wechseln (Umkopieren), dabei an jeder Stelle Stromausfall → alter oder neuer Stand
static void umkopieren_und_stromausfall(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    int id = anlegen(k, "{\"kurzname\":\"a\"}");
    char p[32], b[200];
    snprintf(p, sizeof p, "rezepte/%d", id);
    for (int i = 0; i < 400; i++) {   // je Satz rund 100 Byte: die Bank läuft mehrmals voll
        snprintf(b, sizeof b, "{\"notiz\":\"Fassung %d mit etwas Text, damit der Satz größer wird: ............\"}", i);
        PRUEFE(api_frei(k, "PUT", p, b) == 200, "Änderung %d", i);
    }
    PRUEFE(k->sp.b[NSP_REZEPTE].loeschungen > 0, "nie umkopiert");
    char *vorher = stand(k);
    n_kern_frei(k);
    k = starten(true, UHR);
    char *nachher = stand(k);
    PRUEFE(strcmp(vorher, nachher) == 0 && strstr(nachher, "Fassung 399"), "nach dem Umkopieren anders");
    free(nachher);
    n_kern_frei(k);
    // Stromausfall nach r Bytes während einer Änderung, die umkopiert (Bank vorher bis auf < 200 Byte gefüllt):
    // danach gilt der alte oder der neue Stand, nie etwas dazwischen
    static uint8_t sicher[GROESSE];
    memcpy(sicher, flash, sizeof flash);
    int alt = 0, neu = 0;
    for (long r = 0; r < 9000; r += 97) {
        memcpy(flash, sicher, sizeof flash);
        k = starten(true, UHR);
        nrz_laden(k);
        uint32_t bank = (uint32_t)(k->sp.b[NSP_REZEPTE].n / 2u) * 4096u;
        for (int j = 0; bank - k->rz.a[0].pos >= 200; j++) {
            snprintf(b, sizeof b, "{\"notiz\":\"Füllung %d\"}", j);
            api_frei(k, "PUT", p, b);
        }
        char *davor = stand(k);
        rest = r;
        api_frei(k, "PUT", p, "{\"notiz\":\"Zwischenstand nach dem Umkopieren, länger als der Rest der Bank ....\"}");
        rest = -1;
        n_kern_frei(k);
        k = starten(true, UHR);
        char *s = stand(k);
        bool ist_alt = strcmp(s, davor) == 0, ist_neu = strstr(s, "Zwischenstand") != NULL;
        PRUEFE(ist_alt || ist_neu, "Stromausfall nach %ld Byte: weder alt noch neu: %.300s", r, s);
        alt += ist_alt;
        neu += ist_neu;
        free(s);
        free(davor);
        n_kern_frei(k);
    }
    PRUEFE(alt > 0 && neu > 0, "Stromausfall: alt %d, neu %d", alt, neu);
    free(vorher);
}

static void logbuch_voll_verdraengung(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    int id = anlegen(k, "{\"kurzname\":\"a\"}");
    cJSON *o;
    api(k, "GET", "rezepte", NULL, NULL, &o);
    int voll = (int)zahl(o, "eintraege_max");
    cJSON_Delete(o);
    nl_bezug_t bz = {.start_ms = UHR, .dauer_s = 25.0, .klasse = NLK_BEZUG};
    for (int nr = 1; nr <= voll; nr++) {
        bz.nr = nr;
        nrz_bezug_fertig(k, &bz, (uint32_t)id, 94);
    }
    api_frei(k, "PUT", "logbuch/1", "{\"bewertung\":5}");
    api_frei(k, "POST", "logbuch/1/bestes", NULL);
    api_frei(k, "PUT", "logbuch/2", "{\"bewertung\":3}");
    api_frei(k, "PUT", "logbuch/4", "{\"bewertung\":1}");
    PRUEFE(k->rz.n_e == voll, "belegt %d statt %d", k->rz.n_e, voll);
    bz.nr = voll + 1;
    nrz_bezug_fertig(k, &bz, (uint32_t)id, 94);
    o = logbuch(k);
    PRUEFE(!hat_nr(o, 3) && hat_nr(o, 1) && hat_nr(o, 2) && hat_nr(o, 4) && hat_nr(o, voll + 1),
           "ältester unbewerteter fällt");
    cJSON_Delete(o);
    char p[32];
    for (int nr = 5; nr <= voll + 1; nr++) {
        snprintf(p, sizeof p, "logbuch/%d", nr);
        api_frei(k, "PUT", p, "{\"bewertung\":2}");
    }
    bz.nr = voll + 2;
    nrz_bezug_fertig(k, &bz, (uint32_t)id, 94);
    o = logbuch(k);
    PRUEFE(hat_nr(o, 1) && !hat_nr(o, 2) && hat_nr(o, voll + 2), "ältester bewerteter fällt, nie bestes");
    cJSON_Delete(o);
    PRUEFE(k->rz.e_bytes <= (uint32_t)(NSP_S_LOGBUCH / 2 * 4096 - 16) && k->rz.n_e == voll, "Grenze");
    char *vorher = stand(k);
    n_kern_frei(k);
    k = starten(true, UHR);
    char *nachher = stand(k);
    PRUEFE(strcmp(vorher, nachher) == 0, "volles Logbuch nach dem Neustart anders");
    free(vorher);
    free(nachher);
    n_kern_frei(k);
}

// 20 Speicherplätze, am Display die 10 neuesten Shots. Im Logbuch der App stehen alle
static void grenzen(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    nl_bezug_t bz = {.start_ms = UHR, .dauer_s = 25.0, .klasse = NLK_BEZUG};
    nsh_zeile_t z[NSH_ZEILEN];
    for (int nr = 1; nr <= 9; nr++) bz.nr = nr, nrz_bezug_fertig(k, &bz, 0, 94);
    PRUEFE(nrz_shots_liste(k, true, 5, z) == 9 && z[3].id == 1, "weniger als zehn: alle");
    for (int nr = 10; nr <= 23; nr++) bz.nr = nr, nrz_bezug_fertig(k, &bz, 0, 94);
    memset(z, 0, sizeof z);
    PRUEFE(nrz_shots_liste(k, true, 0, z) == 10 && z[0].id == 23, "zehn, neuester zuerst: %u", (unsigned)z[0].id);
    PRUEFE(nrz_shots_liste(k, true, 5, z) == 10 && z[4].id == 14, "zweites Blatt bis 14: %u", (unsigned)z[4].id);
    memset(z, 0, sizeof z);
    PRUEFE(nrz_shots_liste(k, true, 10, z) == 10 && !z[0].id, "kein drittes Blatt");
    cJSON *o = logbuch(k);
    PRUEFE(hat_nr(o, 1) && hat_nr(o, 23), "im Logbuch bleiben alle");
    cJSON_Delete(o);

    for (int i = 0; i < 20; i++) anlegen(k, "{\"kurzname\":\"x\"}");
    PRUEFE(api_frei(k, "POST", "rezepte", "{\"kurzname\":\"21\"}") == 409, "21. Rezept");
    // Stand älterer Software mit mehr Rezepten: Keins geht verloren, ändern geht, nur neue nicht
    k->rz.n_r = 0;
    anlegen(k, "{\"kurzname\":\"alt 21\"}");
    anlegen(k, "{\"kurzname\":\"alt 22\"}");
    n_kern_frei(k);
    k = starten(true, UHR);
    PRUEFE(api_frei(k, "GET", "rezepte", NULL) == 200, "lesen");
    PRUEFE(k->rz.n_r == 22, "22 alte Rezepte: %d", k->rz.n_r);
    PRUEFE(api_frei(k, "PUT", "rezepte/22", "{\"kurzname\":\"neu\"}") == 200, "altes ändern");
    PRUEFE(api_frei(k, "POST", "rezepte", "{\"kurzname\":\"23\"}") == 409, "kein neues");
    n_kern_frei(k);
}

// ------------------------------------------------------------------ Task 3: Logbuch
static n_kern_t *mit_bezug(bool aktiv, double soll, int64_t t0, int *id)
{
    n_kern_t *k = starten(false, t0);
    *id = anlegen(k, "{\"kurzname\":\"a\"}");
    if (aktiv) {
        char b[32];
        snprintf(b, sizeof b, "{\"id\":%d}", *id);
        api_frei(k, "PUT", "rezepte/aktiv", b);
    }
    eingang(false, 0, soll);
    schritt(k, t0);
    lauf(k, t0 + 1000, 27, soll);
    return k;
}

static void bezug_erzeugt_eintrag(void)
{
    int id;
    n_kern_t *k = mit_bezug(true, 94, UHR, &id);
    cJSON *o = logbuch(k);
    const cJSON *e = cJSON_GetArrayItem(eintraege(o), 0);
    PRUEFE(cJSON_GetArraySize(eintraege(o)) == 1 && zahl(e, "rezept_id") == id && zahl(e, "dauer_s") == 27 &&
               zahl(e, "kaffee_soll") == 94 && zahl(e, "start_ms") == (double)(UHR + 1000),
           "bezug_mit_aktivem_rezept_erzeugt_eintrag");
    cJSON_Delete(o);
    n_kern_frei(k);

    k = mit_bezug(false, 94, UHR, &id);
    o = logbuch(k);
    PRUEFE(ist_null(cJSON_GetArrayItem(eintraege(o), 0), "rezept_id"), "bezug_ohne_aktives_rezept_rezept_id_null");
    cJSON_Delete(o);
    n_kern_frei(k);

    k = mit_bezug(true, NAN, UHR, &id);
    o = logbuch(k);
    PRUEFE(ist_null(cJSON_GetArrayItem(eintraege(o), 0), "kaffee_soll"), "soll_unbekannt_bleibt_null");
    cJSON_Delete(o);
    n_kern_frei(k);

    k = mit_bezug(true, 94, OHNE_UHR, &id);
    o = logbuch(k);
    PRUEFE(cJSON_GetArraySize(eintraege(o)) == 1 && ist_null(cJSON_GetArrayItem(eintraege(o), 0), "start_ms"),
           "uhr_ungestellt_start_ms_null_und_gespeichert");
    cJSON_Delete(o);
    n_kern_frei(k);
}

static void nur_klasse_bezug(void)
{
    n_kern_t *k = starten(false, UHR);
    eingang(false, 0, 94);
    schritt(k, UHR);
    int64_t ms = UHR + 1000;
    static const int dauer[] = {4, 75, 27};   // Spülen, Wasser, Bezug
    for (int i = 0; i < 3; i++) ms = lauf(k, ms, dauer[i], 94) + 300000;
    cJSON *o = logbuch(k);
    PRUEFE(cJSON_GetArraySize(eintraege(o)) == 1 && zahl(cJSON_GetArrayItem(eintraege(o), 0), "dauer_s") == 27,
           "nur_klasse_bezug");
    cJSON_Delete(o);
    n_kern_frei(k);
}

static void ergaenzen_und_bestes(void)
{
    n_kern_t *k = starten(false, UHR);
    int id = anlegen(k, "{\"kurzname\":\"a\"}");
    nl_bezug_t bz = {.nr = 3, .start_ms = UHR, .dauer_s = 28.0, .klasse = NLK_BEZUG};
    nrz_bezug_fertig(k, &bz, (uint32_t)id, 94);
    cJSON *o;
    int st = api(k, "PUT", "logbuch/3", NULL, "{\"dosis_g\":18.5,\"notiz\":\"sauer\"}", &o);
    PRUEFE(st == 200 && zahl(o, "dosis_g") == 18.5 && strcmp(text(o, "notiz"), "sauer") == 0 &&
               ist_null(o, "ausbeute_g") && ist_null(o, "mahlgrad") && zahl(o, "rezept_id") == id,
           "ergaenzen_aendert_nur_gesendete_felder %d", st);
    cJSON_Delete(o);
    st = api(k, "PUT", "logbuch/3", NULL, "{\"bewertung\":4,\"rezept_id\":null}", &o);
    PRUEFE(st == 200 && zahl(o, "dosis_g") == 18.5 && zahl(o, "bewertung") == 4 && ist_null(o, "rezept_id"),
           "zweite Ergänzung");
    cJSON_Delete(o);
    st = api(k, "PUT", "logbuch/3", NULL, "{\"bewertung\":6,\"dauer_s\":1,\"rezept_id\":99}", &o);
    PRUEFE(st == 400 && strcmp(feld(o, "bewertung"), "1 bis 5") == 0 &&
               strcmp(feld(o, "dauer_s"), "nicht änderbar") == 0 &&
               strcmp(feld(o, "rezept_id"), "Rezept gibt es nicht") == 0,
           "Feldfehler Logbuch");
    cJSON_Delete(o);
    PRUEFE(api_frei(k, "PUT", "logbuch/4", "{}") == 404, "Eintrag 4 gibt es nicht");

    // bestes_uebernimmt_nur_gesetzte_felder_ziel_bleibt
    int r = anlegen(k, "{\"kurzname\":\"b\",\"dosis_g\":18,\"mahlgrad\":\"12\",\"ziel_von_s\":27,\"ziel_bis_s\":30,"
                       "\"kaffee_soll\":93}");
    bz.nr = 5;
    bz.dauer_s = 33.0;
    nrz_bezug_fertig(k, &bz, (uint32_t)r, 95);
    api_frei(k, "PUT", "logbuch/5", "{\"ausbeute_g\":40}");
    st = api(k, "POST", "logbuch/5/bestes", NULL, NULL, &o);
    PRUEFE(st == 200 && zahl(o, "bestes_nr") == 5 && zahl(o, "dosis_g") == 18 && zahl(o, "ausbeute_g") == 40 &&
               strcmp(text(o, "mahlgrad"), "12") == 0 && zahl(o, "kaffee_soll") == 95 && zahl(o, "ziel_von_s") == 27 &&
               zahl(o, "ziel_bis_s") == 30,
           "bestes %d", st);
    cJSON_Delete(o);
    bz.nr = 6;
    nrz_bezug_fertig(k, &bz, 0, NAN);
    PRUEFE(api_frei(k, "POST", "logbuch/6/bestes", NULL) == 409, "bestes ohne Rezept");

    // geloeschtes_rezept_eintrag_bleibt
    char p[32];
    snprintf(p, sizeof p, "rezepte/%d/loeschen", r);
    api_frei(k, "POST", p, NULL);
    o = logbuch(k);
    bool da = false;
    const cJSON *e;
    cJSON_ArrayForEach(e, eintraege(o)) if (zahl(e, "nr") == 5) da = zahl(e, "rezept_id") == r;
    PRUEFE(da, "geloeschtes_rezept_eintrag_bleibt");
    cJSON_Delete(o);
    n_kern_frei(k);
}

// ------------------------------------------------------------------ Task 4: Bewertung und Gramm
static void bewertung_und_gramm(void)
{
    // bewertung_aus_rezeptfenster
    n_kern_t *k = starten(false, UHR);
    int id = anlegen(k, "{\"kurzname\":\"a\",\"ziel_von_s\":20,\"ziel_bis_s\":24}");
    char b[48];
    snprintf(b, sizeof b, "{\"id\":%d}", id);
    api_frei(k, "PUT", "rezepte/aktiv", b);
    eingang(false, 0, 94);
    schritt(k, UHR);
    int64_t ms = lauf(k, UHR + 1000, 22, 94);
    PRUEFE(letzter(k)->bewertung == NLB_ZIEL, "Rezeptfenster: %d", letzter(k)->bewertung);
    lauf(k, ms + 300000, 27, 94);
    PRUEFE(letzter(k)->bewertung == NLB_LANG, "nach dem Fenster ohne Warnung: %d", letzter(k)->bewertung);
    n_kern_frei(k);

    // ohne_rezept_und_ohne_regel_keine_bewertung
    k = starten(false, UHR);
    eingang(false, 0, 94);
    schritt(k, UHR);
    lauf(k, UHR + 1000, 27, 94);
    PRUEFE(letzter(k)->bewertung == NLB_KEINE, "ohne Fenster bewertet");
    n_kern_frei(k);

    // regel_gilt_wenn_kein_rezept_aktiv
    k = starten(false, UHR);
    n_kern_einstellungen_laden(k, "{\"schema\":2,\"regeln\":{\"shot.ziel_von_s\":25,\"shot.ziel_bis_s\":30,"
                                  "\"shot.warn_ab_s\":35}}");
    eingang(false, 0, 94);
    schritt(k, UHR);
    lauf(k, UHR + 1000, 27, 94);
    PRUEFE(letzter(k)->bewertung == NLB_ZIEL, "Regel: %d", letzter(k)->bewertung);
    id = anlegen(k, "{\"kurzname\":\"a\",\"ziel_von_s\":20,\"ziel_bis_s\":22}");
    snprintf(b, sizeof b, "{\"id\":%d}", id);
    api_frei(k, "PUT", "rezepte/aktiv", b);
    lauf(k, UHR + 400000, 36, 94);
    PRUEFE(letzter(k)->bewertung == NLB_WARNUNG, "Rezept mit Regel-Warnung: %d", letzter(k)->bewertung);
    n_kern_frei(k);

    // von_hand_weit_vor_dem_zielgewicht_keine_bewertung: Ein Ristretto ist nicht „im Ziel“, nur weil die Zeit passt
    for (int neu = 0; neu < 2; neu++) {   // neu: Das Ziel ändert sich danach, alle Shots werden neu bewertet
        static const struct { uint8_t stopp; int end, s; uint8_t soll; const char *was; } F[] = {
            {0, 2170, 27, NLB_KEINE, "von Hand bei 68 %"},   {0, 2170, 22, NLB_KEINE, "von Hand, auch vor der Zeit"},
            {1, 2170, 27, NLB_ZIEL, "die Maschine hat beendet"}, {0, 2560, 27, NLB_ZIEL, "von Hand ab 80 %"},
            {0, 100, 27, NLB_ZIEL, "keine Tasse auf der Waage"}, {0, INT32_MIN, 27, NLB_ZIEL, "nicht gewogen"},
            {0, 2170, 36, NLB_WARNUNG, "zu lang bleibt zu lang"},
        };
        k = starten(false, UHR);
        n_kern_einstellungen_laden(k, "{\"schema\":2,\"regeln\":{\"shot.ziel_von_s\":25,\"shot.ziel_bis_s\":30,\"shot.warn_ab_s\":35}}");
        eingang(false, 0, 94);
        schritt(k, UHR);
        ms = UHR + 1000;
        for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) {
            ms = lauf(k, ms, F[i].s, 94) + 5000;
            nrz_wiegung_t w = {.nr = (uint32_t)letzter(k)->nr, .end_cg = F[i].end, .stopp_cg = INT32_MIN, .ziel_dg = 320, .stopp = F[i].stopp, .neustart = -1, .rest_s = -1};
            PRUEFE(nrz_wiegung(k, &w), "Wiegung");
            if (neu) n_kern_einstellungen_laden(k, "{\"schema\":2,\"regeln\":{\"shot.ziel_von_s\":24,\"shot.ziel_bis_s\":30,\"shot.warn_ab_s\":35}}");
            eingang(false, 0, 94);
            schritt(k, ms);
            PRUEFE(letzter(k)->bewertung == F[i].soll, "%s: %d", F[i].was, letzter(k)->bewertung);
            ms += 300000;
        }
        n_kern_frei(k);
    }

    // gramm_summe_aus_eintrag_dann_rezept_sonst_keine
    k = starten(false, UHR);
    id = anlegen(k, "{\"kurzname\":\"a\",\"dosis_g\":18}");
    snprintf(b, sizeof b, "{\"id\":%d}", id);
    api_frei(k, "PUT", "rezepte/aktiv", b);
    eingang(false, 0, 94);
    schritt(k, UHR);
    ms = lauf(k, UHR + 1000, 27, 94);
    PRUEFE(g_heute() == 18, "Dosis des Rezepts: %g", g_heute());
    snprintf(b, sizeof b, "logbuch/%d", letzter(k)->nr);
    api_frei(k, "PUT", b, "{\"dosis_g\":19.5}");
    eingang(false, 0, 94);
    schritt(k, ms + 1000);
    PRUEFE(g_heute() == 20, "Dosis des Eintrags (19,5 → 20): %g", g_heute());
    api_frei(k, "PUT", "rezepte/aktiv", "{\"id\":null}");
    ms = lauf(k, ms + 300000, 27, 94);
    PRUEFE(isnan(g_heute()), "ohne Rezept und Regel: %g", g_heute());
    n_kern_einstellungen_laden(k, "{\"schema\":2,\"regeln\":{\"shot.dosis_doppelt_g\":17}}");
    eingang(false, 0, 94);
    schritt(k, ms + 1000);
    PRUEFE(g_heute() == 36, "19,5 + 17 (Regel): %g", g_heute());
    n_kern_frei(k);
}

// ------------------------------------------------------------------ Pfade
static void pfade(void)
{
    n_kern_t *k = starten(false, UHR);
    static const char *const p404[] = {"rezepte/0", "rezepte/01/loeschen", "rezepte/1/x", "rezepte//1", "logbuch/x",
                                       "rezepte/aktiv/1", "logbuch/1/bestes/x"};
    for (size_t i = 0; i < sizeof p404 / sizeof *p404; i++)
        PRUEFE(api_frei(k, "PUT", p404[i], "{}") == 404, "%s nicht 404", p404[i]);
    PRUEFE(api(k, "GET", "logbuch", "rezept=x", NULL, NULL) == 400, "rezept=x");
    PRUEFE(api(k, "GET", "logbuch", "rezept=1&anzahl=quatsch", NULL, NULL) == 200, "anzahl=quatsch");
    n_kern_frei(k);
}

static char *datei(const char *pfad, size_t *len)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *p = malloc((size_t)n + 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) {
        p[n] = 0;
        *len = (size_t)n;
    }
    return p;
}

// ------------------------------------------------------------------ Altbestand und Vorbrühen
// Rezept-Bank (Bank 0), geschrieben vom Stand vor den Vorbrüh-Feldern: Rezept 1 mit allen Feldern und
// Umlauten, Rezept 3 nur mit Name, Rezept 2 gelöscht, aktiv = 1. Nie neu erzeugen: genau das liegt auf der Maschine.
static const uint8_t ALTBESTAND[] = {
    0x4e,0x52,0x5a,0x31,0x00,0x01,0xff,0xff,0x01,0x00,0x00,0x00,0xe5,0x04,0x42,0x25,
    0x52,0x5a,0x01,0x01,0x08,0x00,0x00,0x00,0xb7,0x30,0x0b,0xd5,0x02,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x52,0x5a,0x02,0x01,0x77,0x00,0x00,0x00,0x28,0x68,0x29,0x6b,
    0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xb9,0x00,0x68,0x01,0x1b,0x00,0x20,0x00,
    0x5e,0x7c,0x0b,0x00,0x4b,0x61,0x66,0x66,0x65,0x65,0x63,0x72,0x65,0x6d,0x61,0x0c,
    0x00,0x43,0x72,0x65,0x6d,0x61,0x20,0x64,0x65,0x20,0x53,0x6f,0x6c,0x0e,0x00,0x52,
    0xc3,0xb6,0x73,0x74,0x77,0x65,0x72,0x6b,0x20,0x53,0xc3,0xbc,0x64,0x0a,0x00,0x32,
    0x30,0x32,0x36,0x2d,0x31,0x31,0x2d,0x33,0x30,0x0c,0x00,0x43,0x61,0x66,0xc3,0xa9,
    0x20,0x43,0x72,0xc3,0xa8,0x6d,0x65,0x04,0x00,0x31,0x32,0x2c,0x35,0x18,0x00,0x6e,
    0x75,0x73,0x73,0x69,0x67,0x2c,0x20,0x77,0x65,0x69,0x63,0x68,0x20,0xe2,0x80,0x93,
    0x20,0x73,0x63,0x68,0xc3,0xb6,0x6e,0x00,0x52,0x5a,0x01,0x01,0x08,0x00,0x00,0x00,
    0x29,0x30,0xa1,0x19,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x52,0x5a,0x02,0x01,
    0x23,0x00,0x00,0x00,0x06,0xd3,0xd0,0x07,0x02,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x03,0x00,0x57,0x65,0x67,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x52,0x5a,0x01,0x01,
    0x08,0x00,0x00,0x00,0x30,0x39,0x64,0x13,0x04,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x52,0x5a,0x02,0x01,0x28,0x00,0x00,0x00,0x76,0x59,0x7c,0x56,0x03,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x08,0x00,
    0x4e,0x75,0x72,0x20,0x4e,0x61,0x6d,0x65,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x52,0x5a,0x03,0x01,0x04,0x00,0x00,0x00,0x47,0x01,0x85,0x31,
    0x02,0x00,0x00,0x00,0x52,0x5a,0x01,0x01,0x08,0x00,0x00,0x00,0x55,0x5e,0xd8,0xab,
    0x04,0x00,0x00,0x00,0x01,0x00,0x00,0x00,
};

static void altbestand_bleibt_lesbar_und_erhalten(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    const uint32_t ab = k->sp.b[NSP_REZEPTE].start;
    n_kern_frei(k);
    flash_leeren();
    memcpy(flash + ab, ALTBESTAND, sizeof ALTBESTAND);
    k = starten(true, UHR);
    cJSON *o;
    PRUEFE(api(k, "GET", "rezepte", NULL, NULL, &o) == 200 && zahl(o, "aktiv") == 1 && ist_null(o, "standard"),
           "Altbestand: aktiv/standard");
    const cJSON *l = cJSON_GetObjectItem(o, "rezepte"), *a = cJSON_GetArrayItem(l, 0), *b = cJSON_GetArrayItem(l, 1);
    PRUEFE(cJSON_GetArraySize(l) == 2 && zahl(a, "id") == 1 && zahl(b, "id") == 3, "Altbestand: zwei Rezepte");
    PRUEFE(strcmp(text(a, "kurzname"), "Kaffeecrema") == 0 && strcmp(text(a, "roester"), "Röstwerk Süd") == 0 &&
               strcmp(text(a, "getraenk"), "Café Crème") == 0 && strcmp(text(a, "notiz"), "nussig, weich – schön") == 0 &&
               zahl(a, "dosis_g") == 18.5 && zahl(a, "ausbeute_g") == 36 && zahl(a, "ziel_von_s") == 27 &&
               zahl(a, "ziel_bis_s") == 32 && zahl(a, "kaffee_soll") == 94 && zahl(a, "dampf_soll") == 124,
           "Altbestand: Felder");
    PRUEFE(ist_null(a, "vorbruehen_an") && ist_null(a, "vorbruehen_ms") && ist_null(a, "vorbruehen_pause_ms"),
           "Altbestand: Vorbrühen nicht gesetzt");
    char *a_vor = cJSON_PrintUnformatted(a), *b_vor = cJSON_PrintUnformatted(b);
    cJSON_Delete(o);
    for (int i = 0; i < 400; i++) {   // die Bank läuft voll und kopiert um, Rezept 1 wird nie angefasst
        char t[200];
        snprintf(t, sizeof t, "{\"notiz\":\"Fassung %d mit etwas Text, damit der Satz größer wird: ............\"}", i);
        api_frei(k, "PUT", "rezepte/3", t);
    }
    PRUEFE(k->sp.b[NSP_REZEPTE].loeschungen > 0, "nie umkopiert");
    n_kern_frei(k);
    k = starten(true, UHR);
    PRUEFE(api(k, "GET", "rezepte", NULL, NULL, &o) == 200 && zahl(o, "aktiv") == 1, "nach Umkopieren: aktiv");
    l = cJSON_GetObjectItem(o, "rezepte");
    char *a_nach = cJSON_PrintUnformatted(cJSON_GetArrayItem(l, 0));
    PRUEFE(cJSON_GetArraySize(l) == 2 && a_nach && strcmp(a_vor, a_nach) == 0, "Rezept 1 verändert: %s", a_nach);
    cJSON_Delete(o);
    free(a_vor);
    free(b_vor);
    free(a_nach);
    n_kern_frei(k);
}

static void vorbruehen_im_rezept(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    static const char *const schlecht[] = {
        "\"vorbruehen_an\":1", "\"vorbruehen_an\":true", "\"vorbruehen_an\":true,\"vorbruehen_ms\":2000",
        "\"vorbruehen_ms\":2000", "\"vorbruehen_an\":false,\"vorbruehen_pause_ms\":2000",
        "\"vorbruehen_an\":true,\"vorbruehen_ms\":400,\"vorbruehen_pause_ms\":2000",
        "\"vorbruehen_an\":true,\"vorbruehen_ms\":8500,\"vorbruehen_pause_ms\":2000",
        "\"vorbruehen_an\":true,\"vorbruehen_ms\":2000,\"vorbruehen_pause_ms\":10500"};
    char t[200];
    for (size_t i = 0; i < sizeof schlecht / sizeof *schlecht; i++) {
        snprintf(t, sizeof t, "{\"kurzname\":\"a\",%s}", schlecht[i]);
        PRUEFE(anlegen(k, t) == -400, "%s angenommen", schlecht[i]);
    }
    int id = anlegen(k, "{\"kurzname\":\"v\",\"vorbruehen_an\":true,\"vorbruehen_ms\":8000,\"vorbruehen_pause_ms\":10000}");
    int aus = anlegen(k, "{\"kurzname\":\"aus\",\"vorbruehen_an\":false}");
    PRUEFE(id > 0 && aus > 0, "gültiges Vorbrühen abgelehnt");
    char p[32];
    snprintf(p, sizeof p, "rezepte/%d", id);
    PRUEFE(api_frei(k, "PUT", p, "{\"notiz\":\"x\"}") == 200, "Teiländerung");
    n_kern_frei(k);
    k = starten(true, UHR);
    cJSON *o;
    api(k, "GET", "rezepte", NULL, NULL, &o);
    const cJSON *l = cJSON_GetObjectItem(o, "rezepte"), *a = cJSON_GetArrayItem(l, 0), *b = cJSON_GetArrayItem(l, 1);
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItem(a, "vorbruehen_an")) && zahl(a, "vorbruehen_ms") == 8000 &&
               zahl(a, "vorbruehen_pause_ms") == 10000, "an nach Neustart");
    PRUEFE(cJSON_IsFalse(cJSON_GetObjectItem(b, "vorbruehen_an")) && ist_null(b, "vorbruehen_ms"), "aus nach Neustart");
    cJSON_Delete(o);
    PRUEFE(api(k, "PUT", p, NULL, "{\"vorbruehen_an\":false}", &o) == 200 && ist_null(o, "vorbruehen_ms"),
           "ausschalten löscht die Zeiten");
    cJSON_Delete(o);
    PRUEFE(api(k, "PUT", p, NULL, "{\"vorbruehen_an\":null}", &o) == 200 && ist_null(o, "vorbruehen_an"), "nicht gesetzt");
    cJSON_Delete(o);
    n_kern_frei(k);
}

static void standard_merken(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    int a = anlegen(k, "{\"kurzname\":\"a\"}");
    anlegen(k, "{\"kurzname\":\"b\"}");
    cJSON *o;
    PRUEFE(api_frei(k, "PUT", "rezepte/standard", "{\"id\":99}") == 400, "unbekanntes Standardrezept");
    PRUEFE(api_frei(k, "PUT", "rezepte/standard", "{}") == 400, "id fehlt");
    char t[32];
    snprintf(t, sizeof t, "{\"id\":%d}", a);
    PRUEFE(api(k, "PUT", "rezepte/standard", NULL, t, &o) == 200 && zahl(o, "standard") == a, "Standard setzen");
    cJSON_Delete(o);
    n_kern_frei(k);
    k = starten(true, UHR);
    api(k, "GET", "rezepte", NULL, NULL, &o);
    PRUEFE(zahl(o, "standard") == a, "Standard nach Neustart");
    cJSON_Delete(o);
    snprintf(t, sizeof t, "rezepte/%d/loeschen", a);
    api_frei(k, "POST", t, NULL);
    api(k, "GET", "rezepte", NULL, NULL, &o);
    PRUEFE(ist_null(o, "standard"), "gelöschtes Standardrezept bleibt Standard");
    cJSON_Delete(o);
    n_kern_frei(k);
}

// ------------------------------------------------------------------ „Als Rezept speichern“ (App und großes Display)
static void rezept_aus_eintrag(void)
{
    n_kern_t *k = starten(false, UHR);
    nl_bezug_t bz = {.nr = 7, .start_ms = UHR, .dauer_s = 27.4, .klasse = NLK_BEZUG};
    nrz_bezug_fertig(k, &bz, 0, 93);
    api_frei(k, "PUT", "logbuch/7", "{\"dosis_g\":18,\"ausbeute_g\":38}");
    cJSON *o;
    int st = api(k, "POST", "logbuch/7/rezept", NULL, NULL, &o);
    int id = st == 201 ? (int)zahl(o, "id") : -st;
    PRUEFE(st == 201 && zahl(o, "kaffee_soll") == 93 && zahl(o, "ziel_von_s") == 25 && zahl(o, "ziel_bis_s") == 29 &&
               zahl(o, "dosis_g") == 18 && zahl(o, "ausbeute_g") == 38 && zahl(o, "bestes_nr") == 7 && ist_null(o, "vorbruehen_an"),
           "aus Eintrag: %d %g %g", st, zahl(o, "ziel_von_s"), zahl(o, "ziel_bis_s"));
    PRUEFE(!strncmp(text(o, "kurzname"), "Shot 10.12 ", 11) && strlen(text(o, "kurzname")) == 16, "Name „%s“", text(o, "kurzname"));
    cJSON_Delete(o);
    st = api(k, "POST", "logbuch/7/rezept", NULL, NULL, &o);   // zweiter Tipp: kein zweites Rezept
    PRUEFE(st == 200 && zahl(o, "id") == id, "zweimal gespeichert: %d", st);
    cJSON_Delete(o);
    api(k, "GET", "rezepte", NULL, NULL, &o);
    PRUEFE(cJSON_GetArraySize(cJSON_GetObjectItem(o, "rezepte")) == 1 && ist_null(o, "aktiv"), "nicht aktiv, nur eines");
    cJSON_Delete(o);

    // Fenster des aktiven Rezepts, wenn die Dauer hineinpasst, sonst Dauer ± 2 s; Menge aus dem aktiven Rezept
    int a = anlegen(k, "{\"kurzname\":\"akt\",\"ziel_von_s\":22,\"ziel_bis_s\":35,\"dosis_g\":17}");
    char b[32];
    snprintf(b, sizeof b, "{\"id\":%d}", a);
    api_frei(k, "PUT", "rezepte/aktiv", b);
    bz.nr = 8;
    bz.dauer_s = 30;
    nrz_bezug_fertig(k, &bz, (uint32_t)a, NAN);
    st = api(k, "POST", "logbuch/8/rezept", NULL, NULL, &o);
    PRUEFE(st == 201 && zahl(o, "ziel_von_s") == 22 && zahl(o, "ziel_bis_s") == 35 && zahl(o, "dosis_g") == 17 &&
               ist_null(o, "kaffee_soll"),
           "Fenster des aktiven Rezepts: %d %g %g", st, zahl(o, "ziel_von_s"), zahl(o, "ziel_bis_s"));
    cJSON_Delete(o);
    bz.nr = 9;
    bz.dauer_s = 11;
    nrz_bezug_fertig(k, &bz, 0, 93);
    st = api(k, "POST", "logbuch/9/rezept", NULL, NULL, &o);
    PRUEFE(st == 201 && zahl(o, "ziel_von_s") == 10 && zahl(o, "ziel_bis_s") == 13, "begrenzt: %g %g", zahl(o, "ziel_von_s"),
           zahl(o, "ziel_bis_s"));
    cJSON_Delete(o);
    PRUEFE(api_frei(k, "POST", "logbuch/99/rezept", NULL) == 404, "Eintrag fehlt");
    n_kern_frei(k);

    k = starten(false, OHNE_UHR);
    bz.nr = 4;
    bz.start_ms = OHNE_UHR;
    bz.dauer_s = 28;
    nrz_bezug_fertig(k, &bz, 0, 93);
    st = api(k, "POST", "logbuch/4/rezept", NULL, NULL, &o);
    PRUEFE(st == 201 && !strcmp(text(o, "kurzname"), "Shot 4"), "ohne Uhr: „%s“", text(o, "kurzname"));
    cJSON_Delete(o);
    for (int i = 1; i < NRZ_REZEPTE_MAX; i++) anlegen(k, "{\"kurzname\":\"x\"}");
    bz.nr = 5;
    nrz_bezug_fertig(k, &bz, 0, 93);
    PRUEFE(api_frei(k, "POST", "logbuch/5/rezept", NULL) == 409, "voll");
    n_kern_frei(k);

    // Speicher voll, obwohl die Anzahl noch ginge (viele lange Rezepte aus älterer Software): auch das ist „voll“, kein Schreibfehler
    k = starten(false, UHR);
    anlegen(k, "{\"kurzname\":\"x\"}");
    k->rz.r_bytes = 1u << 20;
    bz.nr = 6;
    nrz_bezug_fertig(k, &bz, 0, 93);
    st = api(k, "POST", "logbuch/6/rezept", NULL, NULL, &o);
    PRUEFE(st == 409 && !strcmp(text(o, "code"), "voll"), "Speicher voll: %d %s", st, text(o, "code"));
    cJSON_Delete(o);
    n_kern_frei(k);
}

// ------------------------------------------------------------------ Kaputtes UTF-8: Lose Folgebytes zählen nicht als Zeichen, füllen aber Speicher
static void kaputte_texte(void)
{
    n_kern_t *k = starten(false, UHR);
    static const char *const feld[] = {"kurzname", "bohne", "roester", "getraenk", "mahlgrad", "notiz"};
    char muell[481], koerper[4000];
    memset(muell, 0x80, 480);
    muell[480] = 0;
    size_t n = (size_t)snprintf(koerper, sizeof koerper, "{\"dosis_g\":18");
    for (int i = 0; i < 6; i++) n += (size_t)snprintf(koerper + n, sizeof koerper - n, ",\"%s\":\"%s\"", feld[i], muell);
    snprintf(koerper + n, sizeof koerper - n, "}");
    PRUEFE(api_frei(k, "POST", "rezepte", koerper) == 400, "alle Felder voller Folgebytes");
    static const char *const falsch[] = {"\x80", "a\xC3", "\xC3\x28", "\xC0\xAF", "\xED\xA0\x80", "\xF5\x80\x80\x80", "\xE2\x98", "\xF0\x80\x80\x80", "\xFF"};
    for (size_t i = 0; i < sizeof falsch / sizeof *falsch; i++) {
        snprintf(koerper, sizeof koerper, "{\"kurzname\":\"%s\"}", falsch[i]);
        PRUEFE(api_frei(k, "POST", "rezepte", koerper) == 400, "kaputter Text %d angenommen", (int)i);
    }
    PRUEFE(api_frei(k, "POST", "rezepte", "{\"kurzname\":\"Ä–☕\xF0\x9F\x98\x80\"}") == 201, "richtiger Text abgelehnt");
    nl_bezug_t bz = {.nr = 3, .start_ms = UHR, .dauer_s = 27, .klasse = NLK_BEZUG};
    nrz_bezug_fertig(k, &bz, 0, 93);
    snprintf(koerper, sizeof koerper, "{\"notiz\":\"%s\"}", muell);
    PRUEFE(api_frei(k, "PUT", "logbuch/3", koerper) == 400, "Notiz voller Folgebytes");
    n_kern_frei(k);
}

// Erste NTP-Zeit, während das Standardrezept auf die Hauptplatine wartet: Fristen und Zeitpunkte gehen mit
static void uhr_springt(void)
{
    n_kern_t *k = starten(false, OHNE_UHR);
    k->rz.anw = (nrz_anw_t){.id = 1, .stand = NRZ_A_WARTET, .abwarten = true, .frist_ms = k->ms + 60000, .fertig_ms = k->ms - 1000};
    k->rz.neu_nr = 4;
    k->rz.neu_ms = k->ms - 5000;
    n_kern_zeitsprung(k, k->ms, UHR);
    PRUEFE(k->ms == UHR && k->rz.anw.frist_ms == UHR + 60000 && k->rz.anw.fertig_ms == UHR - 1000 && k->rz.neu_ms == UHR - 5000,
           "Fristen der Rezepte springen nicht mit");
    n_kern_frei(k);
}

// Schreiben scheitert: Es gilt weiter, was vorher galt. Sonst stünde auf der Taste am Display „✓ Aktiv“ oder „✓ Standard“, ohne dass es
// gemerkt ist
static void schreibfehler_nimmt_aktiv_und_standard_zurueck(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    PRUEFE(anlegen(k, "{\"kurzname\":\"eins\",\"kaffee_soll\":93}") == 1 && anlegen(k, "{\"kurzname\":\"zwei\",\"kaffee_soll\":94}") == 2, "zwei Rezepte");
    PRUEFE(api_frei(k, "PUT", "rezepte/aktiv", "{\"id\":1}") == 200 && api_frei(k, "PUT", "rezepte/standard", "{\"id\":1}") == 200, "eins gilt");
    const nrz_anw_t vorher = k->rz.anw;
    rest = 0;
    PRUEFE(api_frei(k, "PUT", "rezepte/aktiv", "{\"id\":2}") == 500 && k->rz.aktiv == 1, "aktiv nach Schreibfehler: %u", (unsigned)k->rz.aktiv);
    PRUEFE(api_frei(k, "PUT", "rezepte/aktiv", "{\"id\":null}") == 500 && k->rz.aktiv == 1, "aktiv nach „keins“: %u", (unsigned)k->rz.aktiv);
    PRUEFE(k->rz.anw.id == vorher.id && k->rz.anw.stand == vorher.stand, "Stand des Stellens bleibt");
    PRUEFE(api_frei(k, "PUT", "rezepte/standard", "{\"id\":2}") == 500 && k->rz.standard == 1, "Standard (App) nach Schreibfehler: %u", (unsigned)k->rz.standard);
    PRUEFE(!nrz_shots_standard(k, 2) && k->rz.standard == 1, "Standard (Display) nach Schreibfehler: %u", (unsigned)k->rz.standard);
    rest = -1;
    PRUEFE(nrz_shots_standard(k, 2) && k->rz.standard == 2, "danach geht es wieder");
    n_kern_frei(k);
}

// ------------------------------------------------------------------ Waage: Gewicht, Kurve, Ende im Rezept
static nrz_wiegung_t wiegung(int nr, int punkte)
{
    nrz_wiegung_t w = {.nr = (uint32_t)nr, .end_cg = 3612, .stopp_cg = 3390, .ziel_dg = 360, .dosis_dg = 180, .art = 1, .stopp = 1, .hinweis = 1,
                       .gelernt = true, .neustart = -1, .rest_s = -1, .shot_ds = 268, .tropf_ds = 71, .hebel_ds = 24, .fluss_cgs = 187,
                       .kurve_ms = 500, .kurve_n = (uint8_t)punkte};
    for (int i = 0; i < punkte; i++) w.kurve[i] = (int16_t)(i == 3 ? INT16_MIN : i * 3 + nr % 7);
    return w;
}

static const cJSON *eintrag_nr(const cJSON *o, int nr)
{
    const cJSON *e;
    cJSON_ArrayForEach(e, eintraege(o)) if ((int)zahl(e, "nr") == nr) return e;
    return NULL;
}

static bool kurve_da(n_kern_t *k, int nr, int punkte)
{
    char p[40];
    snprintf(p, sizeof p, "logbuch/%d/kurve", nr);
    cJSON *o;
    const int st = api(k, "GET", p, NULL, NULL, &o);
    const cJSON *g = cJSON_GetObjectItem(o, "gewicht_g");
    bool ok = st == 200 && cJSON_GetArraySize(g) == punkte && zahl(o, "abstand_s") == 0.5 && cJSON_IsNull(cJSON_GetArrayItem(g, 3)) &&
              fabs(cJSON_GetArrayItem(g, punkte - 1)->valuedouble - ((punkte - 1) * 3 + nr % 7) / 10.0) < 0.001;
    cJSON_Delete(o);
    return ok;
}

static void wiegung_neben_dem_eintrag(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    nl_bezug_t bz = {.start_ms = UHR, .dauer_s = 25.0, .klasse = NLK_BEZUG};
    for (int nr = 1; nr <= 3; nr++) bz.nr = nr, nrz_bezug_fertig(k, &bz, 0, 94);
    const uint32_t bytes = k->rz.e_bytes;
    nrz_wiegung_t w = wiegung(2, 60);
    w.dosis_eingestellt = true;
    PRUEFE(nrz_wiegung(k, &w), "Wiegung");
    w = wiegung(9, 60);
    PRUEFE(!nrz_wiegung(k, &w), "Wiegung ohne Eintrag angenommen");
    PRUEFE(k->rz.n_e == 3 && k->rz.e_bytes > bytes + 120 && k->rz.e_bytes < bytes + 220, "Bytes %u nach %u", (unsigned)k->rz.e_bytes, (unsigned)bytes);
    for (int lauf = 0; lauf < 2; lauf++) {   // vor und nach dem Neustart
        cJSON *o = logbuch(k);
        const cJSON *g = cJSON_GetObjectItem(eintrag_nr(o, 2), "waage");
        PRUEFE(zahl(g, "gewicht_g") == 36.12 && zahl(g, "ziel_g") == 36 && zahl(g, "verhaeltnis") == 2.01 && zahl(g, "bezug_s") == 26.8 &&
                   zahl(g, "tropfen_s") == 7.1 && zahl(g, "fluss_gs") == 1.87 && zahl(g, "stopp_g") == 33.9, "Felder");
        PRUEFE(strcmp(text(g, "ende_art"), "gewicht") == 0 && strcmp(text(g, "beendet"), "gewicht") == 0 && strcmp(text(g, "hinweis"), "feiner") == 0 &&
                   ist_null(g, "gewicht_zaehlt_nicht") && ist_null(g, "waage_neu") && ist_null(g, "waage_rest_s"), "Wörter");
        PRUEFE(cJSON_IsFalse(cJSON_GetObjectItem(g, "dosis_gewogen")), "eingestellte Menge gilt als gewogen, Lauf %d", lauf);
        PRUEFE(!cJSON_GetObjectItem(eintrag_nr(o, 1), "waage") && !cJSON_GetObjectItem(eintrag_nr(o, 3), "waage"), "Waage bei anderen Einträgen");
        cJSON_Delete(o);
        PRUEFE(kurve_da(k, 2, 60), "Kurve, Lauf %d", lauf);
        PRUEFE(api_frei(k, "GET", "logbuch/1/kurve", NULL) == 404 && api_frei(k, "GET", "logbuch/77/kurve", NULL) == 404, "Kurve ohne Wiegung");
        const uint32_t vor = k->rz.e_bytes;
        n_kern_frei(k);
        k = starten(true, UHR);
        nrz_laden(k);
        PRUEFE(k->rz.e_bytes == vor && k->rz.n_e == 3, "Bytes nach Neustart %u statt %u", (unsigned)k->rz.e_bytes, (unsigned)vor);
    }
    // Von Hand Ergänztes lässt Gewicht und Kurve stehen, die eigene Dosis zählt fürs Verhältnis
    // Großes Display: „29 g“ im Verlauf, Gewicht und Verhältnis auf „Shot“
    nsh_zeile_t z[NSH_ZEILEN];
    nsh_shot_t shot;
    memset(z, 0, sizeof z), memset(&shot, 0, sizeof shot);
    PRUEFE(nrz_shots_liste(k, true, 0, z) == 3 && z[1].id == 2 && z[1].dg == 361, "Verlauf: %u dg", z[1].dg);
    PRUEFE(nrz_shots_shot(k, 2, &shot) && shot.dg == 361 && shot.dosis_dg == 180 && shot.hinweis == NWG_H_ZU_SCHNELL, "Shot: %u dg, Dosis %u, Hinweis %u", shot.dg, shot.dosis_dg, shot.hinweis);
    cJSON *o;
    PRUEFE(api(k, "PUT", "logbuch/2", NULL, "{\"dosis_g\":20,\"notiz\":\"x\"}", &o) == 200, "ergänzen");
    PRUEFE(zahl(cJSON_GetObjectItem(o, "waage"), "verhaeltnis") == 1.81 && zahl(cJSON_GetObjectItem(o, "waage"), "dosis_g") == 20 && kurve_da(k, 2, 60), "nach dem Ergänzen");
    cJSON_Delete(o);
    PRUEFE(api_frei(k, "PUT", "logbuch/2", "{\"dosis_g\":null,\"notiz\":null}") == 200, "zurück");
    // Eintrag umgedeutet (Reinigung): beides geht mit
    nrz_bezug_umgedeutet(k, 2);
    PRUEFE(k->rz.n_e == 2 && api_frei(k, "GET", "logbuch/2/kurve", NULL) == 404, "gelöscht");
    n_kern_frei(k);
    k = starten(true, UHR);
    nrz_laden(k);
    PRUEFE(k->rz.n_e == 2 && k->rz.e_bytes == bytes / 3 * 2, "nach Löschen und Neustart: %u Byte", (unsigned)k->rz.e_bytes);
    n_kern_frei(k);
}

// Volle Bank: Kurven fallen zuerst weg, die ältesten zuerst, die des „bestes“ zuletzt. Einträge und Gewichte bleiben
static void kurven_weichen_zuerst(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    const int id = anlegen(k, "{\"kurzname\":\"a\"}");
    nl_bezug_t bz = {.start_ms = UHR, .dauer_s = 25.0, .klasse = NLK_BEZUG};
    const int menge = NSP_S_LOGBUCH > 8 ? 300 : 120;
    for (int nr = 1; nr <= menge; nr++) {
        bz.nr = nr;
        nrz_bezug_fertig(k, &bz, (uint32_t)id, 94);
        const nrz_wiegung_t w = wiegung(nr, 80);
        PRUEFE(nrz_wiegung(k, &w), "Wiegung %d", nr);
        if (nr == 2) api_frei(k, "POST", "logbuch/2/bestes", NULL);
    }
    for (int lauf = 0; lauf < 2; lauf++) {
        cJSON *o = logbuch(k);
        int gewogen = 0, kurven = 0, erste = 0;
        const cJSON *e;
        cJSON_ArrayForEach(e, eintraege(o))
        {
            const cJSON *g = cJSON_GetObjectItem(e, "waage");
            const int nr = (int)zahl(e, "nr");
            gewogen += zahl(g, "gewicht_g") == 36.12;
            if (cJSON_IsTrue(cJSON_GetObjectItem(g, "kurve"))) {
                kurven++;
                PRUEFE(kurve_da(k, nr, 80), "Kurve %d", nr);
                if (nr != 2 && (!erste || nr < erste)) erste = nr;
            }
        }
        cJSON_Delete(o);
        PRUEFE(k->rz.n_e == menge && gewogen == menge, "%d Einträge, %d gewogen", k->rz.n_e, gewogen);
        PRUEFE(kurven > 15 && kurven < menge && kurve_da(k, 2, 80) && kurven == menge - erste + 2, "%d Kurven, ab %d", kurven, erste);
        if (!lauf) printf("Logbuch voll: %d Einträge gewogen, %d davon mit Kurve\n", menge, kurven);
        PRUEFE(k->rz.e_bytes <= (uint32_t)(NSP_S_LOGBUCH / 2 * 4096 - 16), "Grenze");
        n_kern_frei(k);
        k = starten(true, UHR);
        nrz_laden(k);
    }
    // Wenig Umkopieren: Der Platz reicht danach für einige Bezüge
    const uint32_t l0 = k->sp.b[NSP_LOGBUCH].loeschungen;
    for (int nr = menge + 1; nr <= menge + 40; nr++) {
        bz.nr = nr;
        nrz_bezug_fertig(k, &bz, (uint32_t)id, 94);
        const nrz_wiegung_t w = wiegung(nr, 80);
        nrz_wiegung(k, &w);
    }
    const uint32_t mal = (k->sp.b[NSP_LOGBUCH].loeschungen - l0) / (NSP_S_LOGBUCH / 2);
    printf("40 Bezüge: %u-mal umkopiert\n", (unsigned)mal);
    PRUEFE(mal <= 12, "zu oft umkopiert");
    n_kern_frei(k);
}

// Strom weg an jeder Stelle, auch beim Umkopieren: Der Eintrag bleibt, das Gewicht ist ganz da oder gar nicht
static void wiegung_stromausfall(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    nl_bezug_t bz = {.start_ms = UHR, .dauer_s = 25.0, .klasse = NLK_BEZUG};
    const uint32_t bank = NSP_S_LOGBUCH / 2 * 4096;
    int nr = 1;
    static uint8_t sicher[2][GROESSE];
    int nummer[2];
    bz.nr = nr;
    nrz_bezug_fertig(k, &bz, 0, 94);
    memcpy(sicher[0], flash, sizeof flash);
    nummer[0] = nr;
    while (bank - k->rz.a[1].pos >= 200) {    // die nächste Wiegung passt nicht mehr dahinter
        const nrz_wiegung_t w = wiegung(nr, 60);
        nrz_wiegung(k, &w);
        bz.nr = ++nr;
        nrz_bezug_fertig(k, &bz, 0, 94);
    }
    memcpy(sicher[1], flash, sizeof flash);
    nummer[1] = nr;
    n_kern_frei(k);
    for (int voll = 0; voll < 2; voll++) {
        int alt = 0, neu = 0;
        for (long r = 0; r < (voll ? (long)bank + 400 : 400); r += voll ? 211 : 1) {
            memcpy(flash, sicher[voll], sizeof flash);
            k = starten(true, UHR);
            nrz_laden(k);
            const int n_e = k->rz.n_e;
            const nrz_wiegung_t w = wiegung(nummer[voll], 60);
            rest = r;
            const bool ok = nrz_wiegung(k, &w);
            rest = -1;
            n_kern_frei(k);
            k = starten(true, UHR);
            cJSON *o = logbuch(k);
            const cJSON *e = eintrag_nr(o, nummer[voll]), *g = cJSON_GetObjectItem(e, "waage");
            PRUEFE(e && k->rz.n_e == n_e, "Stromausfall nach %ld Byte: %d statt %d Einträge", r, k->rz.n_e, n_e);
            PRUEFE(!g || zahl(g, "gewicht_g") == 36.12, "halbes Gewicht nach %ld Byte", r);
            PRUEFE(!ok || (g && kurve_da(k, nummer[voll], 60)), "gemeldet, aber nicht da (%ld)", r);
            if (g && cJSON_IsTrue(cJSON_GetObjectItem(g, "kurve"))) PRUEFE(kurve_da(k, nummer[voll], 60), "halbe Kurve nach %ld Byte", r);
            alt += !g;
            neu += g != NULL;
            cJSON_Delete(o);
            n_kern_frei(k);
        }
        PRUEFE(alt > 0 && neu > 0, "Stromausfall: ohne %d, mit %d", alt, neu);
    }
}

static void ende_im_rezept(void)
{
    flash_leeren();
    n_kern_t *k = starten(true, UHR);
    const int a = anlegen(k, "{\"kurzname\":\"alt\"}");
    const uint32_t ohne = k->rz.r[0].groesse;
    PRUEFE(anlegen(k, "{\"kurzname\":\"a\",\"ende_art\":\"halb\"}") == -400 && anlegen(k, "{\"kurzname\":\"a\",\"ende_art\":1}") == -400 &&
               anlegen(k, "{\"kurzname\":\"a\",\"ende_s\":2}") == -400 && anlegen(k, "{\"kurzname\":\"a\",\"ende_s\":181}") == -400, "Unsinn angenommen");
    const int b = anlegen(k, "{\"kurzname\":\"b\",\"ende_art\":\"zuerst\",\"ende_s\":32}");
    const int v = anlegen(k, "{\"kurzname\":\"v\",\"ende_art\":\"verhaeltnis\",\"dosis_g\":18.5,\"ausbeute_g\":37}");
    const int c = anlegen(k, "{\"kurzname\":\"c\",\"ende_art\":\"aus\",\"vorbruehen_an\":true,\"vorbruehen_ms\":3000,\"vorbruehen_pause_ms\":4000}");
    PRUEFE(a > 0 && b > 0 && c > 0 && v > 0, "anlegen");
    const uint32_t mit_ende = nrz_rezept(k, (uint32_t)v)->groesse;
    PRUEFE(anlegen(k, "{\"kurzname\":\"a\",\"siebtraeger\":0}") == -400 && anlegen(k, "{\"kurzname\":\"a\",\"siebtraeger\":256}") == -400 &&
               anlegen(k, "{\"kurzname\":\"a\",\"siebtraeger\":\"2er\"}") == -400, "Unsinn als Siebträger angenommen");
    const int t = anlegen(k, "{\"kurzname\":\"t\",\"siebtraeger\":255}");
    const int u = anlegen(k, "{\"kurzname\":\"v\",\"ende_art\":\"verhaeltnis\",\"dosis_g\":18.5,\"ausbeute_g\":37,\"siebtraeger\":2}");
    PRUEFE(t > 0 && u > 0, "mit Siebträger anlegen");
    n_kern_frei(k);
    k = starten(true, UHR);
    cJSON *o;
    api(k, "GET", "rezepte", NULL, NULL, &o);
    const cJSON *l = cJSON_GetObjectItem(o, "rezepte"), *x = cJSON_GetArrayItem(l, 0), *y = cJSON_GetArrayItem(l, 1), *z = cJSON_GetArrayItem(l, 3);
    PRUEFE(strcmp(text(cJSON_GetArrayItem(l, 2), "ende_art"), "verhaeltnis") == 0, "Brew Ratio nach Neustart");
    PRUEFE(ist_null(x, "ende_art") && ist_null(x, "ende_s"), "Rezept ohne Ende");
    PRUEFE(strcmp(text(y, "ende_art"), "zuerst") == 0 && zahl(y, "ende_s") == 32 && ist_null(y, "vorbruehen_an"), "zuerst nach Neustart");
    PRUEFE(strcmp(text(z, "ende_art"), "aus") == 0 && ist_null(z, "ende_s") && zahl(z, "vorbruehen_ms") == 3000 && zahl(z, "vorbruehen_pause_ms") == 4000, "aus mit Vorbrühen");
    PRUEFE(ist_null(x, "siebtraeger") && zahl(cJSON_GetArrayItem(l, 4), "siebtraeger") == 255 && ist_null(cJSON_GetArrayItem(l, 4), "ende_art") &&
               zahl(cJSON_GetArrayItem(l, 5), "siebtraeger") == 2 && nrz_rezept(k, (uint32_t)u)->sieb == 2, "Siebträger nach Neustart");
    PRUEFE(nrz_rezept(k, (uint32_t)v)->groesse == mit_ende, "ohne Siebträger bleibt der Satz wie früher");
    PRUEFE(nrz_rezept(k, (uint32_t)b)->ende_art == NWG_ART_ZUERST + 1 && nrz_rezept(k, (uint32_t)b)->ende_s == 32, "im RAM");
    cJSON_Delete(o);
    char p[32];
    snprintf(p, sizeof p, "rezepte/%d", b);
    PRUEFE(api_frei(k, "PUT", p, "{\"ende_art\":null,\"ende_s\":null,\"kurzname\":\"alt\"}") == 200, "wieder wie allgemein");
    PRUEFE(nrz_rezept(k, (uint32_t)b)->groesse == ohne, "Satz ohne Ende %u statt %u Byte", (unsigned)nrz_rezept(k, (uint32_t)b)->groesse, (unsigned)ohne);
    n_kern_frei(k);
}

int main(int argc, char **argv)
{
    if (argc < 2 || !(vertrag = datei(argv[1], &vertrag_len))) {
        printf("Aufruf: rezepte_test <protokoll.json>\n");
        return 2;
    }
    flash_leeren();
    anlegen_vergibt_id_und_laesst_leeres_null();
    grenzen_kaffee_40_100_dampf_40_126();
    ziel_nur_paarweise_und_von_le_bis();
    umlaut_an_laengengrenze();
    aktiv_geloescht_wird_null();
    id_nie_wiederverwendet();
    c3_bereiche_beginnen_hinter_verlauf();
    rezepte_und_eintraege_ueberstehen_neustart();
    kaputter_satz_nur_dieser_verworfen();
    alte_version_ohne_absturz();
    zufall_im_neuen_bereich();
    ablauf_wie_am_geraet();
    umkopieren_und_stromausfall();
    logbuch_voll_verdraengung();
    grenzen();
    bezug_erzeugt_eintrag();
    nur_klasse_bezug();
    ergaenzen_und_bestes();
    bewertung_und_gramm();
    pfade();
    altbestand_bleibt_lesbar_und_erhalten();
    vorbruehen_im_rezept();
    standard_merken();
    schreibfehler_nimmt_aktiv_und_standard_zurueck();
    rezept_aus_eintrag();
    kaputte_texte();
    uhr_springt();
    wiegung_neben_dem_eintrag();
    kurven_weichen_zuerst();
    wiegung_stromausfall();
    ende_im_rezept();
    free(vertrag);
    printf("rezepte_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
