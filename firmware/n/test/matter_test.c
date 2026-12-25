// Matter-Teil des Kerns: Namen der Endpunkte für Apple Home (überbrückte Geräte), UniqueID, wann ein Name geschrieben wird
// und der Name jeder Steuerung in GET /api/v1/matter. Aufruf: matter_test <protokoll.json>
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

static n_kern_t *kern(const char *vt)
{
    static n_plattform_t pf;
    char f[200] = "";
    n_kern_t *k = n_kern_neu(vt, strlen(vt), "3", &pf, 1796805720000LL, f, sizeof f);
    if (!k) {
        printf("Kern: %s\n", f);
        exit(2);
    }
    return k;
}

// Namen aller Endpunkte, die an der Originalplatine angelegt werden: „1=Kaffeekessel;…“
static void test_namen(const char *vt)
{
    n_kern_t *k = kern(vt);
    char alle[400] = "";
    for (int id = 1; id <= NV_MAX_ENDPUNKTE; id++) {
        if (!n_kern_matter_anlegen(k, id)) continue;
        char n[N_MATTER_NAME_ZEICHEN + 1];
        n_kern_matter_name(k, id, n);
        snprintf(alle + strlen(alle), sizeof alle - strlen(alle), "%d=%s;", id, n);
    }
    // Genau diese vier: „Wartung fällig“ (7) und „Gefahr Heizung“ (10) sind keine Matter-Geräte mehr
    PRUEFE(!strcmp(alle, "1=Kaffeekessel;2=Dampfkessel;3=Bereit;4=Rocket;"));
    PRUEFE(!n_kern_matter_anlegen(k, 7) && !n_kern_matter_anlegen(k, 10));
    char n[N_MATTER_NAME_ZEICHEN + 1] = "x";
    n_kern_matter_name(k, 99, n);
    PRUEFE(n[0] == 0);
    // „Mühle“ liegt hinter dem Sammelpunkt und steht nicht im Vertrag: So bleibt jede ältere Nummer, wie sie ist
    PRUEFE(N_MATTER_MUEHLE == 12 && !n_kern_matter_anlegen(k, N_MATTER_MUEHLE));
    n_kern_matter_name(k, N_MATTER_MUEHLE, n);
    PRUEFE(!strcmp(n, "Mühle"));
    // Der Sammelpunkt liegt hinter allen möglichen Endpunkten des Vertrags
    PRUEFE(N_MATTER_SAMMELPUNKT == 11 && N_MATTER_SAMMELPUNKT > NV_MAX_ENDPUNKTE);
    n_kern_frei(k);
}

// NodeLabel fasst 32 Byte: gekürzt wird nur zwischen ganzen Zeichen
static void test_kuerzen(const char *vt)
{
    const char *alt = "\"Kaffeekessel\"";
    const char *neu = "\"Kaffeekessel hinten links xüüü\"";   // das „ü“ liegt auf Byte 32/33
    const char *p = strstr(vt, "\"matter\"");
    p = p ? strstr(p, alt) : NULL;
    PRUEFE(p != NULL);
    if (!p) return;
    char *kopie = calloc(strlen(vt) + 64, 1);
    memcpy(kopie, vt, (size_t)(p - vt));
    strcat(kopie, neu);
    strcat(kopie, p + strlen(alt));
    n_kern_t *k = kern(kopie);
    char n[N_MATTER_NAME_ZEICHEN + 1];
    n_kern_matter_name(k, 1, n);
    PRUEFE(N_MATTER_NAME_ZEICHEN == 32);
    PRUEFE(!strcmp(n, "Kaffeekessel hinten links xüü"));
    PRUEFE(strlen(n) == 31);
    n_kern_frei(k);
    free(kopie);
}

// Name schreiben: solange keine Steuerung gekoppelt ist oder noch keiner da ist. Was jemand in der Home-App vergeben hat,
// bleibt sonst über Neustarts stehen.
static void test_label(void)
{
    PRUEFE(n_kern_matter_name_schreiben("", 0));
    PRUEFE(n_kern_matter_name_schreiben("", 2));
    PRUEFE(n_kern_matter_name_schreiben("Alt", 0));
    PRUEFE(!n_kern_matter_name_schreiben("Meine Rocket", 1));
    PRUEFE(!n_kern_matter_name_schreiben("Rocket R58", 2));
}

