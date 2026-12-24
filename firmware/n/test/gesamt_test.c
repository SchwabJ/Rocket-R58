// Gesamttest: Maschine ↔ Kern von N ↔ Display, Byte für Byte über beide Leitungen (Trägerplatine Z1, Sendefreigabe an).
//
// Derselbe Tagesablauf auf beiden Wegen:
//   original  Maschine ab Werk, nachgebildet (maschine_nachbau.h), dazu Aufheizen und Shot-Timer
//   eigen     der echte Regelkern der eigenen Software am Zwei-Kessel-Modell (gesamt_regler.h)
// Dazwischen die Leitung wie in main/leitung.c (leitung_nachbau.h), am anderen Ende das nachgebaute DWIN (dwin_nachbau.h).
// Bedient wird am Display und über die REST-Schnittstelle. Geprüft wird immer Anzeige gegen Maschine, nie Kern gegen Kern:
//   Aufheizen, Bezug, Sollwerte, Standby, ECO, Zeitplan, Leitung zur Maschine weg, Display weg, Neustart von N, der Maschine
//   und beider zusammen. Im Betrieb jede Sekunde: Temperaturen auf dem Display gleich denen der Maschine.
// Eigene Software dazu: Bedienen am Display des Mainboards (Sollwerte, Dampfkessel, ECO, Ein, Standby, Quittieren) kommt in N an.
// Zum Schluss derselbe Tastendruck ohne Sendefreigabe: kein Byte zur Maschine, nichts ändert sich.
// Aufheizraten der Originalmaschine: Kaffee 0,33 K/s, Dampf 0,16 K/s. Seite beim Bezug: 3, etwa 5 s nach dem Ende wieder 2.
// Aufruf: gesamt_test <protokoll.json> <original|eigen>   Rückgabe 0 = alles gut.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "dwin_nachbau.h"
#include "gesamt_regler.h"
#include "leitung_nachbau.h"
#include "maschine_nachbau.h"
#include "n_dwin.h"
#include "n_intern.h"

