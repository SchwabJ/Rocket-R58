// Host-Test der Trägerplatine: Originalsoftware oder eigene Software auf der Originalplatine (n_platine.c, n_regel_kern.c).
//
// Teil A, Erkennung: gültige Rahmen beider Sprachen, falsche CRC, halbe Rahmen, Rauschen, Echo der eigenen Sendung, Lücken,
//   Wechsel in beide Richtungen nur nach Regel, feste Wahl, Stromausfall, das Tor nsw_senden.
// Teil B, ganze Leitung: Bytes einer nachgebauten Originalmaschine bzw. unserer eigenen Software gehen Byte für Byte durch
//   dieselben Funktionen wie in main/leitung.c (Zerleger, nsw_*, Emulation, n_regel, n_kern_quelle_setzen). Geprüft wird, was
//   auf der Leitung hinausgeht (g_raus) und was der Kern zeigt: vor der Erkennung nichts, ohne Freigabe nichts, richtige
//   Quelle, keine alten Messwerte, laufende Absichten beendet, Bezüge und Tage bleiben, Funktionen der Ersatzplatine fehlen.
// Teil C, eigene Software im Betrieb: Ortszeit (RR_B_ORTSZEIT) für das Display am Mainboard, Trägerplatine an CN4 ohne eigenes
//   Display, Bedienen am Mainboard-Display gegen „Standby in Stufen“.
// Gegenproben stehen jeweils daneben: derselbe Ablauf mit Freigabe, mit richtiger CRC, mit genügend Rahmen, mit der Kennung
//   der Ersatzplatine.
// Aufruf: platine_test <protokoll.json>   Rückgabe 0 = alles gut.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "dwin_satz.h"
#include "lader_abbild.h"
#include "leitung_nachbau.h"
#include "n_dwin.h"
#include "n_dgus.h"
#include "n_emul.h"
#include "n_intern.h"
#include "n_platine.h"
#include "n_regel.h"
#include "n_tasten.h"

static int g_fehler, g_faelle;

