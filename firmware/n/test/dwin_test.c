// Host-Test der DWIN-Seite von N (n_dwin.c) gegen ein nachgebautes DWIN: T5L ohne CRC, T5 mit CRC und ohne
// eigene Meldungen.
// Den Kern füttern Maschinenrahmen mit CRC wie auf der Leitung; das DWIN-Modell zerlegt jede Ausgabe von N
// streng, quittiert Schreibrahmen, beantwortet Lesen und meldet Tasten (Auto-Upload oder nur Abfrage).
//
// Aufruf über test/dwin_pruefen.py, der die Tastencodes aus protokoll/dwin.yaml mitgibt:
//   dwin_test <protokoll.json> <protokoll_demo.json> <ausgabe.txt> <tastencode …>
// ausgabe.txt: jede Ausgabe von N an das DWIN („A <hex…>“), Szenarien („S <name>“), je übergebenem
// Tastencode „T <code> behandelt|unbekannt“ und Zustand → Zustandspille („Z <zustand> <phase> <icon>“).
// dwin_pruefen.py prüft diese Datei gegen dwin.yaml. Exit 0 = alle Prüfungen hier bestanden.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dwin_nachbau.h"
#include "dwin_satz.h"
#include "n_dgus.h"
#include "n_dwin.h"
#include "n_intern.h"   // nur zum Prüfen: Sperre, Werte, Absichten des Kerns

#define W0 1796805720000LL   // 2026-12-09 08:42:00 UTC (der Test rechnet in UTC)
#define FELD_WORTE (DW_VP_FORTSCHRITT + DW_STELLEN_FORTSCHRITT - DW_VP_UHR_HH)

#ifdef DW_URTEIL_ZU_LANG_ROT   // ab „zu lang ab“ rot, sobald dwin.yaml die Icons hat
#define WARNUNG DW_URTEIL_ZU_LANG_ROT
#define WARNUNG_GROSS DW_URTEIL_GROSS_ZU_LANG_ROT
#else
#define WARNUNG DW_URTEIL_ZU_LANG
#define WARNUNG_GROSS DW_URTEIL_GROSS_ZU_LANG
#endif

static int fehler;
static void pruefe(bool ok, int zeile, const char *fmt, ...)
{
    if (ok) return;
    fehler++;
    va_list a;
    va_start(a, fmt);
    printf("FEHLER Zeile %d: ", zeile);
    vprintf(fmt, a);
    printf("\n");
    va_end(a);
}
#define PRUEFE(b, ...) pruefe((b), __LINE__, __VA_ARGS__)