static int g_fehler, g_faelle;
static const char *g_wo = "";
#define PRUEFE(b, ...)                                                          \
    do {                                                                        \
        g_faelle++;                                                             \
        if (!(b)) {                                                             \
            g_fehler++;                                                         \
            printf("  FEHLER Zeile %d, %s, t = %.1f s: ", __LINE__, g_wo, g_mono / 1000.0); \
            printf(__VA_ARGS__);                                                \
            printf("\n");                                                       \
        }                                                                       \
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

// ------------------------------------------------------------------ Maschine, je Weg
static bool g_eigen;
static bool g_leitung_ab;   // Kabel zur Maschine gezogen (Versorgung bleibt)
static maschine_t M;
static double o_t[2];
static bool o_hebel, o_hebel_alt;
static int64_t o_hebel_ms, o_zurueck_ms, o_start_ms;
static bool o_verbunden;

// Ein Rahmen der Originalmaschine auf der Leitung, Antwort ist, was N darauf sendet
static uint16_t o_leitung(const uint8_t *f, uint16_t n, uint8_t *ant)
{
    g_raus_n = 0;
    if (g_leitung_ab) return 0;
    zur_n(f, n);
    dgus_parser_ruhe(&Z, (uint32_t)(g_mono * 1000) + 5000, 3000);
    const uint16_t an = g_raus_n <= 300 ? (uint16_t)g_raus_n : 0;
    memcpy(ant, g_raus, an);
    return an;
}

static void o_start(void)
{
    o_verbunden = false;
    o_start_ms = g_mono;
    o_hebel = o_hebel_alt = false;
    o_zurueck_ms = 0;
}

static void o_takt(void)
{
    if (!g_versorgt) return;
    if (!o_verbunden) {   // Startrahmen wiederholen, bis das Display „OK“ sagt
        if ((g_mono - o_start_ms) % 200) return;
        uint8_t f[32], ant[300];
        const uint16_t w[1] = {0};
        const uint16_t an = o_leitung(f, rahmen(f, 0x82, 0x1041, w, 1, false), ant);
        static const uint8_t ok[] = {0x5A, 0xA5, 0x05, 0x82, 0x4F, 0x4B};
        if (an < sizeof ok || memcmp(ant, ok, sizeof ok) != 0) return;
        o_verbunden = true;
        handshake(&M, g_mono);
        return;
    }
    const bool an = M.seite != 1;
    static const double rate[2] = {0.33, 0.16};
    const double soll[2] = {M.soll_k, M.soll_d};
    for (int i = 0; i < 2; i++) {
        if (an && o_t[i] < soll[i] && (i == 0 || M.dampf_an)) o_t[i] += rate[i] * 0.01;
        else if (!an && o_t[i] > 20) o_t[i] -= 0.02 * 0.01;
    }
    M.ist_k = (uint16_t)floor(o_t[0] + 0.01);
    M.ist_d = (uint16_t)floor(o_t[1] + 0.01);
    M.heizt = an && M.ist_k < M.soll_k;
    if (o_hebel && !o_hebel_alt) {
        o_hebel_ms = g_mono;
        o_zurueck_ms = 0;
        seite_setzen(&M, 3, g_mono);
    }
    if (o_hebel) M.timer_s = (uint16_t)((g_mono - o_hebel_ms) / 1000);
    if (!o_hebel && o_hebel_alt) o_zurueck_ms = g_mono + 5000;
    if (o_zurueck_ms && g_mono >= o_zurueck_ms) {
        o_zurueck_ms = 0;
        seite_setzen(&M, 2, g_mono);
    }
    o_hebel_alt = o_hebel;
    maschine_takt(&M, g_mono);
}

static void e_takt(void)
{
    if (!g_versorgt) return;
    if (!g_leitung_ab) regler_rein(g_raus, g_raus_n);
    g_raus_n = 0;
    uint8_t b[256];
    const size_t n = regler_takt(b, sizeof b);
    if (!g_leitung_ab) zur_n(b, n);
}

static double m_ist(int i) { return g_eigen ? regler_ist(i) : i ? M.ist_d : M.ist_k; }
static double m_soll(int i) { return g_eigen ? regler_soll(i) : i ? M.soll_d : M.soll_k; }
static bool m_standby(void) { return g_eigen ? regler_standby() : M.seite == 1; }
static bool m_warm(void)
{
    return g_eigen ? regler_bereit() : M.ist_k >= M.soll_k && M.ist_d >= M.soll_d;
}
static bool m_eco(void) { return g_eigen ? regler_eco() : M.eco == 1; }
static void m_hebel(bool oben)
{
    if (g_eigen) regler_hebel(oben);
    else o_hebel = oben;
}
static void m_neustart(void)
{
    if (g_eigen) regler_neustart();
    else o_start();
}

// ------------------------------------------------------------------ N mit Display
static nd_t *D;
static char *g_vertrag, *g_gespeichert;
static bool g_display_ab;
static bool g_vergleichen;      // jede Sekunde Anzeige gegen Maschine
static int g_vergleiche;

static void speichern(void *ctx, const char *json)
{
    (void)ctx;
    free(g_gespeichert);
    g_gespeichert = strdup(json);
}

// Start von N mit den gespeicherten Einstellungen. Maschine und Display laufen dabei weiter
static void n_start(bool freigabe)
{
    if (K) n_kern_frei(K);
    if (D) nd_frei(D);
    b_neu(freigabe);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = weg_original();
    pf.ohne_senden = !freigabe;
    pf.einstellungen_speichern = speichern;
    char f[200] = "";
    K = n_kern_neu(g_vertrag, strlen(g_vertrag), "3", &pf, g_wand, f, sizeof f);
    D = nd_neu(g_mono);
    if (!K || !D) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        exit(2);
    }
    if (g_gespeichert) {
        char *s = strdup(g_gespeichert);
        n_kern_einstellungen_laden(K, s);
        free(s);
    }
    b_platine_wahl();
}

static void display_neu(void)   // Display frisch eingeschaltet: Seite 0, alle Werte 0
{
    const int u = V.unzulaessig;
    memset(&V, 0, sizeof V);
    V.auto_upload = VD_UPLOAD;
    V.unzulaessig = u;
}