#define PRUEFE(b, ...)                                      \
    do {                                                    \
        g_faelle++;                                         \
        if (!(b)) {                                         \
            g_fehler++;                                     \
            printf("  FEHLER %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
        }                                                   \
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

// ------------------------------------------------------------------ Rahmen bauen
static uint16_t dgus(uint8_t *f, uint8_t cmd, uint16_t vp, const uint16_t *w, int n, bool crc)
{
    uint16_t i = 3;
    f[0] = 0x5A;
    f[1] = 0xA5;
    f[i++] = cmd;
    f[i++] = (uint8_t)(vp >> 8);
    f[i++] = (uint8_t)(vp & 0xFF);
    if (cmd == 0x83) {
        f[i++] = (uint8_t)n;
    } else {
        for (int k = 0; k < n; k++) {
            f[i++] = (uint8_t)(w[k] >> 8);
            f[i++] = (uint8_t)(w[k] & 0xFF);
        }
    }
    if (crc) {
        const uint16_t c = dgus_crc16_modbus(f + 3, (size_t)(i - 3));
        f[i++] = (uint8_t)(c & 0xFF);
        f[i++] = (uint8_t)(c >> 8);
    }
    f[2] = (uint8_t)(i - 3);
    return i;
}

static rr_status_t status_grund(void)
{
    rr_status_t s;
    memset(&s, 0, sizeof s);
    s.zustand = RR_Z_BEREIT;
    s.t_kaffee = 9250;
    s.t_dampf = 12150;
    s.t_ntc3 = s.t_platine = RR_T_UNGUELTIG;
    s.soll_kaffee = 9300;
    s.soll_dampf = 12200;
    s.druck[0] = s.druck[1] = s.druck[2] = RR_T_UNGUELTIG;
    s.strom_maschine_ma = RR_U16_UNGUELTIG;
    s.waage_cg = INT32_MIN;
    s.leck = RR_S_AUS;
    s.sonde_kessel = RR_S_NASS;
    s.pumpe_pwm = 0xFF;
    return s;
}

static size_t status_rahmen(const rr_status_t *s, uint8_t *b)
{
    uint8_t n[RR_NUTZ_MAX];
    return rr_rahmen_bauen(RR_STATUS, 0, n, rr_pack_status(s, n), b);
}

// ------------------------------------------------------------------ Teil A: Erkennung allein
static int g_a_raus;
static void a_raus(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    (void)d;
    (void)n;
    g_a_raus++;
}

static bool a_dgus(nsw_t *p, int64_t ms)
{
    uint8_t f[64];
    const uint16_t w[1] = {1};
    return nsw_dgus(p, f, dgus(f, 0x82, 0x1041, w, 1, true), ms);
}

static bool a_rr(nsw_t *p, uint8_t typ, const uint8_t *nutz, size_t nn, int64_t ms)
{
    uint8_t b[RR_LEITUNG_MAX];
    const size_t l = rr_rahmen_bauen(typ, 7, nutz, nn, b);
    bool ja = false;
    for (size_t i = 0; i < l; i++) ja |= nsw_byte(p, b[i], ms);
    return ja;
}

static bool a_status(nsw_t *p, int64_t ms)
{
    const rr_status_t s = status_grund();
    uint8_t n[RR_NUTZ_MAX];
    return a_rr(p, RR_STATUS, n, rr_pack_status(&s, n), ms);
}

static nsw_t a_neu(void)
{
    nsw_t p;
    nsw_init(&p, true, a_raus, NULL);
    g_a_raus = 0;
    return p;
}

static void teil_a(void)
{
    printf("Teil A: Erkennung, Wechselregel, Tor\n");
    const uint8_t x[4] = {1, 2, 3, 4};
    uint8_t f[300];

    // Start: nichts erkannt, nichts geht hinaus, auch mit Freigabe
    nsw_t p = a_neu();
    PRUEFE(!nsw_senden(&p, NSW_ORIGINAL, x, 4, 0) && !nsw_senden(&p, NSW_EIGEN, x, 4, 0) && g_a_raus == 0,
           "vor der Erkennung gesendet");
    PRUEFE(p.zurueckgehalten == 2 && p.unterdrueckt == 0, "Zähler zurückgehalten %u", p.zurueckgehalten);
    PRUEFE(nsw_quelle(&p, NSW_UNBEKANNT) == NSW_UNBEKANNT && nsw_quelle(&p, NSW_EIGEN) == NSW_EIGEN, "Quelle ohne Erkennung");

    // Während CNP den Chip beschreibt, ruht das Tor: nichts geht hinaus, auch nicht zur erkannten Software
    nsw_t r = a_neu();
    PRUEFE(a_dgus(&r, 0) && a_dgus(&r, 200) && a_dgus(&r, 400), "erkannt");
    const int vorher = (int)g_a_raus;
    r.ruht = true;
    PRUEFE(!nsw_senden(&r, NSW_ORIGINAL, x, 4, 400) && (int)g_a_raus == vorher, "bei ruhendem Tor gesendet");
    r.ruht = false;
    PRUEFE(nsw_senden(&r, NSW_ORIGINAL, x, 4, 400) && (int)g_a_raus == vorher + 1, "Gegenprobe: Tor bleibt zu");
    g_a_raus = 0;

    // DGUS: der dritte gültige Rahmen in Folge entscheidet
    PRUEFE(a_dgus(&p, 0) && a_dgus(&p, 200) && p.sprache == NSW_UNBEKANNT, "nach zwei Rahmen schon erkannt");
    PRUEFE(!nsw_senden(&p, NSW_ORIGINAL, x, 4, 200) && g_a_raus == 0, "nach zwei Rahmen gesendet");
    PRUEFE(a_dgus(&p, 400) && p.sprache == NSW_ORIGINAL && p.erkannt == 1, "nach drei Rahmen nicht erkannt");
    PRUEFE(nsw_senden(&p, NSW_ORIGINAL, x, 4, 400) && g_a_raus == 1, "Gegenprobe: erkannt, aber nicht gesendet");
    PRUEFE(!nsw_senden(&p, NSW_EIGEN, x, 4, 400) && g_a_raus == 1, "in der falschen Sprache gesendet");
    // Sendestopp nach Stille: 2 s nach dem letzten gültigen Rahmen
    PRUEFE(nsw_senden(&p, NSW_ORIGINAL, x, 4, 2400) && !nsw_senden(&p, NSW_ORIGINAL, x, 4, 2401), "Sendestopp nach Stille");

    // COBS: dasselbe mit STATUS
    p = a_neu();
    PRUEFE(a_status(&p, 0) && a_status(&p, 100) && p.sprache == NSW_UNBEKANNT, "COBS: nach zwei Rahmen schon erkannt");
    PRUEFE(a_status(&p, 200) && p.sprache == NSW_EIGEN, "COBS: nicht erkannt");
    PRUEFE(nsw_senden(&p, NSW_EIGEN, x, 4, 200) && !nsw_senden(&p, NSW_ORIGINAL, x, 4, 200) && g_a_raus == 1, "COBS: Tor");

    // Lücke über 2 s: die Zählung beginnt neu (Gegenprobe: genau 2 s zählt noch)
    p = a_neu();
    a_dgus(&p, 0), a_dgus(&p, 100), a_dgus(&p, 2101);
    PRUEFE(p.sprache == NSW_UNBEKANNT && p.folge == 1, "Lücke nicht beachtet");
    p = a_neu();
    a_dgus(&p, 0), a_dgus(&p, 100), a_dgus(&p, 2100);
    PRUEFE(p.sprache == NSW_ORIGINAL, "Gegenprobe Lücke");

    // Abwechselnd beide Sprachen, bevor etwas erkannt ist: keine in Folge
    p = a_neu();
    for (int i = 0; i < 20; i++) i % 2 ? a_dgus(&p, i * 100) : a_status(&p, i * 100);
    PRUEFE(p.sprache == NSW_UNBEKANNT, "gemischt erkannt");

    // Was nicht zählt: falsche CRC, ohne CRC, halbe Rahmen, Rahmen in Richtung Maschine (Echo der eigenen Sendung)
    p = a_neu();
    const uint16_t w3[3] = {0, 2, 0};
    for (int i = 0; i < 20; i++) {
        uint16_t n = dgus(f, 0x82, 0x1000, w3, 3, true);
        f[n - 1] ^= 0x01;
        PRUEFE(!nsw_dgus(&p, f, n, i * 50), "DGUS mit falscher CRC gezählt");
        n = dgus(f, 0x82, 0x1000, w3, 3, true);
        f[7] ^= 0x10;
        PRUEFE(!nsw_dgus(&p, f, n, i * 50), "DGUS mit gekipptem Bit gezählt");
        n = dgus(f, 0x82, 0x1000, w3, 3, false);
        PRUEFE(!nsw_dgus(&p, f, n, i * 50), "DGUS ohne CRC gezählt");
        n = dgus(f, 0x82, 0x1000, w3, 3, true);
        PRUEFE(!nsw_dgus(&p, f, (uint16_t)(n / 2), i * 50), "halber DGUS-Rahmen gezählt");
        n = ne_ok_antwort(true, f, sizeof f);
        PRUEFE(n > 0 && !nsw_dgus(&p, f, n, i * 50), "Echo „OK“ gezählt");
    }
    ne_t *e = ne_neu();
    uint16_t an = ne_lese_antwort(e, 0x1000, 3, true, f, sizeof f);
    for (int i = 0; i < 5; i++) PRUEFE(an > 0 && !nsw_dgus(&p, f, an, i * 50), "Echo der Leseantwort gezählt");
    ne_frei(e);
    {
        const rr_status_t s = status_grund();
        uint8_t b[RR_LEITUNG_MAX];
        for (int i = 0; i < 20; i++) {
            const size_t l = status_rahmen(&s, b);
            b[l / 2] = (uint8_t)(b[l / 2] == 0x55 ? 0x56 : 0x55);
            for (size_t k = 0; k < l; k++) PRUEFE(!nsw_byte(&p, b[k], i * 50), "COBS mit falscher CRC gezählt");
            const size_t l2 = status_rahmen(&s, b);
            for (size_t k = 0; k < l2 / 2; k++) PRUEFE(!nsw_byte(&p, b[k], i * 50), "halber COBS-Rahmen gezählt");
            PRUEFE(!nsw_byte(&p, 0, i * 50), "halber COBS-Rahmen nach dem Trenner gezählt");
        }
        uint8_t n[RR_NUTZ_MAX];
        for (int i = 0; i < 10; i++) {   // S3 → Regelrechner
            PRUEFE(!a_rr(&p, RR_HERZ, NULL, 0, i * 50), "Echo HERZ gezählt");
            PRUEFE(!a_rr(&p, RR_HALLO, n, rr_pack_hallo(0x0100, n), i * 50), "Echo HALLO gezählt");
            PRUEFE(!a_rr(&p, RR_BEFEHL, n, rr_pack_befehl(RR_B_EIN, 0, n), i * 50), "Echo BEFEHL gezählt");
            PRUEFE(!a_rr(&p, RR_EINST_LESEN, n, rr_pack_einst_lesen(1, n), i * 50), "Echo EINST_LESEN gezählt");
            PRUEFE(!a_rr(&p, RR_STATUS, n, 5, i * 50), "STATUS mit falscher Länge gezählt");
        }
    }
    PRUEFE(p.sprache == NSW_UNBEKANNT && p.gueltig[NSW_ORIGINAL] == 0 && p.gueltig[NSW_EIGEN] == 0, "Ungültiges gezählt");
    a_dgus(&p, 0), a_dgus(&p, 1), a_dgus(&p, 2);
    PRUEFE(p.sprache == NSW_ORIGINAL, "Gegenprobe: gültige Rahmen nach dem Müll nicht erkannt");

    // Wechsel im Betrieb: ein einzelner Rahmen der anderen Sprache nie, fünf erst nach 2 s Stille der bisherigen
    PRUEFE(a_status(&p, 100) && p.sprache == NSW_ORIGINAL, "Wechsel durch einen Rahmen");
    for (int i = 1; i <= 19; i++) a_status(&p, 100 + i * 100);
    PRUEFE(p.sprache == NSW_ORIGINAL && !nsw_senden(&p, NSW_EIGEN, x, 4, 2000), "Wechsel vor Ablauf der 2 s");
    a_status(&p, 2002);
    PRUEFE(p.sprache == NSW_EIGEN && p.erkannt == 2, "Wechsel DGUS → COBS fehlt");
    // Die bisherige Sprache lebt weiter: kein Wechsel, egal wie viele Rahmen der anderen kommen
    for (int64_t t = 2100; t < 60000; t += 100) {
        a_dgus(&p, t);
        if (t % 1000 == 0) a_status(&p, t);
    }
    PRUEFE(p.sprache == NSW_EIGEN, "Wechsel trotz gültiger Rahmen der bisherigen Sprache");
    a_dgus(&p, 60999);   // letzter STATUS bei 59000, die Folge läuft seit 59100
    PRUEFE(p.sprache == NSW_EIGEN, "Wechsel COBS → DGUS vor Ablauf der 2 s");
    a_dgus(&p, 61000);
    PRUEFE(p.sprache == NSW_ORIGINAL && p.erkannt == 3, "Wechsel COBS → DGUS fehlt");
    p = a_neu();
    a_status(&p, 0), a_status(&p, 1), a_status(&p, 2);
    for (int i = 0; i < 4; i++) a_dgus(&p, 5000 + i);
    PRUEFE(p.sprache == NSW_EIGEN, "Wechsel schon nach vier Rahmen");
    a_dgus(&p, 5004);
    PRUEFE(p.sprache == NSW_ORIGINAL, "Wechsel nach fünf Rahmen und Stille fehlt");

    // Feste Wahl: nur diese Sprache, und auch sie sendet erst, wenn sie zu hören ist
    p = a_neu();
    nsw_wahl(&p, NSW_W_ORIGINAL);
    PRUEFE(nsw_quelle(&p, NSW_UNBEKANNT) == NSW_ORIGINAL, "feste Wahl: Quelle");
    PRUEFE(!nsw_senden(&p, NSW_ORIGINAL, x, 4, 0), "feste Wahl: ungehört gesendet");
    for (int i = 0; i < 50; i++) a_status(&p, i * 100);
    PRUEFE(p.sprache == NSW_UNBEKANNT && p.gueltig[NSW_EIGEN] == 50, "feste Wahl: andere Sprache erkannt");
    a_dgus(&p, 5000), a_dgus(&p, 5001), a_dgus(&p, 5002);
    PRUEFE(nsw_senden(&p, NSW_ORIGINAL, x, 4, 5002), "feste Wahl: gehört, aber nicht gesendet");
    for (int i = 0; i < 50; i++) a_status(&p, 5100 + i * 100);
    PRUEFE(p.sprache == NSW_ORIGINAL, "feste Wahl: gewechselt");
    nsw_wahl(&p, NSW_W_EIGEN);
    PRUEFE(p.sprache == NSW_UNBEKANNT && nsw_quelle(&p, NSW_ORIGINAL) == NSW_EIGEN && !nsw_senden(&p, NSW_ORIGINAL, x, 4, 5003),
           "Wahl geändert: alte Sprache gilt weiter");
    a_status(&p, 10100), a_status(&p, 10200), a_status(&p, 10300);
    nsw_wahl(&p, NSW_W_AUTO);
    PRUEFE(p.sprache == NSW_EIGEN, "zurück auf automatisch: erkannte Sprache verloren");

    // Stromausfall der Maschine: vergessen (die Software kann getauscht sein), danach neu erkennen
    nsw_versorgung(&p, false);
    PRUEFE(p.sprache == NSW_UNBEKANNT && nsw_quelle(&p, NSW_EIGEN) == NSW_EIGEN && !nsw_senden(&p, NSW_EIGEN, x, 4, 10300),
           "Stromausfall");
    a_dgus(&p, 10400), a_dgus(&p, 10401), a_dgus(&p, 10402);   // offene Leitung: selbst gültige Rahmen öffnen das Tor nicht
    PRUEFE(!nsw_senden(&p, NSW_ORIGINAL, x, 4, 10402), "ohne Strom gesendet");
    nsw_versorgung(&p, true);
    PRUEFE(p.sprache == NSW_UNBEKANNT, "mit dem Strom beginnt die Erkennung nicht neu");
    a_dgus(&p, 11000), a_dgus(&p, 11001), a_dgus(&p, 11002);
    PRUEFE(p.sprache == NSW_ORIGINAL, "nach dem Stromausfall nicht neu erkannt");

    // Ohne Freigabe: gerechnet und gezählt, nichts gesendet
    nsw_init(&p, false, a_raus, NULL);
    g_a_raus = 0;
    a_dgus(&p, 0), a_dgus(&p, 1), a_dgus(&p, 2);
    PRUEFE(!nsw_senden(&p, NSW_ORIGINAL, x, 4, 2) && g_a_raus == 0 && p.unterdrueckt == 1 && p.gesendet == 0, "ohne Freigabe gesendet");

    PRUEFE(nsw_wahl_aus_text("original") == NSW_W_ORIGINAL && nsw_wahl_aus_text("eigen") == NSW_W_EIGEN &&
               nsw_wahl_aus_text("auto") == NSW_W_AUTO && nsw_wahl_aus_text(NULL) == NSW_W_AUTO && nsw_wahl_aus_text("x") == NSW_W_AUTO,
           "Texte der Wahl");
}

// ------------------------------------------------------------------ Teil B: ganze Leitung mit Kern
// Gegenstelle: 0 niemand, 1 Originalsoftware, 2 eigene Software
static int g_wer;
static uint16_t o_seite = 2, o_kaffee = 1096, o_dampf = 1124, o_soll_k = 96, o_soll_d = 124;
static bool o_verbunden;             // hat ein „OK“ bekommen (sonst wiederholt sie nur ihre Startrahmen)
static int64_t o_takt;
static bool o_begonnen;
static uint16_t o_seite_alt;
static rr_status_t g_st;
static uint8_t g_geraet;             // Kennung in HALLO_ANTWORT
static rr_empfang_t g_stm;
static int32_t g_einst[RR_E_ANZAHL];
static int g_befehle;                // ohne ZEIT und ORTSZEIT, die kommen von selbst
static bool g_taub;                   // sendet STATUS, hört den ESP nicht
static uint8_t g_ablehnen;           // Antwort auf EIN/STANDBY, != RR_OK: Zustand bleibt
static struct {
    int n;                           // angekommene Befehle ORTSZEIT, Wiederholungen derselben Folge nicht gezählt
    int ok;                          // davon mit OK beantwortet
    int folge;
    int32_t wert;                    // der letzte
    int64_t wand;                    // und wann er kam
    int gelesen;                     // so viele Einstellungen hatte N da schon
    int antwort;                     // rr_ergebnis_t, -1 = keine
    bool uhr_fehlt;                  // nimmt den Befehl an, meldet aber keine Uhr (kein Display dran)
} g_oz;
static uint16_t g_fw = 0x0001;       // Version und CRC des laufenden Programms in HALLO_ANTWORT
static uint32_t g_crc;
static struct {                      // Lader im Chip (g_wer == 3), nur was der Ablauf braucht
    bool bootloader;                 // RR_B_BOOTLOADER kam an
    int64_t ab, meldung;             // Lader bzw. neues Programm läuft ab dann
    uint8_t zustand;                 // rr_lader_zustand_t
    uint16_t anfang, laenge, version, naechste;
    uint32_t crc;
    uint8_t flash[NLA_ABBILD_MAX];
    int bloecke, fremde;             // Rahmen, die der Lader nicht versteht
} g_l;
static int g_zeit_n;                 // angekommene Befehle ZEIT
static size_t g_gelesen;             // so viel von g_raus hat die Gegenstelle verarbeitet

static void original_takt(void)
{
    // „OK“ auf der Leitung? Dann geht die Maschine aus den Startrahmen in den Betrieb
    static const uint8_t OK_ANTWORT[] = {0x5A, 0xA5, 0x05, 0x82, 0x4F, 0x4B};
    for (; g_gelesen + sizeof OK_ANTWORT <= g_raus_n && g_gelesen < sizeof g_raus; g_gelesen++)
        if (memcmp(g_raus + g_gelesen, OK_ANTWORT, sizeof OK_ANTWORT) == 0) o_verbunden = true;
    if (g_mono < o_takt) return;
    o_takt = g_mono + 200;
    uint8_t f[128];
    if (!o_verbunden) {
        const uint16_t w[1] = {0};
        zur_n(f, dgus(f, 0x82, 0x1041, w, 1, true));
        return;
    }
    if (!o_begonnen) {   // Startwörter und Sollwerte einmal je Start
        const uint16_t ein[10] = {2, 0, 0, o_soll_k, o_soll_d, 1, 1, 2, 6, 7};
        zur_n(f, dgus(f, 0x82, 0x1100, ein, 10, true));
    }
    if (!o_begonnen || o_seite != o_seite_alt) {   // Seite nur, wenn die Maschine sie wechselt
        const uint16_t s[3] = {0, o_seite, 0}, p[2] = {0x5A01, o_seite};
        zur_n(f, dgus(f, 0x82, 0x1000, s, 3, true));
        zur_n(f, dgus(f, 0x82, 0x0084, p, 2, true));
        o_seite_alt = o_seite;
    }
    o_begonnen = true;
    uint16_t w[15] = {0};
    w[1] = o_kaffee;
    w[2] = o_dampf;
    w[7] = 1, w[8] = 2, w[9] = 100, w[10] = 112, w[11] = 119, w[12] = 112, w[13] = 26, w[14] = 1000;
    zur_n(f, dgus(f, 0x82, 0x1010, w, 15, true));
    zur_n(f, dgus(f, 0x83, 0x1000, NULL, 3, true));
}

static void rr_zur_n(uint8_t typ, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    zur_n(b, rr_rahmen_bauen(typ, 0, nutz, n, b));
}

static int32_t g_dampf_min;           // ≠ 0: Grenzen der Software 1.6 (Dampf ab 110 °C, Kaffee ab 85 °C)
static bool g_soll_ablehnen;          // lehnt jeden Wert ab, obwohl er in den gemeldeten Grenzen liegt
static int32_t g_kaffee_max;          // ≠ 0: Höchstwert Kaffee, den die Software meldet (statt rr_einst.h)

static void eigen_takt(void)
{
    uint8_t n[RR_NUTZ_MAX];
    for (; g_gelesen < g_raus_n && g_gelesen < sizeof g_raus; g_gelesen++) {
        if (!rr_empfang_byte(&g_stm, g_raus[g_gelesen]) || g_taub) continue;
        const uint8_t typ = g_stm.typ, folge = g_stm.folge;
        if (typ == RR_HALLO) {
            rr_hallo_antwort_t h = {.fw_version = g_fw, .bild_crc = g_crc, .reset_ursache = 1, .einst_version = 1, .protokoll = RR_VERSION, .geraet = g_geraet};
            const rr_antwort_t a = {typ, folge, RR_OK};
            rr_zur_n(RR_ANTWORT, n, rr_pack_antwort(&a, n));
            rr_zur_n(RR_HALLO_ANTWORT, n, rr_pack_hallo_antwort(&h, n));
            g_st.flags |= RR_FL_VERBINDUNG;
        } else if (typ == RR_EINST_LESEN || typ == RR_EINST_SCHREIBEN) {
            uint16_t k = 0;
            int32_t w = 0;
            if (typ == RR_EINST_LESEN) rr_unpack_einst_lesen(g_stm.nutz, g_stm.nutz_n, &k);
            const bool schreibt = typ == RR_EINST_SCHREIBEN && rr_unpack_einst_schreiben(g_stm.nutz, g_stm.nutz_n, &k, &w);
            const rr_einst_info_t *i = rr_einst_info(k);
            const int32_t min = k == RR_E_SOLL_DAMPF && g_dampf_min ? g_dampf_min : k == RR_E_SOLL_KAFFEE && g_dampf_min ? 8500 : i->min;
            const int32_t max = k == RR_E_SOLL_KAFFEE && g_kaffee_max ? g_kaffee_max : i->max;
            const uint8_t erg = schreibt && (w < min || w > max || g_soll_ablehnen) ? RR_GRENZE : RR_OK;
            if (schreibt && erg == RR_OK) g_einst[k] = w;
            const rr_einst_wert_t a = {k, g_einst[k], min, max, erg};
            rr_zur_n(RR_EINST, n, rr_pack_einst_wert(&a, n));
        } else if (typ == RR_BEFEHL) {
            uint8_t b;
            int32_t arg;
            rr_unpack_befehl(g_stm.nutz, g_stm.nutz_n, &b, &arg);
            if (b == RR_B_ZEIT) g_zeit_n++;
            else if (b != RR_B_ORTSZEIT) g_befehle++;
            int erg = RR_OK;
            if (b == RR_B_ORTSZEIT) {
                if (folge != g_oz.folge) g_oz.n++;
                g_oz.folge = folge;
                g_oz.wert = arg;
                g_oz.wand = g_wand;
                g_oz.gelesen = R.gelesen;
                if ((erg = g_oz.antwort) < 0) continue;
                g_oz.ok += erg == RR_OK;
                if (erg == RR_OK && !g_oz.uhr_fehlt) g_st.flags |= RR_FL_UHR;
            }
            if (b == RR_B_BOOTLOADER) {
                g_l.bootloader = arg == RR_BOOTLOADER_MAGIE;
                g_l.ab = g_mono + 60;
                g_befehle--;
            }
            if ((b == RR_B_STANDBY || b == RR_B_EIN) && g_ablehnen) erg = g_ablehnen;
            if (b == RR_B_STANDBY && erg == RR_OK) g_st.zustand = RR_Z_STANDBY;
            if (b == RR_B_EIN && erg == RR_OK) g_st.zustand = RR_Z_AUFHEIZEN;
            const rr_antwort_t a = {typ, folge, (uint8_t)erg};
            rr_zur_n(RR_ANTWORT, n, rr_pack_antwort(&a, n));
        }
    }
    if (g_mono % 100 == 0) {   // STATUS unaufgefordert, auch ohne HALLO
        g_st.laufzeit_ms = (uint32_t)g_mono;
        rr_zur_n(RR_STATUS, n, rr_pack_status(&g_st, n));
    }
}

static void lader_antwort(uint8_t op, uint8_t ergebnis, uint8_t folge)
{
    const rr_lader_antwort_t a = {.op = op, .ergebnis = ergebnis, .zustand = g_l.zustand, .version = 1, .anfang = NLA_ANFANG, .ende = NLA_ENDE,
                                  .naechste = g_l.naechste, .prog_version = g_l.zustand == RR_LZ_GUELTIG ? g_l.version : 0,
                                  .prog_crc = g_l.zustand == RR_LZ_GUELTIG ? g_l.crc : 0};
    uint8_t n[RR_NUTZ_MAX], b[RR_LEITUNG_MAX];
    zur_n(b, rr_rahmen_bauen(RR_LADER_ANTWORT, folge, n, rr_pack_lader_antwort(&a, n), b));
}

static void lader_takt(void)
{
    if (g_mono < g_l.ab) {
        g_gelesen = g_raus_n;
        return;
    }
    for (; g_gelesen < g_raus_n && g_gelesen < sizeof g_raus; g_gelesen++) {
        if (!rr_empfang_byte(&g_stm, g_raus[g_gelesen])) continue;
        if (g_stm.typ != RR_LADER) {
            g_l.fremde++;
            continue;
        }
        const uint8_t *d = g_stm.nutz, op = d[0];
        const uint16_t w = (uint16_t)(d[1] | d[2] << 8);
        uint8_t erg = RR_OK;
        if (op == RR_L_BEGINN) {
            g_l.anfang = g_l.naechste = w;
            g_l.laenge = (uint16_t)(d[3] | d[4] << 8);
            g_l.crc = (uint32_t)d[5] | (uint32_t)d[6] << 8 | (uint32_t)d[7] << 16 | (uint32_t)d[8] << 24;
            g_l.version = (uint16_t)(d[9] | d[10] << 8);
            g_l.zustand = RR_LZ_EMPFANG;
            memset(g_l.flash, 0xFF, sizeof g_l.flash);
        } else if (op == RR_L_SCHREIBEN) {
            if (w == g_l.naechste) {
                memcpy(g_l.flash + (w - NLA_ANFANG), d + 3, RR_LADER_BLOCK);
                g_l.naechste = (uint16_t)(w + RR_LADER_BLOCK);
                g_l.bloecke++;
            } else erg = RR_GRENZE;
        } else if (op == RR_L_ABSCHLUSS) {
            g_l.zustand = rr_crc32(0, g_l.flash + 8, (size_t)g_l.laenge - 8) == g_l.crc ? RR_LZ_GUELTIG : RR_LZ_LEER;
            if (g_l.zustand != RR_LZ_GUELTIG) erg = RR_FLASH;
        }
        lader_antwort(op, erg, g_stm.folge);
        if (op == RR_L_START && g_l.zustand == RR_LZ_GUELTIG) {
            g_fw = g_l.version;
            g_crc = g_l.crc;
            g_wer = 2;
            g_st = status_grund();
            g_st.zustand = RR_Z_STANDBY;
            return;
        }
    }
    if (g_mono >= g_l.meldung) {
        g_l.meldung = g_mono + 500;
        lader_antwort(0, RR_OK, 0);
    }
}

// Eigenes DWIN an UART2, getaktet wie in main/dwin.c (alle 50 ms); g_dw = was zuletzt an die VPs ging
static nd_t *D;
static uint16_t g_dw[0x100];
static void dwin_takt(void)
{
    static uint8_t aus[ND_AUS_MAX];
    const nd_lage_t lage = {.zeit_gueltig = true, .wlan = true, .versorgt = g_versorgt};
    const size_t n = nd_schritt(D, K, &lage, g_mono, aus, sizeof aus);
    for (size_t i = 0; i + 6 <= n; i += (size_t)aus[i + 2] + 3) {
        PRUEFE(aus[i] == 0x5A && aus[i + 1] == 0xA5, "kein DGUS-Rahmen zum DWIN");
        const unsigned vp = (unsigned)aus[i + 4] << 8 | aus[i + 5];
        int len = aus[i + 2];
#ifdef DW_T5   // Rahmen mit CRC
        len -= 2;
        PRUEFE(dgus_crc16_modbus(aus + i + 3, (size_t)len) == (aus[i + 3 + (size_t)len] | aus[i + 4 + (size_t)len] << 8),
               "Rahmen zum DWIN: CRC");
#endif
        for (int w = 0; aus[i + 3] == 0x82 && w < (len - 3) / 2; w++)
            if (vp + (unsigned)w >= 0x5100 && vp + (unsigned)w < 0x5200)
                g_dw[vp + (unsigned)w - 0x5100] = (uint16_t)(aus[i + 6 + 2 * (size_t)w] << 8 | aus[i + 7 + 2 * (size_t)w]);
    }
}
// Kaffee-Ist, wie es auf dem Display steht, -1 = „–“
static int dwin_kaffee(void)
{
    const uint16_t a = g_dw[DW_VP_KAFFEE_IST_A - 0x5100], b = g_dw[DW_VP_KAFFEE_IST_B - 0x5100];
    if (b == DW_IST_B_STRICH) return -1;
    if (DW_IST_B_B0_BIS > 9) return b - DW_IST_B_B0_AB;   // T5: rechts steht die ganze Zahl
    return (a ? a - DW_IST_A_B0_AB + DW_IST_A_B0_VON : 0) * 10 + b - DW_IST_B_B0_AB + DW_IST_B_B0_VON;
}

static void laufen(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        g_mono += 10;
        g_wand += 10;
        if (g_wer == 1) original_takt();
        else if (g_wer == 2) eigen_takt();
        else if (g_wer == 3) lader_takt();
        if (g_wer == 2 && g_l.bootloader && g_mono >= g_l.ab) {
            g_l.bootloader = false;
            g_wer = 3;
            g_l.ab = g_l.meldung = g_mono + 300;
            g_l.zustand = RR_LZ_GUELTIG;
        }
        b_schritt();
        if (D && g_mono % 50 == 0) dwin_takt();
    }
}

static void gegenstelle(int wer)
{
    g_wer = wer;
    o_verbunden = o_begonnen = false;
    o_takt = 0;
    g_gelesen = g_raus_n;
    rr_empfang_init(&g_stm);
    g_st = status_grund();
}

static char *g_vertrag;
// Wie leitung_bruecke_info in main/leitung.c; g_info_ohne = anderes Board ohne wählbare Platine
static bool g_info_ohne;
static void system_info(void *ctx, n_system_info_t *i)
{
    (void)ctx;
    if (g_info_ohne) return;
    i->betrieb = g_cn4 ? "cn4" : "eigenes_dwin";
    i->platine_wahl = nsw_wahl_text(g_wahl);
    i->platine_erkannt = P.sprache == NSW_UNBEKANNT ? NULL : nsw_sprache_text(P.sprache);
    i->platine_rahmen_original = P.gueltig[NSW_ORIGINAL];
    i->platine_rahmen_eigen = P.gueltig[NSW_EIGEN];
    i->platine_wechsel = P.erkannt;
    i->platine_zurueckgehalten = P.zurueckgehalten;
}

static int64_t g_wand_start = 1796805720000LL;
static void aufbau(bool freigabe, const char *einstellungen)
{
    if (K) n_kern_frei(K);
    g_mono = 1000;
    g_wand = g_wand_start;
    g_gelesen = 0;
    g_befehle = g_zeit_n = 0;
    g_ablehnen = RR_OK;
    g_taub = false;
    memset(&g_oz, 0, sizeof g_oz);
    g_oz.folge = -1;
    g_geraet = RR_G_ORIGINALPLATINE;
    for (int i = 0; i < RR_E_ANZAHL; i++) g_einst[i] = rr_einst_info((uint16_t)i)->werk;
    b_neu(freigabe);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = weg_original();
    pf.ohne_senden = !freigabe;   // wie main.cpp
    pf.system_info = system_info;
    char f[200] = "";
    K = n_kern_neu(g_vertrag, strlen(g_vertrag), "3", &pf, g_wand, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        exit(2);
    }
    if (einstellungen) n_kern_einstellungen_laden(K, einstellungen);
    b_platine_wahl();
}

static cJSON *zustand(void) { return cJSON_Parse(n_kern_zustand_web(K)); }

static double zahl(const char *id)
{
    cJSON *z = zustand();
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "werte"), id), "wert");
    const double v = cJSON_IsNumber(w) ? w->valuedouble : cJSON_IsBool(w) ? cJSON_IsTrue(w) : NAN;
    cJSON_Delete(z);
    return v;
}

