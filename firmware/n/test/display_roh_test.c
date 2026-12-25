// Durchreichen ans große Display (n_display_roh.c): echte Leitung (n_regel.c) gegen eine nachgebaute Hauptplatine, die jede Nachricht
// quittiert und mit einem Byte je Nachricht antwortet. Die echte Hauptplatine mit nachgebautem T5 prüft firmware/original/test/roh_test.c.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_display_roh.h"
#include "n_intern.h"
#include "n_kern.h"
#include "n_regel.h"

static int g_ok, g_schlecht;
#define PRUEFE(b, ...)                                                              \
    do {                                                                            \
        if (b) g_ok++;                                                              \
        else g_schlecht++, printf("FEHLER Zeile %d: ", __LINE__), printf(__VA_ARGS__), printf("\n"); \
    } while (0)

static n_kern_t *K;
static n_regel_t R;
static ndp_t *D;
static rr_empfang_t g_emp;
static rr_status_t g_st;
static int64_t T = 1000;
static uint16_t g_fw = 0x0108;
static uint8_t g_ergebnis;         // Antwort auf RR_ANZ_ROH
static int g_verliere = -1;        // diese Nachricht (von null) bleibt ohne Quittung
static bool g_stumm;
static uint8_t g_am_display[70000];
static size_t g_n;
static int g_nachrichten, g_leer, g_offen_max, g_geweckt;
static struct { int64_t ms; uint8_t folge, ergebnis; } g_q[16];
static int g_q_n;

static void zurueck(uint8_t typ, uint8_t folge, const uint8_t *p, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    n_regel_rein(&R, b, rr_rahmen_bauen(typ, folge, p, n, b), T);
}

static void senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (g_stumm) return;
    for (size_t i = 0; i < n; i++) {
        if (!rr_empfang_byte(&g_emp, d[i])) continue;
        if (g_emp.typ == RR_ANZ_ROH) {
            if (!g_emp.nutz_n) g_leer++;
            else {
                memcpy(&g_am_display[g_n], g_emp.nutz, g_emp.nutz_n);
                g_n += g_emp.nutz_n;
                if (g_nachrichten++ == g_verliere) continue;
            }
            g_q[g_q_n].ms = T + 25;
            g_q[g_q_n].folge = g_emp.folge;
            g_q[g_q_n++].ergebnis = g_ergebnis;
            if (g_q_n > g_offen_max) g_offen_max = g_q_n;
        }
    }
}

static void warte(int ms)
{
    for (int i = 0; i < ms; i += 5, T += 5) {
        static uint8_t f;
        if (!g_stumm && T % 200 == 0) {
            uint8_t p[RR_NUTZ_MAX];
            rr_hallo_antwort_t h = {.fw_version = g_fw, .protokoll = RR_VERSION, .geraet = RR_G_ORIGINALPLATINE};
            if (!R.hallo_da) zurueck(RR_HALLO_ANTWORT, ++f, p, rr_pack_hallo_antwort(&h, p));
            g_st.laufzeit_ms = (uint32_t)T;
            zurueck(RR_STATUS, ++f, p, rr_pack_status(&g_st, p));
        }
        while (g_q_n && g_q[0].ms <= T) {
            uint8_t p[8], b = 0x4F;
            rr_antwort_t a = {.auf_typ = RR_ANZ_ROH, .auf_folge = g_q[0].folge, .ergebnis = g_q[0].ergebnis};
            memmove(&g_q[0], &g_q[1], (size_t)--g_q_n * sizeof *g_q);
            zurueck(RR_ANTWORT, ++f, p, rr_pack_antwort(&a, p));
            if (a.ergebnis == RR_OK) zurueck(RR_ANZ_ROH_ANTWORT, ++f, &b, 1);
        }
        n_regel_schritt(&R, T);
    }
}

static void wecken(void *ctx) { ++*(int *)ctx; }

// Eine Portion wie main/anzeige_roh.c. Rückgabe: alles hinausgegangen
static bool portion(const uint8_t *b, size_t n, uint8_t *rein, size_t max, int fenster)
{
    g_n = 0, g_nachrichten = g_offen_max = 0;
    if (ndp_portion(D, rein, max, fenster) != NDP_OK) return false;
    for (size_t i = 0; i < n;) {
        const size_t l = n - i < RR_ANZ_ROH_MAX ? n - i : RR_ANZ_ROH_MAX;
        int versuche = 0;
        while (!ndp_senden(D, b + i, l)) {
            if (ndp_lage(D) != NDP_OK || ++versuche > 200) return false;
            warte(5);
        }
        i += l;
    }
    for (int i = 0; i < 200 && !ndp_fertig(D); i++) warte(5);
    return true;
}

