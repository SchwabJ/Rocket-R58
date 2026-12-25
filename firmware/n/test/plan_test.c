// Zeitplan über Mitternacht (n_api.c): Ist „aus“ <= „zeit“, gehört das Aus zum Folgetag, beim Schalten, beim nächsten
// Eintrag und beim Zeitfenster gleich. Dazu Sommerzeit, sich berührende Pläne und die volle Planliste.
//
//   plan_test <protokoll.json>     → letzte Zeile "plan_test: N Prüfungen, 0 Fehler", Rückgabe 1 bei Fehlern
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "n_intern.h"

static int pruefungen, fehler;
static n_kern_t *K;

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

enum { MO = 1, DI, MI, DO, FR, SA, SO };
#define TAG(d) ((uint8_t)(1u << (d)))
#define ALLE 0xFEu

// Dezember 2026: der 24. ist ein Donnerstag
static int64_t dez(int tag, int h, int m) { return nz_ms_aus_lokal(2026, 12, tag, h, m, 0); }

static void leeren(void)
{
    K->n_plaene = 0;
    K->plaene_aktiv = true;
    K->abwesend_bis[0] = 0;
    K->plan_erledigt_n = 0;
}

static void plan(uint8_t tage, const char *zeit, const char *aus, const char *modus, bool bereit_um)
{
    np_plan_t *p = &K->plan[K->n_plaene];
    memset(p, 0, sizeof *p);
    snprintf(p->id, sizeof p->id, "p%d", K->n_plaene + 1);
    snprintf(p->name, sizeof p->name, "Plan %d", K->n_plaene + 1);
    p->tage = tage;
    p->aktiv = true;
    p->bereit_um = bereit_um;
    snprintf(p->zeit, sizeof p->zeit, "%s", zeit);
    snprintf(p->aus, sizeof p->aus, "%s", aus);
    snprintf(p->modus, sizeof p->modus, "%s", modus);
    K->n_plaene++;
}

// Führt der Takt bei ms genau dieses Ereignis des Plans aus?
static bool schaltet(int64_t ms, const char *id, bool ein)
{
    K->plan_erledigt_n = 0;
    np_plaene_ausfuehren(K, ms);
    for (int i = 0; i < K->plan_erledigt_n; i++)
        if (K->plan_erledigt[i].ein == ein && !strcmp(K->plan_erledigt[i].plan, id)) return true;
    return false;
}

// Wert plan.naechster bei ms
static bool naechster(int64_t ms, int64_t soll_ms, bool ein)
{
    np_naechster_rechnen(K, ms);
    const np_naechster_t *n = &K->plan_naechster;
    if (n->da && n->ms == soll_ms && n->ein == ein) return true;
    printf("  naechster: da %d, ein %d, %+lld min\n", n->da, n->ein, n->da ? (long long)((n->ms - soll_ms) / 60000) : 0);
    return false;
}

// GET /plaene „naechste“ bei ms (eigene Liste, eigener Puffer)
static bool naechste(int64_t ms, int64_t soll_ms, bool ein)
{
    n_json_t j;
    nj_init(&j, 1024);
    K->ms = ms;
    n_kern_api(K, "GET", "/api/v1/plaene", NULL, NULL, 0, "web", &j);
    cJSON *d = cJSON_Parse(j.p);
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(d, "naechste");
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(n, "ms"), *a = cJSON_GetObjectItemCaseSensitive(n, "art");
    bool ok = cJSON_IsNumber(x) && (int64_t)x->valuedouble == soll_ms && cJSON_IsString(a) &&
              !strcmp(a->valuestring, ein ? "ein" : "standby");
    if (!ok) printf("  naechste: %s %+lld min\n", cJSON_IsString(a) ? a->valuestring : "keine",
                    cJSON_IsNumber(x) ? (long long)(((int64_t)x->valuedouble - soll_ms) / 60000) : 0);
    cJSON_Delete(d);
    nj_frei(&j);
    return ok;
}

static bool fenster(int64_t ms, const char *soll)
{
    const char *f = np_fenster_jetzt(K, ms);
    return soll ? f && !strcmp(f, soll) : !f;
}