static bool quelle_ist(const char *q)
{
    cJSON *z = zustand();
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "verbindung"), "quelle");
    const bool b = cJSON_IsString(x) && strcmp(x->valuestring, q) == 0 &&
                   cJSON_HasObjectItem(z, "regel") == (strcmp(q, "regel") == 0);
    cJSON_Delete(z);
    return b;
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

static const na_eintrag_t *letzte_absicht(void)
{
    return K->a_n ? &K->archiv[(K->a_kopf + K->a_n - 1) % NA_ARCHIV] : NULL;
}

// verbindung.senden und zustand.absichten sagen dasselbe wie die Annahme: nichts zur Maschine, Internes geht weiter
static void sagt_ohne_senden(const char *wo)
{
    static const char *const maschine[] = {"standby", "soll_kaffee", "soll_dampf", "eco"};
    cJSON *z = zustand();
    PRUEFE(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "verbindung"), "senden")),
           "%s: verbindung.senden ist nicht false", wo);
    const cJSON *abs = cJSON_GetObjectItemCaseSensitive(z, "absichten");
    for (size_t i = 0; i < sizeof maschine / sizeof *maschine; i++) {
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(abs, maschine[i]);
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(a, "grund");
        PRUEFE(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(a, "verfuegbar")) && cJSON_IsString(g) &&
               strcmp(g->valuestring, "Senden an die Maschine ist nicht freigegeben") == 0,
               "%s: %s verfügbar oder falscher Grund (%s)", wo, maschine[i], cJSON_IsString(g) ? g->valuestring : "–");
    }
    PRUEFE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(abs, "sperre"), "verfuegbar")),
           "%s: Sperre geht nicht mehr", wo);
    cJSON_Delete(z);
}

static void ohne_freigabe(void)
{
    printf("Teil B: ohne Freigabe geht nie ein Byte zur Maschine\n");
    aufbau(false, NULL);
    gegenstelle(1);
    laufen(5000);
    PRUEFE(P.sprache == NSW_ORIGINAL && quelle_ist("leitung"), "Original nicht erkannt");
    PRUEFE(g_raus_n == 0 && P.gesendet == 0 && P.unterdrueckt > 0, "ohne Freigabe %zu Bytes gesendet (unterdrückt %u)", g_raus_n, P.unterdrueckt);
    sagt_ohne_senden("Original");
    gegenstelle(2);
    laufen(5000);
    PRUEFE(P.sprache == NSW_EIGEN && quelle_ist("regel"), "eigene Software nicht erkannt");
    const uint32_t u = P.unterdrueckt;
    laufen(5000);
    PRUEFE(g_raus_n == 0 && P.unterdrueckt > u, "ohne Freigabe %zu Bytes an die eigene Software", g_raus_n);
    PRUEFE(zahl("kessel.kaffee.ist") == 92.5 && zahl("kessel.kaffee.soll") == 93, "Werte aus STATUS ohne HALLO fehlen");
    sagt_ohne_senden("eigene Software");
    // Aufträge und Absichten sofort mit Grund ablehnen, nichts läuft in die Frist
    char t[400];
    PRUEFE(rest("POST", "/api/v1/regel/befehl", "{\"befehl\":\"standby\"}", t, sizeof t) == 409 && strstr(t, "sendefreigabe"),
           "Befehl ohne Freigabe: %s", t);
    PRUEFE(n_regel_befehl(&R, RR_B_STANDBY, 0, 0) == 0, "Auftrag ohne Freigabe angenommen");
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"standby\"}", t, sizeof t) == 409 &&
           strstr(t, "Senden an die Maschine ist nicht freigegeben"), "Absicht: %s", t);
    PRUEFE(!letzte_absicht() || letzte_absicht()->zustand != NA_AUSSTEHEND, "Absicht ohne Freigabe wartet auf ihre Frist");
    char g[200];
    PRUEFE(!nau_frei(K, g, sizeof g) && strcmp(g, "Senden an die Maschine ist nicht freigegeben") == 0, "Automatik ohne Freigabe: %s", g);
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"sperre\",\"wert\":true}", t, sizeof t) == 202, "Sperre: %s", t);
    laufen(12000);
    PRUEFE(g_raus_n == 0 && g_befehle == 0, "Absicht ohne Freigabe gesendet");
}