// Zahlenpaare an fester Kante (dwin.yaml): Erwartung als Icon-Indizes links und rechts
#define VORN(A, n) ((uint16_t)((n) / 10 ? DW_##A##_B0_AB + (n) / 10 - DW_##A##_B0_VON : DW_##A##_LEER))
// Rechts die letzte Ziffer (T5L) oder die ganze Zahl (T5)
#define ZIFFER(B, n) ((uint16_t)(DW_##B##_B0_AB + (DW_##B##_B0_BIS > 9 ? (n) : (n) % 10)))
#define PAAR(feld_a, feld_b, A, B, n)                                                                             \
    PRUEFE(vp(DW_VP_##feld_a) == VORN(A, n) && vp(DW_VP_##feld_b) == ZIFFER(B, n), "%s/%s = %u/%u, erwartet %d", \
           #feld_a, #feld_b, vp(DW_VP_##feld_a), vp(DW_VP_##feld_b), (int)(n))
#define PAAR_STRICH(feld_a, feld_b, vorn, strich)                                                                 \
    PRUEFE(vp(DW_VP_##feld_a) == (vorn) && vp(DW_VP_##feld_b) == (strich), "%s/%s = %u/%u, erwartet „–“", #feld_a, \
           #feld_b, vp(DW_VP_##feld_a), vp(DW_VP_##feld_b))
#define IST(feld, n) PAAR(feld##_A, feld##_B, IST_A, IST_B, n)
// Skala unter dem großen Sollwert (Aussehen B): dieselbe Zahl als Füllstand
static uint16_t skala(int n)
{
    if (n >= DW_SOLL_SKALA_B0_VON && n <= DW_SOLL_SKALA_B0_BIS) return (uint16_t)(DW_SOLL_SKALA_B0_AB + n - DW_SOLL_SKALA_B0_VON);
    if (n >= DW_SOLL_SKALA_B1_VON && n <= DW_SOLL_SKALA_B1_BIS) return (uint16_t)(DW_SOLL_SKALA_B1_AB + n - DW_SOLL_SKALA_B1_VON);
    return DW_SOLL_SKALA_STRICH;
}
#define SOLL(n)                                         \
    do {                                                \
        PAAR(SOLL_A, SOLL_B, SOLL_A, SOLL_B, n);        \
        GLEICH(SOLL_SKALA, skala(n));                   \
    } while (0)
#define MARKE(n) ((uint16_t)(DW_ZIEL_MARKE_B0_AB + (n) - DW_ZIEL_MARKE_B0_VON))
#define TIMER(n) PAAR(TIMER_A, TIMER_B, TIMER_A, TIMER_B, n)
#define UHR(hh, mm, HH, MM, h, m)                                                                                  \
    PRUEFE(vp(DW_VP_##hh) == DW_##HH##_B0_AB + (h) && vp(DW_VP_##mm) == DW_##MM##_B0_AB + (m),                   \
           "%s:%s = %u:%u, erwartet %02d:%02d", #hh, #mm, vp(DW_VP_##hh), vp(DW_VP_##mm), h, m)
#define GLEICH(feld, wert) \
    PRUEFE(vp(DW_VP_##feld) == (wert), "%s = %u, erwartet %s (%d)", #feld, vp(DW_VP_##feld), #wert, (int)(wert))

static uint16_t soll_k(int n)
{
    if (n >= DW_SOLL_K_B0_VON && n <= DW_SOLL_K_B0_BIS) return (uint16_t)(DW_SOLL_K_B0_AB + n - DW_SOLL_K_B0_VON);
    return (uint16_t)(DW_SOLL_K_B1_AB + n - DW_SOLL_K_B1_VON);
}

static uint16_t zeitleiste(int i)
{
    return vp((uint16_t)(DW_VP_ZEITLEISTE + i));
}

// ------------------------------------------------------------------ Kern und Maschine
static n_kern_t *K;
static nd_t *D;
static char *vertrag_text;
static FILE *P;
static int64_t T, kern_naechster;
static nd_lage_t L;

typedef struct {
    bool an;
    int kaffee, dampf, soll_kaffee, soll_dampf, fehler;
    uint16_t w1010, w1016;
    uint16_t eco_einst;   // VP 1101: ECO-Einstellung
    int timer_s;   // < 0: kein Bezug (VP 101E = 1000)
} maschine_t;
static maschine_t M;

static int sw_anzahl;
static char sw_art[24];
static double sw_wert;
static bool sw_ausfuehren(void *ctx, const n_sendeauftrag_t *a)
{
    (void)ctx;
    sw_anzahl++;
    snprintf(sw_art, sizeof sw_art, "%s", a->art);
    sw_wert = a->wert;
    return true;
}

static void speichern(void *ctx, const char *json) { (void)ctx; (void)json; }
static int zuruecksetzen(void *ctx) { (void)ctx; return 0; }
static void system_info(void *ctx, n_system_info_t *i)
{
    (void)ctx;
    memset(i, 0, sizeof *i);
    i->fw = "dwin_test";
    i->heap_frei = i->psram_frei = -1;
    i->ntp_letzte_ms = N_KEINE;
}

static char *datei_lesen(const char *pfad, size_t *len)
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

static void rahmen_crc(uint16_t adr, const uint16_t *w, int n)
{
    uint8_t f[300] = {0x5A, 0xA5, 0, 0x82, (uint8_t)(adr >> 8), (uint8_t)(adr & 0xFF)};
    int m = 6;
    for (int i = 0; i < n; i++) {
        f[m++] = (uint8_t)(w[i] >> 8);
        f[m++] = (uint8_t)(w[i] & 0xFF);
    }
    uint16_t c = dgus_crc16_modbus(f + 3, (size_t)(m - 3));
    f[m++] = (uint8_t)(c & 0xFF);
    f[m++] = (uint8_t)(c >> 8);
    f[2] = (uint8_t)(m - 3);
    n_kern_rahmen(K, N_RICHTUNG_M_D, f, (uint16_t)m, W0 + T);
}

// Hauptblock 0x1010…0x101E und die Sollwerte, wie die Maschine sie im Normaltakt schreibt
static void maschine_senden(void)
{
    uint16_t w[15] = {0};
    w[0] = M.w1010;
    w[1] = (uint16_t)(1000 + M.kaffee);
    w[2] = (uint16_t)(1000 + M.dampf);
    w[5] = (uint16_t)M.fehler;
    w[6] = M.w1016;
    w[14] = (uint16_t)(1000 + (M.timer_s < 0 ? 0 : M.timer_s));
    rahmen_crc(0x1010, w, 15);
    const uint16_t s[2] = {(uint16_t)M.soll_kaffee, (uint16_t)M.soll_dampf};
    rahmen_crc(0x1103, s, 2);
    rahmen_crc(0x1101, &M.eco_einst, 1);
}

static void protokoll(const uint8_t *b, size_t n)
{
    fprintf(P, "A");
    for (size_t i = 0; i < n; i++) fprintf(P, " %02X", b[i]);
    fprintf(P, "\n");
}

// Simulierte Zeit in 50-ms-Schritten: Maschine und Kern alle 200 ms, DWIN-Schritt alle 50 ms
static void takt(int64_t dauer)
{
    for (int64_t ende = T + dauer; T < ende;) {
        T += 50;
        if (T >= kern_naechster) {
            if (M.an) maschine_senden();
            n_kern_schritt(K, W0 + T);
            kern_naechster = T + 200;
        }
        if (V.an_n) {
            nd_rein(D, V.an, V.an_n, T);
            V.an_n = 0;
        }
        uint8_t aus[ND_AUS_MAX];
        size_t n = nd_schritt(D, K, &L, T, aus, sizeof aus);
        PRUEFE(n <= sizeof aus, "Ausgabe zu lang (%zu)", n);
        if (n) {
            protokoll(aus, n);
            vd_rein(aus, n);
        }
    }
}

static void ende(void)
{
    if (D) nd_frei(D);
    if (K) n_kern_frei(K);
    free(vertrag_text);
    D = NULL;
    K = NULL;
    vertrag_text = NULL;
}

static bool anfang(const char *name, const char *vertrag, bool sendeweg, int abstuerze)
{
    ende();
    memset(&V, 0, sizeof V);
    memset(&M, 0, sizeof M);
    V.auto_upload = VD_UPLOAD;
    M.timer_s = -1;
    T = 0;
    kern_naechster = 0;
    sw_anzahl = 0;
    L.zeit_gueltig = L.wlan = L.versorgt = true;
    fprintf(P, "S %s\n", name);
    printf("Szenario %s\n", name);
    size_t len = 0;
    vertrag_text = datei_lesen(vertrag, &len);
    static n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.einstellungen_speichern = speichern;
    pf.matter_zuruecksetzen = zuruecksetzen;
    pf.system_info = system_info;
    if (sendeweg) pf.sendeweg.ausfuehren = sw_ausfuehren;
    char f[200] = "";
    K = vertrag_text ? n_kern_neu(vertrag_text, len, "1a" /* Stufen sperren nichts mehr, nur der Parameter bleibt */, &pf, W0, f, sizeof f) : NULL;
    PRUEFE(K != NULL, "Kern startet nicht: %s", vertrag_text ? f : "Vertrag fehlt");
    if (!K) return false;
    for (int i = 0; i < abstuerze; i++) n_kern_bootschutz_start(K, W0, true, "Test");
    D = nd_neu(0);
    return D != NULL;
}

static void druecken(uint16_t code)
{
    vd_druck(code);
    takt(300);
}

static void zustand_melden(void)
{
    const char *z = nk_zustand_text(K);
    const n_wert_t *ph = &K->wert[RP_W_BEREITSCHAFT_PHASE];
    fprintf(P, "Z %s %s %u\n", z ? z : "-", ph->art == NW_TEXT ? ph->t : "-", vp(DW_VP_PILLE_L));
}

// Erwarteter Hinweis zum Ablehnungsgrund des Kerns (unabhängig von n_dwin.c aus dem Grundtext), für die
// Hinweiszeile (Soll, Info) oder die Haupttaste (Maschine)
static int erwartet(int art, bool taste, bool *frei)
{
    char g[240] = "";
    *frei = na_verfuegbarkeit(K, art, "lokal", nk_zustand_text(K), g, sizeof g);
    if (*frei) return -1;
    if (!strncmp(g, "Weg noch unbekannt", 18)) return taste ? DW_HAUPTTASTE_WEG : DW_HINWEIS_WEG;
    if (!strcmp(g, NA_SICHER_SOLLWERT_GRUND) || !strcmp(g, NA_SICHER_GRUND))
        return taste ? DW_HAUPTTASTE_GESPERRT : DW_HINWEIS_SICHER;
    if (!strcmp(g, "Maschine aus")) return taste ? DW_HAUPTTASTE_MASCHINE_AUS : DW_HINWEIS_MASCHINE_AUS;
    if (!strcmp(g, "läuft schon")) return taste ? DW_HAUPTTASTE_LAEUFT : DW_HINWEIS_LAEUFT;
    return taste ? DW_HAUPTTASTE_GESPERRT : DW_HINWEIS_GESPERRT;   // gesperrt, Fehler aktiv, anderes
}

// Taste einer abgelehnten Absicht: Hinweis muss zum Grund des Kerns passen
static void abgelehnt(uint16_t code, int art, bool taste, const char *was)
{
    bool frei;
    int h = erwartet(art, taste, &frei);
    PRUEFE(!frei, "%s: Absicht wäre frei", was);
    druecken(code);
    uint16_t ist = vp(taste ? DW_VP_HAUPTTASTE : DW_VP_HINWEIS);
    PRUEFE(ist == h, "%s: %s %u, erwartet %d", was, taste ? "Haupttaste" : "Hinweis", ist, h);
}

// Regeln setzen wie aus dem Web (PUT /api/v1/regeln)
static void regeln(const char *json)
{
    n_json_t j;
    nj_init(&j, 256);
    int st = n_kern_api(K, "PUT", "/api/v1/regeln", NULL, json, strlen(json), "web", &j);
    PRUEFE(st == 200, "Regeln %s: Status %d (%s)", json, st, j.fehler ? "" : j.p);
    nj_frei(&j);
}

// Uhrzeit des Kerns plus min Minuten als „HH:MM“ (der Test rechnet in UTC)
static void uhrzeit_plus(int min, char *t, size_t max)
{
    time_t s = (time_t)(K->ms / 1000) + 60 * min;
    struct tm tm;
    gmtime_r(&s, &tm);
    snprintf(t, max, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

static void nachtfenster(int von_min, int bis_min)
{
    char von[8], bis[8], json[120];
    uhrzeit_plus(von_min, von, sizeof von);
    uhrzeit_plus(bis_min, bis, sizeof bis);
    snprintf(json, sizeof json, "{\"anzeige.nacht_von\":\"%s\",\"anzeige.nacht_bis\":\"%s\"}", von, bis);
    regeln(json);
}

static int hell(void) { return vp(DW_VP_HELLIGKEIT) >> 8; }   // aktiv, je Satz in % oder Stufen (Rest prüft dwin_pruefen.py)

static bool meldung_da(uint16_t icon)
{
    for (int i = 0; i < DW_STELLEN_MELDUNG; i++)
        if (vp((uint16_t)(DW_VP_MELDUNG + i)) == icon) return true;
    return false;
}

// ------------------------------------------------------------------ Szenarien
static void ohne_maschine(const char *vertrag)
{
    if (!anfang("ohne_maschine", vertrag, true, 0)) return;
    L.zeit_gueltig = false;
    L.wlan = false;
    takt(1000);
    PRUEFE(V.seite == DW_SEITE_VERBINDEN, "Start: Seite %d, erwartet Verbinden", V.seite);
    PRUEFE(vp(DW_VP_FORTSCHRITT) >= 2 && vp(DW_VP_FORTSCHRITT) <= 4, "Fortschritt nach 1 s: %u", vp(DW_VP_FORTSCHRITT));
    GLEICH(UHR_HH, DW_UHR_HH_STRICH);   // Zeit ungültig: „––:––“
    GLEICH(UHR_MM, DW_UHR_MM_STRICH);
    GLEICH(VERBINDUNG, DW_VERBINDUNG_GETRENNT);
    takt(3000);
    PRUEFE(V.seite == DW_SEITE_KEINE_DATEN, "nach 4 s ohne Rahmen: Seite %d, erwartet keine Daten", V.seite);
    GLEICH(KD_HH, DW_UHR_HH_STRICH);   // noch nie Daten
    GLEICH(FORTSCHRITT, DW_FORTSCHRITT_STUFEN);
    L.versorgt = false;
    takt(200);
    PRUEFE(V.seite == DW_SEITE_AUS, "ohne Strom von der Maschine: Seite %d, erwartet aus", V.seite);
    // Maschine aus: Einschalten hat einen Weg und ist frei, es geht an den Sendeweg
    druecken(DW_TASTE_EINSCHALTEN);
    PRUEFE(sw_anzahl == 1 && !strcmp(sw_art, "ein"), "Einschalten geht an den Sendeweg (%d %s)", sw_anzahl, sw_art);
    GLEICH(HAUPTTASTE, DW_HAUPTTASTE_SCHALTET_EIN);
    zustand_melden();
}

static void maschine_laeuft(const char *vertrag)
{
    if (!anfang("maschine_laeuft", vertrag, true, 0)) return;
    M.an = true;
    M.kaffee = 93;
    M.dampf = 124;
    M.soll_kaffee = 96;
    M.soll_dampf = 124;
    takt(3000);
    PRUEFE(strcmp(K->verbindung, "ok") == 0, "Verbindung %s", K->verbindung);
    PRUEFE(V.seite == DW_SEITE_MASCHINE, "Seite %d, erwartet Maschine", V.seite);
    zustand_melden();
    UHR(UHR_HH, UHR_MM, UHR_HH, UHR_MM, 8, 42);
    UHR(SB_HH, SB_MM, SB_HH, SB_MM, 8, 42);
    GLEICH(VERBINDUNG, DW_VERBINDUNG_VERBUNDEN);
    PRUEFE(vp(DW_VP_HELLIGKEIT) == HELL_WORT(100), "Helligkeit Tag 100 %%, ist 0x%04X", vp(DW_VP_HELLIGKEIT));
    IST(KAFFEE_IST, 93);
    IST(DAMPF_IST, 124);
    GLEICH(KAFFEE_SOLL_K, soll_k(96));
    GLEICH(DAMPF_SOLL_K, soll_k(124));
    PAAR(SHOT_TEMP_A, SHOT_TEMP_B, SHOT_TEMP_A, SHOT_TEMP_B, 93);
    // Kaffee heizt bekannt nicht (VP 1016 = 0) und unter dem Soll; Dampf 124 = Soll: die Maschine meldet das Soll
    GLEICH(KAFFEE_ZUSATZ, DW_ZUSATZ_LEER);
    GLEICH(DAMPF_ZUSATZ, DW_ZUSATZ_AM_SOLL);
    PRUEFE(vp(DW_VP_KAFFEE_BALKEN) == 19 * DW_BALKEN_KAFFEE_STUFEN / 20 && vp(DW_VP_DAMPF_BALKEN) == DW_BALKEN_DAMPF_STUFEN,
           "Balken 93/96 und 124/124: %u %u", vp(DW_VP_KAFFEE_BALKEN), vp(DW_VP_DAMPF_BALKEN));
    GLEICH(HAUPTTASTE, DW_HAUPTTASTE_STANDBY);
    GLEICH(SPERRE, DW_SCHALTER_AUS);
    PRUEFE(vp(DW_VP_DAMPFKESSEL) != DW_SCHALTER_GESPERRT, "Dampfkessel hat einen Weg (%u)", vp(DW_VP_DAMPFKESSEL));
    PAAR_STRICH(TIMER_A, TIMER_B, DW_TIMER_A_LEER, DW_TIMER_B_STRICH);   // kein Bezug bekannt
    PAAR(HEUTE_A, HEUTE_B, HEUTE_A, HEUTE_B, 0);                         // Zähler bekannt: „Heute 0 Bezüge“
    PAAR_STRICH(LETZTER_A, LETZTER_B, DW_LETZTER_A_LEER, DW_LETZTER_B_STRICH);
    PAAR_STRICH(LETZTER_SHOT_A, LETZTER_SHOT_B, DW_LETZTER_SHOT_A_LEER, DW_LETZTER_SHOT_B_STRICH);
    GLEICH(ZIEL_INFO, DW_ZIEL_INFO_OHNE);   // Zielfenster ab Werk nicht gesetzt
    // Wartungsintervalle ab Werk nicht gesetzt: Verweis auf die App statt „alles in Ordnung“, keine Taste „Erledigt“
    GLEICH(WARTUNG, DW_WARTUNG_FESTLEGEN);
    GLEICH(ERLEDIGT, DW_ERLEDIGT_LEER);
    GLEICH(AUSSEHEN, DW_AUSSEHEN_A);
    GLEICH(SB_HINWEIS, DW_SB_HINWEIS_WECKEN);   // Maschine läuft: Einschalten ist nicht frei
    PRUEFE(vp(DW_VP_MELDUNG) < DW_MELDUNG_ANZAHL, "Meldungszeile im Satz");
    M.kaffee = 96;
    takt(1000);
    GLEICH(KAFFEE_ZUSATZ, DW_ZUSATZ_AM_SOLL);
    IST(KAFFEE_IST, 96);
    M.kaffee = 93;
    takt(1000);
    GLEICH(KAFFEE_ZUSATZ, DW_ZUSATZ_LEER);

    // Navigation: Leiste, Blätter der Seite Soll (das zuletzt gewählte bleibt), Antippen einer Temperatur
    druecken(DW_TASTE_NAV_SOLL);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE, "nav_soll: Seite %d", V.seite);
    SOLL(96);
    GLEICH(HINWEIS, DW_HINWEIS_BEREICH_KAFFEE);
    druecken(DW_TASTE_BLATT_DAMPF);
    PRUEFE(V.seite == DW_SEITE_SOLL_DAMPF, "blatt_dampf: Seite %d", V.seite);
    SOLL(124);
    GLEICH(HINWEIS, DW_HINWEIS_BEREICH_DAMPF);
    druecken(DW_TASTE_NAV_INFO);
    PRUEFE(V.seite == DW_SEITE_INFO, "nav_info: Seite %d", V.seite);
    GLEICH(HINWEIS, DW_HINWEIS_LEER);
    druecken(DW_TASTE_NAV_SOLL);
    PRUEFE(V.seite == DW_SEITE_SOLL_DAMPF, "nav_soll merkt das Blatt Dampf: Seite %d", V.seite);
    druecken(DW_TASTE_NAV_MASCHINE);
    PRUEFE(V.seite == DW_SEITE_MASCHINE, "nav_maschine: Seite %d", V.seite);
    druecken(DW_TASTE_KARTE_KAFFEE);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE, "Karte Kaffee: Seite %d", V.seite);
    druecken(DW_TASTE_NAV_MASCHINE);
    druecken(DW_TASTE_KARTE_DAMPF);
    PRUEFE(V.seite == DW_SEITE_SOLL_DAMPF, "Karte Dampf: Seite %d", V.seite);
    druecken(DW_TASTE_BLATT_KAFFEE);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE, "blatt_kaffee: Seite %d", V.seite);
    druecken(DW_TASTE_NAV_MASCHINE);

    // Haupttaste mit Weg geht an den Sendeweg, solange offen „Geht in Standby …“
    druecken(DW_TASTE_HAUPTTASTE);
    PRUEFE(sw_anzahl == 1 && !strcmp(sw_art, "standby"), "Standby geht an den Sendeweg (%d %s)", sw_anzahl, sw_art);
    GLEICH(HAUPTTASTE, DW_HAUPTTASTE_GEHT_STANDBY);
    takt(12000);   // ohne Bestätigung gescheitert: 4 s der Grund auf der Taste, dann wieder Standby
    takt(4100);
    GLEICH(HAUPTTASTE, DW_HAUPTTASTE_STANDBY);

    // Sperre (intern, lokal): erledigt sofort, kein bleibendes „erledigt“
    druecken(DW_TASTE_NAV_INFO);
    druecken(DW_TASTE_SPERRE);
    PRUEFE(K->sperre, "Sperre an");
    GLEICH(SPERRE, DW_SCHALTER_AN);
    GLEICH(HINWEIS, DW_HINWEIS_LEER);
    takt(1100);
    PRUEFE(meldung_da(DW_MELDUNG_SPERRE), "Meldung „Fernbedienung gesperrt“ auf Info");
    druecken(DW_TASTE_NAV_MASCHINE);
    abgelehnt(DW_TASTE_HAUPTTASTE, RP_A_STANDBY, true, "Haupttaste bei Sperre");
    takt(4100);
    GLEICH(HAUPTTASTE, DW_HAUPTTASTE_STANDBY_AUS);
    druecken(DW_TASTE_SPERRE);
    PRUEFE(!K->sperre && vp(DW_VP_SPERRE) == DW_SCHALTER_AUS, "Sperre wieder aus");

    // Derselbe Druck kommt zweimal (T5L: Upload und Abfrage): genau eine Absicht
    nd_zaehler_t z0, z1;
    nd_zaehler(D, &z0);
    V.vp[DW_VP_TASTE] = DW_TASTE_SPERRE;
    vd_upload(DW_TASTE_SPERRE);
    vd_upload(DW_TASTE_SPERRE);   // dieselbe Meldung noch einmal, bevor N die Taste zurücksetzt
    takt(300);
    nd_zaehler(D, &z1);
    PRUEFE(K->sperre && z1.tasten == z0.tasten + 1 && z1.doppelt > z0.doppelt, "doppelte Meldung: eine Absicht");
    druecken(DW_TASTE_SPERRE);   // zweiter Druck nach der 0 zählt wieder
    PRUEFE(!K->sperre, "zweiter Druck nach der 0: Sperre wieder aus");

    // Geht das Rücksetzen der Taste verloren, wiederholt N es: Der nächste Druck zählt wieder
    V.taub = true;
    V.vp[DW_VP_TASTE] = DW_TASTE_SPERRE;
    vd_upload(DW_TASTE_SPERRE);
    takt(300);
    V.taub = false;
    PRUEFE(K->sperre && V.vp[DW_VP_TASTE] == DW_TASTE_SPERRE, "Rücksetzen verloren: Sperre an, Taste steht noch");
    takt(1000);
    PRUEFE(K->sperre && V.vp[DW_VP_TASTE] == 0, "Rücksetzen wiederholt, keine zweite Absicht");
    druecken(DW_TASTE_SPERRE);
    PRUEFE(!K->sperre, "nächster Druck zählt");

    // Ohne Auto-Upload findet die Abfrage (alle 100 ms) die Taste
    V.auto_upload = false;
    druecken(DW_TASTE_SPERRE);
    PRUEFE(K->sperre, "nur Abfrage: Sperre an");
    druecken(DW_TASTE_SPERRE);
    PRUEFE(!K->sperre, "nur Abfrage: Sperre aus");
    V.auto_upload = VD_UPLOAD;

#ifdef DW_T5
    // Quittung wie das Original sie schickt; falsche CRC oder ein Rahmen ohne CRC bewirken nichts
    static const uint8_t quittung[] = {0x5A, 0xA5, 0x05, 0x82, 0x4F, 0x4B, 0xA5, 0xEF};
    nd_zaehler(D, &z0);
    nd_rein(D, quittung, sizeof quittung, T);
    nd_zaehler(D, &z1);
    PRUEFE(z1.quittungen == z0.quittungen + 1 && z1.kaputt == z0.kaputt, "Quittung mit CRC gilt");
    uint8_t druck[11] = {0x5A, 0xA5, 0x08, 0x83, DW_VP_TASTE >> 8, DW_VP_TASTE & 0xFF, 0x01, DW_TASTE_SPERRE >> 8,
                         DW_TASTE_SPERRE & 0xFF};
    uint16_t c = vd_crc(druck + 3, 6);
    druck[9] = (uint8_t)(c & 0xFF);
    druck[10] = (uint8_t)(c >> 8 ^ 0x01);
    nd_rein(D, druck, sizeof druck, T);
    uint8_t ohne[9];
    memcpy(ohne, druck, sizeof ohne);
    ohne[2] = 0x06;
    nd_rein(D, ohne, sizeof ohne, T);
    nd_zaehler(D, &z0);
    takt(300);
    PRUEFE(!K->sperre && z0.kaputt == z1.kaputt + 2 && z0.rahmen == z1.rahmen, "falsche oder fehlende CRC bewirkt nichts");
    druck[10] ^= 0x01;   // Gegenprobe: mit richtiger CRC zählt derselbe Rahmen
    nd_rein(D, druck, sizeof druck, T);
    takt(300);
    PRUEFE(K->sperre, "derselbe Rahmen mit richtiger CRC: Sperre an");
    druecken(DW_TASTE_SPERRE);
    PRUEFE(!K->sperre, "Sperre wieder aus");
#endif

    // Regelmäßiger Abgleich alle 5 s: Felder und Helligkeit ja, Seitenwechsel nein (kein Neuzeichnen derselben Seite)
    takt(4100);   // Hinweise abgelaufen, damit sich während der Prüfung nichts ändert
    int wechsel = V.wechsel;
    V.vp[DW_VP_HELLIGKEIT] = 0x6464;   // als hätte das DWIN unbemerkt neu gestartet
    nd_zaehler(D, &z0);
    takt(11000);
    nd_zaehler(D, &z1);
    PRUEFE(vp(DW_VP_HELLIGKEIT) == HELL_WORT(100), "regelmäßiger Abgleich: Helligkeit 0x%04X", vp(DW_VP_HELLIGKEIT));
    PRUEFE(z1.abgleiche >= z0.abgleiche + 2 && V.wechsel == wechsel,
           "regelmäßiger Abgleich ohne Seitenwechsel (%u Abgleiche, %d Wechsel)", z1.abgleiche - z0.abgleiche,
           V.wechsel - wechsel);

    // DWIN startet neu (Seite 0, Anfangswerte): N gleicht alles wieder ab
    uint16_t vorher[FELD_WORTE];
    memcpy(vorher, &V.vp[DW_VP_UHR_HH], sizeof vorher);
    int seite = V.seite;
    for (int i = 0; i < FELD_WORTE; i++) V.vp[DW_VP_UHR_HH + i] = 0;
    V.seite = DW_SEITE_VERBINDEN;
    V.vp[DW_VP_HELLIGKEIT] = 0x6464;   // Grundeinstellung des DWIN nach dem Einschalten
    nd_zaehler(D, &z0);
    takt(1500);
    nd_zaehler(D, &z1);
    PRUEFE(V.seite == seite, "nach DWIN-Neustart: Seite %d, erwartet %d", V.seite, seite);
    PRUEFE(vp(DW_VP_HELLIGKEIT) == HELL_WORT(100), "nach DWIN-Neustart: Helligkeit 0x%04X", vp(DW_VP_HELLIGKEIT));
    PRUEFE(memcmp(vorher, &V.vp[DW_VP_UHR_HH], sizeof vorher) == 0, "nach DWIN-Neustart: alle Felder wieder gleich");
    PRUEFE(z1.abweichungen > z0.abweichungen, "Neustart über die Seite erkannt");

    // DWIN schweigt 2 s (Kabel), dann wieder da: voller Abgleich
    V.stumm = true;
    takt(2000);
    for (int i = 0; i < FELD_WORTE; i++) V.vp[DW_VP_UHR_HH + i] = 0;
    V.stumm = false;
    takt(600);
    PRUEFE(memcmp(vorher, &V.vp[DW_VP_UHR_HH], sizeof vorher) == 0, "nach Stille: alle Felder wieder gleich");

    // Fehler der Maschine: Vollbild mit Klartext, Handlung und Nummer aus der Fehlertabelle des Protokolls
    M.fehler = 1;
    takt(600);
    PRUEFE(V.seite == DW_SEITE_FEHLER, "Fehler: Seite %d", V.seite);
    GLEICH(FEHLER_TITEL, DW_FEHLER_TITEL_M_1);
    GLEICH(FEHLER_TUN, DW_FEHLER_TUN_M_1);
    PRUEFE(vp(DW_VP_NUMMER_A) == DW_NUMMER_A_CODE && vp(DW_VP_NUMMER_B) == DW_NUMMER_B_B0_AB + 1, "Nummer 1: %u %u",
           vp(DW_VP_NUMMER_A), vp(DW_VP_NUMMER_B));
    GLEICH(PILLE_L, DW_PILLE_L_FEHLER);
    zustand_melden();
    M.fehler = 42;   // nicht in der Fehlertabelle: „Unbekannter Fehler“, allgemeine Handlung, Nummer 42
    takt(600);
    GLEICH(FEHLER_TITEL, DW_FEHLER_TITEL_UNBEKANNT);
    GLEICH(FEHLER_TUN, DW_FEHLER_TUN_ALLGEMEIN);
    PAAR(NUMMER_A, NUMMER_B, NUMMER_A, NUMMER_B, 42);
    M.fehler = 0;
    takt(600);
    PRUEFE(V.seite == DW_SEITE_MASCHINE, "Fehler weg: zurück zur Seite Maschine, ist %d", V.seite);

    // Maschine verstummt: keine Daten mit der Uhrzeit der letzten Daten
    int64_t letzte = K->ms;
    M.an = false;
    takt(5000);
    PRUEFE(V.seite == DW_SEITE_KEINE_DATEN, "Maschine verstummt: Seite %d", V.seite);
    time_t sek = (time_t)(letzte / 1000);
    struct tm tm;
    gmtime_r(&sek, &tm);
    PRUEFE(vp(DW_VP_KD_HH) == DW_UHR_HH_B0_AB + tm.tm_hour &&
               (vp(DW_VP_KD_MM) == DW_UHR_MM_B0_AB + tm.tm_min || vp(DW_VP_KD_MM) == DW_UHR_MM_B0_AB + tm.tm_min - 1),
           "letzte Daten um %02d:%02d, angezeigt %u:%u", tm.tm_hour, tm.tm_min, vp(DW_VP_KD_HH), vp(DW_VP_KD_MM));
    zustand_melden();
    PRUEFE(V.unzulaessig == 0, "DWIN-Modell: %d unzulässige Rahmen von N", V.unzulaessig);
}

static void sicherer_modus(const char *vertrag, const char *demo)
{
    if (!anfang("sicherer_modus", vertrag, true, 3)) return;
    PRUEFE(K->bs_aktiv, "sicherer Modus aktiv");
    M.an = true;
    M.kaffee = 95;
    M.dampf = 120;
    M.soll_kaffee = 96;
    M.soll_dampf = 124;
    takt(3000);
    druecken(DW_TASTE_NAV_SOLL);
    GLEICH(HINWEIS, DW_HINWEIS_SICHER);
    abgelehnt(DW_TASTE_KAFFEE_PLUS, RP_A_SOLL_KAFFEE, false, "Kaffee + im sicheren Modus");
    takt(1100);
    PRUEFE(meldung_da(DW_MELDUNG_BOOTSCHUTZ), "Meldung „Sicherer Modus nach Neustarts“ auf Info");
    druecken(DW_TASTE_SPERRE);
    PRUEFE(K->sperre, "sicherer Modus: Sperre am Gerät geht");
    takt(4100);
    GLEICH(HINWEIS, DW_HINWEIS_SICHER);

    if (!anfang("sicherer_modus_demo", demo, true, 3)) return;
    M.an = true;
    M.kaffee = 95;
    M.dampf = 120;
    M.soll_kaffee = 96;
    M.soll_dampf = 124;
    takt(3000);
    druecken(DW_TASTE_NAV_SOLL);
    abgelehnt(DW_TASTE_KAFFEE_PLUS, RP_A_SOLL_KAFFEE, false, "Kaffee + im sicheren Modus (Demo-Protokoll)");
    SOLL(96);   // kein Entwurf
    druecken(DW_TASTE_BLATT_DAMPF);
    PRUEFE(vp(DW_VP_DAMPFKESSEL) != DW_SCHALTER_GESPERRT, "Dampfkessel am Gerät bleibt im sicheren Modus bedienbar (%u)",
           vp(DW_VP_DAMPFKESSEL));
}

static void demo_bedienung(const char *demo)
{
    if (!anfang("demo_bedienung", demo, true, 0)) return;
    M.an = true;
    M.kaffee = 93;
    M.dampf = 124;
    M.soll_kaffee = 96;
    M.soll_dampf = 124;
    M.w1016 = 0x0001;   // Kaffeekessel heizt (Demo-Annahme Bit 0)
    M.w1010 = 0x0004;   // Dampfkessel an (Bit 2)
    takt(3000);
    PRUEFE(V.seite == DW_SEITE_MASCHINE, "Demo: Seite %d", V.seite);
    zustand_melden();
    GLEICH(KAFFEE_ZUSATZ, DW_ZUSATZ_HEIZT_KAFFEE);
    GLEICH(DAMPF_ZUSATZ, DW_ZUSATZ_AM_SOLL);
    GLEICH(DAMPFKESSEL, DW_SCHALTER_AN);
    GLEICH(HAUPTTASTE, DW_HAUPTTASTE_STANDBY);

    // Sollwert: drei Mal +, Entwurf, nach 1,5 s Absicht, „Wird übernommen …“, Bestätigung durch die Maschine
    druecken(DW_TASTE_NAV_SOLL);
    druecken(DW_TASTE_KAFFEE_PLUS);
    druecken(DW_TASTE_KAFFEE_PLUS);
    druecken(DW_TASTE_KAFFEE_PLUS);
    SOLL(98);
    PRUEFE(sw_anzahl == 0, "Entwurf: noch keine Absicht");
    takt(1600);
    PRUEFE(sw_anzahl == 1 && !strcmp(sw_art, "soll_kaffee") && sw_wert == 98, "Absicht soll_kaffee 98");
    SOLL(98);   // ausstehend: das Ziel
    GLEICH(HINWEIS, DW_HINWEIS_AUSSTEHEND);
    M.soll_kaffee = 98;
    takt(600);
    SOLL(98);
    GLEICH(HINWEIS, DW_HINWEIS_BEREICH_KAFFEE);   // erledigt: kein eigenes „erledigt“, der Bereich steht wieder da
    GLEICH(KAFFEE_SOLL_K, soll_k(98));

    // Grenze aus dem Protokoll (Dampf 117…126) und gescheiterte Absicht: zurück zum bestätigten Wert
    druecken(DW_TASTE_BLATT_DAMPF);
    for (int i = 0; i < 4; i++) druecken(DW_TASTE_DAMPF_PLUS);
    SOLL(126);   // nicht 128
    takt(1600);
    PRUEFE(sw_anzahl == 2 && !strcmp(sw_art, "soll_dampf") && sw_wert == 126, "Absicht soll_dampf 126");
    takt(10500);
    GLEICH(HINWEIS, DW_HINWEIS_GESCHEITERT);
    SOLL(124);
    takt(4100);
    GLEICH(HINWEIS, DW_HINWEIS_BEREICH_DAMPF);   // der Hinweis verschwindet von selbst

    // Zwei Entwürfe in Folge: der neuere ersetzt den älteren ohne „gescheitert“
    druecken(DW_TASTE_BLATT_KAFFEE);
    druecken(DW_TASTE_KAFFEE_MINUS);
    takt(1600);
    druecken(DW_TASTE_KAFFEE_MINUS);
    takt(1600);
    PRUEFE(sw_wert == 96 && vp(DW_VP_HINWEIS) == DW_HINWEIS_AUSSTEHEND, "zweiter Entwurf ersetzt den ersten (Hinweis %u)",
           vp(DW_VP_HINWEIS));
    M.soll_kaffee = 96;
    takt(600);
    GLEICH(HINWEIS, DW_HINWEIS_BEREICH_KAFFEE);

    // Die Maschine meldet noch 100 °C: zeigen ja, höher stellen nein, − führt auf 98
    M.soll_kaffee = 100;
    takt(600);
    PRUEFE(K->wert[RP_W_KESSEL_KAFFEE_SOLL].art == NW_ZAHL && K->wert[RP_W_KESSEL_KAFFEE_SOLL].z == 100, "100 °C nicht angezeigt");
    druecken(DW_TASTE_KAFFEE_PLUS);
    druecken(DW_TASTE_KAFFEE_MINUS);
    takt(1600);
    PRUEFE(sw_wert == 98, "von 100 °C auf %d", (int)sw_wert);
    M.soll_kaffee = 98;
    takt(600);
    M.soll_kaffee = 96;
    takt(600);

    // Eine neuere Absicht von außen (Web) ersetzt die ausstehende des DWIN: am Display kein „gescheitert“
    druecken(DW_TASTE_KAFFEE_PLUS);
    takt(1600);
    PRUEFE(sw_wert == 97 && vp(DW_VP_HINWEIS) == DW_HINWEIS_AUSSTEHEND, "DWIN-Absicht 97 ausstehend");
    n_json_t j;
    nj_init(&j, 256);
    const char *koerper = "{\"art\":\"soll_kaffee\",\"wert\":95}";
    int st = n_kern_api(K, "POST", "/api/v1/absicht", NULL, koerper, strlen(koerper), "web", &j);
    nj_frei(&j);
    PRUEFE(st == 202, "Web-Absicht angenommen (%d)", st);
    takt(300);
    GLEICH(HINWEIS, DW_HINWEIS_BEREICH_KAFFEE);
    M.soll_kaffee = 95;
    takt(600);
    SOLL(95);

    // Dampf − bis zur unteren Grenze aus dem Protokoll (117), dann bestätigt
    druecken(DW_TASTE_BLATT_DAMPF);
    for (int i = 0; i < 15; i++) druecken(DW_TASTE_DAMPF_MINUS);
    SOLL(117);   // nicht 116
    takt(1600);
    PRUEFE(!strcmp(sw_art, "soll_dampf") && sw_wert == 117, "Absicht soll_dampf 117 (%s %g)", sw_art, sw_wert);
    M.soll_dampf = 117;
    takt(600);
    SOLL(117);
    GLEICH(DAMPF_SOLL_K, soll_k(117));

    // Dampfkessel: Wert aus dampf.an, Schalter erst nach der Bestätigung, beide Richtungen
    druecken(DW_TASTE_DAMPFKESSEL);
    PRUEFE(!strcmp(sw_art, "dampfkessel") && sw_wert == 0 && vp(DW_VP_HINWEIS) == DW_HINWEIS_AUSSTEHEND,
           "Dampfkessel aus ausstehend (%s %g)", sw_art, sw_wert);
    GLEICH(DAMPFKESSEL, DW_SCHALTER_AN);   // vor der Bestätigung noch an
    M.w1010 &= (uint16_t)~0x0004;
    takt(600);
    PRUEFE(vp(DW_VP_DAMPFKESSEL) == DW_SCHALTER_AUS && vp(DW_VP_HINWEIS) == DW_HINWEIS_BEREICH_DAMPF,
           "Dampfkessel aus bestätigt");
    druecken(DW_TASTE_DAMPFKESSEL);
    PRUEFE(!strcmp(sw_art, "dampfkessel") && sw_wert == 1, "Dampfkessel an (%s %g)", sw_art, sw_wert);
    M.w1010 |= 0x0004;
    takt(600);
    GLEICH(DAMPFKESSEL, DW_SCHALTER_AN);

    // Bezug: Shot-Vollbild, Zeitleiste mit Zielfeld, danach 6 s Ergebnis und zurück zur gewählten Seite
    druecken(DW_TASTE_BLATT_KAFFEE);
    for (int s = 0; s <= 40; s++) {
        M.timer_s = s;
        takt(1000);
        if (s == 1) {
            PRUEFE(V.seite == DW_SEITE_SHOT, "Bezug: Shot-Vollbild, ist %d", V.seite);
            zustand_melden();
        }
        if (s == 5) {
            TIMER(5);
            PRUEFE(zeitleiste(0) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_LINKS, 1, DW_ZEITLEISTE_ZIEL_KEIN) &&
                       zeitleiste(5) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_MITTE, 0, DW_ZEITLEISTE_ZIEL_KEIN),
                   "Zeitleiste nach 5 s: %u %u", zeitleiste(0), zeitleiste(5));
        }
        if (s == 26) {
            GLEICH(ZIEL_INFO, DW_ZIEL_INFO_OHNE);   // Zielfenster nicht gesetzt: kein Zielfeld
            GLEICH(ZIEL_MARKE_VON, DW_ZIEL_MARKE_LEER);
            GLEICH(ZIEL_MARKE_BIS, DW_ZIEL_MARKE_LEER);
            PRUEFE(zeitleiste(27) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_MITTE, 0, DW_ZEITLEISTE_ZIEL_KEIN),
                   "ohne Zielfenster kein Zielfeld (%u)", zeitleiste(27));
            regeln("{\"shot.ziel_von_s\":25,\"shot.ziel_bis_s\":30,\"shot.warn_ab_s\":35}");
        }
        if (s == 27) {
            TIMER(27);
            GLEICH(ZIEL_INFO, DW_ZIEL_INFO_LEER);
            GLEICH(ZIEL_MARKE_VON, MARKE(25));   // Zahlen am Shot-Glas (Aussehen B)
            GLEICH(ZIEL_MARKE_BIS, MARKE(30));
            PRUEFE(zeitleiste(24) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_MITTE, 1, DW_ZEITLEISTE_ZIEL_KEIN) &&
                       zeitleiste(25) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_MITTE, 1, DW_ZEITLEISTE_ZIEL_ANFANG) &&
                       zeitleiste(27) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_MITTE, 0, DW_ZEITLEISTE_ZIEL_MITTE) &&
                       zeitleiste(29) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_MITTE, 0, DW_ZEITLEISTE_ZIEL_ENDE) &&
                       zeitleiste(30) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_MITTE, 0, DW_ZEITLEISTE_ZIEL_KEIN) &&
                       zeitleiste(39) == DW_ZEITLEISTE_WERT(DW_ZEITLEISTE_POS_RECHTS, 0, DW_ZEITLEISTE_ZIEL_KEIN),
                   "Zielfeld 25–30 s nach 27 s: %u %u %u %u %u %u", zeitleiste(24), zeitleiste(25), zeitleiste(27),
                   zeitleiste(29), zeitleiste(30), zeitleiste(39));
        }
        if (s == 40) TIMER(40);
    }
    M.timer_s = -1;
    takt(1000);
    PRUEFE(V.seite == DW_SEITE_ERGEBNIS, "nach dem Bezug: Ergebnis, ist %d", V.seite);
    GLEICH(URTEIL_GROSS, WARNUNG_GROSS);   // 40 s, Ziel 25–30 s, zu lang ab 35 s
    PRUEFE(vp(DW_VP_TIMER_A) == VORN(TIMER_A, 40) && vp(DW_VP_TIMER_B) >= ZIFFER(TIMER_B, 40) &&
               vp(DW_VP_TIMER_B) <= ZIFFER(TIMER_B, 42),
           "Ergebnis ~40 s: %u %u", vp(DW_VP_TIMER_A), vp(DW_VP_TIMER_B));
    takt(5500);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE, "6 s nach dem Bezug zurück zu Soll, ist %d", V.seite);
    GLEICH(HEUTE_A, DW_HEUTE_A_LEER);
    GLEICH(HEUTE_B, DW_HEUTE_B_EINS);   // „Heute 1 Bezug“
    PRUEFE(vp(DW_VP_LETZTER_A) == VORN(LETZTER_A, 40) && vp(DW_VP_URTEIL) == WARNUNG,
           "letzter Bezug ~40 s, zu lang: %u %u", vp(DW_VP_LETZTER_A), vp(DW_VP_URTEIL));

    // Zweiter Bezug im Ziel; Antippen schließt das Ergebnis sofort
    for (int s = 0; s <= 27; s++) {
        M.timer_s = s;
        takt(1000);
    }
    PAAR(LETZTER_SHOT_A, LETZTER_SHOT_B, LETZTER_SHOT_A, LETZTER_SHOT_B, 40);   // der vorige
    M.timer_s = -1;
    takt(1000);
    PRUEFE(V.seite == DW_SEITE_ERGEBNIS && vp(DW_VP_URTEIL_GROSS) == DW_URTEIL_GROSS_IM_ZIEL, "Ergebnis im Ziel (%d %u)",
           V.seite, vp(DW_VP_URTEIL_GROSS));
    druecken(DW_TASTE_ZURUECK);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE, "Antippen schließt das Ergebnis, ist %d", V.seite);

    // Ein Fehler geht dem Ergebnis vor
    for (int s = 0; s <= 20; s++) {
        M.timer_s = s;
        takt(1000);
    }
    M.timer_s = -1;
    takt(1000);
    PRUEFE(V.seite == DW_SEITE_ERGEBNIS, "drittes Ergebnis, ist %d", V.seite);
    M.fehler = 1;
    takt(600);
    PRUEFE(V.seite == DW_SEITE_FEHLER, "Fehler vor dem Ergebnis, ist %d", V.seite);
    M.fehler = 0;
    takt(6000);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE, "nach Fehler und Ergebnis zurück, ist %d", V.seite);

    // Wartung: gesetztes, fälliges Intervall gilt, „Erledigt“ setzt es zurück
    druecken(DW_TASTE_NAV_INFO);
    GLEICH(WARTUNG, DW_WARTUNG_FESTLEGEN);
    regeln("{\"wartung.rueckspuelen_bezuege\":1}");
    takt(2000);
    GLEICH(WARTUNG, DW_WARTUNG_RUECKSPUELEN);
    GLEICH(ERLEDIGT, DW_ERLEDIGT_FREI);
    druecken(DW_TASTE_WARTUNG_ERLEDIGT);
    takt(2000);
    PRUEFE(vp(DW_VP_WARTUNG) == DW_WARTUNG_FESTLEGEN && vp(DW_VP_ERLEDIGT) == DW_ERLEDIGT_LEER,
           "Rückspülen erledigt: %u %u", vp(DW_VP_WARTUNG), vp(DW_VP_ERLEDIGT));
    regeln("{\"wartung.rueckspuelen_bezuege\":null}");
    takt(2000);
    GLEICH(WARTUNG, DW_WARTUNG_FESTLEGEN);

    // Aussehen am Display: schreibt anzeige.aussehen; ein Satz, der noch nicht gebaut ist, sagt es und wirkt nicht
    int seite = V.seite;
    druecken(DW_TASTE_AUSSEHEN_B);
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.aussehen", "?"), "B"), "Aussehen B gesetzt");
    GLEICH(AUSSEHEN, DW_AUSSEHEN_B);
    if (!DW_AUSSEHEN_B_DA) {
        GLEICH(HINWEIS, DW_HINWEIS_SPAETER);
        PRUEFE(V.seite == seite, "Satz B nicht gebaut: Seite bleibt %d (ist %d)", seite, V.seite);
    }
    druecken(DW_TASTE_AUSSEHEN_A);
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.aussehen", "?"), "A") && vp(DW_VP_AUSSEHEN) == DW_AUSSEHEN_A,
           "Aussehen A gesetzt");
    PRUEFE(V.seite == DW_SEITE_INFO, "Aussehen A: Seite %d", V.seite);

    // Standby über die Haupttaste, Standby-Uhr, Antippen = Einschalten
    druecken(DW_TASTE_NAV_MASCHINE);
    druecken(DW_TASTE_HAUPTTASTE);
    PRUEFE(!strcmp(sw_art, "standby"), "Standby an den Sendeweg");
    M.w1010 |= 0x0001;
    takt(600);
    PRUEFE(V.seite == DW_SEITE_STANDBY, "Standby-Seite, ist %d", V.seite);
    zustand_melden();
    GLEICH(SB_HINWEIS, DW_SB_HINWEIS_EINSCHALTEN);
    GLEICH(PILLE_L, DW_PILLE_L_STANDBY);
    druecken(DW_TASTE_EINSCHALTEN);
    PRUEFE(!strcmp(sw_art, "ein"), "Antippen schaltet ein (%s)", sw_art);
    PRUEFE(V.seite == DW_SEITE_MASCHINE && vp(DW_VP_HAUPTTASTE) == DW_HAUPTTASTE_SCHALTET_EIN,
           "nach dem Antippen Maschine mit „Schaltet ein …“ (Seite %d, Taste %u)", V.seite, vp(DW_VP_HAUPTTASTE));
    M.w1010 &= (uint16_t)~0x0001;
    takt(600);
    PRUEFE(V.seite == DW_SEITE_MASCHINE && vp(DW_VP_HAUPTTASTE) == DW_HAUPTTASTE_STANDBY, "eingeschaltet: %d %u",
           V.seite, vp(DW_VP_HAUPTTASTE));

    // Standby ohne freies Einschalten (Sperre): Antippen zeigt Maschine mit dem Grund, nach 60 s wieder Standby
    druecken(DW_TASTE_HAUPTTASTE);
    M.w1010 |= 0x0001;
    takt(600);
    druecken(DW_TASTE_SPERRE);   // die Taste liegt auf Info; das Modell meldet jeden Code
    PRUEFE(K->sperre, "Sperre an");
    takt(4100);
    PRUEFE(V.seite == DW_SEITE_STANDBY, "Standby trotz Sperre, ist %d", V.seite);
    GLEICH(SB_HINWEIS, DW_SB_HINWEIS_WECKEN);
    druecken(DW_TASTE_EINSCHALTEN);
    PRUEFE(V.seite == DW_SEITE_MASCHINE && vp(DW_VP_HAUPTTASTE) == DW_HAUPTTASTE_GESPERRT,
           "gesperrt: Maschine mit Grund (Seite %d, Taste %u)", V.seite, vp(DW_VP_HAUPTTASTE));
    takt(4100);
    GLEICH(HAUPTTASTE, DW_HAUPTTASTE_EINSCHALTEN_AUS);
    takt(57000);
    PRUEFE(V.seite == DW_SEITE_STANDBY, "nach 60 s wieder Standby, ist %d", V.seite);
    druecken(DW_TASTE_SPERRE);
    PRUEFE(!K->sperre, "Sperre aus");
    druecken(DW_TASTE_EINSCHALTEN);
    M.w1010 &= (uint16_t)~0x0001;
    takt(600);

    // Zustandsabhängige Ablehnung: Ein läuft schon, bei Sperre gesperrt
    abgelehnt(DW_TASTE_EINSCHALTEN, RP_A_EIN, true, "Einschalten, obwohl sie läuft");
    GLEICH(HAUPTTASTE, DW_HAUPTTASTE_LAEUFT);
    takt(4100);
    int vor_sperre = sw_anzahl;
    druecken(DW_TASTE_SPERRE);
    abgelehnt(DW_TASTE_HAUPTTASTE, RP_A_STANDBY, true, "Standby bei Sperre");
    druecken(DW_TASTE_NAV_SOLL);
    abgelehnt(DW_TASTE_KAFFEE_PLUS, RP_A_SOLL_KAFFEE, false, "Kaffee + bei Sperre");
    abgelehnt(DW_TASTE_DAMPF_MINUS, RP_A_SOLL_DAMPF, false, "Dampf − bei Sperre");
    abgelehnt(DW_TASTE_DAMPFKESSEL, RP_A_DAMPFKESSEL, false, "Dampfkessel bei Sperre");
    PRUEFE(sw_anzahl == vor_sperre, "bei Sperre geht nichts an den Sendeweg (%d statt %d)", sw_anzahl, vor_sperre);
    takt(4100);
    PRUEFE(vp(DW_VP_HAUPTTASTE) == DW_HAUPTTASTE_STANDBY_AUS && vp(DW_VP_DAMPFKESSEL) == DW_SCHALTER_GESPERRT,
           "bei Sperre ausgegraut (%u %u)", vp(DW_VP_HAUPTTASTE), vp(DW_VP_DAMPFKESSEL));
    druecken(DW_TASTE_SPERRE);
    PRUEFE(V.unzulaessig == 0, "DWIN-Modell: %d unzulässige Rahmen von N", V.unzulaessig);
}