static void ueber_mitternacht(void)
{
    leeren();
    plan(TAG(DO), "18:00", "01:00", "bereit", false);
    PRUEFE(!schaltet(dez(24, 1, 0), "p1", false), "Aus vor dem Ein (Do 01:00)");
    PRUEFE(schaltet(dez(24, 18, 0), "p1", true), "Ein Do 18:00");
    PRUEFE(schaltet(dez(25, 1, 0), "p1", false), "Aus Fr 01:00");
    PRUEFE(naechster(dez(24, 20, 0), dez(25, 1, 0), false), "nächster Do 20:00");
    PRUEFE(naechster(dez(25, 0, 30), dez(25, 1, 0), false), "nächster Fr 00:30");
    PRUEFE(naechster(dez(24, 0, 30), dez(24, 18, 0), true), "nächster Do 00:30");
    PRUEFE(naechste(dez(25, 0, 30), dez(25, 1, 0), false), "naechste Fr 00:30");
    PRUEFE(fenster(dez(24, 0, 30), NULL), "Fenster Do 00:30");
    PRUEFE(fenster(dez(24, 23, 0), "bereit"), "Fenster Do 23:00");
    PRUEFE(fenster(dez(25, 0, 59), "bereit"), "Fenster Fr 00:59");
    PRUEFE(fenster(dez(25, 1, 0), NULL), "Fenster Fr 01:00");

    leeren();   // Sonntag → Montag
    plan(TAG(SO), "22:00", "02:00", "abgesenkt", false);
    PRUEFE(schaltet(dez(28, 2, 0), "p1", false), "Aus Mo 02:00");
    PRUEFE(!schaltet(dez(27, 2, 0), "p1", false), "kein Aus So 02:00");
    PRUEFE(fenster(dez(28, 1, 0), "abgesenkt"), "Fenster Mo 01:00");

    leeren();   // aus == zeit: ein ganzer Tag
    plan(TAG(DO), "07:00", "07:00", "bereit", false);
    PRUEFE(!schaltet(dez(24, 7, 0), "p1", false), "aus == zeit: kein Aus gleich beim Ein");
    PRUEFE(schaltet(dez(25, 7, 0), "p1", false), "aus == zeit: Aus am Folgetag");
    PRUEFE(fenster(dez(24, 19, 0), "bereit"), "aus == zeit: Fenster");

    leeren();   // „bereit um“ kurz nach Mitternacht: Aufheizen beginnt am Vortag (1980 + 300 s = 38 min)
    plan(TAG(FR), "00:10", "06:00", "bereit", true);
    PRUEFE(schaltet(dez(24, 23, 32), "p1", true), "Ein Do 23:32");
    PRUEFE(fenster(dez(24, 23, 50), "bereit"), "Fenster Do 23:50");

    leeren();   // Vergleich mit „zeit“, nicht mit dem vorgezogenen Ein
    plan(TAG(DO), "18:00", "17:30", "bereit", true);
    PRUEFE(schaltet(dez(25, 17, 30), "p1", false), "Aus Fr 17:30");
    PRUEFE(!schaltet(dez(24, 17, 30), "p1", false), "kein Aus Do 17:30");
}

// Beide Nächte der Zeitumstellung, Fenster Sa 22:00 bis So 04:00
static void sommerzeit(void)
{
    static const struct { int j, mo, sa, stunden; const char *was; } N[] = {
        {2027, 3, 27, 5, "Frühjahr"}, {2026, 10, 24, 7, "Herbst"}};
    for (int i = 0; i < 2; i++) {
        leeren();
        plan(TAG(SA), "22:00", "04:00", "bereit", false);
        int64_t ein = nz_ms_aus_lokal(N[i].j, N[i].mo, N[i].sa, 22, 0, 0), aus = ein + N[i].stunden * 3600000LL;
        PRUEFE(aus == nz_ms_aus_lokal(N[i].j, N[i].mo, N[i].sa + 1, 4, 0, 0), "%s: Zeitzone", N[i].was);
        PRUEFE(naechster(ein + 60000, aus, false), "%s: nächster", N[i].was);
        PRUEFE(naechste(ein + 60000, aus, false), "%s: naechste", N[i].was);
        PRUEFE(schaltet(aus, "p1", false), "%s: Aus 04:00", N[i].was);
        PRUEFE(fenster(aus - 60000, "bereit") && fenster(aus, NULL), "%s: Fenster", N[i].was);
    }
}