static void original_weg(void)
{
    printf("Teil B: Originalsoftware mit Freigabe, danach Wechsel auf die eigene Software und zurück\n");
    aufbau(true, NULL);
    gegenstelle(0);
    laufen(5000);
    PRUEFE(g_raus_n == 0 && quelle_ist("leitung"), "stille Leitung: %zu Bytes gesendet", g_raus_n);
    gegenstelle(1);
    laufen(410);   // höchstens zwei Startrahmen (sofort und nach 200 ms), dazu der dritte
    laufen(2000);
    PRUEFE(P.sprache == NSW_ORIGINAL && o_verbunden, "Startrahmen nicht beantwortet");
    PRUEFE(P.zurueckgehalten == 2, "vor der Erkennung zurückgehalten: %u statt 2", P.zurueckgehalten);
    for (size_t i = 0; i + 1 < g_raus_n && i < 1; i++) PRUEFE(g_raus[0] == 0x5A && g_raus[1] == 0xA5, "erste Antwort kein DGUS");
    PRUEFE(zahl("kessel.kaffee.ist") == 96 && zahl("kessel.dampf.ist") == 124 && zahl("kessel.kaffee.soll") == 96, "Werte der Leitung");
    PRUEFE(K->rg == NULL && !n_kern_ruhe_dunkel(K), "Original: Regelrechner angebunden");
    char t[2000];
    PRUEFE(rest("GET", "/api/v1/regel", NULL, t, sizeof t) == 404, "Original: /regel antwortet");
    const rp_status_t st_kaffee = K->v.werte[RP_W_KESSEL_KAFFEE_IST].status, st_leck = K->v.werte[RP_W_MASCHINE_LECK].status;
    const rp_status_t st_eco = K->v.werte[RP_W_ECO_AN].status;
    const char *hk_kaffee = K->v.werte[RP_W_KESSEL_KAFFEE_IST].herkunft, *hk_strom = K->v.werte[RP_W_NETZ_LEISTUNG_W].herkunft;

    // Bezug (Seite 3) für das Logbuch, danach ein laufender: Er darf nach dem Wechsel nicht als Eintrag auftauchen
    o_seite = 3;
    laufen(28000);
    o_seite = 2;
    laufen(3000);
    const int32_t nr = K->l.nr, gesamt = K->l.gesamt;
    const uint16_t b_n = K->l.b_n;
    const uint8_t tage = K->l.n_tage;
    const nl_tag_t tag = K->l.tage[0];
    PRUEFE(b_n == 1 && nr == 1 && tage == 1, "Bezug der Originalsoftware fehlt (%u)", b_n);
    o_seite = 3;
    laufen(8000);
    PRUEFE(K->l.bezug_aktiv && K->l.b_n == b_n, "zweiter Bezug läuft nicht");

    // Wechsel im Betrieb (Platine umgeflasht, ohne dass N neu startet)
    gegenstelle(2);
    laufen(1500);
    PRUEFE(P.sprache == NSW_ORIGINAL && quelle_ist("leitung"), "Wechsel vor Ablauf der Regel");
    const size_t vor = g_raus_n;
    laufen(1000);
    PRUEFE(P.sprache == NSW_EIGEN && quelle_ist("regel"), "Wechsel auf die eigene Software fehlt");
    laufen(6000);
    bool dgus_raus = false;
    for (size_t i = vor; i + 1 < g_raus_n && i + 1 < sizeof g_raus; i++) dgus_raus |= g_raus[i] == 0x5A && g_raus[i + 1] == 0xA5;
    PRUEFE(!dgus_raus && g_raus_n > vor, "nach dem Wechsel DGUS an die eigene Software gesendet");
    PRUEFE(n_regel_bereit(&R) && zahl("kessel.kaffee.ist") == 92.5 && zahl("kessel.dampf.ist") == 121.5, "Werte der eigenen Software");
    PRUEFE(zahl("kessel.kaffee.soll") == g_einst[RR_E_SOLL_KAFFEE] / 100.0, "Sollwert aus den Einstellungen");
    // „am Soll“ heißt „keine Messung, zeige das Soll“. Unsere Software misst immer, auch genau auf dem Soll und darüber
    const rr_status_t am_soll_vor = g_st;
    g_st.t_kaffee = g_st.soll_kaffee = 9300;
    g_st.t_dampf = 12260;
    laufen(1500);
    PRUEFE(zahl("kessel.kaffee.ist") == 93 && zahl("kessel.kaffee.am_soll") == 0 && zahl("kessel.dampf.am_soll") == 0, "Messung gilt als bloßes Soll");
    PRUEFE(rest("GET", "/api/v1/journal", NULL, t, sizeof t) == 200 && !strstr(t, "Ist über Soll"), "Überschwingen steht im Journal");
    g_st = am_soll_vor;
    laufen(1500);
    PRUEFE(isnan(zahl("maschine.seite")) && isnan(zahl("maschine.wochentag")), "alter Wert der Originalsoftware bleibt stehen");
    PRUEFE(K->l.b_n == b_n && K->l.nr == nr && K->l.gesamt == gesamt && !K->l.bezug_aktiv, "Bezüge nach dem Wechsel verändert");
    PRUEFE(K->l.n_tage == tage && strcmp(K->l.tage[0].datum, tag.datum) == 0 && K->l.tage[0].bezuege == tag.bezuege, "Tage verändert");

    // Funktionen der Ersatzplatine fehlen auf der Originalplatine
    PRUEFE(n_regel_geraet(&R) == RR_G_ORIGINALPLATINE && !nrk_ersatz(K), "Gerätekennung");
    PRUEFE(rest("GET", "/api/v1/regel", NULL, t, sizeof t) == 200, "/regel fehlt");
    PRUEFE(rest("GET", "/api/v1/regel/stm32", NULL, t, sizeof t) == 404 && strstr(t, "kein_stm32"), "STM32-Flasher sichtbar: %s", t);
    PRUEFE(rest("POST", "/api/v1/regel/stm32/update", "{}", t, sizeof t) == 404 && !R.flash_wunsch, "STM32-Update möglich: %s", t);
    PRUEFE(rest("GET", "/api/v1/mini/status", NULL, t, sizeof t) == 404, "Mini-Display sichtbar: %s", t);
    PRUEFE(K->v.werte[RP_W_MASCHINE_LECK].status == st_leck && isnan(zahl("maschine.leck")), "Lecksensor vorgetäuscht");
    PRUEFE(!K->regel_wert[RP_W_NETZ_LEISTUNG_W], "Strommessung vorgetäuscht");
    // Lecksensor ab 1.21 (Tanksonde bei Festwasser): Erst wenn er meldet, gibt es den Wert. Ausgeschaltet ist er wieder unbekannt
    g_st.leck = RR_S_TROCKEN;
    laufen(1500);
    PRUEFE(zahl("maschine.leck") == 0, "Lecksensor trocken fehlt");
    g_st.leck = RR_S_NASS;
    laufen(1500);
    PRUEFE(zahl("maschine.leck") == 1 && !K->regel_wert[RP_W_NETZ_LEISTUNG_W], "Lecksensor nass fehlt");
    g_st.leck = RR_S_AUS;
    laufen(20000);
    PRUEFE(isnan(zahl("maschine.leck")), "Lecksensor aus: alter Wert bleibt stehen");
    PRUEFE(!n_kern_ruhe_dunkel(K), "ohne Netzschalter-Signal dunkel (netz = %u)", g_st.netz);
    cJSON *z = zustand();
    const cJSON *g = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "regel"), "geraet");
    PRUEFE(cJSON_IsString(g) && strcmp(g->valuestring, "originalplatine") == 0, "zustand.regel.geraet");
    cJSON_Delete(z);
    // Absicht über die eigene Software: BEFEHL und Bestätigung durch Beobachtung
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"standby\"}", t, sizeof t) == 202, "Absicht: %s", t);
    laufen(1500);
    PRUEFE(g_befehle == 1 && letzte_absicht()->zustand == NA_ERLEDIGT, "Standby über die eigene Software");
    PRUEFE(n_kern_ruhe_dunkel(K), "Standby der eigenen Software: nicht dunkel");

    // zurück zur Originalsoftware: der Auftrag im Flug endet, Status und Herkunft wieder wie im Vertrag
    PRUEFE(st_eco != RP_ST_BELEGT && K->v.werte[RP_W_ECO_AN].status == RP_ST_BELEGT, "Status der Regelwerte (%d)", (int)st_eco);
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"soll_kaffee\",\"wert\":95}", t, sizeof t) == 202, "Absicht: %s", t);
    const uint16_t id2 = letzte_absicht()->id;
    g_wer = 0;
    const size_t vor2 = g_raus_n;
    laufen(2100);
    const size_t nach2 = g_raus_n;
    laufen(3000);
    PRUEFE(nach2 > vor2 && g_raus_n == nach2, "nach 2 s Stille weiter gesendet");
    PRUEFE(quelle_ist("regel") && isnan(zahl("kessel.kaffee.ist")), "stille Leitung: Quelle oder alter Wert");
    gegenstelle(1);
    o_kaffee = 1080;
    laufen(3000);
    PRUEFE(P.sprache == NSW_ORIGINAL && quelle_ist("leitung") && o_verbunden, "zurück zur Originalsoftware");
    PRUEFE(na_finden(K, id2)->zustand == NA_GESCHEITERT, "Auftrag an die eigene Software lebt weiter");
    PRUEFE(zahl("kessel.kaffee.ist") == 80 && zahl("maschine.seite") == o_seite, "Werte der Leitung nach der Rückkehr");
    PRUEFE(K->v.werte[RP_W_KESSEL_KAFFEE_IST].status == st_kaffee && K->v.werte[RP_W_KESSEL_KAFFEE_IST].herkunft == hk_kaffee &&
               K->v.werte[RP_W_ECO_AN].status == st_eco &&
               K->v.werte[RP_W_NETZ_LEISTUNG_W].herkunft == hk_strom,
           "Status oder Herkunft nicht wiederhergestellt");
    PRUEFE(R.status_hook == NULL && K->rg == NULL, "Regelrechner noch verbunden");
    PRUEFE(K->l.b_n == b_n && K->l.nr == nr, "Bezüge nach der Rückkehr verändert");
    o_kaffee = 1096;
    o_seite = 2;
}

// Eine Absicht wartet, während die Software wechselt: Sie endet mit Grund, keine Taste ihrer Folge geht mehr hinaus
static void absicht_beim_wechsel(void)
{
    printf("Teil B: laufende Absicht beim Wechsel\n");
    aufbau(true, NULL);
    gegenstelle(1);
    laufen(3000);
    char t[400];
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"standby\"}", t, sizeof t) == 202, "Absicht: %s", t);
    const uint16_t id = letzte_absicht()->id;
    PRUEFE(letzte_absicht()->zustand == NA_AUSSTEHEND && T.laeuft, "Tastenfolge läuft nicht: %s", g_grund);
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"platine.software\":\"eigen\"}", t, sizeof t) == 200, "PUT /regeln: %s", t);
    laufen(400);
    PRUEFE(!T.laeuft && E->anzahl == 0 && na_finden(K, id)->zustand == NA_GESCHEITERT && strstr(na_finden(K, id)->grund, "gewechselt"),
           "laufende Absicht nicht abgebrochen: %s", na_finden(K, id)->grund);
    const size_t vor = g_raus_n;
    laufen(3000);
    PRUEFE(g_raus_n == vor, "nach dem Abbruch weiter gesendet");
    // Gegenprobe: ohne Wechsel läuft dieselbe Folge weiter
    aufbau(true, NULL);
    gegenstelle(1);
    laufen(3000);
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"standby\"}", t, sizeof t) == 202, "Absicht: %s", t);
    laufen(400);
    PRUEFE(T.laeuft && letzte_absicht()->zustand == NA_AUSSTEHEND, "Gegenprobe: Folge läuft nicht");
}

static void wechsel_leert_sofort(void)
{
    printf("Teil B: beim Umschalten steht kein alter Messwert mehr da\n");
    aufbau(true, NULL);
    gegenstelle(1);
    laufen(3000);
    PRUEFE(zahl("kessel.kaffee.ist") == 96, "Vorbereitung");
    n_sendeweg_t leer = {0};
    n_regel_neu_beginnen(&R);
    n_kern_quelle_setzen(K, &R, &leer);
    PRUEFE(isnan(zahl("kessel.kaffee.ist")) && isnan(zahl("kessel.kaffee.soll")) && isnan(zahl("maschine.seite")), "alter Wert nach dem Umschalten");
    PRUEFE(K->pf.sendeweg.ausfuehren == NULL, "Sendeweg nicht getauscht");
    n_kern_quelle_setzen(K, NULL, &leer);
    PRUEFE(isnan(zahl("kessel.kaffee.ist")) && quelle_ist("leitung"), "Rückweg");
}

static void kennung_ersatz(void)
{
    printf("Teil B: Kennung\n");
    // An der Trägerplatine kann kein STM32 der Ersatzplatine hängen: Seine Kennung schaltet den Flasher nicht frei
    aufbau(true, NULL);
    g_geraet = RR_G_ERSATZPLATINE;
    gegenstelle(2);
    laufen(4000);
    PRUEFE(R.hallo_da && R.hallo.geraet == RR_G_ERSATZPLATINE && !nrk_ersatz(K), "Flasher auf der Trägerplatine");
    // keine Kennung (10 Byte): die Vorgabe der Trägerplatine gilt
    aufbau(true, NULL);
    g_geraet = RR_G_NICHT_GENANNT;
    gegenstelle(2);
    laufen(4000);
    PRUEFE(R.hallo_da && n_regel_geraet(&R) == RR_G_ORIGINALPLATINE, "Vorgabe ohne Kennung");
    // Gegenprobe Ersatzplatine: ohne Vorgabe, STM32 ohne Kennung wie heute → alles wie bisher
    aufbau(true, NULL);
    R.geraet_vorgabe = RR_G_NICHT_GENANNT;
    g_geraet = RR_G_NICHT_GENANNT;
    gegenstelle(2);
    g_st.netz = RR_N_SCHALTER;
    g_st.leck = RR_S_TROCKEN;
    g_st.strom_maschine_ma = 2000;
    laufen(4000);
    char t[2000];
    PRUEFE(nrk_ersatz(K) && zahl("maschine.leck") == 0 && zahl("netz.leistung_w") == 460, "Gegenprobe: Ersatzplatine verändert");
    PRUEFE(rest("GET", "/api/v1/regel/stm32", NULL, t, sizeof t) == 200, "Gegenprobe: Flasher fehlt auf der Ersatzplatine");
    PRUEFE(!n_kern_ruhe_dunkel(K), "Gegenprobe: Schalter ein");
    g_st.netz = 0;
    laufen(400);
    PRUEFE(n_kern_ruhe_dunkel(K), "Gegenprobe: Netzschalter aus = dunkel");
}