// Helligkeit: Tag und Nacht nach Regeln, Schoner nach anzeige.schoner_min ohne Bedienung, erste Berührung
// weckt nur, kein Schoner auf der Fehlerseite, ein Bezug zählt als Bedienung. Mit dem Demo-Protokoll, weil nur
// dort bezug.laeuft eine Quelle hat (im echten Protokoll noch offen).
static void helligkeit_schoner(const char *demo)
{
    if (!anfang("helligkeit", demo, false, 0)) return;
    M.an = true;
    M.kaffee = 93;
    M.dampf = 124;
    M.soll_kaffee = 96;
    M.soll_dampf = 124;
    takt(3000);
    PRUEFE(hell() == STUFE(100), "Tag: Helligkeit %d, erwartet 100", hell());
    regeln("{\"anzeige.schoner_min\":1}");
    takt(58000);   // 61 s ohne Taste
    PRUEFE(hell() == STUFE(40), "Schoner nach 1 min: Helligkeit %d, erwartet 40", hell());

    nd_zaehler_t a, b;
    nd_zaehler(D, &a);
    druecken(DW_TASTE_SPERRE);
    nd_zaehler(D, &b);
    PRUEFE(!K->sperre && b.geweckt == a.geweckt + 1 && b.tasten == a.tasten, "erste Berührung im Schoner weckt nur");
    PRUEFE(hell() == STUFE(100), "geweckt: Helligkeit %d, erwartet 100", hell());
    druecken(DW_TASTE_SPERRE);
    PRUEFE(K->sperre, "zweite Berührung wirkt");
    druecken(DW_TASTE_SPERRE);
    PRUEFE(!K->sperre, "Sperre wieder aus");

    takt(61000);
    PRUEFE(hell() == STUFE(40), "wieder Schoner, ist %d", hell());
    M.fehler = 3;
    takt(600);
    PRUEFE(V.seite == DW_SEITE_FEHLER && hell() == STUFE(100), "Fehlerseite ohne Schoner: Seite %d, Helligkeit %d", V.seite,
           hell());
    M.fehler = 0;
    takt(600);
    PRUEFE(hell() == STUFE(40), "Fehler weg: wieder Schoner, ist %d", hell());

    for (int s = 1; s <= 5; s++) {
        M.timer_s = s;
        takt(1000);
    }
    PRUEFE(V.seite == DW_SEITE_SHOT && hell() == STUFE(100), "Bezug weckt: Seite %d, Helligkeit %d", V.seite, hell());
    M.timer_s = -1;
    takt(50000);
    PRUEFE(hell() == STUFE(100), "50 s nach dem Bezug noch hell, ist %d", hell());
    takt(12000);
    PRUEFE(hell() == STUFE(40), "1 min nach dem Bezug Schoner, ist %d", hell());
    regeln("{\"anzeige.schoner_min\":10}");
    takt(300);
    PRUEFE(hell() == STUFE(100), "Schoner-Regel 10 min: wieder hell, ist %d", hell());
    regeln("{\"anzeige.schoner_min\":0}");
    takt(120000);
    PRUEFE(hell() == STUFE(100), "0 = aus: bleibt hell, ist %d", hell());
    regeln("{\"anzeige.schoner_min\":10}");
    takt(300);

    // Nacht ab der nächsten Minute (ohne Mitternacht); nachts dunkelt der Schoner nicht weiter, Tasten wirken sofort
    nachtfenster(1, 30);
    takt(300);
    PRUEFE(hell() == STUFE(100), "vor der Nacht hell, ist %d", hell());
    takt(61000);
    PRUEFE(hell() == STUFE(40), "Nacht: Helligkeit %d, erwartet 40", hell());
    nd_zaehler(D, &a);
    druecken(DW_TASTE_SPERRE);
    nd_zaehler(D, &b);
    PRUEFE(K->sperre && b.geweckt == a.geweckt, "nachts wirkt die erste Taste");
    druecken(DW_TASTE_SPERRE);
    L.zeit_gueltig = false;
    takt(300);
    PRUEFE(hell() == STUFE(100), "ohne gestellte Uhr gilt Tag, ist %d", hell());
    L.zeit_gueltig = true;
    // Fenster über Mitternacht (von > bis): drin, wenn nach „von“ oder vor „bis“
    nachtfenster(-20, -40);
    takt(300);
    PRUEFE(hell() == STUFE(40), "Fenster über Mitternacht, nach „von“: Nacht, ist %d", hell());
    nachtfenster(20, -40);
    takt(300);
    PRUEFE(hell() == STUFE(100), "Fenster über Mitternacht, zwischen „bis“ und „von“: Tag, ist %d", hell());
    PRUEFE(V.unzulaessig == 0, "DWIN-Modell: %d unzulässige Rahmen von N", V.unzulaessig);
}