// Zahl auf dem Display, -1 = „–“. T5: rechts steht die ganze Zahl, T5L: links die Zehner, rechts der Einer
static int zahl(uint16_t va, uint16_t vb, int a_ab, int a_von, int a_vorn, int b_ab, int b_bis, int b_strich)
{
    const int a = vp(va), b = vp(vb);
    if (b == b_strich) return -1;
    if (b_bis > 9) return b - b_ab;
    return (a == a_vorn ? 0 : (a - a_ab + a_von) * 10) + b - b_ab;
}
#define ZAHL(FELD, A, VORN, B) \
    zahl(DW_VP_##FELD##_A, DW_VP_##FELD##_B, DW_##A##_B0_AB, DW_##A##_B0_VON, DW_##A##_##VORN, DW_##B##_B0_AB, \
         DW_##B##_B0_BIS, DW_##B##_STRICH)
static int d_ist(int i) { return i ? ZAHL(DAMPF_IST, IST_A, LEER, IST_B) : ZAHL(KAFFEE_IST, IST_A, LEER, IST_B); }
static int d_soll(void) { return ZAHL(SOLL, SOLL_A, LEER, SOLL_B); }
static int d_timer(void) { return ZAHL(TIMER, TIMER_A, LEER, TIMER_B); }

static void laufen(int64_t ms)
{
    for (const int64_t ende = g_mono + ms; g_mono < ende;) {
        g_mono += 10;
        g_wand += 10;
        if (g_eigen) e_takt();
        else o_takt();
        b_schritt();
        if (g_mono % 50 == 0) {
            if (!g_display_ab) nd_rein(D, V.an, V.an_n, g_mono);
            V.an_n = 0;
            static uint8_t aus[ND_AUS_MAX];
            const nd_lage_t lage = {.zeit_gueltig = true, .wlan = true, .versorgt = g_versorgt};
            const size_t n = nd_schritt(D, K, &lage, g_mono, aus, sizeof aus);
            if (!g_display_ab) vd_rein(aus, n);
        }
        if (g_vergleichen && g_mono % 1000 == 0) {
            g_vergleiche++;
            for (int i = 0; i < 2; i++)
                PRUEFE(fabs(d_ist(i) - m_ist(i)) <= 1, "%s: Display %d °C, Maschine %.1f °C", i ? "Dampf" : "Kaffee", d_ist(i),
                       m_ist(i));
        }
    }
}

// Laufen, bis die Bedingung gilt, höchstens so viele Sekunden
#define BIS(bed, sek)                                                                                       \
    ({                                                                                                      \
        const int64_t ende_ = g_mono + (int64_t)((sek) * 1000);                                             \
        while (!(bed) && g_mono < ende_) laufen(50);                                                        \
        (bed);                                                                                              \
    })

static void druck(uint16_t code)
{
    vd_druck(code);
    laufen(400);
}

static int rest(const char *methode, const char *pfad, const char *koerper, char *aus, size_t max)
{
    n_json_t j;
    nj_init(&j, 1024);
    const int s = n_kern_api(K, methode, pfad, NULL, koerper, koerper ? strlen(koerper) : 0, "web", &j);
    if (aus) snprintf(aus, max, "%s", j.p ? j.p : "");
    nj_frei(&j);
    return s;
}

static bool zustand_ist(const char *z) { return strcmp(nk_zustand_text(K), z) == 0; }

// ------------------------------------------------------------------ Ablauf
static void kaltstart(void)
{
    g_wo = "Kaltstart";
    laufen(4000);
    PRUEFE(P.sprache == (g_eigen ? NSW_EIGEN : NSW_ORIGINAL), "Software der Platine nicht erkannt");
    // Ortszeit vom echten Regelkern angenommen: der nächste Befehl ist erst in 10 min fällig, nicht nach 2 s
    PRUEFE(!g_eigen || (!K->regel_oz_job && !K->regel_oz_stumm && K->regel_oz_ab_ms - K->ms > 590000), "Ortszeit nicht angenommen");
    PRUEFE(V.seite == DW_SEITE_MASCHINE, "Seite %d statt Maschine", V.seite);
    PRUEFE(abs(d_ist(0) - 20) <= 1 && abs(d_ist(1) - 20) <= 1, "kalt: Display %d / %d °C", d_ist(0), d_ist(1));

    g_wo = "Aufheizen";
    g_vergleichen = true;
    PRUEFE(vp(DW_VP_PILLE_L) == DW_PILLE_L_HEIZT, "Pille %u statt „Heizt auf“", vp(DW_VP_PILLE_L));
    const int64_t t0 = g_mono;
    int hoch = d_ist(0), rueck = 0;
    while (!m_warm() && g_mono - t0 < 30 * 60000) {
        laufen(5000);
        if (d_ist(0) < hoch - 2) rueck++;
        if (d_ist(0) > hoch) hoch = d_ist(0);
    }
    PRUEFE(m_warm() && !rueck, "nach %.0f min nicht warm (Rückgänge %d)", (g_mono - t0) / 60000.0, rueck);
    PRUEFE(BIS(vp(DW_VP_PILLE_L) == DW_PILLE_L_BEREIT, 30 * 60), "Pille %u statt „Bereit“, Zustand %s", vp(DW_VP_PILLE_L),
           nk_zustand_text(K));
    PRUEFE(fabs(d_ist(0) - m_soll(0)) <= 1 && fabs(d_ist(1) - m_soll(1)) <= 1, "warm: Display %d / %d °C", d_ist(0), d_ist(1));
    printf("  „Bereit“ nach %.1f min\n", (g_mono - t0) / 60000.0);
}

static void bezug(int dauer_s, int nummer)
{
    g_wo = "Bezug";
    g_vergleichen = false;   // im Bezug zeigt das Display Timer und Tasse
    m_hebel(true);
    PRUEFE(BIS(V.seite == DW_SEITE_SHOT, 3), "Seite %d statt Shot", V.seite);
    laufen(dauer_s * 1000 / 2);
    const int halb = d_timer();
    PRUEFE(abs(halb - dauer_s / 2) <= 2, "Timer zeigt %d s nach etwa %d s", halb, dauer_s / 2);
    laufen(dauer_s * 1000 - dauer_s * 1000 / 2);
    m_hebel(false);
    PRUEFE(BIS(V.seite == DW_SEITE_ERGEBNIS, 8), "Seite %d statt Ergebnis", V.seite);
    PRUEFE(abs(d_timer() - dauer_s) <= 3, "Ergebnis zeigt %d s statt etwa %d s", d_timer(), dauer_s);
    PRUEFE(BIS(V.seite == DW_SEITE_MASCHINE, 12), "nach dem Ergebnis Seite %d", V.seite);
    char t[4000];
    PRUEFE(rest("GET", "/api/v1/bezuege", NULL, t, sizeof t) == 200, "GET /bezuege");
    PRUEFE(K->l.b_n == nummer, "%d Bezüge statt %d", K->l.b_n, nummer);
    PRUEFE(BIS(m_warm(), 600), "nach dem Bezug nicht wieder warm");
    laufen(5000);
    g_vergleichen = true;
}

static void sollwerte(void)
{
    g_wo = "Sollwerte am Display";
    const double k = m_soll(0), d = m_soll(1);
    druck(DW_TASTE_NAV_SOLL);
    druck(DW_TASTE_BLATT_KAFFEE);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE && d_soll() == (int)k, "Seite %d zeigt %d statt %.0f °C", V.seite, d_soll(), k);
    druck(DW_TASTE_KAFFEE_PLUS);
    druck(DW_TASTE_KAFFEE_PLUS);
    PRUEFE(d_soll() == (int)k + 2, "zweimal +: Display zeigt %d", d_soll());
    PRUEFE(BIS(m_soll(0) == k + 2, 20), "Maschine hat Kaffee-Soll %.1f statt %.0f", m_soll(0), k + 2);
    laufen(3000);
    PRUEFE(d_soll() == (int)k + 2, "danach zeigt das Display %d", d_soll());
    druck(DW_TASTE_BLATT_DAMPF);
    druck(DW_TASTE_DAMPF_MINUS);
    PRUEFE(BIS(m_soll(1) == d - 1, 30), "Maschine hat Dampf-Soll %.1f statt %.0f", m_soll(1), d - 1);
    laufen(3000);
    PRUEFE(V.seite == DW_SEITE_SOLL_DAMPF && d_soll() == (int)d - 1, "Dampf: Display zeigt %d", d_soll());
    PRUEFE(m_soll(0) == k + 2, "Kaffee-Soll dabei verändert: %.1f", m_soll(0));
    druck(DW_TASTE_NAV_MASCHINE);
    PRUEFE(BIS(m_warm(), 900), "mit neuem Soll nicht warm");
}