// Block leitung.platine in GET /system: Text ab "platine" bis zur Klammer, leer = kein Block
static const char *system_platine(void)
{
    static char t[16384], aus[400];
    aus[0] = 0;
    PRUEFE(rest("GET", "/api/v1/system", NULL, t, sizeof t) == 200, "GET /system");
    const char *a = strstr(t, "\"platine\":"), *e = a ? strchr(a, '}') : NULL;
    if (e) snprintf(aus, sizeof aus, "%.*s", (int)(e - a + 1), a);
    return aus;
}

// Das eigene DWIN folgt der Quelle: nie bleibt ein Wert der bisherigen Software stehen
static void dwin(void)
{
    printf("Teil B: eigenes DWIN beim Wechsel der Quelle\n");
    char t[400];
    aufbau(true, NULL);
    D = nd_neu(g_mono);
    memset(g_dw, 0xFF, sizeof g_dw);
    o_kaffee = 1096;
    gegenstelle(1);
    laufen(6000);
    PRUEFE(dwin_kaffee() == 96 && nd_seite(D) != DW_SEITE_KEINE_DATEN, "Originalsoftware: DWIN zeigt %d, Seite %d", dwin_kaffee(), nd_seite(D));
    // feste Wahl „eigen“, während noch die Originalsoftware spricht: keine Werte, also „–“ und „Keine Daten“
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"platine.software\":\"eigen\"}", t, sizeof t) == 200, "PUT /regeln: %s", t);
    laufen(1000);
    PRUEFE(dwin_kaffee() == -1 && nd_seite(D) == DW_SEITE_KEINE_DATEN, "alter Wert auf dem DWIN: %d, Seite %d", dwin_kaffee(), nd_seite(D));
    gegenstelle(2);
    g_st.t_kaffee = 8800;
    laufen(3000);
    PRUEFE(dwin_kaffee() == 88 && nd_seite(D) != DW_SEITE_KEINE_DATEN, "eigene Software: DWIN zeigt %d, Seite %d", dwin_kaffee(), nd_seite(D));
    // und von selbst zurück
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"platine.software\":\"auto\"}", t, sizeof t) == 200, "PUT /regeln: %s", t);
    gegenstelle(1);
    laufen(8000);
    PRUEFE(quelle_ist("leitung") && dwin_kaffee() == 96, "zurück zur Originalsoftware: DWIN zeigt %d", dwin_kaffee());
    nd_frei(D);
    D = NULL;
}

static void systemblock(void)
{
    printf("Teil B: GET /system, leitung.platine\n");
    char soll[400];
    aufbau(true, NULL);
    PRUEFE(strcmp(system_platine(), "\"platine\":{\"wahl\":\"auto\",\"erkannt\":null,\"quelle\":\"original\",\"rahmen_original\":0,"
                                    "\"rahmen_eigen\":0,\"wechsel\":0,\"zurueckgehalten\":0}") == 0, "vor der Erkennung: %s", system_platine());
    gegenstelle(2);
    laufen(3000);
    snprintf(soll, sizeof soll, "\"platine\":{\"wahl\":\"auto\",\"erkannt\":\"eigen\",\"quelle\":\"eigen\",\"rahmen_original\":0,"
                                "\"rahmen_eigen\":%u,\"wechsel\":1,\"zurueckgehalten\":%u}", (unsigned)P.gueltig[NSW_EIGEN], (unsigned)P.zurueckgehalten);
    PRUEFE(strcmp(system_platine(), soll) == 0, "eigene Software: %s statt %s", system_platine(), soll);
    g_info_ohne = true;   // Gegenprobe: Brückenplatine und Ersatzplatine haben den Block nicht
    PRUEFE(!system_platine()[0], "Block auf einem anderen Board: %s", system_platine());
    g_info_ohne = false;
}

static void einstellung(void)
{
    printf("Teil B: Einstellung über REST, Neustart, Stromausfall, Rauschen\n");
    aufbau(true, NULL);
    char t[400];
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"platine.software\":\"eigen\"}", t, sizeof t) == 200, "PUT /regeln: %s", t);
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"platine.software\":\"quatsch\"}", t, sizeof t) >= 400, "falscher Wert angenommen");
    PRUEFE(n_kern_platine_wahl(K) == NSW_W_EIGEN, "Wahl");
    gegenstelle(1);
    laufen(6000);
    PRUEFE(quelle_ist("regel") && g_raus_n == 0 && P.sprache == NSW_UNBEKANNT, "feste Wahl eigen: Original beantwortet (%zu Bytes)", g_raus_n);
    gegenstelle(2);
    laufen(3000);
    PRUEFE(n_regel_verbunden(&R) && g_raus_n > 0, "feste Wahl eigen: nicht verbunden");
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"platine.software\":\"original\"}", t, sizeof t) == 200, "PUT /regeln: %s", t);
    laufen(400);
    const size_t vor = g_raus_n;
    laufen(3000);
    PRUEFE(quelle_ist("leitung") && g_raus_n == vor, "feste Wahl original: weiter an die eigene Software gesendet");

    // Stromausfall: Quelle bleibt, gesendet wird nichts, danach neu erkannt
    aufbau(true, NULL);
    gegenstelle(2);
    laufen(3000);
    g_versorgt = false;
    laufen(100);
    const size_t v2 = g_raus_n;
    laufen(5000);
    PRUEFE(g_raus_n == v2 && P.sprache == NSW_UNBEKANNT && quelle_ist("regel"), "ohne Strom gesendet");
    g_versorgt = true;
    laufen(2000);
    PRUEFE(P.sprache == NSW_EIGEN && g_raus_n > v2 && n_regel_verbunden(&R), "nach dem Stromausfall nicht verbunden");

    // Rauschen: 4 MB Zufall über Zerleger und Kern, vor der Erkennung und im Betrieb
    aufbau(true, NULL);
    uint32_t z = 0x2F6E2B1u;
    for (int i = 0; i < 4 << 20; i++) {
        z ^= z << 13, z ^= z >> 17, z ^= z << 5;
        uint8_t b = (uint8_t)(z >> 11);
        // jedes 16. Byte ein Muster, das zu Rahmenanfängen und COBS-Trennern passt: schärfer als reiner Zufall
        if ((z & 15) == 0) b = (uint8_t[]){0x5A, 0xA5, 0x00, 0x82}[(z >> 4) & 3];
        if (i % 11 == 0) g_mono++;
        zur_n(&b, 1);
        if (i % 1024 == 0) b_quelle_pruefen();
    }
    PRUEFE(P.sprache == NSW_UNBEKANNT && g_quelle == NSW_UNBEKANNT && g_raus_n == 0, "Rauschen erkannt oder beantwortet (%u/%u)",
           P.gueltig[NSW_ORIGINAL], P.gueltig[NSW_EIGEN]);
    gegenstelle(1);
    laufen(2000);
    PRUEFE(P.sprache == NSW_ORIGINAL, "Gegenprobe: nach dem Rauschen nicht erkannt");
    for (int i = 0; i < 1 << 18; i++) {
        z ^= z << 13, z ^= z >> 17, z ^= z << 5;
        uint8_t b = (uint8_t)(z >> 11);
        zur_n(&b, 1);
        if (i % 110 == 0) laufen(10);
    }
    PRUEFE(P.sprache == NSW_ORIGINAL && P.erkannt == 1, "Rauschen hat umgeschaltet");
}

// Über Neustarts Gemerktes gehört zu einer Software: normale Sollwerte (Standby in Stufen) und die Startwörter der Maschine
static char *g_gespeichert;
static void speichern(void *ctx, const char *json)
{
    (void)ctx;
    free(g_gespeichert);
    g_gespeichert = strdup(json);
}

static void neustart(void)
{
    printf("Teil B: Gemerktes über Neustarts\n");
    const n_sendeweg_t leer = {0};
    aufbau(true, NULL);
    K->pf.einstellungen_speichern = speichern;
    gegenstelle(1);
    laufen(3000);
    PRUEFE(K->gs_da[1], "Vorbereitung: Startwörter der Originalsoftware fehlen");
    K->ll_normal = true;
    K->ll_kaffee = nw_zahl(96);
    K->ll_dampf = nw_zahl(124);
    nk_einstellungen_speichern(K);
    PRUEFE(g_gespeichert && !strstr(g_gespeichert, "quelle_eigen"), "Original: Merker gespeichert");
    char *merk = strdup(g_gespeichert);
    // Neustart von N, wieder Originalsoftware: Gemerktes gilt noch
    aufbau(true, merk);
    PRUEFE(K->ll_normal && K->gs_da[1], "Vorbereitung: nicht geladen");
    n_kern_quelle_setzen(K, NULL, &leer);
    PRUEFE(K->ll_normal && K->ll_kaffee.z == 96 && K->gs_da[1], "Gemerktes nach dem Neustart verloren");
    // Neustart von N, jetzt eigene Software: Sollwerte des Originals dürfen nicht zurückgeschrieben werden
    aufbau(true, merk);
    K->pf.einstellungen_speichern = speichern;
    gegenstelle(2);
    laufen(3000);
    PRUEFE(!K->ll_normal && !K->gs_da[1] && K->quelle_eigen, "Gemerktes der Originalsoftware bleibt");
    PRUEFE(strstr(g_gespeichert, "\"quelle_eigen\":true") != NULL, "Merker nicht gespeichert");
    char *merk2 = strdup(g_gespeichert);
    // Neustart mit eigener Software: Merker passt, nichts wird verworfen. Kommt danach das Original: verworfen
    aufbau(true, merk2);
    K->ll_normal = true;
    n_kern_quelle_setzen(K, &R, &leer);
    PRUEFE(K->ll_normal && K->quelle_eigen, "eigene Software: Gemerktes nach dem Neustart verloren");
    aufbau(true, merk2);
    K->ll_normal = true;
    n_kern_quelle_setzen(K, NULL, &leer);
    PRUEFE(!K->ll_normal && !K->quelle_eigen, "Gemerktes der eigenen Software gilt am Original weiter");
    free(merk);
    free(merk2);
}

// ------------------------------------------------------------------ Teil C: eigene Software im Betrieb
static int64_t utc_ms(int j, int mo, int t, int h, int mi, int s)
{
    return (nz_tage_civil(j, mo, t) * 86400 + h * 3600 + mi * 60 + s) * 1000;
}

// Kern neu mit dieser Uhrzeit, eigene Software spricht
static void eigen_um(int64_t wand)
{
    const int64_t vorher = g_wand_start;
    g_wand_start = wand;
    aufbau(true, NULL);
    g_wand_start = vorher;
    gegenstelle(2);
}

static bool oz_stimmt(int versatz_s) { return g_oz.wert == g_oz.wand / 1000 + versatz_s; }

