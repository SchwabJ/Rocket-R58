// Uhr des ESP (n_uhr.c): Zonen gegen die des Rechners, Quelle internet/manuell, Stellen von Hand, API, SNTP, Regeln.
//
//   uhr_test <protokoll.json>     → letzte Zeile "uhr_test: N Prüfungen, 0 Fehler", Rückgabe 1 bei Fehlern
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "n_intern.h"
#include "n_uhr.h"

static int pruefungen, fehler;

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

#define BERLIN "CET-1CEST,M3.5.0,M10.5.0/3"

// Was die Plattform bekommen hat
static int64_t gestellt;
static int n_gestellt, n_quelle, n_zone;
static bool quelle_manuell;
static char zone[48];
static void uhr_stellen(void *c, int64_t ms) { (void)c; gestellt = ms; n_gestellt++; }
static void uhr_quelle(void *c, bool m) { (void)c; quelle_manuell = m; n_quelle++; }
static void uhr_zone(void *c, const char *p) { (void)c; snprintf(zone, sizeof zone, "%s", p); n_zone++; }

static char *vertrag;
static size_t vertrag_len;
static n_plattform_t pf;

static n_kern_t *starten(int64_t ms, const char *einst)
{
    pf.uhr_stellen = uhr_stellen;
    pf.uhr_quelle = uhr_quelle;
    pf.uhr_zone = uhr_zone;
    n_gestellt = n_quelle = n_zone = 0;
    quelle_manuell = false;
    zone[0] = 0;
    char f[200] = "";
    n_kern_t *k = n_kern_neu(vertrag, vertrag_len, "1a", &pf, ms, f, sizeof f);
    if (!k) {
        printf("Kern startet nicht: %s\n", f);
        exit(2);
    }
    if (einst) n_kern_einstellungen_laden(k, einst);
    n_kern_schritt(k, ms);
    return k;
}

static cJSON *api(n_kern_t *k, const char *m, const char *pfad, const char *koerper, int *status)
{
    n_json_t j;
    nj_init(&j, 4096);
    *status = n_kern_api(k, m, pfad, NULL, koerper, koerper ? strlen(koerper) : 0, "web", &j);
    cJSON *d = cJSON_Parse(j.p);
    nj_frei(&j);
    return d;
}

static const char *text(const cJSON *d, const char *f)
{
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(d, f);
    return cJSON_IsString(x) ? x->valuestring : "(null)";
}

static int status_von(n_kern_t *k, const char *m, const char *pfad, const char *koerper)
{
    int st;
    cJSON_Delete(api(k, m, pfad, koerper, &st));
    return st;
}

static void zeitzone(const char *tz)
{
    setenv("TZ", tz, 1);
    tzset();
}

static int64_t lokal(int j, int mo, int t, int h, int mi) { return nz_ms_aus_lokal(j, mo, t, h, mi, 0); }