// Aussehen (Regel anzeige.aussehen): Seite im Seitensatz des Aussehens, solange der Satz da ist, sonst Satz A.
// web.aussehen wirkt nicht auf das DWIN. Ungültige Werte lehnt die Web-API mit 400 und daten.felder ab.
static void aussehen(const char *demo)
{
    if (!anfang("aussehen", demo, false, 0)) return;
    PRUEFE(nd_aussehen_versatz("A", 7) == 0 && nd_aussehen_versatz("B", 7) == 20 && nd_aussehen_versatz("C", 7) == 40,
           "Versätze A/B/C mit allen Sätzen");
    PRUEFE(nd_aussehen_versatz("B", 1) == 0 && nd_aussehen_versatz("C", 3) == 0, "fehlender Satz: Satz A");
    PRUEFE(nd_aussehen_versatz("D", 7) == 0 && nd_aussehen_versatz("b", 7) == 0 && nd_aussehen_versatz("BB", 7) == 0 &&
               nd_aussehen_versatz("", 7) == 0 && nd_aussehen_versatz(NULL, 7) == 0,
           "unbekanntes Aussehen: Satz A");
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.aussehen", "?"), "A") && !strcmp(nk_regel_text(K, "web.aussehen", "?"), "B"),
           "Standard: Display Klar (A), App Crema (B)");
    M.an = true;
    M.kaffee = 93;
    M.dampf = 124;
    M.soll_kaffee = 96;
    M.soll_dampf = 124;
    takt(3000);
    PRUEFE(V.seite == DW_SEITE_MASCHINE, "Aussehen A: Seite %d, erwartet Maschine", V.seite);

    const int satz_b = DW_AUSSEHEN_B_DA ? DW_AUSSEHEN_B_VERSATZ : 0, satz_c = DW_AUSSEHEN_C_DA ? DW_AUSSEHEN_C_VERSATZ : 0;
    nd_zaehler_t a, b;
    nd_zaehler(D, &a);
    regeln("{\"anzeige.aussehen\":\"B\"}");
    takt(300);
    PRUEFE(V.seite == DW_SEITE_MASCHINE + satz_b && nd_seite(D) == V.seite, "Aussehen B: Seite %d, erwartet %d", V.seite,
           DW_SEITE_MASCHINE + satz_b);
    druecken(DW_TASTE_NAV_SOLL);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE + satz_b, "Aussehen B, Soll: Seite %d, erwartet %d", V.seite,
           DW_SEITE_SOLL_KAFFEE + satz_b);
    takt(6000);   // Seitenabfrage und regelmäßiger Abgleich: keine Abweichung durch den Versatz
    nd_zaehler(D, &b);
    PRUEFE(b.abweichungen == a.abweichungen, "Versatz gilt nicht als Abweichung (%u → %u)", a.abweichungen,
           b.abweichungen);
    regeln("{\"anzeige.aussehen\":\"C\"}");
    takt(300);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE + satz_c, "Aussehen C: Seite %d, erwartet %d", V.seite,
           DW_SEITE_SOLL_KAFFEE + satz_c);
    GLEICH(AUSSEHEN, DW_AUSSEHEN_C);
    int vorher = V.seite, wechsel = V.wechsel;
    regeln("{\"web.aussehen\":\"A\"}");
    takt(1000);
    PRUEFE(V.seite == vorher && V.wechsel == wechsel, "web.aussehen wirkt nicht auf das DWIN (Seite %d)", V.seite);

    static const char *const FALSCH[] = {"{\"anzeige.aussehen\":\"D\"}", "{\"anzeige.aussehen\":\"b\"}",
                                         "{\"anzeige.aussehen\":1}", "{\"web.aussehen\":\"\"}"};
    for (size_t i = 0; i < sizeof FALSCH / sizeof FALSCH[0]; i++) {
        n_json_t j;
        nj_init(&j, 256);
        int st = n_kern_api(K, "PUT", "/api/v1/regeln", NULL, FALSCH[i], strlen(FALSCH[i]), "web", &j);
        const char *id = strstr(FALSCH[i], "web.") ? "\"web.aussehen\"" : "\"anzeige.aussehen\"";
        const char *felder = j.fehler ? NULL : strstr(j.p, "\"felder\"");
        PRUEFE(st == 400 && felder && strstr(felder, id), "%s: Status %d (%s)", FALSCH[i], st, j.fehler ? "" : j.p);
        nj_frei(&j);
    }
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.aussehen", "?"), "C") && !strcmp(nk_regel_text(K, "web.aussehen", "?"), "A"),
           "abgelehnte Werte ändern nichts");
    regeln("{\"anzeige.aussehen\":\"A\"}");
    takt(300);
    PRUEFE(V.seite == DW_SEITE_SOLL_KAFFEE, "zurück auf A: Seite %d, erwartet Soll Kaffee", V.seite);
    PRUEFE(V.unzulaessig == 0, "DWIN-Modell: %d unzulässige Rahmen von N", V.unzulaessig);
}