static void eco(void)
{
    g_wo = "ECO aus dem Web";
    char t[400];
    for (int an = 1; an >= 0; an--) {
        PRUEFE(rest("POST", "/api/v1/absicht", an ? "{\"art\":\"eco\",\"wert\":true}" : "{\"art\":\"eco\",\"wert\":false}", t,
                    sizeof t) == 202, "Absicht: %s", t);
        PRUEFE(BIS(m_eco() == an, 20), "Einstellung in der Maschine bleibt %d", m_eco());
        laufen(3000);
        const n_wert_t *w = &K->wert[RP_W_ECO_EINSTELLUNG];
        PRUEFE(w->art == NW_BOOL && w->b == (an != 0), "Web zeigt ECO anders als die Maschine (%d)", an);
    }
}

static double k_zahl(int id) { return K->wert[id].art == NW_ZAHL ? K->wert[id].z : NAN; }
static bool k_ja(int id) { return K->wert[id].art == NW_BOOL && K->wert[id].b; }

// Am Display des Mainboards bedient: N erfährt es nur aus STATUS und EINST_LESEN. Sollwerte und Dampfkessel sofort, ECO nach
// einer Runde über die vier bedienbaren Einstellungen (8 s). N schreibt dabei nichts zurück.
static void mainboard_display(void)
{
    g_wo = "Mainboard-Display";
    if (!g_eigen) return;
    const double k = m_soll(0), d = m_soll(1);
    const bool e = m_eco();
    PRUEFE(regler_einst(RR_E_SOLL_KAFFEE, (int32_t)(k * 100) + 100) == RR_OK, "Soll Kaffee abgelehnt");
    PRUEFE(BIS(k_zahl(RP_W_KESSEL_KAFFEE_SOLL) == k + 1, 1), "Kaffee-Soll in N %.1f statt %.0f", k_zahl(RP_W_KESSEL_KAFFEE_SOLL), k + 1);
    PRUEFE(regler_einst(RR_E_SOLL_DAMPF, (int32_t)(d * 100) - 200) == RR_OK, "Soll Dampf abgelehnt");
    PRUEFE(BIS(k_zahl(RP_W_KESSEL_DAMPF_SOLL) == d - 2, 1), "Dampf-Soll in N %.1f statt %.0f", k_zahl(RP_W_KESSEL_DAMPF_SOLL), d - 2);
    druck(DW_TASTE_NAV_SOLL);
    druck(DW_TASTE_BLATT_KAFFEE);
    PRUEFE(d_soll() == (int)k + 1, "Display an N zeigt %d statt %.0f", d_soll(), k + 1);
    druck(DW_TASTE_NAV_MASCHINE);
    for (int an = 0; an < 2; an++) {
        PRUEFE(regler_einst(RR_E_DAMPF_AN, an) == RR_OK, "Dampfkessel abgelehnt");
        PRUEFE(BIS(k_ja(RP_W_KESSEL_DAMPF_AN) == an, 1), "Dampfkessel %d kommt nicht an", an);
        PRUEFE(regler_einst(RR_E_ECO_AN, an ? e : !e) == RR_OK, "ECO abgelehnt");
        PRUEFE(BIS(k_ja(RP_W_ECO_EINSTELLUNG) == (an ? e : !e), 10), "ECO kommt nicht an");
    }
    laufen(30000);
    PRUEFE(m_soll(0) == k + 1 && m_soll(1) == d - 2 && regler_dampf_an() && m_eco() == e, "N hat alte Werte zurückgeschrieben");
    PRUEFE(BIS(m_warm(), 900), "danach nicht warm");

    PRUEFE(regler_befehl(RR_B_STANDBY, 0) == RR_OK && BIS(zustand_ist("standby"), 1), "Standby: Zustand in N %s", nk_zustand_text(K));
    PRUEFE(BIS(V.seite == DW_SEITE_STANDBY, 3), "Standby: Seite %d", V.seite);
    PRUEFE(regler_befehl(RR_B_EIN, 0) == RR_OK && BIS(!zustand_ist("standby"), 1), "Ein kommt nicht an");
    PRUEFE(BIS(V.seite == DW_SEITE_MASCHINE, 3), "Ein: Seite %d", V.seite);

    // Störung und Quittieren am Display des Mainboards
    g_vergleichen = false;   // ohne Fühler zeigt das Display „–“
    regler_fuehler_ab(true);
    PRUEFE(BIS(regler_stoerung() && k_zahl(RP_W_FEHLER_NUMMER) == RR_F_NTC_KAFFEE, 3), "Störung in N: %.0f", k_zahl(RP_W_FEHLER_NUMMER));
    regler_fuehler_ab(false);
    laufen(2000);
    PRUEFE(k_zahl(RP_W_FEHLER_NUMMER) == RR_F_NTC_KAFFEE, "Störung vor dem Quittieren weg");
    PRUEFE(regler_befehl(RR_B_QUITTIEREN, 0) == RR_OK && BIS(k_zahl(RP_W_FEHLER_NUMMER) == 0, 1), "nach dem Quittieren noch Störung %.0f",
           k_zahl(RP_W_FEHLER_NUMMER));
    laufen(2000);
    if (m_standby()) regler_befehl(RR_B_EIN, 0);
    PRUEFE(BIS(m_warm() && zustand_ist("bereit"), 900), "nach der Störung nicht warm (%s)", nk_zustand_text(K));
    laufen(5000);
    g_vergleichen = true;
}