// Jede Zone der Tabelle gegen die gleichnamige des Rechners: alle 6 h über drei Jahre
static void zonen(void)
{
    static const char *const NAMEN[] = {
        "Europe/Berlin", "Europe/Vienna", "Europe/Zurich", "Europe/Amsterdam", "Europe/Brussels", "Europe/Paris", "Europe/Madrid",
        "Europe/Rome", "Europe/Stockholm", "Europe/Oslo", "Europe/Copenhagen", "Europe/Warsaw", "Europe/Prague", "Europe/Bratislava",
        "Europe/Budapest", "Europe/Ljubljana", "Europe/Zagreb", "Europe/Belgrade", "Europe/Sarajevo", "Europe/Skopje",
        "Europe/Tirane", "Europe/Luxembourg", "Europe/Monaco", "Europe/Vaduz", "Europe/Andorra", "Europe/Malta",
        "Europe/Gibraltar", "Europe/London", "Europe/Dublin", "Europe/Lisbon", "Atlantic/Canary", "Europe/Helsinki",
        "Europe/Tallinn", "Europe/Riga", "Europe/Vilnius", "Europe/Athens", "Europe/Sofia", "Europe/Bucharest", "Europe/Kyiv",
        "Europe/Kiev", "Europe/Chisinau", "Europe/Istanbul", "Europe/Minsk", "Europe/Moscow", "Atlantic/Reykjavik", "UTC",
        "Etc/UTC", "America/New_York", "America/Toronto", "America/Indianapolis", "America/Detroit", "America/Chicago",
        "America/Denver", "America/Los_Angeles", "America/Anchorage", "America/Halifax", "America/Phoenix", "America/Vancouver",
        "America/Edmonton", "America/Mexico_City", "America/Winnipeg", "Pacific/Honolulu", "America/Bogota", "America/Lima",
        "America/Caracas", "America/Sao_Paulo", "America/Buenos_Aires", "America/Montevideo", "America/Santiago",
        "Pacific/Auckland", "Asia/Dubai", "Asia/Tbilisi", "Asia/Yerevan", "Asia/Baku", "Asia/Riyadh", "Asia/Jerusalem",
        "Asia/Tehran", "Asia/Karachi", "Asia/Kolkata", "Asia/Calcutta", "Asia/Bangkok", "Asia/Ho_Chi_Minh", "Asia/Saigon",
        "Asia/Jakarta", "Asia/Singapore", "Asia/Kuala_Lumpur", "Asia/Shanghai", "Asia/Taipei", "Asia/Hong_Kong", "Asia/Manila",
        "Asia/Tokyo", "Asia/Seoul", "Australia/Sydney", "Australia/Melbourne", "Australia/Hobart", "Australia/Brisbane",
        "Australia/Adelaide", "Australia/Darwin", "Australia/Perth", "Africa/Cairo", "Africa/Johannesburg", "Africa/Lagos",
        "Africa/Nairobi"};
    const size_t n = sizeof NAMEN / sizeof *NAMEN;
    PRUEFE(n >= 60, "nur %zu Zonen", n);
    static long soll[4400];
    for (size_t i = 0; i < n; i++) {
        char name[24];
        const char *posix = NULL;
        const bool da = n_uhr_zone(NAMEN[i], name, sizeof name, &posix);
        PRUEFE(da && !strcmp(name, NAMEN[i]), "%s fehlt", NAMEN[i]);
        if (!da) continue;
        PRUEFE(!strchr(posix, '<'), "%s: „<“ versteht newlib nicht", NAMEN[i]);
        const int64_t von = 1798761600000LL;   // 2027: davor liegen Umstellungen, die die Fußzeile nicht kennt
        zeitzone(NAMEN[i]);
        int m = 0;
        for (int64_t t = von; t < von + 1096 * 86400000LL && m < 4400; t += 6 * 3600000LL) soll[m++] = nz_versatz_s(t);
        zeitzone(posix);
        m = 0;
        for (int64_t t = von; t < von + 1096 * 86400000LL && m < 4400; t += 6 * 3600000LL, m++)
            if (nz_versatz_s(t) != soll[m]) {
                PRUEFE(false, "%s (%s): Versatz %ld statt %ld bei %lld", NAMEN[i], posix, nz_versatz_s(t), soll[m], (long long)t);
                break;
            }
    }
    zeitzone(BERLIN);
    char name[24] = "x";
    PRUEFE(n_uhr_zone("America/Argentina/Buenos_Aires", name, sizeof name, NULL) && !strcmp(name, "America/Buenos_Aires"),
           "langer Name: %s", name);
    static const char *const NEIN[] = {"", "Europe", "Europe/Berli", "urope/Berlin", "Mars/Olympus", "Europe/Berlin Europe/Vienna", " "};
    for (size_t i = 0; i < sizeof NEIN / sizeof *NEIN; i++) PRUEFE(!n_uhr_zone(NEIN[i], NULL, 0, NULL), "„%s“ angenommen", NEIN[i]);
}