// Ein Aus nach Mitternacht beendet kein Fenster, das dann noch läuft
static void beruehren(void)
{
    leeren();
    plan(TAG(DO), "18:00", "01:00", "bereit", false);
    plan(TAG(FR), "00:30", "08:00", "bereit", false);
    PRUEFE(schaltet(dez(25, 0, 30), "p2", true), "Ein Fr 00:30");
    PRUEFE(!schaltet(dez(25, 1, 0), "p1", false), "Aus Fr 01:00 mitten im zweiten Fenster");
    PRUEFE(naechster(dez(25, 0, 45), dez(25, 8, 0), false), "nächster Fr 00:45");
    PRUEFE(naechste(dez(25, 0, 45), dez(25, 8, 0), false), "naechste Fr 00:45");
    PRUEFE(fenster(dez(25, 1, 0), "bereit"), "Fenster Fr 01:00");
    PRUEFE(schaltet(dez(25, 8, 0), "p2", false), "Aus Fr 08:00");

    plan(TAG(FR), "01:00", "", "aus", false);   // „Nur Standby“ gilt immer
    PRUEFE(schaltet(dez(25, 1, 0), "p3", false), "Nur Standby Fr 01:00");

    leeren();   // Am selben Tag wie bisher: jedes Aus schaltet
    plan(TAG(DO), "07:00", "10:00", "bereit", false);
    plan(TAG(DO), "09:00", "12:00", "bereit", false);
    PRUEFE(schaltet(dez(24, 10, 0), "p1", false), "Aus Do 10:00");
}

static void volle_liste(void)
{
    // Jeder Plan an jedem Tag mit Aus: Der letzte darf nicht aus der Liste fallen
    leeren();
    for (int i = 0; i < NP_MAX - 1; i++) plan(ALLE, "12:00", "13:00", "bereit", false);
    plan(ALLE, "00:10", "00:05", "bereit", true);
    PRUEFE(schaltet(dez(24, 23, 32), "p16", true), "volle Liste: letzter Plan schaltet für morgen ein");

    leeren();
    for (int i = 0; i < NP_MAX - 1; i++) plan(ALLE, "12:00", "13:00", "bereit", false);
    plan(ALLE, "06:00", "05:00", "bereit", false);
    snprintf(K->abwesend_bis, sizeof K->abwesend_bis, "2026-12-31T05:30:00+01:00");
    PRUEFE(naechste(dez(24, 0, 0), dez(31, 6, 0), true), "volle Liste: nächste in sieben Tagen");
    PRUEFE(naechster(dez(24, 0, 0), dez(31, 6, 0), true), "volle Liste: nächster in sieben Tagen");
}

// Vor der ersten NTP-Zeit steht die Uhr auf 1970: Kein Plan schaltet, es gibt keinen nächsten Eintrag und kein Fenster
static void uhr_ungestellt(void)
{
    leeren();
    plan(ALLE, "07:00", "10:00", "bereit", false);
    const int64_t ms = nz_ms_aus_lokal(1970, 1, 2, 7, 0, 0);
    PRUEFE(!schaltet(ms, "p1", true), "ungestellte Uhr: Plan schaltet");
    np_naechster_rechnen(K, ms);
    PRUEFE(!K->plan_naechster.da, "ungestellte Uhr: nächster Eintrag");
    np_naechster_rechnen(K, dez(24, 0, 0));
    np_naechster_rechnen(K, ms);
    PRUEFE(!K->plan_naechster.da, "ungestellte Uhr: alter Eintrag bleibt stehen");
    PRUEFE(fenster(ms + 3600000, NULL), "ungestellte Uhr: Fenster");
    n_json_t j;
    nj_init(&j, 1024);
    K->ms = ms;
    n_kern_api(K, "GET", "/api/v1/plaene", NULL, NULL, 0, "web", &j);
    PRUEFE(strstr(j.p, "\"naechste\":null") || strstr(j.p, "\"naechste\": null"), "ungestellte Uhr: naechste in %s", j.p);
    nj_frei(&j);
}