static void standby_und_plan(void)
{
    g_wo = "Standby am Display";
    druck(DW_TASTE_HAUPTTASTE);
    PRUEFE(BIS(m_standby(), 20), "Maschine nicht in Standby (Seite %u, Hinweis %u, Folge: %s)", M.seite, vp(DW_VP_HINWEIS), T.grund);
    PRUEFE(BIS(V.seite == DW_SEITE_STANDBY, 5), "Seite %d statt Standby", V.seite);
    laufen(60000);
    PRUEFE(m_standby() && zustand_ist("standby"), "bleibt nicht in Standby (%s)", nk_zustand_text(K));
    PRUEFE(!g_eigen || !regler_last(), "Last im Standby");

    g_wo = "Zeitplan";
    const time_t s = (time_t)(g_wand / 1000 + 180);
    struct tm z;
    gmtime_r(&s, &z);
    char b[200], t[600];
    snprintf(b, sizeof b, "{\"plaene\":[{\"tage\":[1,2,3,4,5,6,7],\"art\":\"ein_um\",\"zeit\":\"%02d:%02d\"}]}", z.tm_hour, z.tm_min);
    PRUEFE(rest("PUT", "/api/v1/plaene", b, t, sizeof t) == 200, "PUT /plaene: %s", t);
    laufen(60000);
    PRUEFE(m_standby(), "Plan schaltet zu früh");
    PRUEFE(BIS(!m_standby(), 200), "Plan %02d:%02d schaltet nicht ein", z.tm_hour, z.tm_min);
    PRUEFE(BIS(V.seite == DW_SEITE_MASCHINE, 5), "nach dem Einschalten Seite %d", V.seite);
    PRUEFE(rest("PUT", "/api/v1/plaene", "{\"plaene\":[]}", t, sizeof t) == 200, "Plan löschen: %s", t);
    PRUEFE(BIS(m_warm(), 1800), "nach dem Zeitplan nicht warm");
    laufen(5000);
}

