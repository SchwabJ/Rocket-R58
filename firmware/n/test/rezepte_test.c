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
    bezug_erzeugt_eintrag();
    nur_klasse_bezug();
    ergaenzen_und_bestes();
    bewertung_und_gramm();
    pfade();
    free(vertrag);
    printf("rezepte_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