// Jeder Code aus dwin.yaml wird erkannt; ein fremder Code nicht
// 0x0014 taugt auf diesem Display nichts (immer 0). Beim Start stimmt die 0 zufällig („Verbinden“ ist Seite 0); N darf
// danach trotzdem nicht jede Sekunde alles samt Seite neu schreiben (Flackern).
static void seite_unbrauchbar(const char *vertrag)
{
    if (!anfang("seite_unbrauchbar", vertrag, false, 0)) return;
    V.seite_null = true;
    takt(2500);   // Maschine schweigt noch: Seite „Verbinden“, die Abfrage sieht die richtige 0
    PRUEFE(V.seite == DW_SEITE_VERBINDEN, "Start auf Verbinden, ist %d", V.seite);
    M.an = true;
    M.kaffee = 90;
    M.dampf = 120;
    M.soll_kaffee = 93;
    M.soll_dampf = 123;
    takt(2000);
    druecken(DW_TASTE_NAV_INFO);
    PRUEFE(V.seite == DW_SEITE_INFO, "Seite Info, ist %d", V.seite);
    takt(1000);
    int wechsel = V.wechsel;
    nd_zaehler_t z;
    takt(12000);
    nd_zaehler(D, &z);
    PRUEFE(V.wechsel == wechsel && z.abweichungen == 0, "0x0014 immer 0: %d Seitenwechsel, %u Abweichungen, erwartet 0",
           V.wechsel - wechsel, z.abweichungen);
    PRUEFE(V.seite == DW_SEITE_INFO, "Seite bleibt Info, ist %d", V.seite);
}