static void leitung_weg(void)
{
    g_wo = "Kabel zur Maschine ab";
    const double k = m_soll(0), d = m_soll(1);
    g_vergleichen = false;
    g_leitung_ab = true;
    const long ab_min = (long)(g_wand / 60000 % 1440);
    PRUEFE(BIS(V.seite == DW_SEITE_KEINE_DATEN, 20), "Seite %d statt „Keine Daten“", V.seite);
    const long kd = (vp(DW_VP_KD_HH) - DW_UHR_HH_B0_AB) * 60 + vp(DW_VP_KD_MM) - DW_UHR_MM_B0_AB;
    PRUEFE(kd == ab_min, "letzte Daten um %ld:%02ld statt %ld:%02ld", kd / 60, kd % 60, ab_min / 60, ab_min % 60);
    laufen(30000);
    PRUEFE(!m_standby() && V.seite == DW_SEITE_KEINE_DATEN, "30 s ohne Leitung");
    g_leitung_ab = false;
    PRUEFE(BIS(V.seite == DW_SEITE_MASCHINE && d_ist(0) > 0, 10), "nach dem Anstecken: Seite %d, %d °C", V.seite, d_ist(0));
    laufen(3000);
    PRUEFE(m_soll(0) == k && m_soll(1) == d && !m_standby(), "Abriss hat etwas verstellt");
    g_vergleichen = true;
    laufen(5000);

    g_wo = "Display ab und neu gestartet";
    g_vergleichen = false;
    g_display_ab = true;
    laufen(5000);
    display_neu();
    g_display_ab = false;
    PRUEFE(BIS(V.seite == DW_SEITE_MASCHINE, 3), "Seite %d nach dem Wiederanstecken", V.seite);
    laufen(500);
    PRUEFE(vp(DW_VP_HELLIGKEIT) == HELL_WORT(100), "Helligkeit 0x%04X", vp(DW_VP_HELLIGKEIT));
    g_vergleichen = true;
    laufen(5000);
}