static void regeln(void)
{
    const int64_t jetzt = lokal(2026, 12, 24, 12, 0);
    n_kern_t *k = starten(jetzt, NULL);
    PRUEFE(!strcmp(nk_regel_text(k, "uhr.quelle", "?"), "internet"), "Vorgabe Quelle");
    PRUEFE(!strcmp(nk_regel_text(k, "uhr.zone", "?"), "Europe/Berlin"), "Vorgabe Zone");
    PRUEFE(n_zone == 1 && !strcmp(zone, BERLIN) && n_quelle == 0, "beim Start: Zone %d „%s“, Quelle %d", n_zone, zone, n_quelle);
    PRUEFE(status_von(k, "PUT", "/api/v1/regeln", "{\"uhr.zone\":\"America/New_York\"}") == 200, "Zone setzen");
    PRUEFE(!strcmp(zone, "EST5EDT,M3.2.0,M11.1.0"), "Zone an die Plattform: %s", zone);
    PRUEFE(status_von(k, "PUT", "/api/v1/regeln", "{\"uhr.zone\":\"Mars/Olympus\"}") == 400, "unbekannte Zone");
    PRUEFE(!strcmp(nk_regel_text(k, "uhr.zone", "?"), "America/New_York"), "bisherige Zone bleibt");
    PRUEFE(status_von(k, "PUT", "/api/v1/regeln", "{\"uhr.zone\":\"America/Argentina/Buenos_Aires\"}") == 200, "langer Name");
    PRUEFE(!strcmp(nk_regel_text(k, "uhr.zone", "?"), "America/Buenos_Aires"), "gespeichert: %s", nk_regel_text(k, "uhr.zone", "?"));
    // Sicherung: Quelle und Zone gelten sofort, eine unbekannte Zone lässt die bisherige
    PRUEFE(status_von(k, "POST", "/api/v1/admin/sicherung", "{\"regeln\":{\"uhr.quelle\":\"manuell\",\"uhr.zone\":\"Asia/Tokyo\"}}") == 200, "Sicherung");
    PRUEFE(quelle_manuell && !strcmp(zone, "JST-9"), "aus der Sicherung: %d %s", quelle_manuell, zone);
    PRUEFE(status_von(k, "POST", "/api/v1/admin/sicherung", "{\"regeln\":{\"uhr.zone\":\"Mars/Olympus\"}}") == 200, "Sicherung mit fremder Zone");
    PRUEFE(!strcmp(nk_regel_text(k, "uhr.zone", "?"), "Asia/Tokyo"), "Zone nach fremder Sicherung");
    n_kern_frei(k);
    k = starten(jetzt, "{\"schema\":3,\"regeln\":{\"uhr.quelle\":\"manuell\",\"uhr.zone\":\"Europe/London\"}}");
    PRUEFE(quelle_manuell && n_quelle == 1 && !strcmp(zone, "GMT0BST,M3.5.0/1,M10.5.0"), "geladen: %d %s", quelle_manuell, zone);
    n_kern_frei(k);
}

