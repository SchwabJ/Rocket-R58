// Host-Test: wann das eigene WLAN offen ist (n_hotspot.c) und der Wunsch über den Kern (n_kern_wlan_oeffnen).
//   hotspot_test <protokoll.json>. Rückgabe 0 = alles gut.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_hotspot.h"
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

enum { S = 1000, MIN = 60 * 1000 };

typedef struct {
    n_hotspot_t h;
    bool gekoppelt, hinterlegt, verbunden;
    n_hotspot_art_t art;
    int64_t ms;
} welt_t;

static welt_t welt(bool gekoppelt, bool hinterlegt, bool verbunden)
{
    return (welt_t){.gekoppelt = gekoppelt, .hinterlegt = hinterlegt, .verbunden = verbunden, .ms = 3 * S};
}

// So lange im Takt von main.cpp (5 s); erster Schritt sofort
static n_hotspot_art_t lauf(welt_t *w, int64_t dauer)
{
    const int64_t bis = w->ms + dauer;
    for (;;) {
        w->art = n_hotspot_schritt(&w->h, w->gekoppelt, w->hinterlegt, w->verbunden, w->ms);
        if (w->ms >= bis) return w->art;
        w->ms += bis - w->ms < 5 * S ? bis - w->ms : 5 * S;
    }
}

#define AUS(dauer) PRUEFE(lauf(&w, dauer) == N_HOTSPOT_AUS)
#define OFFEN(dauer) PRUEFE(lauf(&w, dauer) == N_HOTSPOT_OFFEN)
#define WPA2(dauer) PRUEFE(lauf(&w, dauer) == N_HOTSPOT_WPA2)

// (a) nie ein WLAN hinterlegt und nicht gekoppelt
static void neu_ab_werk(bool schalter)   // „hinterlegt“ heißt: war schon einmal verbunden
{
    welt_t w = welt(false, false, false);
    w.h.schluessel_ohne_kopplung = schalter;
    OFFEN(0);
    OFFEN(30 * MIN);
    n_hotspot_wunsch(&w.h, w.ms);             // ein Wunsch wirft niemanden hinaus
    OFFEN(0);
    n_hotspot_wlan_neu(&w.h, w.ms);           // falsches Passwort: offen, so lange es dauert
    OFFEN(30 * MIN);
    n_hotspot_wlan_neu(&w.h, w.ms);           // berichtigt: verbunden, noch 15 s offen
    OFFEN(5 * S);
    w.verbunden = true;
    w.hinterlegt = true;
    OFFEN(0);
    OFFEN(14 * S);
    AUS(2 * S);
    w.verbunden = false;                      // danach nie wieder offen
    AUS(55 * S);
    PRUEFE(lauf(&w, 10 * S) == (schalter ? N_HOTSPOT_WPA2 : N_HOTSPOT_OFFEN));

    w = welt(false, false, false);            // Netz verschwindet in den 15 s: nicht offen weiter
    w.h.schluessel_ohne_kopplung = true;
    OFFEN(0);
    n_hotspot_wlan_neu(&w.h, w.ms);
    w.verbunden = true;
    w.hinterlegt = true;
    OFFEN(5 * S);
    w.verbunden = false;
    WPA2(5 * S);
    w.verbunden = true;
    WPA2(10 * S);
    AUS(10 * S);
}

// (d) ungekoppelt, WLAN hinterlegt
static void hinterlegt(bool schalter)
{
    const n_hotspot_art_t art = schalter ? N_HOTSPOT_WPA2 : N_HOTSPOT_OFFEN;
    welt_t w = welt(false, true, false);      // Neustart mit WLAN: erst nach 60 s ohne Verbindung
    w.h.schluessel_ohne_kopplung = schalter;
    AUS(0);
    AUS(55 * S);
    PRUEFE(lauf(&w, 10 * S) == art);
    PRUEFE(lauf(&w, 30 * MIN) == art);
    w.verbunden = true;
    PRUEFE(lauf(&w, 59 * S) == art);
    AUS(1 * S);
    AUS(10 * MIN);
    w.verbunden = false;                      // kurzer Aussetzer
    AUS(40 * S);
    w.verbunden = true;
    AUS(10 * S);
    w.verbunden = false;                      // die Zeit zählt von vorn
    AUS(40 * S);
    PRUEFE(lauf(&w, 25 * S) == art);

    w = welt(false, true, true);              // verbunden, Wunsch an der Maschine: mit Schlüssel
    w.h.schluessel_ohne_kopplung = schalter;
    AUS(5 * MIN);
    n_hotspot_wunsch(&w.h, w.ms);
    WPA2(0);
    WPA2(15 * MIN - 5 * S);
    AUS(5 * S);

    w = welt(false, true, true);              // Fenster mit Schlüssel, dann Netz weg (falsches neues Passwort): bleibt so
    w.h.schluessel_ohne_kopplung = schalter;
    AUS(5 * MIN);
    n_hotspot_wunsch(&w.h, w.ms);
    WPA2(0);
    w.verbunden = false;
    WPA2(2 * MIN);
    WPA2(12 * MIN);
    PRUEFE(lauf(&w, 2 * MIN) == art);         // Fenster abgelaufen: wieder die Regel

    w = welt(false, true, false);             // schon nach Regel offen, dann Wunsch: wer verbunden ist, bleibt es
    w.h.schluessel_ohne_kopplung = schalter;
    PRUEFE(lauf(&w, 2 * MIN) == art);
    n_hotspot_wunsch(&w.h, w.ms);
    PRUEFE(lauf(&w, 1 * MIN) == art);
}