static void ortszeit(void)
{
    printf("Teil C: Ortszeit für das Display am Mainboard\n");
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);   // wie main/main.cpp
    tzset();
    // Winter: sofort nach der Verbindung, noch vor dem Einlesen aller Einstellungen, dann alle 10 min
    eigen_um(utc_ms(2026, 12, 23, 6, 30, 0));
    laufen(3000);
    PRUEFE(g_oz.n == 1 && oz_stimmt(3600), "Winter: %d Befehle, Wert %d", g_oz.n, g_oz.wert);
    PRUEFE(g_oz.gelesen < RR_E_ANZAHL, "erst nach dem Einlesen aller Einstellungen");
    PRUEFE(g_zeit_n == 1, "ZEIT fehlt oder kommt doppelt (%d)", g_zeit_n);
    laufen(590000);
    PRUEFE(g_oz.n == 1, "vor Ablauf der 10 min noch einmal");
    laufen(10000);
    PRUEFE(g_oz.n == 2 && oz_stimmt(3600), "nach 10 min: %d Befehle", g_oz.n);
    // Leitung weg und wieder da, danach Neustart der Gegenstelle (sieht N nicht mehr): jedes Mal sofort
    g_wer = 0;
    laufen(5000);
    g_wer = 2;
    g_gelesen = g_raus_n;
    laufen(2000);
    PRUEFE(g_oz.n == 3, "nach dem Wiederanstecken: %d Befehle", g_oz.n);
    gegenstelle(2);
    laufen(3000);
    PRUEFE(g_oz.n == 4 && oz_stimmt(3600), "nach dem Neustart der Gegenstelle: %d Befehle", g_oz.n);
    // Sommerzeit beginnt am 28.03.2027 um 01:00 UTC und endet am 25.10.2026 um 01:00 UTC: sofort neu, im Herbst eine Stunde zurück
    static const struct { int j, mo, t, vor, nach; } wechsel[] = {{2027, 3, 28, 3600, 7200}, {2026, 10, 25, 7200, 3600}};
    for (int i = 0; i < 2; i++) {
        eigen_um(utc_ms(wechsel[i].j, wechsel[i].mo, wechsel[i].t, 0, 59, 50));
        laufen(8000);
        const int32_t vor = g_oz.wert;
        PRUEFE(g_oz.n == 1 && oz_stimmt(wechsel[i].vor), "vor der Umstellung %d: %d Befehle, Wert %d", i, g_oz.n, g_oz.wert);
        laufen(3000);
        PRUEFE(g_oz.n == 2 && oz_stimmt(wechsel[i].nach) && (g_oz.wert < vor) == (i == 1), "nach der Umstellung %d: %d Befehle", i, g_oz.n);
        laufen(60000);
        PRUEFE(g_oz.n == 2, "nach der Umstellung %d wiederholt", i);
    }
    // Uhr noch nicht gestellt: nichts. Sobald sie steht: sofort. Uhr zurückgestellt: bleibt höchstens 10 min falsch
    eigen_um(5000);
    laufen(20000);
    PRUEFE(g_oz.n == 0 && g_zeit_n == 0, "Zeit ohne gestellte Uhr geschickt");
    g_wand = utc_ms(2026, 12, 23, 6, 30, 0);
    laufen(1000);
    PRUEFE(g_oz.n == 1 && oz_stimmt(3600), "Uhr gestellt: %d Befehle", g_oz.n);
    g_wand -= 7200000;
    laufen(1000);
    PRUEFE(g_oz.n == 2 && oz_stimmt(3600), "Uhr zurückgestellt: %d Befehle", g_oz.n);
    // Im Zustand START lehnt der Regelkern den Befehl ab (or_kern.c): warten statt stören
    eigen_um(utc_ms(2026, 12, 23, 6, 30, 0));
    g_st.zustand = RR_Z_START;
    laufen(3000);
    PRUEFE(g_oz.n == 0 && R.hallo_da, "im Zustand START geschickt");
    g_st.zustand = RR_Z_STANDBY;
    laufen(500);
    PRUEFE(g_oz.n == 1, "nach START: %d Befehle", g_oz.n);
    // abgelehnt oder ohne Antwort: bald noch einmal, nicht erst nach 10 min
    static const int nochmal[] = {RR_FALSCHER_ZUSTAND, -1};
    for (int i = 0; i < 2; i++) {
        eigen_um(utc_ms(2026, 12, 23, 6, 30, 0));
        g_oz.antwort = nochmal[i];
        laufen(3000);
        const int n0 = g_oz.n;
        g_oz.antwort = RR_OK;
        laufen(3000);
        const int n1 = g_oz.n;
        PRUEFE(n0 >= 1 && n0 <= 2 && n1 - n0 <= 1 && g_oz.ok == 1, "Antwort %d: %d, dann %d Befehle, %d ok", nochmal[i], n0, n1, g_oz.ok);
        laufen(60000);
        PRUEFE(g_oz.n == n1, "nach dem Erfolg wiederholt");
    }
    // Die Gegenstelle kennt den Befehl nicht: einmal, dann Ruhe bis zu ihrem nächsten Neustart. ZEIT geht weiter
    eigen_um(utc_ms(2026, 12, 23, 6, 30, 0));
    g_oz.antwort = RR_UNBEKANNT;
    laufen(25 * 60000);
    PRUEFE(g_oz.n == 1 && g_zeit_n == 3, "UNBEKANNT: %d Befehle, ZEIT %d", g_oz.n, g_zeit_n);
    gegenstelle(2);
    laufen(3000);
    PRUEFE(g_oz.n == 2, "nach dem Neustart nicht neu versucht");
    // Keine Uhr am Display trotz OK: alle 15 s noch einmal, und Ruhe, sobald sie steht
    eigen_um(utc_ms(2026, 12, 23, 6, 30, 0));
    g_oz.uhr_fehlt = true;
    laufen(63000);
    PRUEFE(g_oz.n == 5, "ohne RR_FL_UHR: %d Befehle", g_oz.n);
    g_oz.uhr_fehlt = false;
    laufen(16000);
    const int bis = g_oz.n;
    laufen(120000);
    PRUEFE(bis == 6 && g_oz.n == bis, "Uhr steht: %d, dann %d Befehle", bis, g_oz.n);
    // Die Uhr geht verloren, ohne dass sich der Chip neu meldet (Display ab- und wieder angesteckt)
    g_st.flags &= (uint8_t)~RR_FL_UHR;
    laufen(500);
    PRUEFE(g_oz.n == bis + 1, "Uhr verloren: %d Befehle", g_oz.n);
    // Gegenproben: Ersatzplatine nie, ohne Sendefreigabe nie
    eigen_um(utc_ms(2026, 12, 23, 6, 30, 0));
    R.geraet_vorgabe = g_geraet = RR_G_NICHT_GENANNT;
    laufen(11 * 60000);
    PRUEFE(nrk_ersatz(K) && g_oz.n == 0 && g_zeit_n == 2, "Ersatzplatine: ORTSZEIT %d, ZEIT %d", g_oz.n, g_zeit_n);
    aufbau(false, NULL);
    gegenstelle(2);
    laufen(5000);
    PRUEFE(g_oz.n == 0 && g_raus_n == 0, "ohne Freigabe geschickt");
    unsetenv("TZ");
    tzset();
}

// Trägerplatine an CN4: nur unsere eigene Software, kein Display am ESP
static void an_cn4(void)
{
    printf("Teil C: Trägerplatine an CN4, ohne eigenes Display\n");
    g_cn4 = true;
    char t[16384];
    // niemand, die Originalsoftware (falsch gesteckt) und Rauschen: kein Byte hinaus, auch wenn die Einstellung „original“ sagt
    aufbau(true, NULL);
    gegenstelle(0);
    laufen(5000);
    PRUEFE(g_raus_n == 0, "stille Leitung: %zu Bytes gesendet", g_raus_n);
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"platine.software\":\"original\"}", t, sizeof t) == 200, "PUT /regeln: %s", t);
    gegenstelle(1);
    laufen(6000);
    PRUEFE(g_raus_n == 0 && P.gueltig[NSW_ORIGINAL] > 0 && P.sprache == NSW_UNBEKANNT && quelle_ist("regel"),
           "Originalsoftware an CN4: %zu Bytes gesendet, erkannt %d", g_raus_n, P.sprache);
    PRUEFE(isnan(zahl("kessel.kaffee.ist")), "Werte aus DGUS an CN4");
    uint32_t z = 0x51A3u;
    g_wer = 0;
    for (int i = 0; i < 1 << 18; i++) {
        z ^= z << 13, z ^= z >> 17, z ^= z << 5;
        const uint8_t b = (uint8_t)(z >> 11);
        zur_n(&b, 1);
        if (i % 110 == 0) laufen(10);
    }
    PRUEFE(g_raus_n == 0, "Rauschen beantwortet");
    // eigene Software: verbindet sich, Absicht wirkt
    gegenstelle(2);
    laufen(4000);
    PRUEFE(n_regel_verbunden(&R) && n_regel_bereit(&R) && zahl("kessel.kaffee.ist") == 92.5, "eigene Software nicht verbunden");
    PRUEFE(g_oz.n == 1, "Ortszeit an CN4: %d Befehle", g_oz.n);
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"standby\"}", t, sizeof t) == 202, "Absicht: %s", t);
    laufen(1500);
    PRUEFE(g_befehle == 1 && letzte_absicht()->zustand == NA_ERLEDIGT, "Standby über CN4");
    // nichts davon meldet ein fehlendes Display
    PRUEFE(rest("GET", "/api/v1/system", NULL, t, sizeof t) == 200 && strstr(t, "\"betrieb\":\"cn4\""), "Betrieb in /system");
    cJSON *zu = zustand();
    const cJSON *m;
    cJSON_ArrayForEach(m, cJSON_GetObjectItemCaseSensitive(zu, "meldungen"))
        PRUEFE(!strstr(cJSON_GetObjectItemCaseSensitive(m, "text")->valuestring, "isplay"), "Meldung zum Display");
    cJSON_Delete(zu);
    // Gegenstelle verstummt: nach 2 s nichts mehr
    g_wer = 0;
    laufen(2100);
    const size_t vor = g_raus_n;
    laufen(5000);
    PRUEFE(g_raus_n == vor, "an eine stumme Gegenstelle gesendet");
    // ohne Sendefreigabe: Werte ja, kein Byte
    aufbau(false, NULL);
    gegenstelle(2);
    laufen(5000);
    PRUEFE(g_raus_n == 0 && P.unterdrueckt > 0 && zahl("kessel.kaffee.ist") == 92.5, "ohne Freigabe %zu Bytes", g_raus_n);
    sagt_ohne_senden("CN4");
    g_cn4 = false;
    // Gegenprobe: dieselbe Firmware am TFT-Stecker antwortet der Originalsoftware
    aufbau(true, NULL);
    gegenstelle(1);
    laufen(6000);
    PRUEFE(g_raus_n > 0 && P.sprache == NSW_ORIGINAL, "Gegenprobe TFT-Stecker");
}

static const char *leitung_lage(void)
{
    static char l[16];
    cJSON *z = zustand();
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(z, "regel"), "leitung");
    snprintf(l, sizeof l, "%s", cJSON_IsString(x) ? x->valuestring : "?");
    cJSON_Delete(z);
    return l;
}

static int im_journal(const char *text)
{
    static char t[65536];
    int n = 0;
    if (rest("GET", "/api/v1/journal", NULL, t, sizeof t) != 200) return -1;
    for (const char *p = t; (p = strstr(p, text)); p++) n++;
    return n;
}

// Nach Suche oder Update muss alles weiterlaufen, was an n_regel hängt: die Diagnose bekommt STATUS (status_hook), N ist bereit
static int g_hook_n;
static void (*g_hook_alt)(void *, const rr_status_t *, int64_t);
static void hook_zaehlen(void *ctx, const rr_status_t *s, int64_t ms)
{
    g_hook_n++;
    g_hook_alt(ctx, s, ms);
}
static void weiter(const char *wonach)
{
    const int vor = g_hook_n;
    laufen(1000);
    PRUEFE(g_hook_n - vor >= 9, "%s: Diagnose bekommt keinen STATUS mehr (%d)", wonach, g_hook_n - vor);
    PRUEFE(n_regel_bereit(&R) && zahl("kessel.kaffee.ist") == 92.5 && strcmp(leitung_lage(), "ok") == 0, "%s: %s", wonach, leitung_lage());
    PRUEFE(im_journal("Ereignisse verpasst") == 0, "%s: Ereignisse verpasst", wonach);
}

// Betrieb und Lader teilen sich CN4 (n_cn4.c)
static void cn4_update(void)
{
    printf("Teil C: Suche nach der Baudrate, Lader und Update an CN4\n");
    g_cn4 = true;
    static uint8_t bild[4096 + 40];
    char t[16384];
    nla_abbild_t a;
    const char *grund = NULL;
    lader_abbild_bauen(bild, sizeof bild, 0x0102, 7);
    PRUEFE(nla_abbild_pruefen(bild, sizeof bild, &a, &grund), "Abbild: %s", grund ? grund : "?");
    aufbau(true, NULL);
    memset(&g_l, 0, sizeof g_l);
    gegenstelle(2);
    g_st.zustand = RR_Z_STANDBY;
    laufen(5000);
    g_hook_alt = R.status_hook;
    PRUEFE(g_hook_alt != NULL, "Diagnose hört nicht zu");
    R.status_hook = hook_zaehlen;
    weiter("Start");

    // Die Freigabe fürs Heizen gibt nur der Einrichtungsassistent
    int st = rest("PUT", "/api/v1/regel/einstellungen/kennlinie_belegt", "{\"wert\":1}", t, sizeof t);
    PRUEFE(st == 409 && strstr(t, "einrichtung"), "kennlinie_belegt: %d %s", st, t);
    st = rest("PUT", "/api/v1/regel/einstellungen/takt_korrektur", "{\"wert\":5}", t, sizeof t);
    PRUEFE(st == 200 || st == 202, "takt_korrektur: %d %s", st, t);

    // Müll statt Rahmen: N sucht die Baudrate, sendet nichts, und danach läuft alles wieder
    g_wer = 0;
    laufen(2500);
    const size_t vor = g_raus_n;
    bool gesucht = false;
    for (int i = 0; i < 1500; i++) {
        const uint8_t m[3] = {(uint8_t)(0x55 + i), 0x81, (uint8_t)i};
        zur_n(m, 3);
        laufen(10);
        gesucht |= R.flash_ruhe;
        if (R.flash_ruhe) PRUEFE(n_regel_lage(&R) == NRG_L_STILL, "Suche gilt als %s", n_regel_lage_text(n_regel_lage(&R)));
    }
    PRUEFE(gesucht && g_baud != 0 && g_raus_n == vor, "Suche: %d, Baud %u, %zu Bytes", gesucht, (unsigned)g_baud, g_raus_n - vor);
    g_wer = 2;
    g_gelesen = g_raus_n;
    laufen(20000);
    PRUEFE(!R.flash_ruhe && g_baud == 115200, "nach der Suche: Baud %u", (unsigned)g_baud);
    weiter("Suche");

    // Update im Standby. Ein „Ein“ von mittendrin darf danach nicht mehr ankommen
    PRUEFE(nla_starten(&C4.lader, &a) == NULL, "Update beginnt nicht");
    for (int i = 0; i < 1000 && !g_l.bloecke; i++) laufen(10);
    PRUEFE(n_regel_lage(&R) == NRG_L_UPDATE, "während des Updates: %s", n_regel_lage_text(n_regel_lage(&R)));
    const int befehle = g_befehle, hallos = (int)R.hallo_antworten;
    rest("POST", "/api/v1/absicht", "{\"art\":\"ein\"}", t, sizeof t);
    for (int i = 0; i < 6000 && nla_laeuft(&C4.lader); i++) laufen(10);
    PRUEFE(!nla_fehler(&C4.lader) && !nla_aktiv(&C4.lader), "Update: %s", nla_fehler(&C4.lader) ? nla_fehler(&C4.lader) : "noch aktiv");
    PRUEFE(g_l.bloecke == 33 && memcmp(g_l.flash, bild, sizeof bild) == 0, "%d Blöcke geschrieben", g_l.bloecke);
    PRUEFE(g_l.fremde == 0, "%d fremde Rahmen an den Lader", g_l.fremde);
    laufen(8000);
    PRUEFE(g_wer == 2 && g_befehle == befehle && g_st.zustand == RR_Z_STANDBY, "alter Befehl nach dem Update angekommen");
    PRUEFE((int)R.hallo_antworten > hallos && R.hallo.fw_version == 0x0102, "Version %04x", R.hallo.fw_version);
    weiter("Update");

    // Der Chip landet von selbst im Lader (Programm beschädigt): sagen, was los ist, und nichts versprechen
    g_wer = 3;
    g_l.zustand = RR_LZ_LEER;
    g_l.ab = g_l.meldung = g_mono;
    laufen(1200);
    PRUEFE(strcmp(leitung_lage(), "lader") == 0 && !n_regel_verbunden(&R), "im Lader: %s", leitung_lage());
    laufen(5000);
    PRUEFE(im_journal("Platine steht im Lader") == 1, "Logbuch: %d", im_journal("Platine steht im Lader"));
    PRUEFE(g_l.fremde == 0, "%d fremde Rahmen an den Lader", g_l.fremde);
    // Update aus dem Lader heraus
    PRUEFE(nla_starten(&C4.lader, &a) == NULL, "Update aus dem Lader beginnt nicht");
    for (int i = 0; i < 6000 && nla_laeuft(&C4.lader); i++) laufen(10);
    PRUEFE(!nla_fehler(&C4.lader), "aus dem Lader: %s", nla_fehler(&C4.lader));
    laufen(8000);
    weiter("Update aus dem Lader");

    // Tor für die Rettung: nur INFO, nur mit Freigabe, Strom und an CN4
    uint8_t f[RR_LEITUNG_MAX * 2];
    const uint8_t info = RR_L_INFO, start = RR_L_START;
    f[0] = 0;
    const size_t li = 1 + rr_rahmen_bauen(RR_LADER, 1, &info, 1, f + 1);
    PRUEFE(nsw_wecken(&P, f, li), "INFO nicht durchgelassen");
    PRUEFE(!nsw_wecken(&P, f, li - 1), "halber Rahmen");
    const size_t l2 = li + rr_rahmen_bauen(RR_LADER, 2, &start, 1, f + li);
    PRUEFE(!nsw_wecken(&P, f, l2), "START blind durchgelassen");
    PRUEFE(!nsw_wecken(&P, f + li, l2 - li), "START allein");
    PRUEFE(!nsw_wecken(&P, f, li + 3), "INFO mit angefangenem Rahmen dahinter");
    const size_t lb = rr_rahmen_bauen(RR_HERZ, 1, NULL, 0, f);
    PRUEFE(!nsw_wecken(&P, f, lb), "HERZ blind durchgelassen");
    const size_t lt = rr_rahmen_bauen(RR_DIAG_LESEN, 1, &info, 1, f);   // sieht bis auf den Typ aus wie INFO
    PRUEFE(!nsw_wecken(&P, f, lt), "fremder Typ blind durchgelassen");
    rr_rahmen_bauen(RR_LADER, 1, &info, 1, f);
    P.versorgt = false;
    PRUEFE(!nsw_wecken(&P, f, li - 1), "ohne Strom");
    P.versorgt = true;
    P.freigabe = false;
    PRUEFE(!nsw_wecken(&P, f, li - 1), "ohne Freigabe");
    P.freigabe = true;
    P.wahl = NSW_W_AUTO;
    PRUEFE(!nsw_wecken(&P, f, li - 1), "am TFT-Stecker");
    P.wahl = NSW_W_EIGEN;
    PRUEFE(nsw_wecken(&P, f, li - 1), "Gegenprobe");
    // Ohne Auftrag des Benutzers weckt niemand: stille Leitung, kein Lauf
    g_wer = 0;
    laufen(3000);
    const size_t still = g_raus_n;
    laufen(20000);
    PRUEFE(g_raus_n == still, "ohne Auftrag geweckt");
    g_cn4 = false;
    g_fw = 0x0001;
    g_crc = 0;
}

