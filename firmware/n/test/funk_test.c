// Host-Test: Stromsparen, Bluetooth und Verzug der Waage (n_funk.c), dazu die Regel funk.bluetooth über den Kern.
//   funk_test <protokoll.json>. Rückgabe 0 = alles gut.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_funk.h"
#include "n_intern.h"
#include "n_json.h"
#include "n_kern.h"

static int g_fehler, g_faelle;
#define PRUEFE(b)                                                     \
    do {                                                              \
        g_faelle++;                                                   \
        if (!(b)) {                                                   \
            g_fehler++;                                               \
            printf("  FEHLER %s:%d: %s\n", __FILE__, __LINE__, #b);   \
        }                                                             \
    } while (0)

static void dauerempfang(void)
{
    PRUEFE(!nfk_dauernd(&(nfk_lage_t){0}));                                   // beim Start: Bluetooth kommt erst noch
    PRUEFE(nfk_dauernd(&(nfk_lage_t){.bereit = true, .gekoppelt = true}));
    PRUEFE(nfk_dauernd(&(nfk_lage_t){.bereit = true}));
    PRUEFE(!nfk_dauernd(&(nfk_lage_t){.bereit = true, .bt_an = true}));
    PRUEFE(!nfk_dauernd(&(nfk_lage_t){.bereit = true, .gekoppelt = true, .ruhe = true}));
}

static void bluetooth(void)
{
    // bei Bedarf: gekoppelt beendet es Matter selbst, ungekoppelt bleibt es für die Kopplung an
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .bt_an = true}) == NFK_NICHTS);
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .gekoppelt = true}) == NFK_NICHTS);
    // aus
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .bt_an = true, .bt_soll_aus = true}) == NFK_BT_AUS);
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .bt_an = true, .bt_soll_aus = true, .koppelt = true}) == NFK_NICHTS);
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .bt_an = true, .bt_soll_aus = true, .fremd = true}) == NFK_NICHTS);
    PRUEFE(nfk_tat(&(nfk_lage_t){.bt_an = true, .bt_soll_aus = true}) == NFK_NICHTS);
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .bt_soll_aus = true, .selbst_aus = true}) == NFK_NICHTS);
    // wieder bei Bedarf: nur ungekoppelt neu starten, und nie in einer Schleife, wenn Bluetooth von selbst nicht hochkommt
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .selbst_aus = true}) == NFK_NEUSTART);
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .selbst_aus = true, .gekoppelt = true}) == NFK_NICHTS);
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true, .selbst_aus = true, .fremd = true}) == NFK_NICHTS);
    PRUEFE(nfk_tat(&(nfk_lage_t){.bereit = true}) == NFK_NICHTS);
}

static void verzug(void)
{
    nfk_verzug_t v;
    int p = -1, h = -1;
    nfk_verzug_neu(&v);
    PRUEFE(!nfk_verzug(&v, &p, &h));
    // 100 Werte im Abstand von 100 ms: 90 sofort, 9 mit 100 ms, einer mit 700 ms Verzug
    for (int i = 0; i < 100; i++) nfk_verzug_wert(&v, 5000000 + i * 100 + (i == 50 ? 700 : i % 11 == 10 ? 100 : 0), 7, 4294967000u + (uint32_t)i * 100u);
    PRUEFE(v.n == 100);
    PRUEFE(nfk_verzug(&v, &p, &h));
    PRUEFE(h == 700);
    PRUEFE(p >= 100 && p <= 100 + NFK_FACH_MS);
    PRUEFE(v.pause_ms == 800);
    // Der erste Wert ist selbst verspätet: Bezug ist trotzdem der schnellste
    nfk_verzug_neu(&v);
    for (int i = 0; i < 40; i++) nfk_verzug_wert(&v, 1000 + i * 100 + (i ? 0 : 300), 7, (uint32_t)i * 100u);
    PRUEFE(nfk_verzug(&v, &p, &h) && h == 300 && p <= NFK_FACH_MS);
    // Neustart der Waage: von vorn
    nfk_verzug_wert(&v, 9000, 8, 5);
    PRUEFE(v.n == 1 && v.pause_ms == 0);
    // Weit außerhalb der Fächer bricht nichts
    nfk_verzug_neu(&v);
    for (int i = 0; i < 40; i++) nfk_verzug_wert(&v, 100000 + i * 100 + (i == 9 ? 90000 : 0) - (i == 12 ? 50000 : 0), 7, (uint32_t)i * 100u);
    PRUEFE(nfk_verzug(&v, &p, &h) && h == 140000 && p <= h);
}