static void tastencodes(const char *vertrag, int n, char **codes)
{
    if (!anfang("tastencodes", vertrag, false, 0)) return;
    M.an = true;
    M.kaffee = 90;
    M.dampf = 120;
    M.soll_kaffee = 96;
    M.soll_dampf = 124;
    takt(3000);
    for (int i = 0; i < n + 1; i++) {
        uint16_t code = i < n ? (uint16_t)strtoul(codes[i], NULL, 0) : 0x7777;
        nd_zaehler_t a, b;
        nd_zaehler(D, &a);
        druecken(code);
        nd_zaehler(D, &b);
        bool behandelt = b.tasten == a.tasten + 1 && b.unbekannt == a.unbekannt && nd_taste_bekannt(code);
        if (i < n) fprintf(P, "T 0x%04X %s\n", code, behandelt ? "behandelt" : "unbekannt");
        else PRUEFE(!behandelt && b.unbekannt == a.unbekannt + 1, "fremder Code 0x7777 darf nicht als behandelt gelten");
    }
}

#ifdef DW_SEITE_ZIEL
// Shot-Ziel am Display (n_dwin.c „Shot-Ziel am Display“): Seite, − und + mit Mitziehen, Grenze, Entwurf, laufender Bezug
#define ZIEL_IST(feld, n) PAAR(ZIEL_##feld##_A, ZIEL_##feld##_B, ZIEL_ZAHL_A, ZIEL_ZAHL_B, n)
static void ziel_gilt(int zeile, double von, double bis, double warn)
{
    static const char *const R[3] = {"shot.ziel_von_s", "shot.ziel_bis_s", "shot.warn_ab_s"};
    const double soll[3] = {von, bis, warn};
    for (int i = 0; i < 3; i++) {
        double w = nk_regel_zahl(K, R[i], NAN);
        pruefe(w == soll[i] || (isnan(w) && isnan(soll[i])), zeile, "%s = %g, erwartet %g", R[i], w, soll[i]);
    }
}
#define GILT(von, bis, warn) ziel_gilt(__LINE__, von, bis, warn)