// Standby in Stufen zählt erst nach der Heizphase
static void durchwaermen(void)
{
    const int32_t vorher = g_einst[RR_E_SOLL_KAFFEE];
    int min = 0;
    laufen(6 * 60000);                       // noch kalt, länger als das Absenken in den Tests (5 min)
    PRUEFE(!nk_durchgewaermt(K) && g_einst[RR_E_SOLL_KAFFEE] == vorher, "kalt abgesenkt");
    g_st.t_kaffee = (int16_t)vorher;
    g_st.t_dampf = (int16_t)g_einst[RR_E_SOLL_DAMPF];
    for (; min < 30 && !nk_durchgewaermt(K); min++) laufen(60000);
    PRUEFE(nk_durchgewaermt(K), "nach %d min nicht durchgewärmt", min);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == vorher && !strcmp(K->ll_phase, "bereit"), "beim Aufheizen abgesenkt");
}

// Am Display des Mainboards bedient, während „Standby in Stufen“ abgesenkt hat: gilt als lokale Bedienung, und der dort
// gewählte Sollwert bleibt. Ohne diese Regel schriebe N den alten zurück.
static void mainboard_display(void)
{
    printf("Teil C: Bedienen am Mainboard-Display gegen „Standby in Stufen“\n");
    char t[600];
    aufbau(true, NULL);
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"leerlauf.absenken_nach_min\":5,\"leerlauf.standby_nach_min\":20}", t, sizeof t) == 200,
           "PUT /regeln: %s", t);
    g_einst[RR_E_SOLL_KAFFEE] = 9500;
    g_einst[RR_E_SOLL_DAMPF] = 12300;
    gegenstelle(2);
    durchwaermen();
    laufen(3 * 60000);
    PRUEFE(zahl("kessel.kaffee.soll") == 95 && g_einst[RR_E_SOLL_KAFFEE] == 9500, "zu früh abgesenkt");
    // ECO am Display umgeschaltet: zählt als Bedienung, der Leerlauf beginnt neu
    g_einst[RR_E_ECO_AN] = !g_einst[RR_E_ECO_AN];
    laufen(4 * 60000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9500, "trotz Bedienung am Display abgesenkt");
    laufen(2 * 60000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9000 && g_einst[RR_E_SOLL_DAMPF] == 11700, "nicht abgesenkt (%d, %d)",
           (int)g_einst[RR_E_SOLL_KAFFEE], (int)g_einst[RR_E_SOLL_DAMPF]);
    PRUEFE(strcmp(K->ll_phase, "abgesenkt") == 0 && K->ll_kaffee.z == 95 && K->ll_dampf.z == 123, "Phase %s", K->ll_phase);
    // jetzt am Display Kaffee auf 93: der bleibt, der Dampfkessel geht zurück auf 123
    g_einst[RR_E_SOLL_KAFFEE] = 9300;
    g_st.soll_kaffee = 9300;
    laufen(3000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9300, "Wahl am Display überschrieben: %d", (int)g_einst[RR_E_SOLL_KAFFEE]);
    PRUEFE(g_einst[RR_E_SOLL_DAMPF] == 12300, "Dampf nicht wiederhergestellt: %d", (int)g_einst[RR_E_SOLL_DAMPF]);
    PRUEFE(zahl("kessel.kaffee.soll") == 93 && zahl("kessel.dampf.soll") == 123 && !K->ll_normal, "Anzeige nach der Bedienung");
    laufen(4 * 60000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9300, "gleich wieder abgesenkt");
    // Gegenprobe: ohne Bedienung geht es nach 20 min in Standby
    PRUEFE(g_befehle == 0, "Standby zu früh");
    laufen(17 * 60000);
    PRUEFE(g_befehle == 1 && g_st.zustand == RR_Z_STANDBY, "Standby nach Leerlauf fehlt");
}

// Abgesenkt wecken ohne Hebel: „Ein“ aus der App. Es geht bis zur Hauptplatine, damit auch ihre Standby-Frist neu beginnt
static void wecken(void)
{
    printf("Teil C: Aus der Absenkung wecken, ohne den Hebel\n");
    char t[600];
    aufbau(true, NULL);
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"leerlauf.absenken_nach_min\":5}", t, sizeof t) == 200, "PUT /regeln: %s", t);
    g_einst[RR_E_SOLL_KAFFEE] = 9600;
    g_einst[RR_E_SOLL_DAMPF] = 12400;
    gegenstelle(2);
    laufen(2000);
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"ein\"}", t, sizeof t) == 409 && strstr(t, "läuft schon"), "nicht abgesenkt: %s", t);
    durchwaermen();
    // Uhr gestellt (NTP nach einem Neustart): zählt weiter, statt sofort abzusenken
    n_kern_zeitsprung(K, g_wand, g_wand + 3600000);
    g_wand += 3600000;
    laufen(3000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9600 && !strcmp(K->ll_phase, "bereit"), "nach dem Stellen der Uhr abgesenkt");
    laufen(6 * 60000);
    PRUEFE(!strcmp(K->ll_phase, "abgesenkt") && g_einst[RR_E_SOLL_KAFFEE] == 9000, "nicht abgesenkt: %s", K->ll_phase);
    const int vorher = g_befehle;
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"ein\"}", t, sizeof t) == 202, "App weckt: %s", t);
    laufen(3000);
    PRUEFE(g_befehle == vorher + 1 && letzte_absicht()->zustand != NA_GESCHEITERT, "Ein nicht an der Platine: %d", g_befehle - vorher);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9600 && g_einst[RR_E_SOLL_DAMPF] == 12400 && !strcmp(K->ll_phase, "bereit"), "nach dem Wecken %d/%d, %s",
           (int)g_einst[RR_E_SOLL_KAFFEE], (int)g_einst[RR_E_SOLL_DAMPF], K->ll_phase);
    laufen(4 * 60000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9600, "gleich wieder abgesenkt");
}

static int soll_senden(const char *art, int wert, char *antwort, size_t n)
{
    char b[80];
    snprintf(b, sizeof b, "{\"art\":\"%s\",\"wert\":%d}", art, wert);
    return rest("POST", "/api/v1/absicht", b, antwort, n);
}

// Was die App anbietet (GET /zustand, absichten.soll_kaffee.bereich)
static bool kaffee_bereich(int lo, int hi)
{
    static char z[60000];
    if (rest("GET", "/api/v1/zustand", NULL, z, sizeof z) != 200) return false;
    cJSON *d = cJSON_Parse(z);
    const cJSON *b = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(d, "absichten"), "soll_kaffee"), "bereich");
    const bool ok = cJSON_GetArraySize(b) == 2 && cJSON_GetArrayItem(b, 0)->valueint == lo && cJSON_GetArrayItem(b, 1)->valueint == hi;
    cJSON_Delete(d);
    return ok;
}

// Kaffee 40 bis 100 °C, Dampf 40 bis 126 °C. Es zählt, was die Software auf der Platine meldet: Die 1.6 nimmt Dampf erst ab
// 110 °C, bis 1.9 ist bei Kaffee mit 98 °C Schluss
static void soll_grenzen(void)
{
    printf("Teil C: Grenzen der Sollwerte\n");
    char t[600];
    const int32_t k0 = g_einst[RR_E_SOLL_KAFFEE], d0 = g_einst[RR_E_SOLL_DAMPF];
    // Software 1.6
    g_kaffee_max = 9800;
    g_dampf_min = 11000;
    aufbau(true, NULL);
    g_einst[RR_E_SOLL_KAFFEE] = 9500;
    g_einst[RR_E_SOLL_DAMPF] = 12300;
    gegenstelle(2);
    laufen(3000);
    PRUEFE(soll_senden("soll_dampf", 60, t, sizeof t) == 400 && strstr(t, "Die Hauptplatine nimmt 110 bis 126 °C an") && strstr(t, "\"grenze\""), "Dampf 60: %s", t);
    PRUEFE(soll_senden("soll_dampf", 39, t, sizeof t) == 400 && strstr(t, "wert_ungueltig"), "Dampf 39: %s", t);
    PRUEFE(soll_senden("soll_kaffee", 60, t, sizeof t) == 400 && strstr(t, "85 bis 98"), "Kaffee 60: %s", t);
    PRUEFE(soll_senden("soll_kaffee", 99, t, sizeof t) == 400 && strstr(t, "\"grenze\""), "Kaffee 99: %s", t);
    laufen(3000);
    PRUEFE(g_einst[RR_E_SOLL_DAMPF] == 12300 && g_einst[RR_E_SOLL_KAFFEE] == 9500, "trotz Ablehnung geschrieben");
    PRUEFE(soll_senden("soll_dampf", 110, t, sizeof t) == 202, "Dampf 110: %s", t);
    laufen(3000);
    PRUEFE(g_einst[RR_E_SOLL_DAMPF] == 11000, "Dampf 110 kam nicht an: %d", (int)g_einst[RR_E_SOLL_DAMPF]);
    // Absenken auf 45/60 °C: so weit die Platine geht, ohne Fehlversuch
    g_einst[RR_E_SOLL_DAMPF] = 12300;
    aufbau(true, NULL);
    PRUEFE(rest("PUT", "/api/v1/regeln", "{\"leerlauf.absenken_nach_min\":5,\"leerlauf.abgesenkt_kaffee_c\":45,\"leerlauf.abgesenkt_dampf_c\":60}", t, sizeof t) == 200, "PUT /regeln: %s", t);
    gegenstelle(2);
    laufen(6 * 60000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 8500 && g_einst[RR_E_SOLL_DAMPF] == 11000, "abgesenkt auf %d, %d", (int)g_einst[RR_E_SOLL_KAFFEE], (int)g_einst[RR_E_SOLL_DAMPF]);
    // Software 1.7 bis 1.9: bis 40 °C, höchstens 98 °C
    g_dampf_min = 0;
    aufbau(true, NULL);
    g_einst[RR_E_SOLL_KAFFEE] = 10000;                       // noch von früher: anzeigen ja, höher stellen nein
    g_einst[RR_E_SOLL_DAMPF] = 12300;
    gegenstelle(2);
    laufen(3000);
    PRUEFE(zahl("kessel.kaffee.soll") == 100, "Soll 100 °C nicht angezeigt: %g", zahl("kessel.kaffee.soll"));
    PRUEFE(soll_senden("soll_kaffee", 99, t, sizeof t) == 400 && soll_senden("soll_kaffee", 98, t, sizeof t) == 202, "von 100 °C: %s", t);
    laufen(3000);
    PRUEFE(soll_senden("soll_dampf", 60, t, sizeof t) == 202 && soll_senden("soll_kaffee", 40, t, sizeof t) == 202, "60/40: %s", t);
    laufen(3000);
    PRUEFE(g_einst[RR_E_SOLL_DAMPF] == 6000 && g_einst[RR_E_SOLL_KAFFEE] == 4000 && zahl("kessel.dampf.soll") == 60, "60/40 kam nicht an");
    // Lehnt die Platine erst beim Schreiben ab, endet die Absicht mit dem Grund und das Soll bleibt
    g_soll_ablehnen = true;
    PRUEFE(soll_senden("soll_dampf", 80, t, sizeof t) == 202, "Dampf 80: %s", t);
    laufen(3000);
    PRUEFE(zahl("kessel.dampf.soll") == 60, "Soll springt nicht zurück");
    static char z[60000];
    PRUEFE(rest("GET", "/api/v1/zustand", NULL, z, sizeof z) == 200 && strstr(z, "\"grund\":\"außerhalb der Grenzen\""), "Grund fehlt im Zustand");
    g_soll_ablehnen = false;
    // 1.7 bis 1.9 melden 98: 99 und 100 werden weder angeboten noch geschrieben
    g_einst[RR_E_SOLL_KAFFEE] = 9300;
    aufbau(true, NULL);
    gegenstelle(2);
    laufen(3000);
    PRUEFE(kaffee_bereich(40, 98), "Bereich bei 98");
    for (int w = 99; w <= 100; w++)
        PRUEFE(soll_senden("soll_kaffee", w, t, sizeof t) == 400 && strstr(t, "Die Hauptplatine nimmt 40 bis 98 °C an") && strstr(t, "\"grenze\""), "Kaffee %d bei 98: %s", w, t);
    laufen(3000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9300, "trotz Ablehnung geschrieben: %d", (int)g_einst[RR_E_SOLL_KAFFEE]);
    // Meldet die Software 100, geht es
    g_kaffee_max = 10000;
    aufbau(true, NULL);
    gegenstelle(2);
    laufen(3000);
    PRUEFE(kaffee_bereich(40, 100), "Bereich bei 100");
    for (int w = 99; w <= 100; w++) {
        PRUEFE(soll_senden("soll_kaffee", w, t, sizeof t) == 202, "Kaffee %d bei 100: %s", w, t);
        laufen(3000);
        PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == w * 100 && zahl("kessel.kaffee.soll") == w, "Kaffee %d kam nicht an: %d", w, (int)g_einst[RR_E_SOLL_KAFFEE]);
    }
    PRUEFE(soll_senden("soll_kaffee", 101, t, sizeof t) == 400 && strstr(t, "wert_ungueltig"), "Kaffee 101: %s", t);
    g_kaffee_max = 0;
    g_einst[RR_E_SOLL_KAFFEE] = k0;
    g_einst[RR_E_SOLL_DAMPF] = d0;
}