// (c) gekoppelt: nie von selbst
static void gekoppelt(void)
{
    welt_t w = welt(true, true, true);
    AUS(60 * MIN);
    w.verbunden = false;                      // Router weg oder gestört
    AUS(24 * 60 * MIN);

    w = welt(true, true, false);              // Neustart der Maschine, Router weg
    AUS(0);
    AUS(60 * MIN);
    w = welt(true, false, false);             // gekoppelt ohne WLAN (mitten im Koppeln)
    AUS(60 * MIN);

    w = welt(false, false, false);            // Koppeln: sofort aus, bevor Matter das WLAN verbindet
    OFFEN(10 * MIN);
    w.gekoppelt = true;
    AUS(0);
    AUS(20 * S);
    w.hinterlegt = true;
    w.verbunden = true;
    AUS(5 * MIN);

    w = welt(false, true, false);             // ungekoppelt offen (Schalter aus), dann gekoppelt: aus
    OFFEN(2 * MIN);
    w.gekoppelt = true;
    AUS(0);

    w = welt(true, true, false);              // alle Steuerungen entfernt: Regeln ohne Kopplung
    AUS(2 * MIN);
    w.gekoppelt = false;
    w.h.schluessel_ohne_kopplung = true;
    WPA2(5 * S);
}

static void wunsch(void)
{
    welt_t w = welt(true, true, true);        // Taste am Display, verbunden und gekoppelt
    AUS(10 * MIN);
    n_hotspot_wunsch(&w.h, w.ms);
    WPA2(0);
    WPA2(15 * MIN - 5 * S);
    AUS(5 * S);

    n_hotspot_wunsch(&w.h, w.ms);             // noch einmal: die 15 min zählen neu
    WPA2(10 * MIN);
    n_hotspot_wunsch(&w.h, w.ms);
    WPA2(14 * MIN);
    AUS(2 * MIN);

    n_hotspot_wunsch(&w.h, w.ms);             // neues Netz, während noch verbunden: 15 s nach den Daten
    WPA2(1 * MIN);
    n_hotspot_wlan_neu(&w.h, w.ms);
    WPA2(14 * S);
    AUS(2 * S);
    AUS(20 * MIN);

    n_hotspot_wunsch(&w.h, w.ms);             // neues Netz verbindet erst später
    n_hotspot_wlan_neu(&w.h, w.ms);
    w.verbunden = false;
    WPA2(2 * MIN);
    w.verbunden = true;
    WPA2(14 * S);
    AUS(2 * S);

    n_hotspot_wunsch(&w.h, w.ms);             // neues Netz scheitert: zurück auf das alte, das Fenster bleibt
    n_hotspot_wlan_neu(&w.h, w.ms);
    w.verbunden = false;
    WPA2(1 * MIN);
    n_hotspot_wlan_verworfen(&w.h);
    w.verbunden = true;
    WPA2(2 * MIN);

    n_hotspot_wlan_neu(&w.h, w.ms);           // alte WLAN-Daten beenden einen späteren Wunsch nicht
    n_hotspot_wunsch(&w.h, w.ms);
    WPA2(1 * MIN);

    w = welt(true, true, false);              // Wunsch läuft ab, während das Netz fehlt: aus
    n_hotspot_wunsch(&w.h, w.ms);
    WPA2(14 * MIN);
    AUS(2 * MIN);

    w = welt(true, true, true);               // ein Neustart vergisst den Wunsch
    n_hotspot_wunsch(&w.h, w.ms);
    WPA2(0);
    w = welt(true, true, true);
    AUS(0);

    w = welt(false, false, false);            // beim Koppeln bleibt der Wunsch, jetzt mit Schlüssel
    n_hotspot_wunsch(&w.h, w.ms);
    OFFEN(1 * MIN);
    w.gekoppelt = true;
    WPA2(0);
}

static uint32_t g_z;
static uint32_t zufall(void) { return g_z += 0x9E3779B9u; }