static char *datei(const char *pfad)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f);
    char *t = calloc(1, (size_t)n + 1);
    if (t && fread(t, 1, (size_t)n, f) != (size_t)n) t[0] = 0;
    fclose(f);
    return t;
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

static int8_t g_bt, g_dauernd;
static void system_info(void *ctx, n_system_info_t *i)
{
    (void)ctx;
    i->bluetooth = g_bt;
    i->wlan_dauernd = g_dauernd;
}

// Entdeckung im QR-Code: 8 Bit ab Bit 37 (Version 3, Hersteller 16, Produkt 16, Ablauf 2), je 5 Zeichen Base38 tragen 24 Bit
static int entdeckung(n_kern_t *k)
{
    static const char Z[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-.";
    int st;
    cJSON *d = api(k, "GET", "/api/v1/matter", NULL, &st);
    const cJSON *q = cJSON_GetObjectItem(cJSON_GetObjectItem(d, "kopplung"), "qr");
    int aus = -1;
    if (cJSON_IsString(q) && strlen(q->valuestring) >= 13) {
        uint64_t bits = 0;
        for (int b = 0; b < 2; b++) {
            uint32_t w = 0;
            for (int i = 4; i >= 0; i--) w = w * 38 + (uint32_t)(strchr(Z, q->valuestring[3 + b * 5 + i]) - Z);
            bits |= (uint64_t)w << (24 * b);
        }
        aus = (int)(bits >> 37 & 0xff);
    }
    cJSON_Delete(d);
    return aus;
}

static cJSON *n_von(n_kern_t *k, cJSON **d)
{
    int st;
    *d = api(k, "GET", "/api/v1/system", NULL, &st);
    return cJSON_GetObjectItem(*d, "n");
}

static void kern(const char *pfad)
{
    char *v = datei(pfad), f[200] = "";
    n_plattform_t pf = {.system_info = system_info};
    n_kern_t *k = v ? n_kern_neu(v, strlen(v), "3", &pf, 1000, f, sizeof f) : NULL;
    PRUEFE(k != NULL);
    if (!k) return;
    n_kern_matter_kopplungsdaten(k, 3840, 20202021);
    int st;
    PRUEFE(!n_kern_bluetooth_aus(k));                                         // ab Werk: bei Bedarf
    PRUEFE(entdeckung(k) == 2);
    cJSON_Delete(api(k, "PUT", "/api/v1/regeln", "{\"funk.bluetooth\":\"aus\"}", &st));
    PRUEFE(st == 200 && n_kern_bluetooth_aus(k));
    PRUEFE(entdeckung(k) == 4);                                               // gekoppelt wird dann nur im WLAN
    cJSON_Delete(api(k, "PUT", "/api/v1/regeln", "{\"funk.bluetooth\":\"vielleicht\"}", &st));
    PRUEFE(st >= 400 && n_kern_bluetooth_aus(k));

    cJSON *d, *n = n_von(k, &d);
    PRUEFE(cJSON_IsFalse(cJSON_GetObjectItem(n, "bluetooth")));
    PRUEFE(cJSON_IsFalse(cJSON_GetObjectItem(cJSON_GetObjectItem(n, "wlan"), "dauernd")));
    cJSON_Delete(d);
    g_bt = g_dauernd = 1;
    n = n_von(k, &d);
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItem(n, "bluetooth")));
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(n, "wlan"), "dauernd")));
    cJSON_Delete(d);
    g_bt = -1;
    n = n_von(k, &d);
    PRUEFE(cJSON_IsNull(cJSON_GetObjectItem(n, "bluetooth")));
    cJSON_Delete(d);

    k->wert[RP_W_BEZUG_LAEUFT] = (n_wert_t){.art = NW_BOOL, .b = true};           // Originalsoftware: Bezug läuft
    PRUEFE(!n_kern_neustart_leise(k, "x"));
    k->wert[RP_W_BEZUG_LAEUFT].b = false;
    PRUEFE(!n_kern_neustart_angefordert(k));
    PRUEFE(n_kern_neustart_leise(k, "Bluetooth wieder bei Bedarf, der ESP startet neu"));
    PRUEFE(n_kern_neustart_angefordert(k));
    n_kern_frei(k);
    free(v);
}

int main(int argc, char **argv)
{
    dauerempfang();
    bluetooth();
    verzug();
    if (argc > 1) kern(argv[1]);
    else g_fehler++;
    printf("Funk: %d Fälle, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