static void von_hand(void)
{
    n_uhr_lage_t l;
    int64_t t = lokal(2027, 1, 31, 23, 59) + 42000;
    n_kern_t *k = starten(t, NULL);
    n_uhr_lage(k, t, &l);
    PRUEFE(!l.manuell && l.gueltig && !l.entwurf && l.jahr == 2027 && l.monat == 1 && l.tag == 31 && l.stunde == 23 && l.minute == 59, "Lage");
    PRUEFE(!n_uhr_aendern(k, t, N_UHR_MINUTE, 1), "bei internet nicht stellbar");
    n_uhr_quelle(k, true);
    PRUEFE(quelle_manuell && !strcmp(nk_regel_text(k, "uhr.quelle", "?"), "manuell"), "Quelle umgestellt");
    PRUEFE(n_uhr_aendern(k, t, N_UHR_MINUTE, 1), "Minute");
    n_uhr_lage(k, t, &l);
    PRUEFE(l.entwurf && l.minute == 0 && l.stunde == 23, "59 + 1 ohne Übertrag: %u:%u", l.stunde, l.minute);
    n_uhr_aendern(k, t, N_UHR_STUNDE, 1);
    n_uhr_aendern(k, t, N_UHR_MONAT, 1);
    n_uhr_lage(k, t, &l);
    PRUEFE(l.stunde == 0 && l.monat == 2 && l.tag == 28, "Februar: %u.%u. %u h", l.tag, l.monat, l.stunde);
    n_uhr_aendern(k, t, N_UHR_TAG, 1);
    n_uhr_lage(k, t, &l);
    PRUEFE(l.tag == 1, "28. + 1: %u", l.tag);
    n_uhr_aendern(k, t, N_UHR_TAG, -1);
    for (int i = 0; i < 1; i++) n_uhr_aendern(k, t, N_UHR_JAHR, 1);
    n_uhr_lage(k, t, &l);
    PRUEFE(l.jahr == 2028 && l.tag == 28, "2028: %u.%u.%u", l.tag, l.monat, l.jahr);
    n_uhr_aendern(k, t, N_UHR_TAG, 1);
    n_uhr_lage(k, t, &l);
    PRUEFE(l.tag == 29, "Schaltjahr: %u", l.tag);
    n_uhr_aendern(k, t, N_UHR_JAHR, -1);
    n_uhr_aendern(k, t, N_UHR_JAHR, -1);
    n_uhr_aendern(k, t, N_UHR_JAHR, -1);
    n_uhr_lage(k, t, &l);
    PRUEFE(l.jahr == N_UHR_JAHR_BIS && l.tag == 28, "2026 − 1 läuft um: %u, %u.", l.jahr, l.tag);
    n_uhr_aendern(k, t, N_UHR_JAHR, 1);
    n_uhr_aendern(k, t, N_UHR_JAHR, 1);
    n_kern_schritt(k, t + N_UHR_UEBERNAHME_MS - 1);
    PRUEFE(n_gestellt == 0, "zu früh gestellt");
    n_kern_schritt(k, t + N_UHR_UEBERNAHME_MS);
    PRUEFE(n_gestellt == 1 && gestellt == lokal(2027, 2, 28, 0, 0) + N_UHR_UEBERNAHME_MS, "gestellt %d: %lld", n_gestellt, (long long)gestellt);
    n_uhr_lage(k, t, &l);
    PRUEFE(!l.entwurf, "Entwurf weg");
    // Zurück auf internet verwirft den Entwurf
    n_uhr_aendern(k, t + 9000, N_UHR_STUNDE, -1);
    n_uhr_quelle(k, false);
    n_uhr_lage(k, t + 9000, &l);
    PRUEFE(!l.entwurf, "bei internet sofort kein Entwurf mehr");
    n_kern_schritt(k, t + 20000);
    PRUEFE(n_gestellt == 1 && !quelle_manuell, "Entwurf bei internet gestellt");
    n_kern_frei(k);
}

static void ohne_zeit(void)
{
    n_uhr_lage_t l;
    n_kern_t *k = starten(5000, "{\"schema\":3,\"regeln\":{\"uhr.quelle\":\"manuell\"},\"plaene\":{\"aktiv\":true,\"plaene\":[{\"id\":\"p1\",\"tage\":[1,2,3,4,5,6,7],\"art\":\"ein_um\",\"zeit\":\"01:00\",\"aktiv\":true,\"modus\":\"bereit\"}]}}");
    n_uhr_lage(k, 5000, &l);
    PRUEFE(!l.gueltig && l.jahr == 2026 && l.monat == 1 && l.tag == 1 && l.stunde == 0 && l.minute == 0, "ohne Zeit");
    np_plaene_ausfuehren(k, lokal(1970, 1, 1, 1, 0));
    PRUEFE(k->plan_erledigt_n == 0, "Plan ohne Uhrzeit ausgeführt");
    int st;
    cJSON *d = api(k, "GET", "/api/v1/uhr", NULL, &st);
    PRUEFE(st == 200 && !strcmp(text(d, "quelle"), "manuell") && !strcmp(text(d, "zeit"), "(null)") &&
               cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(d, "gueltig")), "GET ohne Zeit");
    cJSON_Delete(d);
    PRUEFE(n_uhr_aendern(k, 5000, N_UHR_STUNDE, 1), "ohne Zeit stellbar");
    n_uhr_uebernehmen(k, 6000);
    PRUEFE(n_gestellt == 1 && gestellt == lokal(2026, 1, 1, 1, 0) + 1000, "gestellt %lld", (long long)gestellt);
    n_kern_frei(k);
    // internet ohne Zeit: auch von Hand stellbar
    k = starten(5000, NULL);
    PRUEFE(n_uhr_aendern(k, 5000, N_UHR_STUNDE, 1), "internet ohne Zeit");
    n_kern_frei(k);
}