static void schluessel(void)
{
    char a[N_HOTSPOT_SCHLUESSEL_ZEICHEN + 1], b[sizeof a];
    int gesehen[128] = {0};
    for (int i = 0; i < 200; i++) {
        n_hotspot_schluessel_erzeugen(a, zufall);
        PRUEFE(strlen(a) == N_HOTSPOT_SCHLUESSEL_ZEICHEN && n_hotspot_schluessel_gueltig(a) && strspn(a, "0123456789ABCDEF") == 12);
        PRUEFE(i == 0 || strcmp(a, b));
        for (const char *p = a; *p; p++) gesehen[(unsigned char)*p] = 1;
        strcpy(b, a);
    }
    int arten = 0;
    for (int i = 0; i < 128; i++) arten += gesehen[i];
    PRUEFE(N_HOTSPOT_SCHLUESSEL_ZEICHEN == 12 && arten == 16);
    PRUEFE(!n_hotspot_schluessel_gueltig("") && !n_hotspot_schluessel_gueltig("0123456789A") &&
           !n_hotspot_schluessel_gueltig("0123456789ABC") && !n_hotspot_schluessel_gueltig("0123456789AG") &&
           !n_hotspot_schluessel_gueltig("0123456789ab"));
}

static void netz(void)   // (war schon verbunden, über das eigene WLAN, das mit Schlüssel läuft, Fenster an der Maschine)
{
    // Weder eigenes WLAN noch Fenster: immer nein, die Daten selbst gehen gar nicht ein (nichts zu erraten)
    PRUEFE(!n_hotspot_netz_erlaubt(false, false, false, false));
    PRUEFE(!n_hotspot_netz_erlaubt(true, false, false, false));
    PRUEFE(!n_hotspot_netz_erlaubt(true, false, true, false));
    PRUEFE(n_hotspot_netz_erlaubt(false, true, false, false));    // erste Einrichtung im offenen WLAN
    PRUEFE(!n_hotspot_netz_erlaubt(true, true, false, false));    // offenes WLAN, obwohl schon einmal verbunden
    PRUEFE(n_hotspot_netz_erlaubt(true, true, true, false));      // eigenes WLAN mit WPA2
    PRUEFE(n_hotspot_netz_erlaubt(true, false, false, true));     // Fenster an der Maschine offen

    PRUEFE(n_hotspot_schon_verbunden(-1, true, false));    // Bestandsgerät: erster Start mit gespeichertem Netz
    PRUEFE(!n_hotspot_schon_verbunden(-1, false, false));  // ab Werk
    PRUEFE(!n_hotspot_schon_verbunden(0, true, false));    // eingetragen, nie verbunden, auch nach Neustart
    PRUEFE(n_hotspot_schon_verbunden(0, true, true));
    PRUEFE(n_hotspot_schon_verbunden(1, false, false));    // danach für immer
    PRUEFE(n_hotspot_ohne_schluessel(N_HOTSPOT_WPA2, false) == N_HOTSPOT_AUS);   // nie mit altem oder ohne Schlüssel weiter
    PRUEFE(n_hotspot_ohne_schluessel(N_HOTSPOT_WPA2, true) == N_HOTSPOT_WPA2);
    PRUEFE(n_hotspot_ohne_schluessel(N_HOTSPOT_OFFEN, false) == N_HOTSPOT_OFFEN);
    PRUEFE(n_hotspot_ohne_schluessel(N_HOTSPOT_AUS, false) == N_HOTSPOT_AUS);
}

static void wechsel(void)
{
    n_wlanwechsel_t w = {0};
    PRUEFE(n_wlanwechsel_schritt(&w, true, 0) == N_WW_WARTEN);    // nichts läuft
    n_wlanwechsel_beginnen(&w, 10 * S);
    PRUEFE(n_wlanwechsel_schritt(&w, true, 11 * S) == N_WW_WARTEN);   // noch die alte Verbindung
    PRUEFE(n_wlanwechsel_schritt(&w, false, 30 * S) == N_WW_WARTEN);
    PRUEFE(n_wlanwechsel_schritt(&w, true, 35 * S) == N_WW_UEBERNEHMEN);
    PRUEFE(n_wlanwechsel_schritt(&w, false, 200 * S) == N_WW_WARTEN && !w.laeuft);
    n_wlanwechsel_beginnen(&w, 10 * S);
    PRUEFE(n_wlanwechsel_schritt(&w, false, 69 * S) == N_WW_WARTEN);
    PRUEFE(n_wlanwechsel_schritt(&w, false, 70 * S) == N_WW_ZURUECK);
    PRUEFE(n_wlanwechsel_schritt(&w, false, 71 * S) == N_WW_WARTEN && !w.laeuft);
    n_wlanwechsel_beginnen(&w, 10 * S);
    PRUEFE(n_wlanwechsel_schritt(&w, false, 40 * S) == N_WW_WARTEN);
    n_wlanwechsel_beginnen(&w, 50 * S);                           // neue Eingabe: Frist von vorn
    PRUEFE(n_wlanwechsel_schritt(&w, false, 80 * S) == N_WW_WARTEN);
}