// Band auf den Stellen von … bis − 1, sonst nirgends; Skala und Zahlen am Glas dazu
static void band_ist(int zeile, int skala_soll, int ab, int zu, long von, long bis)
{
    pruefe(vp(DW_VP_SKALA) == skala_soll, zeile, "Skala %u, erwartet %d", vp(DW_VP_SKALA), skala_soll);
    for (int i = 0; i < DW_STELLEN_ZEITLEISTE; i++) {
        bool drin = zeitleiste(i) % 5 != DW_ZEITLEISTE_ZIEL_KEIN;
        pruefe(drin == (i >= ab && i < zu), zeile, "Stelle %d %s im Band %d–%d", i, drin ? "ist" : "fehlt", ab, zu);
    }
    int ton = (skala_soll == DW_SKALA_LANG ? DW_ZIEL_MARKE_TON_LANG : DW_ZIEL_MARKE_TON_KURZ) * DW_ZIEL_MARKE_JE_TON;
    pruefe(vp(DW_VP_ZIEL_MARKE_VON) == ton + MARKE(von) && vp(DW_VP_ZIEL_MARKE_BIS) == ton + MARKE(bis), zeile,
           "Zahlen am Glas %u/%u, erwartet %ld und %ld", vp(DW_VP_ZIEL_MARKE_VON), vp(DW_VP_ZIEL_MARKE_BIS), von, bis);
}
#define BAND(skala_soll, ab, zu, von, bis) band_ist(__LINE__, skala_soll, ab, zu, von, bis)