static void test_uid(void)
{
    const uint8_t a[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF}, b[8] = {0x02};
    char x[33], y[33], z[33], w[33];
    n_kern_matter_uid(a, 1, x);
    n_kern_matter_uid(a, 10, y);
    n_kern_matter_uid(b, 1, z);
    n_kern_matter_uid(a, 1, w);
    PRUEFE(!strcmp(x, "R58-0123456789abcdef-1"));
    PRUEFE(strcmp(x, y) && strcmp(x, z) && !strcmp(x, w));
    PRUEFE(strlen(y) <= 32);
}

// Nachgebautes NVS für die Gerätekennung
typedef struct {
    int lage;                  // N_UID_*
    uint8_t wert[8];
    bool voll;                 // Schreiben oder Commit scheitert
    int geschrieben;
} nvs_t_;

static int uid_lesen(void *ctx, uint8_t geraet[8])
{
    const nvs_t_ *n = ctx;
    if (n->lage == N_UID_DA) memcpy(geraet, n->wert, 8);
    else memset(geraet, 0xEE, 8);      // Ein gescheitertes Lesen kann Reste hinterlassen
    return n->lage;
}

static bool uid_speichern(void *ctx, const uint8_t geraet[8])
{
    nvs_t_ *n = ctx;
    n->geschrieben++;
    if (n->voll) return false;
    memcpy(n->wert, geraet, 8);
    n->lage = N_UID_DA;
    return true;
}

static void test_geraetekennung(void)
{
    const uint8_t chip[6] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60}, chip2[6] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x61};
    uint8_t a[8], b[8], c[8];
    nvs_t_ n = {.lage = N_UID_FEHLT};
    n_uid_speicher_t sp = {&n, uid_lesen, uid_speichern};

    // Erster Start: erzeugt und gespeichert, der zweite liest sie
    PRUEFE(n_kern_matter_geraet(&sp, chip, a) == N_UID_NEU && n.geschrieben == 1);
    PRUEFE(n_kern_matter_geraet(&sp, chip, b) == N_UID_GELADEN && n.geschrieben == 1 && !memcmp(a, b, 8));
    PRUEFE(memcmp(a, chip, 6) && memcmp(a + 2, chip, 6));   // nicht die Seriennummer selbst
    PRUEFE(n_kern_matter_geraet(NULL, chip2, c) == N_UID_OHNE_SPEICHER && memcmp(a, c, 8));

    // Eine vorhandene Kennung bleibt, wie sie ist
    memset(n.wert, 0x5A, 8);
    PRUEFE(n_kern_matter_geraet(&sp, chip, b) == N_UID_GELADEN && !memcmp(b, n.wert, 8));

    // NVS voll: über Neustarts dieselbe Kennung, und dieselbe wird später gespeichert
    n = (nvs_t_){.lage = N_UID_FEHLT, .voll = true};
    PRUEFE(n_kern_matter_geraet(&sp, chip, b) == N_UID_NICHT_GESPEICHERT && !memcmp(a, b, 8));
    PRUEFE(n_kern_matter_geraet(&sp, chip, c) == N_UID_NICHT_GESPEICHERT && !memcmp(a, c, 8));
    n.voll = false;
    PRUEFE(n_kern_matter_geraet(&sp, chip, c) == N_UID_NEU && !memcmp(a, n.wert, 8));

    // Lesefehler: nichts überschreiben
    n = (nvs_t_){.lage = N_UID_UNLESBAR};
    PRUEFE(n_kern_matter_geraet(&sp, chip, b) == N_UID_OHNE_SPEICHER && n.geschrieben == 0 && !memcmp(a, b, 8));

    // NVS lässt sich gar nicht öffnen
    PRUEFE(n_kern_matter_geraet(NULL, chip, b) == N_UID_OHNE_SPEICHER && !memcmp(a, b, 8));
}

