// Host-Test der ESP-Seiten am Display der Originalplatine (n_anzeige.c, n_anzeige_kern.c).
//
// Teil A, Automat allein gegen ein nachgebautes Mainboard samt Display. Das Mainboard hält die Regeln aus rr_protokoll.h („Display an
//   CN5“) ein: erlaubte VPs und Seiten, Seitenbefehl abgelehnt bei Standby, Bezug und Fehler, 60-s-Rückfall, Meldungen DA, TASTE,
//   SEITE, WEG. Die Leitung hat 5 ms Laufzeit, verliert auf Wunsch Rahmen und kann voll sein.
//   Bei jedem Rahmen wird mitgeprüft: Abstand, höchstens einer unterwegs, nur erlaubte VPs, nur für die Seite, die steht oder gleich
//   kommt, kein Seitenbefehl von einer fremden Seite aus.
//   - Kalender: ein ganzer Durchgang Taste für Taste
//   - jede Taste auf jeder Seite, Grenzen aller Felder, Kopieren, Speichern nur mit 43, Rückfall, Änderung zugleich im Web
//   - „WLAN und App“, „Zustand“: Kodierung, Wechsel der Lage
//   - Leitung verlustig, voll, stumm; Neustart von Display, Mainboard und ESP; Zufallslauf
// Teil B, Zeitplan des Kerns ↔ Kalender (reine Funktionen)
// Teil C, Anbindung (nanz_kern_*): echter Kern und n_regel, das nachgebaute Mainboard aus Teil A antwortet auf der Leitung.
// Aufruf: anzeige_test <protokoll.json>   Rückgabe 0 = alles gut.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_glyphen.h"
#include "n_anzeige_intern.h"
#include "n_api_platine.h"
#include "n_muehle.h"
#include "n_waage_kern.h"
#include "n_regel.h"

#ifndef N_LED_FREI
#define N_LED_FREI 1   // wie n_anzeige_kern.c; pruefen.sh baut den Test ein zweites Mal mit 0 (Teil anzeige_led)
#endif

static int g_fehler, g_faelle;
static const char *g_fall = "";
#define PRUEFE(b, ...)                                                    \
    do {                                                                  \
        g_faelle++;                                                       \
        if (!(b)) {                                                       \
            if (g_fehler++ < 60) {                                        \
                printf("  FEHLER %s:%d [%s]: ", __FILE__, __LINE__, g_fall); \
                printf(__VA_ARGS__);                                      \
                printf("\n");                                             \
            }                                                             \
        }                                                                 \
    } while (0)

// ================================================================== Mainboard und Display
#define LAUFZEIT_MS 5
#define STUECK_MS 30                   // 16 Worte ans Display, 2 bis 3 Takte zu 10 ms (or_anzeige.c, ESP_STUECK)
#define WECHSEL_MS 40                  // Wechsel hinaus, danach frühestens mit der nächsten Abfrage (alle 100 ms) wieder einer
#define RUHE_MS 60000                  // RUHE_S in firmware/original/kern/or_anzeige.c
typedef struct {
    bool hin;                          // ESP → Mainboard
    int64_t an_ms;
    uint8_t typ, nutz[RR_NUTZ_MAX];
    size_t n;
} rahmen_t;

static struct {
    // Display
    uint16_t vp[0x4000];
    uint8_t seite;
    bool da;
    // Mainboard
    bool lebt;
    bool gesperrt;                     // Standby, Bezug oder Fehler steht am Display
    int64_t taste_ms;
    int schreiben_n, abgelehnt_n, seiten_n, seiten_abgelehnt_n;
    // Leitung
    rahmen_t q[64];
    int q_n;
    int verlust_hin, verlust_her;      // Prozent
    int verschlucke;                   // so viele Meldungen des Mainboards gehen verloren
    int verschlucke_antwort;
    int64_t antwort_spaet_ms;          // Antworten kommen um so viel später
    int64_t voll_bis;
    int64_t schreibt_bis;              // RR_ANZ_SCHREIBEN angenommen, steht erst dann am Display (or_anzeige.c, Stücke zu 16 Worten)
    int64_t wechsel_ms;                // letzter Seitenwechsel durch den ESP: bis zur nächsten Abfrage kein weiterer
    rahmen_t auftrag;
    bool taste_100;                    // auf dieser Seite wurde 100 oder 101 gedrückt: Das gilt von jeder Seite, der Kern entscheidet
    unsigned z;
    // Mitschrift
    int64_t letzter_ms;
    int64_t offen_ms;                  // RR_ANZ_SCHREIBEN unterwegs seit, -1 = beantwortet
    int gemeldet;                      // letzte Seite, die beim ESP ankam
    int gesendet_n;
    bool falsche_seite_erlaubt;
    bool letzter_zeichen;
    bool sperre;                       // „Tastensperre“ (Taste 174) gedrückt: Seite 38 darf er dann von selbst holen
} M;
static int64_t T;
static nanz_t N;
static nanz_lage_t L;
static nanz_woche_t W;                 // gespeicherter Zeitplan
static bool W_voll;
static int g_gespeichert, g_schalter_n, g_muehle_n;

static int wuerfel(int n)
{
    M.z = M.z * 1103515245u + 12345u;
    return (int)((M.z >> 16) % (unsigned)n);
}

static void leitung(bool hin, uint8_t typ, const uint8_t *nutz, size_t n, int64_t spaeter)
{
    if (wuerfel(100) < (hin ? M.verlust_hin : M.verlust_her)) return;
    if (M.q_n >= 64) abort();
    rahmen_t *r = &M.q[M.q_n++];
    r->hin = hin;
    r->an_ms = T + LAUFZEIT_MS + spaeter;
    r->typ = typ;
    r->n = n;
    memcpy(r->nutz, nutz, n);
}

static void melden(uint8_t art, uint16_t taste)
{
    const rr_anzeige_t a = {art, M.seite, taste};
    uint8_t b[8];
    const size_t n = rr_pack_anzeige(&a, b);
    if (!M.lebt) return;
    if (M.verschlucke > 0) {
        M.verschlucke--;
        return;
    }
    leitung(false, RR_ANZEIGE, b, n, 0);
}

static void seite_setzen(uint8_t s)
{
    if (M.seite == s) return;
    M.seite = s;
    melden(RR_ANZ_SEITE, 0);
}

static int block(uint8_t seite)   // der erste Block der Seite
{
    if (seite == 55 || seite == 32 || seite == 52 || seite == 34 || seite == 51) return NANZ_BL_ANZEIGEN;
    if (seite == 25 || seite == 27) return NANZ_BL_WLAN;
    if (seite == 37) return NANZ_BL_INFO;
    if (seite == 53) return NANZ_BL_ZUSTAND;
    if (seite == 2 || seite == 4 || seite == 29 || seite == 30) return NANZ_BL_MUEHLE;
    if (seite == 35) return NANZ_BL_WARTUNG;
    if (seite == 3 || seite == 36) return NANZ_BL_SPUELEN;
    if (seite == 57) return NANZ_BL_UHR;
    if (seite == 8 || seite == 9 || seite == 10 || (seite >= 18 && seite <= 21)) return NANZ_BL_KAL;
    return NANZ_BL_KEINER;
}
// Wo die Blöcke von „Shots“ hingehören: auf ihre Seite und dorthin, wo sie im Voraus geschrieben werden
static bool shots_auf(int b, uint8_t s)
{
    b -= NANZ_BL_SHOTS;
    if (b < 0) return false;
    if (b == NSH_B_BRAU_ZAHL) return s == 26;
    if (b < NSH_B_REZEPT || b == NSH_B_SCHALTER) return s == 2 || s == 4 || s == 26;
    if (b < NSH_B_SHOT) return s == 31 || s == 59;
    if (b < NSH_B_SCHALTER) return s == 33 || s == 31 || s == 59;      // „Dosis“ benutzt sie mit
    if (b == NSH_B_STERNE) return s == 33;
    switch (b) {
    case NSH_B_LEISTE: return s == 2 || s == 3 || s == 35 || s == 36;   // beim Rückspülen im Voraus, sonst nur auf der Hauptseite (haupt_frei)
    case NSH_B_KNOEPFE:
    case NSH_B_DOSIS_KNOPF: return s == 31 || s == 59;
    case NSH_B_NEU: return s == 2 || s == 4 || s == 26;
    case NSH_B_ZIEL: return s == 2 || s == 3 || s == 4 || s == 99;
    case NSH_B_ENDE_WORT:
    case NSH_B_ENDE: return s == 4 || s == 58 || s == 99;
    }
    if (b >= NSH_B_WAAGE && b < NSH_B_ENDE) return s == 2 || s == 3 || s == 35 || s == 36;
    if (b >= NSH_B_WERTE && b < NSH_B_ANZAHL) return s == 4 || s == 31 || s == 58 || s == 99;
    return false;
}
static bool block_auf(int b, uint8_t seite)   // gehört der Block zur Seite?
{
    return b == block(seite) || ((seite == 36 || seite == 3 || seite == 26) && b == NANZ_BL_SP_BILD) || (seite == 27 && (b == NANZ_BL_QRWLAN || b == NANZ_BL_SCHLUESSEL)) ||
           (seite == 4 && (b == NANZ_BL_ANZEIGEN || b == NANZ_BL_WAAGE)) || (seite == 55 && (b == NANZ_BL_MUEHLE || b == NANZ_BL_WAAGE)) ||   // schon im Menü, das Display wechselt selbst
           (seite == 29 && b == NANZ_BL_ANZEIGEN) ||          // darin die Mahlempfehlung
           (seite == 37 && b == NANZ_BL_ZUSTAND) || ((seite == 34 || seite == 57) && (b == NANZ_BL_UHR || b == NANZ_BL_UHR2)) || shots_auf(b, seite);
}
static int block_vp(uint16_t vp)
{
    if (vp >= NSH_VP_DOSIS_KNOPF && vp < NSH_VP_DOSIS_KNOPF + NSH_WORTE_DOSIS_KNOPF) return NANZ_BL_SHOTS + NSH_B_DOSIS_KNOPF;
    if (vp >= NSH_VP_ENDE_WORT && vp < NSH_VP_ENDE_WORT + NSH_WORTE_ENDE_WORT) return NANZ_BL_SHOTS + NSH_B_ENDE_WORT;
    if (vp >= NSH_VP_WERTE) return NANZ_BL_SHOTS + NSH_B_WERTE + (vp < NSH_VP_WERTE + 32 ? 0 : (vp - NSH_VP_WERTE - 2) / 30);
    if (vp >= NSH_VP_ENDE) return NANZ_BL_SHOTS + NSH_B_ENDE;
    if (vp >= NSH_VP_WAAGE_TEXT) return NANZ_BL_SHOTS + NSH_B_WAAGE_TEXT + (vp < NSH_VP_WAAGE_TEXT + 32 ? 0 : (vp - NSH_VP_WAAGE_TEXT - 2) / 30);
    if (vp >= NSH_VP_WAAGE) return NANZ_BL_SHOTS + NSH_B_WAAGE;
    if (vp >= NSH_VP_NEU) return NANZ_BL_SHOTS + NSH_B_NEU;
    if (vp >= NSH_VP_KNOEPFE) return NANZ_BL_SHOTS + NSH_B_KNOEPFE;
    if (vp >= NANZ_VP_UHR) return vp < NANZ_VP_UHR2 ? NANZ_BL_UHR : NANZ_BL_UHR2;
    if (vp >= NSH_VP_LEISTE) return NANZ_BL_SHOTS + NSH_B_LEISTE;
    if (vp >= NSH_VP_SHOT) return NANZ_BL_SHOTS + NSH_B_SHOT + (vp < NSH_VP_SHOT + 32 ? 0 : (vp - NSH_VP_SHOT - 2) / 30);
    if (vp >= NSH_VP_REZEPT) return NANZ_BL_SHOTS + NSH_B_REZEPT + (vp < NSH_VP_REZEPT + 32 ? 0 : (vp - NSH_VP_REZEPT - 2) / 30);
    if (vp >= NSH_VP_LISTE) return NANZ_BL_SHOTS + NSH_B_LISTE + (vp < NSH_VP_LISTE + 32 ? 0 : (vp - NSH_VP_LISTE - 2) / 30);
    if (vp >= 0x3900) return NANZ_BL_SHOTS + (vp < NSH_VP_STERNE ? NSH_B_SCHALTER : vp < NSH_VP_ZIEL ? NSH_B_STERNE : NSH_B_ZIEL);
    if (vp >= 0x3800) return vp < 0x3818 ? NANZ_BL_QRWLAN : vp < 0x3830 ? NANZ_BL_SCHLUESSEL : NANZ_BL_INFO;
    return vp < 0x3000 ? NANZ_BL_KAL : vp < 0x3020 ? NANZ_BL_WLAN : vp < 0x303D ? NANZ_BL_ZUSTAND : vp < 0x3047 ? NANZ_BL_MUEHLE
           : vp < 0x3100 ? NANZ_BL_ANZEIGEN : vp < 0x3120 ? NANZ_BL_WARTUNG : vp < NANZ_VP_SP_BILD ? NANZ_BL_SPUELEN
           : vp < NSH_VP_BRAU_ZAHL ? NANZ_BL_SP_BILD : NANZ_BL_SHOTS + NSH_B_BRAU_ZAHL;
}

static void mainboard(const rahmen_t *r)
{
    if (!M.lebt) return;
    if (r->typ == RR_ANZ_SCHREIBEN) {
        uint16_t vp, w[RR_ANZ_WORTE];
        uint8_t n, erg = RR_OK;
        if (!rr_unpack_anz_schreiben(r->nutz, r->n, &vp, w, &n) || !rr_anz_vp_erlaubt(vp, n)) erg = RR_ABGELEHNT;
        else if (!M.da || M.schreibt_bis) erg = RR_FALSCHER_ZUSTAND;
        else {
            M.auftrag = *r;
            M.schreibt_bis = T + STUECK_MS * ((n + 15) / 16);
        }
        if (erg == RR_OK) M.schreiben_n++;
        else M.abgelehnt_n++;
        const rr_antwort_t a = {RR_ANZ_SCHREIBEN, 0, erg};
        uint8_t b[8];
        const size_t bn = rr_pack_antwort(&a, b);
        if (M.verschlucke_antwort > 0) M.verschlucke_antwort--;
        else leitung(false, RR_ANTWORT, b, bn, M.antwort_spaet_ms);
    } else if (r->typ == RR_BEFEHL) {
        uint8_t befehl;
        int32_t arg;
        rr_unpack_befehl(r->nutz, r->n, &befehl, &arg);
        if (befehl != RR_B_ANZEIGE_SEITE) return;
        if (M.gesperrt || !M.da || !rr_anz_seite_esp((uint8_t)arg) || M.wechsel_ms) {
            M.seiten_abgelehnt_n++;
            return;
        }
        M.seiten_n++;
        // Die Werte der neuen Seite müssen schon stehen: Sonst zeigte sie einen Moment lang Altes
        if (block((uint8_t)arg) != NANZ_BL_KEINER && !M.falsche_seite_erlaubt) {
            // Mit Verlust kann ein wiederholter Auftrag die Werte der nächsten Ansicht überholen. Der nächste Auftrag folgt ihm
            if (!M.verlust_hin && block((uint8_t)arg) == NANZ_BL_KAL && arg != 8 && arg != 9) {
                const uint16_t *k = &M.vp[0x1110];
                const int feld_seite[4] = {10, 18, 19, 20};
                const int soll = !k[11] && !k[12] ? 21 : feld_seite[(k[2] / 2) & 3];
                PRUEFE(soll == arg, "Seite %d kommt, die Werte gehören zu Seite %d (Verlust %d)", (int)arg, soll, M.verlust_hin);
            }
        }
        if (M.seite != arg) M.wechsel_ms = T;
        M.taste_ms = T;                    // or_anzeige_seite setzt die Ruhe zurück, auch wenn die Seite schon steht
        seite_setzen((uint8_t)arg);
    }
}

// Die Hauptplatine schreibt in Stücken zu 16 Worten, dazwischen zeichnet das Display. Ein Ausschnitt mit halb alten, halb neuen Koordinaten
// wäre dann als Strich zu sehen: Nach jedem Stück ist jeder ganz der alte oder ganz der neue. Bei der großen Zahl steht das Komma fest
static void stuecke(uint16_t vp, const uint16_t *w, int n)
{
    uint16_t alt[31], neu[31];
    const uint16_t ab = vp >= NSH_VP_BRAU_ZAHL ? NSH_VP_BRAU_ZAHL : NANZ_VP_SP_BILD;
    const bool kopien = vp >= ab && vp + n <= ab + 31;
    if (kopien) memcpy(alt, &M.vp[ab], sizeof alt), memcpy(neu, alt, sizeof neu), memcpy(&neu[vp - ab], w, 2u * (unsigned)n);
    for (int i = 0; i < n; i += 16) {
        memcpy(&M.vp[vp + i], w + i, 2u * (unsigned)(n - i < 16 ? n - i : 16));
        if (!kopien) continue;
        const uint16_t *b = &M.vp[ab];
        for (int k = 0; k < 4; k++) {
            const int q = 2 + 7 * k;
            PRUEFE(!memcmp(b + q, alt + q, 14) || !memcmp(b + q, neu + q, 14), "%04X × %d: Ausschnitt %d zerrissen, %d–%d nach %d", vp, n, k, b[q + 1], b[q + 3], b[q + 5]);
        }
        if (ab == NSH_VP_BRAU_ZAHL && alt[0] && neu[0] && alt[2] == NSH_BRAU_ZAHL && neu[2] == NSH_BRAU_ZAHL)
            PRUEFE(b[1] == 4 && !memcmp(b + 23, alt + 23, 14), "das Komma springt von %d nach %d", alt[28], b[28]);
    }
}

static void mainboard_takt(void)
{
    if (M.schreibt_bis && T >= M.schreibt_bis) {
        uint16_t vp, w[RR_ANZ_WORTE];
        uint8_t n;
        if (M.da && rr_unpack_anz_schreiben(M.auftrag.nutz, M.auftrag.n, &vp, w, &n)) stuecke(vp, w, n);
        M.schreibt_bis = 0;
    }
    if (M.wechsel_ms && T - M.wechsel_ms >= WECHSEL_MS && T % 100 == 0) M.wechsel_ms = 0;
}

static bool senden(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n)
{
    (void)ctx;
    if (!L.verbunden || T < M.voll_bis) return false;
    M.gesendet_n++;
    PRUEFE(T - M.letzter_ms >= (M.letzter_zeichen ? NANZ_ABSTAND_ZEICHEN_MS : NANZ_ABSTAND_MS), "nur %d ms nach dem letzten Rahmen", (int)(T - M.letzter_ms));
    M.letzter_ms = T;
    M.letzter_zeichen = typ == RR_ANZ_SCHREIBEN && (((nutz[0] | nutz[1] << 8) >= NSH_VP_LISTE && (nutz[0] | nutz[1] << 8) < NSH_VP_LEISTE) ||
                                                      ((nutz[0] | nutz[1] << 8) >= NSH_VP_WAAGE && (nutz[0] | nutz[1] << 8) < NSH_VP_ENDE) ||
                                                      (nutz[0] | nutz[1] << 8) >= NSH_VP_WERTE);
    if (typ == RR_ANZ_SCHREIBEN) {
        uint16_t vp, w[RR_ANZ_WORTE];
        uint8_t wn;
        PRUEFE(rr_unpack_anz_schreiben(nutz, n, &vp, w, &wn) && rr_anz_vp_erlaubt(vp, wn), "VP nicht erlaubt");
        PRUEFE(vp >= 0x3000 || (vp >= 0x1110 && vp + wn <= 0x111D), "Kalender schreibt außerhalb seiner 13 Worte: %04X × %d", vp, wn);
        PRUEFE(M.offen_ms < 0 || T - M.offen_ms >= NANZ_ANTWORT_MS, "zwei Rahmen unterwegs");
        const int b = block_vp(vp);
        // Ausnahme: Das Passwort des eigenen WLANs wird gelöscht, sobald Seite 27 weg ist – nur mit Nullen
        bool null = b == NANZ_BL_QRWLAN || b == NANZ_BL_SCHLUESSEL;
        for (int i = 0; i < wn; i++) null = null && !w[i];
        PRUEFE(block_auf(b, N.seite) || block_auf(b, N.wunsch) || null, "Werte für Block %d, sichtbar %d, gewünscht %d", b, N.seite,
               N.wunsch);
        M.offen_ms = T;
    } else {
        uint8_t befehl = 0;
        int32_t arg = 0;
        PRUEFE(typ == RR_BEFEHL && rr_unpack_befehl(nutz, n, &befehl, &arg) && befehl == RR_B_ANZEIGE_SEITE,
               "unerwarteter Rahmen, Typ %d, Befehl %d", typ, befehl);
        PRUEFE(rr_anz_seite_esp((uint8_t)arg), "Seite %d gehört nicht dem ESP", (int)arg);
        PRUEFE(rr_anz_seite_esp((uint8_t)M.gemeldet) || M.taste_100 || (arg == 38 && M.sperre) ||
                   (arg == 27 && M.gemeldet == 60 && N.erst_gezeigt) || (N.sp && M.gemeldet == 2 && arg == 36),
               "Seite %d verlangt, obwohl %d steht", (int)arg, M.gemeldet);
    }
    if (typ == RR_BEFEHL) {   // geht über n_regel als Auftrag mit drei Wiederholungen
        for (int i = 0; i <= RR_WIEDERHOLUNGEN; i++) {
            const int vorher = M.q_n;
            leitung(true, typ, nutz, n, i * RR_WIEDERHOLEN_MS);
            if (M.q_n > vorher) break;
        }
    } else {
        leitung(true, typ, nutz, n, 0);
    }
    return true;
}

static void lage(void *ctx, nanz_lage_t *l)
{
    (void)ctx;
    *l = L;
}
static void woche_lesen(void *ctx, nanz_woche_t *w)
{
    (void)ctx;
    *w = W;
}
static bool woche_schreiben(void *ctx, const nanz_woche_t *w)
{
    (void)ctx;
    if (W_voll) return false;
    g_gespeichert++;
    W = *w;
    return true;
}
static void kalender_setzen(void *ctx, bool an)
{
    (void)ctx;
    g_schalter_n++;
    L.kalender = an;
}
static void muehle_schalten(void *ctx)
{
    (void)ctx;
    g_muehle_n++;
    if (L.muehle) L.muehle = L.muehle == 2 ? 1 : 2;
}
static int g_regel_n;
static void muehle_regel(void *ctx, nanz_muehle_regel_t regel, int wert)
{
    (void)ctx;
    g_regel_n++;
    if (regel == NANZ_M_EINSCHALTEN) L.muehle_einschalten = (uint8_t)wert;
    else if (regel == NANZ_M_DURCHWAERMEN) L.muehle_min = (uint8_t)wert;
    else L.muehle_standby = wert != 0;
}
static int g_r_n;
#define REGEL_VP(i) (0x3047 + (i) + ((i) >= NANZ_R_EMPFEHLUNG))   // 0x305A dazwischen gehört der Waage
static void regel_setzen(void *ctx, nanz_regel_t regel, int wert)
{
    (void)ctx;
    g_r_n++;
    PRUEFE(regel < NANZ_R_ANZAHL, "Regel %d", regel);
    if (regel < NANZ_R_ANZAHL) L.regel[regel] = (uint16_t)wert;
}
static int g_oeffnen_n, g_kopplung_n;
static void wlan_oeffnen(void *ctx)
{
    (void)ctx;
    g_oeffnen_n++;
}
static bool kopplung_starten(void *ctx)
{
    (void)ctx;
    g_kopplung_n++;
    return true;
}
static int g_erledigt[NANZ_WARTUNGEN];
static bool g_reinigung;
static void wartung_erledigt(void *ctx, int zeile)
{
    (void)ctx;
    PRUEFE(zeile >= 0 && zeile < NANZ_WARTUNGEN, "Zeile %d", zeile);
    g_erledigt[zeile]++;
    L.wartung[zeile].seit = 0;
    L.wartung[zeile].faellig = false;
}
static void reinigung(void *ctx, bool an)
{
    (void)ctx;
    g_reinigung = an;
}
static int g_beruehrt;
static void beruehrt(void *ctx)
{
    (void)ctx;
    g_beruehrt++;
}
static const nanz_anbindung_t ANB = {NULL, senden, lage, woche_lesen, woche_schreiben, kalender_setzen, muehle_schalten, muehle_regel,
                                     regel_setzen, wlan_oeffnen, kopplung_starten, wartung_erledigt, reinigung, NULL, {0}, NULL, NULL, NULL, beruehrt, NULL, NULL};
// Ab Werk: Nacht 22:00–06:00, Helligkeit 100/40/15, kleines Display alles an, 20 s, 100/30, LED aus, Standby aus, blinkt an/an
static const uint16_t WERK[NANZ_R_ANZAHL] = {1320, 360, 100, 40, 15, 1, 1, 1, 1, 1, 20, 100, 30, 0, 1, 1, 1, 1, 1, 1};

static void warte(int ms)
{
    for (const int64_t bis = T + ms; T < bis;) {
        T++;
        for (int i = 0; i < M.q_n;) {
            if (M.q[i].an_ms > T) {
                i++;
                continue;
            }
            const rahmen_t r = M.q[i];
            memmove(&M.q[i], &M.q[i + 1], sizeof(rahmen_t) * (size_t)(M.q_n - i - 1));
            M.q_n--;
            if (r.hin) {
                mainboard(&r);
            } else if (L.verbunden) {
                if (r.typ == RR_ANTWORT) M.offen_ms = -1;
                if (r.typ == RR_ANZEIGE) {
                    if (M.gemeldet != r.nutz[1]) M.taste_100 = false;
                    M.gemeldet = r.nutz[1];
                    if (r.nutz[0] == RR_ANZ_TASTE && (r.nutz[2] == 100 || r.nutz[2] == 101 || r.nutz[2] == NSH_T_LEISTE || r.nutz[2] == NSH_T_MENUE || r.nutz[2] == NANZ_T_MUEHLE_SEITE)) M.taste_100 = true;
                }
                nanz_empfang(&N, r.typ, r.nutz, r.n, T);
            }
        }
        mainboard_takt();
        if (M.lebt && M.da && M.seite != 2 && !M.gesperrt && T - M.taste_ms >= RUHE_MS) seite_setzen(2);
        if (T % 10 == 0) nanz_takt(&N, T);
    }
}

static nanz_zeit_t zeit(bool an, int eh, int em, int ah, int am)
{
    nanz_zeit_t z;
    memset(&z, 0, sizeof z);
    z.an = an;
    z.t[0] = (uint8_t)eh;
    z.t[1] = (uint8_t)em;
    z.t[2] = (uint8_t)ah;
    z.t[3] = (uint8_t)am;
    return z;
}

static void start(const char *fall)
{
    g_fall = fall;
    memset(&M, 0, sizeof M);
    memset(&L, 0, sizeof L);
    M.seite = 2;
    M.da = M.lebt = true;
    M.z = 1;
    M.offen_ms = -1;
    M.letzter_ms = -100000;
    M.gemeldet = 2;
    T += 100000;
    M.taste_ms = T;
    L.verbunden = L.display = true;
    for (int d = 0; d < 7; d++) {
        W.z[d][0] = zeit(false, 8, 0, 10, 0);
        W.z[d][1] = zeit(false, 14, 0, 16, 0);
    }
    W_voll = false;
    memcpy(L.regel, WERK, sizeof WERK);
    g_gespeichert = g_schalter_n = g_muehle_n = g_regel_n = g_r_n = 0;
    g_oeffnen_n = g_kopplung_n = 0;
    memset(g_erledigt, 0, sizeof g_erledigt);
    g_reinigung = false;
    nanz_init(&N, &ANB);
    melden(RR_ANZ_DA, 0);
    warte(300);
}

static void taste(int code)
{
    M.taste_ms = T;
    if (code == 174) M.sperre = true;
    melden(RR_ANZ_TASTE, (uint16_t)code);
}
static void druecke(int code)
{
    taste(code);
    warte(700);
}
static void menue(void)                 // der Benutzer geht ins Menü, das macht der Kern selbst
{
    M.taste_ms = T;
    seite_setzen(4);
    warte(900);
}

// Stimmt das Display mit dem Automaten überein? Unabhängig gerechnet aus Entwurf bzw. Lage
static bool kal_zeigt(int tag, int feld, const nanz_zeit_t *a, const nanz_zeit_t *b)
{
    const uint16_t *v = &M.vp[0x1110];
    bool ok = v[0] == 10 * tag + 2 && v[1] == tag + 1 && v[2] == feld && v[11] == a->an && v[12] == b->an;
    for (int i = 0; i < 4; i++) ok = ok && v[3 + i] == 100 + a->t[i] && v[7 + i] == 100 + b->t[i];
    return ok;
}

// ================================================================== Teil A
static void test_tabelle(void)
{
    g_fall = "Feldertabelle";
    PRUEFE(NANZ_FELD_N == 65, "%d Felder", (int)NANZ_FELD_N);
    for (size_t i = 0; i < NANZ_FELD_N; i++) {
        const nanz_feld_t *f = &NANZ_FELD[i];
        PRUEFE(rr_anz_vp_erlaubt(f->vp, f->worte), "%s nicht erlaubt", f->name);
        for (size_t j = 0; j < i; j++)
            PRUEFE(f->vp >= NANZ_FELD[j].vp + NANZ_FELD[j].worte || NANZ_FELD[j].vp >= f->vp + f->worte, "%s und %s überlappen", f->name,
                   NANZ_FELD[j].name);
    }
}

// Durchgang durch den Kalender: Taste, danach Seite, Tag, Feld, die acht Zeitworte und beide Schalter
static const struct {
    uint8_t taste, seite, tag, feld, t[8], an1, an2;
} RUNDGANG[] = {
    {26, 21, 1, 0, {8, 0, 10, 0, 14, 0, 16, 0}, 0, 0},   {30, 10, 1, 0, {8, 0, 10, 0, 14, 0, 16, 0}, 1, 0},
    {41, 10, 1, 0, {9, 0, 10, 0, 14, 0, 16, 0}, 1, 0},   {33, 10, 1, 1, {9, 0, 10, 0, 14, 0, 16, 0}, 1, 0},
    {41, 10, 1, 1, {9, 1, 10, 0, 14, 0, 16, 0}, 1, 0},   {40, 10, 1, 1, {9, 0, 10, 0, 14, 0, 16, 0}, 1, 0},   // 2 × gedrückt
    {40, 10, 1, 1, {9, 59, 10, 0, 14, 0, 16, 0}, 1, 0},  {41, 10, 1, 1, {9, 0, 10, 0, 14, 0, 16, 0}, 1, 0},
    {34, 18, 1, 2, {9, 0, 10, 0, 14, 0, 16, 0}, 1, 0},   {41, 18, 1, 2, {9, 0, 11, 0, 14, 0, 16, 0}, 1, 0},
    {40, 18, 1, 2, {9, 0, 10, 0, 14, 0, 16, 0}, 1, 0},   {35, 18, 1, 3, {9, 0, 10, 0, 14, 0, 16, 0}, 1, 0},
    {41, 18, 1, 3, {9, 0, 10, 1, 14, 0, 16, 0}, 1, 0},   {40, 18, 1, 3, {9, 0, 10, 0, 14, 0, 16, 0}, 1, 0},
    {30, 21, 1, 3, {9, 0, 10, 0, 14, 0, 16, 0}, 0, 0},   {31, 19, 1, 4, {9, 0, 10, 0, 14, 0, 16, 0}, 0, 1},
    {41, 19, 1, 4, {9, 0, 10, 0, 15, 0, 16, 0}, 0, 1},   {37, 19, 1, 5, {9, 0, 10, 0, 15, 0, 16, 0}, 0, 1},
    {41, 19, 1, 5, {9, 0, 10, 0, 15, 1, 16, 0}, 0, 1},   {40, 19, 1, 5, {9, 0, 10, 0, 15, 0, 16, 0}, 0, 1},
    {36, 19, 1, 4, {9, 0, 10, 0, 15, 0, 16, 0}, 0, 1},   {40, 19, 1, 4, {9, 0, 10, 0, 14, 0, 16, 0}, 0, 1},
    {38, 20, 1, 6, {9, 0, 10, 0, 14, 0, 16, 0}, 0, 1},   {41, 20, 1, 6, {9, 0, 10, 0, 14, 0, 17, 0}, 0, 1},
    {39, 20, 1, 7, {9, 0, 10, 0, 14, 0, 17, 0}, 0, 1},   {41, 20, 1, 7, {9, 0, 10, 0, 14, 0, 17, 1}, 0, 1},
    {40, 20, 1, 7, {9, 0, 10, 0, 14, 0, 17, 0}, 0, 1},   {40, 20, 1, 7, {9, 0, 10, 0, 14, 0, 17, 59}, 0, 1},  // 2 × gedrückt
    {38, 20, 1, 6, {9, 0, 10, 0, 14, 0, 17, 59}, 0, 1},  {40, 20, 1, 6, {9, 0, 10, 0, 14, 0, 16, 59}, 0, 1},
    {28, 21, 2, 6, {8, 0, 10, 0, 14, 0, 16, 0}, 0, 0},   {28, 10, 3, 0, {5, 0, 10, 0, 14, 0, 16, 0}, 1, 0},
    {30, 21, 3, 0, {5, 0, 10, 0, 14, 0, 16, 0}, 0, 0},   {28, 21, 4, 0, {8, 0, 10, 0, 14, 0, 16, 0}, 0, 0},
    {28, 21, 5, 0, {8, 0, 10, 0, 14, 0, 16, 0}, 0, 0},   {28, 21, 6, 0, {8, 0, 10, 0, 14, 0, 16, 0}, 0, 0},
    {28, 21, 7, 0, {8, 0, 10, 0, 14, 0, 16, 0}, 0, 0},   {28, 19, 1, 4, {9, 0, 10, 0, 14, 0, 16, 59}, 0, 1},
    {42, 9, 1, 4, {9, 0, 10, 0, 14, 0, 16, 59}, 0, 1},   {46, 8, 1, 0, {9, 0, 10, 0, 14, 0, 16, 59}, 0, 1},
};

static void test_rundgang(void)
{
    start("Durchgang Kalender");
    W.z[2][0] = zeit(true, 5, 0, 10, 0);
    menue();
    for (size_t i = 0; i < sizeof RUNDGANG / sizeof *RUNDGANG; i++) {
        druecke(RUNDGANG[i].taste);
        const uint16_t *v = &M.vp[0x1110];
        bool ok = M.seite == RUNDGANG[i].seite && v[0] == 10 * (RUNDGANG[i].tag - 1) + 2 && v[1] == RUNDGANG[i].tag &&
                  v[2] == RUNDGANG[i].feld && v[11] == RUNDGANG[i].an1 && v[12] == RUNDGANG[i].an2;
        for (int j = 0; j < 8; j++) ok = ok && v[3 + j] == 100 + RUNDGANG[i].t[j];
        PRUEFE(ok, "Schritt %d, Taste %d: Seite %d Tag %d Feld %d, Ein 1 %d:%d", (int)i, RUNDGANG[i].taste, M.seite, v[1], v[2],
               v[3] - 100, v[4] - 100);
    }
    PRUEFE(g_gespeichert == 0, "schon gespeichert");
    warte(NANZ_KOPIERT_MS - 700 - 200);
    PRUEFE(M.seite == 8, "„kopiert“ steht keine 6 s");
    warte(700);
    PRUEFE(M.seite == 19, "nach dem Kopieren Seite %d", M.seite);
}

static void test_oeffnen(void)
{
    static const uint8_t soll[4][2] = {{21, 0}, {10, 0}, {19, 4}, {10, 0}};
    for (int s = 0; s < 4; s++) {
        start("Kalender öffnen");
        W.z[0][0] = zeit(s & 1, 6, 30, 9, 15);
        W.z[0][1] = zeit(s & 2, 17, 5, 22, 45);
        W.z[3][0] = zeit(true, 1, 2, 3, 4);
        menue();
        druecke(26);
        PRUEFE(M.seite == soll[s][0], "Schalter %d: Seite %d", s, M.seite);
        PRUEFE(kal_zeigt(0, soll[s][1], &W.z[0][0], &W.z[0][1]), "Schalter %d: Werte", s);
        druecke(43);
        PRUEFE(M.seite == 4 && g_gespeichert == 0, "Pfeil zurück ohne Änderung: Seite %d, %d × gespeichert", M.seite, g_gespeichert);
    }
}

// Jede Taste auf jeder Seite. Ausgang: Montag, beide Uhrzeiten an (auf 21: beide aus). 0 = nichts darf geschehen
static int erwartet(int seite, int code)
{
    const bool tag = seite == 10 || (seite >= 18 && seite <= 20), leer = seite == 21;
    const int fs[4] = {10, 18, 19, 20};
    if (seite == 38) return 0;                                       // gesperrt: nur dreimal 170, einzeln geschieht nichts
    if (code == 100) return seite == 25 ? 0 : 25;
    if (code == 101) return seite == 37 ? 0 : 37;              // „Zustand“ (53) öffnet das Display selbst
    if (code == 102) return seite == 25 || seite == 27 || seite == 28 || seite == 37 ? 4 : 0;   // „Anzeigen“ und Unterseiten: ohne ESP
    if (seite == 37 && code == 172) return 27;
    if (seite == 4 && code == 150) return 35;                        // Wartung, geführtes Rückspülen und zurück
    if (seite == 35 && code == 157) return 36;
    if (code == 158) return seite == 35 ? 4 : seite == 36 ? 35 : 0;
    if (seite == 32 && code == 174) return 38;
    if (seite == 4 && (code == 181 || code == 178)) return 26;      // Menüzeilen „Shots“ und „Rezepte“
    if (seite == 4 && code == 26) return 10;
    if (seite == 4 && code == 44) return 24;
    if ((seite == 4 || seite == 2) && code == 104) return 30;       // „Aufheizen“: Menüzeile und Restzeit auf der Hauptseite
    if (seite == 24 && code == 27) return 4;
    if (seite == 9 && code == 46) return 8;
    if (seite == 9 && code == 43) return 10;
    if (tag && code >= 32 && code <= 39) return fs[(code - 32) / 2];
    if (tag && code == 42) return 9;
    if ((tag || leer) && code == 43) return 4;
    if ((tag || leer) && code == 28) return 21;                      // Dienstag ist leer
    if (tag && code == 30) return seite == 10 || seite == 18 ? 19 : seite;   // Uhrzeit 1 aus: bleibt auf Uhrzeit 2
    if (tag && code == 31) return seite == 19 || seite == 20 ? 10 : seite;
    if (leer && code == 30) return 10;
    if (leer && code == 31) return 19;
    if (tag && (code == 40 || code == 41)) return seite;
    return 0;
}

static void auf_seite(int s)
{
    W.z[0][0] = zeit(s != 21, 8, 0, 10, 0);
    W.z[0][1] = zeit(s != 21, 14, 0, 16, 0);
    L.wlan = true;
    if (s == 27 || s == 28) L.wlan = false;
    L.hotspot = s == 27;
    if (rr_anz_seite_esp((uint8_t)s)) menue();
    else {
        seite_setzen((uint8_t)s);
        warte(200);
    }
    if (s == 24) druecke(44);
    if (s == 35 || s == 36) druecke(150);
    if (s == 36) druecke(157);
    if (s == 25 || s == 27 || s == 28) druecke(100);
    if (s == 37) druecke(101);
    if (s == 26) druecke(181);
    if (s == 31 || s == 33) seite_setzen((uint8_t)s);
    if (s == 32 || s == 34 || s == 38 || s == 52 || s == 53 || s == 55) {   // diese Wege wechselt das Display selbst
        if (s == 53) druecke(101);
        seite_setzen(s == 53 ? 53 : 55);
        warte(700);
        if (s != 53 && s != 55) seite_setzen(s == 38 ? 32 : (uint8_t)s);
        warte(700);
    }
    if (s == 51) {                                                 // „Status-LED“: Das Display wechselt selbst aus „Anzeigen“
        menue();
        seite_setzen(55);
        warte(200);
        seite_setzen(51);
        warte(200);
    }
    if (s == 38) druecke(174);
    if (block((uint8_t)s) == NANZ_BL_KAL) druecke(26);
    if (s == 18) druecke(34);
    if (s == 19) druecke(36);
    if (s == 20) druecke(38);
    if (s == 8 || s == 9) druecke(42);
    if (s == 8) druecke(46);
    PRUEFE(M.seite == s, "Seite %d nicht erreicht, steht auf %d", s, M.seite);
}

static void test_jede_taste(void)
{
    static const uint8_t seiten[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 18, 19, 20, 21, 23, 24, 25, 26, 27, 28, 31, 32, 33, 34, 35, 36, 37, 38, 39, 51, 52, 53, 54, 55, 60, 65, 88};
    int n = 0;
    for (size_t i = 0; i < sizeof seiten; i++)
        for (int code = 26; code <= 241; code++) {
            if (!rr_anz_taste_esp((uint16_t)code)) continue;
            start("jede Taste auf jeder Seite");
            const int s = seiten[i];
            auf_seite(s);
            const bool fremd = (!rr_anz_seite_esp((uint8_t)s) && s != 51 && s != 52 && s != 55) || s == 4;
            if (s == 27 || s == 28) L.wlan = true;                    // damit 100 ein eigenes Ziel hat
            const int vorher = M.gesendet_n;
            // 100 und 101 legt der Satz auch auf Seite 60. Ob er dort wechselt, entscheidet das Mainboard
            const bool vom_mainboard = !rr_anz_seite_esp((uint8_t)s) && (code == 100 || code == 101);
            if (vom_mainboard && s != 60) continue;
            druecke(code);
            n++;
            const int soll = erwartet(s, code);
            if ((s == 27 || s == 28) && code != 101 && code != 102) {
                PRUEFE(M.seite == 25, "Seite %d, Taste %d: WLAN verbunden, steht auf %d", s, code, M.seite);
                continue;
            }
            PRUEFE(M.seite == (soll ? soll : s), "Seite %d, Taste %d: jetzt %d statt %d", s, code, M.seite, soll ? soll : s);
            if (!soll && fremd) PRUEFE(M.gesendet_n == vorher, "Seite %d, Taste %d: %d Rahmen %d %d %d", s, code, M.gesendet_n - vorher, N.u_block, N.u_von, N.u_n);
            PRUEFE(g_gespeichert == 0, "Seite %d, Taste %d: gespeichert", s, code);
            const int seite_der_taste = code >= 115 && code <= 118 ? 55 : code == 197 || (code >= 119 && code <= 124) ? 32 :
                                        code >= 125 && code <= 135 ? 52 : code >= 136 && code <= 141 ? 51 : code == 142 || code == 143 ? 34 : 0;
            // Was schon so steht (hellste Stufe plus, LED-Standby „aus“), wird nicht noch einmal geschrieben
            const bool steht = code == 120 || code == 133 || code == 137 || code == 142;
            PRUEFE(g_r_n == (s == seite_der_taste && !steht), "Seite %d, Taste %d: %d Regeln geschrieben", s, code, g_r_n);
            PRUEFE((g_schalter_n == 1) == (s == 24 && code == 27), "Seite %d, Taste %d: Schalter", s, code);
        }
    printf("  %d Paare aus Seite und Taste\n", n);
}

static void test_felder(void)
{
    static const int max[8] = {24, 60, 24, 60, 24, 60, 24, 60};
    static const uint8_t anfang[8] = {8, 0, 10, 0, 14, 0, 16, 0};
    for (int f = 0; f < 8; f++) {
        start("Grenzen der Felder");
        auf_seite(10);
        druecke(32 + f);
        for (int richtung = 0; richtung < 2; richtung++) {
            for (int i = 1; i <= max[f]; i++) {
                taste(richtung ? 40 : 41);
                warte(230);
                const int soll = ((anfang[f] + (richtung ? -i : i)) % max[f] + max[f]) % max[f];
                PRUEFE(M.vp[0x1113 + f] == 100 + soll, "Feld %d, %d × %s: %d statt %d", f, i, richtung ? "−" : "+",
                       M.vp[0x1113 + f] - 100, soll);
            }
        }
        for (int g = 0; g < 8; g++) PRUEFE(M.vp[0x1113 + g] == 100 + anfang[g], "Feld %d hat Feld %d verändert", f, g);
    }
    start("Feld einer ausgeschalteten Uhrzeit");
    auf_seite(10);
    druecke(31);
    druecke(36);
    PRUEFE(M.seite == 10 && M.vp[0x1112] == 0, "wählbar, obwohl aus");
}

static void test_speichern(void)
{
    start("Speichern nur mit 43");
    auf_seite(10);
    druecke(41);
    druecke(28);
    druecke(31);   // Dienstag, Uhrzeit 2 an
    PRUEFE(g_gespeichert == 0, "zu früh gespeichert");
    druecke(43);
    PRUEFE(g_gespeichert == 1 && M.seite == 4, "%d × gespeichert, Seite %d", g_gespeichert, M.seite);
    PRUEFE(W.z[0][0].t[0] == 9 && W.z[1][1].an && !W.z[1][0].an && !W.z[2][1].an, "falscher Inhalt");

    start("Kopieren auf alle Tage");
    auf_seite(10);
    W.z[4][1] = zeit(true, 1, 1, 2, 2);
    druecke(41);
    druecke(42);
    PRUEFE(M.seite == 9, "Rückfrage");
    druecke(43);
    PRUEFE(M.seite == 10 && g_gespeichert == 0, "zurück ohne Kopieren: Seite %d", M.seite);
    druecke(28);
    PRUEFE(M.vp[0x111B] == 0, "Dienstag schon verändert");
    for (int i = 0; i < 6; i++) druecke(28);
    druecke(42);
    druecke(46);
    PRUEFE(M.seite == 8 && g_gespeichert == 0, "Seite %d", M.seite);
    warte(6500);
    PRUEFE(M.seite == 10, "nach 6 s Seite %d", M.seite);
    druecke(43);
    PRUEFE(g_gespeichert == 1, "nicht gespeichert");
    for (int d = 0; d < 7; d++)
        PRUEFE(W.z[d][0].an && W.z[d][0].t[0] == 9 && W.z[d][1].an && W.z[d][1].t[0] == 14, "Tag %d nicht kopiert", d + 1);

    start("Rückfall nach 60 s");
    auf_seite(10);
    druecke(41);
    warte(61000);
    PRUEFE(M.seite == 2 && g_gespeichert == 0, "Seite %d, %d × gespeichert", M.seite, g_gespeichert);
    menue();
    druecke(26);
    PRUEFE(M.vp[0x1113] == 108, "verworfene Änderung ist noch da: %d", M.vp[0x1113] - 100);

    start("Zeitplan voll");
    auf_seite(10);
    druecke(41);
    W_voll = true;
    druecke(43);
    PRUEFE(M.seite == 10 && M.vp[0x1113] == 108, "Seite %d zeigt %d statt des gespeicherten Stands", M.seite, M.vp[0x1113] - 100);
    druecke(43);
    PRUEFE(M.seite == 4, "nicht mehr zu verlassen, Seite %d", M.seite);
}

static void test_schalter(void)
{
    start("Schalter Kalender");
    menue();
    druecke(44);
    PRUEFE(M.seite == 24 && !L.kalender, "Hinweis vor dem Einschalten");
    druecke(27);
    PRUEFE(M.seite == 4 && L.kalender, "OK schaltet ein");
    druecke(44);
    PRUEFE(M.seite == 4 && !L.kalender, "aus ohne Hinweis, Seite %d", M.seite);
    druecke(44);
    seite_setzen(4);   // Pfeil zurück auf 24 wechselt das Display selbst
    warte(500);
    PRUEFE(!L.kalender && g_schalter_n == 2, "ohne OK eingeschaltet");
}

static void test_web(void)
{
    start("Web ändert einen anderen Tag");
    auf_seite(10);
    druecke(41);
    W.z[3][0] = zeit(true, 5, 5, 6, 6);
    druecke(43);
    PRUEFE(W.z[0][0].t[0] == 9 && W.z[3][0].an && W.z[3][0].t[0] == 5, "eine der Änderungen ging verloren");

    start("Web ändert die andere Uhrzeit desselben Tages");
    auf_seite(10);
    druecke(41);
    W.z[0][1] = zeit(true, 15, 0, 17, 0);
    warte(700);
    PRUEFE(M.vp[0x1113] == 109 && M.vp[0x1117] == 115, "Display zeigt %d und %d", M.vp[0x1113] - 100, M.vp[0x1117] - 100);
    druecke(43);
    PRUEFE(W.z[0][0].t[0] == 9 && W.z[0][1].t[0] == 15, "eine der Änderungen ging verloren");

    start("Web ändert dieselbe Uhrzeit");
    auf_seite(10);
    druecke(41);
    W.z[0][0] = zeit(true, 12, 0, 13, 0);
    warte(700);
    PRUEFE(M.vp[0x1113] == 109, "Bearbeitung am Display überschrieben");
    druecke(43);
    PRUEFE(W.z[0][0].t[0] == 9 && W.z[0][0].t[2] == 10, "die spätere Speicherung gilt nicht");

    start("Web ändert, am Display nichts angefasst");
    auf_seite(10);
    W.z[0][0] = zeit(true, 12, 0, 13, 0);
    druecke(43);
    PRUEFE(g_gespeichert == 0 && W.z[0][0].t[0] == 12, "alter Stand zurückgeschrieben");

    start("Web schaltet die gezeigte Uhrzeit aus");
    auf_seite(18);
    W.z[0][0].an = false;
    warte(1000);
    PRUEFE(M.seite == 19 && M.vp[0x111B] == 0 && M.vp[0x1112] == 4, "Seite %d, Feld %d", M.seite, M.vp[0x1112]);
}

static void test_fremde_seite(void)
{
    static const uint8_t fremd[] = {1, 2, 3, 54, 60, 65};
    for (size_t i = 0; i < sizeof fremd; i++) {
        start("fremde Seite verdrängt den Kalender");
        auf_seite(10);
        druecke(41);
        M.gesperrt = fremd[i] != 2;
        seite_setzen(fremd[i]);
        warte(50);
        const int vorher = M.gesendet_n;
        W.z[0][1].t[0] = 20;
        warte(15000);
        PRUEFE(M.gesendet_n == vorher, "Seite %d: %d Rahmen", fremd[i], M.gesendet_n - vorher);
        PRUEFE(M.seite == fremd[i] && g_gespeichert == 0, "Seite %d verlassen oder gespeichert", fremd[i]);
        M.gesperrt = false;
        menue();
        druecke(26);
        PRUEFE(M.seite == 10 && M.vp[0x1113] == 108, "Entwurf überlebt");
    }
    // Die Taste ist gedrückt, die Seite noch nicht verlangt: Da kommt der Fehler
    for (int ms = 0; ms < 400; ms += 10) {
        start("Fehler zwischen Taste und Seite");
        auf_seite(10);
        taste(28);
        warte(ms);
        seite_setzen(65);
        M.gesperrt = true;
        warte(5000);
        PRUEFE(M.seite == 65, "Fehlerseite nach %d ms verdrängt", ms);
        M.gesperrt = false;
        const int vorher = M.gesendet_n;
        warte(20000);
        PRUEFE(M.seite == 65 && M.gesendet_n == vorher, "nach dem Quittieren kommt noch etwas (%d ms)", ms);
    }
    for (int ms = 0; ms < 7000; ms += 250) {
        start("Bezug während „kopiert“");
        auf_seite(8);
        warte(ms);
        const bool noch = M.seite == 8;
        seite_setzen(3);
        M.gesperrt = true;
        warte(8000);
        M.gesperrt = false;
        warte(8000);
        PRUEFE(M.seite == 3, "Bezug verdrängt (%d ms, vorher %d)", ms, noch);
    }
}

// Wer das Display anfasst, weckt die Maschine aus der Absenkung. Was von allein wechselt, zählt nicht
static void test_beruehrt(void)
{
    for (int s = 4; s <= 7; s++) {     // 4 Menü, 5 Kaffee, 6 Dampf bei ausgeschaltetem Kessel, 7 Dampf
        start("Tipp auf der Hauptseite");
        g_beruehrt = 0;
        seite_setzen((uint8_t)s);
        warte(300);
        PRUEFE(g_beruehrt == 1, "Seite %d: %d Mal", s, g_beruehrt);
        seite_setzen(2);
        warte(300);
        PRUEFE(g_beruehrt == 1, "zurück von Seite %d zählt", s);
    }
    static const uint8_t allein[] = {1, 3, 54, 60, 65};
    for (size_t i = 0; i < sizeof allein; i++) {
        start("Seite wechselt von allein");
        g_beruehrt = 0;
        seite_setzen(allein[i]);
        warte(300);
        seite_setzen(2);
        warte(300);
        PRUEFE(g_beruehrt == 0, "Seite %d zählt als Tipp", allein[i]);
    }
    start("Aufwärmen");
    g_beruehrt = 0;
    druecke(NANZ_T_WECKEN);
    warte(300);
    PRUEFE(g_beruehrt == 1 && M.seite == 2, "„Aufwärmen“: %d Mal, Seite %d", g_beruehrt, M.seite);
    start("Taste des ESP");
    menue();
    g_beruehrt = 0;
    druecke(26);
    PRUEFE(g_beruehrt == 1, "Taste: %d Mal", g_beruehrt);
    warte(20000);
    PRUEFE(g_beruehrt == 1, "ohne Tipp gezählt: %d", g_beruehrt);
}

// Eine ESP-Seite ohne ihre Taste (Meldung der Taste verloren): Der Entwurf des Kalenders verfällt
static void test_seite_ohne_taste(void)
{
    start("ESP-Seite ohne Taste");
    menue();
    druecke(26);
    PRUEFE(N.ansicht != NANZ_A_ZU, "Kalender nicht offen");
    seite_setzen(26);
    warte(300);
    PRUEFE(N.ansicht == NANZ_A_ZU, "Entwurf bleibt offen");
}

static void test_wlan(void)
{
    static const uint16_t bsp[15] = {6, 11, 17, 27, 33, 43, 49, 50, 0, 0, 0, 0, 0, 0, 0};
    start("WLAN verbunden");
    L.wlan = true;
    L.ip[0] = 10;
    L.ip[3] = 5;
    L.balken = 3;
    warte(2000);
    PRUEFE(M.gesendet_n == 0, "schreibt ohne sichtbare Seite: %d, Block %d, Seite %d", M.gesendet_n, N.u_block, N.seite);
    menue();
    druecke(100);
    PRUEFE(M.seite == 25 && memcmp(&M.vp[0x3000], bsp, sizeof bsp) == 0 && M.vp[0x3014] == 3, "Seite %d, Werte", M.seite);
    int vorher = M.gesendet_n;
    warte(5000);
    PRUEFE(M.gesendet_n == vorher, "sendet ohne Änderung");
    M.taste_ms = T;
    L.balken = 1;
    warte(600);
    PRUEFE(M.gesendet_n == vorher + 1 && M.vp[0x3014] == 1, "Änderung des Empfangs: %d Rahmen", M.gesendet_n - vorher);
    const uint8_t lang[4] = {192, 168, 178, 254};
    memcpy(L.ip, lang, 4);
    warte(600);
    char t[16] = "";
    for (int i = 14, k = 0; i >= 0; i--) {   // zurückgelesen von links
        const int c = M.vp[0x3000 + i] & 15;
        if (c) t[k++] = c == 11 ? '.' : (char)('0' + c - 1);
    }
    PRUEFE(strcmp(t, "192.168.178.254") == 0 && M.vp[0x300E] == 2 + 16 * 3, "„%s“, erstes Zeichen %d", t, M.vp[0x300E]);
    // Verbindung weg, eigenes WLAN auf, wieder da
    L.wlan = false;
    warte(600);
    PRUEFE(M.seite == 28, "ohne WLAN Seite %d", M.seite);
    L.hotspot = true;
    L.kennung = 0x0AF9;
    warte(600);
    PRUEFE(M.seite == 27 && M.vp[0x3010] == 1 && M.vp[0x3011] == 11 && M.vp[0x3012] == 16 && M.vp[0x3013] == 10, "Seite %d, Name", M.seite);
    L.wlan = true;
    warte(600);
    PRUEFE(M.seite == 25, "wieder verbunden, Seite %d", M.seite);
    druecke(102);
    PRUEFE(M.seite == 4, "zurück ins Menü");
    vorher = M.gesendet_n;
    L.wlan = false;
    L.balken = 0;
    warte(2000);
    PRUEFE(M.seite == 4 && M.gesendet_n == vorher, "wechselt aus dem Menü heraus");

    start("WLAN von Seite 60");
    L.wlan = true;
    seite_setzen(60);
    warte(200);
    druecke(100);
    PRUEFE(M.seite == 25, "Seite %d", M.seite);
    druecke(102);
    PRUEFE(M.seite == 4, "Seite %d", M.seite);
}

// Nur der ESP startet neu: Das Display behält, was vorher dastand. Alles, auch lauter Nullen, muss einmal hinaus
static void shots_altlasten(uint8_t seite, bool da)
{
    start("Shots: alte Werte nach dem ESP-Start");
    L.shots.echt = true;
    L.shots.da = da;
    for (int i = 0x3900; i < 0x3D00; i++) M.vp[i] = 7;
    for (int i = 0; i < NSH_WORTE_LEISTE; i++) M.vp[NSH_VP_LEISTE + i] = 7;
    for (int i = 0; i < NSH_WORTE_KNOEPFE; i++) M.vp[NSH_VP_KNOEPFE + i] = 7;
    seite_setzen(seite);
    warte(2500);
}
static void shots_alles_null(int von, int bis, const char *was)
{
    for (int i = von; i < bis; i++) PRUEFE(M.vp[i] != 7, "%s: alter Wert bleibt bei %04X", was, (unsigned)i);
}

static void test_shots_anzeige(void)
{
    shots_altlasten(2, true);
    PRUEFE(M.vp[0x39F0] == 0 && M.vp[0x39F1] == 0, "altes Shot-Ziel bleibt stehen: %d %d", M.vp[0x39F0], M.vp[0x39F1]);
    for (int i = 0; i < NSH_WORTE_LEISTE; i++) PRUEFE(!M.vp[NSH_VP_LEISTE + i], "ausgeschaltete Taste bleibt sichtbar: Wort %d", i);
    shots_alles_null(NSH_VP_LISTE, NSH_VP_LISTE + NSH_G_WORTE(NSH_BL_LISTE), "Liste");
    shots_altlasten(33, true);
    shots_alles_null(NSH_VP_SHOT, NSH_VP_SHOT + NSH_G_WORTE(NSH_BL_SHOT), "Shot");
    shots_alles_null(NSH_VP_STERNE, NSH_VP_STERNE + 5, "Sterne");
    shots_altlasten(31, true);
    shots_alles_null(NSH_VP_REZEPT, NSH_VP_REZEPT + NSH_G_WORTE(NSH_BL_REZEPT), "Rezept");
    for (int i = 0; i < NSH_WORTE_KNOEPFE; i++) PRUEFE(!M.vp[NSH_VP_KNOEPFE + i], "Rezept ohne Zustand: alte Taste bleibt, Wort %d", i);
    shots_altlasten(2, false);
    for (int i = 0; i < NSH_WORTE_LEISTE; i++) PRUEFE(!M.vp[NSH_VP_LEISTE + i], "ohne Rezepte: Taste bleibt sichtbar: Wort %d", i);
    shots_altlasten(26, false);
    shots_alles_null(NSH_VP_LISTE, NSH_VP_LISTE + NSH_G_WORTE(NSH_BL_LISTE), "ohne Rezepte: Liste");

    start("Shots: Werte nur, wo sie hingehören");
    L.shots.da = true;
    L.shots.taste = true;
    L.shots.ziel_von = 27;
    L.shots.ziel_bis = 33;
    warte(1500);
    PRUEFE(M.vp[NSH_VP_LEISTE] == NSH_G_KOPIE && M.vp[0x39F0] == 2 && M.vp[0x39F1] == 3, "Leiste %d, Ziel %d %d", M.vp[NSH_VP_LEISTE], M.vp[0x39F0], M.vp[0x39F1]);
    PRUEFE(M.vp[0x3954] != 0, "Liste nicht im Voraus");
    druecke(NSH_T_LEISTE);
    PRUEFE(M.seite == 26, "Seite %d", M.seite);
    seite_setzen(2);
    warte(700);
    menue();
    druecke(NSH_T_MENUE);
    PRUEFE(M.seite == 26, "aus dem Menü: Seite %d", M.seite);

    // Bezug mit Waage: Was der vorige ESP-Start hinterließ, verschwindet, wenn keine Waage da ist
    start("Waage: alte Werte nach dem ESP-Start");
    L.shots.echt = true;
    for (int i = NSH_VP_WAAGE; i < NSH_VP_WAAGE + NSH_WORTE_WAAGE; i++) M.vp[i] = 7;
    for (int i = NSH_VP_WAAGE_TEXT; i < NSH_VP_WAAGE_TEXT + 122; i++) M.vp[i] = 7;
    seite_setzen(3);
    warte(2500);
    for (int i = NSH_VP_WAAGE; i < NSH_VP_WAAGE + NSH_WORTE_WAAGE; i++) PRUEFE(!M.vp[i], "Kopie %04X bleibt", (unsigned)i);
    for (int i = NSH_VP_WAAGE_TEXT; i < NSH_VP_WAAGE_TEXT + 122; i++) PRUEFE(!M.vp[i], "Zeichen %04X bleibt", (unsigned)i);
    // Schon auf der Hauptseite bereit, und im Bezug kommt jeder neue Wert schnell genug an
    start("Waage: Bezug");
    L.shots.echt = true;
    L.shots.waage = (nsh_waage_t){.da = true, .bereit = true, .art = 3, .ziel_dg = 300, .dosis_dg = 160, .tasten = true, .ende_s = 35};
    seite_setzen(2);
    warte(2500);
    PRUEFE(M.vp[NSH_VP_WAAGE] == NSH_G_KOPIE && M.vp[NSH_VP_WAAGE + 1] == 3 && M.vp[NSH_VP_WAAGE_TEXT] == NSH_G_BEFEHL, "nicht bereit: %d", M.vp[NSH_VP_WAAGE + 1]);
    seite_setzen(3);
    L.shots.waage.bezug = L.shots.waage.misst = true;
    for (int i = 1; i <= 60; i++) {
        L.shots.waage.zeit_s = (uint16_t)(i / 2), L.shots.waage.netto_dg = (uint16_t)(i * 5);
        warte(500);
        uint16_t w[RR_ANZ_WORTE] = {0};
        nsh_werte(&N.sh, &N.lage.shots, NSH_B_WAAGE, w);
        PRUEFE(N.lage.shots.waage.netto_dg == i * 5 && !memcmp(&M.vp[NSH_VP_WAAGE], w, 2 * NSH_WORTE_WAAGE), "%d: Kopie hinkt nach", i);
        for (int b = 0; b < NSH_BL_WAAGE; b++) {
            memset(w, 0, sizeof w);
            nsh_werte(&N.sh, &N.lage.shots, (nsh_block_t)(NSH_B_WAAGE_TEXT + b), w);
            PRUEFE(!memcmp(&M.vp[NSH_G_VP(NSH_VP_WAAGE_TEXT, b)], w, b ? 60 : 64), "%d: Zeichen %d hinken nach", i, b);
        }
    }
    seite_setzen(99);
    warte(900);
    PRUEFE(M.vp[NSH_VP_ENDE] == NSH_G_BEFEHL && M.vp[NSH_VP_ENDE + 29] == 1, "„Ende des Bezugs“ steht schon auf 99 bereit");
}

static void test_zustand(void)
{
    start("Zustand");
    menue();
    druecke(101);                       // ⓘ im Menü: „Weitere Einstellungen“
    seite_setzen(53);                   // dort „Zustand“: Das Display wechselt selbst
    warte(900);
    PRUEFE(M.seite == 53, "Seite %d", M.seite);
    for (int i = 0; i < NANZ_ZUSTAND_WORTE; i++) PRUEFE(M.vp[0x3020 + i] == 0, "Wort %d ohne Angaben: %d", i, M.vp[0x3020 + i]);
    L.fw_platine = 0x0100;
    strcpy(L.fw_esp, "0.1.0");
    L.fehler = 12;
    L.fehler_zeit = true;
    L.tag = 7;
    L.monat = 12;
    L.stunde = 9;
    L.minute = 58;
    L.update = true;
    warte(600);
    static const uint16_t v1[8] = {1, 11, 18}, v2[8] = {1, 11, 18, 27, 33};
    static const uint16_t z[11] = {1, 8, 11, 2, 3, 11, 1, 10, 12, 6, 9};   // 07.12.09:58
    PRUEFE(memcmp(&M.vp[0x3020], v1, 16) == 0, "Version Mainboard");
    PRUEFE(memcmp(&M.vp[0x3028], v2, 16) == 0, "Version ESP");
    PRUEFE(M.vp[0x3030] == 12 && memcmp(&M.vp[0x3031], z, 22) == 0 && M.vp[0x303C] == 1, "Fehler, Zeit oder Update");
    L.fehler_zeit = false;
    L.fw_platine = 0xFFFF;
    strcpy(L.fw_esp, "10.12.13-rc1");
    L.fehler = 77;   // keine gültige Nummer
    warte(600);
    PRUEFE(M.vp[0x3031] == 0 && M.vp[0x303B] == 0 && M.vp[0x3030] == 0, "Zeit oder Nummer bleibt stehen");
    PRUEFE(M.vp[0x3020] == 6 && M.vp[0x3026] == 3 + 16 && M.vp[0x3027] == 0, "255.255");
    PRUEFE(M.vp[0x3028] == 4 && M.vp[0x302F] == 2 + 32, "10.12.13");
    seite_setzen(37);                   // Pfeil: Das Display wechselt selbst auf „Weitere Einstellungen“
    warte(900);
    druecke(102);
    PRUEFE(M.seite == 4, "zurück ins Menü, Seite %d", M.seite);
}

// Seiten 31–34: Wort für Wort aus den Regeln
static void anzeigen_pruefen(const char *was)
{
    static const char KOD[NANZ_R_ANZAHL + 1] = "HHFFFSSSSSFFFSDSSDSS";   // Halbe, Fünftel, Schalter, Drei
    for (int i = 0; i < NANZ_R_ANZAHL; i++) {
        const int v = L.regel[i], soll = KOD[i] == 'H' ? 100 + v / 30 : KOD[i] == 'F' ? 100 + (v + 2) / 5 : v;
        PRUEFE(M.vp[REGEL_VP(i)] == soll, "%s: Seite %d, Wort %d ist %d statt %d", was, M.seite, i, M.vp[REGEL_VP(i)], soll);
    }
}
static void stimmt(const char *was)   // Display zeigt, was der Automat meint
{
    if (block(M.seite) == NANZ_BL_KAL)
        PRUEFE(N.ansicht && kal_zeigt(N.tag, N.feld, &N.entwurf.z[N.tag][0], &N.entwurf.z[N.tag][1]), "%s: Kalender auf Seite %d falsch", was,
               M.seite);
    if (M.seite == 25) PRUEFE(M.vp[0x3014] == L.balken && (M.vp[0x3000] & 15) == L.ip[3] % 10 + 1, "%s: WLAN falsch", was);
    if (M.seite == 53) PRUEFE(M.vp[0x3030] == L.fehler, "%s: Zustand falsch", was);
    if (block(M.seite) == NANZ_BL_ANZEIGEN) anzeigen_pruefen(was);
}

static void test_leitung(void)
{
    for (int s = 1; s <= 60; s++) {
        start("Verluste 30 %");
        M.z = (unsigned)s;
        M.verlust_hin = M.verlust_her = 30;
        W.z[0][0].an = true;
        L.wlan = true;
        L.balken = 2;
        menue();
        for (int i = 0; i < 12; i++) {
            static const uint8_t folge[] = {26, 41, 41, 33, 28, 30, 40, 28, 41, 43, 26, 34};
            taste(folge[i]);
            warte(600);
        }
        M.verlust_hin = M.verlust_her = 0;
        warte(4000);
        stimmt("nach Verlusten");
    }

    start("Leitung voll");
    auf_seite(10);
    M.voll_bis = T + 3000;
    taste(41);
    warte(200);
    taste(41);
    warte(200);
    taste(34);
    warte(4000);
    PRUEFE(M.vp[0x1113] == 110 && M.vp[0x1112] == 2, "Werte nach dem Stau");
    PRUEFE(M.seite == 10 || M.seite == 18, "Seite %d", M.seite);
    druecke(41);   // die nächste Taste bringt auch die Seite in Ordnung
    PRUEFE(M.seite == 18 && M.vp[0x1115] == 111, "Seite %d", M.seite);

    start("Taste gehalten");
    auf_seite(10);
    druecke(33);
    const int vorher = M.gesendet_n;
    for (int i = 0; i < 100; i++) {
        taste(41);
        warte(50);
    }
    PRUEFE(M.gesendet_n - vorher <= 51, "%d Rahmen in 5 s", M.gesendet_n - vorher);
    warte(500);
    PRUEFE(M.vp[0x1114] == 100 + 100 % 60, "nach 100 × + steht %d", M.vp[0x1114] - 100);

    start("Antwort verloren");
    auf_seite(10);
    M.verschlucke_antwort = 1;
    druecke(41);
    warte(500);
    PRUEFE(M.vp[0x1113] == 109, "Wert fehlt");
    stimmt("Antwort verloren");

    // Rahmen 1 wird wiederholt, seine zweite Antwort kommt erst, nachdem Rahmen 2 verloren ging: Sie darf nicht für Rahmen 2 gelten
    for (int spaet = 200; spaet < 560; spaet += 20) {
        start("verspätete Antwort");
        auf_seite(10);
        M.antwort_spaet_ms = spaet;
        taste(41);
        warte(320);
        taste(41);
        M.verlust_hin = 100;
        warte(spaet);
        M.verlust_hin = 0;
        M.antwort_spaet_ms = 0;
        warte(3000);
        PRUEFE(M.vp[0x1113] == 110, "%d ms: Display bleibt auf %d", spaet, M.vp[0x1113] - 100);
    }

    start("Mainboard kennt die Nachricht nicht");
    auf_seite(10);
    const rr_antwort_t a = {RR_ANZ_SCHREIBEN, 0, RR_UNBEKANNT};
    uint8_t b[8];
    const size_t bn = rr_pack_antwort(&a, b);
    M.lebt = false;
    taste(0);
    const rr_anzeige_t plus = {RR_ANZ_TASTE, 10, 41};
    uint8_t p[8];
    nanz_empfang(&N, RR_ANZEIGE, p, rr_pack_anzeige(&plus, p), T);
    warte(150);
    nanz_empfang(&N, RR_ANTWORT, b, bn, T);
    const int still = M.gesendet_n;
    warte(5000);
    PRUEFE(M.gesendet_n == still, "sendet weiter, %d Rahmen", M.gesendet_n - still);

    start("Müll");
    auf_seite(10);
    const int davor = M.gesendet_n;
    nanz_empfang(&N, RR_ANZEIGE, p, 1, T);
    nanz_empfang(&N, RR_ANTWORT, b, 1, T);
    nanz_empfang(&N, RR_DIAG, b, 8, T);
    const rr_anzeige_t quatsch = {77, 10, 41};
    nanz_empfang(&N, RR_ANZEIGE, p, rr_pack_anzeige(&quatsch, p), T);
    warte(500);
    PRUEFE(M.gesendet_n == davor && M.vp[0x1113] == 108, "Müll wirkt");
}

// Eigenheiten des Kerns auf dem Mainboard (or_anzeige.c), jede für sich und ohne Verlust
static void test_mainboard(void)
{
    start("Mainboard: Seitenwechsel abgelehnt");
    L.wlan = true;
    menue();
    M.wechsel_ms = T + 250;             // er nimmt noch keinen Wechsel an
    druecke(NANZ_T_ZUSTAND);
    PRUEFE(M.seiten_abgelehnt_n >= 1 && M.seite == 37, "Seite %d nach %d Ablehnungen", M.seite, M.seiten_abgelehnt_n);
    stimmt(g_fall);

    start("Mainboard: schreibt noch");
    menue();
    druecke(NANZ_T_KALENDER);
    druecke(NANZ_T_UHRZEIT1);
    M.schreibt_bis = T + 120;           // steht für einen Auftrag, der noch läuft
    M.auftrag.n = 0;
    const int vorher = M.gesendet_n;
    taste(NANZ_T_PLUS);
    warte(350);
    PRUEFE(M.abgelehnt_n >= 1 && M.vp[0x1113] == 109, "nach %d Ablehnungen: %d", M.abgelehnt_n, M.vp[0x1113]);
    PRUEFE(M.gesendet_n - vorher <= 3, "%d Rahmen", M.gesendet_n - vorher);
    stimmt(g_fall);

    // Zwei Tasten kurz nacheinander: Die Meldung der ersten Seite kommt, wenn der Kalender schon offen ist
    start("Mainboard: späte Meldung der eigenen Seite");
    menue();
    M.vp[0x111B] = 7;                   // Reste
    taste(NANZ_T_ZUSTAND);
    warte(105);
    taste(NANZ_T_KALENDER);
    warte(1500);
    PRUEFE(M.seite == 21 && M.vp[0x111B] == 0, "Seite %d, Schalter %d", M.seite, M.vp[0x111B]);
    stimmt(g_fall);
}

static void test_neustarts(void)
{
    start("Display startet neu");
    auf_seite(10);
    druecke(41);
    memset(M.vp, 0, sizeof M.vp);
    M.seite = 0;
    melden(RR_ANZ_DA, 0);
    seite_setzen(2);
    warte(500);
    PRUEFE(M.seite == 2 && !N.ansicht, "Seite %d", M.seite);
    menue();
    druecke(26);
    PRUEFE(M.seite == 10 && kal_zeigt(0, 0, &W.z[0][0], &W.z[0][1]), "nach dem Neustart unvollständig");

    start("Display kurz weg, Seite bleibt");
    auf_seite(10);
    druecke(41);
    M.da = L.display = false;
    melden(RR_ANZ_WEG, 0);
    warte(1000);
    int vorher = M.gesendet_n;
    warte(3000);
    PRUEFE(M.gesendet_n == vorher, "sendet ohne Display");
    memset(M.vp, 0, sizeof M.vp);
    M.da = L.display = true;
    melden(RR_ANZ_DA, 0);
    warte(700);
    PRUEFE(M.seite == 10 && M.vp[0x1113] == 109 && M.vp[0x1110] == 2, "Werte fehlen");

    start("DA geht verloren");
    auf_seite(10);
    M.da = L.display = false;
    warte(1000);
    memset(M.vp, 0, sizeof M.vp);
    M.da = L.display = true;
    warte(1000);
    PRUEFE(M.vp[0x1113] == 108 && M.vp[0x1110] == 2, "Werte fehlen");

    start("Mainboard startet neu");
    L.wlan = true;
    L.balken = 4;
    auf_seite(25);
    M.lebt = L.verbunden = false;
    warte(1500);
    vorher = M.gesendet_n;
    warte(1000);
    PRUEFE(M.gesendet_n == vorher, "sendet ohne Verbindung");
    memset(M.vp, 0, sizeof M.vp);
    M.lebt = L.verbunden = true;
    M.seite = 2;
    melden(RR_ANZ_DA, 0);
    warte(1500);
    PRUEFE(M.seite == 2 && M.gesendet_n == vorher, "holt sich die Seite zurück");
    menue();
    druecke(100);
    PRUEFE(M.seite == 25 && M.vp[0x3014] == 4, "Seite %d", M.seite);

    // Ohne ESP zeigt das Mainboard 39. Ist er schnell genug wieder da, steht noch seine Seite
    static const uint8_t seiten[] = {8, 9, 10, 18, 19, 20, 21, 25, 26, 27, 28, 24, 39, 2, 65};
    for (size_t i = 0; i < sizeof seiten; i++) {
        start("ESP startet neu");
        L.fehler = 9;
        if (seiten[i] == 39 || seiten[i] == 2 || seiten[i] == 65) {
            seite_setzen(seiten[i]);
            warte(300);
        } else {
            auf_seite(seiten[i]);
        }
        memset(M.vp, 0, sizeof M.vp);
        M.q_n = 0;
        M.offen_ms = -1;
        nanz_init(&N, &ANB);
        vorher = M.gesendet_n;
        melden(RR_ANZ_DA, 0);
        warte(1500);
        const uint8_t s = seiten[i];
        const uint8_t soll = s == 21 ? 21 : block(s) == NANZ_BL_KAL ? 10 : s;
        PRUEFE(M.seite == soll, "Seite %d: danach %d", s, M.seite);
        stimmt("ESP neu");
        if (s == 39 || s == 2 || s == 65) PRUEFE(M.gesendet_n == vorher, "Seite %d: sendet", s);
        PRUEFE(g_gespeichert == 0, "gespeichert");
    }
}

static void test_verlorene_meldung(void)
{
    start("Rückfall-Meldung verloren");
    auf_seite(10);
    druecke(41);
    M.verschlucke = 1;
    warte(66000);
    PRUEFE(M.seite == 2 && !N.ansicht, "Seite %d, Entwurf noch offen", M.seite);
    const int vorher = M.gesendet_n;
    W.z[0][0].an = false;
    warte(10000);
    PRUEFE(M.gesendet_n == vorher && M.seite == 2, "%d Rahmen nach dem Rückfall", M.gesendet_n - vorher);

    start("Meldung der neuen Seite verloren");
    auf_seite(10);
    M.verschlucke = 0;
    taste(34);
    M.verschlucke = 1;
    warte(2500);
    PRUEFE(M.seite == 18, "Seite %d", M.seite);
    druecke(41);
    PRUEFE(M.seite == 18 && M.vp[0x1115] == 111, "danach Seite %d", M.seite);

    start("viele Meldungen auf einmal");
    auf_seite(10);
    for (int i = 0; i < 40; i++) taste(41);
    seite_setzen(65);
    M.gesperrt = true;
    warte(3000);
    PRUEFE(M.seite == 65 && !N.ansicht, "die letzte Meldung ging verloren");
}

static void test_zufall(void)
{
    for (int s = 1; s <= 300; s++) {
        start("Zufall");
        M.z = (unsigned)s * 7919u;
        L.wlan = true;
        for (int d = 0; d < 7; d++) W.z[d][wuerfel(2)].an = wuerfel(2);
        const int verlust = wuerfel(3) * 10;
        for (int i = 0; i < 150; i++) {
            M.verlust_hin = M.verlust_her = verlust;
            switch (wuerfel(30)) {
            case 0: menue(); break;
            case 1:
                seite_setzen((uint8_t)(60 + wuerfel(12)));
                M.gesperrt = true;
                break;
            case 2:
                if (M.gesperrt) {
                    M.gesperrt = false;
                    seite_setzen(2);
                }
                break;
            case 3: W.z[wuerfel(7)][wuerfel(2)] = zeit(wuerfel(2), wuerfel(24), wuerfel(60), wuerfel(24), wuerfel(60)); break;
            case 4: L.wlan = !L.wlan; break;
            case 5: L.hotspot = !L.hotspot; break;
            case 6: L.fehler = (uint8_t)wuerfel(28); break;
            case 7: M.voll_bis = T + wuerfel(800); break;
            case 8: W_voll = !W_voll; break;
            case 9:
                if (!M.gesperrt) seite_setzen(11);      // Sprachwahl, macht das Display selbst
                break;
            default:
                if (!M.gesperrt) taste(!wuerfel(3) ? 111 + wuerfel(31) : wuerfel(4) ? 26 + wuerfel(21) : 100 + wuerfel(3));
                break;
            }
            warte(wuerfel(5) ? wuerfel(400) : wuerfel(7000));
        }
        M.verlust_hin = M.verlust_her = 0;
        warte(3000);
        if (N.seite == M.seite) stimmt("Zufall");
        // Mit der nächsten Meldung ist alles wieder richtig, egal was verloren ging
        melden(RR_ANZ_DA, 0);
        warte(3000);
        PRUEFE(N.seite == M.seite, "Lauf %d: Seite %d, der ESP meint %d", s, M.seite, N.seite);
        stimmt("Zufall, nach DA");
    }
}

// „Anzeigen“: Seiten 31–34
static void anzeigen_oeffnen(int seite)
{
    menue();
    seite_setzen(55);                           // Menüzeile: Das Display wechselt selbst
    warte(700);
    if (seite != 55) {
        seite_setzen((uint8_t)seite);
        warte(700);
    }
    PRUEFE(M.seite == seite, "Seite %d nicht erreicht, steht auf %d", seite, M.seite);
}

static void test_anzeigen(void)
{
    start("Anzeigen: Wege und Werte");
    menue();
    warte(700);
    seite_setzen(55);
    warte(100);
    anzeigen_pruefen("Seite 55, schon mit dem Menü geschrieben");
    static const uint8_t UNTER[3] = {32, 52, 34};
    for (int i = 0; i < 3; i++) {
        seite_setzen(UNTER[i]);
        warte(700);
        anzeigen_pruefen("Unterseite");
        seite_setzen(55);
        warte(700);
    }
    seite_setzen(4);
    warte(700);
    PRUEFE(M.seite == 4 && M.seiten_abgelehnt_n == 0, "55 zurück → %d", M.seite);
    seite_setzen(55);
    L.regel[NANZ_R_NACHT_VON] = 23 * 60 + 47;      // in der App geändert, krumm: abgerundet
    L.regel[NANZ_R_HELL_TAG] = 72;
    warte(700);
    anzeigen_pruefen("aus der App");
    PRUEFE(M.vp[0x3047] == 147 && M.vp[0x3049] == 114 && g_r_n == 0, "%d %d, %d geschrieben", M.vp[0x3047], M.vp[0x3049], g_r_n);

    start("Anzeigen: Nachtzeiten in halben Stunden");
    anzeigen_oeffnen(55);
    static const uint16_t ZEIT[][3] = {{1330, 115, 1320}, {1330, 116, 1350}, {0, 115, 1410}, {1410, 116, 0}, {1320, 116, 1350},
                                       {1320, 115, 1290}, {10, 115, 0}, {1439, 116, 0}};
    for (int regel = 0; regel < 2; regel++)
        for (size_t i = 0; i < sizeof ZEIT / sizeof *ZEIT; i++) {
            L.regel[regel] = ZEIT[i][0];
            warte(700);
            druecke(ZEIT[i][1] + 2 * regel);
            PRUEFE(L.regel[regel] == ZEIT[i][2], "%d Taste %d: %d", ZEIT[i][0], ZEIT[i][1] + 2 * regel, L.regel[regel]);
            PRUEFE(M.vp[0x3047 + regel] == 100 + ZEIT[i][2] / 30, "Display %d", M.vp[0x3047 + regel]);
        }

    start("Anzeigen: Helligkeit");
    static const uint8_t HELL[][3] = {{15, 1, 20}, {20, 1, 30}, {30, 0, 20}, {20, 0, 15}, {10, 0, 5}, {5, 0, 5}, {5, 1, 10},
                                      {25, 1, 30}, {25, 0, 20}, {22, 0, 20}, {95, 1, 100}, {95, 0, 90}, {100, 1, 100}, {100, 0, 90}};
    static const struct { uint8_t minus, regel, seite, unten; } H[] = {
        {119, NANZ_R_HELL_TAG, 32, 5}, {121, NANZ_R_HELL_NACHT, 32, 5}, {123, NANZ_R_HELL_STANDBY, 32, 5},
        {132, NANZ_R_MINI_TAG, 52, 0}, {134, NANZ_R_MINI_NACHT, 52, 0}};
    for (size_t h = 0; h < sizeof H / sizeof *H; h++) {
        anzeigen_oeffnen(H[h].seite);
        for (size_t i = 0; i < sizeof HELL / sizeof *HELL; i++) {
            const int soll = HELL[i][0] == 5 && !HELL[i][1] ? H[h].unten : HELL[i][2];
            L.regel[H[h].regel] = HELL[i][0];
            warte(700);
            druecke(H[h].minus + HELL[i][1]);
            PRUEFE(L.regel[H[h].regel] == soll, "Regel %d, %d %s: %d statt %d", H[h].regel, HELL[i][0], HELL[i][1] ? "plus" : "minus",
                   L.regel[H[h].regel], soll);
            PRUEFE(M.vp[0x3047 + H[h].regel] == 100 + (soll + 2) / 5, "Display %d", M.vp[0x3047 + H[h].regel]);
        }
    }

    start("Anzeigen: letzte Zeit");
    anzeigen_oeffnen(52);
    static const uint8_t HALT[][3] = {{20, 1, 25}, {20, 0, 15}, {0, 0, 0}, {60, 1, 60}, {3, 0, 0}, {7, 1, 10}, {60, 0, 55}};
    for (size_t i = 0; i < sizeof HALT / sizeof *HALT; i++) {
        L.regel[NANZ_R_MINI_HALTEN] = HALT[i][0];
        warte(700);
        druecke(NANZ_T_MINI_HALTEN_MINUS + HALT[i][1]);
        PRUEFE(L.regel[NANZ_R_MINI_HALTEN] == HALT[i][2], "%d: %d statt %d", HALT[i][0], L.regel[NANZ_R_MINI_HALTEN], HALT[i][2]);
    }

    start("Anzeigen: Schalter");
    L.muehle = 1;                               // ohne Mühle gibt es Seite 29 nicht
    static const uint8_t SCHALT[][3] = {{125, NANZ_R_MINI_AN, 52}, {126, NANZ_R_MINI_TIMER, 52}, {127, NANZ_R_MINI_HEIZEN, 52},
                                        {128, NANZ_R_MINI_PUMPE, 52}, {129, NANZ_R_MINI_BEREIT, 52}, {136, NANZ_R_LED_AN, 51},
                                        {140, NANZ_R_LED_AUFHEIZEN, 51}, {141, NANZ_R_LED_FEHLER, 51}, {197, NANZ_R_SHOTS_TASTE, 32}, {200, NANZ_R_EMPFEHLUNG, 29}};
    for (size_t i = 0; i < sizeof SCHALT / sizeof *SCHALT; i++) {
        anzeigen_oeffnen(SCHALT[i][2]);
        const int vorher = L.regel[SCHALT[i][1]];
        druecke(SCHALT[i][0]);
        PRUEFE(L.regel[SCHALT[i][1]] == !vorher && M.vp[REGEL_VP(SCHALT[i][1])] == !vorher, "Taste %d: %d", SCHALT[i][0], L.regel[SCHALT[i][1]]);
        druecke(SCHALT[i][0]);
        PRUEFE(L.regel[SCHALT[i][1]] == vorher, "Taste %d zurück", SCHALT[i][0]);
    }
    // Die Mahlempfehlung gehört zur Mühle: Auf „Großes Display“ gibt es sie nicht mehr, in der App geändert folgt Seite 29
    anzeigen_oeffnen(32);
    druecke(200);
    PRUEFE(L.regel[NANZ_R_EMPFEHLUNG] == 1, "Seite 32 schaltet die Mahlempfehlung: %d", L.regel[NANZ_R_EMPFEHLUNG]);
    anzeigen_oeffnen(29);
    L.regel[NANZ_R_EMPFEHLUNG] = 0;
    warte(700);
    PRUEFE(M.vp[0x305B] == 0 && M.seite == 29, "aus der App: %d auf %d", M.vp[0x305B], M.seite);
    L.regel[NANZ_R_EMPFEHLUNG] = 1;
    anzeigen_oeffnen(51);
    for (int i = 2; i >= 0; i--) {
        druecke(NANZ_T_LED_STANDBY + i);
        PRUEFE(L.regel[NANZ_R_LED_STANDBY] == i + 1 && M.vp[0x3047 + NANZ_R_LED_STANDBY] == i + 1, "Wahl %d: %d", 137 + i, L.regel[NANZ_R_LED_STANDBY]);
    }
    taste(NANZ_T_LED_AN);
    taste(NANZ_T_LED_AN);
    warte(700);
    PRUEFE(!L.regel[NANZ_R_LED_AN], "zweimal im selben Takt: %d", L.regel[NANZ_R_LED_AN]);

    start("Region: °C und °F");
    anzeigen_oeffnen(34);
    PRUEFE(M.vp[0x3058] == 1, "ab Werk °C: %d", M.vp[0x3058]);
    druecke(NANZ_T_EINHEIT_C);
    PRUEFE(g_r_n == 0 && M.vp[0x3058] == 1, "gewählte Zeile noch einmal: %d geschrieben", g_r_n);
    druecke(NANZ_T_EINHEIT_F);
    PRUEFE(g_r_n == 1 && L.regel[NANZ_R_TEMPERATUR] == 2 && M.vp[0x3058] == 2 && M.seite == 34, "°F: %d %d", g_r_n, M.vp[0x3058]);
    druecke(NANZ_T_EINHEIT_F);
    PRUEFE(g_r_n == 1, "°F bleibt, nichts umgeschaltet: %d", g_r_n);
    druecke(NANZ_T_EINHEIT_C);
    PRUEFE(g_r_n == 2 && L.regel[NANZ_R_TEMPERATUR] == 1 && M.vp[0x3058] == 1, "°C: %d %d", g_r_n, M.vp[0x3058]);
    L.regel[NANZ_R_TEMPERATUR] = 2;              // in der App geändert
    warte(700);
    PRUEFE(M.vp[0x3058] == 2, "aus der App: %d", M.vp[0x3058]);

    start("Status-LED: das Display wechselt selbst, der Pfeil auch");
    anzeigen_oeffnen(51);
    anzeigen_pruefen("Status-LED");
    seite_setzen(55);
    warte(700);
    PRUEFE(M.seite == 55, "zurück: %d", M.seite);
    anzeigen_pruefen("zurück auf Anzeigen");

    start("Anzeigen: zurück von der Sprachwahl");
    anzeigen_oeffnen(34);
    seite_setzen(11);
    warte(700);
    PRUEFE(M.seite == 11, "Sprachwahl: %d", M.seite);
    seite_setzen(4);
    warte(700);
    PRUEFE(M.seite == 34, "nach der Sprache: %d", M.seite);
    anzeigen_pruefen("nach der Sprache");
    seite_setzen(4);                            // jetzt will der Benutzer wirklich ins Menü
    warte(700);
    PRUEFE(M.seite == 4, "nur einmal: %d", M.seite);
    static const uint8_t NIE[][3] = {{34, 2, 4}, {34, 4, 4}, {4, 11, 4}, {55, 11, 4}, {32, 11, 4}, {52, 11, 4}, {34, 11, 2}};
    for (size_t i = 0; i < sizeof NIE / sizeof *NIE; i++) {
        start("Anzeigen: kein Rücksprung");
        if (NIE[i][0] == 4) menue();
        else anzeigen_oeffnen(NIE[i][0]);
        for (int j = 1; j < 3; j++) {
            seite_setzen(NIE[i][j]);
            warte(500);
        }
        warte(1000);
        PRUEFE(M.seite == NIE[i][2], "Folge %d %d %d: steht auf %d", NIE[i][0], NIE[i][1], NIE[i][2], M.seite);
    }
    start("Anzeigen: Sprache, Display zwischendurch neu");
    anzeigen_oeffnen(34);
    seite_setzen(11);
    warte(500);
    melden(RR_ANZ_DA, 0);
    warte(500);
    seite_setzen(4);
    warte(1000);
    PRUEFE(M.seite == 4, "nach DA: %d", M.seite);
    start("Anzeigen: Sprache, dann Hauptseite, später Menü");
    anzeigen_oeffnen(34);
    seite_setzen(11);
    warte(500);
    seite_setzen(2);
    warte(500);
    seite_setzen(4);
    warte(1000);
    PRUEFE(M.seite == 4, "nach der Hauptseite: %d", M.seite);
}

// ================================================================== Teil B: Zeitplan ↔ Kalender
#define MO_FR 0x3E                     // Bits 1–5, Montag = Bit 1 (np_plan_t)
#define SA_SO 0xC0
static np_plan_t P[NP_MAX];
static uint8_t P_n;

static np_plan_t *plan(const char *id, const char *name, uint8_t tage, const char *ein, const char *aus)
{
    np_plan_t *p = &P[P_n++];
    memset(p, 0, sizeof *p);
    snprintf(p->id, sizeof p->id, "%s", id);
    snprintf(p->name, sizeof p->name, "%s", name);
    p->tage = tage;
    snprintf(p->zeit, sizeof p->zeit, "%s", ein);
    snprintf(p->aus, sizeof p->aus, "%s", aus);
    strcpy(p->modus, "bereit");
    p->aktiv = true;
    return p;
}

static bool ist_zeit(const nanz_zeit_t *z, bool an, int eh, int em, int ah, int am)
{
    return z->an == an && z->t[0] == eh && z->t[1] == em && z->t[2] == ah && z->t[3] == am;
}

// ------------------------------------------------------------------ Wartung (Seite 35) und geführtes Rückspülen (36)
// Ziffern wie NANZ_K_RECHTS / NANZ_K_LINKS: 1–10 = „0“–„9“, 0 leer
static int zahl_rechts(uint16_t vp, int n)
{
    int v = 0;
    for (int i = n - 1; i >= 0; i--)
        if (M.vp[vp + i]) v = v * 10 + M.vp[vp + i] - 1;
    return M.vp[vp] ? v : -1;
}
static int zahl_links(uint16_t vp, int n)
{
    int v = 0;
    bool da = false;
    for (int i = 0; i < n; i++)
        if (M.vp[vp + i]) v = v * 10 + M.vp[vp + i] - 1, da = true;
    return da ? v : -1;
}

static void wartung_oeffnen(const char *fall)
{
    start(fall);
    L.wartung[0].seit = 23;
    L.wartung[0].intervall = 50;
    L.wartung[1].seit = 190;
    L.wartung[1].intervall = 181;
    L.wartung[1].faellig = true;
    L.wartung[2].seit = -1;
    menue();
    druecke(NANZ_T_WARTUNG);
    PRUEFE(M.seite == 35, "Seite %d", M.seite);
}

static void test_wartung(void)
{
    wartung_oeffnen("Wartung zeigt Stand, Intervall, Fälligkeit");
    PRUEFE(zahl_rechts(0x3100, 3) == 23 && zahl_links(0x3103, 4) == 50 && M.vp[0x3107] == 0 && M.vp[0x3108] == 1, "Zeile 1");
    PRUEFE(zahl_rechts(0x310A, 3) == 190 && zahl_links(0x310D, 4) == 181 && M.vp[0x3112] == 1, "Zeile 2");
    PRUEFE(zahl_rechts(0x3114, 3) == -1 && zahl_links(0x3117, 4) == -1 && M.vp[0x311B] == 0 && M.vp[0x311D] == 1 && M.vp[0x3109] == 2, "Zeile 3 unbekannt und aus");
    L.wartung[0].seit = 12345;
    warte(500);
    PRUEFE(zahl_rechts(0x3100, 3) == 999, "gekappt: %d", zahl_rechts(0x3100, 3));

    wartung_oeffnen("Erledigt mit Rückfrage");
    druecke(NANZ_T_SICHER + 1);                                     // ohne Rückfrage wirkungslos
    PRUEFE(!g_erledigt[1], "Sicher ohne Frage");
    druecke(NANZ_T_ERLEDIGT + 1);
    PRUEFE(M.vp[0x3112] == 2 && M.vp[0x3108] == 1 && M.vp[0x311C] == 1 && !g_erledigt[1], "Frage nur in Zeile 2: %d", M.vp[0x3111]);
    druecke(NANZ_T_SICHER + 0);                                     // falsche Zeile: Frage weg, nichts erledigt
    PRUEFE(!g_erledigt[0] && !g_erledigt[1] && M.vp[0x3112] == 1, "falsche Zeile");
    druecke(NANZ_T_ERLEDIGT + 1);
    druecke(NANZ_T_SICHER + 1);
    PRUEFE(g_erledigt[1] == 1 && M.vp[0x3112] == 1 && zahl_rechts(0x310A, 3) == 0 && M.vp[0x3111] == 0, "erledigt %d", g_erledigt[1]);
    druecke(NANZ_T_ERLEDIGT);
    warte(NANZ_FRAGE_MS);
    PRUEFE(M.vp[0x3108] == 1, "Frage verfällt");
    druecke(NANZ_T_SICHER);
    PRUEFE(!g_erledigt[0], "nach Ablauf");
    druecke(NANZ_T_W_ZURUECK);
    PRUEFE(M.seite == 4, "zurück ins Menü: %d", M.seite);
}

// Hebel hoch, ms lang, Hebel runter: Der Kern zeigt die Bezugsseite, 5 s danach wieder die Hauptseite
static void zug(int ms)
{
    M.gesperrt = true;
    L.bezug = true;
    seite_setzen(3);
    warte(ms);
    L.bezug = false;
    warte(5000);
    M.gesperrt = false;
    seite_setzen(2);
    M.taste_ms = T;
    warte(1000);
}

// Was eine Seite des Rückspülens zeigt: nur Kopien, alle an ihrem festen Ort
typedef struct {
    bool ganz;                      // das Seitenbild von 36 über der ganzen Seite, damit scheint nichts durch
    int text, bild, zahl, knopf;    // Anweisung (nsh_spuel_t) in der richtigen Sprache, ihr Bild, große Zahl 1–10, Taste. −1 = keine, −2 = falsch
    int stand;                      // Durchgänge, −1 = nicht zu sehen
} ansicht_t;
static ansicht_t ansicht(int vp)
{
    ansicht_t a = {false, -1, -1, -1, -1, -1};
    if (M.vp[vp] != NSH_G_KOPIE) {
        if (M.vp[vp] || M.vp[vp + 1]) a.text = -2;
        return a;
    }
    for (int i = 0; i < M.vp[vp + 1]; i++) {
        const uint16_t *p = &M.vp[vp + 2 + 7 * i];
        const int b = p[3] - p[1] + 1, h = p[4] - p[2] + 1;
        if (p[0] == 36) {
            a.ganz = !i && !p[1] && !p[2] && b == 320 && h == 480 && !p[5] && !p[6];
            if (!a.ganz) a.text = -2;
        } else if (p[0] == NSH_SPUEL_ZAHL) {
            a.zahl = a.zahl != -1 || b != NSH_SPUEL_ZAHL_B || h != NSH_SPUEL_ZAHL_H || p[5] != 80 || p[6] != 96
                         ? -2 : 1 + p[1] / NSH_SPUEL_ZAHL_B + 2 * (p[2] / NSH_SPUEL_ZAHL_H);
        } else if (p[0] == NSH_SPUEL_KNOPF) {
            a.knopf = p[6] == 410 && p[2] / NSH_SPUEL_H / 2 == L.shots.sprache ? p[2] / NSH_SPUEL_H % 2 : -2;
        } else if (p[0] >= NSH_SPUEL_TEXT) {
            const int n = 10 * (p[0] - NSH_SPUEL_TEXT) + p[2] / NSH_SPUEL_H;
            a.text = a.text != -1 || n / NSH_SP_N != L.shots.sprache || p[6] != 224 || h != NSH_SPUEL_H ? -2 : n % NSH_SP_N;
        } else if (p[0] == NSH_SPUEL_SEITE + 1 && p[2] == NSH_SPUEL_STAND_AB) {
            a.stand = b == NSH_SPUEL_STAND_B && h == NSH_SPUEL_STAND_H && p[5] == NSH_SPUEL_STAND_X && p[6] == NSH_SPUEL_STAND_Y ? p[1] / NSH_SPUEL_STAND_B : -2;
        } else {
            a.bild = a.bild != -1 || p[6] != 64 || h != NSH_SPUEL_B ? -2 : 3 * (p[0] - NSH_SPUEL_SEITE) + p[2] / NSH_SPUEL_B;
        }
    }
    return a;
}
// Dasselbe für die Seite, die gerade steht: 36 selbst, über der Bezugsseite und über der Hauptseite
static ansicht_t zu_sehen(void)
{
    ansicht_t a = ansicht(M.seite == 36 ? NANZ_VP_SP_BILD : M.seite == 3 ? NSH_VP_WAAGE : NSH_VP_LEISTE);
    if (M.seite == 36) a.ganz = true, a.stand = zahl_links(0x3126, 1) + zahl_links(0x3128, 1);
    if (M.seite == 3)
        for (int i = NSH_VP_WAAGE_TEXT; i < NSH_VP_WAAGE_TEXT + 122; i++) a.ganz = a.ganz && !M.vp[i];       // vom Gewicht darf nichts darüberstehen
    return a;
}
static int g_bild, g_knopf, g_zahl;
static int anweisung36(void)
{
    const ansicht_t a = ansicht(NANZ_VP_SP_BILD);
    g_bild = a.bild, g_knopf = a.knopf, g_zahl = a.zahl;
    return a.text;
}
#define ANWEISUNG() anweisung36()
// Ziel und Glas sind frei wie bei jedem Bezug, und nichts zählt herunter
static bool frei(void) { return !M.vp[NSH_VP_WAAGE] && !M.vp[NSH_VP_WAAGE + 1] && !M.vp[0x3120] && zahl_links(0x3121, 2) == -1; }
// Auf der Hauptseite steht höchstens die Leiste, nie etwas vom Rückspülen
static bool haupt_frei(void) { return !M.vp[NSH_VP_LEISTE] || (M.vp[NSH_VP_LEISTE + 1] == 1 && (M.vp[NSH_VP_LEISTE + 2] == NSH_LEISTE_SEITE || M.vp[NSH_VP_LEISTE + 2] == NSH_GESENKT_SEITE)); }
// Ein Bezug von ms, bei dem ab dem Hebel alles frei sein muss
static void bezug_frei(int ms)
{
    M.gesperrt = true;
    L.bezug = true;
    seite_setzen(3);
    warte(200);
    for (int t = 0; t < ms; t += 100) {
        warte(100);
        PRUEFE(frei(), "%d ms: Tafel %d, Stoppuhr %d", t, M.vp[NSH_VP_WAAGE], M.vp[0x3120]);
    }
    L.bezug = false;
    warte(5000);
    PRUEFE(frei(), "nach dem Bezug: Tafel %d", M.vp[NSH_VP_WAAGE]);
    M.gesperrt = false;
    seite_setzen(2);
    M.taste_ms = T;
    warte(1000);
}
// Ein ganzer Durchgang in Schritten von 50 ms, die Seiten wechseln wie an der Maschine: 36, der Hebel öffnet 3, danach hält die Hauptplatine
// 3 noch 5 s fest, geht kurz auf 2 und lehnt dort den ersten Wechsel ab. Immer steht dieselbe Seite da: eine Anweisung, höchstens eine Zahl,
// und die zählt nur herunter („die zwei Zahlen laufen entgegengesetzt zueinander“)
static void durchgang(int ms, int vorher)
{
    const int gezaehlt = vorher + (ms >= NANZ_ZUG_MIN_MS), danach = gezaehlt == 5 ? NSH_SP_SIEB : gezaehlt == 10 ? NSH_SP_FERTIG : NSH_SP_PAUSE;
    int zahl = 11, seiten = 0;
    M.gesperrt = true;
    L.bezug = true;
    seite_setzen(3);
    for (int t = 0; t < ms + 16000; t += 50) {
        if (t == ms) L.bezug = false, zahl = 11;
        if (t == ms + 5000) {
            seite_setzen(2);
            M.taste_ms = T;
        }
        if (t == ms + 5300) M.gesperrt = false;
        warte(50);
        const ansicht_t a = zu_sehen();
        const int seit = t + 50 - (t < ms ? 0 : ms), rest = seit < 10000 ? 10 - seit / 1000 : 0;
        const int soll = t < ms ? (rest ? NSH_SP_SPUELEN : NSH_SP_RUNTER) : danach != NSH_SP_PAUSE || rest ? danach : NSH_SP_HOCH;
        const bool wechsel = seit % 1000 < 600 && (seit < 1000 || seit >= 10000);     // so lange darf der vorige Schritt noch stehen
        seiten |= M.seite == 3 ? 1 : M.seite == 2 ? 2 : M.seite == 36 ? 4 : 8;
        PRUEFE(a.ganz, "%d ms, Seite %d: etwas anderes scheint durch", t, M.seite);
        PRUEFE(!M.vp[0x3120] && zahl_links(0x3121, 2) == -1, "%d ms: zweite Uhr", t);
        PRUEFE(a.text == soll || wechsel, "%d ms, Seite %d: Anweisung %d statt %d", t, M.seite, a.text, soll);
        PRUEFE((a.zahl > 0) == (a.text == NSH_SP_SPUELEN || a.text == NSH_SP_PAUSE) && a.zahl != -2, "%d ms, Seite %d: Zahl %d bei Anweisung %d", t, M.seite, a.zahl, a.text);
        PRUEFE(a.bild == (a.zahl > 0 ? -1 : a.text), "%d ms, Seite %d: Bild %d bei Anweisung %d", t, M.seite, a.bild, a.text);
        if (a.zahl > 0 && !wechsel) {
            PRUEFE(a.zahl == zahl || a.zahl == zahl - 1 || zahl == 11, "%d ms, Seite %d: von %d auf %d", t, M.seite, zahl, a.zahl);
            PRUEFE(abs(a.zahl - rest) <= 1, "%d ms, Seite %d: Zahl %d statt %d", t, M.seite, a.zahl, rest);
            zahl = a.zahl;
        }
        PRUEFE(a.stand == (t < ms ? vorher : gezaehlt) || seit < 600, "%d ms, Seite %d: Stand %d", t, M.seite, a.stand);
        PRUEFE(M.seite == 36 || a.knopf == -1, "%d ms: Taste auf Seite %d", t, M.seite);
    }
    PRUEFE(seiten == 7 && M.seite == 36, "Seiten %d, am Ende %d", seiten, M.seite);
}

// Seite 36 vor dem Start: die Taste „Start“, 0/5 und noch keine Anweisung. Reinigung ist es erst nach dem Start
static void spuelen_seite(const char *fall)
{
    wartung_oeffnen(fall);
    L.shots.da = L.shots.taste = true;                              // die Anleitung liegt auf Kopien der Waagen-Ansicht und der Leiste
    druecke(NANZ_T_SPUELEN);
    PRUEFE(M.seite == 36 && !g_reinigung, "Seite %d, Kennzeichnung %d", M.seite, g_reinigung);
    PRUEFE(ANWEISUNG() == -1 && g_bild == -1 && g_knopf == 0 && g_zahl == -1 && zahl_links(0x3126, 1) == 0 && zahl_links(0x3128, 1) == 0,
           "vor dem Start: Anweisung %d, Taste %d", ANWEISUNG(), g_knopf);
}

static void spuelen_oeffnen(const char *fall)
{
    spuelen_seite(fall);
    L.spuel_bereit = true;
    druecke(NANZ_T_SP_START);
    warte(300);
    PRUEFE(M.seite == 36 && g_reinigung, "Seite %d, Kennzeichnung %d", M.seite, g_reinigung);
    PRUEFE(ANWEISUNG() == NSH_SP_HOCH && g_bild == NSH_SP_HOCH && g_knopf == -1, "nach Start: %d, Taste %d", ANWEISUNG(), g_knopf);
}

// Hauptplatine ab 1.12: Beim Vorbrühen stehen die Sekunden des Displays auf 0: Darunter zählt die Stoppuhr, bis es losgeht
static void test_vorbruehen_bezug(void)
{
    start("Vorbrühen: Countdown auf der Bezugsseite");
    M.gesperrt = true;
    L.bezug = true;
    L.vorbr_ms = 5000;
    seite_setzen(3);
    warte(1000);
    PRUEFE(M.vp[0x3120] == 2 && zahl_links(0x3121, 2) >= 4 && zahl_links(0x3121, 2) <= 5, "Stoppuhr %d, Rest %d", M.vp[0x3120], zahl_links(0x3121, 2));
    warte(3000);
    PRUEFE(zahl_links(0x3121, 2) >= 1 && zahl_links(0x3121, 2) <= 2, "Rest %d", zahl_links(0x3121, 2));
    L.vorbr_ms = 0;
    warte(1000);
    PRUEFE(!M.vp[0x3120] && zahl_links(0x3121, 2) == -1, "danach weg: %d %d", M.vp[0x3120], zahl_links(0x3121, 2));
    L.vorbr_ms = 5000;                                              // der nächste Bezug beginnt wieder oben
    warte(1000);
    PRUEFE(zahl_links(0x3121, 2) >= 4, "Rest %d", zahl_links(0x3121, 2));
    L.vorbr_ms = 0;
    warte(1000);
}

static void test_spuelen(void)
{
    spuelen_oeffnen("Rückspülen: eine Anweisung, eine Zahl, auf jeder Seite gleich");
    for (int i = 0; i < 10; i++) {
        const ansicht_t a = ansicht(NSH_VP_WAAGE);                  // steht schon bereit, bevor der Hebel die Seite öffnet
        PRUEFE(a.ganz && a.text == NSH_SP_SPUELEN && a.zahl == 10 && a.stand == i, "vorbereitet: %d, %d, Stand %d", a.text, a.zahl, a.stand);
        PRUEFE(haupt_frei(), "Durchgang %d: auf der Hauptseite steht noch das Rückspülen", i);
        durchgang(i == 1 ? 8000 : 11300, i);                        // auch einmal zu früh losgelassen
        if (i == 4) druecke(NANZ_T_SP_START), warte(500);
    }
    PRUEFE(g_erledigt[0] == 1 && !g_reinigung && haupt_frei(), "fertig: %d", g_erledigt[0]);

    spuelen_oeffnen("Rückspülen: Hebel mitten in der Pause wieder hoch");
    zug(10000);
    PRUEFE(ANWEISUNG() == NSH_SP_PAUSE && g_zahl > 1, "Pause: %d", ANWEISUNG());
    M.gesperrt = true;
    seite_setzen(3);                                                // die Seite kommt vor der Meldung, dass die Pumpe läuft
    for (int t = 0; t < 1000; t += 50) {
        if (t == 300) L.bezug = true;
        warte(50);
        PRUEFE(zu_sehen().ganz && zu_sehen().text == NSH_SP_SPUELEN && zu_sehen().zahl >= 9, "%d ms: %d, %d", t, zu_sehen().text, zu_sehen().zahl);
    }
    L.bezug = false;
    M.gesperrt = false;

    spuelen_oeffnen("Rückspülen: die Hauptplatine gibt Seite 36 nicht her");
    M.gesperrt = true;
    L.bezug = true;
    seite_setzen(3);
    warte(10000);
    L.bezug = false;
    warte(5000);
    seite_setzen(2);
    warte(500);
    PRUEFE(zu_sehen().ganz, "Hauptseite nicht zugedeckt");
    warte(NANZ_WUNSCH_MS + 500);
    PRUEFE(M.seite == 2 && haupt_frei(), "Hauptseite bleibt zugedeckt: %d", ansicht(NSH_VP_LEISTE).text);
    M.gesperrt = false;

    spuelen_oeffnen("Rückspülen: zehn Durchgänge");
    zug(10000);
    PRUEFE(M.seite == 36 && ANWEISUNG() == NSH_SP_PAUSE && g_bild == -1 && zahl_links(0x3126, 1) == 1, "nach Zug 1: Seite %d, Anweisung %d, %d",
           M.seite, ANWEISUNG(), zahl_links(0x3126, 1));
    PRUEFE(g_zahl >= 1 && g_zahl <= 5, "Restpause %d", g_zahl);
    druecke(NANZ_T_SP_START);                                       // die Taste ist jetzt nicht zu sehen
    PRUEFE(ANWEISUNG() == NSH_SP_PAUSE && zahl_links(0x3126, 1) == 1, "Tipp in der Pause: %d", ANWEISUNG());
    warte(5000);
    PRUEFE(ANWEISUNG() == NSH_SP_HOCH && g_zahl == -1 && M.vp[0x3120] == 0, "wieder hoch: %d", ANWEISUNG());
    zug(1500);                                                      // Antippen zählt nicht
    PRUEFE(zahl_links(0x3126, 1) == 1 && g_reinigung, "kurzer Zug");
    for (int i = 0; i < 4; i++) zug(10000);
    PRUEFE(zahl_links(0x3126, 1) == 5 && zahl_links(0x3128, 1) == 0 && ANWEISUNG() == NSH_SP_SIEB && g_bild == NSH_SP_SIEB && g_knopf == 1,
           "Sieb ausspülen: %d, Taste %d", ANWEISUNG(), g_knopf);
    zug(10000);                                                     // ohne „Weiter“ zählt noch nichts als klar, ein Shot ist es auch nicht
    PRUEFE(zahl_links(0x3126, 1) == 5 && zahl_links(0x3128, 1) == 0 && ANWEISUNG() == NSH_SP_SIEB && g_reinigung && M.seite == 36,
           "Zug vor „Weiter“: %d", zahl_links(0x3128, 1));
    const int befehle = M.seiten_n;
    warte(100000);                                                  // der Kern fiele nach 60 s zurück: Die Seite hält sich
    PRUEFE(M.seiten_n - befehle >= 2 && M.seiten_n - befehle <= 4, "%d Seitenbefehle in 100 s", M.seiten_n - befehle);
    PRUEFE(M.seite == 36 && g_reinigung, "Seite %d nach 100 s", M.seite);
    druecke(NANZ_T_SP_START);
    PRUEFE(ANWEISUNG() == NSH_SP_HOCH && g_knopf == -1 && zahl_links(0x3128, 1) == 0, "nach „Weiter“: %d", ANWEISUNG());
    for (int i = 0; i < 4; i++) zug(10000);
    PRUEFE(zahl_links(0x3126, 1) == 5 && zahl_links(0x3128, 1) == 4 && !g_erledigt[0], "klar 4");
    zug(10000);
    PRUEFE(g_erledigt[0] == 1 && !g_reinigung && M.seite == 36, "fertig: erledigt %d, Kennzeichnung %d, Seite %d", g_erledigt[0],
           g_reinigung, M.seite);
    PRUEFE(ANWEISUNG() == NSH_SP_FERTIG && g_bild == NSH_SP_FERTIG && g_knopf == -1 && zahl_links(0x3128, 1) == 5 && !M.vp[0x3120], "fertig: %d", ANWEISUNG());
    druecke(NANZ_T_SP_START);
    PRUEFE(ANWEISUNG() == NSH_SP_FERTIG && !g_reinigung, "Tipp nach dem Ende: %d", ANWEISUNG());
    warte(RUHE_MS + 2000);                                          // ohne Taste zurück zur Hauptseite, und dort bleibt es
    PRUEFE(M.seite == 2 && haupt_frei(), "nach fertig: %d", M.seite);
    bezug_frei(27000);                                              // der nächste Shot ist ein Shot
    PRUEFE(!g_reinigung && g_erledigt[0] == 1 && !N.sp && M.seite == 2, "nach fertig bleibt die Hauptseite: %d", M.seite);

    spuelen_oeffnen("Rückspülen: zurück bricht ab");
    zug(10000);
    druecke(NANZ_T_W_ZURUECK);
    PRUEFE(M.seite == 35 && !g_reinigung && !N.sp, "Seite %d, %d", M.seite, g_reinigung);
    bezug_frei(10000);
    PRUEFE(M.seite == 2 && haupt_frei(), "kein Countdown mehr: %d", M.seite);

    spuelen_oeffnen("Rückspülen: abgebrochen und gleich ein Shot");
    druecke(NANZ_T_W_ZURUECK);
    warte(1000);
    PRUEFE(M.seite == 35 && !ansicht(NSH_VP_WAAGE).ganz && haupt_frei(), "Seite %d: Die Bezugsseite wäre noch zugedeckt", M.seite);
    L.bezug = true;
    seite_setzen(3);
    PRUEFE(!zu_sehen().ganz, "der Shot beginnt unter der Anleitung");
    bezug_frei(27000);
    PRUEFE(!g_reinigung && M.seite == 2, "Kennzeichnung %d, Seite %d", g_reinigung, M.seite);

    spuelen_oeffnen("Rückspülen: neuer Bezug gleich nach „Fertig“");
    for (int i = 0; i < 10; i++) {
        if (i == 5) druecke(NANZ_T_SP_START);
        zug(10000);
    }
    PRUEFE(ANWEISUNG() == NSH_SP_FERTIG && T - N.sp_ende_ms < 9000, "fertig: %d", ANWEISUNG());
    bezug_frei(8000);
    PRUEFE(!N.sp && !g_reinigung, "gehört nicht mehr dazu");

    spuelen_seite("Rückspülen: ohne Speicher für Shots zählt die kleine Stoppuhr");
    L.shots.da = false;
    L.spuel_bereit = true;
    druecke(NANZ_T_SP_START);
    M.gesperrt = true;
    L.bezug = true;
    seite_setzen(3);
    warte(3000);
    PRUEFE(M.vp[0x3120] == 2 && zahl_links(0x3121, 2) >= 6 && zahl_links(0x3121, 2) <= 8 && !M.vp[NSH_VP_WAAGE], "Rest %d", zahl_links(0x3121, 2));
    warte(8000);
    PRUEFE(M.vp[0x3120] == 2 && zahl_links(0x3121, 2) == 0, "bei 0: %d", zahl_links(0x3121, 2));
    L.bezug = false;
    M.gesperrt = false;
    seite_setzen(2);
    warte(1000);
    L.shots.da = true;

    spuelen_oeffnen("Rückspülen: langer Bezug ist ein Shot");
    M.gesperrt = true;
    L.bezug = true;
    seite_setzen(3);
    warte(NANZ_ZUG_MAX_MS + 1000);
    PRUEFE(!g_reinigung && !N.sp && !M.vp[0x3120] && frei(), "Ende nach %d ms", NANZ_ZUG_MAX_MS);
    L.bezug = false;
    M.gesperrt = false;
    seite_setzen(2);
    warte(2000);
    PRUEFE(M.seite == 2 && haupt_frei(), "kein Zurückholen nach dem Shot: %d", M.seite);

    spuelen_seite("Rückspülen: ohne Start ist der Hebel ein Bezug");
    bezug_frei(27000);
    PRUEFE(!g_reinigung && !N.sp && M.seite == 2, "Kennzeichnung %d, Seite %d", g_reinigung, M.seite);
    spuelen_seite("Rückspülen: ohne Start führt die Ruhe zurück");
    warte(RUHE_MS + 1000);
    PRUEFE(M.seite == 2 && !g_reinigung, "Seite %d", M.seite);

    spuelen_seite("Rückspülen: „Hebel hoch“ erst, wenn das Vorbrühen aus ist");
    druecke(NANZ_T_SP_START);
    warte(1000);
    PRUEFE(g_reinigung && ANWEISUNG() == -1 && g_knopf == -1, "wartet: Anweisung %d, Taste %d", ANWEISUNG(), g_knopf);
    druecke(NANZ_T_SP_START);                                       // noch ein Tipp stört nicht
    PRUEFE(g_reinigung && ANWEISUNG() == -1, "zweiter Tipp: %d", ANWEISUNG());
    L.spuel_bereit = true;
    warte(400);
    PRUEFE(ANWEISUNG() == NSH_SP_HOCH, "bereit: %d", ANWEISUNG());

    spuelen_seite("Rückspülen: Hebel, bevor das Vorbrühen aus ist");
    druecke(NANZ_T_SP_START);
    zug(10000);
    PRUEFE(g_reinigung && zahl_links(0x3126, 1) == 1 && M.seite == 36, "zählt trotzdem: %d", zahl_links(0x3126, 1));

    for (int spr = 0; spr < 5; spr++) {
        spuelen_seite("Rückspülen: jede Sprache");
        L.shots.sprache = (uint8_t)spr;
        warte(500);
        PRUEFE(ANWEISUNG() == -1 && g_knopf == 0, "Sprache %d: Taste %d", spr, g_knopf);
        L.spuel_bereit = true;
        druecke(NANZ_T_SP_START);
        warte(300);
        PRUEFE(ANWEISUNG() == NSH_SP_HOCH, "Sprache %d: %d", spr, ANWEISUNG());
    }

    wartung_oeffnen("Rückspülen: Seite 36 kommt nicht");
    M.gesperrt = true;                                              // der Kern lehnt den Wechsel ab
    druecke(NANZ_T_SPUELEN);
    warte(10000);
    PRUEFE(M.seite == 35 && !g_reinigung && !N.sp, "Seite %d, Kennzeichnung %d", M.seite, g_reinigung);

    spuelen_oeffnen("Rückspülen: ein normaler Shot ist kein Durchgang");
    zug(27000);
    PRUEFE(!g_reinigung && !N.sp && M.seite == 2, "27 s: Kennzeichnung %d, Seite %d", g_reinigung, M.seite);

    spuelen_oeffnen("Rückspülen: ohne Hebel endet es");
    warte(NANZ_RUHE_MS - 5000);
    PRUEFE(g_reinigung && M.seite == 36, "noch an: Seite %d", M.seite);
    warte(10000);
    PRUEFE(!g_reinigung && !N.sp && ANWEISUNG() == -1 && g_knopf == 0, "aus, wieder „Start“: %d", g_knopf);
    warte(RUHE_MS + 1000);
    PRUEFE(M.seite == 2, "der Kern holt die Seite zurück: %d", M.seite);

    static const uint8_t FREMD[] = {1, 4, 61};
    for (size_t i = 0; i < sizeof FREMD; i++) {
        spuelen_oeffnen("Rückspülen: fremde Seite bricht ab");
        seite_setzen(FREMD[i]);
        warte(500);
        PRUEFE(!g_reinigung && !N.sp, "Seite %d", FREMD[i]);
    }
    spuelen_oeffnen("Rückspülen: Display weg bricht ab");
    L.display = false;
    warte(500);
    PRUEFE(!g_reinigung && !N.sp, "ohne Display");

    start("Bezug ohne Anleitung schreibt nichts");
    const int vorher = M.schreiben_n;
    zug(27000);
    PRUEFE(M.schreiben_n == vorher && !g_reinigung, "%d Rahmen", M.schreiben_n - vorher);
}

static void plaene_gueltig(void)
{
    for (int i = 0; i < P_n; i++) {
        PRUEFE(P[i].tage && !(P[i].tage & 1), "Plan %s ohne Tag", P[i].id);
        PRUEFE(P[i].id[0] && P[i].name[0], "Plan %d ohne ID oder Name", i);
        for (int j = 0; j < i; j++) PRUEFE(strcmp(P[i].id, P[j].id) != 0, "ID %s doppelt", P[i].id);
    }
}

static void test_plaene(void)
{
    nanz_woche_t w;
    g_fall = "Zeitplan lesen";
    P_n = 0;
    nanz_woche_aus_plaenen(P, 0, &w);
    for (int d = 0; d < 7; d++)
        PRUEFE(ist_zeit(&w.z[d][0], false, 8, 0, 10, 0) && ist_zeit(&w.z[d][1], false, 14, 0, 16, 0), "Vorgabe Tag %d", d + 1);
    plan("p1", "Arbeit", MO_FR, "06:45", "08:30");
    plan("p2", "Abends", 0xFE, "18:00", "21:15")->aktiv = false;
    plan("p3", "Nur aus", 0xFE, "23:00", "");
    strcpy(P[2].modus, "aus");
    plan("p4", "Ohne Ende", 0xFE, "05:00", "");
    nanz_woche_aus_plaenen(P, P_n, &w);
    PRUEFE(ist_zeit(&w.z[0][0], true, 6, 45, 8, 30) && ist_zeit(&w.z[0][1], false, 18, 0, 21, 15), "Montag");
    PRUEFE(ist_zeit(&w.z[6][0], false, 18, 0, 21, 15) && ist_zeit(&w.z[6][1], false, 14, 0, 16, 0), "Sonntag");
    np_plan_t alt[NP_MAX];
    memcpy(alt, P, sizeof alt);
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w) && P_n == 4 && memcmp(alt, P, sizeof alt) == 0, "ohne Änderung verändert");

    g_fall = "ein Tag aus einem Plan für fünf";
    w.z[0][0].t[0] = 7;
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w), "nicht gespeichert");
    plaene_gueltig();
    nanz_woche_t v;
    nanz_woche_aus_plaenen(P, P_n, &v);
    PRUEFE(P_n == 5 && ist_zeit(&v.z[0][0], true, 7, 45, 8, 30) && ist_zeit(&v.z[1][0], true, 6, 45, 8, 30), "%d Pläne", P_n);
    PRUEFE(ist_zeit(&v.z[0][1], false, 18, 0, 21, 15), "Uhrzeit 2 mitgerissen");
    int a = -1;
    for (int i = 0; i < P_n; i++)
        if (strcmp(P[i].id, "p1") == 0) a = i;
    PRUEFE(a >= 0 && P[a].tage == (MO_FR & ~2), "Montag noch im alten Plan");
    for (int i = 0; i < P_n; i++)
        if (P[i].tage == 2) PRUEFE(strcmp(P[i].name, "Arbeit") == 0 && strncmp(P[i].id, "u1-", 3) == 0, "Name „%s“, ID %s", P[i].name, P[i].id);
    // zurückgestellt: Montag kommt wieder in den alten Plan, der eigene verschwindet
    v.z[0][0].t[0] = 6;
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &v) && P_n == 4, "%d Pläne", P_n);
    PRUEFE(P[0].tage == MO_FR, "Montag nicht zurück");

    g_fall = "Plan nur für diesen Tag";
    P_n = 0;
    plan("w7", "Sonntag", 0x80, "09:00", "12:00")->bereit_um = true;
    strcpy(P[0].modus, "abgesenkt");
    nanz_woche_aus_plaenen(P, P_n, &w);
    w.z[6][0].t[3] = 30;
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w) && P_n == 1 && strcmp(P[0].id, "w7") == 0 && strcmp(P[0].aus, "12:30") == 0 &&
               P[0].bereit_um && strcmp(P[0].modus, "abgesenkt") == 0 && strcmp(P[0].name, "Sonntag") == 0,
           "nicht an Ort und Stelle geändert");
    w.z[6][0].an = false;
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w) && P_n == 1 && !P[0].aktiv && strcmp(P[0].zeit, "09:00") == 0, "Ausschalten vergisst die Zeiten");

    g_fall = "nur Uhrzeit 2";
    P_n = 0;
    nanz_woche_aus_plaenen(P, 0, &w);
    w.z[3][1].an = true;
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w) && P_n == 1 && strncmp(P[0].id, "u2-", 3) == 0 && P[0].tage == 1 << 4 && P[0].aktiv &&
               !P[0].bereit_um && strcmp(P[0].modus, "bereit") == 0,
           "Plan falsch");
    nanz_woche_aus_plaenen(P, P_n, &v);
    PRUEFE(v.z[3][1].an && !v.z[3][0].an, "Uhrzeit 2 wird zu Uhrzeit 1");
    v.z[3][0].an = true;
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &v) && P_n == 2, "Uhrzeit 1 dazu");
    nanz_woche_aus_plaenen(P, P_n, &w);
    PRUEFE(ist_zeit(&w.z[3][0], true, 8, 0, 10, 0) && ist_zeit(&w.z[3][1], true, 14, 0, 16, 0), "vertauscht");

    g_fall = "Kopieren auf alle Tage";
    P_n = 0;
    plan("p1", "Früh", 0x02, "06:00", "07:00")->bereit_um = true;
    plan("p2", "Anders", 0x0C, "10:00", "11:00");
    plan("p3", "Schluss", 0xFE, "23:00", "");
    strcpy(P[2].modus, "aus");
    nanz_woche_aus_plaenen(P, P_n, &w);
    for (int d = 1; d < 7; d++) memcpy(w.z[d], w.z[0], sizeof w.z[0]);
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w) && P_n == 2 && P[0].tage == 0xFE && strcmp(P[0].id, "p1") == 0 && P[0].bereit_um &&
               strcmp(P[1].id, "p3") == 0,
           "%d Pläne, Tage %02X", P_n, P[0].tage);

    g_fall = "Liste voll";
    P_n = 0;
    for (int i = 0; i < NP_MAX; i++) {
        char id[8], ein[6];
        snprintf(id, sizeof id, "p%d", i + 1);
        snprintf(ein, sizeof ein, "%02d:00", i);
        plan(id, "voll", i < 2 ? 0xFE : 0x02, ein, i < 2 ? "20:00" : "");
        if (i >= 2) strcpy(P[i].modus, "aus");
    }
    memcpy(alt, P, sizeof alt);
    nanz_woche_aus_plaenen(P, P_n, &w);
    w.z[2][0].t[1] = 30;
    PRUEFE(!nanz_plaene_aus_woche(P, &P_n, &w) && P_n == NP_MAX && memcmp(alt, P, sizeof alt) == 0, "angefangen und liegen gelassen");
    nanz_woche_aus_plaenen(P, P_n, &w);
    w.z[2][0].an = false;   // Ausschalten muss immer gehen
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w) && P_n == NP_MAX && P[0].tage == (0xFE & ~8), "Ausschalten scheitert an der vollen Liste");

    g_fall = "drei Pläne an einem Tag";
    P_n = 0;
    plan("a", "A", 2, "01:00", "02:00")->aktiv = false;
    plan("b", "B", 2, "03:00", "04:00");
    plan("c", "C", 2, "05:00", "06:00");
    nanz_woche_aus_plaenen(P, P_n, &w);
    PRUEFE(w.z[0][0].t[0] == 3 && w.z[0][1].t[0] == 5, "eingeschaltete gehen vor");
    w.z[0][1].t[0] = 4;
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w) && P_n == 3 && strcmp(P[2].zeit, "04:00") == 0 && !P[0].aktiv, "der dritte wurde verändert");
}

// Zufällige Pläne, zufällige Änderungen: Danach steht am Display genau das Gewollte, und Pläne, die es nicht zeigt, sind unberührt
static void test_plaene_zufall(void)
{
    g_fall = "Zeitplan, Zufall";
    M.z = 4711;
    int voll = 0, geschrieben = 0;
    for (int lauf = 0; lauf < 20000; lauf++) {
        P_n = 0;
        int je_tag[8] = {0};
        for (int i = 0, n = wuerfel(NP_MAX + 1); i < n; i++) {
            static const char *const vor[3] = {"p", "u1-", "u2-"};
            char id[16], ein[6], aus[6];
            snprintf(id, sizeof id, "%s%d", vor[wuerfel(3)], i + 1);
            snprintf(ein, sizeof ein, "%02d:%02d", wuerfel(24), wuerfel(2) * 30);
            snprintf(aus, sizeof aus, "%02d:%02d", wuerfel(24), wuerfel(2) * 30);
            uint8_t tage = (uint8_t)(2 * (1 + wuerfel(127)));
            const bool fremd = wuerfel(3) == 0;
            if (!fremd)
                for (int d = 1; d <= 7; d++) {   // höchstens zwei am Display je Tag, sonst wäre „genau das Gewollte“ nicht zu fordern
                    if (tage & (1 << d) && je_tag[d] >= 2) tage &= (uint8_t)~(1 << d);
                    if (tage & (1 << d)) je_tag[d]++;
                }
            if (!tage) continue;
            np_plan_t *p = plan(id, fremd ? "fremd" : "Plan", tage, ein, fremd ? "" : aus);
            p->bereit_um = wuerfel(2);
            p->aktiv = wuerfel(3) != 0;
            if (fremd && wuerfel(2)) strcpy(p->modus, "aus");
            if (!fremd && wuerfel(3) == 0) strcpy(p->modus, "abgesenkt");
        }
        np_plan_t alt[NP_MAX];
        memcpy(alt, P, sizeof alt);
        const uint8_t alt_n = P_n;
        nanz_woche_t w, v;
        nanz_woche_aus_plaenen(P, P_n, &w);
        for (int i = 1 + wuerfel(4); i > 0; i--) {
            const int d = wuerfel(7), s = wuerfel(2);
            if (wuerfel(4) == 0) {
                for (int z = 0; z < 7; z++) memcpy(w.z[z], w.z[d], sizeof w.z[d]);
            } else if (wuerfel(2)) {
                w.z[d][s].an = !w.z[d][s].an;
            } else {
                w.z[d][s].t[wuerfel(4)] = (uint8_t)wuerfel(24);
            }
        }
        bool aus_dabei = false;
        for (int d = 0; d < 7; d++) aus_dabei |= !w.z[d][0].an || !w.z[d][1].an;
        if (!nanz_plaene_aus_woche(P, &P_n, &w)) {
            voll++;
            PRUEFE(P_n == alt_n && memcmp(alt, P, sizeof alt) == 0, "Lauf %d: nach dem Scheitern verändert", lauf);
            continue;
        }
        geschrieben++;
        plaene_gueltig();
        nanz_woche_aus_plaenen(P, P_n, &v);
        // Bei voller Liste darf eine ausgeschaltete Uhrzeit ihre Zeiten vergessen
        if (P_n < NP_MAX || !aus_dabei)
            for (int d = 0; d < 7; d++)
                for (int s = 0; s < 2; s++) PRUEFE(nanz_zeit_gleich(&w.z[d][s], &v.z[d][s]), "Lauf %d: Tag %d Uhrzeit %d", lauf, d + 1, s + 1);
        int f1 = 0, f2 = 0;
        for (int i = 0; i < alt_n; i++) f1 += strcmp(alt[i].name, "fremd") == 0;
        for (int i = 0; i < P_n; i++) {
            if (strcmp(P[i].name, "fremd") != 0) continue;
            f2++;
            bool gleich = false;
            for (int j = 0; j < alt_n; j++) gleich |= memcmp(&P[i], &alt[j], sizeof P[i]) == 0;
            PRUEFE(gleich, "Lauf %d: fremder Plan %s verändert", lauf, P[i].id);
        }
        PRUEFE(f1 == f2, "Lauf %d: %d statt %d fremde Pläne", lauf, f2, f1);
    }
    printf("  %d zufällige Zeitpläne geändert, %d an der vollen Liste gescheitert\n", geschrieben, voll);
}

// ================================================================== Teil C: Anbindung an Kern und n_regel
static n_regel_t R;
static n_kern_t *K;
static nanz_kern_t *A;
static rr_empfang_t g_emp;
static char *g_vertrag, *g_json;       // protokoll.json, zuletzt gespeicherte Einstellungen
static rr_status_t g_st;
static int32_t g_einst[RR_E_ANZAHL];
static uint8_t g_geraet;
static bool g_stumm;                   // die Platine sendet und hört nichts
static int64_t g_wand;
static struct {
    int anz_schreiben, seite, kalender, kalender_arg;   // was zum Mainboard ging
    int licht;
    int32_t licht_arg;
    int schoner;
    int32_t schoner_arg;
    int stopp, standby;
} c;
static uint16_t g_fw = 0x0100;         // meldet das Mainboard in HALLO_ANTWORT
static n_system_info_t g_si;

static void c_vom_stm(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    n_regel_rein(&R, b, rr_rahmen_bauen(typ, folge, nutz, n, b), T);
}

static bool g_vorbr_alt, g_vorbr_nein, g_vorbr_stumm, g_vorbr_ungelesen;
static int g_antwort_weg;              // so viele Antworten auf Vorbrühwerte gehen verloren, der Wert ist aber übernommen
static int g_vorbr_spaet_ms, g_vorbr_auftraege;
static void c_stm(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t nn)
{
    uint8_t b[RR_NUTZ_MAX];
    const rr_antwort_t ok = {typ, folge, RR_OK};
    if (g_stumm) return;
    if (typ == RR_HALLO) {
        const rr_hallo_antwort_t h = {.fw_version = g_fw, .bild_crc = 1, .reset_ursache = 1, .einst_version = 1,
                                      .protokoll = RR_VERSION, .geraet = g_geraet};
        c_vom_stm(RR_ANTWORT, folge, b, rr_pack_antwort(&ok, b));
        c_vom_stm(RR_HALLO_ANTWORT, 0, b, rr_pack_hallo_antwort(&h, b));
    } else if (typ == RR_EINST_LESEN || typ == RR_EINST_SCHREIBEN) {
        uint16_t k = 0;
        int32_t w = 0;
        const bool schreiben = typ == RR_EINST_SCHREIBEN;
        if (!schreiben) rr_unpack_einst_lesen(nutz, nn, &k);
        else rr_unpack_einst_schreiben(nutz, nn, &k, &w);
        const bool vorbr = k >= RR_E_VORBRUEHEN_AN && k <= RR_E_VORBRUEHEN_PAUSE;
        if (vorbr && (schreiben ? g_vorbr_stumm : g_vorbr_ungelesen)) return;
        if (schreiben) g_vorbr_auftraege += vorbr;
        const bool nein = schreiben && vorbr && g_vorbr_nein;
        if (schreiben && !nein) g_einst[k] = w;
        const rr_einst_info_t *i = rr_einst_info(k);
        const bool alt = vorbr && g_vorbr_alt;          // Hauptplatine vor 1.11: min == max == 0
        if (schreiben && vorbr && !nein && g_antwort_weg && g_antwort_weg--) return;
        const rr_einst_wert_t a = {k, g_einst[k], alt ? 0 : i->min, alt ? 0 : i->max, nein ? RR_GRENZE : RR_OK};
        if (schreiben && vorbr && g_vorbr_spaet_ms) leitung(false, RR_EINST, b, rr_pack_einst_wert(&a, b), g_vorbr_spaet_ms);
        else c_vom_stm(RR_EINST, folge, b, rr_pack_einst_wert(&a, b));
    } else if (typ == RR_BEFEHL || typ == RR_ANZ_SCHREIBEN) {
        rahmen_t r = {.hin = true, .typ = typ, .n = nn};
        memcpy(r.nutz, nutz, nn);
        if (typ == RR_BEFEHL) {
            uint8_t befehl;
            int32_t arg;
            rr_unpack_befehl(nutz, nn, &befehl, &arg);
            if (befehl == RR_B_ANZEIGE_SEITE) c.seite++;
            if (befehl == RR_B_BEZUG_STOP) c.stopp++;
            if (befehl == RR_B_STANDBY) c.standby++;
            if (befehl == RR_B_ANZEIGE_KALENDER) c.kalender++, c.kalender_arg = arg;
            if (befehl == RR_B_ANZEIGE_LICHT) {
                c.licht++, c.licht_arg = arg;
                PRUEFE(N_LED_FREI || (arg >> 16 & 255) == RR_LED_AUS, "LED %d, obwohl sie gesperrt ist", (int)(arg >> 16));
            }
            if (befehl == RR_B_ANZEIGE_SCHONER) c.schoner++, c.schoner_arg = arg;
            c_vom_stm(RR_ANTWORT, folge, b, rr_pack_antwort(&ok, b));
        } else c.anz_schreiben++;
        mainboard(&r);
    }
}

static void c_senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    for (size_t i = 0; i < n; i++)
        if (rr_empfang_byte(&g_emp, d[i])) {
            uint8_t nutz[RR_NUTZ_MAX];
            const uint8_t typ = g_emp.typ, folge = g_emp.folge;
            const size_t nn = g_emp.nutz_n;
            memcpy(nutz, g_emp.nutz, nn);
            c_stm(typ, folge, nutz, nn);
        }
}

static void c_status(void)
{
    rr_status_t s = g_st;
    s.laufzeit_ms = (uint32_t)T;
    s.flags |= RR_FL_VERBINDUNG | RR_FL_KENNLINIE | RR_FL_SELBSTTEST_OK;
    if (M.da) s.flags |= RR_FL_ANZEIGE;
    uint8_t n[RR_NUTZ_MAX];
    c_vom_stm(RR_STATUS, 0, n, rr_pack_status(&s, n));
}

// Vorbrühen beim Rückspülen: Nach außen gilt immer der Wunsch. Jeder andere Stand aus Flash und Hauptplatine wird aufgehoben, der Test
// startet danach von jedem neu
static int g_wunsch = -1;              // −1 = nicht prüfen
static int64_t g_wunsch_ms;
static struct { char *json; int an, wunsch; bool eben; } g_flash[64];
static int g_flash_n;
static bool g_mitschnitt;
static void vb_blick(void)
{
    if (g_wunsch < 0) return;
    const nrg_einst_t *e = n_regel_einst(&R, RR_E_VORBRUEHEN_AN);
    if (e) PRUEFE(e->wert == g_wunsch, "nach außen %d statt %d", (int)e->wert, g_wunsch);
    if (!g_mitschnitt || !g_json) return;
    const int an = g_einst[RR_E_VORBRUEHEN_AN];
    for (int i = 0; i < g_flash_n; i++)
        if (g_flash[i].an == an && g_flash[i].wunsch == g_wunsch && !strcmp(g_flash[i].json, g_json)) return;
    if (g_flash_n == 64) return;
    g_flash[g_flash_n].json = strdup(g_json), g_flash[g_flash_n].an = an, g_flash[g_flash_n].wunsch = g_wunsch;
    g_flash[g_flash_n++].eben = T - g_wunsch_ms <= 200;      // gerade erst geändert, noch nicht gespeichert
}

static bool g_ohne_kern;   // der Kern rechnet nicht weiter: Die Phase bleibt, wie der Test sie setzt
static void c_warte(int ms)
{
    for (const int64_t bis = T + ms; T < bis;) {
        T++;
        g_wand++;
        for (int i = 0; i < M.q_n;) {
            if (M.q[i].an_ms > T) {
                i++;
                continue;
            }
            const rahmen_t r = M.q[i];
            memmove(&M.q[i], &M.q[i + 1], sizeof(rahmen_t) * (size_t)(M.q_n - i - 1));
            M.q_n--;
            if (!r.hin) c_vom_stm(r.typ, 0, r.nutz, r.n);
        }
        mainboard_takt();
        if (M.seite != 2 && T - M.taste_ms >= RUHE_MS) seite_setzen(2);
        if (T % 100 == 0 && !g_stumm) c_status();
        if (T % 10 == 0) {
            n_regel_schritt(&R, T);
            nanz_kern_takt(A, T);
        }
        if (T % 200 == 0 && !g_ohne_kern) n_kern_schritt(K, g_wand);
        vb_blick();
    }
}

static void c_druecke(int code)
{
    taste(code);
    c_warte(900);
}
static void c_menue(void)
{
    M.taste_ms = T;
    seite_setzen(4);
    c_warte(500);
}

static bool g_flash_kaputt;
static int g_gespeichert;
static void c_speichern(void *ctx, const char *json)
{
    (void)ctx;
    if (g_flash_kaputt) {
        npl_speicher_melden(K, true);
        return;
    }
    if (K && K->einst_fehler_ms != N_KEINE) npl_speicher_melden(K, false);
    g_gespeichert++;
    free(g_json);
    g_json = strdup(json);
}
static void c_system(void *ctx, n_system_info_t *i)
{
    (void)ctx;
    *i = g_si;
}

static bool c_wlan_schluessel(void *ctx, char *puffer, size_t n)
{
    (void)ctx;
    return snprintf(puffer, n, "7F3A09C2D4E1") == 12;
}

static int g_c_koppeln;
static int c_koppeln(void *ctx)
{
    (void)ctx;
    g_c_koppeln++;
    return 900;
}

static bool g_platine_bleibt;          // die Hauptplatine behält ihre Einstellungen über den Neustart des ESP
static uint8_t g_start_zustand = RR_Z_BEREIT;                      // darin steht die Hauptplatine, wenn der ESP startet
static void c_start(const char *fall, uint8_t geraet, const char *einstellungen)
{
    g_fall = fall;
    nanz_kern_frei(A);
    if (K) n_kern_frei(K);
    K = NULL;
    memset(&M, 0, sizeof M);
    memset(&c, 0, sizeof c);
    g_stumm = false;
    M.seite = 2;
    M.da = M.lebt = true;
    M.z = 1;
    T += 100000;
    M.taste_ms = T;
    g_wand = 1796805720000LL;
    g_geraet = geraet;
    memset(&g_st, 0, sizeof g_st);
    g_st.zustand = g_start_zustand;
    g_st.t_kaffee = 9250;
    g_st.t_dampf = 12150;
    for (int i = 0; i < RR_E_ANZAHL && !g_platine_bleibt; i++) g_einst[i] = rr_einst_info((uint16_t)i)->werk;
    memset(&g_si, 0, sizeof g_si);
    g_si.ntp_ok = true;
    g_si.fw = "n-0.1.0";
    n_regel_init(&R, c_senden, NULL, 0x0100, 10);
    rr_empfang_init(&g_emp);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = n_kern_regel_sendeweg(&R);
    pf.system_info = c_system;
    pf.matter_kopplung_starten = c_koppeln;
    pf.wlan_schluessel = c_wlan_schluessel;
    pf.einstellungen_speichern = c_speichern;
    char f[200] = "";
    K = n_kern_neu(g_vertrag, strlen(g_vertrag), "3", &pf, g_wand, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        exit(2);
    }
    if (einstellungen) n_kern_einstellungen_laden(K, einstellungen);
    n_kern_regel_anbinden(K, &R);
    A = nanz_kern_neu(K, &R);
    c_warte(4000);
    melden(RR_ANZ_DA, 0);
    c_warte(500);
}

static int c_rest(const char *methode, const char *pfad, const char *koerper, char *aus, size_t max)
{
    n_json_t j;
    nj_init(&j, 1024);
    const int s = n_kern_api(K, methode, pfad, NULL, koerper, koerper ? strlen(koerper) : 0, "web", &j);
    snprintf(aus, max, "%s", j.p ? j.p : "");
    nj_frei(&j);
    return s;
}

static char g_t[16384];
#define PLAENE_EIN "{\"plaene\":[{\"tage\":[1],\"art\":\"ein_um\",\"zeit\":\"06:45\",\"aus\":\"08:30\",\"name\":\"Arbeit\"}]}"

static bool im_journal(const char *text)
{
    PRUEFE(c_rest("GET", "/api/v1/journal", NULL, g_t, sizeof g_t) == 200, "GET /journal");
    return strstr(g_t, text) != NULL;
}

static void kern_kalender(void)
{
    c_start("Kalender am Kern", RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(c_rest("PUT", "/api/v1/plaene", PLAENE_EIN, g_t, sizeof g_t) == 200, "PUT /plaene: %s", g_t);
    c_menue();
    taste(26);                       // was das Menü im Voraus schreibt, hält die Seite nicht auf
    c_warte(300);
    PRUEFE(M.seite == 10, "Kalender nach 0,3 s: Seite %d", M.seite);
    c_warte(600);
    PRUEFE(M.seite == 10 && M.vp[0x1113] == 106 && M.vp[0x1114] == 145 && M.vp[0x1115] == 108, "Seite %d, Ein %d:%d", M.seite,
           M.vp[0x1113] - 100, M.vp[0x1114] - 100);
    c_druecke(41);
    PRUEFE(M.vp[0x1113] == 107, "plus: %d", M.vp[0x1113] - 100);
    PRUEFE(!strcmp(K->plan[0].zeit, "06:45"), "schon vor „zurück“ gespeichert");
    free(g_json);
    g_json = NULL;
    c_druecke(43);
    PRUEFE(M.seite == 4 && K->n_plaene == 1 && !strcmp(K->plan[0].zeit, "07:45") && !strcmp(K->plan[0].name, "Arbeit"),
           "Seite %d, %d Pläne, %s", M.seite, K->n_plaene, K->plan[0].zeit);
    PRUEFE(c_rest("GET", "/api/v1/plaene", NULL, g_t, sizeof g_t) == 200 && strstr(g_t, "07:45"), "GET /plaene: %s", g_t);
    PRUEFE(im_journal("Pläne am Display gespeichert (1)"), "Journal: %s", g_t);
    PRUEFE(g_json != NULL, "nicht gespeichert");
    char *gemerkt = g_json ? strdup(g_json) : NULL;
    c_start("Kalender nach Neustart", RR_G_ORIGINALPLATINE, gemerkt);
    PRUEFE(K->n_plaene == 1 && !strcmp(K->plan[0].zeit, "07:45") && !strcmp(K->plan[0].aus, "08:30"), "nach dem Laden %d Pläne", K->n_plaene);
    free(gemerkt);

    // Volle Liste: Plan für alle Tage, der Rest ohne Aus-Zeit. Montag ändern bräuchte einen neuen Plan
    c_start("volle Liste", RR_G_ORIGINALPLATINE, NULL);
    char b[4000] = "{\"plaene\":[{\"tage\":[1,2,3,4,5,6,7],\"art\":\"ein_um\",\"zeit\":\"06:00\",\"aus\":\"08:00\"}";
    for (int i = 1; i < NP_MAX; i++)
        snprintf(b + strlen(b), sizeof b - strlen(b), ",{\"tage\":[1],\"art\":\"ein_um\",\"zeit\":\"2%d:00\"}", i % 4);
    strcat(b, "]}");
    PRUEFE(c_rest("PUT", "/api/v1/plaene", b, g_t, sizeof g_t) == 200 && K->n_plaene == NP_MAX, "PUT: %s", g_t);
    c_menue();
    c_druecke(26);
    c_druecke(41);
    c_druecke(43);
    PRUEFE(K->n_plaene == NP_MAX && !strcmp(K->plan[0].zeit, "06:00") && K->plan[0].tage == 0xFE, "%d Pläne, %s", K->n_plaene, K->plan[0].zeit);
    PRUEFE(im_journal("nicht gespeichert: höchstens"), "Journal: %s", g_t);
}

static bool c_aufwaermen(void)
{
    for (int i = 0; i < M.vp[0x3D01] && i < 4; i++) if (M.vp[0x3D02 + 7 * i] == NSH_GESENKT_SEITE) return true;
    return false;
}

// Abgesenkt (90/117): Ein Tipp auf das Display holt die volle Temperatur zurück, ohne Hebel
static void kern_wecken(void)
{
    c_start("Wecken am Display", RR_G_ORIGINALPLATINE, NULL);
    g_st.zustand = RR_Z_BEREIT;
    g_einst[RR_E_SOLL_KAFFEE] = 9600;
    g_einst[RR_E_SOLL_DAMPF] = 12400;
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"leerlauf.absenken_nach_min\":5}", g_t, sizeof g_t) == 200, "PUT /regeln: %s", g_t);
    c_warte(7 * 60000);
    PRUEFE(!strcmp(K->ll_phase, "abgesenkt") && g_einst[RR_E_SOLL_KAFFEE] == 9000, "nicht abgesenkt: %s, %d", K->ll_phase, (int)g_einst[RR_E_SOLL_KAFFEE]);
    c_menue();
    c_warte(3000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9600 && g_einst[RR_E_SOLL_DAMPF] == 12400, "nach dem Tipp %d/%d", (int)g_einst[RR_E_SOLL_KAFFEE], (int)g_einst[RR_E_SOLL_DAMPF]);
    PRUEFE(!strcmp(K->ll_phase, "bereit"), "Phase %s", K->ll_phase);
    c_warte(4 * 60000);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9600, "gleich wieder abgesenkt");
    // Abgesenkt stehen „Ein/Aus“ und „Aufwärmen“ nebeneinander. „Aufwärmen“ (242, sonst „Start“) weckt nur. Bis 30.12.2026 schaltete der
    // rechte Teil des breiten „Ein/Aus“ aus und sofort wieder ein: Standby ging von dort nicht
    c_start("Aufwärmen", RR_G_ORIGINALPLATINE, NULL);
    g_einst[RR_E_SOLL_KAFFEE] = 9600, g_einst[RR_E_SOLL_DAMPF] = 12400;
    g_st.t_kaffee = 9600;
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"leerlauf.absenken_nach_min\":5}", g_t, sizeof g_t) == 200, "PUT /regeln: %s", g_t);
    c_warte(2000);
    PRUEFE(M.seite == 2 && !c_aufwaermen(), "warm steht „Aufwärmen“ da");
    c_warte(7 * 60000);
    g_st.t_kaffee = 9000;
    PRUEFE(M.seite == 2 && g_einst[RR_E_SOLL_KAFFEE] == 9000 && c_aufwaermen(), "abgesenkt: Seite %d ohne „Aufwärmen“", M.seite);
    const int aus = c.standby;
    c_druecke(NSH_T_START);
    c_druecke(NSH_T_START);                 // zweimal getippt: schaltet nicht aus
    c_warte(3000);
    PRUEFE(M.seite == 2 && c.standby == aus && g_einst[RR_E_SOLL_KAFFEE] == 9600 && g_einst[RR_E_SOLL_DAMPF] == 12400, "Seite %d, Standby %d ×, %d/%d", M.seite,
           c.standby - aus, (int)g_einst[RR_E_SOLL_KAFFEE], (int)g_einst[RR_E_SOLL_DAMPF]);
    PRUEFE(!c_aufwaermen(), "warm: „Aufwärmen“ steht noch");
}

static void kern_schalter(void)
{
    c_start("Schalter Kalender", RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(K->plaene_aktiv && c.kalender >= 1 && c.kalender_arg == 1, "Ausgang: %d, %d × gemeldet", K->plaene_aktiv, c.kalender);
    c_menue();
    c_druecke(44);
    c_warte(1000);
    PRUEFE(!K->plaene_aktiv && c.kalender_arg == 0, "aus: %d, Mainboard %d", K->plaene_aktiv, c.kalender_arg);
    c_druecke(44);   // vor dem Einschalten kommt der Hinweis
    PRUEFE(M.seite == 24 && !K->plaene_aktiv, "Seite %d", M.seite);
    c_druecke(27);
    c_warte(1000);
    PRUEFE(K->plaene_aktiv && c.kalender_arg == 1, "ein: %d, Mainboard %d", K->plaene_aktiv, c.kalender_arg);
    PRUEFE(c_rest("POST", "/api/v1/absicht", "{\"art\":\"zeitplan_aktiv\",\"wert\":false}", g_t, sizeof g_t) == 202, "App: %s", g_t);
    c_warte(1000);
    PRUEFE(c.kalender_arg == 0, "Mainboard weiß nichts vom Web");
    PRUEFE(c_rest("POST", "/api/v1/absicht", "{\"art\":\"sperre\",\"wert\":true}", g_t, sizeof g_t) == 202, "Sperre: %s", g_t);
    c_menue();
    c_druecke(44);
    c_druecke(27);
    c_warte(1000);
    PRUEFE(!K->plaene_aktiv && c.kalender_arg == 0, "trotz Sperre geschaltet");
}

static void kern_seiten(void)
{
    c_start("WLAN und Zustand", RR_G_ORIGINALPLATINE, NULL);
    c_menue();
    c_druecke(100);
    PRUEFE(M.seite == 28, "ohne WLAN Seite %d", M.seite);
    g_si.hotspot = true;
    g_si.hotspot_kennung = 0x0AF9;
    c_warte(2000);
    PRUEFE(M.seite == 27 && M.vp[0x3010] == 1 && M.vp[0x3013] == 10, "eigenes WLAN: Seite %d", M.seite);
    g_si.wlan_ssid = "heim";
    g_si.wlan_ip = "10.0.0.5";
    g_si.wlan_rssi = -65;
    c_warte(2000);
    PRUEFE(M.seite == 25 && M.vp[0x3000] == 6 && M.vp[0x3014] == 3, "verbunden: Seite %d, Balken %d", M.seite, M.vp[0x3014]);
    c_druecke(102);
    c_druecke(101);
    seite_setzen(53);
    c_warte(900);
    static const uint16_t fw_mb[3] = {1, 11, 18}, fw_esp[5] = {1, 11, 18, 27, 33};   // „1.0“ und „0.1.0“ (ohne „n-“) von rechts, je Wert +16 wie in Teil A
    PRUEFE(M.seite == 53 && !memcmp(&M.vp[0x3020], fw_mb, sizeof fw_mb) && !memcmp(&M.vp[0x3028], fw_esp, sizeof fw_esp) &&
               M.vp[0x3030] == 0 && M.vp[0x303C] == 0, "Zustand: Seite %d, %d %d %d | %d %d %d %d %d | %d %d", M.seite, M.vp[0x3020], M.vp[0x3021], M.vp[0x3022], M.vp[0x3028], M.vp[0x3029], M.vp[0x302A], M.vp[0x302B], M.vp[0x302C], M.vp[0x3030], M.vp[0x303C]);
    nanz_kern_update(A, true);
    c_warte(1000);
    PRUEFE(M.vp[0x303C] == 1, "Update nicht gemeldet");
    // Fehler als Ereignis: Nummer und Zeit, ohne gestellte Uhr ohne Zeit
    const rr_ereignis_t e = {.art = RR_EV_FEHLER, .a = 12, .b = 1};
    uint8_t n[RR_NUTZ_MAX];
    c_vom_stm(RR_EREIGNIS, 0, n, rr_pack_ereignis(&e, n));
    c_warte(2000);
    PRUEFE(M.vp[0x3030] == 12 && M.vp[0x3031] != 0, "Fehler %d, Zeit %d", M.vp[0x3030], M.vp[0x3031]);
    g_wand = 100000 - T;    // frisch gestartet, Uhr noch nicht gestellt
    c_warte(2500);
    PRUEFE(M.vp[0x3030] == 12 && M.vp[0x3031] == 0, "Zeit ohne Uhr: %d", M.vp[0x3031]);

    c_start("Fehler vor dem ESP-Start", RR_G_ORIGINALPLATINE, NULL);
    g_st.fehler_verriegelt = 1u << 7;
    c_warte(500);
    c_menue();
    c_druecke(101);
    seite_setzen(53);
    c_warte(900);
    PRUEFE(M.seite == 53 && M.vp[0x3030] == 7 && M.vp[0x3031] == 0, "Fehler %d, Zeit %d", M.vp[0x3030], M.vp[0x3031]);

    c_start("Weitere Einstellungen am echten Kern", RR_G_ORIGINALPLATINE, NULL);
    n_kern_matter_kopplungsdaten(K, 3840, 20202021);
    g_si.wlan_ssid = "heim";
    g_si.wlan_ip = "10.0.0.5";
    c_warte(1500);
    c_menue();
    c_druecke(101);
    char code[12] = "";
    PRUEFE(nm_manueller_code(3840, 20202021, code), "kein Code");
    int gleich = M.vp[0x3830] == ('h' << 8 | 't');
    for (int i = 0; i < 11; i++) gleich = gleich && M.vp[0x383D + i] == 1 + code[i] - '0';
    PRUEFE(M.seite == 37 && gleich, "Seite %d, Adresse oder Code „%s“", M.seite, code);
    c_druecke(173);
    PRUEFE(g_c_koppeln == 1 && M.vp[0x3848] == 1, "%d × Kopplung, Stand %d", g_c_koppeln, M.vp[0x3848]);
}

// Das Passwort des eigenen WLANs geht nur ans Display: keine Antwort der Schnittstelle enthält es, auch nicht, während Seite 27 steht
static void kern_schluessel(void)
{
    c_start("Passwort nicht über die Schnittstelle", RR_G_ORIGINALPLATINE, NULL);
    g_si.hotspot = true;
    g_si.hotspot_kennung = 0x0AF9;
    c_warte(2500);
    c_menue();
    c_druecke(100);
    PRUEFE(M.seite == 27 && M.vp[NANZ_VP_SCHLUESSEL] == 1 + 7 && M.vp[NANZ_VP_QRWLAN], "Seite %d, Passwort fehlt am Display", M.seite);
    static const char *const PFADE[] = {"zustand", "vertrag", "journal", "einstellungen", "diagnose", "verlauf", "bezuege", "aufheizungen",
                                        "tage", "energie", "plaene", "wartung", "mini/mitschnitt", "platine", "platine/anzeige",
                                        "platine/diagnose", "platine/mitschnitt", "system", "mqtt", "muehle"};
    int beantwortet = 0;
    for (size_t i = 0; i < sizeof PFADE / sizeof *PFADE; i++) {
        char pfad[64];
        snprintf(pfad, sizeof pfad, "/api/v1/%s", PFADE[i]);
        beantwortet += c_rest("GET", pfad, NULL, g_t, sizeof g_t) == 200;
        PRUEFE(!strstr(g_t, "7F3A09C2D4E1") && !strstr(g_t, "WIFI:T:"), "%s enthält das Passwort", pfad);
    }
    PRUEFE(beantwortet >= 6, "nur %d Antworten", beantwortet);
    g_si.hotspot = false;
}

// Leitung zum Mainboard kurz weg, das Display kam in der Zeit neu und ohne RR_ANZ_DA: Die Werte gehen wieder hinaus
static void kern_luecke(void)
{
    c_start("Lücke auf der Leitung", RR_G_ORIGINALPLATINE, NULL);
    g_si.wlan_ssid = "heim";
    g_si.wlan_ip = "10.0.0.5";
    c_warte(1000);                      // WLAN-Daten holt der Kern jede Sekunde
    c_menue();
    c_druecke(100);
    PRUEFE(M.seite == 25 && M.vp[0x3000] == 6, "Seite %d, IP %d", M.seite, M.vp[0x3000]);
    g_stumm = true;
    M.taste_ms = T;
    c_warte(5000);
    memset(M.vp, 0, sizeof M.vp);
    g_stumm = false;
    M.taste_ms = T;
    c_warte(3000);
    PRUEFE(M.vp[0x3000] == 6, "nach der Lücke steht nichts am Display");
}

static void kern_ersatz(void)
{
    c_start("ohne eigene Software", RR_G_ERSATZPLATINE, NULL);
    PRUEFE(n_regel_geraet(&R) == RR_G_ERSATZPLATINE, "Gerät");
    c_menue();
    c_druecke(100);
    c_druecke(26);
    c_warte(3000);
    PRUEFE(c.anz_schreiben == 0 && c.seite == 0 && c.kalender == 0, "gesendet: %d, %d, %d", c.anz_schreiben, c.seite, c.kalender);
}

static int g_stand, g_taste_n;
static uint8_t c_muehle_stand(void *ctx)
{
    PRUEFE(ctx == &g_stand, "Zeiger");
    return (uint8_t)g_stand;
}
static void c_muehle_taste(void *ctx)
{
    (void)ctx;
    g_taste_n++;
    g_stand = g_stand == 2 ? 1 : 2;
}

// Taste der Waage links neben Ein/Aus: Gold heißt, sie ist wirklich an („zeigt eine aktive Waage, obwohl sie aus
// ist“). Ein Tipp schaltet sie; ob sie beim Bezug mitmacht, steht im Rezept (Ende des Bezugs)
static int g_waage_n, g_waage_an;
static void c_waage_schalten(void *ctx, bool an)
{
    PRUEFE(ctx == &g_waage_n, "Zeiger");
    g_waage_n++;
    g_waage_an = an;
}
static void c_waage_warte(int ms)                 // sie schickt alle 200 ms ein Gewicht
{
    for (int i = 0; i < ms; i += 200) {
        static uint16_t nr;
        n_waage_probe(K, T, &(nwg_probe_t){.start = 5, .nr = ++nr, .ms = (uint32_t)T, .cg = 1200, .ok = true});
        c_warte(200);
    }
}
static void kern_waage_taste(void)
{
    c_start("Waage oben links", RR_G_ORIGINALPLATINE, NULL);
    g_st.waage_cg = INT32_MIN;                    // wie die Originalplatine: keine eigene Waage
    g_waage_n = 0;
    nanz_kern_waage(A, &g_waage_n, c_waage_schalten);
    c_warte(1000);
    PRUEFE(M.seite == 2 && M.vp[0x305A] == 0, "ohne Waage: %d", M.vp[0x305A]);
    c_druecke(144);
    PRUEFE(M.vp[0x305A] == 0 && !g_waage_n, "ohne Waage schaltet nichts");
    nwk_netz_t n = {.eingerichtet = true, .verbunden = true, .schlaeft = true};
    n_waage_netz(K, &n);
    c_warte(1000);
    PRUEFE(M.vp[0x305A] == 1, "verbunden, aber aus: %d", M.vp[0x305A]);
    c_druecke(144);                               // der Wunsch steht sofort da
    PRUEFE(g_waage_n == 1 && g_waage_an && M.vp[0x305A] == 2 && M.seite == 2, "ein: %d × %d, %d", g_waage_n, g_waage_an, M.vp[0x305A]);
    c_warte(9000);
    PRUEFE(M.vp[0x305A] == 1, "sie ging nicht an: %d", M.vp[0x305A]);
    c_druecke(144);
    n.schlaeft = false;
    n_waage_netz(K, &n);
    c_waage_warte(9000);
    PRUEFE(g_waage_n == 2 && M.vp[0x305A] == 2, "an: %d", M.vp[0x305A]);
    n.verbunden = false;                          // kurze Lücke im WLAN: kein „?“
    n_waage_netz(K, &n);
    c_warte(5000);
    PRUEFE(M.vp[0x305A] == 2, "kurze Lücke: %d", M.vp[0x305A]);
    n.verbunden = true;
    n_waage_netz(K, &n);
    c_waage_warte(1000);
    PRUEFE(M.vp[0x305A] == 2, "wieder da: %d", M.vp[0x305A]);
    c_druecke(144);
    PRUEFE(g_waage_n == 3 && !g_waage_an && M.vp[0x305A] == 1, "aus: %d × %d, %d", g_waage_n, g_waage_an, M.vp[0x305A]);
    n.schlaeft = true;
    n_waage_netz(K, &n);
    c_warte(9000);
    PRUEFE(M.vp[0x305A] == 1, "bleibt aus: %d", M.vp[0x305A]);
    n.verbunden = false;
    n_waage_netz(K, &n);
    c_warte(5000);
    PRUEFE(M.vp[0x305A] == 1, "kurze Lücke, war aus: %d", M.vp[0x305A]);
    c_warte(6000);
    PRUEFE(M.vp[0x305A] == 3, "weg: %d", M.vp[0x305A]);
    c_druecke(144);
    PRUEFE(g_waage_n == 3 && M.vp[0x305A] == 3, "nicht verbunden: nichts zu schalten");
    n.verbunden = true;
    n_waage_netz(K, &n);
    c_menue();
    c_druecke(144);
    PRUEFE(g_waage_n == 3, "gilt nur auf der Hauptseite und auf „Geräte“");
    // „Geräte“ (55) öffnet das Display selbst: Beide Schalter stehen dort schon richtig
    n.schlaeft = true;
    n_waage_netz(K, &n);
    c_menue();
    PRUEFE(M.vp[0x305A] == 1, "im Menü noch nicht bereit: %d", M.vp[0x305A]);
    seite_setzen(55);
    c_warte(300);
    c_druecke(144);
    PRUEFE(g_waage_n == 4 && g_waage_an && M.vp[0x305A] == 2 && M.seite == 55, "Schalter auf „Geräte“: %d ×, %d, Seite %d", g_waage_n, M.vp[0x305A], M.seite);
}

// „Dosis“ (59) am ganzen Kern: Das Display öffnet sie von „Rezept“ aus selbst, die zweite Waage wiegt, der nächste Kaffee folgt
static nwz_stand_t g_zwei;
static int g_zwei_halten, g_zwei_an, g_zwei_leer, g_zwei_aus, g_zwei_antwort;
static void c_zwei_stand(void *ctx, nwz_stand_t *s)
{
    PRUEFE(ctx == &g_zwei, "Zeiger");
    *s = g_zwei;
}
static uint8_t c_zwei_wunsch(void *ctx, uint8_t was)
{
    PRUEFE(ctx == &g_zwei, "Zeiger");
    if (was == NWZ_W_HALTEN) g_zwei_halten++;
    else if (was == NWZ_W_AN) g_zwei_an++;
    else if (was == NWZ_W_AUS) g_zwei_aus++;
    else g_zwei_leer++;
    return (uint8_t)(was == NWZ_W_LEER ? g_zwei_antwort : NWZ_OK);
}
static void c_zwei_siebe(void *ctx, nbr_siebe_t *l)
{
    PRUEFE(ctx == &g_zwei, "Zeiger");
    *l = (nbr_siebe_t){2, {{1, "Doppelauslauf", 41000}, {2, "Bodenlos", 60000}}};
}
static int32_t g_zwei_gemerkt;
static void c_zwei_merken(void *ctx, int32_t leer_cg)
{
    PRUEFE(ctx == &g_zwei, "Zeiger");
    g_zwei_gemerkt = leer_cg;
}
static void zwei_wiegt(double brutto, double leer)
{
    const int32_t b = (int32_t)lround(brutto * 100), l = (int32_t)lround(leer * 100);
    g_zwei = (nwz_stand_t){.lage = NWZ_S_DA, .wert = true, .ruhig = true, .brutto_cg = b, .netto_cg = b > l / 2 ? b - l : b, .leer_cg = l};
}
static nwk_anzeige_t naechster(void)
{
    nwk_anzeige_t a;
    nwk_anzeige(K, &a);
    return a;
}
static void kern_dosis(void)
{
    c_start("Dosis am Kern", RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Crema\",\"dosis_g\":18,\"ausbeute_g\":36,\"ende_art\":\"verhaeltnis\"}", g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Mild\",\"dosis_g\":18,\"ausbeute_g\":45,\"ende_art\":\"verhaeltnis\"}", g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":1}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    g_zwei = (nwz_stand_t){.lage = NWZ_S_AUS, .leer_cg = 41000};
    g_zwei_halten = g_zwei_an = g_zwei_leer = g_zwei_antwort = 0;
    nanz_kern_dosis(A, &g_zwei, c_zwei_stand, c_zwei_wunsch, c_zwei_siebe, c_zwei_merken);
    c_warte(5000);
    c_druecke(NSH_T_LEISTE);
    nsh_zeile_t z[4];
    nrz_shots_liste(K, false, 0, z);
    const int eins = z[0].id == 1 ? 0 : 1;
    c_druecke(NSH_T_ZEILE + eins), c_warte(1500);
    PRUEFE(M.seite == 31 && !g_zwei_halten && !g_zwei_an, "Seite %d; ohne „Dosis“ bleibt die Waage in Ruhe", M.seite);
    PRUEFE(M.vp[NSH_VP_SHOT] == NSH_G_BEFEHL && M.vp[NSH_VP_DOSIS_KNOPF] == NSH_G_KOPIE, "„Dosis“ steht nicht bereit");
    // Nur ein Tipp schaltet sie ein: Nach „an“ ginge sie sonst nie von selbst aus und leerte ihren Akku
    seite_setzen(59);
    c_warte(5000);
    PRUEFE(M.seite == 59 && !g_zwei_an && g_zwei_halten >= 4 && g_zwei_halten <= 7, "geweckt %d, gehalten %d", g_zwei_an, g_zwei_halten);
    zwei_wiegt(0, 410), c_warte(1500);
    g_zwei.lage = NWZ_S_AUS, g_zwei.wert = false, c_warte(4000);
    PRUEFE(!g_zwei_an, "ungefragt eingeschaltet: %d", g_zwei_an);
    c_druecke(NSH_T_WAAGE_AN);
    PRUEFE(g_zwei_an == 1, "Tipp: %d", g_zwei_an);
    // Wiegen und übernehmen: 428,5 mit Siebträger sind 18,5 g, das Ziel folgt 1 : 2
    zwei_wiegt(428.5, 410), c_warte(1500);
    PRUEFE(!M.vp[NSH_VP_DOSIS_KNOPF], "„Übernehmen“ verdeckt");
    c_druecke(NSH_T_NEHMEN), c_warte(500);
    nwk_anzeige_t n = naechster();
    PRUEFE(n.dosis_gewogen && fabs(n.dosis_g - 18.5) < 0.01 && n.ziel_cg == 3700 && M.vp[NSH_VP_DOSIS_KNOPF] == NSH_G_KOPIE, "%g g, Ziel %d", n.dosis_g, (int)n.ziel_cg);
    PRUEFE(nrz_rezept(K, 1)->dosis == 180 && nrz_rezept(K, 1)->ausbeute == 360, "das Rezept bleibt");
    // − und + feilen am nächsten Kaffee, auch über die Mitte hinweg und nie über die Grenze des Rezepts
    c_druecke(NSH_T_WERT + 1), c_druecke(NSH_T_WERT + 1), c_druecke(NSH_T_WERT);
    n = naechster();
    PRUEFE(fabs(n.dosis_g - 18.6) < 0.01 && nrz_rezept(K, 1)->dosis == 180, "%g g", n.dosis_g);
    // Zu weit weg, unruhig oder zu viel: Der Knopf ist verdeckt, ein Tipp ändert nichts
    zwei_wiegt(440, 410), c_warte(1500);
    c_druecke(NSH_T_NEHMEN);
    PRUEFE(M.vp[NSH_VP_DOSIS_KNOPF] == NSH_G_KOPIE && fabs(naechster().dosis_g - 18.6) < 0.01, "30 g passt nicht");
    zwei_wiegt(428, 410), g_zwei.ruhig = false, c_warte(1500);
    c_druecke(NSH_T_NEHMEN);
    PRUEFE(M.vp[NSH_VP_DOSIS_KNOPF] == NSH_G_KOPIE && fabs(naechster().dosis_g - 18.6) < 0.01, "unruhig");
    c_druecke(NSH_T_LEER);
    PRUEFE(g_zwei_leer == 1, "leer wiegen: %d", g_zwei_leer);
    // Nach einer Minute ohne Taste geht das Display zur Hauptseite: Die Dosis bleibt, die Waage wird losgelassen
    seite_setzen(2);
    c_warte(1000);
    const int halten = g_zwei_halten;
    c_warte(4000);
    PRUEFE(g_zwei_halten == halten && naechster().dosis_gewogen, "losgelassen %d → %d", halten, g_zwei_halten);
    // Ein anderes Rezept nimmt keine Dosis an und zeigt seine eigenen Werte
    c_druecke(NSH_T_LEISTE);
    c_druecke(NSH_T_ZEILE + 1 - eins), c_warte(1500);
    zwei_wiegt(428.5, 410);
    seite_setzen(59);
    c_warte(1500);
    c_druecke(NSH_T_NEHMEN), c_druecke(NSH_T_WERT + 1);
    PRUEFE(M.vp[NSH_VP_DOSIS_KNOPF] == NSH_G_KOPIE && fabs(naechster().dosis_g - 18.6) < 0.01 && nrz_rezept(K, 2)->dosis == 180, "inaktives Rezept: %g g", naechster().dosis_g);
}

// Geführter Kaffee nach Brew Ratio (Vorgabe).
// Welcher Schritt steht, sagt die Quellseite des Bildes: 1 Waage, 2 leerer Siebträger, 3 mahlen, 4 Gewicht, 5 Hebel, 6 ohne Waage
static int br_schritt(void)
{
    const uint16_t *b = &M.vp[NANZ_VP_SP_BILD];
    if (M.seite != 26 || !b[0]) return 0;
    PRUEFE(b[0] == NSH_G_KOPIE && b[2] == NSH_BRAU_SEITE, "Grund %d", b[2]);
    if (M.vp[NSH_VP_BRAU_ZAHL + 2] == NSH_BRAU_ZAHL) return 4;
    static const uint16_t TEXTE[] = NSH_BRAU_TEXTE;
    const int fehlt = NSH_BR_N * 2 + NSH_BR_FEHLT;
    if (b[16] == TEXTE[fehlt / NSH_BRAU_JE] && b[18] == fehlt % NSH_BRAU_JE * NSH_BRAU_H) return 6;
    return b[9] == NSH_BRAU_BILD ? b[11] ? 3 : 1 : b[11] ? 2 : 5;
}
static bool br_taste(void)            // „Start“ auf der Hauptseite
{
    const uint16_t *b = &M.vp[NSH_VP_LEISTE];
    if (!b[1]) return false;
    const uint16_t *k = b + 2 + 7 * (b[1] - 1);          // die ganze Reihe, damit darunter kein zweites „Ein/Aus“ hervorschaut
    return k[5] == NSH_HAUPT_X && k[6] == NSH_HAUPT_Y && k[3] - k[1] == NSH_HAUPT_B - 1 && k[4] - k[2] == NSH_HAUPT_H - 1;
}
static void br_auf(double g, bool ruhig)
{
    g_zwei = (nwz_stand_t){.lage = NWZ_S_DA, .wert = true, .ruhig = ruhig, .brutto_cg = (int32_t)lround(g * 100)};
    c_warte(1200);
}
// Zeichen ganz unten auf der Ansicht des geführten Kaffees (Schriftlinie 452)
static bool br_akku(void)
{
    for (int i = 0; i < 10 * NSH_BL_BRAU; i++) {
        const uint16_t *w = &M.vp[NSH_VP_LISTE + 2 + 3 * i];
        if (w[2] && w[1] > 430 && w[1] < 465) return true;
    }
    return false;
}
static bool hat_meldung(const char *id)
{
    n_json_t j;
    nj_init(&j, 16384);
    n_kern_zustand(K, "web", &j);
    const bool da = j.p && strstr(j.p, id);
    nj_frei(&j);
    return da;
}
static bool hat_akku_meldung(void) { return hat_meldung("\"waage_akku\""); }
static bool hat_tasse_meldung(void) { return hat_meldung("\"waage_akku_tasse\""); }
static void br_hauptseite(void)
{
    seite_setzen(2);
    c_warte(1500);
}
static bool br_mahlt(void)
{
    nmu_lage_t l;
    nmu_regeln_t r;
    nmu_kern_lage(K, &l, &r);
    return l.mahlen;
}

// RR_B_ANZEIGE_SCHONER: arg = Sekunden | Stufe << 16. Während eines geführten Ablaufs aus, auch wenn die Hauptseite steht
static void schoner_ist(int32_t soll, const char *wo)
{
    c_warte(1500);
    PRUEFE(c.schoner_arg == soll, "%s: %d s bis Stufe %d statt %d s bis %d", wo, (int)(c.schoner_arg & 0xFFFF), (int)(c.schoner_arg >> 16),
           (int)(soll & 0xFFFF), (int)(soll >> 16));
}

// Eigener Name der Waage unter der Tasse auf „Geräte“: vorab schon im Menü, ohne Namen oder ohne Waage bleibt alles Null
static void kern_geraet(void)
{
    c_start("Geräte, Name der Waage", RR_G_ORIGINALPLATINE, NULL);
    nwk_netz_t netz = {.eingerichtet = true};
    snprintf(netz.eigen, sizeof netz.eigen, "%s", "Küche");
    seite_setzen(NANZ_S_MENUE);
    c_warte(1000);
    n_waage_netz(K, &netz), c_warte(2000);
    PRUEFE(M.vp[NSH_VP_GERAET] == NSH_G_KOPIE && M.vp[NSH_VP_GERAET_TEXT] == 0x1707 && M.vp[NSH_VP_GERAET_TEXT + 4], "im Menü vorab: %04x %04x", M.vp[NSH_VP_GERAET], M.vp[NSH_VP_GERAET_TEXT]);
    const uint16_t erstes = M.vp[NSH_VP_GERAET_TEXT + 4];
    seite_setzen(NANZ_S_ANZEIGEN);
    snprintf(netz.eigen, sizeof netz.eigen, "%s", "Tasse");
    n_waage_netz(K, &netz), c_warte(1000);
    PRUEFE(M.vp[NSH_VP_GERAET_TEXT + 4] != erstes, "auf 55 umbenannt");
    netz.eigen[0] = 0;
    n_waage_netz(K, &netz), c_warte(1000);
    PRUEFE(!M.vp[NSH_VP_GERAET] && !M.vp[NSH_VP_GERAET_TEXT] && !M.vp[NSH_VP_GERAET_TEXT + 4], "ohne eigenen Namen");
    snprintf(netz.eigen, sizeof netz.eigen, "%s", "Tasse");
    n_waage_netz(K, &netz), c_warte(1000);
    netz.eingerichtet = false;
    n_waage_netz(K, &netz), c_warte(1000);
    PRUEFE(!M.vp[NSH_VP_GERAET] && !M.vp[NSH_VP_GERAET_TEXT + 4], "Waage entfernt");
}

static void kern_brauen(void)
{
    const uint16_t fw = g_fw;
    g_fw = 0x0115;
    c_start("Geführter Kaffee", RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Crema\",\"dosis_g\":18,\"ausbeute_g\":36,\"ende_art\":\"verhaeltnis\",\"siebtraeger\":2}", g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Zeit\",\"dosis_g\":18,\"ausbeute_g\":36,\"ende_art\":\"zeit\"}", g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":1}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    g_ohne_kern = true;
    K->l.phase = K->l.zustand = "bereit";
    g_stand = 1, g_taste_n = 0;
    nanz_kern_muehle(A, &g_stand, c_muehle_stand, c_muehle_taste);
    c_warte(3000);
    PRUEFE(!br_taste(), "ohne zweite Waage kein Start");
    // Ohne „Start“ steht „Ein/Aus“ in der Mitte, seine rechte Hälfte liegt unter dieser Taste
    c_druecke(NSH_T_START), c_warte(600);
    PRUEFE(M.seite == 2 && c.standby == 1, "dann schaltet sie aus: Seite %d", M.seite);
    c_druecke(NANZ_T_MUEHLE_SEITE);
    PRUEFE(M.seite == 30, "Restzeit und Bohne führen zu „Aufheizen“: %d", M.seite);
    br_hauptseite();
    g_zwei = (nwz_stand_t){.lage = NWZ_S_AUS};
    g_zwei_halten = g_zwei_an = g_zwei_aus = 0;
    nanz_kern_dosis(A, &g_zwei, c_zwei_stand, c_zwei_wunsch, c_zwei_siebe, c_zwei_merken);
    br_hauptseite();
    PRUEFE(br_taste() && !g_zwei_an && !g_zwei_halten, "Start steht da, die Waage bleibt in Ruhe");
    // Beim Aufheizen und Durchwärmen steht dort die Restzeit
    K->l.phase = "aufheizen", c_warte(1000);
    PRUEFE(!br_taste(), "beim Aufheizen");
    // Sie verschwindet unter dem Finger: Der Tipp galt ihr und schaltet nicht aus
    K->l.phase = "bereit", c_warte(1000);
    PRUEFE(br_taste(), "wieder da");
    K->l.phase = "aufheizen", c_warte(500);
    c_druecke(NSH_T_START), c_warte(600);
    PRUEFE(M.seite == 2 && c.standby == 1, "eben noch Start: nicht aus");
    K->l.phase = "bereit", c_warte(1000);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":2}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    c_warte(1000);
    PRUEFE(!br_taste(), "nur bei Brew Ratio");
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":1}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    c_warte(1000);

    // Der ganze Weg ohne einen weiteren Tipp. Die Rocket schaltet die Waage selbst ein
    c_druecke(NSH_T_START);
    c_warte(600);
    PRUEFE(br_schritt() == 1 && g_zwei_an == 1 && g_zwei_halten, "Schritt %d, an %d", br_schritt(), g_zwei_an);
    br_auf(0, true);
    PRUEFE(br_schritt() == 2 && !g_taste_n, "Schritt %d", br_schritt());
    // Akku der zweiten Waage: erst zwei gleiche Meldungen, dann Hinweis der App und Zeile am Display, wo kein „Weiter“ steht. Die Regel schaltet beides ab
    nwz_akku_t akku = {0};
    nwz_akku_merken(&akku, T, 1, false);
    n_waage_akku_setzen(K, NWK_SIEB, &akku), c_warte(600);
    PRUEFE(!br_akku() && !hat_akku_meldung(), "eine Meldung genügt nicht");
    nwz_akku_merken(&akku, T, 1, false);
    n_waage_akku_setzen(K, NWK_SIEB, &akku), c_warte(1000);
    PRUEFE(!br_akku() && hat_akku_meldung() && br_schritt() == 2, "neben „Weiter“ steht sie nur in der App: Schritt %d", br_schritt());
    br_auf(601.5, true);
    PRUEFE(br_schritt() == 3 && g_taste_n == 1 && g_stand == 2, "Schritt %d, Mühle %d", br_schritt(), g_stand);
    PRUEFE(c.schoner_arg == RR_SCHONER_AUS, "beim geführten Kaffee dunkelt es nie ab: %d", (int)c.schoner_arg);
    br_auf(0, true);
    c_warte(90000);                   // länger, als das Display eine Seite ohne Taste stehen lässt
    PRUEFE(br_schritt() == 3 && g_taste_n == 1, "gemahlen wird in Ruhe: Schritt %d auf Seite %d", br_schritt(), M.seite);
    c_druecke(NSH_T_VERLAUF), c_druecke(NSH_T_ZEILE);
    PRUEFE(br_schritt() == 3 && K->rz.n_r == 2, "die Tasten von „Shots“ darunter gelten nicht");
    br_auf(613, true);
    PRUEFE(br_schritt() == 4 && !naechster().dosis_gewogen, "zu wenig: Schritt %d", br_schritt());
    br_auf(619, false);
    PRUEFE(br_schritt() == 4 && !naechster().dosis_gewogen, "noch unruhig");
    for (int i = 0; i < 24; i++) br_auf(603.7 + 0.73 * i, false);          // über 9,9 hinweg, alle Ziffern
    br_auf(619, true);
    nwk_anzeige_t n = naechster();
    PRUEFE(br_schritt() == 4 && n.dosis_gewogen && fabs(n.dosis_g - 17.5) < 0.01, "sie gilt und bleibt groß da: Schritt %d, %g g", br_schritt(), n.dosis_g);
    c_warte(20000);
    PRUEFE(br_schritt() == 4, "solange er steht: Schritt %d", br_schritt());
    br_auf(0, true);
    n = naechster();
    PRUEFE(br_schritt() == 5 && n.dosis_gewogen && fabs(n.dosis_g - 17.5) < 0.01 && n.ziel_cg == 3500, "Schritt %d, %g g, Ziel %d", br_schritt(), n.dosis_g, (int)n.ziel_cg);
    PRUEFE(br_akku() && br_schritt() == 5, "Akkuwarnung, der Ablauf läuft weiter: Schritt %d", br_schritt());
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"waage.akku_warnung\":\"aus\"}", g_t, sizeof g_t) == 200, "%s", g_t);
    c_warte(1000);
    PRUEFE(!br_akku() && !hat_akku_meldung(), "abgeschaltet");
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"waage.akku_warnung\":\"an\"}", g_t, sizeof g_t) == 200, "%s", g_t);
    c_warte(1000);
    PRUEFE(br_akku() && hat_akku_meldung(), "wieder an");
    nwz_akku_merken(&akku, T, 1, true);
    n_waage_akku_setzen(K, NWK_SIEB, &akku), c_warte(1000);
    PRUEFE(!br_akku() && !hat_akku_meldung(), "lädt");
    // Die Waage unter der Tasse genauso, jede für sich
    nwz_akku_t tasse = {0};
    nwz_akku_merken(&tasse, T, 1, false), nwz_akku_merken(&tasse, T, 0, false);
    n_waage_akku_setzen(K, NWK_TASSE, &tasse), c_warte(1000);
    PRUEFE(br_akku() && hat_tasse_meldung() && !hat_akku_meldung(), "Waage unter der Tasse");
    PRUEFE(n_waage_akku_warnung(K, NWK_TASSE) && !n_waage_akku_warnung(K, NWK_SIEB), "jede für sich");
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"waage.akku_warnung\":\"aus\"}", g_t, sizeof g_t) == 200, "%s", g_t);
    c_warte(1000);
    PRUEFE(!br_akku() && !hat_tasse_meldung(), "die Regel gilt für beide");
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"waage.akku_warnung\":\"an\"}", g_t, sizeof g_t) == 200, "%s", g_t);
    memset(&tasse, 0, sizeof tasse);
    n_waage_akku_setzen(K, NWK_TASSE, &tasse), c_warte(1000);
    PRUEFE(!br_akku() && !hat_tasse_meldung(), "andere Waage: vergessen");
    PRUEFE(!g_zwei_aus && g_zwei_an == 1, "die Waage bleibt bis zum Hebel an: aus %d", g_zwei_aus);
    g_st.zustand = RR_Z_BEZUG, g_st.eingaenge |= 1u << RR_I_HEBEL;
    seite_setzen(3);
    c_warte(1000);
    PRUEFE(g_zwei_aus == 1 && naechster().dosis_gewogen, "mit dem Hebel geht sie aus: %d", g_zwei_aus);
    const int halten = g_zwei_halten;
    c_warte(3000);
    PRUEFE(g_zwei_halten == halten && M.seite == 3, "losgelassen");
    g_st.zustand = RR_Z_BEREIT, g_st.eingaenge &= (uint8_t)~(1u << RR_I_HEBEL);
    br_hauptseite();
    PRUEFE(br_taste(), "Start steht wieder da");
    c_druecke(NSH_T_LEISTE), c_warte(1500);
    PRUEFE(c.schoner_arg == (600 | 25 << 16), "danach dunkelt es wieder ab: %d", (int)c.schoner_arg);
    PRUEFE(M.seite == 26 && !M.vp[NANZ_VP_SP_BILD] && !M.vp[NSH_VP_BRAU_ZAHL] && M.vp[NSH_VP_LISTE + 1] == 10 * NSH_BL_LISTE, "danach ist „Shots“ wieder die Liste");
    br_hauptseite();

    // Gleich gefüllt aufgestellt: Der Siebträger des Rezepts ist bekannt, er ist gleich gewogen
    g_zwei = (nwz_stand_t){.lage = NWZ_S_AUS};
    c_druecke(NSH_T_START), c_warte(600);
    PRUEFE(!naechster().dosis_gewogen && br_schritt() == 1, "von vorn: Schritt %d", br_schritt());
    br_auf(618.2, true), br_auf(618.2, true);
    PRUEFE(br_schritt() == 4 && fabs(naechster().dosis_g - 18.2) < 0.01, "Schritt %d, %g g", br_schritt(), naechster().dosis_g);
    br_auf(0, true);
    PRUEFE(br_schritt() == 5 && fabs(naechster().dosis_g - 18.2) < 0.01, "Schritt %d, %g g", br_schritt(), naechster().dosis_g);
    // Der Pfeil bricht ab. Was gewogen ist, gilt für den nächsten Kaffee
    seite_setzen(2), c_warte(5000);
    PRUEFE(M.seite == 2 && g_zwei_aus == 2 && naechster().dosis_gewogen, "Pfeil: Seite %d, aus %d", M.seite, g_zwei_aus);

    // Unbekannt und schon gefüllt: Kaffee mit − und + einstellen, „Weiter“ führt zum Hebel, die Ausbeute folgt
    g_zwei = (nwz_stand_t){.lage = NWZ_S_AUS};
    c_druecke(NSH_T_START), c_warte(600);
    br_auf(0, true), br_auf(533.9, true);
    PRUEFE(br_schritt() == 3 && !naechster().dosis_gewogen, "gilt als leer: Schritt %d", br_schritt());
    c_druecke(NSH_T_WEITER_BLATT), c_druecke(NSH_T_WEITER_BLATT), c_druecke(NSH_T_ZURUECK_BLATT);
    PRUEFE(br_schritt() == 3 && naechster().dosis_gewogen && fabs(naechster().dosis_g - 18.1) < 0.01 && naechster().ziel_cg == 3620, "%g g, Ziel %d", naechster().dosis_g, (int)naechster().ziel_cg);
    c_druecke(NSH_T_NEU), c_warte(500);
    PRUEFE(br_schritt() == 5 && fabs(naechster().dosis_g - 18.1) < 0.01 && K->rz.n_r == 2, "Schritt %d, %g g", br_schritt(), naechster().dosis_g);
    c_druecke(NSH_T_WEITER_BLATT);
    PRUEFE(fabs(naechster().dosis_g - 18.1) < 0.01 && !g_zwei_gemerkt, "am Hebel tun − und + nichts, gemerkt %d", (int)g_zwei_gemerkt);
    seite_setzen(2), c_warte(5000);
    // Unbekannt, leer gewogen und danach passt der Kaffee: Der Siebträger wird gemerkt
    g_zwei = (nwz_stand_t){.lage = NWZ_S_AUS};
    c_druecke(NSH_T_START), c_warte(600);
    br_auf(0, true), br_auf(533.9, true), br_auf(0, true), br_auf(551.9, true);
    PRUEFE(br_schritt() == 4 && g_zwei_gemerkt == 53390 && fabs(naechster().dosis_g - 18) < 0.01, "Schritt %d, gemerkt %d", br_schritt(), (int)g_zwei_gemerkt);
    seite_setzen(2), c_warte(5000);
    g_zwei_aus = 2;

    // Ohne Waage: „Weiter“ mit der Menge des Rezepts
    g_zwei = (nwz_stand_t){.lage = NWZ_S_WEG};
    c_druecke(NSH_T_START), c_warte(600);
    PRUEFE(br_schritt() == 1, "Schritt %d", br_schritt());
    c_warte(NBR_FEHLT_MS);
    PRUEFE(br_schritt() == 6, "Schritt %d", br_schritt());
    c_druecke(NSH_T_NEU), c_warte(500);
    PRUEFE(br_schritt() == 5 && !naechster().dosis_gewogen && naechster().ziel_cg == 3600 && K->rz.n_r == 2, "Schritt %d", br_schritt());
    // Eine kurze Lücke auf der Leitung ändert nichts, der Standby beendet ihn
    g_stumm = true, c_warte(1500), g_stumm = false, c_warte(1500);
    PRUEFE(br_schritt() == 5 && g_zwei_aus == 2, "Lücke: Schritt %d, aus %d", br_schritt(), g_zwei_aus);
    g_st.zustand = RR_Z_STANDBY, c_warte(1000);
    PRUEFE(g_zwei_aus == 3, "Standby: %d", g_zwei_aus);
    g_st.zustand = RR_Z_BEREIT;
    br_hauptseite();
    // Vergessen: Nach zehn Minuten ohne Fortschritt geht die Waage aus und das Display zurück zur Hauptseite
    g_zwei = (nwz_stand_t){.lage = NWZ_S_AUS};
    c_druecke(NSH_T_START);
    br_auf(0, true);
    c_warte(NBR_ENDE_MS - 10000);
    PRUEFE(br_schritt() == 2 && g_zwei_aus == 3, "Schritt %d", br_schritt());
    c_warte(80000);
    PRUEFE(M.seite == 2 && g_zwei_aus == 4, "Seite %d, aus %d", M.seite, g_zwei_aus);
    // Ein anderes Rezept aus der App mitten darin
    c_druecke(NSH_T_START), c_warte(600);
    PRUEFE(br_schritt() == 2 || br_schritt() == 1, "Schritt %d", br_schritt());
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":2}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    c_warte(1000);
    PRUEFE(g_zwei_aus == 5, "kein Brew Ratio mehr: %d", g_zwei_aus);
    // „Nur zum Mahlen“: Der Ablauf sagt der Automatik, wann. Selbst schaltet er dann nicht (sonst gälte es als Handbefehl)
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":1}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"muehle.einschalten\":\"bedarf\"}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    br_hauptseite();
    const int tasten = g_taste_n;
    g_stand = 1;
    g_zwei = (nwz_stand_t){.lage = NWZ_S_AUS};
    c_druecke(NSH_T_START);
    br_auf(0, true);
    PRUEFE(br_schritt() == 2 && !br_mahlt(), "Schritt %d", br_schritt());
    br_auf(601.5, true);
    PRUEFE(br_schritt() == 3 && br_mahlt() && g_taste_n == tasten, "Schritt %d, Tasten %d", br_schritt(), g_taste_n - tasten);
    br_auf(0, true), br_auf(619.5, true);
    PRUEFE(br_schritt() == 4 && br_mahlt(), "Schritt %d", br_schritt());
    // Die Zeit nach dem Abnehmen kommt aus der Regel muehle.nachlauf_s
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"muehle.nachlauf_s\":20}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    br_auf(0, true);
    PRUEFE(br_schritt() == 5 && br_mahlt(), "Nachlauf: Schritt %d", br_schritt());
    c_warte(20000);
    PRUEFE(br_schritt() == 5 && !br_mahlt(), "nach 20 s aus: Schritt %d", br_schritt());
    seite_setzen(2), c_warte(5000);
    c_druecke(NSH_T_START), br_auf(0, true), br_auf(601.5, true);
    PRUEFE(br_schritt() == 3 && br_mahlt(), "noch einmal: Schritt %d", br_schritt());
    seite_setzen(2), c_warte(5000);
    PRUEFE(!br_mahlt(), "Pfeil: abgebrochen");
    g_ohne_kern = false;
    g_fw = fw;
}

static void kern_muehle(void)
{
    c_start("Mühle am Kern", RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(M.seite == 2 && M.vp[0x303D] == 0, "ohne Anbindung: %d", M.vp[0x303D]);
    g_stand = 1;
    g_taste_n = 0;
    nanz_kern_muehle(A, &g_stand, c_muehle_stand, c_muehle_taste);
    c_warte(1000);
    PRUEFE(M.vp[0x303D] == 1, "aus: %d", M.vp[0x303D]);
    c_druecke(103);
    PRUEFE(g_taste_n == 1 && M.vp[0x303D] == 2, "ein: %d, %d", g_taste_n, M.vp[0x303D]);

    // Seite 29 und die Regeln: derselbe Weg wie in der App. Zu ihr führt „Geräte“ (55), das Durchwärmen steht auf 30
    c_menue();
    seite_setzen(55);
    c_warte(500);
    c_druecke(103);
    PRUEFE(g_taste_n == 2 && M.vp[0x303D] == 1 && M.seite == 55, "Schalter auf „Geräte“: %d, %d, Seite %d", g_taste_n, M.vp[0x303D], M.seite);
    seite_setzen(29);                              // das Display wechselt selbst
    c_warte(500);
    PRUEFE(M.seite == 29 && M.vp[0x303E] == 3 && M.vp[0x303F] == 110 && M.vp[0x3040] == 1, "ab Werk: Seite %d, %d %d %d", M.seite,
           M.vp[0x303E], M.vp[0x303F], M.vp[0x3040]);
    c_druecke(106);
    c_druecke(109);
    c_druecke(110);
    nmu_regeln_t r;
    nmu_kern_regeln(K, &r);
    PRUEFE(r.einschalten == NMU_EIN_MASCHINE && r.durchwaermen_min == 15 && !r.aus_mit_standby, "Taste → Regel: %d %d %d", r.einschalten,
           r.durchwaermen_min, r.aus_mit_standby);
    PRUEFE(M.vp[0x303E] == 2 && M.vp[0x303F] == 115 && M.vp[0x3040] == 0, "Display: %d %d %d", M.vp[0x303E], M.vp[0x303F], M.vp[0x3040]);
    static char regeln[16000];
    PRUEFE(c_rest("GET", "/api/v1/regeln", NULL, regeln, sizeof regeln) == 200 && strstr(regeln, "muehle.einschalten"), "GET /regeln");
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"muehle.einschalten\":\"hand\",\"bereitschaft.n_min\":25}", g_t, sizeof g_t) == 200,
           "PUT: %s", g_t);
    c_warte(1500);
    PRUEFE(M.vp[0x303E] == 1 && M.vp[0x303F] == 125, "App → Display: %d %d", M.vp[0x303E], M.vp[0x303F]);

    c_druecke(NANZ_T_MUEHLE_BEDARF);
    nmu_kern_regeln(K, &r);
    PRUEFE(r.einschalten == NMU_EIN_BEDARF && M.vp[0x303E] == 4, "nur zum Mahlen: %d %d", r.einschalten, M.vp[0x303E]);
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"muehle.einschalten\":\"hand\"}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);

    // Was die Mühlensteuerung aus dem Kern liest
    nmu_lage_t l;
    g_st.zustand = RR_Z_STANDBY;
    c_warte(5000);
    nmu_kern_lage(K, &l, &r);
    PRUEFE(l.betrieb == NMU_B_NEIN && r.einschalten == NMU_EIN_HAND, "Standby: %d %d", l.betrieb, r.einschalten);
    PRUEFE(nmu_kern_ruhig(K), "Standby: Anlernen erlaubt");
    static const struct { uint8_t z; bool heizt; } Z[] = {{RR_Z_AUFHEIZEN, true}, {RR_Z_BEZUG, true}, {RR_Z_AUFHEIZEN, true},
                                                          {RR_Z_BEREIT, false}, {RR_Z_ECO, true}};
    for (size_t i = 0; i < sizeof Z / sizeof *Z; i++) {
        g_st.zustand = Z[i].z;
        c_warte(5000);
        nmu_kern_lage(K, &l, &r);
        PRUEFE(!l.mahlen && l.bezug == (Z[i].z == RR_Z_BEZUG), "Zustand %d: Bezug %d", Z[i].z, l.bezug);
        PRUEFE(l.betrieb == NMU_B_JA && l.heizt == Z[i].heizt && l.eco == (Z[i].z == RR_Z_ECO), "Zustand %d: heizt %d eco %d", Z[i].z,
               l.heizt, l.eco);
        PRUEFE(nmu_kern_ruhig(K) == (Z[i].z != RR_Z_BEZUG), "Zustand %d: Anlernen nur ohne Bezug", Z[i].z);
    }
}

// Durchwärmen: Timer ab „alle Kessel am Ziel“, bei einem Rückfall angehalten, am Display als 0x3041 und „MM:SS“ ab 0x3042
static int uhr_s(void)
{
    int z[5];
    for (int i = 0; i < 5; i++) z[i] = M.vp[0x3042 + i] ? (M.vp[0x3042 + i] == 12 ? -1 : M.vp[0x3042 + i] - 1) : 0;
    return M.vp[0x3044] != 12 ? -1 : (z[0] * 10 + z[1]) * 60 + z[3] * 10 + z[4];
}
static bool uhr_leer(void) { return !M.vp[0x3042] && !M.vp[0x3043] && !M.vp[0x3044] && !M.vp[0x3045] && !M.vp[0x3046]; }
void nl_noch_min(uint8_t *min, int64_t *hoch_seit_ms, int32_t rest_s, int64_t ms);   // n_logik.c

// Restminuten beim Aufheizen: dieselbe Folge wie in test_n_logik.py
static void test_noch_min(void)
{
    g_fall = "Restminuten";
    static const int32_t LAUF[][3] = {{0, 1200, 20}, {1000, 1080, 18}, {2000, 1021, 18}, {3000, 1020, 17}, {4000, 1081, 17},
                                      {33000, 1090, 17}, {34000, 1090, 19}, {35000, 1150, 19}, {90000, 1200, 19},
                                      {100000, 1500, 19}, {110000, 1140, 19}, {131000, 1500, 19}, {160000, 1500, 19},
                                      {161000, 1500, 25}, {170000, 5, 1}, {171000, 0, 1}, {172000, 99999, 1}, {202000, 99999, 99}};
    uint8_t min = 0;
    int64_t hoch = INT64_MIN;
    for (size_t i = 0; i < sizeof LAUF / sizeof *LAUF; i++) {
        nl_noch_min(&min, &hoch, LAUF[i][1], LAUF[i][0]);
        PRUEFE(min == LAUF[i][2], "bei %d ms, %d s: %d min statt %d", (int)LAUF[i][0], (int)LAUF[i][1], min, (int)LAUF[i][2]);
    }
}

// Am Display beim Aufheizen: 4 mit zwei Ziffern (Zeichencode = Ziffer + 1, 0 leer) oder 5 ohne Schätzung
static bool noch_am_display(void)
{
    const int m = K->l.noch_min;
    if (M.vp[0x3044] || M.vp[0x3045] || M.vp[0x3046]) return false;
    if (!m) return M.vp[0x3041] == 5 && !M.vp[0x3042] && !M.vp[0x3043];
    return M.vp[0x3041] == 4 && M.vp[0x3042] == (m >= 10 ? m / 10 + 1 : 0) && M.vp[0x3043] == m % 10 + 1;
}

static void kern_durchwaermen(void)
{
    c_start("Durchwärmen am Kern", RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"bereitschaft.n_min\":2}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    g_st.zustand = RR_Z_STANDBY;
    g_st.soll_kaffee = 9300;
    g_st.soll_dampf = 12200;
    c_warte(5000);
    PRUEFE(M.vp[0x3041] == 1 && uhr_leer(), "Standby: %d", M.vp[0x3041]);
    g_st.t_kaffee = g_st.t_dampf = 2000;
    g_st.zustand = RR_Z_AUFHEIZEN;
    c_warte(5000);
    PRUEFE(noch_am_display(), "heizt: %d, %d min", M.vp[0x3041], K->l.noch_min);
    for (int t = 2500; t <= 8500; t += 500) {   // gleichmäßig wärmer: Jetzt gibt es eine Schätzung
        g_st.t_kaffee = g_st.t_dampf = (int16_t)t;
        c_warte(5000);
    }
    PRUEFE(!strcmp(K->l.phase, "aufheizen") && K->l.noch_min > 0 && M.vp[0x3041] == 4 && noch_am_display(), "Schätzung: %s %d min, %d",
           K->l.phase, K->l.noch_min, M.vp[0x3041]);
    g_st.t_kaffee = 9300;
    g_st.t_dampf = 12200;
    c_warte(3000);
    PRUEFE(M.seite == 2 && M.vp[0x3041] == 2 && M.vp[0x3042] == 0 && uhr_s() > 110 && uhr_s() <= 120, "Timer: %d %d", M.vp[0x3041], uhr_s());
    const int vorher = uhr_s();
    c_warte(30000);
    PRUEFE(uhr_s() >= vorher - 32 && uhr_s() <= vorher - 28, "läuft: %d → %d", vorher, uhr_s());
    const int rest = uhr_s();
    g_st.t_kaffee = 6000;
    c_warte(40000);
    PRUEFE(!strcmp(K->l.phase, "aufheizen") && noch_am_display(), "Rückfall: %s %d", K->l.phase, M.vp[0x3041]);
    g_st.t_kaffee = 9300;
    c_warte(3000);
    PRUEFE(!strcmp(K->l.phase, "gruppe") && uhr_s() <= rest && uhr_s() >= rest - 6, "Restzeit nach dem Rückfall: %d, vorher %d", uhr_s(), rest);
    // Der Timer läuft ab, während eine andere Seite steht: Auch dort darf keine alte Restzeit stehen bleiben
    c_menue();
    PRUEFE(M.seite == 4 && M.vp[0x3041] == 2, "im Menü: Seite %d, %d", M.seite, M.vp[0x3041]);
    g_st.zustand = RR_Z_BEREIT;
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"bereitschaft.n_min\":0}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_warte(3000);
    PRUEFE(M.seite == 4 && !strcmp(K->l.phase, "bereit") && M.vp[0x3041] == 3 && uhr_leer(), "fertig: Seite %d, %s %d, Uhr %d", M.seite, K->l.phase, M.vp[0x3041], uhr_s());
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"bereitschaft.n_min\":2}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    g_st.zustand = RR_Z_ECO;
    c_warte(5000);
    PRUEFE(M.vp[0x3041] == 1, "ECO: %d", M.vp[0x3041]);

    // „Aufheizen“ ist mit und ohne Mühle Seite 30
    c_menue();
    c_druecke(104);
    PRUEFE(M.seite == 30 && M.vp[0x303F] == 102 && M.vp[0x303D] == 0, "ohne Mühle: Seite %d, %d", M.seite, M.vp[0x303F]);
    c_druecke(109);
    PRUEFE(M.vp[0x303F] == 105 && nk_regel_zahl(K, "bereitschaft.n_min", 10) == 5, "plus: %d", M.vp[0x303F]);
    g_stand = 1;
    nanz_kern_muehle(A, &g_stand, c_muehle_stand, c_muehle_taste);
    c_warte(2000);
    PRUEFE(M.seite == 30 && M.vp[0x303D] == 1 && M.vp[0x303E] == 3, "Mühle eingerichtet: Seite %d", M.seite);
    c_druecke(102);
    PRUEFE(M.seite == 4, "zurück: %d", M.seite);
    seite_setzen(55);
    c_warte(500);
    seite_setzen(29);
    c_warte(500);
    PRUEFE(M.seite == 29, "Geräte → Mühle: %d", M.seite);
    g_stand = 0;
    c_warte(2000);
    PRUEFE(M.seite == 37, "Mühle entfernt: Seite %d", M.seite);
    c_menue();
    seite_setzen(55);
    c_warte(500);
    PRUEFE(M.vp[0x303D] == 0, "„Geräte“ ohne Mühle: %d", M.vp[0x303D]);
}

// Die drei Regeln stehen noch nicht in protokoll.yaml: für den Test in den Vertrag setzen
static void regeln_ergaenzen(void)
{
    if (strstr(g_vertrag, "muehle.einschalten")) return;
    char *a = strstr(g_vertrag, "\"regeln\"");
    a = a ? strchr(a, '[') : NULL;
    if (!a) exit(2);
    static const char NEU[] =
        "{\"id\":\"muehle.einschalten\",\"standard\":\"aufgeheizt\",\"werte\":[\"hand\",\"maschine\",\"aufgeheizt\"],\"label\":\"a\",\"text\":\"a\"},"
        "{\"id\":\"muehle.aus_mit_standby\",\"standard\":\"an\",\"werte\":[\"an\",\"aus\"],\"label\":\"c\",\"text\":\"c\"},";
    const size_t vor = (size_t)(a + 1 - g_vertrag), ganz = strlen(g_vertrag);
    char *n = calloc(1, ganz + sizeof NEU);
    memcpy(n, g_vertrag, vor);
    memcpy(n + vor, NEU, sizeof NEU - 1);
    memcpy(n + vor + sizeof NEU - 1, a + 1, ganz - vor);
    free(g_vertrag);
    g_vertrag = n;
}

// Funkwaage, die erst mit dem Hebel angeht: erster Wert nach ab_ms (−1 = nie), Pause von … bis nach dem Hebel. Gezählt werden die
// Wechsel zwischen den Fassungen, während die Seite steht
static uint32_t g_wn;
static void bezug_mit_funkwaage(const char *fall, int ab_ms, int pause_ab, int pause_bis, bool mit_am_ende)
{
    c_start(fall, RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"shot.ende_art\":\"gewicht\",\"shot.ausbeute_g\":60}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    n_waage_netz(K, &(nwk_netz_t){.eingerichtet = true, .verbunden = true});
    g_st.waage_cg = INT32_MIN;
    c_warte(3000);
    PRUEFE(M.vp[NSH_VP_WAAGE] == NSH_G_KOPIE, "auf der Hauptseite nicht bereit");
    g_st.zustand = RR_Z_BEZUG;
    g_st.eingaenge |= 1u << RR_I_HEBEL;
    g_st.ausgaenge |= 1u << RR_A_PUMPE;
    g_st.bezug_ds = 0;
    seite_setzen(3);
    int wechsel = 0, erster = -1, luecke = 0;
    bool mit = true;
    for (int t = 0; t < 20000; t += 100) {
        if (ab_ms >= 0 && t >= ab_ms && t % 200 == 0 && !(t >= pause_ab && t < pause_bis))
            n_waage_probe(K, T, &(nwg_probe_t){.start = 9, .nr = ++g_wn, .ms = (uint32_t)T, .cg = t < 8000 ? 0 : (t - 8000) / 5, .ok = true});
        c_warte(100);
        g_st.bezug_ds++;
        const bool jetzt = M.vp[NSH_VP_WAAGE] == NSH_G_KOPIE, wert = M.vp[NSH_VP_WAAGE_TEXT + 16] && M.vp[NSH_VP_WAAGE_TEXT + 16] != NSH_GROSS_AB + 12;
        wechsel += jetzt != mit, mit = jetzt;
        if (jetzt && wert && erster < 0) erster = t;
        if (jetzt && !wert && erster >= 0) luecke++;
        if (t < 5500) PRUEFE(jetzt, "%d ms: Fassung ohne Waage", t);
        nwk_anzeige_t w;
        nwk_anzeige(K, &w);
        PRUEFE(mit_am_ende == !w.null_weg || t < 6500, "%d ms: Nullwert weg %d", t, w.null_weg);
    }
    PRUEFE(mit == mit_am_ende && wechsel == !mit_am_ende, "%d Wechsel, am Ende mit Waage %d", wechsel, mit);
    if (ab_ms < 0) PRUEFE(erster < 0, "Gewicht ohne Waage nach %d ms", erster);
    else PRUEFE(erster >= ab_ms && erster <= ab_ms + 900, "erster Wert nach %d ms", erster);
    PRUEFE((luecke > 0) == (pause_bis - pause_ab > 2000), "%d-mal kein Gewicht", luecke);
    g_st.zustand = RR_Z_BEREIT;
    g_st.eingaenge &= ~(1u << RR_I_HEBEL);
    g_st.ausgaenge = 0;
    c_warte(3000);
}
static void kern_waage_spaet(void)
{
    g_fw = 0x0110;
    bezug_mit_funkwaage("Waage: erster Wert nach 1 s", 1000, 0, 0, true);
    bezug_mit_funkwaage("Waage: erster Wert nach 3 s", 3000, 0, 0, true);
    bezug_mit_funkwaage("Waage: erster Wert nach 5 s", 5000, 0, 0, true);
    bezug_mit_funkwaage("Waage: nie ein Wert", -1, 0, 0, false);
    bezug_mit_funkwaage("Waage: Funkpause 1,6 s im Bezug", 1000, 12000, 13600, true);
    bezug_mit_funkwaage("Waage: Funkpause 4 s im Bezug", 1000, 12000, 16000, true);
}

static int ziel_regel(int i)
{
    int idx = -1;
    nv_regel(&K->v, NL_ZIEL_ID[i], &idx);
    return idx;
}

// Seite 99 „Rezept“: je Angabe − und +
#define WERT_MINUS(w) (NSH_T_WERT + 2 * NSH_W_##w)
#define WERT_PLUS(w) (WERT_MINUS(w) + 1)
static const uint16_t *werte_vp(int zeichen) { return &M.vp[NSH_VP_WERTE + 2 + 3 * zeichen]; }
// Was die Zeile zeigt, als Kennung ihrer Zeichen: gleich heißt gleicher Text
static uint32_t zeile_99(int w)
{
    static const int AB[NSH_W_ANZAHL + 1] = NSH_WERTE_AB;
    uint32_t h = 0;
    for (int i = AB[w]; i < AB[w + 1]; i++) h = h * 1000003u + werte_vp(i)[0] * 31u + werte_vp(i)[2];
    return h;
}
#define REZEPT_PRUEFE(d, a, v, b, k)                                                                                                       \
    PRUEFE(nrz_aktiv(K)->dosis == (d) && nrz_aktiv(K)->ausbeute == (a) && nrz_aktiv(K)->von == (v) && nrz_aktiv(K)->bis == (b) &&          \
               nrz_aktiv(K)->kaffee == (k),                                                                                                \
           "Rezept %d %d %d–%d %d", nrz_aktiv(K)->dosis, nrz_aktiv(K)->ausbeute, nrz_aktiv(K)->von, nrz_aktiv(K)->bis, nrz_aktiv(K)->kaffee)
#define PLATINE_PRUEFE(k, an, ms, pause)                                                                                                   \
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == (k) * 100 && g_einst[RR_E_VORBRUEHEN_AN] == (an) &&                                                \
               (!(an) || (g_einst[RR_E_VORBRUEHEN_MS] == (ms) && g_einst[RR_E_VORBRUEHEN_PAUSE] == (pause))),                              \
           "Platine %d °C, %d %d %d", (int)g_einst[RR_E_SOLL_KAFFEE] / 100, (int)g_einst[RR_E_VORBRUEHEN_AN],                              \
           (int)g_einst[RR_E_VORBRUEHEN_MS], (int)g_einst[RR_E_VORBRUEHEN_PAUSE])

static void kern_rezeptwerte(void)
{
    g_fw = 0x0110;
    c_start("Seite Rezept: jede Angabe im aktiven Rezept", RR_G_ORIGINALPLATINE, NULL);
    c_warte(3000);
    PRUEFE(c_rest("POST", "/api/v1/rezepte",
                  "{\"kurzname\":\"Crema\",\"dosis_g\":18,\"ausbeute_g\":38,\"ziel_von_s\":23,\"ziel_bis_s\":28,\"kaffee_soll\":95,"
                  "\"vorbruehen_an\":true,\"vorbruehen_ms\":3000,\"vorbruehen_pause_ms\":5000}", g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Leer\"}", g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":1}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    c_warte(6000);
    PLATINE_PRUEFE(95, 1, 3000, 5000);
    // Der Kern meldet aus dem Menü heraus die 4 weiter, auch dort gelten die Tasten; die Werte stehen schon da, bevor 99 aufgeht
    c_menue();
    c_warte(3000);
    PRUEFE(M.vp[NSH_VP_WERTE] == NSH_G_BEFEHL && werte_vp(0)[2] && zeile_99(NSH_W_PAUSE), "nicht im Voraus");
    uint32_t vorher[NSH_W_ANZAHL];
    for (int w = 0; w < NSH_W_ANZAHL; w++) vorher[w] = zeile_99(w);
    const uint32_t geschrieben = nrz_shots_stand(K);
    for (int w = 0; w < NSH_W_ANZAHL; w++) {
        taste(NSH_T_WERT + 2 * w + 1);
        c_warte(500);
        for (int i = 0; i < NSH_W_ANZAHL; i++) PRUEFE((zeile_99(i) != vorher[i]) == (i <= w), "nach + in Zeile %d: Zeile %d", w, i);
    }
    PRUEFE(nrz_shots_stand(K) == geschrieben, "schon beim Tippen gespeichert");
    c_warte(5000);
    REZEPT_PRUEFE(185, 390, 24, 29, 96);
    PLATINE_PRUEFE(96, 1, 3500, 5500);
    nsh_rezept_t r;
    PRUEFE(nrz_shots_rezept(K, 1, &r) && r.vorbr == 2 && r.vorbr_ms == 3500 && r.pause_ms == 5500, "Vorbrühen im Rezept %d %d %d", r.vorbr, r.vorbr_ms, r.pause_ms);
    for (int w = 0; w < NSH_W_ANZAHL; w++) c_druecke(NSH_T_WERT + 2 * w);
    c_warte(5000);
    REZEPT_PRUEFE(180, 380, 23, 28, 95);
    PLATINE_PRUEFE(95, 1, 3000, 5000);
    for (int w = 0; w < NSH_W_ANZAHL; w++) PRUEFE(zeile_99(w) == vorher[w], "zurück, Zeile %d", w);
    // Vorbrühen unter die kleinste Zeit ist aus, dann hat die Pause nichts zu sagen; + schaltet wieder ein
    M.taste_ms = T, seite_setzen(99);
    for (int i = 0; i < 6; i++) taste(WERT_MINUS(VORBR)), c_warte(300);
    const uint32_t strich = zeile_99(NSH_W_PAUSE);
    taste(WERT_PLUS(PAUSE)), c_warte(300);
    PRUEFE(zeile_99(NSH_W_PAUSE) == strich && strich != vorher[NSH_W_PAUSE], "Pause ohne Vorbrühen");
    c_warte(5000);
    PRUEFE(nrz_shots_rezept(K, 1, &r) && r.vorbr == 1, "aus: %d", r.vorbr);
    PLATINE_PRUEFE(95, 0, 0, 0);
    taste(WERT_PLUS(VORBR)), c_warte(5000);
    PRUEFE(nrz_shots_rezept(K, 1, &r) && r.vorbr == 2 && r.vorbr_ms == 500 && r.pause_ms == 5000, "wieder an: %d %d %d", r.vorbr, r.vorbr_ms, r.pause_ms);
    PLATINE_PRUEFE(95, 1, 500, 5000);
    // Wer die Seite gleich verlässt, verliert nichts; Dosis und Ausbeute stellen nichts an der Maschine
    M.taste_ms = T, seite_setzen(99);
    c_warte(300);
    taste(WERT_PLUS(DOSIS)), c_warte(100);
    seite_setzen(2);
    c_warte(300);
    PRUEFE(nrz_aktiv(K)->dosis == 185, "Seite verlassen: %d", nrz_aktiv(K)->dosis);
    // Krumme Werte aus der App rasten ein
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", "{\"dosis_g\":18.2,\"ausbeute_g\":37.4}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    M.taste_ms = T, seite_setzen(99);
    c_warte(1000);
    taste(WERT_PLUS(DOSIS)), c_warte(100), taste(WERT_MINUS(AUSBEUTE)), c_warte(2500);
    REZEPT_PRUEFE(185, 370, 23, 28, 95);
    // Im Bezug meldet die Hauptplatine diese Codes auch von Seite 3: Dort bewirken sie nichts
    seite_setzen(3);
    for (int w = 0; w < NSH_W_ANZAHL; w++) taste(NSH_T_WERT + 2 * w), c_warte(50);
    c_warte(3000);
    REZEPT_PRUEFE(185, 370, 23, 28, 95);
    // Ein anderes Rezept wird aktiv, während eine Änderung noch wartet: Sie gehört dem alten
    M.taste_ms = T, seite_setzen(99);
    c_warte(500);
    taste(WERT_PLUS(KAFFEE)), c_warte(200);
    const uint32_t mit = zeile_99(NSH_W_DOSIS);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":2}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    c_warte(3000);
    PRUEFE(nrz_rezept(K, 1)->kaffee == 96 && !nrz_aktiv(K)->kaffee, "%d %d", nrz_rezept(K, 1)->kaffee, nrz_aktiv(K)->kaffee);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9500, "Platine %d", (int)g_einst[RR_E_SOLL_KAFFEE]);
    // Leeres Rezept: Die Seite zeigt, was gilt, und der erste Tipp geht von dort aus. Nur das Getippte kommt ins Rezept
    PRUEFE(zeile_99(NSH_W_DOSIS) != mit, "anderes Rezept, alte Seite");
    M.taste_ms = T;
    taste(WERT_PLUS(KAFFEE)), c_warte(5000);
    REZEPT_PRUEFE(0, 0, 0, 0, 96);
    PLATINE_PRUEFE(96, 1, 500, 5000);

    // „Verwenden“ (31) stellt die Temperatur wirklich um, auch wenn die Maschine gerade eine andere hat
    M.taste_ms = T, seite_setzen(4);
    c_warte(500);
    c_druecke(NSH_T_MENUE);
    c_druecke(NSH_T_REZEPTE);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", "{\"kaffee_soll\":92}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_warte(1000);
    for (int z = 0; z < 2 && nrz_aktiv(K)->id != 1; z++) {
        M.taste_ms = T, seite_setzen(26), c_warte(900);
        c_druecke(NSH_T_ZEILE + z);
        c_druecke(NSH_T_VERWENDEN);
    }
    c_warte(4000);
    PRUEFE(nrz_aktiv(K)->id == 1 && g_einst[RR_E_SOLL_KAFFEE] == 9200, "Verwenden: Rezept %d, Platine %d", (int)nrz_aktiv(K)->id,
           (int)g_einst[RR_E_SOLL_KAFFEE]);

    c_start("Seite Rezept ohne aktives Rezept", RR_G_ORIGINALPLATINE, NULL);
    c_warte(3000);
    c_menue();
    M.taste_ms = T, seite_setzen(99);
    c_warte(3000);
    PRUEFE(!nrz_aktiv(K) && werte_vp(NSH_WERTE_NAME)[2], "„Ohne Rezept“ steht da");
    for (int w = 0; w < NSH_W_ANZAHL; w++) taste(NSH_T_WERT + 2 * w + 1), c_warte(300);
    c_warte(6000);
    PRUEFE(nk_regel_zahl(K, "shot.dosis_doppelt_g", 0) == 18 && nk_regel_zahl(K, "shot.ausbeute_g", 0) == 30, "Regeln %g %g",
           nk_regel_zahl(K, "shot.dosis_doppelt_g", 0), nk_regel_zahl(K, "shot.ausbeute_g", 0));
    PRUEFE(nk_regel_zahl(K, "shot.ziel_von_s", 0) == 26 && nk_regel_zahl(K, "shot.ziel_bis_s", 0) == 31, "Regeln %g–%g",
           nk_regel_zahl(K, "shot.ziel_von_s", 0), nk_regel_zahl(K, "shot.ziel_bis_s", 0));
    PLATINE_PRUEFE(94, 1, 500, 3500);
}

// „Bearbeiten“ auf 31: 99 und 58 stellen das gewählte Rezept, auch wenn gerade ein anderes aktiv ist. Die Maschine bleibt, wie sie ist
static void kern_bearbeiten(void)
{
    g_fw = 0x0110;
    c_start("Rezept bearbeiten, das nicht aktiv ist", RR_G_ORIGINALPLATINE, NULL);
    c_warte(3000);
    // Ohne Rezept steht oben „Ohne Rezept“, dahinter alle; die Seite zeigt die allgemeinen Werte
    c_menue();
    c_druecke(NSH_T_MENUE_REZEPTE);
    PRUEFE(M.seite == 26 && M.vp[NSH_VP_SCHALTER] == 1 && M.vp[NSH_VP_LISTE + 4], "Menü → %d, Reiter %d", M.seite, M.vp[NSH_VP_SCHALTER]);
    c_druecke(NSH_T_ZEILE);
    c_warte(1500);                                // beim ersten Mal gehen erst alle Zeichen der Seite hinaus
    PRUEFE(M.seite == 31 && M.vp[NSH_VP_KNOEPFE + 1] == 3 && M.vp[NSH_VP_REZEPT + 4], "Ohne Rezept: Seite %d, %d Kopien", M.seite, M.vp[NSH_VP_KNOEPFE + 1]);
    M.taste_ms = T, seite_setzen(99);
    c_warte(900);
    taste(WERT_PLUS(AUSBEUTE)), c_warte(300);
    M.taste_ms = T, seite_setzen(58);
    c_warte(900);
    c_druecke(220);
    PRUEFE(nk_regel_zahl(K, "shot.ausbeute_g", 0) == 30 && !strcmp(nk_regel_text(K, "shot.ende_art", ""), "gewicht"), "ohne Rezept gelten die Regeln");

    PRUEFE(c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Crema\",\"dosis_g\":18,\"ausbeute_g\":38,\"ziel_von_s\":23,\"ziel_bis_s\":28,\"kaffee_soll\":95}",
                  g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Huila\",\"dosis_g\":16,\"ausbeute_g\":45,\"ziel_von_s\":30,\"ziel_bis_s\":35,\"kaffee_soll\":91}",
                  g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":1}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    M.taste_ms = T, seite_setzen(4);
    c_warte(6000);
    const uint32_t aktiv = zeile_99(NSH_W_KAFFEE);
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"shot.warn_ab_s\":40}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_druecke(NSH_T_MENUE_REZEPTE);
    nsh_zeile_t z[NSH_ZEILEN];
    PRUEFE(nrz_shots_liste(K, false, 0, z) == 2, "mit aktivem Rezept keine Zeile „Ohne Rezept“");
    c_druecke(NSH_T_ZEILE + (z[1].id == 2));
    PRUEFE(M.seite == 31 && !M.vp[NSH_VP_KNOEPFE], "Huila: Seite %d", M.seite);
    c_warte(3000);
    PRUEFE(zeile_99(NSH_W_KAFFEE) != aktiv, "99 steht nicht schon im Voraus bereit");
    M.taste_ms = T, seite_setzen(99);
    c_warte(300);
    taste(WERT_PLUS(DOSIS)), c_warte(100), taste(WERT_MINUS(AUSBEUTE)), c_warte(100), taste(WERT_MINUS(KAFFEE)), c_warte(100);
    for (int i = 0; i < 8; i++) taste(WERT_PLUS(BIS)), c_warte(100);
    M.taste_ms = T;
    c_warte(4000);
    const nrz_rezept_t *h = nrz_rezept(K, 2);
    PRUEFE(h->dosis == 165 && h->ausbeute == 440 && h->kaffee == 90 && h->von == 30 && h->bis == 43, "Huila %d %d %d %d–%d", h->dosis, h->ausbeute, h->kaffee, h->von, h->bis);
    REZEPT_PRUEFE(180, 380, 23, 28, 95);
    PRUEFE(g_einst[RR_E_SOLL_KAFFEE] == 9500 && nk_regel_zahl(K, "shot.warn_ab_s", 0) == 40, "Maschine verstellt: %d, %g", (int)g_einst[RR_E_SOLL_KAFFEE],
           nk_regel_zahl(K, "shot.warn_ab_s", 0));
    M.taste_ms = T, seite_setzen(58);
    c_warte(900);
    c_druecke(222), c_druecke(224), c_druecke(225);
    h = nrz_rezept(K, 2);
    PRUEFE(h->ende_art == NWG_ART_ZUERST + 1 && h->ausbeute == 450 && h->bis == 42 && M.vp[NSH_VP_ENDE + 29] == 4, "Ende: %d, %d, %d, %d", h->ende_art, h->ausbeute, h->bis,
           M.vp[NSH_VP_ENDE + 29]);
    PRUEFE(!nrz_aktiv(K)->ende_art && nrz_aktiv(K)->ausbeute == 380 && nrz_aktiv(K)->bis == 28, "das aktive bleibt");
    // In der App gelöscht, während es am Display offen ist: kein Tipp darf ein anderes treffen
    M.taste_ms = T, seite_setzen(99);
    c_warte(900);
    PRUEFE(c_rest("POST", "/api/v1/rezepte/2/loeschen", NULL, g_t, sizeof g_t) == 200, "löschen: %s", g_t);
    c_warte(900);
    PRUEFE(!werte_vp(NSH_WERTE_NAME)[2], "der Name bleibt stehen");
    taste(WERT_PLUS(DOSIS)), c_warte(300);
    M.taste_ms = T, seite_setzen(58);
    c_warte(900);
    c_druecke(220), c_druecke(224), c_druecke(226);
    c_warte(2500);
    REZEPT_PRUEFE(180, 380, 23, 28, 95);
    PRUEFE(!nrz_aktiv(K)->ende_art && nk_regel_zahl(K, "shot.ausbeute_g", 0) == 30, "gelöscht: %d, %g", nrz_aktiv(K)->ende_art, nk_regel_zahl(K, "shot.ausbeute_g", 0));
    // Zurück auf der Hauptseite ist die Wahl vergessen
    M.taste_ms = T, seite_setzen(2);
    c_warte(900);
    M.taste_ms = T, seite_setzen(99);
    c_warte(900);
    PRUEFE(zeile_99(NSH_W_KAFFEE) == aktiv, "wieder das aktive");
}

// „Neues Rezept“ unter der Liste: legt eines mit dem an, was gerade gilt, und öffnet es. Verwendet wird es erst auf Wunsch
static int rezepte_n(void)
{
    nsh_zeile_t z[NSH_ZEILEN];
    return nrz_shots_liste(K, false, 0, z) - !nrz_aktiv(K);
}
static void auf_liste(void)
{
    M.taste_ms = T, seite_setzen(26);
    c_warte(900);
}
static void kern_neu(void)
{
    g_fw = 0x0110;
    c_start("Neues Rezept am Display", RR_G_ORIGINALPLATINE, NULL);
    c_warte(3000);
    c_menue();
    c_druecke(NSH_T_MENUE_REZEPTE);
    PRUEFE(M.seite == 26 && !M.vp[NSH_VP_NEU], "Liste: Seite %d, zugedeckt %d", M.seite, M.vp[NSH_VP_NEU]);
    taste(NSH_T_NEU), taste(NSH_T_NEU);     // Doppeltipp, bevor die Seite wechselt
    c_warte(1500);
    nsh_rezept_t r = {0};
    PRUEFE(M.seite == 31 && rezepte_n() == 1 && nrz_shots_rezept(K, 1, &r), "Seite %d, %d Rezepte", M.seite, rezepte_n());
    PRUEFE(!strcmp(r.name, "Rezept 1") && r.kaffee == 93 && r.vorbr == 1 && r.von == 25 && r.bis == 30 && r.ende_art == NWG_ART_AUS && !r.aktiv && !nrz_aktiv(K),
           "„%s“ %d %d %d–%d %d", r.name, r.kaffee, r.vorbr, r.von, r.bis, r.ende_art);
    // Unberührt bleibt es das neue
    auf_liste();
    c_druecke(NSH_T_NEU);
    PRUEFE(M.seite == 31 && rezepte_n() == 1, "%d Rezepte", rezepte_n());
    M.taste_ms = T, seite_setzen(99);
    c_warte(900);
    taste(WERT_PLUS(DOSIS)), c_warte(3000);
    PRUEFE(nrz_rezept(K, 1)->dosis == 180, "gleich bearbeiten: %d", nrz_rezept(K, 1)->dosis);
    auf_liste();
    c_druecke(NSH_T_NEU);
    PRUEFE(rezepte_n() == 2 && nrz_shots_rezept(K, 2, &r) && !strcmp(r.name, "Rezept 2") && !r.dosis, "„%s“ mit %d", r.name, r.dosis);

    // Mit aktivem Rezept beginnt es mit dessen Werten, auch wenn zuletzt ein anderes angesehen wurde. Das aktive bleibt, wie es ist
    PRUEFE(c_rest("POST", "/api/v1/rezepte",
                  "{\"kurzname\":\"Crema\",\"dosis_g\":18.5,\"ausbeute_g\":38,\"ziel_von_s\":23,\"ziel_bis_s\":28,\"kaffee_soll\":95,\"ende_art\":\"zuerst\",\"ende_s\":33,"
                  "\"vorbruehen_an\":true,\"vorbruehen_ms\":3000,\"vorbruehen_pause_ms\":5000}", g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":3}", g_t, sizeof g_t) == 200, "aktiv: %s", g_t);
    c_warte(5000);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", "{\"kurzname\":\"Huila\"}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    auf_liste();
    nsh_zeile_t z[NSH_ZEILEN];
    nrz_shots_liste(K, false, 0, z);
    c_druecke(NSH_T_ZEILE + (z[0].id == 3));
    PRUEFE(M.seite == 31, "Seite %d", M.seite);
    auf_liste();
    c_druecke(NSH_T_NEU);
    PRUEFE(M.seite == 31 && nrz_shots_rezept(K, 4, &r) && !strcmp(r.name, "Rezept 1"), "kleinste freie Nummer: „%s“", r.name);
    PRUEFE(r.dosis == 185 && r.ausbeute == 380 && r.von == 23 && r.bis == 28 && r.kaffee == 95 && r.ende_art == NWG_ART_ZUERST && r.vorbr == 2 && r.vorbr_ms == 3000 &&
               r.pause_ms == 5000 && nrz_rezept(K, 4)->ende_s == 33,
           "%d %d %d–%d %d %d %d %d %d %d", r.dosis, r.ausbeute, r.von, r.bis, r.kaffee, r.ende_art, r.vorbr, r.vorbr_ms, r.pause_ms, nrz_rezept(K, 4)->ende_s);
    PRUEFE(nrz_aktiv(K)->id == 3, "aktiv ist %d", (int)nrz_aktiv(K)->id);
    // Ein Tipp auf 99, der noch nicht geschrieben ist, gehört in das alte und auch in das neue
    M.taste_ms = T, seite_setzen(2);
    c_warte(900);
    M.taste_ms = T, seite_setzen(99);
    c_warte(900);
    taste(WERT_PLUS(KAFFEE)), c_warte(100);
    M.seite = 26, taste(NSH_T_NEU);
    c_warte(3000);
    PRUEFE(nrz_aktiv(K)->kaffee == 96 && nrz_rezept(K, 5) && nrz_rezept(K, 5)->kaffee == 96, "%d", nrz_aktiv(K)->kaffee);
    // Zwanzig sind genug: Statt der Taste steht, dass kein Platz ist
    for (int i = rezepte_n(); i < 20; i++) c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"X\"}", g_t, sizeof g_t);
    M.seite = 31, auf_liste(), c_druecke(NSH_T_REZEPTE);
    c_warte(1500);
    PRUEFE(rezepte_n() == 20 && M.vp[NSH_VP_NEU] == NSH_G_KOPIE, "%d Rezepte, zugedeckt %d", rezepte_n(), M.vp[NSH_VP_NEU]);
    c_druecke(NSH_T_NEU);
    PRUEFE(M.seite == 26 && rezepte_n() == 20, "voll: Seite %d, %d Rezepte", M.seite, rezepte_n());

    // Löschen: erst die Frage, dann weg, auch das aktive. Ein halb geschriebener Tipp geht mit
    PRUEFE(nrz_aktiv(K)->id == 3, "aktiv ist %d", (int)nrz_aktiv(K)->id);
    const nrz_vorbr_t vb = nrz_vorbr_jetzt(K);
    const double soll = K->wert[RP_W_KESSEL_KAFFEE_SOLL].z;
    PRUEFE(nwk_ende_art(K, nrz_aktiv(K)) == NWG_ART_ZUERST, "Ende %d", nwk_ende_art(K, nrz_aktiv(K)));
    M.taste_ms = T, seite_setzen(2);
    c_warte(900);
    M.taste_ms = T, seite_setzen(99);
    c_warte(900);
    taste(WERT_PLUS(DOSIS)), c_warte(100);
    M.seite = 26;
    nrz_shots_liste(K, false, 0, z);
    c_druecke(NSH_T_REZEPTE);
    int i3 = 0;
    while (i3 < 4 && z[i3].id != 3) i3++;
    c_druecke(NSH_T_ZEILE + i3), c_warte(1500);
    PRUEFE(M.seite == 31 && z[i3].id == 3, "Seite %d, Rezept %u", M.seite, (unsigned)z[i3].id);
    static uint16_t vor[NSH_VP_KNOEPFE + 32 - NSH_VP_REZEPT];
    memcpy(vor, &M.vp[NSH_VP_REZEPT], sizeof vor);
    const uint16_t kopien = M.vp[NSH_VP_KNOEPFE + 1];
    taste(NSH_T_LOESCHEN);
    int steht = 0;                                                      // wann sich Schrift und Kopien zuletzt änderten
    for (int i = 1; i <= 700; i++) {
        c_warte(1);
        if (memcmp(vor, &M.vp[NSH_VP_REZEPT], sizeof vor)) steht = i, memcpy(vor, &M.vp[NSH_VP_REZEPT], sizeof vor);
    }
    PRUEFE(steht && steht <= 500 && M.vp[NSH_VP_KNOEPFE + 1] == kopien + 1, "„Wirklich?“ steht nach %d ms, %d Kopien", steht, M.vp[NSH_VP_KNOEPFE + 1]);   // DOPPELT_MS liegt darüber
    taste(NSH_T_LOESCHEN);
    for (int i = 0; i < 6; i++) c_warte(300), taste(NSH_T_LOESCHEN);
    PRUEFE(rezepte_n() == 20 && M.seite == 31, "schnelles Tippen löscht nicht: %d", rezepte_n());
    c_warte(1100), c_druecke(NSH_T_LOESCHEN), c_warte(1500);
    PRUEFE(rezepte_n() == 19 && !nrz_rezept(K, 3) && !nrz_aktiv(K) && M.seite == 26, "gelöscht: %d Rezepte, Seite %d", rezepte_n(), M.seite);
    PRUEFE(!M.vp[NSH_VP_NEU], "wieder Platz für ein neues: %d", M.vp[NSH_VP_NEU]);
    c_warte(4000);
    PRUEFE(rezepte_n() == 19, "es kommt nicht wieder: %d", rezepte_n());
    // Temperatur und Vorbrühen stehen in der Hauptplatine und bleiben. Das Ende kam aus dem Rezept, jetzt gilt das allgemeine
    const nrz_vorbr_t nun = nrz_vorbr_jetzt(K);
    PRUEFE(K->wert[RP_W_KESSEL_KAFFEE_SOLL].z == soll && nun.an == vb.an && nun.ms == vb.ms && nun.da == vb.da, "%g → %g, Vorbrühen %d %d", soll, K->wert[RP_W_KESSEL_KAFFEE_SOLL].z, nun.an, nun.ms);
    PRUEFE(nwk_ende_art(K, NULL) == NWG_ART_AUS, "Ende %d", nwk_ende_art(K, NULL));
}

static void kern_anzeigen(void)
{
    g_fw = 0x0109;
    c_start("Shots am Kern: Wege", RR_G_ORIGINALPLATINE, NULL);
    c_warte(2000);
    c_druecke(NSH_T_LEISTE);
    PRUEFE(M.seite == 26, "Leiste → %d", M.seite);
    PRUEFE(M.vp[0x3954] != 0, "Liste leer");
    seite_setzen(2);
    c_warte(900);
    c_menue();
    c_druecke(NSH_T_MENUE);
    PRUEFE(M.seite == 26, "Menüzeile → %d", M.seite);
    seite_setzen(99);                   // Rezept: Seite des Kerns, die Tasten gehen an den ESP
    c_warte(900);
    c_druecke(WERT_PLUS(VON));
    c_druecke(WERT_PLUS(BIS));
    c_warte(2000);
    seite_setzen(4);
    c_warte(900);
    PRUEFE(M.seite == 4 && M.vp[0x39F0] == 1 && M.vp[0x39F1] == 1, "Seite %d, Ziel %d %d", M.seite, M.vp[0x39F0], M.vp[0x39F1]);
    // „Ende des Bezugs“: stellt die Regeln der App. Erst wer nach Gewicht enden will, bekommt ein Ziel
    seite_setzen(58);
    c_warte(900);
    PRUEFE(M.vp[NSH_VP_ENDE + 29] == 1 && isnan(nk_regel_zahl(K, "shot.ausbeute_g", NAN)), "ab Werk aus: %d", M.vp[NSH_VP_ENDE + 29]);
    static const char *const ART[] = {"aus", "gewicht", "zeit", "zuerst"};
    c_druecke(221);
    PRUEFE(M.vp[NSH_VP_ENDE + 29] == 3 && isnan(nk_regel_zahl(K, "shot.ausbeute_g", NAN)), "Zeit braucht kein Gewicht");
    for (int i = 3; i >= 0; i--) {
        c_druecke((uint16_t)(219 + i));
        PRUEFE(!strcmp(nk_regel_text(K, "shot.ende_art", ""), ART[i]) && M.vp[NSH_VP_ENDE + 29] == i + 1, "Art %s", nk_regel_text(K, "shot.ende_art", ""));
        PRUEFE(nk_regel_zahl(K, "shot.ausbeute_g", 0) == 30, "Zielgewicht %g", nk_regel_zahl(K, "shot.ausbeute_g", 0));
    }
    c_druecke(224), c_druecke(224), c_druecke(223), c_druecke(225), c_druecke(225), c_druecke(226);
    PRUEFE(nk_regel_zahl(K, "shot.ausbeute_g", 0) == 31 && nk_regel_zahl(K, "shot.ende_s", 0) == 34, "%g g, %g s", nk_regel_zahl(K, "shot.ausbeute_g", 0),
           nk_regel_zahl(K, "shot.ende_s", 0));
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"shot.ausbeute_g\":28.5,\"shot.ende_s\":180}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_druecke(226), c_druecke(223);
    PRUEFE(nk_regel_zahl(K, "shot.ausbeute_g", 0) == 28 && nk_regel_zahl(K, "shot.ende_s", 0) == 180, "auf ganze, an der Grenze: %g g, %g s",
           nk_regel_zahl(K, "shot.ausbeute_g", 0), nk_regel_zahl(K, "shot.ende_s", 0));
    // Mit aktivem Rezept ändert Seite 58 das Rezept, die allgemeinen Regeln bleiben. Seine Zeitgrenze ist sein „bis“
    PRUEFE(c_rest("POST", "/api/v1/rezepte", "{\"kurzname\":\"Crema\",\"ziel_von_s\":23,\"ziel_bis_s\":28}", g_t, sizeof g_t) < 300, "POST: %s", g_t);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/aktiv", "{\"id\":1}", g_t, sizeof g_t) == 200 && nrz_aktiv(K), "aktiv: %s", g_t);
    c_warte(5000);
    seite_setzen(58);
    c_warte(900);
    PRUEFE(M.vp[NSH_VP_ENDE + 29] == 1, "ohne eigene Wahl gilt die allgemeine: %d", M.vp[NSH_VP_ENDE + 29]);
    c_druecke(222);
    // „Rezept“ (99): − und + stellen das Shot-Ziel im aktiven Rezept, damit Anzeige und Zeitgrenze gleich bleiben. Die Regeln bleiben
    const double regel_von = nk_regel_zahl(K, "shot.ziel_von_s", 0), regel_bis = nk_regel_zahl(K, "shot.ziel_bis_s", 0);
    for (int hand = 0; hand < 2; hand++) {      // auch, wenn vorher jemand die Zielzeit über das Rezept hinweg gestellt hat
        PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", "{\"ziel_von_s\":23,\"ziel_bis_s\":28,\"ende_s\":40}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
        K->rz.ziel_hand = hand;
        if (hand) K->regel[ziel_regel(0)].z = 23, K->regel[ziel_regel(1)].z = 28;
        c_warte(1000);
        seite_setzen(99);
        c_warte(900);
        c_druecke(WERT_PLUS(BIS)), c_druecke(WERT_MINUS(VON));
        seite_setzen(4);
        c_warte(900);
        const nrz_rezept_t *r99 = nrz_aktiv(K);
        PRUEFE(r99->von == 22 && r99->bis == 29 && !r99->ende_s && !K->rz.ziel_hand, "Rezept %d–%d, Ende %d, von Hand %d", r99->von, r99->bis, r99->ende_s,
               K->rz.ziel_hand);
        PRUEFE(M.vp[0x39F0] == 22 - 25 + 65536 && M.vp[0x39F1] == 65535, "Anzeige %d %d", M.vp[0x39F0], M.vp[0x39F1]);
        PRUEFE(nwk_ende_s(K, r99) == 29, "Zeitgrenze %g", (double)nwk_ende_s(K, r99));
        PRUEFE(hand || (nk_regel_zahl(K, "shot.ziel_von_s", 0) == regel_von && nk_regel_zahl(K, "shot.ziel_bis_s", 0) == regel_bis), "Regeln verstellt");
    }
    // „zu lang ab“ rückt nach, sobald das Ziel es erreicht
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"shot.warn_ab_s\":30}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    seite_setzen(99);
    c_druecke(WERT_PLUS(BIS)), c_warte(1500);
    PRUEFE(nrz_aktiv(K)->bis == 30 && nk_regel_zahl(K, "shot.warn_ab_s", 0) == 31 && !K->rz.ziel_hand, "bis %d, warnt ab %g", nrz_aktiv(K)->bis,
           nk_regel_zahl(K, "shot.warn_ab_s", 0));
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", "{\"ziel_von_s\":23,\"ziel_bis_s\":28}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    seite_setzen(58);
    c_warte(900);
    const nrz_rezept_t *rz = nrz_aktiv(K);
    PRUEFE(rz->ende_art == NWG_ART_ZUERST + 1 && rz->ausbeute == 300 && M.vp[NSH_VP_ENDE + 29] == 4, "zuerst: %d, %d", rz->ende_art, rz->ausbeute);
    c_druecke(224), c_druecke(226), c_druecke(226), c_druecke(225);
    rz = nrz_aktiv(K);
    PRUEFE(rz->ausbeute == 310 && rz->von == 23 && rz->bis == 29 && !rz->ende_s, "%d, %d–%d, %d", rz->ausbeute, rz->von, rz->bis, rz->ende_s);
    for (int i = 0; i < 8; i++) c_druecke(225);
    PRUEFE(nrz_aktiv(K)->bis == 24, "nie bis an „von“: %d", nrz_aktiv(K)->bis);
    PRUEFE(!strcmp(nk_regel_text(K, "shot.ende_art", ""), "aus") && nk_regel_zahl(K, "shot.ausbeute_g", 0) == 28 && nk_regel_zahl(K, "shot.ende_s", 0) == 180,
           "die allgemeinen Regeln bleiben");
    PRUEFE(c_rest("GET", "/api/v1/zustand", NULL, g_t, sizeof g_t) == 200 && strstr(g_t, "\"art\":\"zuerst\",\"quelle\":\"rezept\",\"zeit_s\":24"), "Zustand");
    // Das Rezept entscheidet auch, ob der Hebel die Waage einschaltet
    static const struct { const char *art; bool mit; } MIT[] = {{"zeit", false}, {"aus", false}, {"gewicht", true}, {"verhaeltnis", true}, {"zuerst", true}};
    for (int i = 0; i < 5; i++) {
        snprintf(g_t, sizeof g_t, "{\"ende_art\":\"%s\"}", MIT[i].art);
        static char k99[64];
        snprintf(k99, sizeof k99, "%s", g_t);
        PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", k99, g_t, sizeof g_t) == 200, "PUT: %s", g_t);
        c_warte(1000);
        nwk_maschine_t ma;
        n_waage_maschine(K, &ma);
        PRUEFE(ma.ratio == !strcmp(MIT[i].art, "verhaeltnis"), "%s: ratio %d", MIT[i].art, ma.ratio);
        PRUEFE(ma.ohne == !MIT[i].mit, "%s: Hebel schaltet die Waage %d", MIT[i].art, !ma.ohne);
        snprintf(k99, sizeof k99, "\"beim_bezug\":%s", MIT[i].mit ? "true" : "false");
        PRUEFE(c_rest("GET", "/api/v1/zustand", NULL, g_t, sizeof g_t) == 200 && strstr(g_t, k99), "%s im Zustand", MIT[i].art);
    }
    c_druecke(220);
    PRUEFE(nrz_aktiv(K)->ende_art == NWG_ART_GEWICHT + 1, "Gewicht am Display: %d", nrz_aktiv(K)->ende_art);
    // Brew Ratio (161): Was zum Rechnen fehlt, wird vorbelegt. Danach hält „Dosis“ auf 99 das Verhältnis, bei „Gewicht“ bleibt das Ziel stehen
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", "{\"dosis_g\":null,\"ausbeute_g\":null}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_warte(1000);
    c_druecke(161);
    rz = nrz_aktiv(K);
    PRUEFE(rz->ende_art == NWG_ART_VERHAELTNIS + 1 && rz->dosis && rz->ausbeute == 2 * rz->dosis && M.vp[NSH_VP_ENDE + 29] == 5, "Brew Ratio: %d, %d, %d, %d",
           rz->ende_art, rz->dosis, rz->ausbeute, M.vp[NSH_VP_ENDE + 29]);
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", "{\"dosis_g\":18,\"ausbeute_g\":45}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_warte(1000);
    seite_setzen(99);
    c_warte(900);
    c_druecke(161);
    PRUEFE(nrz_aktiv(K)->dosis == 180, "161 gilt nur auf 58");
    c_druecke(WERT_PLUS(DOSIS)), c_druecke(WERT_PLUS(DOSIS)), c_warte(3000);
    PRUEFE(nrz_aktiv(K)->dosis == 190 && nrz_aktiv(K)->ausbeute == 475, "Verhältnis bleibt: %d zu %d", nrz_aktiv(K)->dosis, nrz_aktiv(K)->ausbeute);
    seite_setzen(58);
    c_warte(900);
    c_druecke(220);
    seite_setzen(99);
    c_warte(900);
    c_druecke(WERT_MINUS(DOSIS)), c_warte(3000);
    PRUEFE(nrz_aktiv(K)->dosis == 185 && nrz_aktiv(K)->ausbeute == 475, "festes Ziel: %d zu %d", nrz_aktiv(K)->dosis, nrz_aktiv(K)->ausbeute);
    seite_setzen(58);
    c_warte(900);
    // Bei Brew Ratio stellt die obere Zeile das Verhältnis in 0,1, auf- und abwärts ohne zu klemmen
    PRUEFE(c_rest("PUT", "/api/v1/rezepte/1", "{\"dosis_g\":18.5,\"ausbeute_g\":38.9,\"ende_art\":\"verhaeltnis\"}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_warte(1000);
    static const int REIN[] = {223, 223, 223, 224, 224}, RAUS[] = {370, 352, 333, 352, 370};
    for (int i = 0; i < 5; i++) {
        c_druecke(REIN[i]);
        PRUEFE(nrz_aktiv(K)->ausbeute == RAUS[i] && nrz_aktiv(K)->dosis == 185, "Schritt %d: %d statt %d", i, nrz_aktiv(K)->ausbeute, RAUS[i]);
    }
    for (int i = 0; i < 25; i++) c_druecke(223);
    PRUEFE(nrz_aktiv(K)->ausbeute == 185, "nie unter 1 : 1: %d", nrz_aktiv(K)->ausbeute);
    c_druecke(226);
    PRUEFE(nrz_aktiv(K)->bis == 25 && nrz_aktiv(K)->ausbeute == 185, "die Zeit bleibt die Zeit: %d", nrz_aktiv(K)->bis);
    // Bezug mit Waage am ganzen Kern: Zustand, Waage, Ziel und Tasten. Vor 1.16 kommt keine Taste an, also steht auch keine da
    for (int fw = 0x010F; fw <= 0x0110; fw++) {
        g_fw = (uint16_t)fw;
        c_start(fw == 0x010F ? "Bezug mit Waage, 1.15" : "Bezug mit Waage, 1.16", RR_G_ORIGINALPLATINE, NULL);
        PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"shot.ende_art\":\"gewicht\",\"shot.ausbeute_g\":30}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
        g_st.waage_cg = 15000;
        c_warte(3000);
        PRUEFE(M.vp[NSH_VP_WAAGE] == NSH_G_KOPIE, "auf der Hauptseite nicht bereit");
        g_st.zustand = RR_Z_BEZUG;
        g_st.eingaenge |= 1u << RR_I_HEBEL;
        g_st.bezug_ds = 0;
        seite_setzen(3);
        for (int i = 0; i < 40; i++) c_warte(200), g_st.bezug_ds += 2, g_st.waage_cg += i > 20 ? 40 : 0;
        nwk_anzeige_t w;
        nwk_anzeige(K, &w);
        PRUEFE(w.misst && w.netto_cg >= 600 && w.netto_cg <= 800 && w.ziel_cg == 3000 && w.art == 1, "misst %d, %d cg, Ziel %d, Art %d", w.misst,
               (int)w.netto_cg, (int)w.ziel_cg, w.art);
        PRUEFE(M.vp[NSH_VP_WAAGE_TEXT + 4] == NSH_GROSS_AB + 7 && M.vp[NSH_VP_WAAGE_TEXT + 7] == 0, "7 s: Icon %d", M.vp[NSH_VP_WAAGE_TEXT + 4]);
        PRUEFE(M.vp[NSH_VP_WAAGE + 1] == (fw == 0x0110 ? 4 : 2), "Kopien: %d", M.vp[NSH_VP_WAAGE + 1]);
        c_druecke(218), c_druecke(218), c_druecke(217), c_druecke(216);
        nwk_anzeige(K, &w);
        PRUEFE(w.ziel_cg == (fw == 0x0110 ? 3100 : 3000) && w.von_hand == (fw == 0x0110), "Tasten: Ziel %d, von Hand %d", (int)w.ziel_cg, w.von_hand);
        PRUEFE(nk_regel_zahl(K, "shot.ausbeute_g", 0) == 30 && !strcmp(nk_regel_text(K, "shot.ende_art", ""), "gewicht"), "nur für diesen Bezug");
        // Rückspülen: Dieselbe Seite gehört der Anleitung
        K->l.reinigung_an = true;
        c_warte(1500);
        PRUEFE(!M.vp[NSH_VP_WAAGE] && !M.vp[NSH_VP_WAAGE_TEXT], "Rückspülen: Waage bleibt weg");
        {
            nwk_anzeige(K, &w);
            const int32_t ziel = w.ziel_cg;
            const bool hand = w.von_hand;
            c_druecke(218), c_druecke(218), c_druecke(216);         // die Tasten der Waage sind zugedeckt und schalten nichts
            nwk_anzeige(K, &w);
            PRUEFE(w.ziel_cg == ziel && w.von_hand == hand, "zugedeckte Tasten: Ziel %d, von Hand %d", (int)w.ziel_cg, w.von_hand);
        }
        K->l.reinigung_an = false;
        g_st.zustand = RR_Z_BEREIT;
        g_st.eingaenge &= ~(1u << RR_I_HEBEL);
        c_warte(3000);
        nwk_anzeige(K, &w);
        PRUEFE(!w.von_hand && w.ziel_cg == 3000, "der nächste Bezug endet wieder wie eingestellt");
        g_st.waage_cg = INT32_MIN;
    }
    kern_waage_spaet();
    g_fw = 0x0109;
    c_start("Anzeigen am Kern", RR_G_ORIGINALPLATINE, NULL);
    c_menue();
    seite_setzen(55);
    c_warte(900);
    PRUEFE(M.seite == 55 && M.vp[0x3047] == 144 && M.vp[0x3048] == 112, "Seite %d, Nacht %d %d", M.seite, M.vp[0x3047], M.vp[0x3048]);
    static const uint16_t AB_WERK[NANZ_R_ANZAHL] = {144, 112, 120, 108, 103, 1, 1, 1, 1, 1, 104, 120, 106, 0, 1, 1, 1, 1, 1, 1};
    for (int i = 0; i < NANZ_R_ANZAHL; i++) PRUEFE(M.vp[REGEL_VP(i)] == AB_WERK[i], "ab Werk Wort %d: %d", i, M.vp[REGEL_VP(i)]);
    c_druecke(NANZ_T_NACHT_VON_PLUS);
    c_druecke(NANZ_T_NACHT_BIS_MINUS);
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.nacht_von", ""), "22:30") && !strcmp(nk_regel_text(K, "anzeige.nacht_bis", ""), "05:30"), "%s %s",
           nk_regel_text(K, "anzeige.nacht_von", ""), nk_regel_text(K, "anzeige.nacht_bis", ""));
    seite_setzen(32);
    c_warte(900);
    c_druecke(NANZ_T_HELL_TAG_MINUS);
    c_druecke(NANZ_T_HELL_NACHT_PLUS);
    c_druecke(NANZ_T_HELL_STANDBY_PLUS);
    PRUEFE(nk_regel_zahl(K, "anzeige.helligkeit_tag", 0) == 90 && nk_regel_zahl(K, "anzeige.helligkeit_nacht", 0) == 50 &&
           nk_regel_zahl(K, "anzeige.helligkeit_standby", 0) == 20, "Helligkeit %g %g %g", nk_regel_zahl(K, "anzeige.helligkeit_tag", 0),
           nk_regel_zahl(K, "anzeige.helligkeit_nacht", 0), nk_regel_zahl(K, "anzeige.helligkeit_standby", 0));
    nanz_kern_muehle(A, &g_stand, c_muehle_stand, c_muehle_taste);
    g_stand = 1;
    seite_setzen(55);
    c_warte(900);
    seite_setzen(29);
    c_warte(900);
    c_druecke(NSH_T_EMPFEHLUNG);
    PRUEFE(!strcmp(nk_regel_text(K, "shot.empfehlung", ""), "aus") && M.vp[0x305B] == 0, "Mahlempfehlung aus: %s, %d", nk_regel_text(K, "shot.empfehlung", ""), M.vp[0x305B]);
    c_druecke(NSH_T_EMPFEHLUNG);
    PRUEFE(!strcmp(nk_regel_text(K, "shot.empfehlung", ""), "an") && M.vp[0x305B] == 1, "Mahlempfehlung an: %s, %d", nk_regel_text(K, "shot.empfehlung", ""), M.vp[0x305B]);
    seite_setzen(55);
    c_warte(900);
    seite_setzen(52);
    c_warte(900);
    for (int t = NANZ_T_MINI_AN; t <= NANZ_T_MINI_BEREIT; t++) c_druecke(t);
    c_druecke(NANZ_T_MINI_HALTEN_PLUS);
    c_druecke(NANZ_T_MINI_TAG_MINUS);
    c_druecke(NANZ_T_MINI_NACHT_PLUS);
    static const char *const MINI[] = {"mini.an", "mini.timer", "mini.heizen", "mini.pumpe", "mini.bereit"};
    for (size_t i = 0; i < 5; i++) PRUEFE(!strcmp(nk_regel_text(K, MINI[i], "an"), "aus"), "%s", MINI[i]);
    PRUEFE(nk_regel_zahl(K, "mini.halten_s", 0) == 25 && nk_regel_zahl(K, "mini.helligkeit_tag", 0) == 90 &&
           nk_regel_zahl(K, "mini.helligkeit_nacht", 0) == 40, "kleines Display %g %g %g", nk_regel_zahl(K, "mini.halten_s", 0),
           nk_regel_zahl(K, "mini.helligkeit_tag", 0), nk_regel_zahl(K, "mini.helligkeit_nacht", 0));
    seite_setzen(55);
    c_warte(900);
    seite_setzen(NANZ_S_LED);                    // „Status-LED“: Das Display wechselt selbst
    c_warte(900);
    c_druecke(NANZ_T_LED_AN);
    c_druecke(NANZ_T_LED_STANDBY + 2);
    c_druecke(NANZ_T_LED_AUFHEIZEN);
    c_druecke(NANZ_T_LED_FEHLER);
    PRUEFE(!strcmp(nk_regel_text(K, "led.an", ""), "an") && !strcmp(nk_regel_text(K, "led.standby", ""), "blinkt") &&
           !strcmp(nk_regel_text(K, "led.aufheizen", ""), "aus") && !strcmp(nk_regel_text(K, "led.fehler", ""), "aus"), "LED %s %s",
           nk_regel_text(K, "led.an", ""), nk_regel_text(K, "led.standby", ""));
    PRUEFE(M.vp[0x3054] == 1 && M.vp[0x3055] == 3 && M.vp[0x3056] == 0 && M.vp[0x3057] == 0, "Display %d %d %d %d", M.vp[0x3054],
           M.vp[0x3055], M.vp[0x3056], M.vp[0x3057]);
    PRUEFE(g_json && strstr(g_json, "\"led.standby\":\"blinkt\""), "nicht gespeichert");
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"led.standby\":\"an\",\"anzeige.nacht_von\":\"23:10\"}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_warte(1500);
    PRUEFE(M.vp[0x3055] == 2 && M.vp[0x3047] == 146, "App → Display: %d %d", M.vp[0x3055], M.vp[0x3047]);

    seite_setzen(55);                            // Pfeil zurück auf der Status-LED, dann „Region“
    c_warte(900);
    seite_setzen(34);
    c_warte(900);
    PRUEFE(M.seite == 34 && M.vp[0x3058] == 1, "Region: Seite %d, %d", M.seite, M.vp[0x3058]);
    c_druecke(NANZ_T_EINHEIT_F);
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.temperatur", ""), "F") && M.vp[0x3058] == 2, "°F: %d", M.vp[0x3058]);
    PRUEFE(c.licht_arg >> 24 == RR_EINHEIT_F, "°F zur Hauptplatine: %d", (int)(c.licht_arg >> 24));
    PRUEFE(g_json && strstr(g_json, "\"anzeige.temperatur\":\"F\""), "°F nicht gespeichert");
    c_druecke(NANZ_T_EINHEIT_C);
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.temperatur", ""), "C") && M.vp[0x3058] == 1, "°C: %d", M.vp[0x3058]);
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"anzeige.temperatur\":\"F\"}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    c_warte(1500);
    PRUEFE(M.vp[0x3058] == 2, "App → Display: %d", M.vp[0x3058]);
}

// RR_B_ANZEIGE_LICHT: arg = Betrieb | Standby << 8 | LED << 16
#define LICHT(b, s, led) ((int32_t)((b) | (s) << 8 | (led) << 16 | RR_EINHEIT_C << 24))
static void licht_ist(int32_t soll, const char *wo)
{
    if (!N_LED_FREI) soll &= (int32_t)0xFF00FFFF;   // gesperrt: die LED bleibt aus, egal was die Regeln sagen (n_anzeige_kern.c)
    c_warte(1500);
    PRUEFE(c.licht_arg == soll, "%s: Helligkeit %d/%d LED %d statt %d/%d %d", wo, (int)(c.licht_arg & 255), (int)(c.licht_arg >> 8 & 255),
           (int)(c.licht_arg >> 16), (int)(soll & 255), (int)(soll >> 8 & 255), (int)(soll >> 16));
}
static void regeln_put(const char *k)
{
    PRUEFE(c_rest("PUT", "/api/v1/regeln", k, g_t, sizeof g_t) == 200, "PUT: %s", g_t);
}
// Der Tipp auf „°C °F“ am Display wird zur Regel, die Regel geht an die Hauptplatine
static void einheit_ist(const char *soll, const char *wo)
{
    c_warte(1500);
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.temperatur", ""), soll), "%s: %s", wo, nk_regel_text(K, "anzeige.temperatur", ""));
    PRUEFE(c.licht_arg >> 24 == (soll[0] == 'F' ? RR_EINHEIT_F : RR_EINHEIT_C), "%s: zur Hauptplatine %d", wo, (int)(c.licht_arg >> 24));
}
static void kern_einheiten(void)
{
    g_fw = 0x010B;
    c_start("Einheiten", RR_G_ORIGINALPLATINE, NULL);
    einheit_ist("C", "ab Werk");
    PRUEFE(c_rest("PUT", "/api/v1/regel/einstellungen/sprache", "{\"wert\":1}", g_t, sizeof g_t) == 202, "Sprache: %s", g_t);
    einheit_ist("C", "Englisch ändert nichts");
    regeln_put("{\"anzeige.temperatur\":\"F\"}");
    einheit_ist("F", "in der App");
    const rr_anzeige_t tipp = {.art = RR_ANZ_TASTE, .seite = 5, .taste = RR_TASTE_EINHEIT};
    for (int i = 0; i < 3; i++) {
        uint8_t b[RR_NUTZ_MAX];
        c_vom_stm(RR_ANZEIGE, 0, b, rr_pack_anzeige(&tipp, b));
        einheit_ist(i % 2 ? "F" : "C", "am Display");
    }
    PRUEFE(g_json && strstr(g_json, "\"anzeige.temperatur\":\"C\""), "nicht gespeichert");
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"anzeige.temperatur\":\"K\"}", g_t, sizeof g_t) != 200, "K angenommen");
}

static void kern_schoner(void)
{
    g_fw = 0x0114;
    c_start("Abdunkeln: ältere Software", RR_G_ORIGINALPLATINE, NULL);
    regeln_put("{\"anzeige.schoner_min\":5}");
    c_warte(3000);
    PRUEFE(c.schoner == 0, "%d Befehle", c.schoner);
    g_fw = 0x0115;
    c_start("Abdunkeln: Ersatzplatine", RR_G_ERSATZPLATINE, NULL);
    PRUEFE(c.schoner == 0, "%d Befehle", c.schoner);
    c_start("Abdunkeln", RR_G_ORIGINALPLATINE, NULL);
    schoner_ist(600 | 25 << 16, "ab Werk");
    const int n = c.schoner;
    c_warte(10000);
    PRUEFE(c.schoner == n, "ohne Änderung %d weitere", c.schoner - n);
    regeln_put("{\"anzeige.schoner_min\":1,\"anzeige.helligkeit_nacht\":5}");
    schoner_ist(60 | 3 << 16, "1 min, 5 %");
    regeln_put("{\"anzeige.schoner_min\":60}");
    schoner_ist(3600 | 3 << 16, "60 min");
    regeln_put("{\"anzeige.schoner_min\":0}");
    schoner_ist(RR_SCHONER_AUS, "aus");
    regeln_put("{\"anzeige.schoner_min\":10}");
    schoner_ist(600 | 3 << 16, "wieder an");
    int vor = c.schoner;
    melden(RR_ANZ_DA, 0);
    c_warte(1500);
    PRUEFE(c.schoner == vor + 1, "nach ANZ_DA %d", c.schoner - vor);
    g_stumm = true;
    c_warte(8000);
    vor = c.schoner;
    g_stumm = false;
    c_warte(5000);
    PRUEFE(c.schoner == vor + 1, "nach dem Verbinden %d", c.schoner - vor);
}

static void kern_licht(void)
{
    static const uint16_t ALT[] = {0x0100, 0x0108};
    for (int i = 0; i < 2; i++) {
        g_fw = ALT[i];
        c_start("Licht: ältere Software", RR_G_ORIGINALPLATINE, NULL);
        regeln_put("{\"led.an\":\"an\",\"anzeige.helligkeit_tag\":50}");
        c_warte(3000);
        PRUEFE(c.licht == 0, "fw %04X: %d Befehle", g_fw, c.licht);
    }
    g_fw = 0x0109;
    c_start("Licht: Ersatzplatine", RR_G_ERSATZPLATINE, NULL);
    PRUEFE(c.licht == 0, "Ersatzplatine: %d", c.licht);

    c_start("Licht und LED", RR_G_ORIGINALPLATINE, NULL);
    // 100 % = 63, 15 % = 9; LED ab Werk aus
    PRUEFE(c.licht >= 1, "nichts gesendet");
    regeln_put("{\"anzeige.nacht_von\":\"00:00\",\"anzeige.nacht_bis\":\"00:00\"}");
    licht_ist(LICHT(63, 9, RR_LED_AUS), "ab Werk, Tag");
    const int n = c.licht;
    c_warte(10000);
    PRUEFE(c.licht == n, "ohne Änderung %d weitere", c.licht - n);
    regeln_put("{\"anzeige.nacht_bis\":\"23:59\"}");
    licht_ist(LICHT(25, 9, RR_LED_AUS), "Nacht 40 %");
    regeln_put("{\"anzeige.helligkeit_nacht\":5,\"anzeige.helligkeit_standby\":100}");
    licht_ist(LICHT(3, 63, RR_LED_AUS), "5 % und 100 %");
    regeln_put("{\"anzeige.nacht_bis\":\"00:00\",\"anzeige.helligkeit_tag\":50,\"led.an\":\"an\"}");
    licht_ist(LICHT(32, 63, RR_LED_AN), "bereit");
    g_st.zustand = RR_Z_AUFHEIZEN;
    licht_ist(LICHT(32, 63, RR_LED_BLINKT), "Aufheizen");
    g_st.zustand = RR_Z_FUELLEN;
    licht_ist(LICHT(32, 63, RR_LED_BLINKT), "Füllen");
    regeln_put("{\"led.aufheizen\":\"aus\"}");
    licht_ist(LICHT(32, 63, RR_LED_AN), "Füllen ohne Blinken");
    regeln_put("{\"led.aufheizen\":\"an\",\"bereitschaft.n_min\":30}");
    g_st.soll_kaffee = 9300;
    g_st.soll_dampf = 12200;
    g_st.zustand = RR_Z_STANDBY;              // kalt: beim Warmstart entfiele das Durchwärmen
    g_st.t_kaffee = g_st.t_dampf = 2000;
    c_warte(3000);
    g_st.zustand = RR_Z_AUFHEIZEN;
    c_warte(3000);
    g_st.zustand = RR_Z_BEREIT;
    g_st.t_kaffee = 9300;
    g_st.t_dampf = 12200;
    c_warte(3000);
    PRUEFE(!strcmp(K->l.phase, "gruppe"), "Phase %s", K->l.phase);
    licht_ist(LICHT(32, 63, RR_LED_BLINKT), "durchwärmen");
    g_ohne_kern = true;                       // unbekannte Bereitschaft ist nicht bereit
    K->l.phase = NULL;
    licht_ist(LICHT(32, 63, RR_LED_BLINKT), "Phase unbekannt");
    K->l.phase = "aus";
    licht_ist(LICHT(32, 63, RR_LED_BLINKT), "Phase aus");
    g_st.zustand = RR_Z_AUFHEIZEN;
    K->l.phase = "kuehlt";
    licht_ist(LICHT(32, 63, RR_LED_AN), "kühlt ab: nicht blinken");
    g_st.zustand = RR_Z_BEREIT;
    g_ohne_kern = false;
    g_st.zustand = RR_Z_ECO;
    licht_ist(LICHT(32, 63, RR_LED_AN), "ECO");
    g_st.zustand = RR_Z_STANDBY;
    licht_ist(LICHT(32, 63, RR_LED_AUS), "Standby aus");
    regeln_put("{\"led.standby\":\"an\"}");
    licht_ist(LICHT(32, 63, RR_LED_AN), "Standby leuchtet");
    regeln_put("{\"led.standby\":\"blinkt\"}");
    licht_ist(LICHT(32, 63, RR_LED_RUHIG), "Standby blinkt");
    g_st.fehler_verriegelt = 1u << 7;
    licht_ist(LICHT(32, 63, RR_LED_SCHNELL), "Fehler im Standby");
    regeln_put("{\"led.fehler\":\"aus\"}");
    licht_ist(LICHT(32, 63, RR_LED_RUHIG), "Fehler ohne Blinken");
    regeln_put("{\"led.fehler\":\"an\"}");
    g_st.fehler_verriegelt = 0;
    g_st.zustand = RR_Z_FEHLER;
    licht_ist(LICHT(32, 63, RR_LED_SCHNELL), "Zustand Fehler");
    regeln_put("{\"led.an\":\"aus\"}");
    licht_ist(LICHT(32, 63, RR_LED_AUS), "LED aus trotz Fehler");

    int vor = c.licht;
    melden(RR_ANZ_DA, 0);
    c_warte(1500);
    PRUEFE(c.licht == vor + 1, "nach ANZ_DA %d", c.licht - vor);
    g_stumm = true;
    c_warte(8000);
    vor = c.licht;
    regeln_put("{\"anzeige.helligkeit_tag\":100}");
    c_warte(2000);
    PRUEFE(c.licht == vor, "ohne Verbindung gesendet");
    g_stumm = false;
    c_warte(5000);
    PRUEFE(c.licht >= vor + 1, "nach dem Verbinden nichts");
    licht_ist(LICHT(63, 63, RR_LED_AUS), "nach dem Verbinden");

    // Keine Sendefreigabe, Flash, Roh-Modus: nichts
    R.ohne_senden = true;
    vor = c.licht;
    regeln_put("{\"anzeige.helligkeit_tag\":90}");
    c_warte(3000);
    PRUEFE(c.licht == vor, "ohne Sendefreigabe: %d", c.licht - vor);
    R.ohne_senden = false;
    licht_ist(LICHT(57, 63, RR_LED_AUS), "Freigabe wieder da");
    n_regel_ruhe(&R, true);
    vor = c.licht;
    regeln_put("{\"anzeige.helligkeit_tag\":80}");
    c_warte(3000);
    PRUEFE(c.licht == vor, "während des Flashens: %d", c.licht - vor);
    n_regel_ruhe(&R, false);
    c_warte(5000);
    licht_ist(LICHT(50, 63, RR_LED_AUS), "nach dem Flashen");
    const uint8_t roh[3] = {0x5A, 0xA5, 0};
    vor = c.licht;
    for (int i = 0; i < 6; i++) {
        c_warte(500);
        PRUEFE(n_regel_roh(&R, RR_ANZ_ROH, roh, sizeof roh), "ROH nicht gesendet");
        if (!i) regeln_put("{\"anzeige.helligkeit_tag\":70}");
    }
    PRUEFE(c.licht == vor, "im Roh-Modus: %d", c.licht - vor);
    PRUEFE(n_regel_roh(&R, RR_ANZ_ROH, NULL, 0), "Ende nicht gesendet");
    licht_ist(LICHT(44, 63, RR_LED_AUS), "nach dem Roh-Modus");

    // Stand von vor dem Update (Schema 2 mit den alten Werkswerten): am Tag nicht dunkler
    c_start("Licht: alte Einstellungen", RR_G_ORIGINALPLATINE,
            "{\"schema\":2,\"regeln\":{\"anzeige.helligkeit_tag\":80,\"anzeige.helligkeit_nacht\":15}}");
    PRUEFE(nk_regel_zahl(K, "anzeige.helligkeit_tag", 0) == 100 && nk_regel_zahl(K, "anzeige.helligkeit_nacht", 0) == 40, "%g %g",
           nk_regel_zahl(K, "anzeige.helligkeit_tag", 0), nk_regel_zahl(K, "anzeige.helligkeit_nacht", 0));
    PRUEFE(g_json && strstr(g_json, "\"schema\":3") && strstr(g_json, "\"anzeige.helligkeit_tag\":100"), "nicht neu gespeichert: %.60s",
           g_json ? g_json : "-");
    // Selbst gewählte Werte bleiben, und ab Schema 3 auch eine bewusst gewählte 80
    c_start("Licht: eigene Werte", RR_G_ORIGINALPLATINE, "{\"schema\":2,\"regeln\":{\"anzeige.helligkeit_tag\":60,\"anzeige.helligkeit_nacht\":20}}");
    PRUEFE(nk_regel_zahl(K, "anzeige.helligkeit_tag", 0) == 60 && nk_regel_zahl(K, "anzeige.helligkeit_nacht", 0) == 20, "eigene Werte");
    c_start("Licht: Schema 3", RR_G_ORIGINALPLATINE, "{\"schema\":3,\"regeln\":{\"anzeige.helligkeit_tag\":80,\"anzeige.helligkeit_nacht\":15}}");
    PRUEFE(nk_regel_zahl(K, "anzeige.helligkeit_tag", 0) == 80 && nk_regel_zahl(K, "anzeige.helligkeit_nacht", 0) == 15, "Schema 3");
    g_fw = 0x0100;
}

// Seiten 35 und 36 am Kern: Werte wie /api/v1/wartung, „Erledigt“ wie die App, Bezüge der Anleitung als Reinigung
static void c_zug(int ms)
{
    g_st.zustand = RR_Z_BEZUG;
    seite_setzen(3);
    for (int i = 0; i < ms; i += 100) {
        g_st.bezug_ds = (uint16_t)(i / 100 + 1);
        c_warte(100);
    }
    g_st.zustand = RR_Z_BEREIT;
    c_warte(5000);
    seite_setzen(2);
    M.taste_ms = T;
    c_warte(1500);
}

// Volle Kalendermonate, passend zu „fällig“: Am Monatsletzten zählt der kürzere Monat voll
static void kern_monate(void)
{
    static const struct { int j1, m1, t1, j2, m2, t2, soll; } F[] = {
        {2027, 1, 15, 2027, 1, 15, 0}, {2027, 1, 15, 2027, 2, 14, 0}, {2027, 1, 15, 2027, 2, 15, 1},
        {2027, 1, 31, 2027, 2, 28, 1}, {2026, 1, 15, 2027, 3, 15, 14}, {2027, 5, 1, 2027, 4, 1, 0}};
    g_fall = "volle Monate";
    for (size_t i = 0; i < sizeof F / sizeof *F; i++) {
        const int n = nau_monate_voll(nz_ms_aus_lokal(F[i].j1, F[i].m1, F[i].t1, 23, 0, 0), nz_ms_aus_lokal(F[i].j2, F[i].m2, F[i].t2, 1, 0, 0));
        PRUEFE(n == F[i].soll, "Fall %d: %d", (int)i, n);
    }
}

static void kern_wartung(void)
{
    c_start("Wartung am Kern", RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"wartung.rueckspuelen_bezuege\":3,\"wartung.filter_monate\":6}", g_t, sizeof g_t) == 200,
           "PUT: %s", g_t);
    c_zug(27000);
    c_zug(27000);
    const int32_t gesamt = K->l.gesamt;
    PRUEFE(gesamt == 2, "%d Bezüge", (int)gesamt);
    c_menue();
    c_druecke(NANZ_T_WARTUNG);
    PRUEFE(M.seite == 35 && zahl_rechts(0x3100, 3) == 2 && zahl_links(0x3103, 4) == 3 && !M.vp[0x3107], "Rückspülen %d/%d",
           zahl_rechts(0x3100, 3), zahl_links(0x3103, 4));
    PRUEFE(zahl_rechts(0x310A, 3) == 0 && zahl_links(0x310D, 4) == 6, "Filter %d/%d",
           zahl_rechts(0x310A, 3), zahl_links(0x310D, 4));
    PRUEFE(zahl_links(0x3117, 4) == -1 && M.vp[0x311D] == 1, "Entkalken ohne Intervall: %d", zahl_links(0x3117, 4));
    c_druecke(NANZ_T_SPUELEN);
    PRUEFE(M.seite == 36 && !K->l.reinigung_an, "Seite %d", M.seite);
    c_druecke(NANZ_T_SP_START);
    PRUEFE(M.seite == 36 && K->l.reinigung_an, "Start: Seite %d", M.seite);
    for (int i = 0; i < 9; i++) {
        if (i == 5) c_druecke(NANZ_T_SP_START);                      // „Weiter“
        c_zug(10000);
    }
    PRUEFE(K->l.gesamt == gesamt, "Statistik unverändert: %d", (int)K->l.gesamt);
    PRUEFE(nl_bezug_nr(&K->l, 0)->klasse == NLK_REINIGUNG && nl_bezug_nr(&K->l, 8)->klasse == NLK_REINIGUNG, "Klasse %d",
           nl_bezug_nr(&K->l, 0)->klasse);
    PRUEFE(!im_journal("Wartung erledigt"), "noch nicht erledigt");
    c_zug(10000);
    PRUEFE(!K->l.reinigung_an && nl_bezug_nr(&K->l, 0)->klasse == NLK_REINIGUNG, "zehnter Durchgang");
    PRUEFE(im_journal("Wartung erledigt: Rückspülen (von lokal)"), "Journal");
    PRUEFE(c_rest("GET", "/api/v1/wartung", NULL, g_t, sizeof g_t) == 200 && strstr(g_t, "\"seit\":0"), "%s", g_t);
    c_druecke(NANZ_T_W_ZURUECK);
    c_zug(27000);
    PRUEFE(K->l.gesamt == gesamt + 1 && nl_bezug_nr(&K->l, 0)->klasse == NLK_BEZUG && !M.vp[0x3120], "Shot danach: %d",
           (int)K->l.gesamt);
    c_menue();
    c_druecke(NANZ_T_WARTUNG);
    PRUEFE(zahl_rechts(0x3100, 3) == 1, "ein Bezug seit dem Rückspülen: %d", zahl_rechts(0x3100, 3));
    c_druecke(NANZ_T_ERLEDIGT + 2);
    c_druecke(NANZ_T_SICHER + 2);
    PRUEFE(im_journal("Wartung erledigt: Entkalken (von lokal)"), "Entkalken");
    // Anleitung offen, aber der Benutzer zieht einen Shot
    c_druecke(NANZ_T_SPUELEN);
    c_druecke(NANZ_T_SP_START);
    PRUEFE(M.seite == 36 && K->l.reinigung_an, "Seite %d", M.seite);
    const int32_t vorher = K->l.gesamt;
    c_zug(27000);
    PRUEFE(K->l.gesamt == vorher + 1 && nl_bezug_nr(&K->l, 0)->klasse == NLK_BEZUG && !K->l.reinigung_an, "Shot zählt: %d, Klasse %d",
           (int)K->l.gesamt, nl_bezug_nr(&K->l, 0)->klasse);
}

// Vorbrühen steht nur noch im Rezept („demnach brauchen wir hier diesen Punkt … nicht, weil das der Shot macht“). Ohne
// Rezept stellt dieselbe Seite die Hauptplatine
static void vorbr_start(const char *fall)
{
    c_start(fall, RR_G_ORIGINALPLATINE, NULL);
    c_warte(3000);
    c_menue();
    M.taste_ms = T;
    seite_setzen(99);
    c_warte(3000);
    M.taste_ms = T;
}

// Seite 57: die Ziffern Stunde, Minute, Tag, Monat, Jahr hintereinander, grau = nur Anzeige
static const char *uhr_text(bool *grau)
{
    static char t[16];
    int n = 0;
    *grau = true;
    for (int i = 0; i < M.vp[NANZ_VP_UHR + 1] && n < 15; i++) {
        const uint16_t icon = M.vp[NANZ_VP_UHR + 4 + 3 * i];
        if (!icon) continue;
        if ((icon - 1) / 224 != NSH_GRAU) *grau = false;
        t[n++] = (char)((icon - 1) % 224 + 32);
    }
    t[n] = 0;
    return t;
}
static bool g_uhr_manuell;
static int64_t g_uhr_gestellt;
static void c_uhr_quelle(void *ctx, bool m) { (void)ctx, g_uhr_manuell = m; }
static void c_uhr_stellen(void *ctx, int64_t ms) { (void)ctx, g_uhr_gestellt = ms; }

// „Region“ → „Uhrzeit“: Internet zeigt nur, Manuell stellt
static void kern_uhr(void)
{
    bool grau;
    c_start("Uhrzeit: Internet oder manuell", RR_G_ORIGINALPLATINE, NULL);
    K->pf.uhr_quelle = c_uhr_quelle;
    K->pf.uhr_stellen = c_uhr_stellen;
    g_uhr_manuell = false, g_uhr_gestellt = 0;
    c_warte(3000);
    M.taste_ms = T;
    seite_setzen(34);
    c_warte(1000);
    struct tm tm;
    char soll[16];
    nz_lokal(K->ms, &tm);
    strftime(soll, sizeof soll, "%H%M%d%m%Y", &tm);
    PRUEFE(!strcmp(uhr_text(&grau), soll) && grau, "schon auf „Region“ bereit: %s statt %s", uhr_text(&grau), soll);
    seite_setzen(57);
    c_warte(500);
    PRUEFE(M.vp[NANZ_VP_UHR_WAHL] == 1 && !M.vp[NANZ_VP_UHR_WAHL + 1], "Internet, kein − und +: %d %d", M.vp[NANZ_VP_UHR_WAHL], M.vp[NANZ_VP_UHR_WAHL + 1]);
    c_druecke(NANZ_T_UHR_STELLEN + 1);                               // im Internet-Betrieb wirkungslos
    PRUEFE(!strncmp(uhr_text(&grau), soll, 2) && grau, "unverändert: %s", uhr_text(&grau));
    c_druecke(NANZ_T_UHR_QUELLE + 1);
    PRUEFE(g_uhr_manuell && M.vp[NANZ_VP_UHR_WAHL] == 2 && M.vp[NANZ_VP_UHR_WAHL + 1] == 1, "Manuell: %d %d", M.vp[NANZ_VP_UHR_WAHL], M.vp[NANZ_VP_UHR_WAHL + 1]);
    uhr_text(&grau);
    PRUEFE(!grau, "von Hand steht die Zeit weiß");
    const int stunde = tm.tm_hour, jahr = tm.tm_year + 1900;
    c_druecke(NANZ_T_UHR_STELLEN + 1);                               // Stunde +
    c_druecke(NANZ_T_UHR_STELLEN + 9);                               // Jahr +
    c_druecke(NANZ_T_UHR_STELLEN + 9);
    c_druecke(NANZ_T_UHR_STELLEN + 8);                               // Jahr −
    int h = 0, j = 0;
    sscanf(uhr_text(&grau), "%2d%*6c%4d", &h, &j);
    PRUEFE(h == (stunde + 1) % 24 && j == jahr + 1, "gestellt: %s", uhr_text(&grau));
    PRUEFE(!g_uhr_gestellt, "erst nach dem letzten Tipp");
    c_warte(3500);
    PRUEFE(g_uhr_gestellt > K->ms, "Systemuhr gestellt");
    c_druecke(NANZ_T_UHR_QUELLE);
    PRUEFE(!g_uhr_manuell && M.vp[NANZ_VP_UHR_WAHL] == 1 && !M.vp[NANZ_VP_UHR_WAHL + 1] && M.seite == 57, "zurück auf Internet, Seite %d", M.seite);
}

static void kern_vorbruehen(void)
{
    vorbr_start("Vorbrühen ohne Rezept: lesen und schreiben");
    PLATINE_PRUEFE(93, 0, 0, 0);
    const uint32_t aus = zeile_99(NSH_W_VORBR), strich = zeile_99(NSH_W_PAUSE);
    for (int i = 0; i < 5; i++) taste(WERT_PLUS(VORBR)), c_warte(100);
    taste(WERT_MINUS(PAUSE)), c_warte(5000);
    PLATINE_PRUEFE(93, 1, 2500, 2500);
    const uint32_t an = zeile_99(NSH_W_VORBR);
    PRUEFE(an != aus && zeile_99(NSH_W_PAUSE) != strich && M.seite == 99, "Seite %d", M.seite);
    // In den Grenzen der Hauptplatine
    for (int i = 0; i < 20; i++) taste(WERT_PLUS(VORBR)), taste(WERT_PLUS(PAUSE)), c_warte(100);
    c_warte(5000);
    PLATINE_PRUEFE(93, 1, 8000, 10000);
    // Unter der kleinsten Zeit ist es aus
    for (int i = 0; i < 25; i++) taste(WERT_MINUS(PAUSE)), c_warte(100);
    for (int i = 0; i < 16; i++) taste(WERT_MINUS(VORBR)), c_warte(100);
    c_warte(5000);
    PRUEFE(!g_einst[RR_E_VORBRUEHEN_AN] && zeile_99(NSH_W_VORBR) == aus, "aus: %d", (int)g_einst[RR_E_VORBRUEHEN_AN]);

    // Die Antwort der Platine kommt spät: Es gilt der letzte Stand, mit wenigen Aufträgen
    vorbr_start("Vorbrühen ohne Rezept: träge Platine");
    g_vorbr_spaet_ms = 250;
    g_vorbr_auftraege = 0;
    for (int i = 0; i < 9; i++) taste(WERT_PLUS(VORBR)), c_warte(120);
    c_warte(6000);
    PLATINE_PRUEFE(93, 1, 4500, 3000);
    PRUEFE(g_vorbr_auftraege >= 2 && g_vorbr_auftraege <= 12, "%d Aufträge", g_vorbr_auftraege);
    g_vorbr_spaet_ms = 0;

    vorbr_start("Vorbrühen ohne Rezept: abgelehnt");
    g_vorbr_nein = true;
    taste(WERT_PLUS(VORBR)), c_warte(5000);
    PRUEFE(zeile_99(NSH_W_VORBR) == aus && !g_einst[RR_E_VORBRUEHEN_AN], "zeigt nicht den Stand der Platine");
    g_vorbr_nein = false;
    taste(WERT_PLUS(VORBR)), c_warte(5000);
    PLATINE_PRUEFE(93, 1, 500, 3000);

    vorbr_start("Vorbrühen ohne Rezept: keine Antwort");
    g_vorbr_stumm = true;
    taste(WERT_PLUS(VORBR)), c_warte(9000);
    PRUEFE(zeile_99(NSH_W_VORBR) == aus, "zeigt nicht den Stand der Platine");
    g_vorbr_stumm = false;

    vorbr_start("Vorbrühen ohne Rezept: ohne Sendefreigabe");
    R.ohne_senden = true;
    g_vorbr_auftraege = 0;
    taste(WERT_PLUS(VORBR)), c_warte(5000);
    PRUEFE(!g_vorbr_auftraege && zeile_99(NSH_W_VORBR) == aus, "%d Aufträge", g_vorbr_auftraege);
    R.ohne_senden = false;

    for (int i = 0; i < 2; i++) {
        *(i ? &g_vorbr_ungelesen : &g_vorbr_alt) = true;
        vorbr_start(i ? "Vorbrühen ohne Rezept: noch nicht gelesen" : "Vorbrühen ohne Rezept: Hauptplatine vor 1.12");
        g_vorbr_auftraege = 0;
        taste(WERT_PLUS(VORBR)), c_warte(300), taste(WERT_PLUS(PAUSE)), c_warte(5000);
        PRUEFE(!g_vorbr_auftraege && zeile_99(NSH_W_VORBR) == aus, "%d Aufträge", g_vorbr_auftraege);
        // Was niemand weiß, steht auch nicht in einem neuen Rezept
        auf_liste();
        c_druecke(NSH_T_REZEPTE), c_druecke(NSH_T_NEU), c_warte(1500);   // beim ersten Mal gehen erst alle Zeichen der Seite hinaus
        nsh_rezept_t r = {0};
        PRUEFE(M.seite == 31 && nrz_shots_rezept(K, 1, &r) && !r.vorbr, "Seite %d, Vorbrühen %d", M.seite, r.vorbr);
        g_vorbr_alt = g_vorbr_ungelesen = false;
    }
}

// ------------------------------------------------------------------ Rückspülen ohne Vorbrühen
#define VB g_einst[RR_E_VORBRUEHEN_AN]
#define MERKER (g_json && strstr(g_json, "\"vorbruehen_zurueck\""))
static void vb_wunsch(int an)
{
    char b[32];
    snprintf(b, sizeof b, "{\"wert\":%d}", an);
    g_wunsch = -1;
    PRUEFE(c_rest("PUT", "/api/v1/regel/einstellungen/vorbruehen_an", b, g_t, sizeof g_t) == 202, "PUT: %s", g_t);
}
static void vb_start(const char *fall, int an)          // bis auf Seite 36, vor „Start“
{
    g_wunsch = -1;
    g_mitschnitt = false;
    c_start(fall, RR_G_ORIGINALPLATINE, NULL);
    c_warte(3000);
    if (an) vb_wunsch(1), c_warte(1500);
    PRUEFE(VB == an, "Vorbereitung: %d", (int)VB);
    c_menue();
    c_druecke(NANZ_T_WARTUNG);
    c_druecke(NANZ_T_SPUELEN);
    c_warte(1000);
    PRUEFE(M.seite == 36 && VB == an, "Seite %d, Vorbrühen %d", M.seite, (int)VB);
    g_wunsch = an;
}
static void vb_ende(const char *wo)                     // zurückgestellt, Merker weg
{
    PRUEFE(!K->l.reinigung_an, "%s: Anleitung läuft noch", wo);
    PRUEFE(VB == g_wunsch && !MERKER, "%s: Vorbrühen %d statt %d, Merker %d", wo, (int)VB, g_wunsch, MERKER);
    const nrg_einst_t *e = n_regel_einst(&R, RR_E_VORBRUEHEN_AN);
    PRUEFE(e && e->wert == g_wunsch, "%s: nach außen", wo);
}
static bool vb_anweisung(void) { return M.vp[NANZ_VP_SP_BILD] == NSH_G_KOPIE && M.vp[NANZ_VP_SP_BILD + 2] != NSH_SPUEL_KNOPF; }
static void vb_wechsel(int an) { vb_wunsch(an), g_wunsch = an, g_wunsch_ms = T; }

static void kern_spuelen_vorbr(void)
{
    const uint16_t fw = g_fw;
    g_fw = 0x0115;
    vb_start("Abdunkeln beim Rückspülen", 0);
    schoner_ist(600 | 25 << 16, "davor");
    taste(NANZ_T_SP_START);
    schoner_ist(RR_SCHONER_AUS, "geführt");
    c_druecke(NANZ_T_W_ZURUECK);
    schoner_ist(600 | 25 << 16, "danach");
    g_fw = fw;
    // Ganze Anleitung. Unterwegs wird jeder Stand aufgehoben
    vb_start("Vorbrühen beim Rückspülen: ganze Anleitung", 1);
    g_mitschnitt = true;
    const int zuvor = g_gespeichert;
    taste(NANZ_T_SP_START);
    for (int i = 0; i < 900; i++) {
        c_warte(1);
        PRUEFE(!vb_anweisung() || !VB, "„Hebel hoch“ mit Vorbrühen nach %d ms", i);
        PRUEFE(VB || MERKER, "aus ohne Merker nach %d ms", i);
    }
    PRUEFE(vb_anweisung() && !VB && MERKER, "nach Start: Anweisung %d, Vorbrühen %d", vb_anweisung(), (int)VB);
    for (int i = 0; i < 10; i++) {
        if (i == 5) c_druecke(NANZ_T_SP_START);
        PRUEFE(!VB, "vor Zug %d ist Vorbrühen an", i + 1);
        c_zug(10000);
    }
    c_warte(1500);
    vb_ende("fertig");
    PRUEFE(g_gespeichert - zuvor <= 14, "%d-mal gespeichert", g_gespeichert - zuvor);
    PRUEFE(!im_journal("orbrühen") && !im_journal("vorbruehen"), "steht im Journal");
    c_druecke(NANZ_T_W_ZURUECK);

    // Änderungen währenddessen: Es gilt der letzte Wunsch, an die Platine geht er erst am Ende
    g_fall = "Vorbrühen beim Rückspülen: geändert";
    c_menue(), c_druecke(NANZ_T_WARTUNG), c_druecke(NANZ_T_SPUELEN), c_druecke(NANZ_T_SP_START);
    PRUEFE(!VB, "aus");
    vb_wechsel(0);
    c_warte(1500);
    PRUEFE(!VB, "bleibt aus");
    vb_wechsel(1);
    c_warte(1500);
    PRUEFE(!VB && MERKER, "Wunsch „an“ wartet: %d", (int)VB);
    c_zug(10000);
    vb_wechsel(0);
    c_warte(1500);
    c_druecke(NANZ_T_W_ZURUECK);
    c_warte(1500);
    vb_ende("Zurück nach „aus“");
    g_mitschnitt = false;

    // Vorher aus, währenddessen an
    vb_start("Vorbrühen beim Rückspülen: war aus", 0);
    g_mitschnitt = true;
    const int gesp = g_gespeichert;
    g_vorbr_auftraege = 0;
    c_druecke(NANZ_T_SP_START);
    PRUEFE(vb_anweisung() && !g_vorbr_auftraege && g_gespeichert == gesp, "nichts zu tun: %d Aufträge, %d-mal gespeichert", g_vorbr_auftraege,
           g_gespeichert - gesp);
    vb_wechsel(1);
    c_warte(1000);
    PRUEFE(!VB && MERKER, "Wunsch wartet");
    c_druecke(NANZ_T_W_ZURUECK);
    c_warte(1500);
    vb_ende("jetzt an");
    g_mitschnitt = false;

    // Stromausfall in jedem der Stände: Die Platine behält, was sie hat, der ESP liest den Flash
    PRUEFE(g_flash_n >= 8 && g_flash_n < 64, "%d Stände", g_flash_n);
    int mit_merker = 0;
    for (int i = 0; i < g_flash_n; i++) {
        char fall[80];
        snprintf(fall, sizeof fall, "Vorbrühen beim Rückspülen: Stromausfall, Stand %d", i);
        const bool merker = strstr(g_flash[i].json, "\"vorbruehen_zurueck\"") != NULL;
        mit_merker += merker;
        VB = g_flash[i].an;
        free(g_json);
        g_json = strdup(g_flash[i].json);
        g_platine_bleibt = true;
        g_wunsch = merker && !g_flash[i].eben ? g_flash[i].wunsch : -1;
        c_start(fall, RR_G_ORIGINALPLATINE, g_flash[i].json);
        c_warte(3000);
        g_platine_bleibt = false;
        if (g_flash[i].eben) PRUEFE(!MERKER, "Merker steht noch");
        else g_wunsch = g_flash[i].wunsch, vb_ende("nach dem Neustart");
        free(g_flash[i].json);
    }
    PRUEFE(mit_merker >= 4 && mit_merker < g_flash_n, "%d von %d mit Merker", mit_merker, g_flash_n);
    printf("  Vorbrühen beim Rückspülen: %d Stände neu gestartet, %d mit Merker\n", g_flash_n, mit_merker);
    g_flash_n = 0;

    // Neustart, und die Hauptplatine antwortet erst nicht: Der Merker bleibt, bis es gelungen ist
    vb_start("Vorbrühen beim Rückspülen: Neustart, Platine stumm", 1);
    c_druecke(NANZ_T_SP_START);
    PRUEFE(!VB && MERKER, "aus");
    char *flash = strdup(g_json);
    g_platine_bleibt = g_vorbr_stumm = true;
    c_start(g_fall, RR_G_ORIGINALPLATINE, flash);
    free(flash);
    c_warte(8000);
    PRUEFE(!VB && MERKER, "Merker zu früh gelöscht");
    g_platine_bleibt = g_vorbr_stumm = false;
    c_warte(4000);
    vb_ende("Platine wieder da");

    // Ausgänge
    vb_start("Vorbrühen beim Rückspülen: Zurück", 1);
    c_druecke(NANZ_T_SP_START);
    c_druecke(NANZ_T_W_ZURUECK);
    c_warte(1500);
    vb_ende("Zurück");
    vb_start("Vorbrühen beim Rückspülen: Zeit abgelaufen", 1);
    c_druecke(NANZ_T_SP_START);
    c_warte(170000);
    PRUEFE(K->l.reinigung_an && !VB, "läuft noch");
    c_warte(75000);
    vb_ende("Zeit abgelaufen");
    vb_start("Vorbrühen beim Rückspülen: langer Bezug", 1);
    c_druecke(NANZ_T_SP_START);
    g_vorbr_auftraege = 0;
    g_st.zustand = RR_Z_BEZUG;
    seite_setzen(3);
    for (int i = 0; i < 270; i++) {
        g_st.bezug_ds = (uint16_t)(i + 1);
        c_warte(100);
    }
    PRUEFE(!K->l.reinigung_an && !g_vorbr_auftraege && !VB, "mitten im Bezug geschrieben: %d", g_vorbr_auftraege);
    g_st.zustand = RR_Z_BEREIT;
    c_warte(4000);
    vb_ende("langer Bezug");
    vb_start("Vorbrühen beim Rückspülen: Standby", 1);
    c_druecke(NANZ_T_SP_START);
    g_st.zustand = RR_Z_STANDBY;
    seite_setzen(1);
    c_warte(5000);
    vb_ende("Standby");
    static const uint8_t ANDERE[] = {1, 4, 61};
    for (size_t i = 0; i < sizeof ANDERE; i++) {
        vb_start("Vorbrühen beim Rückspülen: Seite verlassen", 1);
        c_druecke(NANZ_T_SP_START);
        PRUEFE(!VB && MERKER, "aus");
        seite_setzen(ANDERE[i]);
        c_warte(5000);
        vb_ende("Seite verlassen");
    }
    // Der ESP startet neu, während der Hebel oben ist: zurück erst nach dem Zug, nie mitten im Bezug
    vb_start("Vorbrühen beim Rückspülen: Neustart im Zug", 1);
    c_druecke(NANZ_T_SP_START);
    g_st.zustand = RR_Z_BEZUG;
    seite_setzen(3);
    c_warte(4000);
    PRUEFE(!VB && MERKER, "im Zug aus");
    char *im_zug = strdup(g_json);
    g_platine_bleibt = true;
    g_start_zustand = RR_Z_BEZUG;
    c_start(g_fall, RR_G_ORIGINALPLATINE, im_zug);
    free(im_zug);
    g_platine_bleibt = false;
    g_start_zustand = RR_Z_BEREIT;
    PRUEFE(g_st.zustand == RR_Z_BEZUG, "der Hebel ist nicht mehr oben");
    c_warte(5000);
    PRUEFE(!VB && MERKER, "mitten im Zug zurückgestellt: %d", (int)VB);
    g_st.zustand = RR_Z_BEREIT;
    c_warte(5000);
    vb_ende("Neustart im Zug");
    vb_start("Vorbrühen beim Rückspülen: Display weg", 1);
    c_druecke(NANZ_T_SP_START);
    M.da = M.lebt = false;
    melden(RR_ANZ_WEG, 0);
    c_warte(5000);
    vb_ende("Display weg");

    // Es geht nicht: Die Anleitung läuft trotzdem
    vb_start("Vorbrühen beim Rückspülen: abgelehnt", 1);
    g_vorbr_nein = true;
    c_druecke(NANZ_T_SP_START);
    c_warte(4000);
    PRUEFE(vb_anweisung() && VB && K->l.reinigung_an, "Anleitung ohne Ausschalten");
    g_vorbr_nein = false;
    c_druecke(NANZ_T_W_ZURUECK);
    c_warte(4000);
    vb_ende("abgelehnt");
    vb_start("Vorbrühen beim Rückspülen: Flash kaputt", 1);
    g_flash_kaputt = true;
    c_druecke(NANZ_T_SP_START);
    c_warte(1000);
    PRUEFE(vb_anweisung() && VB && K->l.reinigung_an, "ohne Merker darf es nicht ausgehen: %d", (int)VB);
    c_warte(5000);
    PRUEFE(VB == 1, "später doch aus");
    g_flash_kaputt = false;
    c_druecke(NANZ_T_W_ZURUECK);
    c_warte(65000);
    vb_ende("Flash kaputt");
    vb_start("Vorbrühen beim Rückspülen: alte Hauptplatine", 0);
    g_vorbr_alt = true;
    n_regel_neu_beginnen(&R);
    c_warte(4000);
    M.taste_ms = T;
    g_vorbr_auftraege = 0;
    c_menue(), c_druecke(NANZ_T_WARTUNG), c_druecke(NANZ_T_SPUELEN), c_druecke(NANZ_T_SP_START);
    PRUEFE(vb_anweisung() && !g_vorbr_auftraege && !MERKER, "sofort bereit: %d, %d Aufträge", vb_anweisung(), g_vorbr_auftraege);
    g_vorbr_alt = false;

    // Alle Antworten gehen verloren, der Wert ist aber übernommen: nach dem Ende trotzdem zurück
    vb_start("Vorbrühen beim Rückspülen: Quittung verloren", 1);
    g_antwort_weg = 100;
    c_druecke(NANZ_T_SP_START);
    c_warte(1000);
    PRUEFE(!VB && MERKER, "übernommen");
    c_druecke(NANZ_T_W_ZURUECK);
    g_antwort_weg = 0;
    c_warte(5000);
    vb_ende("Quittung verloren");
    vb_start("Vorbrühen beim Rückspülen: träge Antwort", 1);
    g_vorbr_spaet_ms = 60;
    c_druecke(NANZ_T_SP_START);
    c_warte(500);
    PRUEFE(!VB && vb_anweisung(), "aus");
    c_druecke(NANZ_T_W_ZURUECK);
    c_druecke(NANZ_T_WARTUNG), c_druecke(NANZ_T_SPUELEN);
    c_warte(3000);
    g_vorbr_spaet_ms = 0;
    vb_ende("träge");

    // Der Hebel kommt vor der Quittung: Der Zug zählt, ausgeschaltet wird nach ihm
    vb_start("Vorbrühen beim Rückspülen: Hebel vor der Quittung", 1);
    g_vorbr_stumm = true;
    taste(NANZ_T_SP_START);
    c_warte(300);
    PRUEFE(!vb_anweisung(), "noch keine Anweisung");
    g_st.zustand = RR_Z_BEZUG;
    seite_setzen(3);
    c_warte(200);
    g_vorbr_stumm = false;
    g_vorbr_auftraege = 0;
    for (int i = 0; i < 100; i++) g_st.bezug_ds = (uint16_t)(i + 1), c_warte(100);
    PRUEFE(!g_vorbr_auftraege && VB == 1, "mitten im Bezug geschrieben");
    g_st.zustand = RR_Z_BEREIT;
    c_warte(1000);
    seite_setzen(2);
    M.taste_ms = T;
    c_warte(3000);
    PRUEFE(!VB && K->l.reinigung_an && M.vp[0x3126] == 2, "nach dem Zug: Vorbrühen %d, Zähler %d", (int)VB, M.vp[0x3126]);
    c_druecke(NANZ_T_W_ZURUECK);
    c_warte(1500);
    vb_ende("Hebel vor der Quittung");

    // Schnell hintereinander zurück und wieder Start
    vb_start("Vorbrühen beim Rückspülen: gleich noch einmal", 1);
    c_druecke(NANZ_T_SP_START);
    taste(NANZ_T_W_ZURUECK), c_warte(400), taste(NANZ_T_SPUELEN), c_warte(400), taste(NANZ_T_SP_START), c_warte(1500);
    PRUEFE(K->l.reinigung_an && !VB && vb_anweisung(), "zweiter Anlauf: Vorbrühen %d", (int)VB);

    // Die Hauptplatine startet mitten in der Anleitung neu und stellt sich wieder vor
    g_fall = "Vorbrühen beim Rückspülen: Hauptplatine neu";
    n_regel_neu_beginnen(&R);
    c_warte(3000);
    PRUEFE(!VB, "bleibt aus");
    // Werkseinstellung: der Wunsch ist der Werkswert
    g_wunsch = -1;
    n_regel_befehl(&R, RR_B_WERKSEINSTELLUNG, RR_WERK_MAGIE, 0);
    for (int i = 0; i < RR_E_ANZAHL; i++) g_einst[i] = rr_einst_info((uint16_t)i)->werk;
    c_warte(5000);
    g_wunsch = 0;
    c_druecke(NANZ_T_W_ZURUECK);
    c_warte(2500);
    vb_ende("Werkseinstellung");
    g_wunsch = -1;
}

// Der Stopp nach Gewicht oder Zeit greift bei laufender Anleitung nie ein, ohne sie schon
static void spuelen_ohne_stopp(const char *fall, bool gefuehrt)
{
    c_start(fall, RR_G_ORIGINALPLATINE, NULL);
    PRUEFE(c_rest("PUT", "/api/v1/regeln", "{\"shot.ende_art\":\"zuerst\",\"shot.ausbeute_g\":10,\"shot.ende_s\":10}", g_t, sizeof g_t) == 200, "PUT: %s", g_t);
    n_waage_netz(K, &(nwk_netz_t){.eingerichtet = true, .verbunden = true});
    g_st.waage_cg = INT32_MIN;
    c_warte(3000);
    if (gefuehrt) {
        c_menue();
        c_druecke(NANZ_T_WARTUNG), c_druecke(NANZ_T_SPUELEN), c_druecke(NANZ_T_SP_START);
        PRUEFE(K->l.reinigung_an, "Anleitung läuft nicht");
    }
    c.stopp = 0;
    g_st.zustand = RR_Z_BEZUG;
    g_st.eingaenge |= 1u << RR_I_HEBEL;
    g_st.ausgaenge |= 1u << RR_A_PUMPE;
    g_st.bezug_ds = 0;
    seite_setzen(3);
    for (int t = 0; t < 18000; t += 100) {
        if (t % 200 == 0) n_waage_probe(K, T, &(nwg_probe_t){.start = 9, .nr = ++g_wn, .ms = (uint32_t)T, .cg = t < 3000 ? 0 : (t - 3000) / 5, .ok = true});
        c_warte(100);
        g_st.bezug_ds++;
    }
    PRUEFE((c.stopp > 0) == !gefuehrt, "%d-mal beendet", c.stopp);
    g_st.zustand = RR_Z_BEREIT;
    g_st.eingaenge &= ~(1u << RR_I_HEBEL);
    g_st.ausgaenge = 0;
    c_warte(3000);
}
static void kern_spuelen_waage(void)
{
    g_fw = 0x0110;
    spuelen_ohne_stopp("Stopp nach Gewicht oder Zeit: Gegenprobe ohne Anleitung", false);
    spuelen_ohne_stopp("Stopp nach Gewicht oder Zeit: beim Rückspülen nie", true);
    g_fw = 0x0100;
}

static void teil_c(const char *pfad)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) exit(2);
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f);
    g_vertrag = calloc(1, (size_t)n + 1);
    if (fread(g_vertrag, 1, (size_t)n, f) != (size_t)n) exit(2);
    fclose(f);
    regeln_ergaenzen();
    kern_kalender();
    kern_wecken();
    kern_schalter();
    kern_seiten();
    kern_schluessel();
    kern_luecke();
    kern_muehle();
    kern_waage_taste();
    kern_dosis();
    kern_brauen();
    kern_geraet();
    kern_durchwaermen();
    kern_anzeigen();
    kern_bearbeiten();
    kern_neu();
    kern_rezeptwerte();
    kern_monate();
    kern_wartung();
    kern_spuelen_vorbr();
    kern_spuelen_waage();
    kern_licht();
    kern_schoner();
    kern_einheiten();
    kern_ersatz();
    kern_vorbruehen();
    kern_uhr();
    nanz_kern_frei(A);
    n_kern_frei(K);
    free(g_json);
    free(g_vertrag);
}

// Mühle: vier Worte 0x303D–0x3040 auf Seite 2, im Menü (4) und auf ihrer Seite 29. Tasten 103–110 und 102
static void muehle_pruefe(int stand, int ein, int min, int standby, const char *wo)
{
    PRUEFE(M.vp[0x303D] == stand && M.vp[0x303E] == ein && M.vp[0x303F] == min && M.vp[0x3040] == standby, "%s: %d %d %d %d", wo,
           M.vp[0x303D], M.vp[0x303E], M.vp[0x303F], M.vp[0x3040]);
}

static void test_muehle(void)
{
    start("Mühle");
    const int leer = M.schreiben_n;
    warte(700);
    PRUEFE(M.schreiben_n == leer, "nicht eingerichtet: Hauptseite beschrieben");
    druecke(NANZ_T_MUEHLE);     // die Fläche ist unsichtbar, aber antippbar
    PRUEFE(g_muehle_n == 0, "nicht eingerichtet: geschaltet (%d)", g_muehle_n);
    menue();                    // die Zeile „Aufheizen“ im Menü braucht die Minuten auch ohne Steckdose
    PRUEFE(M.vp[0x303F] == 100 && M.vp[0x303D] == 0, "Menü ohne Mühle: %d %d", M.vp[0x303F], M.vp[0x303D]);
    druecke(104);
    PRUEFE(M.seite == 30, "nicht eingerichtet: Menü → Seite %d", M.seite);
    druecke(NANZ_T_MENUE);
    PRUEFE(M.seite == 4, "zurück ins Menü: %d", M.seite);
    M.seiten_n = 0;
    seite_setzen(2);
    L.muehle_einschalten = 3;
    L.muehle_min = 10;
    L.muehle_standby = true;
    for (int i = 1; i <= 3; i++) {
        L.muehle = (uint8_t)i;
        warte(700);
        muehle_pruefe(i, 3, 110, 1, "Seite 2");
    }
    // Wenn das Menü erscheint, müssen Mühlen-Zeichen und Minuten schon stimmen: Sie kommen mit der Hauptseite
    L.muehle = 1;
    L.muehle_min = 25;
    warte(700);
    seite_setzen(4);
    PRUEFE(M.vp[0x303D] == 1 && M.vp[0x303F] == 125, "beim Erscheinen des Menüs: %d %d", M.vp[0x303D], M.vp[0x303F]);
    L.muehle_min = 10;
    seite_setzen(2);
    warte(700);
    taste(NANZ_T_MUEHLE);
    warte(150);
    PRUEFE(g_muehle_n == 1 && M.vp[0x303D] == 2, "sofort der Wunsch: %d × , %d", g_muehle_n, M.vp[0x303D]);
    druecke(NANZ_T_MUEHLE);
    PRUEFE(g_muehle_n == 2 && M.vp[0x303D] == 1 && M.seite == 2 && M.seiten_n == 0, "aus: %d, Seite %d", M.vp[0x303D], M.seite);
    menue();
    L.muehle = 2;
    druecke(NANZ_T_MUEHLE);      // gehört zu Seite 2, 29 und 55
    druecke(105);                // gehören zu Seite 29
    druecke(108);
    PRUEFE(g_muehle_n == 2 && g_regel_n == 0 && M.seite == 4 && M.vp[0x303D] == 2, "im Menü: %d %d, Seite %d", g_muehle_n, g_regel_n, M.seite);

    seite_setzen(55);
    warte(700);
    seite_setzen(29);            // das Display wechselt selbst
    warte(700);
    PRUEFE(M.seite == 29, "Geräte → Mühle: %d", M.seite);
    muehle_pruefe(2, 3, 110, 1, "Seite 29");
    druecke(103);
    PRUEFE(g_muehle_n == 3 && M.vp[0x303D] == 1, "Schalten auf 29: %d %d", g_muehle_n, M.vp[0x303D]);
    for (int i = 0; i < 3; i++) {
        druecke(105 + i);
        PRUEFE(L.muehle_einschalten == i + 1 && M.vp[0x303E] == i + 1, "Wahl %d: %d %d", 105 + i, L.muehle_einschalten, M.vp[0x303E]);
    }
    druecke(NANZ_T_MUEHLE_BEDARF);
    PRUEFE(L.muehle_einschalten == 4 && M.vp[0x303E] == 4, "nur zum Mahlen: %d %d", L.muehle_einschalten, M.vp[0x303E]);
    static const uint8_t SCHRITT[][3] = {{7, 109, 10}, {7, 108, 5}, {10, 108, 5}, {0, 108, 0}, {0, 109, 5},
                                         {58, 109, 60}, {60, 109, 60}, {3, 108, 0}, {60, 108, 55}};
    for (size_t i = 0; i < sizeof SCHRITT / sizeof *SCHRITT; i++) {
        L.muehle_min = SCHRITT[i][0];
        warte(700);
        druecke(SCHRITT[i][1]);
        PRUEFE(L.muehle_min == SCHRITT[i][2] && M.vp[0x303F] == 100 + SCHRITT[i][2], "%d Taste %d: %d", SCHRITT[i][0], SCHRITT[i][1],
               L.muehle_min);
    }
    L.muehle_min = 10;
    warte(700);
    taste(109);
    taste(109);
    warte(700);
    PRUEFE(L.muehle_min == 20 && M.vp[0x303F] == 120, "zweimal Plus: %d", L.muehle_min);
    druecke(110);
    PRUEFE(!L.muehle_standby && M.vp[0x3040] == 0, "Standby aus: %d", M.vp[0x3040]);
    druecke(110);
    PRUEFE(L.muehle_standby && M.vp[0x3040] == 1, "Standby an: %d", M.vp[0x3040]);
    L.muehle_einschalten = 1;    // in der App geändert
    warte(700);
    PRUEFE(M.vp[0x303E] == 1, "Stand aus der App: %d", M.vp[0x303E]);
    druecke(NANZ_T_MENUE);
    PRUEFE(M.seite == 4, "zurück ins Menü: %d", M.seite);
    seite_setzen(2);             // Aufheizen: zwei Ziffern oder nichts
    static const uint16_t NOCH[][4] = {{4, 18, 2, 9}, {4, 7, 0, 8}, {4, 99, 10, 10}, {5, 0, 0, 0}, {3, 0, 0, 0}};
    for (size_t i = 0; i < sizeof NOCH / sizeof *NOCH; i++) {
        L.durch = (uint8_t)NOCH[i][0];
        L.durch_s = NOCH[i][1];
        warte(700);
        PRUEFE(M.vp[0x3041] == NOCH[i][0] && M.vp[0x3042] == NOCH[i][2] && M.vp[0x3043] == NOCH[i][3] && !M.vp[0x3044] &&
               !M.vp[0x3045] && !M.vp[0x3046], "Stand %d/%d: %d %d %d %d", NOCH[i][0], NOCH[i][1], M.vp[0x3041], M.vp[0x3042],
               M.vp[0x3043], M.vp[0x3044]);
    }
    L.durch = 0;
    L.durch_s = 0;
    seite_setzen(55);
    warte(700);
    seite_setzen(29);
    warte(700);
    L.muehle = 0;                // Steckdose in der App entfernt: Die Seite geht, nichts bleibt stehen
    warte(1500);
    PRUEFE(M.seite == 37, "entfernt auf Seite 29: %d", M.seite);
    seite_setzen(2);
    warte(700);
    muehle_pruefe(0, 0, 120, 0, "Seite 2 nach dem Entfernen");
}

// Uhrzeit 1 abgeschaltet, Uhrzeit 2 kommt aus einem Plan ohne Kennung: Sie darf nicht auf Platz 1 vorrücken
// ------------------------------------------------------------------ Tastensperre (Seite 38), Info (37), WLAN einrichten (27)
static void sperren(const char *fall)
{
    start(fall);
    menue();
    seite_setzen(55);
    warte(700);
    seite_setzen(32);
    warte(700);
    druecke(174);
    PRUEFE(M.seite == 38, "gesperrt, Seite %d", M.seite);
}

static void test_sperre(void)
{
    sperren("Tastensperre hält");
    warte(300000);
    PRUEFE(M.seite == 38, "nach 5 Minuten Seite %d", M.seite);
    PRUEFE(M.seiten_abgelehnt_n <= 1, "%d × abgelehnt", M.seiten_abgelehnt_n);

    sperren("zweimal tippen, daneben, einmal");
    druecke(170);
    druecke(170);
    druecke(171);
    druecke(170);
    druecke(170);
    warte(2000);
    PRUEFE(M.seite == 38, "Wischen darf nicht entsperren, Seite %d", M.seite);

    sperren("zu langsam");
    druecke(170);
    warte(5000);
    druecke(170);
    druecke(170);
    PRUEFE(M.seite == 38, "Seite %d", M.seite);

    sperren("andere Tasten tun nichts");
    for (int code = 26; code <= 174; code++)
        if (rr_anz_taste_esp((uint16_t)code) && code != 170) druecke(code);
    PRUEFE(M.seite == 38 && !g_r_n && !g_oeffnen_n && !g_kopplung_n && !g_schalter_n, "Seite %d, %d Regeln", M.seite, g_r_n);

    sperren("dreimal tippen entsperrt");
    taste(170);
    warte(400);
    taste(170);
    warte(400);
    taste(170);
    warte(700);
    PRUEFE(M.seite == 4, "entsperrt, Seite %d", M.seite);
    M.sperre = false;
    warte(5000);
    PRUEFE(M.seite == 4, "nicht wieder gesperrt, Seite %d", M.seite);

    static const uint8_t wichtiger[] = {3, 1, 54};                 // Bezug, Standby, Fehler
    for (size_t i = 0; i < sizeof wichtiger; i++) {
        sperren("nach Bezug, Standby und Fehler wieder gesperrt");
        M.gesperrt = true;
        seite_setzen(wichtiger[i]);
        const int vorher = M.gesendet_n;
        warte(90000);
        PRUEFE(M.seite == wichtiger[i] && M.gesendet_n == vorher, "Seite %d: %d Rahmen", M.seite, M.gesendet_n - vorher);
        M.gesperrt = false;
        M.taste_ms = T;
        seite_setzen(2);
        warte(2500);
        PRUEFE(M.seite == 38, "nach Seite %d steht %d", wichtiger[i], M.seite);
    }

    sperren("Neustart von Display oder Mainboard");
    M.seite = 2;
    melden(RR_ANZ_DA, 0);
    warte(2500);
    PRUEFE(M.seite == 38, "Seite %d", M.seite);

    sperren("Neustart des ESP hebt die Sperre auf");
    nanz_init(&N, &ANB);
    M.taste_100 = true;                                             // die Seite 38 kennt der neue ESP nur aus der Meldung
    melden(RR_ANZ_DA, 0);
    warte(3000);
    PRUEFE(M.seite == 4, "Seite %d", M.seite);
    M.sperre = false;
    warte(5000);
    PRUEFE(M.seite == 4, "Seite %d", M.seite);
}

static void text_lesen(uint16_t vp, int worte, char *t)   // ASCII wie die QR-Variable: höheres Byte zuerst, Ende bei 0
{
    int k = 0;
    for (int i = 0; i < 2 * worte; i++) t[k++] = (char)(M.vp[vp + i / 2] >> (i % 2 ? 0 : 8) & 255);
    t[k] = 0;
}
static bool ziffern(uint16_t vp, const char *soll)
{
    for (size_t i = 0; soll[i]; i++)
        if (M.vp[vp + i] != 1 + soll[i] - '0') return false;
    return true;
}
static void netz(bool wlan, bool hotspot, const char *schluessel)
{
    L.wlan = wlan;
    L.hotspot = hotspot;
    L.kennung = 0x0AF9;
    snprintf(L.schluessel, sizeof L.schluessel, "%s", schluessel);
}

static void test_info(void)
{
    char t[64];
    start("Weitere Einstellungen");
    netz(true, false, "");
    memcpy(L.ip, (const uint8_t[4]){192, 168, 178, 45}, 4);
    L.matter = true;
    snprintf(L.code, sizeof L.code, "%s", "34970112332");
    menue();
    druecke(101);
    text_lesen(0x3830, 13, t);
    PRUEFE(M.seite == 37 && !strcmp(t, "http://192.168.178.45/"), "Seite %d, „%s“", M.seite, t);
    PRUEFE(ziffern(0x383D, "34970112332") && M.vp[0x3848] == 0, "Code, Stand %d", M.vp[0x3848]);
    seite_setzen(53);
    warte(900);
    PRUEFE(M.seite == 53, "Zustand, Seite %d", M.seite);
    seite_setzen(37);
    warte(900);
    PRUEFE(M.seite == 37, "zurück von Zustand, Seite %d", M.seite);
    L.gekoppelt = true;
    warte(900);
    PRUEFE(M.vp[0x383D] == 0 && M.vp[0x3847] == 0 && M.vp[0x3848] == 2, "verbunden: Haken statt Code, Stand %d", M.vp[0x3848]);
    druecke(173);
    PRUEFE(ziffern(0x383D, "34970112332"), "für eine weitere Steuerung kommt der Code wieder");
    PRUEFE(g_kopplung_n == 1 && M.vp[0x3848] == 1 && M.seite == 37, "%d × geöffnet, Stand %d", g_kopplung_n, M.vp[0x3848]);
    warte(150000);
    PRUEFE(M.seite == 37, "Code bleibt 3 Minuten stehen, Seite %d", M.seite);
    warte(100000);
    PRUEFE(M.seite == 2, "dann fällt die Seite zurück, Seite %d", M.seite);
    warte(700000);
    menue();
    druecke(101);
    PRUEFE(M.vp[0x3848] == 2 && M.vp[0x383D] == 0, "nach 15 Minuten zu");
    druecke(102);
    PRUEFE(M.seite == 4, "zurück ins Menü, Seite %d", M.seite);

    start("Info: längste Adresse, eigenes WLAN, ohne Netz, ohne Matter");
    netz(true, false, "");
    memset(L.ip, 255, 4);
    menue();
    druecke(101);
    text_lesen(0x3830, 13, t);
    PRUEFE(!strcmp(t, "http://255.255.255.255/") && (M.vp[0x383C] & 255) == 0, "„%s“", t);
    PRUEFE(M.vp[0x383D] == 0 && M.vp[0x3847] == 0 && M.vp[0x3848] == 0, "ohne Matter kein Code");
    druecke(173);
    PRUEFE(g_kopplung_n == 0, "ohne Matter keine Kopplung");
    netz(false, true, "");
    warte(700);
    text_lesen(0x3830, 13, t);
    PRUEFE(!strcmp(t, "http://192.168.4.1/"), "„%s“", t);
    netz(false, false, "");
    warte(700);
    PRUEFE(M.vp[0x3830] == 0, "ohne Netz kein QR");
}

static bool schluessel_im_display(void)
{
    for (int i = 0; i < NANZ_QRWLAN_WORTE; i++)
        if (M.vp[NANZ_VP_QRWLAN + i]) return true;
    for (int i = 0; i < NANZ_SCHLUESSEL_WORTE; i++)
        if (M.vp[NANZ_VP_SCHLUESSEL + i]) return true;
    return false;
}

static void test_wlan_einrichten(void)
{
    char t[64];
    static const uint16_t key[12] = {2, 11, 3, 12, 4, 13, 5, 14, 6, 15, 7, 16};   // 1A2B3C4D5E6F
    start("Erster Start: WLAN vor dem Einrichtungsassistenten");
    netz(false, true, "1A2B3C4D5E6F");
    seite_setzen(60);
    warte(2000);
    text_lesen(0x3800, 24, t);
    PRUEFE(M.seite == 27 && !strcmp(t, "WIFI:T:WPA;S:Rocket-R58-0AF9;P:1A2B3C4D5E6F;;"), "Seite %d, „%s“", M.seite, t);
    PRUEFE(!memcmp(&M.vp[0x3818], key, sizeof key) && (M.vp[0x3800 + 22] & 255) == 0 && M.vp[0x3800 + 23] == 0, "Schlüssel");
    warte(200000);
    PRUEFE(M.seite == 27, "bleibt stehen, Seite %d", M.seite);
    druecke(102);
    seite_setzen(60);
    warte(3000);
    PRUEFE(M.seite == 60, "Pfeil zurück: kein zweites Mal, Seite %d", M.seite);

    start("Offenes eigenes WLAN");
    netz(false, true, "");
    menue();
    druecke(100);
    text_lesen(0x3800, 24, t);
    PRUEFE(M.seite == 27 && !strcmp(t, "WIFI:T:nopass;S:Rocket-R58-0AF9;;"), "„%s“", t);
    for (int i = 0; i < 12; i++) PRUEFE(M.vp[0x3818 + i] == 0, "Schlüssel %d leer", i);
    netz(false, true, "000000000001");                              // der Schlüssel wechselt: Das Display folgt
    warte(1500);
    PRUEFE(M.vp[0x3818] == 1 && M.vp[0x3823] == 2, "neuer Schlüssel");
    netz(false, false, "");
    warte(1500);
    PRUEFE(M.seite == 28, "Seite %d", M.seite);

    start("WLAN ändern");
    netz(true, false, "");
    menue();
    druecke(101);
    druecke(172);
    PRUEFE(g_oeffnen_n == 1 && M.seite == 27, "%d × geöffnet, Seite %d", g_oeffnen_n, M.seite);
    netz(true, true, "1A2B3C4D5E6F");
    warte(100000);
    PRUEFE(M.seite == 27, "eigenes WLAN hat Vorrang, Seite %d", M.seite);
    netz(true, false, "");
    warte(1500);
    PRUEFE(M.seite == 25, "eigenes WLAN wieder zu, Seite %d", M.seite);

    start("WLAN ändern, eigenes WLAN kommt nicht");
    netz(true, false, "");
    menue();
    druecke(101);
    druecke(172);
    warte(18000);
    PRUEFE(M.seite == 25, "Seite %d", M.seite);

    start("WLAN ändern, zurück");
    netz(true, false, "");
    menue();
    druecke(101);
    druecke(172);
    netz(true, true, "1A2B3C4D5E6F");
    warte(1500);
    druecke(102);
    PRUEFE(M.seite == 4, "Seite %d", M.seite);
    druecke(100);
    PRUEFE(M.seite == 25, "ohne Wunsch geht verbunden vor, Seite %d", M.seite);
    PRUEFE(!schluessel_im_display(), "Passwort bleibt nach dem Zurück im Display");

    // Der Update-Tunnel liest den Speicher des Displays: Dort darf das Passwort nur stehen, solange Seite 27 steht
    start("Passwort gelöscht, wenn Standby Seite 27 verdrängt");
    netz(false, true, "1A2B3C4D5E6F");
    menue();
    druecke(100);
    PRUEFE(M.seite == 27 && schluessel_im_display(), "Seite %d, Passwort steht nicht da", M.seite);
    seite_setzen(1);
    warte(1000);
    PRUEFE(!schluessel_im_display(), "Passwort bleibt im Standby im Display");

    start("Passwort gelöscht nach Neustart des ESP");
    netz(false, false, "");
    for (int i = 0; i < 24; i++) M.vp[0x3800 + i] = 0x5757;          // Rest von vor dem Neustart
    for (int i = 0; i < 12; i++) M.vp[0x3818 + i] = 3;
    menue();
    warte(2000);
    PRUEFE(!schluessel_im_display(), "Rest von vor dem Neustart bleibt");

    start("Passwort gelöscht nach Neustart des ESP, Maschine im Standby");
    netz(false, false, "");
    for (int i = 0; i < 24; i++) M.vp[0x3800 + i] = 0x5757;
    seite_setzen(1);
    warte(2000);
    PRUEFE(!schluessel_im_display(), "Rest bleibt im Standby");
}

static void test_platz_halten(void)
{
    g_fall = "Platz halten";
    nanz_woche_t w;
    P_n = 0;
    plan("p1", "Früh", 2, "06:00", "07:00");
    plan("p2", "Spät", 2, "17:00", "18:00");
    nanz_woche_aus_plaenen(P, P_n, &w);
    w.z[0][0] = zeit(false, 8, 0, 10, 0);
    PRUEFE(nanz_plaene_aus_woche(P, &P_n, &w), "nicht gespeichert");
    nanz_woche_aus_plaenen(P, P_n, &w);
    PRUEFE(!w.z[0][0].an && ist_zeit(&w.z[0][1], true, 17, 0, 18, 0), "Uhrzeit 2 ist verrutscht: %d:%d / %d:%d", w.z[0][0].t[0],
           w.z[0][0].t[1], w.z[0][1].t[0], w.z[0][1].t[1]);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    test_tabelle();
    test_rundgang();
    test_oeffnen();
    test_jede_taste();
    test_felder();
    test_speichern();
    test_schalter();
    test_web();
    test_fremde_seite();
    test_beruehrt();
    test_seite_ohne_taste();
    test_wlan();
    test_sperre();
    test_info();
    test_wlan_einrichten();
    test_shots_anzeige();
    test_zustand();
    test_leitung();
    test_mainboard();
    test_neustarts();
    test_verlorene_meldung();
    test_zufall();
    test_plaene();
    test_plaene_zufall();
    test_platz_halten();
    test_muehle();
    test_anzeigen();
    test_wartung();
    test_spuelen();
    test_vorbruehen_bezug();
    test_noch_min();
    teil_c(argv[1]);
    printf("%d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
