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
#include "n_anzeige_intern.h"
#include "n_muehle.h"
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
    if (seite >= 31 && seite <= 34) return NANZ_BL_ANZEIGEN;
    if (seite == 25 || seite == 27) return NANZ_BL_WLAN;
    if (seite == 37) return NANZ_BL_INFO;
    if (seite == 26) return NANZ_BL_ZUSTAND;
    if (seite == 2 || seite == 4 || seite == 29 || seite == 30) return NANZ_BL_MUEHLE;
    if (seite == 35) return NANZ_BL_WARTUNG;
    if (seite == 3 || seite == 36) return NANZ_BL_SPUELEN;
    if (seite == 50) return NANZ_BL_VORBRUEHEN;
    if (seite == 8 || seite == 9 || seite == 10 || (seite >= 18 && seite <= 21)) return NANZ_BL_KAL;
    return NANZ_BL_KEINER;
}
static bool block_auf(int b, uint8_t seite)   // gehört der Block zur Seite?
{
    return b == block(seite) || (seite == 27 && (b == NANZ_BL_QRWLAN || b == NANZ_BL_SCHLUESSEL)) ||
           (seite == 4 && b == NANZ_BL_VORBRUEHEN);      // schon im Menü, damit die Seite beim Erscheinen stimmt
}
static int block_vp(uint16_t vp)
{
    if (vp >= 0x3800) return vp < 0x3818 ? NANZ_BL_QRWLAN : vp < 0x3830 ? NANZ_BL_SCHLUESSEL : NANZ_BL_INFO;
    return vp < 0x3000 ? NANZ_BL_KAL : vp < 0x3020 ? NANZ_BL_WLAN : vp < 0x303D ? NANZ_BL_ZUSTAND : vp < 0x3047 ? NANZ_BL_MUEHLE
           : vp < 0x3100 ? NANZ_BL_ANZEIGEN : vp < 0x3120 ? NANZ_BL_WARTUNG : vp < 0x312A ? NANZ_BL_SPUELEN : NANZ_BL_VORBRUEHEN;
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

static void mainboard_takt(void)
{
    if (M.schreibt_bis && T >= M.schreibt_bis) {
        uint16_t vp, w[RR_ANZ_WORTE];
        uint8_t n;
        if (M.da && rr_unpack_anz_schreiben(M.auftrag.nutz, M.auftrag.n, &vp, w, &n)) memcpy(&M.vp[vp], w, 2u * n);
        M.schreibt_bis = 0;
    }
    if (M.wechsel_ms && T - M.wechsel_ms >= WECHSEL_MS && T % 100 == 0) M.wechsel_ms = 0;
}

static bool senden(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n)
{
    (void)ctx;
    if (!L.verbunden || T < M.voll_bis) return false;
    M.gesendet_n++;
    PRUEFE(T - M.letzter_ms >= NANZ_ABSTAND_MS, "nur %d ms nach dem letzten Rahmen", (int)(T - M.letzter_ms));
    M.letzter_ms = T;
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
#define VORBR_PRUEFE(a, b, c, ...)                                                                                        \
    do {                                                                                                                  \
        PRUEFE(M.vp[0x312A] == (a) && M.vp[0x312B] == (b) && M.vp[0x312C] == (c), "Display %d %d %d", M.vp[0x312A],        \
               M.vp[0x312B], M.vp[0x312C]);                                                                               \
    } while (0)
static int g_v_n;
static void vorbruehen_setzen(void *ctx, nanz_vorbr_t was, int32_t wert)
{
    (void)ctx;
    g_v_n++;
    PRUEFE(was < NANZ_V_ANZAHL && L.vorbr.kann, "Vorbrühen %d", was);
    if (was < NANZ_V_ANZAHL) L.vorbr.wert[was] = wert;
}
static const nanz_anbindung_t ANB = {NULL, senden, lage, woche_lesen, woche_schreiben, kalender_setzen, muehle_schalten, muehle_regel,
                                     regel_setzen, wlan_oeffnen, kopplung_starten, wartung_erledigt, reinigung, NULL, vorbruehen_setzen};
// Ab Werk: Nacht 22:00–06:00, Helligkeit 100/40/15, kleines Display alles an, 20 s, 100/30, LED aus, Standby aus, blinkt an/an
static const uint16_t WERK[NANZ_R_ANZAHL] = {1320, 360, 100, 40, 15, 1, 1, 1, 1, 1, 20, 100, 30, 0, 1, 1, 1};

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
                    if (r.nutz[0] == RR_ANZ_TASTE && (r.nutz[2] == 100 || r.nutz[2] == 101)) M.taste_100 = true;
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
    g_gespeichert = g_schalter_n = g_muehle_n = g_regel_n = g_r_n = g_v_n = 0;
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
    warte(300);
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
    PRUEFE(NANZ_FELD_N == 68, "%d Felder", (int)NANZ_FELD_N);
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
    if (code == 101) return seite == 4 ? 37 : seite == 26 ? 0 : 26;
    if (code == 102) return seite == 26 ? 37 : (seite >= 25 && seite <= 28) || seite == 31 || seite == 37 ? 4 : seite >= 32 && seite <= 34 ? 31 : 0;
    if (seite == 37 && code == 172) return 27;
    if (seite == 4 && code == 150) return 35;                        // Wartung, geführtes Rückspülen und zurück
    if (seite == 35 && code == 157) return 36;
    if (code == 158) return seite == 35 ? 4 : seite == 36 ? 35 : 0;
    if (seite == 32 && code == 174) return 38;
    if (seite == 4 && code == 111) return 31;
    if (seite == 31 && code >= 112 && code <= 114) return 32 + code - 112;
    if (seite == 4 && code == 26) return 10;
    if (seite == 4 && code == 44) return 24;
    if (seite == 4 && code == 104) return 30;                       // ohne Mühle: „Aufheizen“ ohne Mühlenteil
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
    if (s == 26 || s == 37) druecke(101);
    if (s == 26) druecke(101);
    if ((s >= 31 && s <= 34) || s == 38) druecke(111);
    if (s >= 32 && s <= 34) druecke(112 + s - 32);
    if (s == 38) {
        druecke(112);
        druecke(174);
    }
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
    static const uint8_t seiten[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 18, 19, 20, 21, 23, 24, 25, 26, 27, 28, 31, 32, 33, 34, 35, 36, 37, 38, 39, 50, 54, 60, 65, 88};
    int n = 0;
    for (size_t i = 0; i < sizeof seiten; i++)
        for (int code = 26; code <= 174; code++) {
            if (!rr_anz_taste_esp((uint16_t)code)) continue;
            start("jede Taste auf jeder Seite");
            const int s = seiten[i];
            auf_seite(s);
            const bool fremd = !rr_anz_seite_esp((uint8_t)s) || s == 4;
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
            if (!soll && fremd) PRUEFE(M.gesendet_n == vorher, "Seite %d, Taste %d: %d Rahmen", s, code, M.gesendet_n - vorher);
            PRUEFE(g_gespeichert == 0, "Seite %d, Taste %d: gespeichert", s, code);
            const int seite_der_taste = code >= 115 && code <= 118 ? 31 : code >= 119 && code <= 124 ? 32 :
                                        code >= 125 && code <= 135 ? 33 : code >= 136 && code <= 141 ? 34 : 0;
            // Was schon so steht (hellste Stufe plus, LED-Standby „aus“), wird nicht noch einmal geschrieben
            const bool steht = code == 120 || code == 133 || code == 137;
            PRUEFE(g_r_n == (s == seite_der_taste && !steht), "Seite %d, Taste %d: %d Regeln geschrieben", s, code, g_r_n);
            PRUEFE((g_schalter_n == 1) == (s == 24 && code == 27), "Seite %d, Taste %d: Schalter", s, code);
            PRUEFE(!g_v_n, "Seite %d, Taste %d: Vorbrühen ohne Platine, die es kann", s, code);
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
    PRUEFE(M.gesendet_n == 0, "schreibt ohne sichtbare Seite");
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

static void test_zustand(void)
{
    start("Zustand");
    menue();
    druecke(101);                       // ⓘ im Menü: „Weitere Einstellungen“
    druecke(101);                       // dort „Zustand“
    PRUEFE(M.seite == 26, "Seite %d", M.seite);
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
    druecke(102);
    druecke(102);
    PRUEFE(M.seite == 4, "zurück ins Menü, Seite %d", M.seite);
}

// Seiten 31–34: Wort für Wort aus den Regeln
static void anzeigen_pruefen(const char *was)
{
    static const char KOD[NANZ_R_ANZAHL + 1] = "HHFFFSSSSSFFFSDSS";   // Halbe, Fünftel, Schalter, Drei
    for (int i = 0; i < NANZ_R_ANZAHL; i++) {
        const int v = L.regel[i], soll = KOD[i] == 'H' ? 100 + v / 30 : KOD[i] == 'F' ? 100 + (v + 2) / 5 : v;
        PRUEFE(M.vp[0x3047 + i] == soll, "%s: Seite %d, Wort %d ist %d statt %d", was, M.seite, i, M.vp[0x3047 + i], soll);
    }
}
static void stimmt(const char *was)   // Display zeigt, was der Automat meint
{
    if (block(M.seite) == NANZ_BL_KAL)
        PRUEFE(N.ansicht && kal_zeigt(N.tag, N.feld, &N.entwurf.z[N.tag][0], &N.entwurf.z[N.tag][1]), "%s: Kalender auf Seite %d falsch", was,
               M.seite);
    if (M.seite == 25) PRUEFE(M.vp[0x3014] == L.balken && (M.vp[0x3000] & 15) == L.ip[3] % 10 + 1, "%s: WLAN falsch", was);
    if (M.seite == 26) PRUEFE(M.vp[0x3030] == L.fehler, "%s: Zustand falsch", was);
    if (M.seite >= 31 && M.seite <= 34) anzeigen_pruefen(was);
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
    druecke(NANZ_T_ANZEIGEN);
    if (seite > 31) druecke(NANZ_T_GROSS + seite - 32);
    PRUEFE(M.seite == seite, "Seite %d nicht erreicht, steht auf %d", seite, M.seite);
}

static void test_anzeigen(void)
{
    start("Anzeigen: Wege und Werte");
    menue();
    druecke(NANZ_T_ANZEIGEN);
    PRUEFE(M.seite == 31, "Menü → %d", M.seite);
    anzeigen_pruefen("Seite 31");
    for (int s = 32; s <= 34; s++) {
        druecke(NANZ_T_GROSS + s - 32);
        PRUEFE(M.seite == s, "31 → %d statt %d", M.seite, s);
        anzeigen_pruefen("Unterseite");
        druecke(NANZ_T_MENUE);
        PRUEFE(M.seite == 31, "%d zurück → %d", s, M.seite);
    }
    druecke(NANZ_T_MENUE);
    PRUEFE(M.seite == 4, "31 zurück → %d", M.seite);
    druecke(NANZ_T_ANZEIGEN);
    L.regel[NANZ_R_NACHT_VON] = 23 * 60 + 47;      // in der App geändert, krumm: abgerundet
    L.regel[NANZ_R_HELL_TAG] = 72;
    warte(700);
    anzeigen_pruefen("aus der App");
    PRUEFE(M.vp[0x3047] == 147 && M.vp[0x3049] == 114 && g_r_n == 0, "%d %d, %d geschrieben", M.vp[0x3047], M.vp[0x3049], g_r_n);

    start("Anzeigen: Nachtzeiten in halben Stunden");
    anzeigen_oeffnen(31);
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
        {132, NANZ_R_MINI_TAG, 33, 0}, {134, NANZ_R_MINI_NACHT, 33, 0}};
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
    anzeigen_oeffnen(33);
    static const uint8_t HALT[][3] = {{20, 1, 25}, {20, 0, 15}, {0, 0, 0}, {60, 1, 60}, {3, 0, 0}, {7, 1, 10}, {60, 0, 55}};
    for (size_t i = 0; i < sizeof HALT / sizeof *HALT; i++) {
        L.regel[NANZ_R_MINI_HALTEN] = HALT[i][0];
        warte(700);
        druecke(NANZ_T_MINI_HALTEN_MINUS + HALT[i][1]);
        PRUEFE(L.regel[NANZ_R_MINI_HALTEN] == HALT[i][2], "%d: %d statt %d", HALT[i][0], L.regel[NANZ_R_MINI_HALTEN], HALT[i][2]);
    }

    start("Anzeigen: Schalter");
    static const uint8_t SCHALT[][3] = {{125, NANZ_R_MINI_AN, 33}, {126, NANZ_R_MINI_TIMER, 33}, {127, NANZ_R_MINI_HEIZEN, 33},
                                        {128, NANZ_R_MINI_PUMPE, 33}, {129, NANZ_R_MINI_BEREIT, 33}, {136, NANZ_R_LED_AN, 34},
                                        {140, NANZ_R_LED_AUFHEIZEN, 34}, {141, NANZ_R_LED_FEHLER, 34}};
    for (size_t i = 0; i < sizeof SCHALT / sizeof *SCHALT; i++) {
        anzeigen_oeffnen(SCHALT[i][2]);
        const int vorher = L.regel[SCHALT[i][1]];
        druecke(SCHALT[i][0]);
        PRUEFE(L.regel[SCHALT[i][1]] == !vorher && M.vp[0x3047 + SCHALT[i][1]] == !vorher, "Taste %d: %d", SCHALT[i][0], L.regel[SCHALT[i][1]]);
        druecke(SCHALT[i][0]);
        PRUEFE(L.regel[SCHALT[i][1]] == vorher, "Taste %d zurück", SCHALT[i][0]);
    }
    anzeigen_oeffnen(34);
    for (int i = 2; i >= 0; i--) {
        druecke(NANZ_T_LED_STANDBY + i);
        PRUEFE(L.regel[NANZ_R_LED_STANDBY] == i + 1 && M.vp[0x3047 + NANZ_R_LED_STANDBY] == i + 1, "Wahl %d: %d", 137 + i, L.regel[NANZ_R_LED_STANDBY]);
    }
    taste(NANZ_T_LED_AN);
    taste(NANZ_T_LED_AN);
    warte(700);
    PRUEFE(!L.regel[NANZ_R_LED_AN], "zweimal im selben Takt: %d", L.regel[NANZ_R_LED_AN]);

    start("Anzeigen: zurück von der Sprachwahl");
    anzeigen_oeffnen(32);
    seite_setzen(11);
    warte(700);
    PRUEFE(M.seite == 11, "Sprachwahl: %d", M.seite);
    seite_setzen(4);
    warte(700);
    PRUEFE(M.seite == 32, "nach der Sprache: %d", M.seite);
    anzeigen_pruefen("nach der Sprache");
    seite_setzen(4);                            // jetzt will der Benutzer wirklich ins Menü
    warte(700);
    PRUEFE(M.seite == 4, "nur einmal: %d", M.seite);
    static const uint8_t NIE[][3] = {{32, 2, 4}, {32, 4, 4}, {4, 11, 4}, {31, 11, 4}, {33, 11, 4}, {32, 11, 2}};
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
    anzeigen_oeffnen(32);
    seite_setzen(11);
    warte(500);
    melden(RR_ANZ_DA, 0);
    warte(500);
    seite_setzen(4);
    warte(1000);
    PRUEFE(M.seite == 4, "nach DA: %d", M.seite);
    start("Anzeigen: Sprache, dann Hauptseite, später Menü");
    anzeigen_oeffnen(32);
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

static void spuelen_oeffnen(const char *fall)
{
    wartung_oeffnen(fall);
    druecke(NANZ_T_SPUELEN);
    PRUEFE(M.seite == 36 && g_reinigung, "Seite %d, Kennzeichnung %d", M.seite, g_reinigung);
    PRUEFE(M.vp[0x3123] == 1 && zahl_links(0x3126, 1) == 0 && zahl_links(0x3128, 1) == 0 && M.vp[0x3127] == 2 && !M.vp[0x3129],
           "Anfang: Phase %d", M.vp[0x3123]);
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
    spuelen_oeffnen("Rückspülen: zehn Durchgänge");
    // erster Zug: die Bezugsseite zählt herunter
    M.gesperrt = true;
    L.bezug = true;
    seite_setzen(3);
    warte(3000);
    PRUEFE(M.seite == 3 && M.vp[0x3120] == 2, "Stoppuhr %d", M.vp[0x3120]);
    PRUEFE(zahl_links(0x3121, 2) >= 6 && zahl_links(0x3121, 2) <= 8, "Rest %d", zahl_links(0x3121, 2));
    PRUEFE(M.vp[0x3123] == 1, "Hebel bleibt oben: %d", M.vp[0x3123]);
    warte(8000);
    PRUEFE(zahl_links(0x3121, 2) == 0 && M.vp[0x3123] == 2, "jetzt runter: %d %d", zahl_links(0x3121, 2), M.vp[0x3123]);
    L.bezug = false;
    warte(2000);
    PRUEFE(M.vp[0x3120] == 2 && zahl_links(0x3121, 2) >= 7, "Pause auf der Bezugsseite: %d", zahl_links(0x3121, 2));
    warte(3000);
    M.gesperrt = false;
    seite_setzen(2);
    M.taste_ms = T;
    warte(1000);
    PRUEFE(M.seite == 36 && M.vp[0x3123] == 3 && zahl_links(0x3126, 1) == 1, "nach Zug 1: Seite %d, Phase %d, %d", M.seite, M.vp[0x3123],
           zahl_links(0x3126, 1));
    PRUEFE(zahl_links(0x3124, 2) >= 1 && zahl_links(0x3124, 2) <= 5, "Restpause %d", zahl_links(0x3124, 2));
    warte(5000);
    PRUEFE(M.vp[0x3123] == 1 && zahl_links(0x3124, 2) == -1 && M.vp[0x3120] == 0, "wieder hoch: %d", M.vp[0x3123]);
    zug(1500);                                                      // Antippen zählt nicht
    PRUEFE(zahl_links(0x3126, 1) == 1 && g_reinigung, "kurzer Zug");
    for (int i = 0; i < 4; i++) zug(10000);
    PRUEFE(zahl_links(0x3126, 1) == 5 && zahl_links(0x3128, 1) == 0 && M.vp[0x3127] == 1, "Sieb ausspülen: %d", M.vp[0x3127]);
    const int befehle = M.seiten_n;
    warte(100000);                                                  // der Kern fiele nach 60 s zurück: Die Seite hält sich
    PRUEFE(M.seiten_n - befehle >= 2 && M.seiten_n - befehle <= 4, "%d Seitenbefehle in 100 s", M.seiten_n - befehle);
    PRUEFE(M.seite == 36 && g_reinigung, "Seite %d nach 100 s", M.seite);
    for (int i = 0; i < 4; i++) zug(10000);
    PRUEFE(zahl_links(0x3128, 1) == 4 && M.vp[0x3127] == 2 && !g_erledigt[0], "klar 4");
    zug(10000);
    PRUEFE(g_erledigt[0] == 1 && !g_reinigung && M.seite == 36, "fertig: erledigt %d, Kennzeichnung %d, Seite %d", g_erledigt[0],
           g_reinigung, M.seite);
    PRUEFE(M.vp[0x3129] == 3 && M.vp[0x3123] == 0 && zahl_links(0x3128, 1) == 5 && !M.vp[0x3120], "Bohne %d", M.vp[0x3129]);
    warte(RUHE_MS + 2000);                                          // ohne Taste zurück zur Hauptseite, und dort bleibt es
    PRUEFE(M.seite == 2, "nach fertig: %d", M.seite);
    zug(27000);                                                     // der nächste Shot ist ein Shot
    PRUEFE(!g_reinigung && g_erledigt[0] == 1 && !N.sp && M.seite == 2, "nach fertig bleibt die Hauptseite: %d", M.seite);

    spuelen_oeffnen("Rückspülen: zurück bricht ab");
    zug(10000);
    druecke(NANZ_T_W_ZURUECK);
    PRUEFE(M.seite == 35 && !g_reinigung && !N.sp, "Seite %d, %d", M.seite, g_reinigung);
    zug(10000);
    PRUEFE(!M.vp[0x3120] && M.seite == 2, "kein Countdown mehr: %d %d", M.vp[0x3120], M.seite);

    spuelen_oeffnen("Rückspülen: langer Bezug ist ein Shot");
    M.gesperrt = true;
    L.bezug = true;
    seite_setzen(3);
    warte(NANZ_ZUG_MAX_MS + 1000);
    PRUEFE(!g_reinigung && !N.sp && !M.vp[0x3120], "Ende nach %d ms", NANZ_ZUG_MAX_MS);
    L.bezug = false;
    M.gesperrt = false;
    seite_setzen(2);
    warte(2000);
    PRUEFE(M.seite == 2, "kein Zurückholen nach dem Shot: %d", M.seite);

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
    PRUEFE(!g_reinigung && !N.sp, "aus");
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
} c;
static uint16_t g_fw = 0x0100;         // meldet das Mainboard in HALLO_ANTWORT
static n_system_info_t g_si;

static void c_vom_stm(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    n_regel_rein(&R, b, rr_rahmen_bauen(typ, folge, nutz, n, b), T);
}

static bool g_vorbr_alt, g_vorbr_nein, g_vorbr_stumm, g_vorbr_ungelesen;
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
            if (befehl == RR_B_ANZEIGE_KALENDER) c.kalender++, c.kalender_arg = arg;
            if (befehl == RR_B_ANZEIGE_LICHT) {
                c.licht++, c.licht_arg = arg;
                PRUEFE(N_LED_FREI || (arg >> 16 & 255) == RR_LED_AUS, "LED %d, obwohl sie gesperrt ist", (int)(arg >> 16));
            }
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

static void c_speichern(void *ctx, const char *json)
{
    (void)ctx;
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

static void c_start(const char *fall, uint8_t geraet, const char *einstellungen)
{
    g_fall = fall;
    nanz_kern_frei(A);
    if (K) n_kern_frei(K);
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
    g_st.zustand = RR_Z_BEREIT;
    g_st.t_kaffee = 9250;
    g_st.t_dampf = 12150;
    for (int i = 0; i < RR_E_ANZAHL; i++) g_einst[i] = rr_einst_info((uint16_t)i)->werk;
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
    c_druecke(26);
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
    c_druecke(101);
    static const uint16_t fw_mb[3] = {1, 11, 18}, fw_esp[5] = {1, 11, 18, 27, 33};   // „1.0“ und „0.1.0“ (ohne „n-“) von rechts, je Wert +16 wie in Teil A
    PRUEFE(M.seite == 26 && !memcmp(&M.vp[0x3020], fw_mb, sizeof fw_mb) && !memcmp(&M.vp[0x3028], fw_esp, sizeof fw_esp) &&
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
    g_si.ntp_ok = false;
    c_warte(2500);
    PRUEFE(M.vp[0x3030] == 12 && M.vp[0x3031] == 0, "Zeit ohne Uhr: %d", M.vp[0x3031]);

    c_start("Fehler vor dem ESP-Start", RR_G_ORIGINALPLATINE, NULL);
    g_st.fehler_verriegelt = 1u << 7;
    c_warte(500);
    c_menue();
    c_druecke(101);
    c_druecke(101);
    PRUEFE(M.seite == 26 && M.vp[0x3030] == 7 && M.vp[0x3031] == 0, "Fehler %d, Zeit %d", M.vp[0x3030], M.vp[0x3031]);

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

    // Seite 29 und die Regeln: derselbe Weg wie in der App
    c_menue();
    c_druecke(104);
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

    // Was die Mühlensteuerung aus dem Kern liest
    nmu_lage_t l;
    g_st.zustand = RR_Z_STANDBY;
    c_warte(5000);
    nmu_kern_lage(K, &l, &r);
    PRUEFE(l.betrieb == NMU_B_NEIN && r.einschalten == NMU_EIN_HAND, "Standby: %d %d", l.betrieb, r.einschalten);
    static const struct { uint8_t z; bool heizt; } Z[] = {{RR_Z_AUFHEIZEN, true}, {RR_Z_BEZUG, true}, {RR_Z_AUFHEIZEN, true},
                                                          {RR_Z_BEREIT, false}, {RR_Z_ECO, true}};
    for (size_t i = 0; i < sizeof Z / sizeof *Z; i++) {
        g_st.zustand = Z[i].z;
        c_warte(5000);
        nmu_kern_lage(K, &l, &r);
        PRUEFE(l.betrieb == NMU_B_JA && l.heizt == Z[i].heizt && l.eco == (Z[i].z == RR_Z_ECO), "Zustand %d: heizt %d eco %d", Z[i].z,
               l.heizt, l.eco);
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

    // Ohne Mühle führt die Taste im Menü auf Seite 30, mit Mühle auf 29, und die Seite wechselt mit
    c_menue();
    c_druecke(104);
    PRUEFE(M.seite == 30 && M.vp[0x303F] == 102 && M.vp[0x303D] == 0, "ohne Mühle: Seite %d, %d", M.seite, M.vp[0x303F]);
    c_druecke(109);
    PRUEFE(M.vp[0x303F] == 105 && nk_regel_zahl(K, "bereitschaft.n_min", 10) == 5, "plus: %d", M.vp[0x303F]);
    g_stand = 1;
    nanz_kern_muehle(A, &g_stand, c_muehle_stand, c_muehle_taste);
    c_warte(2000);
    PRUEFE(M.seite == 29 && M.vp[0x303D] == 1 && M.vp[0x303E] == 3, "Mühle eingerichtet: Seite %d", M.seite);
    g_stand = 0;
    c_warte(2000);
    PRUEFE(M.seite == 30 && M.vp[0x303D] == 0 && M.vp[0x303E] == 0, "Mühle entfernt: Seite %d, %d %d", M.seite, M.vp[0x303D], M.vp[0x303E]);
    c_druecke(102);
    PRUEFE(M.seite == 4, "zurück: %d", M.seite);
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

static void kern_anzeigen(void)
{
    g_fw = 0x0109;
    c_start("Anzeigen am Kern", RR_G_ORIGINALPLATINE, NULL);
    c_menue();
    c_druecke(NANZ_T_ANZEIGEN);
    PRUEFE(M.seite == 31 && M.vp[0x3047] == 144 && M.vp[0x3048] == 112, "Seite %d, Nacht %d %d", M.seite, M.vp[0x3047], M.vp[0x3048]);
    static const uint16_t AB_WERK[NANZ_R_ANZAHL] = {144, 112, 120, 108, 103, 1, 1, 1, 1, 1, 104, 120, 106, 0, 1, 1, 1};
    for (int i = 0; i < NANZ_R_ANZAHL; i++) PRUEFE(M.vp[0x3047 + i] == AB_WERK[i], "ab Werk Wort %d: %d", i, M.vp[0x3047 + i]);
    c_druecke(NANZ_T_NACHT_VON_PLUS);
    c_druecke(NANZ_T_NACHT_BIS_MINUS);
    PRUEFE(!strcmp(nk_regel_text(K, "anzeige.nacht_von", ""), "22:30") && !strcmp(nk_regel_text(K, "anzeige.nacht_bis", ""), "05:30"), "%s %s",
           nk_regel_text(K, "anzeige.nacht_von", ""), nk_regel_text(K, "anzeige.nacht_bis", ""));
    c_druecke(NANZ_T_GROSS);
    c_druecke(NANZ_T_HELL_TAG_MINUS);
    c_druecke(NANZ_T_HELL_NACHT_PLUS);
    c_druecke(NANZ_T_HELL_STANDBY_PLUS);
    PRUEFE(nk_regel_zahl(K, "anzeige.helligkeit_tag", 0) == 90 && nk_regel_zahl(K, "anzeige.helligkeit_nacht", 0) == 50 &&
           nk_regel_zahl(K, "anzeige.helligkeit_standby", 0) == 20, "Helligkeit %g %g %g", nk_regel_zahl(K, "anzeige.helligkeit_tag", 0),
           nk_regel_zahl(K, "anzeige.helligkeit_nacht", 0), nk_regel_zahl(K, "anzeige.helligkeit_standby", 0));
    c_druecke(NANZ_T_MENUE);
    c_druecke(NANZ_T_KLEIN);
    for (int t = NANZ_T_MINI_AN; t <= NANZ_T_MINI_BEREIT; t++) c_druecke(t);
    c_druecke(NANZ_T_MINI_HALTEN_PLUS);
    c_druecke(NANZ_T_MINI_TAG_MINUS);
    c_druecke(NANZ_T_MINI_NACHT_PLUS);
    static const char *const MINI[] = {"mini.an", "mini.timer", "mini.heizen", "mini.pumpe", "mini.bereit"};
    for (size_t i = 0; i < 5; i++) PRUEFE(!strcmp(nk_regel_text(K, MINI[i], "an"), "aus"), "%s", MINI[i]);
    PRUEFE(nk_regel_zahl(K, "mini.halten_s", 0) == 25 && nk_regel_zahl(K, "mini.helligkeit_tag", 0) == 90 &&
           nk_regel_zahl(K, "mini.helligkeit_nacht", 0) == 40, "kleines Display %g %g %g", nk_regel_zahl(K, "mini.halten_s", 0),
           nk_regel_zahl(K, "mini.helligkeit_tag", 0), nk_regel_zahl(K, "mini.helligkeit_nacht", 0));
    c_druecke(NANZ_T_MENUE);
    c_druecke(NANZ_T_LED);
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
    PRUEFE(M.seite == 36 && K->l.reinigung_an, "Seite %d", M.seite);
    for (int i = 0; i < 9; i++) c_zug(10000);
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
    PRUEFE(M.seite == 36 && K->l.reinigung_an, "Seite %d", M.seite);
    const int32_t vorher = K->l.gesamt;
    c_zug(27000);
    PRUEFE(K->l.gesamt == vorher + 1 && nl_bezug_nr(&K->l, 0)->klasse == NLK_BEZUG && !K->l.reinigung_an, "Shot zählt: %d, Klasse %d",
           (int)K->l.gesamt, nl_bezug_nr(&K->l, 0)->klasse);
}

static void vorbr_start(const char *fall)
{
    c_start(fall, RR_G_ORIGINALPLATINE, NULL);
    c_warte(3000);
    c_menue();
    c_warte(700);
}
static void vorbr_auf(void)
{
    M.taste_ms = T;
    seite_setzen(50);
    c_warte(500);
}

static void kern_vorbruehen(void)
{
    vorbr_start("Vorbrühen: lesen und schreiben");
    VORBR_PRUEFE(0, 4, 6);             // Werk: aus, 2,0 s, 3,0 s
    vorbr_auf();
    c_druecke(NANZ_T_VORBR_AN);
    c_druecke(NANZ_T_VORBR_MS_PLUS);
    c_druecke(NANZ_T_VORBR_PAUSE_MINUS);
    PRUEFE(g_einst[RR_E_VORBRUEHEN_AN] == 1 && g_einst[RR_E_VORBRUEHEN_MS] == 2500 && g_einst[RR_E_VORBRUEHEN_PAUSE] == 2500,
           "Platine %d %d %d", (int)g_einst[RR_E_VORBRUEHEN_AN], (int)g_einst[RR_E_VORBRUEHEN_MS], (int)g_einst[RR_E_VORBRUEHEN_PAUSE]);
    VORBR_PRUEFE(1, 5, 5);
    PRUEFE(M.seite == 50, "Seite %d", M.seite);

    // Die Antwort der Platine kommt spät: Fünf Tipps sind fünf Schritte, die Zahl springt nie zurück
    vorbr_start("Vorbrühen: fünf schnelle Tipps, träge Platine");
    vorbr_auf();
    g_vorbr_spaet_ms = 250;
    g_vorbr_auftraege = 0;
    int vorher = M.vp[0x312B];
    for (int i = 0; i < 5; i++) {
        taste(NANZ_T_VORBR_MS_PLUS);
        for (int j = 0; j < 12; j++) {
            c_warte(10);
            PRUEFE(M.vp[0x312B] >= vorher, "Tipp %d: Zahl springt zurück, %d nach %d", i, M.vp[0x312B], vorher);
            vorher = M.vp[0x312B];
        }
    }
    for (int j = 0; j < 300; j++) {
        c_warte(10);
        PRUEFE(M.vp[0x312B] >= vorher, "Zahl springt zurück, %d nach %d", M.vp[0x312B], vorher);
        vorher = M.vp[0x312B];
    }
    PRUEFE(g_einst[RR_E_VORBRUEHEN_MS] == 4500 && M.vp[0x312B] == 9, "Platine %d, Display %d", (int)g_einst[RR_E_VORBRUEHEN_MS],
           M.vp[0x312B]);
    PRUEFE(g_vorbr_auftraege >= 2 && g_vorbr_auftraege <= 12, "%d Aufträge", g_vorbr_auftraege);
    g_vorbr_spaet_ms = 0;

    vorbr_start("Vorbrühen: abgelehnt");
    vorbr_auf();
    g_vorbr_nein = true;
    c_druecke(NANZ_T_VORBR_MS_PLUS);
    c_warte(2000);
    PRUEFE(M.vp[0x312B] == 4, "zeigt %d statt des Standes der Platine", M.vp[0x312B]);
    g_vorbr_nein = false;
    c_druecke(NANZ_T_VORBR_MS_PLUS);
    PRUEFE(g_einst[RR_E_VORBRUEHEN_MS] == 2500, "danach geht es wieder: %d", (int)g_einst[RR_E_VORBRUEHEN_MS]);

    vorbr_start("Vorbrühen: keine Antwort");
    vorbr_auf();
    g_vorbr_stumm = true;
    c_druecke(NANZ_T_VORBR_MS_PLUS);
    c_warte(5000);
    PRUEFE(M.vp[0x312B] == 4, "zeigt %d", M.vp[0x312B]);
    g_vorbr_stumm = false;

    vorbr_start("Vorbrühen: ohne Sendefreigabe");
    vorbr_auf();
    R.ohne_senden = true;
    g_vorbr_auftraege = 0;
    c_druecke(NANZ_T_VORBR_MS_PLUS);
    c_warte(2000);
    PRUEFE(!g_vorbr_auftraege, "%d Aufträge", g_vorbr_auftraege);
    R.ohne_senden = false;

    g_vorbr_alt = true;
    vorbr_start("Vorbrühen: Hauptplatine vor 1.11");
    vorbr_auf();
    VORBR_PRUEFE(0, 0, 0);
    g_vorbr_auftraege = 0;
    for (int code = NANZ_T_VORBR_AN; code <= NANZ_T_VORBR_PAUSE_PLUS; code++) c_druecke(code);
    PRUEFE(!g_vorbr_auftraege, "%d Aufträge", g_vorbr_auftraege);
    g_vorbr_alt = false;

    g_vorbr_ungelesen = true;
    vorbr_start("Vorbrühen: noch nicht gelesen");
    vorbr_auf();
    VORBR_PRUEFE(0, 0, 0);
    g_vorbr_auftraege = 0;
    for (int code = NANZ_T_VORBR_AN; code <= NANZ_T_VORBR_PAUSE_PLUS; code++) c_druecke(code);
    PRUEFE(!g_vorbr_auftraege, "%d Aufträge", g_vorbr_auftraege);
    g_vorbr_ungelesen = false;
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
    kern_schalter();
    kern_seiten();
    kern_schluessel();
    kern_luecke();
    kern_muehle();
    kern_durchwaermen();
    kern_anzeigen();
    kern_monate();
    kern_wartung();
    kern_licht();
    kern_einheiten();
    kern_ersatz();
    kern_vorbruehen();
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
    druecke(NANZ_T_MUEHLE);      // gehört zu Seite 2 und 29
    druecke(105);                // gehören zu Seite 29
    druecke(108);
    PRUEFE(g_muehle_n == 2 && g_regel_n == 0 && M.seite == 4 && M.vp[0x303D] == 2, "im Menü: %d %d, Seite %d", g_muehle_n, g_regel_n, M.seite);

    druecke(104);
    PRUEFE(M.seite == 29, "Menü → Mühle: %d", M.seite);
    muehle_pruefe(2, 3, 110, 1, "Seite 29");
    druecke(103);
    PRUEFE(g_muehle_n == 3 && M.vp[0x303D] == 1, "Schalten auf 29: %d %d", g_muehle_n, M.vp[0x303D]);
    for (int i = 0; i < 3; i++) {
        druecke(105 + i);
        PRUEFE(L.muehle_einschalten == i + 1 && M.vp[0x303E] == i + 1, "Wahl %d: %d %d", 105 + i, L.muehle_einschalten, M.vp[0x303E]);
    }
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
    druecke(104);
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
    seite_setzen(4);
    druecke(104);
    L.muehle = 0;                // Steckdose in der App entfernt: Die Seite geht, nichts bleibt stehen
    warte(1500);
    PRUEFE(M.seite == 30, "entfernt auf Seite 29: %d", M.seite);
    muehle_pruefe(0, 0, 120, 0, "entfernt");
    seite_setzen(2);
    warte(700);
    muehle_pruefe(0, 0, 120, 0, "Seite 2 nach dem Entfernen");
}

// ------------------------------------------------------------------ Vorbrühen (Seite 50)
// Das Display wechselt selbst aus dem Menü auf 50 und zurück: Der ESP erfährt die Seite, verlangen darf er sie nie (senden prüft das)
static void vorbr_lage(bool kann, int an, int ms, int pause)
{
    memset(&L.vorbr, 0, sizeof L.vorbr);
    if (!kann) return;
    L.vorbr.kann = true;
    L.vorbr.wert[NANZ_V_AN] = an;
    L.vorbr.wert[NANZ_V_MS] = ms;
    L.vorbr.wert[NANZ_V_PAUSE] = pause;
    L.vorbr.max[NANZ_V_AN] = 1;
    L.vorbr.min[NANZ_V_MS] = L.vorbr.min[NANZ_V_PAUSE] = 500;
    L.vorbr.max[NANZ_V_MS] = 8000;
    L.vorbr.max[NANZ_V_PAUSE] = 10000;
}
static void vorbr_seite(void)
{
    menue();
    M.taste_ms = T;
    seite_setzen(50);
    warte(700);
}

static void test_vorbruehen(void)
{
    start("Vorbrühen: Werte und Schalter");
    vorbr_lage(true, 0, 2000, 3000);
    warte(300);
    menue();
    warte(700);
    VORBR_PRUEFE(0, 4, 6);             // schon im Menü: Beim Erscheinen der Seite stimmen die Zahlen
    M.taste_ms = T;
    seite_setzen(50);
    warte(700);
    VORBR_PRUEFE(0, 4, 6);
    druecke(NANZ_T_VORBR_AN);
    VORBR_PRUEFE(1, 4, 6);
    PRUEFE(L.vorbr.wert[NANZ_V_AN] == 1, "nicht an");
    druecke(NANZ_T_VORBR_AN);
    VORBR_PRUEFE(0, 4, 6);
    druecke(NANZ_T_VORBR_MS_PLUS);
    VORBR_PRUEFE(0, 5, 6);
    druecke(NANZ_T_VORBR_PAUSE_MINUS);
    VORBR_PRUEFE(0, 5, 5);
    PRUEFE(M.seite == 50 && M.seiten_n == 0, "Seite %d, %d verlangt", M.seite, M.seiten_n);
    vorbr_lage(true, 1, 6000, 4500);     // in der App geändert
    warte(700);
    VORBR_PRUEFE(1, 12, 9);

    start("Vorbrühen: fünf schnelle Tipps");
    vorbr_lage(true, 1, 2000, 3000);
    warte(300);
    vorbr_seite();
    for (int i = 0; i < 5; i++) {
        taste(NANZ_T_VORBR_MS_PLUS);
        warte(120);
    }
    warte(700);
    PRUEFE(L.vorbr.wert[NANZ_V_MS] == 4500, "%d ms", (int)L.vorbr.wert[NANZ_V_MS]);
    VORBR_PRUEFE(1, 9, 6);
    taste(NANZ_T_VORBR_MS_MINUS);        // zwei Tasten im selben Takt
    taste(NANZ_T_VORBR_MS_MINUS);
    warte(700);
    PRUEFE(L.vorbr.wert[NANZ_V_MS] == 3500, "%d ms", (int)L.vorbr.wert[NANZ_V_MS]);

    start("Vorbrühen: Grenzen und Raster");
    static const struct {
        int was, ist, taste, soll;
    } FALL[] = {
        {NANZ_V_MS, 500, NANZ_T_VORBR_MS_MINUS, 500},          {NANZ_V_MS, 8000, NANZ_T_VORBR_MS_PLUS, 8000},
        {NANZ_V_MS, 7500, NANZ_T_VORBR_MS_PLUS, 8000},         {NANZ_V_MS, 1000, NANZ_T_VORBR_MS_MINUS, 500},
        {NANZ_V_MS, 2300, NANZ_T_VORBR_MS_PLUS, 2500},         {NANZ_V_MS, 2300, NANZ_T_VORBR_MS_MINUS, 2000},
        {NANZ_V_PAUSE, 500, NANZ_T_VORBR_PAUSE_MINUS, 500},    {NANZ_V_PAUSE, 10000, NANZ_T_VORBR_PAUSE_PLUS, 10000},
        {NANZ_V_PAUSE, 9500, NANZ_T_VORBR_PAUSE_PLUS, 10000},  {NANZ_V_PAUSE, 3200, NANZ_T_VORBR_PAUSE_MINUS, 3000},
    };
    for (size_t i = 0; i < sizeof FALL / sizeof *FALL; i++) {
        start("Vorbrühen: Grenzen und Raster");
        vorbr_lage(true, 1, 2000, 3000);
        L.vorbr.wert[FALL[i].was] = FALL[i].ist;
        warte(300);
        vorbr_seite();
        druecke(FALL[i].taste);
        PRUEFE(L.vorbr.wert[FALL[i].was] == FALL[i].soll && g_v_n == (FALL[i].soll != FALL[i].ist), "Fall %d: %d, %d × geschrieben",
               (int)i, (int)L.vorbr.wert[FALL[i].was], g_v_n);
        const uint16_t w = M.vp[0x312A + FALL[i].was];
        PRUEFE(w == (FALL[i].soll + 250) / 500, "Fall %d: zeigt %d", (int)i, w);
    }
    start("Vorbrühen: engere Grenze der Platine");
    vorbr_lage(true, 1, 5800, 3000);
    L.vorbr.max[NANZ_V_MS] = 6000;
    warte(300);
    vorbr_seite();
    druecke(NANZ_T_VORBR_MS_PLUS);
    PRUEFE(L.vorbr.wert[NANZ_V_MS] == 6000, "%d", (int)L.vorbr.wert[NANZ_V_MS]);

    start("Vorbrühen: die Platine kann es nicht");
    vorbr_lage(true, 1, 2000, 3000);
    warte(300);
    vorbr_seite();
    VORBR_PRUEFE(1, 4, 6);
    vorbr_lage(false, 0, 0, 0);
    warte(700);
    VORBR_PRUEFE(0, 0, 0);             // 0 = „–“
    for (int code = NANZ_T_VORBR_AN; code <= NANZ_T_VORBR_PAUSE_PLUS; code++) druecke(code);
    PRUEFE(!g_v_n && M.seite == 50, "%d × geschrieben, Seite %d", g_v_n, M.seite);
}

// Uhrzeit 1 abgeschaltet, Uhrzeit 2 kommt aus einem Plan ohne Kennung: Sie darf nicht auf Platz 1 vorrücken
// ------------------------------------------------------------------ Tastensperre (Seite 38), Info (37), WLAN einrichten (27)
static void sperren(const char *fall)
{
    start(fall);
    menue();
    druecke(111);
    druecke(112);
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
    druecke(101);
    PRUEFE(M.seite == 26, "Zustand, Seite %d", M.seite);
    druecke(102);
    PRUEFE(M.seite == 37, "zurück von Zustand, Seite %d", M.seite);
    druecke(173);
    PRUEFE(g_kopplung_n == 1 && M.vp[0x3848] == 1 && M.seite == 37, "%d × geöffnet, Stand %d", g_kopplung_n, M.vp[0x3848]);
    warte(150000);
    PRUEFE(M.seite == 37, "Code bleibt 3 Minuten stehen, Seite %d", M.seite);
    warte(100000);
    PRUEFE(M.seite == 2, "dann fällt die Seite zurück, Seite %d", M.seite);
    warte(700000);
    menue();
    druecke(101);
    PRUEFE(M.vp[0x3848] == 0, "nach 15 Minuten zu");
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
    test_seite_ohne_taste();
    test_wlan();
    test_sperre();
    test_info();
    test_wlan_einrichten();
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
    test_vorbruehen();
    test_anzeigen();
    test_wartung();
    test_spuelen();
    test_vorbruehen_bezug();
    test_noch_min();
    teil_c(argv[1]);
    printf("%d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