int main(int argc, char **argv)
{
    static char vertrag[1 << 20];
    static uint8_t block[36700], rein[4096];
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!f || !fread(vertrag, 1, sizeof vertrag - 1, f)) return 2;
    fclose(f);
    for (size_t i = 0; i < sizeof block; i++) block[i] = (uint8_t)(i * 31 + (i >> 8));

    n_regel_init(&R, senden, NULL, 0x0100, 250);
    rr_empfang_init(&g_emp);
    n_plattform_t pf = {.sendeweg = n_kern_regel_sendeweg(&R)};
    char grund[200] = "";
    K = n_kern_neu(vertrag, strlen(vertrag), "3", &pf, 0, grund, sizeof grund);
    if (!K) return 2;
    n_kern_regel_anbinden(K, &R);
    R.geraet_vorgabe = RR_G_ORIGINALPLATINE;
    D = ndp_neu(K, &R);
    PRUEFE(D && K->display_roh == D && !ndp_laeuft(D) && !ndp_laeuft(NULL), "Anlegen");
    PRUEFE(ndp_portion(D, rein, sizeof rein, 1) == NDP_KEINE_VERBINDUNG, "ohne Verbindung");
    g_st.zustand = RR_Z_BEREIT;
    g_st.flags = RR_FL_VERBINDUNG;
    warte(3000);
    PRUEFE(ndp_portion(D, rein, sizeof rein, 1) == NDP_NICHT_STANDBY, "im Betrieb");
    g_st.zustand = RR_Z_STANDBY;
    warte(400);
    R.hallo.fw_version = 0x0107;
    PRUEFE(ndp_portion(D, rein, sizeof rein, 1) == NDP_ZU_ALT, "vor 1.8");
    R.hallo.fw_version = 0x0108;

    for (int fenster = 1; fenster <= NDP_FENSTER; fenster++) {
        ndp_wecken(D, wecken, &g_geweckt);
        g_geweckt = 0;
        const int64_t ab = T;
        PRUEFE(portion(block, sizeof block, rein, sizeof rein, fenster), "Fenster %d", fenster);
        PRUEFE(g_n == sizeof block && !memcmp(g_am_display, block, g_n), "Fenster %d: %zu Byte, gleich", fenster, g_n);
        PRUEFE(ndp_verloren(D) == 0 && g_offen_max <= fenster, "Fenster %d: %d verloren, %d offen", fenster, ndp_verloren(D), g_offen_max);
        PRUEFE(ndp_gekommen(D) == (size_t)g_nachrichten && rein[0] == 0x4F, "Fenster %d: Antwort %zu", fenster, ndp_gekommen(D));
        PRUEFE(g_geweckt >= 2 * g_nachrichten, "Fenster %d: %d geweckt", fenster, g_geweckt);
        printf("  Fenster %d: %lld ms je Block\n", fenster, (long long)(T - ab));
        PRUEFE(ndp_laeuft(D), "läuft");
    }
    PRUEFE(!ndp_senden(D, block, 0) && !ndp_senden(D, block, RR_ANZ_ROH_MAX + 1), "Länge");

    // Antwort länger als der Platz: abgeschnitten, nie darüber hinaus (ASan)
    uint8_t *klein = malloc(3);
    PRUEFE(portion(block, 1240, klein, 3, 2) && ndp_gekommen(D) == 3, "kleiner Puffer");
    ndp_portion_ende(D);
    free(klein);
    uint8_t p = 1;
    zurueck(RR_ANZ_ROH_ANTWORT, 9, &p, 1);   // nachzügelnd, ohne Portion
    // Eine Quittung fehlt: gezählt, der Rest geht weiter
    g_verliere = 3;
    PRUEFE(portion(block, 1240, rein, sizeof rein, 2) && ndp_verloren(D) == 1 && g_nachrichten == 10, "verloren %d", ndp_verloren(D));
    g_verliere = -1;
    PRUEFE(portion(block, 1240, rein, sizeof rein, 2) && ndp_verloren(D) == 0, "danach wieder gut");
    // Ende, und von selbst nach 5 s
    PRUEFE(ndp_beenden(D) && g_leer == 1 && !ndp_laeuft(D), "beenden");
    warte(50);
    PRUEFE(portion(block, 10, rein, sizeof rein, 1) && ndp_laeuft(D), "wieder an");
    warte(5100);
    PRUEFE(!ndp_laeuft(D), "von selbst zu Ende");
    // Solange das große Display bespielt wird, startet der ESP nicht neu
    PRUEFE(portion(block, 10, rein, sizeof rein, 1) && ndp_laeuft(D), "Roh an");
    n_json_t j;
    nj_init(&j, 256);
    PRUEFE(n_kern_api(K, "POST", "/api/v1/admin/neustart", NULL, "{}", 2, "web", &j) == 409 && strstr(j.p, "große"), "Neustart im Roh-Modus: %s", j.p);
    nj_frei(&j);
    PRUEFE(ndp_beenden(D), "beenden");
    warte(50);
    // Die Hauptplatine lehnt ab
    g_ergebnis = RR_FALSCHER_ZUSTAND;
    PRUEFE(!portion(block, 2480, rein, sizeof rein, 1) && ndp_lage(D) == NDP_NICHT_STANDBY && g_nachrichten == 1, "abgelehnt: %d", g_nachrichten);
    g_ergebnis = RR_FEHLER_AKTIV;
    portion(block, 10, rein, sizeof rein, 1);
    PRUEFE(ndp_lage(D) == NDP_FEHLER_AKTIV && !ndp_laeuft(D), "Fehler aktiv");
    g_ergebnis = RR_OK;
    // Verbindung weg, mitten in der Portion
    PRUEFE(ndp_portion(D, rein, sizeof rein, 1) == NDP_OK && ndp_senden(D, block, 124), "senden");
    g_stumm = true, g_q_n = 0;
    warte(6000);
    PRUEFE(ndp_fertig(D) && ndp_lage(D) == NDP_KEINE_VERBINDUNG && !ndp_beenden(D), "Leitung weg");
    ndp_frei(D);
    n_kern_frei(K);
    printf("%d Prüfungen, %d Fehler\n", g_ok + g_schlecht, g_schlecht);
    return g_schlecht != 0;
}