static void neustarts(void)
{
    const double k = m_soll(0), d = m_soll(1);
    for (int fall = 0; fall < 3; fall++) {
        g_wo = fall == 0 ? "Neustart von N" : fall == 1 ? "Neustart der Maschine" : "Netz aus und an";
        g_vergleichen = false;
        const int tasten = M.n_tasten;
        if (fall == 2) {
            g_versorgt = false;
            laufen(3000);
            display_neu();
        }
        if (fall != 1) n_start(true);
        if (fall != 0) m_neustart();
        PRUEFE(BIS(V.seite == DW_SEITE_MASCHINE && d_ist(0) > 0, 12), "Seite %d, %d °C", V.seite, d_ist(0));
        laufen(8000);
        PRUEFE(m_soll(0) == k && m_soll(1) == d, "Sollwerte %.1f / %.1f statt %.0f / %.0f", m_soll(0), m_soll(1), k, d);
        PRUEFE(!m_standby(), "danach in Standby");
        PRUEFE(M.n_tasten == tasten, "N hat von selbst %d Tasten geschickt", M.n_tasten - tasten);
        g_vergleichen = true;
        laufen(5000);
        druck(DW_TASTE_NAV_SOLL);
        druck(DW_TASTE_BLATT_KAFFEE);
        PRUEFE(d_soll() == (int)k, "Display zeigt Kaffee-Soll %d statt %.0f", d_soll(), k);
        druck(DW_TASTE_NAV_MASCHINE);
        PRUEFE(BIS(m_warm(), 900), "nicht wieder warm");
    }
}

// Gegenprobe: ohne Sendefreigabe läuft die Anzeige der eigenen Software, aber kein Befehl kommt an
static void ohne_freigabe(void)
{
    g_wo = "ohne Sendefreigabe";
    g_vergleichen = false;
    n_start(false);
    display_neu();
    const double k = m_soll(0);
    for (int i = 0; i < 100; i++) {
        laufen(100);
        PRUEFE(P.gesendet == 0, "%u Rahmen zur Maschine", P.gesendet);
        if (i == 60) vd_druck(DW_TASTE_HAUPTTASTE);
    }
    laufen(20000);
    PRUEFE(P.gesendet == 0 && !m_standby() && m_soll(0) == k, "ohne Freigabe hat ein Tastendruck gewirkt");
}

int main(int argc, char **argv)
{
    if (argc < 3 || !(g_vertrag = datei(argv[1]))) {
        fprintf(stderr, "Aufruf: gesamt_test <protokoll.json> <original|eigen>\n");
        return 2;
    }
    setenv("TZ", "UTC", 1);
    tzset();
    g_eigen = strcmp(argv[2], "eigen") == 0;
    g_mono = 1000;
    g_wand = 1796805720000LL;
    memset(&V, 0, sizeof V);
    display_neu();
    if (g_eigen) {
        regler_neu(20, 20);
    } else {
        memset(&M, 0, sizeof M);
        M.leitung = o_leitung;
        M.soll_k = 96;
        M.soll_d = 124;
        M.dampf_an = 1;
        o_t[0] = o_t[1] = 20;
        o_start();
    }
    n_start(true);
    kaltstart();
    bezug(28, 1);
    sollwerte();
    eco();
    mainboard_display();
    standby_und_plan();
    bezug(24, 2);
    leitung_weg();
    neustarts();
    ohne_freigabe();
    g_wo = "Ende";
    PRUEFE(V.unzulaessig == 0, "%d unzulässige Rahmen am Display", V.unzulaessig);
    PRUEFE(!g_eigen || !regler_sauber(), "Regler: %s", regler_sauber());
    PRUEFE(g_vergleiche > 600, "nur %d Vergleiche Display gegen Maschine", g_vergleiche);
    printf("gesamt_test %s, %s: %.0f min Maschinenzeit, %d Vergleiche, %d Prüfungen, %d Fehler\n", argv[2],
           nd_satz_name(), g_mono / 60000.0, g_vergleiche, g_faelle, g_fehler);
    n_kern_frei(K);
    nd_frei(D);
    ne_frei(E);
    free(g_vertrag);
    free(g_gespeichert);
    return g_fehler ? 1 : 0;
}