// Interne Einstellungen (Sperre, Zeitplan, Abwesend …) kommen gebündelt ins NVS: höchstens 3 s nach der ersten
// Änderung, vor einem geplanten Neustart sofort
static int gespeichert;
static char letzter[1 << 14];
static void speichern(void *ctx, const char *json)
{
    (void)ctx;
    gespeichert++;
    snprintf(letzter, sizeof letzter, "%s", json);
}

static int post(const char *pfad, const char *koerper)
{
    n_json_t j;
    nj_init(&j, 512);
    const int s = n_kern_api(K, "POST", pfad, NULL, koerper, strlen(koerper), "lokal", &j);
    nj_frei(&j);
    return s;
}

static void gebuendelt(void)
{
    leeren();
    int64_t t = dez(24, 12, 0);
    for (int i = 0; i < 20; i++) n_kern_schritt(K, t += 200);   // Anlauf: alles Fällige ist geschrieben
    const int vor = gespeichert;
    PRUEFE(post("/api/v1/absicht", "{\"art\":\"sperre\",\"wert\":true}") == 202, "sperre");
    PRUEFE(gespeichert == vor, "Sperre sofort geschrieben");
    const int64_t ab = K->ms;
    for (int i = 0; i < 9; i++) n_kern_schritt(K, t += 200);
    PRUEFE(post("/api/v1/absicht", "{\"art\":\"sperre\",\"wert\":false}") == 202, "sperre aus");
    PRUEFE(post("/api/v1/absicht", "{\"art\":\"sperre\",\"wert\":true}") == 202, "sperre wieder ein");
    while (gespeichert == vor && t - ab < 10000) n_kern_schritt(K, t += 200);
    PRUEFE(gespeichert == vor + 1 && t - ab <= 3000, "gebündelt: %d Mal nach %lld ms", gespeichert - vor, (long long)(t - ab));
    PRUEFE(strstr(letzter, "\"sperre\":true"), "letzter Stand");
    for (int i = 0; i < 30; i++) n_kern_schritt(K, t += 200);
    PRUEFE(gespeichert == vor + 1, "nur einmal");

    PRUEFE(post("/api/v1/absicht", "{\"art\":\"sperre\",\"wert\":false}") == 202, "sperre aus");
    PRUEFE(post("/api/v1/admin/neustart", "{}") == 200 && gespeichert == vor + 2 && strstr(letzter, "\"sperre\":false"),
           "vor dem Neustart sofort: %d", gespeichert - vor);
    n_kern_neustart_angefordert(K);
}

static void info(void *c, n_system_info_t *i)
{
    (void)c;
    memset(i, 0, sizeof *i);
    i->fw = "plan_test";
    i->heap_frei = i->psram_frei = -1;
    i->ntp_letzte_ms = N_KEINE;
}

int main(int argc, char **argv)
{
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!f) {
        printf("Aufruf: plan_test <protokoll.json>\n");
        return 2;
    }
    static char vertrag[1 << 21];
    size_t len = fread(vertrag, 1, sizeof vertrag - 1, f);
    fclose(f);
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    static n_plattform_t pf;
    pf.system_info = info;
    pf.einstellungen_speichern = speichern;
    char t[200] = "";
    K = n_kern_neu(vertrag, len, "1a", &pf, dez(24, 0, 0), t, sizeof t);
    if (!K) {
        printf("Kern startet nicht: %s\n", t);
        return 2;
    }
    ueber_mitternacht();
    sommerzeit();
    beruehren();
    volle_liste();
    uhr_ungestellt();
    gebuendelt();
    n_kern_frei(K);
    printf("plan_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