static int g_geoeffnet;
static void oeffnen(void *ctx) { PRUEFE(ctx == &g_geoeffnet); g_geoeffnet++; }
static bool g_hat_schluessel;
static bool schluessel_holen(void *ctx, char *p, size_t n)
{
    PRUEFE(ctx == &g_geoeffnet);
    if (!g_hat_schluessel || n < 13) return false;
    strcpy(p, "0123456789AB");
    return true;
}
static int g_setzen;
static int setzen(void *ctx, const char *ssid, const char *pw) { (void)ctx; (void)ssid; (void)pw; return g_setzen; }

// WLAN-Suche: GET liest nur das letzte Ergebnis, erst POST stößt eine neue Suche an
static int g_gesucht, g_gelesen;
static int netze(void *ctx, bool suchen, n_json_t *aus)
{
    (void)ctx;
    suchen ? g_gesucht++ : g_gelesen++;
    nj_obj(aus);
    nj_obj_ende(aus);
    return 200;
}

static void kern(const char *pfad)
{
    static char vertrag[1 << 20];
    FILE *f = fopen(pfad, "rb");
    if (!f) { PRUEFE(!"Vertrag fehlt"); return; }
    const size_t n = fread(vertrag, 1, sizeof vertrag - 1, f);
    fclose(f);
    char fehler[200] = "";
    n_plattform_t pf = {.ctx = &g_geoeffnet, .wlan_oeffnen = oeffnen, .wlan_schluessel = schluessel_holen, .wlan_setzen = setzen, .wlan_netze = netze};
    n_kern_t *k = n_kern_neu(vertrag, n, "1a", &pf, 1000, fehler, sizeof fehler);
    PRUEFE(k);
    if (!k) return;
    n_kern_wlan_oeffnen(k);
    PRUEFE(g_geoeffnet == 1);

    char p[20] = "alt";
    PRUEFE(!n_kern_wlan_schluessel(k, p, sizeof p) && !p[0]);
    g_hat_schluessel = true;
    PRUEFE(n_kern_wlan_schluessel(k, p, sizeof p) && !strcmp(p, "0123456789AB"));
    PRUEFE(!n_kern_wlan_schluessel(k, p, 5) && !p[0]);

    static const char KOERPER[] = "{\"ssid\":\"Neu\",\"passwort\":\"geheim123\"}";
    static const int ERGEBNIS[][2] = {{0, 200}, {-1, 503}, {N_WLAN_NUR_AN_DER_MASCHINE, 403}};
    for (int i = 0; i < 3; i++) {
        g_setzen = ERGEBNIS[i][0];
        n_json_t aus;
        nj_init(&aus, 2048);
        PRUEFE(n_kern_api(k, "POST", "/api/v1/wlan", NULL, KOERPER, sizeof KOERPER - 1, "web", &aus) == ERGEBNIS[i][1]);
        if (ERGEBNIS[i][1] == 403) PRUEFE(aus.p && strstr(aus.p, "WLAN ändern") && !strstr(aus.p, "Kennwort"));
        nj_frei(&aus);
    }
    n_json_t j;
    nj_init(&j, 256);
    PRUEFE(n_kern_api(k, "GET", "/api/v1/wlan/netze", NULL, NULL, 0, "web", &j) == 200 && g_gelesen == 1 && !g_gesucht);
    PRUEFE(n_kern_api(k, "POST", "/api/v1/wlan/netze", NULL, "{}", 2, "web", &j) == 200 && g_gesucht == 1 && g_gelesen == 1);
    nj_frei(&j);
    n_kern_frei(k);
    pf.wlan_oeffnen = NULL;                   // Gerät ohne WLAN: nichts passiert
    pf.wlan_schluessel = NULL;
    k = n_kern_neu(vertrag, n, "1a", &pf, 1000, fehler, sizeof fehler);
    if (k) n_kern_wlan_oeffnen(k);
    PRUEFE(k && g_geoeffnet == 1 && !n_kern_wlan_schluessel(k, p, sizeof p));
    n_kern_frei(k);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    for (int s = 0; s < 2; s++) {
        neu_ab_werk(s);
        hinterlegt(s);
    }
    gekoppelt();
    wunsch();
    schluessel();
    netz();
    wechsel();
    kern(argv[1]);
    printf("WLAN zum Einrichten: %d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