// ------------------------------------------------------------------ Teil C: Ein/Standby an der Originalplatine (geraet = 2)
#define MATTER_MASCHINE 4   // protokoll.yaml, Matter-Endpunkt „Maschine“

// Wie Matter den Endpunkt meldet: true = an
static bool matter_an(void)
{
    int32_t z = 0;
    bool b = false;
    PRUEFE(n_kern_matter_wert(K, MATTER_MASCHINE, &z, &b), "Matter: kein Wert");
    return b;
}

static int matter(bool an)
{
    char g[300];
    return n_kern_matter_befehl(K, MATTER_MASCHINE, an, g, sizeof g);
}

static void im_standby(void)
{
    aufbau(true, NULL);
    gegenstelle(2);
    g_st.zustand = RR_Z_STANDBY;
    laufen(4000);
    PRUEFE(n_regel_geraet(&R) == RR_G_ORIGINALPLATINE && n_regel_bereit(&R) && !matter_an() && g_befehle == 0, "Ausgang: Standby");
}

static void ein_standby(void)
{
    printf("Teil C: Matter, App und Display: Ein/Standby an der Originalplatine\n");
    char t[600];
    g_cn4 = true;
    // Matter: Ein und Standby bis zum Befehl an die Platine
    im_standby();
    PRUEFE(matter(true) == 202, "Matter Ein");
    laufen(1500);
    PRUEFE(g_befehle == 1 && g_st.zustand == RR_Z_AUFHEIZEN && matter_an() && letzte_absicht()->zustand == NA_ERLEDIGT, "Matter Ein an die Platine");
    PRUEFE(matter(false) == 202, "Matter Aus");
    laufen(1500);
    PRUEFE(g_befehle == 2 && g_st.zustand == RR_Z_STANDBY && !matter_an() && letzte_absicht()->zustand == NA_ERLEDIGT, "Matter Standby an die Platine");
    PRUEFE(n_kern_matter_gescheitert(K) == 0, "nichts gescheitert");
    // Aus und gleich wieder Ein: beide gehen der Reihe nach hinaus, das letzte gilt
    PRUEFE(matter(true) == 202 && matter(false) == 202, "Ein, dann Aus");
    laufen(2000);
    PRUEFE(g_befehle == 4 && g_st.zustand == RR_Z_STANDBY && !matter_an(), "Ein/Aus kurz nacheinander: %d, Zustand %d", g_befehle, g_st.zustand);
    // App
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"ein\"}", t, sizeof t) == 202, "App Ein: %s", t);
    laufen(1500);
    PRUEFE(g_st.zustand == RR_Z_AUFHEIZEN && letzte_absicht()->zustand == NA_ERLEDIGT, "App Ein");
    // Tasten am Display des Mainboards: Die Platine wechselt selbst, Matter folgt, nichts geht zurück
    const int vorher = g_befehle;
    g_st.zustand = RR_Z_STANDBY;
    laufen(500);
    PRUEFE(!matter_an(), "Matter folgt der Taste Standby nicht");
    g_st.zustand = RR_Z_AUFHEIZEN;
    laufen(500);
    PRUEFE(matter_an() && g_befehle == vorher, "Matter folgt der Taste Ein nicht");
    // ECO: zählt als an; Ein weckt, Aus geht in den Standby
    g_st.zustand = RR_Z_ECO;
    laufen(500);
    PRUEFE(matter_an() && zahl("eco.an") == 1, "ECO zählt als an");
    PRUEFE(matter(true) == 202, "Ein aus ECO");
    laufen(1500);
    PRUEFE(g_st.zustand == RR_Z_AUFHEIZEN && g_befehle == vorher + 1, "Ein weckt aus ECO nicht");

    // Die Platine lehnt ab: Die Absicht scheitert sofort mit Grund, Matter erfährt davon
    static const struct { uint8_t erg; const char *wort; } NEIN[] = {
        {RR_KEINE_KENNLINIE, "keine Kennlinie"}, {RR_FEHLER_AKTIV, "Fehler aktiv"}, {RR_FALSCHER_ZUSTAND, "falscher Zustand"}};
    for (size_t i = 0; i < sizeof NEIN / sizeof *NEIN; i++) {
        im_standby();
        g_ablehnen = NEIN[i].erg;
        PRUEFE(matter(true) == 202, "Matter Ein");
        laufen(1500);
        PRUEFE(letzte_absicht()->zustand == NA_GESCHEITERT && strstr(letzte_absicht()->grund, NEIN[i].wort),
               "abgelehnt: Zustand %d, Grund „%s“", letzte_absicht()->zustand, letzte_absicht()->grund);
        PRUEFE(!matter_an() && n_kern_matter_gescheitert(K) == 1, "Matter erfährt nichts von der Ablehnung");
    }
    // Aus der App abgelehnt: Matter hat nichts zurückzunehmen
    im_standby();
    g_ablehnen = RR_KEINE_KENNLINIE;
    PRUEFE(rest("POST", "/api/v1/absicht", "{\"art\":\"ein\"}", t, sizeof t) == 202, "App Ein: %s", t);
    laufen(1500);
    PRUEFE(letzte_absicht()->zustand == NA_GESCHEITERT && n_kern_matter_gescheitert(K) == 0, "App: Matter-Zähler");

    // Antwort geht verloren, der Befehl kam an: Die Beobachtung bestätigt, nicht vorschnell scheitern
    im_standby();
    PRUEFE(matter(true) == 202, "Matter Ein");
    g_wer = 0;
    laufen(1900);   // alle Wiederholungen ohne Antwort
    PRUEFE(letzte_absicht()->zustand == NA_AUSSTEHEND, "ohne Antwort schon gescheitert: %s", letzte_absicht()->grund);

    // Leitung weg: Ein scheitert, und nach der Rückkehr der Platine geht kein alter Befehl mehr hinaus
    im_standby();
    g_wer = 0;
    laufen(5000);
    const int st = matter(true);
    laufen(1000);
    PRUEFE(st != 202 || letzte_absicht()->zustand == NA_GESCHEITERT, "Leitung weg: Absicht wartet (%d)", st);
    PRUEFE(st != 202 || n_kern_matter_gescheitert(K) == 1, "Leitung weg: Matter erfährt nichts");
    gegenstelle(2);
    g_st.zustand = RR_Z_STANDBY;
    laufen(5000);
    PRUEFE(g_befehle == 0 && g_st.zustand == RR_Z_STANDBY, "alter Befehl nach der Rückkehr gesendet (%d)", g_befehle);

    // Neustart der Platine (3 s Stille, dann Standby): N schaltet nichts von selbst, Ein geht danach wieder
    PRUEFE(matter(true) == 202, "Matter Ein");
    laufen(1500);
    const int n = g_befehle;
    g_wer = 0;
    laufen(3000);
    gegenstelle(2);
    g_st.zustand = RR_Z_STANDBY;
    laufen(5000);
    PRUEFE(g_befehle == n && !matter_an(), "nach Neustart der Platine von selbst geschaltet");
    PRUEFE(matter(true) == 202, "Matter Ein nach Neustart der Platine");
    laufen(1500);
    PRUEFE(g_befehle == n + 1 && g_st.zustand == RR_Z_AUFHEIZEN, "Ein nach Neustart der Platine");

    // Neustart des ESP bei heizender Maschine: kein Befehl, Matter zeigt „an“
    aufbau(true, NULL);
    gegenstelle(2);
    g_st.zustand = RR_Z_BEREIT;
    laufen(60000);
    PRUEFE(g_befehle == 0 && matter_an() && g_st.zustand == RR_Z_BEREIT, "nach Neustart des ESP geschaltet");

    // Zeitplan: Ein und Standby zur eingestellten Zeit
    im_standby();
    const time_t an = (time_t)(g_wand / 1000 + 120), ab = an + 120;
    struct tm ta, tb;
    localtime_r(&an, &ta);
    localtime_r(&ab, &tb);
    char plan[200];
    snprintf(plan, sizeof plan, "{\"plaene\":[{\"tage\":[1,2,3,4,5,6,7],\"art\":\"ein_um\",\"zeit\":\"%02d:%02d\",\"aus\":\"%02d:%02d\"}]}",
             ta.tm_hour, ta.tm_min, tb.tm_hour, tb.tm_min);
    PRUEFE(rest("PUT", "/api/v1/plaene", plan, t, sizeof t) == 200, "PUT /plaene: %s", t);
    laufen(2 * 60000 + 5000);
    PRUEFE(g_befehle == 1 && g_st.zustand == RR_Z_AUFHEIZEN, "Zeitplan Ein (%d, %s %s)", g_befehle, plan, t);
    laufen(2 * 60000);
    PRUEFE(g_befehle == 2 && g_st.zustand == RR_Z_STANDBY, "Zeitplan Standby (%d)", g_befehle);
    g_cn4 = false;
}

// Warum die Platine nicht zu gebrauchen ist, über die Leitung an CN4 (nc4): einseitig und andere Protokollversion
static void cn4_lage(void)
{
    printf("Teil C: Lage der Leitung an CN4: einseitig, Version\n");
    g_cn4 = true;
    aufbau(true, NULL);
    gegenstelle(2);
    g_taub = true;
    laufen(10000);
    PRUEFE(strcmp(leitung_lage(), "einseitig") == 0, "taube Platine: %s", leitung_lage());
    PRUEFE(im_journal("sie hört den ESP nicht") == 1, "Journal einseitig: %d", im_journal("sie hört den ESP nicht"));
    g_taub = false;
    laufen(3000);
    PRUEFE(strcmp(leitung_lage(), "ok") == 0, "wieder da: %s", leitung_lage());

    aufbau(true, NULL);
    gegenstelle(0);
    uint8_t roh[RR_LEITUNG_MAX], ein[RR_INHALT_MAX] = {RR_VERSION + 1, RR_STATUS, 0};
    const uint16_t crc = rr_crc16(ein, 3);
    ein[3] = (uint8_t)crc;
    ein[4] = (uint8_t)(crc >> 8);
    size_t l = rr_cobs_kodieren(ein, 5, roh);
    roh[l++] = 0;
    for (int i = 0; i < 5; i++) {
        zur_n(roh, l);
        laufen(200);
    }
    PRUEFE(n_regel_lage(&R) == NRG_L_VERSION && im_journal("andere Version") == 1, "Version: %s, %d", n_regel_lage_text(n_regel_lage(&R)),
           im_journal("andere Version"));
    PRUEFE(g_raus_n == 0, "an eine fremde Version gesendet: %zu Bytes", g_raus_n);
    g_cn4 = false;
}

int main(int argc, char **argv)
{
    if (argc < 2 || !(g_vertrag = datei(argv[1]))) {
        fprintf(stderr, "Aufruf: platine_test <protokoll.json>\n");
        return 2;
    }
    teil_a();
    ohne_freigabe();
    original_weg();
    absicht_beim_wechsel();
    wechsel_leert_sofort();
    kennung_ersatz();
    dwin();
    systemblock();
    einstellung();
    neustart();
    ortszeit();
    an_cn4();
    cn4_update();
    mainboard_display();
    wecken();
    soll_grenzen();
    ein_standby();
    cn4_lage();
    printf("platine_test: %d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    n_kern_frei(K);
    if (E) ne_frei(E);
    free(g_vertrag);
    free(g_gespeichert);
    return g_fehler ? 1 : 0;
}