static void test_steuerungen(const char *vt)
{
    n_kern_t *k = kern(vt);
    static const struct {
        const char *label;
        int32_t vendor;
        const char *name;
    } faelle[] = {
        {"", 4937, "Apple Home"},              // 0x1349
        {"", 4996, "iCloud-Schlüsselbund"},    // 0x1384
        {"", 24582, "Google Home"},            // 0x6006
        {"", 4631, "Amazon Alexa"},            // 0x1217
        {"", 4362, "Samsung SmartThings"},     // 0x110A
        {"", 4939, "Home Assistant"},          // 0x134B
        {"Küche", 4937, "Küche"},
        {"", 0xFFF1, "Controller 8"},          // Test-Kennung, keine Firma
        {"", -1, "Controller 9"},
    };
    const int anzahl = (int)(sizeof faelle / sizeof faelle[0]);
    for (int ab = 0; ab < anzahl; ab += N_MAX_CONTROLLER) {
        n_controller_t c[N_MAX_CONTROLLER];
        int n = anzahl - ab < N_MAX_CONTROLLER ? anzahl - ab : N_MAX_CONTROLLER;
        for (int i = 0; i < n; i++) {
            memset(&c[i], 0, sizeof c[i]);
            c[i].fabric_index = (uint8_t)(ab + i + 1);
            snprintf(c[i].label, sizeof c[i].label, "%s", faelle[ab + i].label);
            c[i].vendor_id = faelle[ab + i].vendor;
            c[i].seit_ms = N_KEINE;
        }
        n_kern_matter_lage(k, c, n);
        n_json_t j;
        nj_init(&j, 1024);
        PRUEFE(n_kern_api(k, "GET", "/api/v1/matter", NULL, NULL, 0, "web", &j) == 200);
        cJSON *a = cJSON_Parse(j.p);
        nj_frei(&j);
        const cJSON *l = cJSON_GetObjectItemCaseSensitive(a, "controller");
        PRUEFE(cJSON_GetArraySize(l) == n);
        for (int i = 0; i < n; i++) {
            const cJSON *x = cJSON_GetArrayItem(l, i);
            const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "name"));
            const char *label = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "label"));
            PRUEFE(name && !strcmp(name, faelle[ab + i].name));
            PRUEFE(label && !strcmp(label, faelle[ab + i].label));   // das Label bleibt, wie es ist
        }
        cJSON_Delete(a);
    }
    n_kern_frei(k);
}

// GET /api/v1/matter: „Mühle“ nur, solange eine Steckdose eingerichtet ist
static void test_muehle(const char *vt)
{
    n_kern_t *k = kern(vt);
    static const struct {
        uint8_t stand;
        int da, wert;              // wert: -1 null
        const char *zustand;
    } faelle[] = {{0, 0, 0, ""}, {4, 1, -1, "aktiv"}, {2, 1, 1, "aktiv"}, {4, 1, 1, "aktiv"}, {1, 1, 0, "aktiv"}, {3, 1, -1, "wartet"}, {0, 0, 0, ""}};
    int vorher = -1;
    for (size_t i = 0; i < sizeof faelle / sizeof *faelle; i++) {
        n_kern_matter_muehle(k, faelle[i].stand);
        n_json_t j;
        nj_init(&j, 1024);
        PRUEFE(n_kern_api(k, "GET", "/api/v1/matter", NULL, NULL, 0, "web", &j) == 200);
        cJSON *a = cJSON_Parse(j.p);
        nj_frei(&j);
        const cJSON *l = cJSON_GetObjectItemCaseSensitive(a, "endpunkte"), *e = cJSON_GetArrayItem(l, cJSON_GetArraySize(l) - 1);
        const bool da = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(e, "id")) == N_MATTER_MUEHLE;
        PRUEFE(da == faelle[i].da);
        if (vorher < 0) vorher = cJSON_GetArraySize(l);
        PRUEFE(cJSON_GetArraySize(l) == vorher + faelle[i].da);
        if (da) {
            const cJSON *w = cJSON_GetObjectItemCaseSensitive(e, "matter_wert");
            PRUEFE(faelle[i].wert < 0 ? cJSON_IsNull(w) : cJSON_IsBool(w) && cJSON_IsTrue(w) == faelle[i].wert);
            PRUEFE(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "zustand")), faelle[i].zustand));
            PRUEFE(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "geraetetyp")), "0x010A"));
        }
        cJSON_Delete(a);
    }
    n_kern_frei(k);
}

int main(int argc, char **argv)
{
    char *vt;
    if (argc < 2 || !(vt = datei(argv[1]))) return 2;
    test_namen(vt);
    test_kuerzen(vt);
    test_label();
    test_uid();
    test_geraetekennung();
    test_steuerungen(vt);
    test_muehle(vt);
    printf("matter_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    free(vt);
    return fehler ? 1 : 0;
}