static void shot_ziel(const char *demo)
{
    if (!anfang("shot_ziel", demo, true, 0)) return;
    M.an = true;
    M.kaffee = 93;
    M.dampf = 124;
    M.soll_kaffee = 96;
    M.soll_dampf = 124;
    takt(3000);
    druecken(DW_TASTE_NAV_INFO);
    druecken(DW_TASTE_ZIEL);
    PRUEFE(V.seite == DW_SEITE_ZIEL, "Shot-Ziel geöffnet, ist Seite %d", V.seite);
    // Ab Werk nicht gesetzt: „–“, das Display schlägt nichts vor
    PAAR_STRICH(ZIEL_VON_A, ZIEL_VON_B, DW_ZIEL_ZAHL_A_LEER, DW_ZIEL_ZAHL_B_STRICH);
    druecken(DW_TASTE_ZIEL_VON_PLUS);
    GLEICH(HINWEIS, DW_HINWEIS_ZIEL_APP);
    takt(2000);
    GILT(NAN, NAN, NAN);
    // Schritte sammeln, 1,5 s nach dem letzten Tippen gilt der Entwurf
    regeln("{\"shot.ziel_von_s\":28,\"shot.ziel_bis_s\":30,\"shot.warn_ab_s\":32}");
    takt(4100);
    GLEICH(HINWEIS, DW_HINWEIS_LEER);
    druecken(DW_TASTE_ZIEL_VON_PLUS);
    ZIEL_IST(VON, 29);
    GLEICH(HINWEIS, DW_HINWEIS_LEER);
    druecken(DW_TASTE_ZIEL_VON_PLUS);
    ZIEL_IST(VON, 30);   // zieht „bis“ mit, sichtbar in Zahl und Hinweis
    ZIEL_IST(BIS, 31);
    ZIEL_IST(WARN, 32);
    GLEICH(HINWEIS, DW_HINWEIS_ZIEL_MIT);
    GILT(28, 30, 32);
    uint32_t vorher = K->journal_id;
    takt(1600);
    GILT(30, 31, 32);
    PRUEFE(K->journal_id == vorher + 1, "ein Aufruf für alle Tipps (%u)", (unsigned)(K->journal_id - vorher));
    // Grenze: „bis“ endet bei 60 s, dahinter bewegt sich nichts
    regeln("{\"shot.ziel_von_s\":59,\"shot.ziel_bis_s\":60,\"shot.warn_ab_s\":70}");
    takt(300);
    druecken(DW_TASTE_ZIEL_VON_PLUS);
    GLEICH(HINWEIS, DW_HINWEIS_ZIEL_GRENZE);
    ZIEL_IST(VON, 59);
    takt(2000);
    GILT(59, 60, 70);
    // Im laufenden Bezug: Das Display geht auf Shot, der Entwurf von vorher gilt trotzdem, sofort mit neuem Zielfeld
    regeln("{\"shot.ziel_von_s\":25,\"shot.ziel_bis_s\":30,\"shot.warn_ab_s\":35}");
    druecken(DW_TASTE_ZIEL_BIS_MINUS);
    druecken(DW_TASTE_ZIEL_WARN_PLUS);
    for (int s = 0; s <= 36; s++) {
        M.timer_s = s;
        takt(1000);
        if (s == 0) GLEICH(ZIEL_MARKE_BIS, MARKE(29));   // noch die Seite Shot-Ziel mit dem Entwurf
        if (s == 3) GLEICH(ZIEL_MARKE_BIS, MARKE(29));
    }
    GILT(25, 29, 36);
    M.timer_s = -1;
    takt(1000);
    GLEICH(URTEIL_GROSS, WARNUNG_GROSS);   // ab „zu lang ab“ 36 s
    druecken(DW_TASTE_ZURUECK);
    PRUEFE(V.seite == DW_SEITE_ZIEL, "nach dem Bezug zurück zum Shot-Ziel, ist %d", V.seite);
    // Skala: 0 bis 40 s, bis 60 s sobald das Ziel oder „zu lang ab“ über 40 s liegt. Info zeigt dasselbe wie Shot-Ziel
    BAND(DW_SKALA_KURZ, 25, 29, 25, 29);
    regeln("{\"shot.ziel_von_s\":45,\"shot.ziel_bis_s\":50,\"shot.warn_ab_s\":60}");
    takt(300);
    BAND(DW_SKALA_LANG, 30, 33, 45, 50);
    druecken(DW_TASTE_NAV_INFO);
    BAND(DW_SKALA_LANG, 30, 33, 45, 50);
    regeln("{\"shot.ziel_von_s\":35,\"shot.ziel_bis_s\":40,\"shot.warn_ab_s\":41}");
    takt(300);
    BAND(DW_SKALA_LANG, 23, 27, 35, 40);
    regeln("{\"shot.warn_ab_s\":null}");
    takt(300);
    BAND(DW_SKALA_KURZ, 35, 40, 35, 40);
    regeln("{\"shot.ziel_von_s\":59,\"shot.ziel_bis_s\":60}");
    takt(300);
    BAND(DW_SKALA_LANG, 39, 40, 59, 60);   // eine Sekunde bleibt mindestens eine Stelle breit
    // Im Bezug füllt die lange Skala in derselben Rundung: 45 s sind 30 von 40 Stellen
    regeln("{\"shot.ziel_von_s\":45,\"shot.ziel_bis_s\":50,\"shot.warn_ab_s\":60}");
    for (int s = 0; s <= 45; s++) {
        M.timer_s = s;
        takt(1000);
    }
    PRUEFE(V.seite == DW_SEITE_SHOT, "Bezug mit langer Skala, ist Seite %d", V.seite);
    BAND(DW_SKALA_LANG, 30, 33, 45, 50);
    int voll = 0;
    for (int i = 0; i < DW_STELLEN_ZEITLEISTE; i++) voll += (zeitleiste(i) / 5) % 2;
    PRUEFE(voll == 30, "45 s auf der langen Skala: %d Stellen voll, erwartet 30", voll);
    TIMER(45);
    M.timer_s = -1;
    takt(1000);
    druecken(DW_TASTE_ZURUECK);
    regeln("{\"shot.ziel_von_s\":25,\"shot.ziel_bis_s\":29,\"shot.warn_ab_s\":36}");
    druecken(DW_TASTE_ZIEL);
    // Rezept mit eigenem Ziel: Aktivsetzen stellt auch die Regeln dieser Seite (Speicherplatz), der Hinweis nennt das Rezept
    n_json_t j;
    nj_init(&j, 256);
    const char *r = "{\"kurzname\":\"Kurz\",\"ziel_von_s\":18,\"ziel_bis_s\":22}", *a = "{\"id\":1}";
    PRUEFE(n_kern_api(K, "POST", "/api/v1/rezepte", NULL, r, strlen(r), "web", &j) == 201 &&
               n_kern_api(K, "PUT", "/api/v1/rezepte/aktiv", NULL, a, strlen(a), "web", &j) == 200, "Rezept aktiv");
    nj_frei(&j);
    takt(4100);
    GLEICH(HINWEIS, DW_HINWEIS_ZIEL_REZEPT);
    ZIEL_IST(VON, 18);
    druecken(DW_TASTE_NAV_INFO);
    PRUEFE(V.seite == DW_SEITE_INFO, "zurück über die Leiste, ist %d", V.seite);
    BAND(DW_SKALA_KURZ, 18, 22, 18, 22);   // Info zeigt die Einstellung aus der Zeile darunter, also das Rezept
    PRUEFE(V.unzulaessig == 0, "DWIN-Modell: %d unzulässige Rahmen von N", V.unzulaessig);
}
#endif

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "Aufruf: dwin_test <protokoll.json> <protokoll_demo.json> <ausgabe.txt> <tastencode …>\n");
        return 2;
    }
    setenv("TZ", "UTC", 1);
    tzset();
    P = fopen(argv[3], "w");
    if (!P) return 2;
    ohne_maschine(argv[1]);
    maschine_laeuft(argv[1]);
    sicherer_modus(argv[1], argv[2]);
    demo_bedienung(argv[2]);
    helligkeit_schoner(argv[2]);
    aussehen(argv[2]);
    seite_unbrauchbar(argv[1]);
#ifdef DW_SEITE_ZIEL
    shot_ziel(argv[2]);
#endif
    tastencodes(argv[1], argc - 4, argv + 4);
    ende();
    fclose(P);
    printf("DWIN: %s (%d Fehler)\n", fehler ? "FEHLER" : "alles bestanden", fehler);
    return fehler ? 1 : 0;
}
