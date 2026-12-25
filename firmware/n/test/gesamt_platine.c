// Gesamttest der neuen Verdrahtung: alle Teile laufen zusammen, Byte für Byte über beide Leitungen.
//
//   Display (gesamt_anzeige.h, echter Satz) ─ CN5 ─ Mainboard (echter Regelkern am Kessel- und Wassermodell) ─ CN4 ─ ESP (n_kern)
//
// Bedient wird nur wie im Leben: Tasten, die auf der gezeigten Seite wirklich da sind, der Bezugshebel, REST und Matter.
// In jedem Takt (10 ms) laufen die festen Regeln aus gesamt_regeln.h mit.
//
// Aufruf: gesamt_platine <protokoll.json> <Displaysatz> <Teil> [Saat] [Stunden]
//   tag       ein ganzer Tag: Aufheizen, Bezüge, Sollwerte, ECO, Standby, Uhr, Zeitumstellung, Matter
//   fehler    jeder Fehler, der auf der Platine möglich ist
//   leitung   Ausfälle von ESP und Display, einzeln und zugleich, Unsinn, Dauerlast
//   zufall    beliebiges Bedienen und Stören mit fester Saat. Jeder Fund nennt Saat und Zeit
//   gegen     Gegenproben: Wächter ausgebaut, die Regeln müssen es merken
// Rückgabe 0 = alles gut.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "gesamt_anzeige.h"
#include "gesamt_regeln.h"
#include "gesamt_regler.h"
#include "leitung_nachbau.h"
#include "gesamt_chip.h"
#include "n_anzeige.h"
#include "n_api_flash.h"
#include "n_intern.h"

static int g_fehler, g_faelle;
static const char *g_wo = "";
static uint64_t g_saat;
static bool g_gegenprobe;        // Verstöße nur zählen
static char g_gegen_text[2000];  // … und ihre Texte sammeln
static uint8_t g_gegen_aus;      // eingebauter Fehler: diese Ausgänge sehen die Regeln zusätzlich
static int8_t g_gegen_dampf;     // eingebauter Fehler: Dampfkessel sehen die Regeln aus (−1) oder an (1), 0 = wie er ist
static uint16_t g_gegen_seite;   // eingebauter Fehler: diese Seite sehen die Regeln, 0 = die wahre

// ------------------------------------------------------------------ Vorgeschichte für jeden Fund
#define VOR_MAX 24
static char g_vor[VOR_MAX][140];
static int g_vor_n;
static void notiz(const char *f, ...) __attribute__((format(printf, 1, 2)));
static void notiz(const char *f, ...)
{
    char *z = g_vor[g_vor_n++ % VOR_MAX];
    const int n = snprintf(z, sizeof g_vor[0], "%9.2f s  ", g_mono / 1000.0);
    va_list a;
    va_start(a, f);
    vsnprintf(z + n, sizeof g_vor[0] - (size_t)n, f, a);
    va_end(a);
}
static void vorgeschichte(void)
{
    for (int i = g_vor_n > VOR_MAX ? g_vor_n - VOR_MAX : 0; i < g_vor_n; i++) printf("      %s\n", g_vor[i % VOR_MAX]);
}
static void lage_drucken(void)
{
    printf("      Zustand %d, Fehler %08X, aktiv %08X, Ausgänge %02X, Kaffee %.1f, Dampf %.1f °C, Pegel %.2f l, Sonde %d, Hebel %d, Seite %d\n",
           L.zustand, (unsigned)L.verriegelt, (unsigned)L.aktiv, L.aus, L.fuehler[0], L.fuehler[1], L.pegel, L.sonde, L.hebel, DA.seite);
}