static void api_stellen(void)
{
    char b[96];
    const int64_t jetzt = lokal(2026, 12, 24, 12, 0);
    n_kern_t *k = starten(5000, NULL);
    PRUEFE(status_von(k, "POST", "/api/v1/uhr", "{}") == 400, "leer");
    PRUEFE(status_von(k, "POST", "/api/v1/uhr", "{\"ms\":1000}") == 400, "1970");
    PRUEFE(status_von(k, "POST", "/api/v1/uhr", "{\"ms\":\"jetzt\"}") == 400, "Text statt Zahl");
    snprintf(b, sizeof b, "{\"ms\":%lld}", (long long)jetzt);
    PRUEFE(status_von(k, "POST", "/api/v1/uhr", b) == 200 && gestellt == jetzt, "Handy ohne Zeit");
    n_kern_schritt(k, jetzt);
    PRUEFE(status_von(k, "POST", "/api/v1/uhr", b) == 409, "Handy, wenn schon eine Zeit da ist");
    PRUEFE(status_von(k, "POST", "/api/v1/uhr", "{\"zeit\":\"2027-01-01T10:00\"}") == 409, "von Hand bei internet");
    n_uhr_quelle(k, true);
    PRUEFE(status_von(k, "POST", "/api/v1/uhr", b) == 409, "Handy bei manuell");
    static const char *const FALSCH[] = {"2027-02-29T10:00", "2027-01-01T24:00", "2025-12-31T23:59", "2038-01-01T00:00",
                                         "2027-01-01", "2027-01-01T10:00+01:00", "2027-01-01 10:00", "x"};
    for (size_t i = 0; i < sizeof FALSCH / sizeof *FALSCH; i++) {
        snprintf(b, sizeof b, "{\"zeit\":\"%s\"}", FALSCH[i]);
        PRUEFE(status_von(k, "POST", "/api/v1/uhr", b) == 400, "%s angenommen", FALSCH[i]);
    }
    int st;
    cJSON *d = api(k, "POST", "/api/v1/uhr", "{\"zeit\":\"2027-03-05T07:08\"}", &st);
    PRUEFE(st == 200 && gestellt == lokal(2027, 3, 5, 7, 8) && !strcmp(text(d, "zeit"), "2027-03-05T07:08"), "von Hand: %s", text(d, "zeit"));
    cJSON_Delete(d);
    n_kern_frei(k);
}

static void sprung(void)
{
    const int64_t jetzt = lokal(2026, 12, 24, 12, 0);
    n_kern_t *k = starten(jetzt, NULL);
    k->regel_zeit_ms = jetzt;
    k->regel_oz_ab_ms = jetzt + 600000;
    n_kern_zeitsprung(k, jetzt, jetzt + 180000);
    PRUEFE(k->regel_zeit_ms == N_KEINE && k->regel_oz_ab_ms == N_KEINE, "Zeit nicht sofort an die Hauptplatine");
    n_kern_frei(k);
}

static void sntp(void)
{
    n_uhr_sntp_t s = {0};
    int64_t ms = 0;
    PRUEFE(n_uhr_sntp_meldung(&s, 1000000, 100), "internet: stellen");
    PRUEFE(!n_uhr_sntp_quelle(&s, true, 200, &ms), "nach manuell nichts stellen");
    PRUEFE(!n_uhr_sntp_meldung(&s, 5000000, 1000), "manuell: nicht stellen");
    PRUEFE(n_uhr_sntp_quelle(&s, false, 4000, &ms) && ms == 5003000, "zurück: %lld", (long long)ms);
    n_uhr_sntp_t nie = {0};
    n_uhr_sntp_quelle(&nie, true, 0, &ms);
    PRUEFE(!n_uhr_sntp_quelle(&nie, false, 10, &ms), "ohne SNTP nichts stellen");
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("Aufruf: uhr_test <protokoll.json>\n");
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    vertrag_len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    vertrag = malloc(vertrag_len + 1);
    if (fread(vertrag, 1, vertrag_len, f) != vertrag_len) return 2;
    vertrag[vertrag_len] = 0;
    fclose(f);
    zeitzone(BERLIN);
    zonen();
    regeln();
    von_hand();
    ohne_zeit();
    api_stellen();
    sprung();
    sntp();
    free(vertrag);
    printf("uhr_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