static void verstoss(const char *text, double a, double b)
{
    if (!g_verstoesse++) snprintf(g_verstoss, sizeof g_verstoss, "%s: %g, %g", text, a, b);
    if (g_gegenprobe) {
        if (!strstr(g_gegen_text, text) && strlen(g_gegen_text) + strlen(text) + 4 < sizeof g_gegen_text)
            strcat(strcat(g_gegen_text, text), " | ");
        return;
    }
    g_fehler++;
    static char gesehen[40][100];
    static int n;
    for (int i = 0; i < n; i++)
        if (!strncmp(gesehen[i], text, sizeof gesehen[0] - 1)) return;   // jede Regel einmal ausführlich
    if (n < 40) snprintf(gesehen[n++], sizeof gesehen[0], "%s", text);
    printf("  REGEL VERLETZT, %s, t = %.2f s, Saat %llu: %s: %g, %g\n", g_wo, g_mono / 1000.0, (unsigned long long)g_saat, text, a, b);
    lage_drucken();
    vorgeschichte();
}

#define PRUEFE(b, ...)                                                                                   \
    do {                                                                                                 \
        g_faelle++;                                                                                      \
        if (!(b)) {                                                                                      \
            g_fehler++;                                                                                  \
            printf("  FEHLER Zeile %d, %s, t = %.1f s: ", __LINE__, g_wo, g_mono / 1000.0);               \
            printf(__VA_ARGS__);                                                                         \
            printf("\n");                                                                                \
            lage_drucken();                                                                              \
        }                                                                                                \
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

// ------------------------------------------------------------------ ESP
static char *g_vertrag, *g_gespeichert;
static bool g_esp_da;
static int64_t g_esp_ab = -1;            // Start fertig zu dieser Zeit, -1 = kein Start geplant
static bool g_esp_absturz;               // der nächste Start folgt auf einen Absturz
static int64_t g_echt;                   // wahre Uhrzeit. g_wand ist die Uhr des ESP
static int64_t g_ntp_ab = -1;            // dann stellt der ESP seine Uhr
static st_t g_zum_kern, g_zum_esp;       // CN4, je Richtung
static uint8_t g_rohr[1 << 16];          // Bytes des ESP, die noch auf der Leitung sind (115 je Takt)
static uint32_t g_rohr_s, g_rohr_l;
static int64_t g_cn4_heil = -1;          // seit wann ESP und Leitung in Ordnung sind
static uint32_t g_cn4_abgewiesen;        // Bytes, die im vollen Rohr keinen Platz fanden

static void speichern(void *ctx, const char *json)
{
    (void)ctx;
    free(g_gespeichert);
    g_gespeichert = strdup(json);
}

static uint32_t g_rocket_n;              // Rahmen von Rockets Software seit dem Start (Fehler 103)
static bool g_update;                    // Teil „update“: Der ESP hat ein Abbild zum Aufspielen
static bool g_chip;                      // die Platine ist im Lader, statt des Kerns läuft gesamt_chip.c
static uint16_t g_prog_version;          // was der Lader zuletzt geschrieben hat, 0 = Stand ab Werk
static uint32_t g_prog_crc;
static int g_mb_schief;                  // jeden so vielten Takt steht die Uhr der Platine (Fehler 106), 0 = nie
static void system_info(void *ctx, n_system_info_t *i)
{
    (void)ctx;
    i->platine_rahmen_original = g_rocket_n;
}

static nanz_kern_t *g_anz;               // Seiten des ESP am Display, wie leitung.c an CN4

static void esp_starten(bool absturz)    // wie main.cpp: Kern, Einstellungen, Boot-Schutz, dann die Leitung
{
    if (g_anz) nanz_kern_frei(g_anz);
    g_anz = NULL;
    if (K) n_kern_frei(K);
    b_neu(true);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = weg_original();
    pf.einstellungen_speichern = speichern;
    pf.system_info = system_info;
    char f[200] = "";
    K = n_kern_neu(g_vertrag, strlen(g_vertrag), "3", &pf, g_wand, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        exit(2);
    }
    if (g_gespeichert) {
        char *s = strdup(g_gespeichert);
        n_kern_einstellungen_laden(K, s);
        free(s);
    }
    n_kern_bootschutz_start(K, g_wand, absturz, absturz ? "Absturz" : "Einschalten");
    b_platine_wahl();
    g_anz = nanz_kern_neu(K, &R);
    g_esp_da = true;
    if (g_update) {   // wie main.cpp: Abbild in der Firmware, Lader an CN4
        static n_flash_t fl;
        const char *grund = "";
        size_t n;
        const uint8_t *d = gchip_abbild(&n);
        memset(&fl, 0, sizeof fl);
        fl.lader = &C4.lader;
        if (!nla_abbild_pruefen(d, n, &fl.eingebaut, &grund)) printf("Abbild: %s\n", grund);
        n_flash_anbinden(K, &fl);
    }
}

static void esp_aus(void)
{
    g_esp_da = false;
    g_esp_ab = -1;
    g_raus_n = 0;
}
// Neustart: der ESP ist in dauer_ms wieder da. Nach Strom weg kennt er die Uhrzeit erst ntp_ms später wieder
static void esp_neu(int dauer_ms, bool absturz, int ntp_ms)
{
    esp_aus();
    g_esp_ab = g_mono + dauer_ms;
    g_esp_absturz = absturz;
    g_ntp_ab = ntp_ms ? g_esp_ab + ntp_ms : -1;
}

// ------------------------------------------------------------------ Mainboard
static bool g_mb_da;
static int64_t g_mb_ab = -1;             // Start zu dieser Zeit
static uint8_t g_mb_ursache;
static long g_mb_starts;

static void mb_starten(uint8_t ursache)
{
    regler_starten(ursache);
    if (g_update) regler_programm(g_prog_version, g_prog_crc);
    regeln_neu();
    g_mb_da = true;
    g_mb_ab = -1;
    g_mb_starts++;
}
static void mb_aus(void)
{
    g_mb_da = false;
    g_mb_ab = -1;
}
static void mb_neu(int dauer_ms, uint8_t ursache)
{
    mb_aus();
    g_mb_ab = g_mono + dauer_ms;
    g_mb_ursache = ursache;
}

// ------------------------------------------------------------------ Ein Takt der ganzen Anlage
static bool st_heil(const st_t *s) { return !s->ab && !(s->bit | s->fehlt | s->doppelt | s->muell | s->riss); }

static void netz_aus(void);
static void chip_raus(const uint8_t *d, size_t n)
{
    static uint8_t c[2048];
    if (g_esp_da) {
        n = st_durch(&g_zum_esp, d, n, c, sizeof c);
        zur_n(c, n);
    }
}

static void takt(void)
{
    static uint8_t b[1024], c[2048];
    g_mono += 10;
    g_echt += 10;
    g_wand += 10;
    // ESP
    if (!g_esp_da && g_esp_ab >= 0 && g_mono >= g_esp_ab) {
        g_esp_ab = -1;
        if (g_ntp_ab >= 0) g_wand = 1000;    // Uhr beginnt 1970
        esp_starten(g_esp_absturz);
    }
    if (g_esp_da && g_ntp_ab >= 0 && g_mono >= g_ntp_ab) {
        g_ntp_ab = -1;
        const int64_t alt = g_wand;
        g_wand = g_echt - g_echt % 10;
        n_kern_zeitsprung(K, alt, g_wand);
    }
    // ESP → Mainboard, 115200 Baud
    if (g_raus_n) {
        const size_t n = st_durch(&g_zum_kern, g_raus, g_raus_n, c, sizeof c);
        for (size_t i = 0; i < n; i++) {
            if (g_rohr_s - g_rohr_l < sizeof g_rohr) g_rohr[g_rohr_s++ % sizeof g_rohr] = c[i];
            else g_cn4_abgewiesen++;
        }
        g_raus_n = 0;
    }
    size_t n = 0;
    while (n < 115 && g_rohr_l != g_rohr_s) b[n++] = g_rohr[g_rohr_l++ % sizeof g_rohr];
    // Mainboard samt Display (Haken)
    if (!g_mb_da && g_mb_ab >= 0 && g_mono >= g_mb_ab) mb_starten(g_mb_ursache);
    if (g_chip) gchip_rein(b, n);
    static uint32_t schief;
    const bool steht = g_mb_schief && !(++schief % (uint32_t)g_mb_schief);
    if (g_mb_da && steht) {
        regler_rein(b, n);
    } else if (g_mb_da) {
        regler_rein(b, n);
        n = regler_takt(b, sizeof b);
        regler_lage(&L);
        if (g_esp_da) {
            n = st_durch(&g_zum_esp, b, n, c, sizeof c);
            zur_n(c, n);
        }
    } else {
        regler_stromlos();
        regler_lage(&L);
        da_ohne_kern();
        if (g_chip) {
            const gchip_lage_t s = gchip_takt(g_mono, chip_raus);
            if (s == GCHIP_AUS && g_esp_da) netz_aus();   // Strom weg mitten im Flash
            if (s == GCHIP_PROGRAMM) {
                g_chip = false;
                g_prog_version = gchip_version();
                g_prog_crc = gchip_crc();
                mb_neu(60, 4);   // Übergabe des Laders: wie nach einem Befehl (LIESMICH „HAL“ Punkt 6)
            }
        }
    }
    if (g_esp_da) {
        b_schritt();
        nanz_kern_takt(g_anz, g_mono);
    }
    // Seit wann sind die Leitungen in Ordnung?
    // Auch ein Display, das falsche Seiten und Tasten meldet (DA.luegt), ist gestört: Was es zeigt, kann der Kern nicht wissen
    if (!g_mb_da || !DA.strom || DA.luegt || !st_heil(&DA.rein) || !st_heil(&DA.raus)) G.anz_heil_ms = -1;
    else if (G.anz_heil_ms < 0) G.anz_heil_ms = g_mono;
    if (!g_mb_da || !g_esp_da || !st_heil(&g_zum_kern) || !st_heil(&g_zum_esp)) g_cn4_heil = -1;
    else if (g_cn4_heil < 0) g_cn4_heil = g_mono;
    if (g_mb_da && !steht) {
        static int64_t anleitung_ms = -1000000;
        if (g_esp_da && K && K->l.reinigung_an) anleitung_ms = g_mono;
        g_anleitung = g_mono - anleitung_ms < 70000;
        L.aus |= g_gegen_aus;
        const uint16_t wahr = DA.seite;
        const bool dampf = L.dampf_an;
        if (g_gegen_seite) DA.seite = g_gegen_seite;
        if (g_gegen_dampf) L.dampf_an = g_gegen_dampf > 0;
        regeln_takt(g_mono);
        DA.seite = wahr;
        L.dampf_an = dampf;
        // Befehl NEUSTART: Watchdog läuft aus, der Merker im RAM macht daraus Ursache 4 (LIESMICH „HAL“ Punkt 6). Läuft er ohne
        // Merker aus, ist es Ursache 3
        if (L.neustart == 1) mb_neu(60, 4);
        if (L.neustart == 2) {   // BOOTLOADER: Lasten aus, der Lader übernimmt (LIESMICH „Neustart in den Lader“)
            mb_aus();
            g_chip = true;
            gchip_einstieg(g_mono);
        }
    }
}

static void laufen(int64_t ms)
{
    for (const int64_t ende = g_mono + ms; g_mono < ende;) takt();
}
#define BIS(bed, sek)                                                                                       \
    ({                                                                                                      \
        const int64_t ende_ = g_mono + (int64_t)((sek) * 1000);                                             \
        while (!(bed) && g_mono < ende_) laufen(10);                                                        \
        (bed);                                                                                              \
    })

// ------------------------------------------------------------------ Bedienen
static int rest(const char *methode, const char *pfad, const char *koerper, char *aus, size_t max)
{
    n_json_t j;
    nj_init(&j, 1024);
    const int s = n_kern_api(K, methode, pfad, NULL, koerper, koerper ? strlen(koerper) : 0, "web", &j);
    if (aus) snprintf(aus, max, "%s", j.p ? j.p : "");
    nj_frei(&j);
    return s;
}
static cJSON *rest_json(const char *pfad)
{
    n_json_t j;
    nj_init(&j, 1024);
    const int s = n_kern_api(K, "GET", pfad, NULL, NULL, 0, "web", &j);
    cJSON *o = s == 200 && j.p ? cJSON_Parse(j.p) : NULL;
    nj_frei(&j);
    return o;
}
// Auftrag an das Mainboard über REST und auf seine Antwort warten. Rückgabe: rr_ergebnis_t, -1 = keine Antwort, sonst -HTTP
static int auftrag(const char *methode, const char *pfad, const char *koerper)
{
    char t[600];
    const int s = rest(methode, pfad, koerper, t, sizeof t);
    if (s != 202) return -s;
    cJSON *o = cJSON_Parse(t);
    const cJSON *nr = o ? cJSON_GetObjectItemCaseSensitive(o, "job") : NULL;
    const uint32_t id = nr ? (uint32_t)nr->valuedouble : 0;
    cJSON_Delete(o);
    if (!id) return -1;
    const nrg_job_t *j = NULL;
    for (int i = 0; i < 400; i++) {
        laufen(10);
        j = n_regel_job(&R, id);
        if (!j || j->stand == NRG_J_FERTIG) break;
    }
    return j && j->stand == NRG_J_FERTIG ? (int)j->ergebnis : -1;
}
static int befehl_web(const char *name)
{
    char t[80];
    snprintf(t, sizeof t, "{\"befehl\":\"%s\"}", name);
    return auftrag("POST", "/api/v1/regel/befehl", t);
}
static int absicht(const char *art, const char *wert)
{
    char t[120];
    if (wert) snprintf(t, sizeof t, "{\"art\":\"%s\",\"wert\":%s}", art, wert);
    else snprintf(t, sizeof t, "{\"art\":\"%s\"}", art);
    return rest("POST", "/api/v1/absicht", t, NULL, 0);
}

static bool tippen(uint16_t code)        // Taste auf der gezeigten Seite und die Reaktion abwarten (0,3 s, anz_test.c)
{
    const int s = DA.seite;
    const bool da = da_taste(code);
    if (da) G.taste_ms = g_mono, getippt(s, code);
    notiz("Taste %d auf Seite %d%s", code, s, da ? "" : " gibt es dort nicht");
    laufen(300);
    return da;
}
static bool wischen(uint16_t seite)      // Feld, mit dem das Display selbst blättert
{
    const int s = DA.seite;
    const bool da = da_blaettern(seite);
    if (da) G.taste_ms = g_mono;
    notiz("Feld nach %d auf Seite %d%s", seite, s, da ? "" : " gibt es dort nicht");
    laufen(300);
    return da;
}
static void hebel(bool oben)
{
    regler_hebel(oben);
    notiz("Hebel %s", oben ? "oben" : "unten");
}

// Zahl aus dem Zustand der Maschine in der API, NAN = null
static double api_wert(const char *gruppe, const char *name)
{
    cJSON *o = rest_json("/api/v1/regel");
    const cJSON *g = o && gruppe ? cJSON_GetObjectItemCaseSensitive(o, gruppe) : o;
    const cJSON *w = g ? cJSON_GetObjectItemCaseSensitive(g, name) : NULL;
    const double z = cJSON_IsNumber(w) ? w->valuedouble : cJSON_IsBool(w) ? cJSON_IsTrue(w) : NAN;
    cJSON_Delete(o);
    return z;
}

// ------------------------------------------------------------------ Anlage einschalten
static bool g_werk;
static void anlage_neu(double t_kaffee, double t_dampf)
{
    free(g_gespeichert);
    g_gespeichert = NULL;
    memset(&g_zum_kern, 0, sizeof g_zum_kern);
    memset(&g_zum_esp, 0, sizeof g_zum_esp);
    memset(&DA.rein, 0, sizeof DA.rein);
    memset(&DA.raus, 0, sizeof DA.raus);
    memset(&G, 0, sizeof G);
    G.anz_heil_ms = -1;
    G.taste_ms = g_mono - 100000;
    Q.fuell = Q.fuell_heiss = Q.fuell_zugabe = 0;
    Q.voll_heiss = false;
    Q.heiss_grenze = 1550;
    Q.wd = 0;
    g_mb_schief = 0;
    g_rocket_n = 0;
    g_rohr_s = g_rohr_l = 0;
    g_vor_n = 0;
    regler_neu(t_kaffee, t_dampf);
    if (g_werk) regler_werkszustand();   // EEPROM leer, wie nach dem ersten Aufspielen
    DA.esp_vps = true;   // der ESP beschreibt seine Seiten durch den Kern (RR_ANZ_SCHREIBEN)
    regler_haken(da_takt);
    mb_starten(1);
    da_einschalten();
    g_ntp_ab = -1;
    g_wand = g_echt - g_echt % 10;
    esp_starten(false);
}

#include "gesamt_tag.h"
#include "gesamt_leitung.h"
#include "gesamt_fehler.h"
#include "gesamt_start.h"
#include "gesamt_kalender.h"
#include "gesamt_zufall.h"
#include "gesamt_update.h"
#include "gesamt_wasser.h"
#include "gesamt_wartung.h"

static void abdeckung(void)
{
    printf("  %.1f h, davon Betrieb %.1f h; geheizt Kaffee %.0f s, Dampf %.0f s; %d Bezüge, %d Füllungen; %ld Starts des Mainboards; "
           "Seiten geprüft %ld-mal, Werte %ld-mal\n",
           Q.t / 360000.0, Q.takte_betrieb / 360000.0, Q.takte_heizen[0] / 100.0, Q.takte_heizen[1] / 100.0, Q.bezuege, Q.fuellungen,
           g_mb_starts, Q.seiten_geprueft, Q.werte_geprueft);
    printf("  Seiten gezeigt:");
    for (int i = 0; i < DA_SEITEN; i++)
        if (Q.seiten[i]) printf(" %d", i);
    printf("\n  Fehler gesehen:");
    for (int i = 1; i < RR_F_ANZAHL; i++)
        if (Q.fehler[i]) printf(" F%02d×%d", i, Q.fehler[i]);
    printf("\n");
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "Aufruf: gesamt_platine <protokoll.json> <Displaysatz> <tag|fehler|leitung|start|kalender|zufall|gegen|update|wasser|wartung> [Saat] [Stunden]\n");
        return 2;
    }
    g_vertrag = datei(argv[1]);
    if (!g_vertrag || !da_satz_laden(argv[2])) {
        fprintf(stderr, "Protokoll oder Displaysatz nicht lesbar\n");
        return 2;
    }
    const char *teil = argv[3];
    g_saat = argc > 4 ? strtoull(argv[4], NULL, 10) : 1;
    z_saat(g_saat);
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);   // wie main.cpp
    tzset();
    g_cn4 = true;
    g_echt = 1796805720000LL;
    g_wo = teil;
    if (!strcmp(teil, "tag")) teil_tag();
    else if (!strcmp(teil, "leitung")) teil_leitung();
    else if (!strcmp(teil, "fehler")) teil_fehler();
    else if (!strcmp(teil, "start")) teil_start();
    else if (!strcmp(teil, "kalender")) teil_kalender();
    else if (!strcmp(teil, "zufall")) teil_zufall(argc > 5 ? atof(argv[5]) : 1);
    else if (!strcmp(teil, "gegen")) teil_gegen();
    else if (!strcmp(teil, "update")) teil_update();
    else if (!strcmp(teil, "wasser")) teil_wasser();
    else if (!strcmp(teil, "wartung")) teil_wartung(), teil_vorbruehen();
    else {
        fprintf(stderr, "Teil „%s“ gibt es nicht\n", teil);
        return 2;
    }
    abdeckung();
    printf("%s %s: %d Prüfungen, %d Fehler\n", g_fehler ? "FEHLER" : "ok", teil, g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
