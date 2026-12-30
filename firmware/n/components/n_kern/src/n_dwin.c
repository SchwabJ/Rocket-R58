// Eigenes DWIN-Display an N (n_dwin.h): Seitenlogik, Felder und Tasten. Struktur:
// drei Bereiche (Maschine · Soll · Info, dazu Zustandsseiten), Adressen und
// Icon-Sätze nach protokoll/dwin.yaml. Die Indizes der Icons kommen nur über die Namen aus dem erzeugten Header; welcher
// das ist (T5 oder T5L), wählt dwin_satz.h.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dwin_satz.h"
#include "n_dwin.h"
#include "n_intern.h"

// ------------------------------------------------------------------ Annahmen über dwin.yaml
// Ändert sich die YAML so, dass der Code hier falsch zeichnen würde, bricht der Build.
#define ND_VP_AB DW_VP_UHR_HH   // erstes Feld = vp.felder_ab
#ifdef DW_SEITE_ZIEL   // Satz mit der Seite „Shot-Ziel“ (T5), siehe unten „Shot-Ziel am Display“
#define ND_WORTE (DW_VP_SKALA + DW_STELLEN_SKALA - ND_VP_AB)
#else
#define ND_WORTE (DW_VP_KAFFEE_TON_B + DW_STELLEN_KAFFEE_TON_B - ND_VP_AB)
#endif
#define F(vp) ((vp) - ND_VP_AB)
#define IM_BLOCK(X) (DW_VP_##X >= ND_VP_AB && DW_VP_##X + DW_STELLEN_##X <= ND_VP_AB + ND_WORTE)

_Static_assert(ND_WORTE > 0 && ND_WORTE <= 120, "Feldblock passt in einen Schreibrahmen (Länge ≤ 255)");
_Static_assert(IM_BLOCK(UHR_HH) && IM_BLOCK(UHR_MM) && IM_BLOCK(VERBINDUNG) && IM_BLOCK(PILLE_L) && IM_BLOCK(PILLE_R) &&
                   IM_BLOCK(KAFFEE_IST_A) && IM_BLOCK(KAFFEE_IST_B) && IM_BLOCK(DAMPF_IST_A) && IM_BLOCK(DAMPF_IST_B) &&
                   IM_BLOCK(KAFFEE_ZUSATZ) && IM_BLOCK(DAMPF_ZUSATZ) && IM_BLOCK(KAFFEE_SOLL_K) &&
                   IM_BLOCK(DAMPF_SOLL_K) && IM_BLOCK(KAFFEE_BALKEN) && IM_BLOCK(DAMPF_BALKEN) && IM_BLOCK(HEUTE_A) &&
                   IM_BLOCK(HEUTE_B) && IM_BLOCK(LETZTER_A) && IM_BLOCK(LETZTER_B) && IM_BLOCK(HAUPTTASTE) &&
                   IM_BLOCK(SOLL_A) && IM_BLOCK(SOLL_B) && IM_BLOCK(HINWEIS) && IM_BLOCK(DAMPFKESSEL) &&
                   IM_BLOCK(SPERRE) && IM_BLOCK(WARTUNG) && IM_BLOCK(ERLEDIGT) && IM_BLOCK(MELDUNG) &&
                   IM_BLOCK(AUSSEHEN) && IM_BLOCK(SHOT_TEMP_A) && IM_BLOCK(SHOT_TEMP_B) && IM_BLOCK(TIMER_A) &&
                   IM_BLOCK(TIMER_B) && IM_BLOCK(ZIEL_INFO) && IM_BLOCK(ZEITLEISTE) && IM_BLOCK(LETZTER_SHOT_A) &&
                   IM_BLOCK(LETZTER_SHOT_B) && IM_BLOCK(URTEIL) && IM_BLOCK(URTEIL_GROSS) && IM_BLOCK(FEHLER_TITEL) &&
                   IM_BLOCK(FEHLER_TUN) && IM_BLOCK(NUMMER_A) && IM_BLOCK(NUMMER_B) && IM_BLOCK(SB_HH) &&
                   IM_BLOCK(SB_MM) && IM_BLOCK(SB_HINWEIS) && IM_BLOCK(KD_HH) && IM_BLOCK(KD_MM) &&
                   IM_BLOCK(FORTSCHRITT) && IM_BLOCK(SOLL_SKALA) && IM_BLOCK(ZIEL_MARKE_VON) &&
                   IM_BLOCK(ZIEL_MARKE_BIS) && IM_BLOCK(KAFFEE_TON_A) && IM_BLOCK(KAFFEE_TON_B),
               "alle Felder liegen im Block ab vp.felder_ab");
_Static_assert(DW_STELLEN_MELDUNG == 3, "drei Meldungszeilen");
_Static_assert(DW_STELLEN_ZEITLEISTE == 40, "Zeitleiste: 40 Stellen, bis 40 s eine je Sekunde");
// Zahlenpaare: rechts die letzte Ziffer 0…9 (T5L, feste Kante, dwin.yaml, Befund D3) oder die ganze Zahl (T5)
_Static_assert(DW_IST_B_B0_VON == 0 && DW_IST_B_B0_BIS >= 9 && DW_SOLL_B_B0_VON == 0 && DW_SOLL_B_B0_BIS >= 9 &&
                   DW_HEUTE_B_B0_VON == 0 && DW_HEUTE_B_B0_BIS >= 9 && DW_LETZTER_B_B0_VON == 0 &&
                   DW_LETZTER_B_B0_BIS >= 9 && DW_SHOT_TEMP_B_B0_VON == 0 && DW_SHOT_TEMP_B_B0_BIS >= 9 &&
                   DW_TIMER_B_B0_VON == 0 && DW_TIMER_B_B0_BIS >= 9 && DW_LETZTER_SHOT_B_B0_VON == 0 &&
                   DW_LETZTER_SHOT_B_B0_BIS >= 9 && DW_NUMMER_B_B0_VON == 0 && DW_NUMMER_B_B0_BIS >= 9,
               "rechte Hälfte eines Zahlenpaars: Ziffern 0 bis 9 oder ganze Zahlen ab 0");
// Ganze Zahlen: rechts muss jede Zahl liegen, die links als vordere Ziffern erlaubt ist, sonst zeigt N auf ein fremdes Icon
#define GANZ_REICHT(A, B) (DW_##B##_B0_BIS == 9 || DW_##B##_B0_BIS >= DW_##A##_B0_BIS * 10 + 9)
_Static_assert(GANZ_REICHT(IST_A, IST_B) && GANZ_REICHT(SOLL_A, SOLL_B) && GANZ_REICHT(HEUTE_A, HEUTE_B) &&
                   GANZ_REICHT(LETZTER_A, LETZTER_B) && GANZ_REICHT(SHOT_TEMP_A, SHOT_TEMP_B) &&
                   GANZ_REICHT(TIMER_A, TIMER_B) && GANZ_REICHT(LETZTER_SHOT_A, LETZTER_SHOT_B) &&
                   GANZ_REICHT(NUMMER_A, NUMMER_B),
               "ganze Zahlen decken den Bereich der linken Hälfte ab");
_Static_assert(DW_UHR_HH_B0_VON == 0 && DW_UHR_HH_B0_BIS == 23 && DW_UHR_MM_B0_VON == 0 && DW_UHR_MM_B0_BIS == 59 &&
                   DW_SB_HH_B0_VON == 0 && DW_SB_HH_B0_BIS == 23 && DW_SB_MM_B0_VON == 0 && DW_SB_MM_B0_BIS == 59,
               "Uhren: Stunden 0–23, Minuten 0–59");
_Static_assert(DW_PILLE_R_B0_VON == 1 && DW_PILLE_R_B0_BIS == 10, "Prognose: „etwa 1 … 10 min“ als Zahl");
_Static_assert(DW_BALKEN_KAFFEE_STUFEN == DW_BALKEN_DAMPF_STUFEN, "beide Temperaturbalken gleich fein");
_Static_assert(DW_SOLL_SKALA_B0_VON == DW_SOLL_K_B0_VON && DW_SOLL_SKALA_B0_BIS == DW_SOLL_K_B0_BIS &&
                   DW_SOLL_SKALA_B1_VON == DW_SOLL_K_B1_VON && DW_SOLL_SKALA_B1_BIS == DW_SOLL_K_B1_BIS,
               "Skala unter dem Sollwert: dieselben Bereiche wie die Sollwerte");
// Kaffee groß mit Ton (Aussehen C): je Ton ein Block mit genau den Werten von ist_a/ist_b
_Static_assert(DW_IST_TON_A_JE_TON == DW_IST_A_ANZAHL && DW_IST_TON_B_JE_TON == DW_IST_B_ANZAHL &&
                   DW_IST_TON_A_LEER == DW_IST_A_LEER && DW_IST_TON_A_B0_AB == DW_IST_A_B0_AB &&
                   DW_IST_TON_B_STRICH == DW_IST_B_STRICH && DW_IST_TON_B_B0_AB == DW_IST_B_B0_AB &&
                   DW_IST_TON_A_TON_GLUT == DW_IST_TON_B_TON_GLUT &&
                   DW_IST_TON_A_TON_BERNSTEIN == DW_IST_TON_B_TON_BERNSTEIN,
               "Kaffee mit Ton: Wert = Ton · je Ton + Wert von ist_a/ist_b");
_Static_assert(DW_ZIEL_MARKE_B0_VON == 10 && DW_ZIEL_MARKE_B0_BIS >= DW_STELLEN_ZEITLEISTE,
               "Zahlen am Shot-Glas: Sekunde 10 mindestens bis zur letzten Stelle der Zeitleiste");
#ifdef DW_SEITE_ZIEL
_Static_assert(DW_VP_ZIEL_VON_A >= ND_VP_AB && DW_VP_ZIEL_VON_B > DW_VP_ZIEL_VON_A && DW_VP_ZIEL_BIS_A > DW_VP_ZIEL_VON_B &&
                   DW_VP_ZIEL_BIS_B > DW_VP_ZIEL_BIS_A && DW_VP_ZIEL_WARN_A > DW_VP_ZIEL_BIS_B &&
                   DW_VP_ZIEL_WARN_B > DW_VP_ZIEL_WARN_A && DW_VP_ZIEL_WARN_B > DW_VP_KAFFEE_TON_B,
               "Felder des Shot-Ziels stehen am Ende des Blocks");
_Static_assert(DW_ZIEL_ZAHL_A_B0_VON == 1 && DW_ZIEL_ZAHL_A_B0_BIS == 9 && DW_ZIEL_ZAHL_B_B0_VON == 0 &&
                   GANZ_REICHT(ZIEL_ZAHL_A, ZIEL_ZAHL_B),
               "Shot-Ziel: Zahlenpaar 10 bis 99 s");
_Static_assert(DW_VP_SKALA > DW_VP_ZIEL_WARN_B && DW_ZIEL_MARKE_B0_BIS == 60, "Skala 0 bis 40 oder 0 bis 60 s, letztes Feld");
#endif
// Der T5 behält die Einstellungen des Originals: jeder Rahmen mit CRC16/Modbus (lo, hi) über alles ab dem Befehl, in
// beide Richtungen. Das Längenbyte zählt sie mit.
#if defined(DW_CRC) && DW_CRC
#define ND_CRC 2
#else
#define ND_CRC 0
#endif
_Static_assert(3 + 2 * ND_WORTE + ND_CRC <= 255, "alle Felder passen in einen Rahmen");
// Größte Ausgabe eines Schritts: Taste zurücksetzen und lesen, alle Felder, Seite, Helligkeit, zwei Abfragen
_Static_assert((6 + 2) + 7 + (6 + 2 * ND_WORTE) + (6 + 4) + (6 + 4) + 7 + 7 + 7 * ND_CRC <= ND_AUS_MAX,
               "ein Schritt passt in ND_AUS_MAX");

// ------------------------------------------------------------------ Zeiten (ms, monoton)
#define ND_LUECKE_MS 50         // angefangener Rahmen verfällt nach dieser Pause
#define ND_RUHE_10MS 6000       // Ruhezeit im Helligkeitswort (T5L); wirkungslos, weil N aktiv = Ruhe schreibt
#define ND_POLL_MS 100          // Taste abfragen (Rückfall, falls der Auto-Upload fehlt)
#define ND_SEITE_POLL_MS 1000   // aktuelle Seite lesen (Neustart des DWIN erkennen)
#define ND_SEITE_RUHE_MS 300    // so lange nach einem Seitenwechsel nicht vergleichen
#define ND_STUMM_MS 1000        // keine Antwort: DWIN still (getrennt oder startet neu)
#define ND_ABGLEICH_MS 5000     // alle Felder und die Seite regelmäßig neu schreiben
#define ND_HINWEIS_MS 4000      // Hinweis nach einer Taste, verschwindet von selbst
#define ND_ENTWURF_MS 1500      // Sollwert-Entwurf: so lange nach dem letzten Tippen geht die Absicht hinaus
#define ND_WACH_MS 60000        // Standby: Antippen zeigt so lange die Seite Maschine
#define ND_VERBINDEN_MS 3000    // Seite „Verbinde …“ höchstens so lange ohne Rahmen von der Maschine
#define ND_ERGEBNIS_MS 6000     // Ergebnis nach dem Bezug (Konzept §3.3)
#define ND_MELDUNGEN_MS 1000    // Meldungszeilen auf Info neu bestimmen

#define ND_EIN_MAX 16

// Hinweise nach einer Taste (eigene Nummern, Zuordnung zu den Icon-Sätzen unten)
enum { NH_KEIN, NH_GESPERRT, NH_BEDIENUNG, NH_SICHER, NH_MASCHINE_AUS, NH_WEG, NH_LAEUFT, NH_GESCHEITERT,
       NH_UNBEKANNT, NH_SPAETER, NH_ZIEL_MIT, NH_ZIEL_GRENZE, NH_ZIEL_APP };
// Wo der Hinweis steht: auf der Haupttaste (Maschine) oder in der Hinweiszeile (Soll, Info)
enum { NO_TASTE, NO_ZEILE };

typedef struct {
    uint16_t vp, wert;
} nd_meldung_t;

typedef struct {
    bool aktiv;
    int wert;
    int64_t taste_ms;
} nd_entwurf_t;

struct nd {
    // Empfang
    uint8_t puf[3 + 255];
    uint16_t pn;
    int64_t letztes_byte_ms;
    nd_meldung_t ein[ND_EIN_MAX];
    uint8_t ein_n;
    int64_t letzte_antwort_ms;      // N_KEINE = noch nie
    // Abgleich: was im DWIN steht
    uint16_t ist[ND_WORTE];
    bool bekannt, abgleich, stumm;
    int64_t abgleich_ms;
    int ist_seite;                  // Seite im DWIN mit Versatz des Seitensatzes, -1 = unbekannt
    int ist_hell;                   // geschriebene Helligkeit 0…100, -1 = unbekannt
    int64_t seite_ms;
    // 0x0014 zählt erst, wenn das Display zwei verschiedene gesetzte Seiten richtig gemeldet hat: Eins, das immer 0
    // meldet, läge auf „Verbinden“ (Seite 0) sonst zufällig richtig, und N schriebe danach jede Sekunde alles neu.
    int seite_gemeldet;             // erste richtig gemeldete Seite, -1 = noch keine
    bool seite_glaubt;
    int64_t poll_ms, seite_poll_ms;
    // Tasten: Code ≠ 0 zählt nur „scharf“; scharf wird die Taste erst, wenn wieder 0 gelesen wurde
    bool scharf, ruecksetzen;
    uint16_t letzter_code;
    int64_t null_ms;                 // zuletzt auf 0 gesetzt
    // Seitenlogik
    int nav;                        // gewählte Seite der Leiste: Maschine, Soll Kaffee, Soll Dampf, Info
    int blatt;                      // zuletzt gewähltes Blatt der Seite Soll
    int64_t wach_bis;
    bool daten, bezug_vorher, standby_vorher;
    int64_t ergebnis_bis;           // Ergebnis nach dem Bezug bis hier (N_KEINE = keins)
    int64_t start_ms;
    // Helligkeit: letzte Bedienung (Taste oder Bezug), Bildschirmschoner gerade aktiv (dunkler als sonst)
    int64_t aktiv_ms;
    bool schoner;
    // Hinweis, Absichten (je Art die neueste vom DWIN), Sollwert-Entwürfe (0 Kaffee, 1 Dampf)
    int hinweis, hinweis_ort;
    int64_t hinweis_bis;
    uint16_t abs_id[RP_A_ANZAHL];
    bool abs_offen[RP_A_ANZAHL];
    nd_entwurf_t ent[2];
#ifdef DW_SEITE_ZIEL
    // Entwurf des Shot-Ziels (von, bis, „zu lang ab“; NAN = nicht gesetzt)
    double ziel[NL_ZIEL_WERTE];
    bool ziel_aktiv;
    int64_t ziel_taste_ms;
#endif
    // Meldungszeilen auf Info
    uint16_t meldung[3];
    int64_t meldung_ms;
    nd_zaehler_t z;
};

// ------------------------------------------------------------------ Leben
nd_t *nd_neu(int64_t ms)
{
    nd_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->letzte_antwort_ms = N_KEINE;
    d->ist_seite = d->seite_gemeldet = -1;
    d->ist_hell = -1;
    d->aktiv_ms = ms;
    d->scharf = true;
    d->nav = DW_SEITE_MASCHINE;
    d->blatt = DW_SEITE_SOLL_KAFFEE;
    d->ergebnis_bis = N_KEINE;
    d->wach_bis = ms;
    d->start_ms = ms;
    d->poll_ms = d->seite_poll_ms = ms - ND_SEITE_POLL_MS;
    d->hinweis_bis = ms;
    d->meldung_ms = ms - ND_MELDUNGEN_MS;
    d->meldung[0] = DW_MELDUNG_KEINE;
    d->meldung[1] = d->meldung[2] = DW_MELDUNG_LEER;
    return d;
}

void nd_frei(nd_t *d)
{
    free(d);
}

void nd_zaehler(const nd_t *d, nd_zaehler_t *z)
{
    *z = d->z;
}

const char *nd_satz_name(void)
{
#ifdef DW_T5
    return "DWIN-Satz T5 (CRC)";
#else
    return "DWIN-Satz T5L (ohne CRC)";
#endif
}

int nd_seite(const nd_t *d)
{
    return d->ist_seite;
}

// Seitensätze je Aussehen (dwin.yaml › aussehen). Steht ein Satz im erzeugten Header auf DA 0, ist er noch nicht
// gebaut und N zeigt Satz A. P10/P11 setzen in dwin.yaml nur „da: true“, der Rest folgt von hier.
#define ND_AUSSEHEN_DA ((unsigned)(DW_AUSSEHEN_A_DA | DW_AUSSEHEN_B_DA << 1 | DW_AUSSEHEN_C_DA << 2))
_Static_assert(DW_AUSSEHEN_A_DA == 1 && DW_AUSSEHEN_A_VERSATZ == 0, "Seitensatz A muss da sein und bei 0 beginnen");
_Static_assert(DW_SEITEN_ANZAHL <= DW_AUSSEHEN_B_VERSATZ, "Seitensatz A reicht in den Satz B");

int nd_aussehen_versatz(const char *aussehen, unsigned da)
{
    if (!aussehen || !aussehen[0] || aussehen[1]) return 0;
    switch (aussehen[0]) {
    case 'B': return (da & 2u) ? DW_AUSSEHEN_B_VERSATZ : 0;
    case 'C': return (da & 4u) ? DW_AUSSEHEN_C_VERSATZ : 0;
    default: return 0;
    }
}

bool nd_taste_bekannt(uint16_t code)
{
    switch (code) {
    case DW_TASTE_NAV_MASCHINE:
    case DW_TASTE_NAV_SOLL:
    case DW_TASTE_NAV_INFO:
    case DW_TASTE_HAUPTTASTE:
    case DW_TASTE_KARTE_KAFFEE:
    case DW_TASTE_KARTE_DAMPF:
    case DW_TASTE_BLATT_KAFFEE:
    case DW_TASTE_BLATT_DAMPF:
    case DW_TASTE_KAFFEE_MINUS:
    case DW_TASTE_KAFFEE_PLUS:
    case DW_TASTE_DAMPF_MINUS:
    case DW_TASTE_DAMPF_PLUS:
    case DW_TASTE_DAMPFKESSEL:
    case DW_TASTE_SPERRE:
    case DW_TASTE_WARTUNG_ERLEDIGT:
    case DW_TASTE_AUSSEHEN_A:
    case DW_TASTE_AUSSEHEN_B:
    case DW_TASTE_AUSSEHEN_C:
    case DW_TASTE_ZURUECK:
    case DW_TASTE_EINSCHALTEN:
#ifdef DW_SEITE_ZIEL
    case DW_TASTE_ZIEL:
    case DW_TASTE_ZIEL_VON_MINUS:
    case DW_TASTE_ZIEL_VON_PLUS:
    case DW_TASTE_ZIEL_BIS_MINUS:
    case DW_TASTE_ZIEL_BIS_PLUS:
    case DW_TASTE_ZIEL_WARN_MINUS:
    case DW_TASTE_ZIEL_WARN_PLUS:
#endif
        return true;
    default:
        return false;
    }
}

// ------------------------------------------------------------------ Empfang
static void melden(nd_t *d, uint16_t vp, uint16_t wert)
{
    if (d->ein_n >= ND_EIN_MAX) {
        d->z.kaputt++;
        return;
    }
    d->ein[d->ein_n].vp = vp;
    d->ein[d->ein_n].wert = wert;
    d->ein_n++;
}

static void rahmen(nd_t *d, int64_t ms)
{
    const uint8_t *p = d->puf;
    uint8_t cmd = p[3];
    int len = p[2] - ND_CRC;   // ab hier ohne CRC
    if (len < 3 || (ND_CRC && dgus_crc16_modbus(p + 3, (size_t)len) != (p[3 + len] | p[4 + len] << 8))) {
        d->z.kaputt++;
        return;
    }
    if (cmd == 0x82 && len == 3 && p[4] == 0x4F && p[5] == 0x4B) {
        d->z.quittungen++;
    } else if (cmd == 0x83 && len >= 4 && len == 4 + 2 * p[6]) {
        uint16_t vp = (uint16_t)(p[4] << 8 | p[5]);
        for (int i = 0; i < p[6]; i++) melden(d, (uint16_t)(vp + i), (uint16_t)(p[7 + 2 * i] << 8 | p[8 + 2 * i]));
    } else {
        d->z.kaputt++;
        return;
    }
    d->z.rahmen++;
    d->letzte_antwort_ms = ms;
}

void nd_rein(nd_t *d, const uint8_t *b, size_t n, int64_t ms)
{
    for (size_t i = 0; i < n; i++) {
        uint8_t c = b[i];
        if (d->pn && ms - d->letztes_byte_ms > ND_LUECKE_MS) {
            d->pn = 0;
            d->z.kaputt++;
        }
        d->letztes_byte_ms = ms;
        if (d->pn == 0) {
            if (c == 0x5A) d->puf[d->pn++] = c;
        } else if (d->pn == 1) {
            if (c == 0xA5) {
                d->puf[d->pn++] = c;
            } else {
                d->z.kaputt++;
                d->pn = c == 0x5A ? 1 : 0;
            }
        } else if (d->pn == 2) {
            if (c < 3) {
                d->z.kaputt++;
                d->pn = 0;
            } else {
                d->puf[d->pn++] = c;
            }
        } else {
            d->puf[d->pn++] = c;
            if (d->pn == 3 + d->puf[2]) {
                rahmen(d, ms);
                d->pn = 0;
            }
        }
    }
}

// ------------------------------------------------------------------ Ausgabe
// Rahmen mit n Byte bis hierher abschließen: Länge, dazu die CRC, wenn das Display sie will
static size_t abschliessen(uint8_t *aus, size_t n)
{
    aus[0] = 0x5A;
    aus[1] = 0xA5;
    aus[2] = (uint8_t)(n - 3 + ND_CRC);
    if (ND_CRC) {
        uint16_t c = dgus_crc16_modbus(aus + 3, n - 3);
        aus[n] = (uint8_t)(c & 0xFF);
        aus[n + 1] = (uint8_t)(c >> 8);
    }
    return n + ND_CRC;
}

static size_t schreiben(uint8_t *aus, uint16_t vp, const uint16_t *w, int n)
{
    aus[3] = 0x82;
    aus[4] = (uint8_t)(vp >> 8);
    aus[5] = (uint8_t)(vp & 0xFF);
    for (int i = 0; i < n; i++) {
        aus[6 + 2 * i] = (uint8_t)(w[i] >> 8);
        aus[7 + 2 * i] = (uint8_t)(w[i] & 0xFF);
    }
    return abschliessen(aus, (size_t)(6 + 2 * n));
}

static size_t lesen(uint8_t *aus, uint16_t vp, uint8_t n)
{
    aus[3] = 0x83;
    aus[4] = (uint8_t)(vp >> 8);
    aus[5] = (uint8_t)(vp & 0xFF);
    aus[6] = n;
    return abschliessen(aus, 7);
}

// Helligkeit 0…100 % (VP 0x0082). T5L: aktiv = Ruhe, weil die Ruhe per Berührung in T5LCFG aus ist. T5: Stufe 0–63 wie
// das Original, zweites Wort 0 (kleinster Regelwert 5 % = Stufe 3, dunkel wird es nur mit 0).
static size_t helligkeit_schreiben(uint8_t *aus, int hell)
{
#ifdef DW_HELLIGKEIT_MAX
    const uint16_t w[2] = {(uint16_t)(lround(hell * DW_HELLIGKEIT_MAX / 100.0) << 8), 0};
#else
    const uint16_t w[2] = {(uint16_t)(hell << 8 | hell), ND_RUHE_10MS};
#endif
    return schreiben(aus, DW_VP_HELLIGKEIT, w, 2);
}

// ------------------------------------------------------------------ Zahlen
// Zahlenpaar an fester Kante (dwin.yaml, Befund D3): links alle Ziffern bis auf die letzte (Satz mit Bereich
// von–bis, ohne Ziffern der Wert „vorn“), rechts die letzte Ziffer mit Einheit. Passt die Zahl nicht: „–“ rechts.
// Auf dem T5 trägt die rechte Hälfte die ganze Zahl (ganz), die linke zeigt dort nichts: Welcher Platz benutzt wird,
// entscheidet das Display über die Wertebereiche seiner Elemente.
typedef struct {
    uint16_t vorn, ab, von, bis;    // linker Satz: Wert ohne vordere Ziffern, Index der ersten Zahl, Bereich
    uint16_t strich, ziffer;        // rechter Satz: „–“, Index der Ziffer oder Zahl 0
    bool ganz;                      // rechter Satz mit ganzen Zahlen
} nd_paar_t;
#define PAAR(A, VORN, B) \
    ((nd_paar_t){DW_##A##_##VORN, DW_##A##_B0_AB, DW_##A##_B0_VON, DW_##A##_B0_BIS, DW_##B##_STRICH, DW_##B##_B0_AB, \
                 DW_##B##_B0_BIS > 9})

static void paar(uint16_t *s, int vp_a, int vp_b, nd_paar_t p, bool gueltig, long n)
{
    long vorne = n / 10;
    if (!gueltig || n < 0 || (vorne && (vorne < p.von || vorne > p.bis))) {
        s[F(vp_a)] = p.vorn;
        s[F(vp_b)] = p.strich;
        return;
    }
    s[F(vp_a)] = vorne ? (uint16_t)(p.ab + vorne - p.von) : p.vorn;
    s[F(vp_b)] = (uint16_t)(p.ziffer + (p.ganz ? n : n % 10));
}

// Ganze Zahl eines Werts (false, wenn er keine Zahl hat)
static bool ganz(const n_wert_t *v, long *n)
{
    if (v->art != NW_ZAHL) return false;
    *n = lround(v->z);
    return true;
}

// Uhr aus zwei Sätzen: Stunden rechtsbündig bis zum Doppelpunkt, Minuten ab dem Doppelpunkt
static void uhr(uint16_t *s, int vp_hh, int vp_mm, uint16_t hh_strich, uint16_t hh_ab, uint16_t mm_strich,
                uint16_t mm_ab, bool gueltig, int64_t wand_ms)
{
    if (!gueltig || wand_ms == N_KEINE) {
        s[F(vp_hh)] = hh_strich;
        s[F(vp_mm)] = mm_strich;
        return;
    }
    struct tm tm;
    nz_lokal(wand_ms, &tm);
    s[F(vp_hh)] = (uint16_t)(hh_ab + tm.tm_hour);
    s[F(vp_mm)] = (uint16_t)(mm_ab + tm.tm_min);
}

// ------------------------------------------------------------------ Kern abfragen
static bool ist(const char *a, const char *b)
{
    return a && strcmp(a, b) == 0;
}

static bool wahr(const n_wert_t *w)
{
    return w->art == NW_BOOL && w->b;
}

static bool ruht(n_kern_t *k)
{
    const char *z = nk_zustand_text(k);
    return ist(z, "aus") || ist(z, "standby") || ist(z, "eco");
}

static bool verfuegbar(n_kern_t *k, int art)
{
    return na_verfuegbarkeit(k, art, "lokal", nk_zustand_text(k), NULL, 0);
}

// Hinweis zu einer abgelehnten Absicht. Gleiche Reihenfolge wie na_verfuegbarkeit (§7), gewählt nach der
// Bedingung, nicht nach dem Grundtext.
static int hinweis_fuer(n_kern_t *k, int art)
{
    const nv_absicht_t *a = &k->v.absichten[art];
    const char *z = nk_zustand_text(k);
    if (!nv_quelle_erlaubt(a, "lokal")) return NH_BEDIENUNG;
    if (!a->weg_vollstaendig) return NH_WEG;
    if (k->pf.ohne_senden && !a->intern) return NH_GESPERRT;   // keine Sendefreigabe
    if (k->bs_aktiv && (art == RP_A_SOLL_KAFFEE || art == RP_A_SOLL_DAMPF)) return NH_SICHER;
    if (k->sperre && art != RP_A_SPERRE) return NH_GESPERRT;
    if (!a->intern) {
        if (ist(z, "aus") && art != RP_A_EIN) return NH_MASCHINE_AUS;
        if (ist(z, "fehler")) return NH_GESPERRT;
        if (art == RP_A_EIN && !ruht(k)) return NH_LAEUFT;
    }
    return NH_GESPERRT;
}

static void hinweis(nd_t *d, int h, int ort, int64_t ms)
{
    d->hinweis = h;
    d->hinweis_ort = ort;
    d->hinweis_bis = ms + ND_HINWEIS_MS;
}

// ------------------------------------------------------------------ Absichten (Quelle lokal)
static int ort_von(int art)
{
    return art == RP_A_EIN || art == RP_A_STANDBY ? NO_TASTE : NO_ZEILE;
}

static void absicht(nd_t *d, n_kern_t *k, int art, n_wert_t wert, int64_t ms)
{
    char grund[240];
    const char *code = NULL;
    const na_eintrag_t *e = NULL;
    int st = nk_absicht(k, k->v.absichten[art].art, &wert, "lokal", grund, sizeof grund, &code, &e);
    if (st != 202 || !e) {
        d->abs_id[art] = 0;
        d->abs_offen[art] = false;
        hinweis(d, st == 409 ? hinweis_fuer(k, art) : NH_GESPERRT, ort_von(art), ms);
        return;
    }
    d->abs_id[art] = e->id;
    d->abs_offen[art] = e->zustand == NA_AUSSTEHEND;
    if (e->zustand == NA_GESCHEITERT) hinweis(d, NH_GESCHEITERT, ort_von(art), ms);
    else d->hinweis_bis = ms;   // „Wird übernommen …“ zeigt der laufende Zustand, erledigt zeigt der neue Wert
}

// Ergebnis der eigenen Absichten: gescheitert zeigt einen Hinweis (nicht „ersetzt“: dann läuft eine neuere).
// Erledigt zeigt nur der neue Zustand, kein eigenes „erledigt“.
static void absichten_verfolgen(nd_t *d, n_kern_t *k, int64_t ms)
{
    for (int art = 0; art < RP_A_ANZAHL; art++) {
        if (!d->abs_id[art]) continue;
        const na_eintrag_t *e = na_finden(k, d->abs_id[art]);
        if (!e || e->art != art) {
            d->abs_id[art] = 0;
            d->abs_offen[art] = false;
            continue;
        }
        if (!d->abs_offen[art] || e->zustand == NA_AUSSTEHEND) continue;
        d->abs_offen[art] = false;
        if (e->zustand == NA_GESCHEITERT && strcmp(e->grund, "ersetzt") != 0)
            hinweis(d, NH_GESCHEITERT, ort_von(art), ms);
    }
}

static const int SOLL_ART[2] = {RP_A_SOLL_KAFFEE, RP_A_SOLL_DAMPF};
static const int SOLL_WERT[2] = {RP_W_KESSEL_KAFFEE_SOLL, RP_W_KESSEL_DAMPF_SOLL};

// Ziel einer noch ausstehenden Sollwert-Absicht des DWIN (false = keine)
static bool soll_offen(nd_t *d, n_kern_t *k, int i, int *wert)
{
    int art = SOLL_ART[i];
    if (!d->abs_offen[art]) return false;
    const na_eintrag_t *e = na_finden(k, d->abs_id[art]);
    if (!e || e->wert.art != NW_ZAHL) return false;
    *wert = (int)lround(e->wert.z);
    return true;
}

// − / +: Entwurf, 1,5 s nach dem letzten Tippen geht die Absicht hinaus
static void soll_taste(nd_t *d, n_kern_t *k, int i, int richtung, int64_t ms)
{
    int art = SOLL_ART[i];
    nd_entwurf_t *e = &d->ent[i];
    if (!verfuegbar(k, art)) {
        e->aktiv = false;
        hinweis(d, hinweis_fuer(k, art), NO_ZEILE, ms);
        return;
    }
    if (!e->aktiv) {
        const n_wert_t *v = &k->wert[SOLL_WERT[i]];
        int basis = 0;
        if (!soll_offen(d, k, i, &basis)) {
            if (v->art != NW_ZAHL) {
                hinweis(d, NH_UNBEKANNT, NO_ZEILE, ms);   // Sollwert unbekannt: kein Entwurf ins Blaue
                return;
            }
            basis = (int)lround(v->z);
        }
        e->wert = basis;
        e->aktiv = true;
    }
    int w = e->wert + richtung;
    double lo, hi;
    if (na_bereich(k, art, &lo, &hi)) {   // steht das Soll schon außerhalb, führt nur die Taste zurück in den Bereich
        if (w < (int)ceil(lo)) w = richtung < 0 && e->wert < (int)ceil(lo) ? e->wert : (int)ceil(lo);
        if (w > (int)floor(hi)) w = richtung > 0 && e->wert > (int)floor(hi) ? e->wert : (int)floor(hi);
    }
    e->wert = w;
    e->taste_ms = ms;
    d->hinweis_bis = ms;
}

static void entwuerfe(nd_t *d, n_kern_t *k, int64_t ms)
{
    for (int i = 0; i < 2; i++) {
        nd_entwurf_t *e = &d->ent[i];
        if (!e->aktiv || ms - e->taste_ms < ND_ENTWURF_MS) continue;
        e->aktiv = false;
        const n_wert_t *v = &k->wert[SOLL_WERT[i]];
        if (!d->abs_offen[SOLL_ART[i]] && v->art == NW_ZAHL && lround(v->z) == e->wert) continue;   // unverändert
        absicht(d, k, SOLL_ART[i], nw_zahl(e->wert), ms);
    }
}

// Schalter (Dampfkessel): Ziel ist das Gegenteil des bestätigten Zustands
static void schalten(nd_t *d, n_kern_t *k, int art, int wert_id, int64_t ms)
{
    if (!verfuegbar(k, art)) {
        hinweis(d, hinweis_fuer(k, art), NO_ZEILE, ms);
        return;
    }
    const n_wert_t *v = &k->wert[wert_id];
    if (v->art != NW_BOOL) {
        hinweis(d, NH_UNBEKANNT, NO_ZEILE, ms);   // Zustand unbekannt: nichts umschalten
        return;
    }
    absicht(d, k, art, nw_bool(!v->b), ms);
}

// Wartung: die erste fällige Art in fester Reihenfolge (Anzeige und „Erledigt“ meinen dieselbe)
static const struct {
    const char *art;
    int faellig;
    uint16_t icon;
} WARTUNG[3] = {{"rueckspuelen", RP_W_WARTUNG_RUECKSPUELEN_FAELLIG, DW_WARTUNG_RUECKSPUELEN},
                {"filter", RP_W_WARTUNG_FILTER_FAELLIG, DW_WARTUNG_FILTER},
                {"entkalken", RP_W_WARTUNG_ENTKALKEN_FAELLIG, DW_WARTUNG_ENTKALKEN}};

static int wartung_faellig(const n_kern_t *k)
{
    for (int i = 0; i < 3; i++)
        if (wahr(&k->wert[WARTUNG[i].faellig])) return i;
    return -1;
}

static void wartung_erledigt(nd_t *d, n_kern_t *k, int64_t ms)
{
    int i = wartung_faellig(k);
    if (i < 0) return;   // Taste ist dann leer (kein Icon), nichts zu tun
    if (!verfuegbar(k, RP_A_WARTUNG_ERLEDIGT)) {
        hinweis(d, hinweis_fuer(k, RP_A_WARTUNG_ERLEDIGT), NO_ZEILE, ms);
        return;
    }
    absicht(d, k, RP_A_WARTUNG_ERLEDIGT, nw_text(WARTUNG[i].art), ms);
}

// Regeln über denselben Weg wie die App (PUT /api/v1/regeln, Quelle lokal): gleiche Prüfung, Journal, Speichern
static bool regeln_setzen(n_kern_t *k, const char *json)
{
    n_json_t j;
    nj_init(&j, 256);
    int st = n_kern_api(k, "PUT", "/api/v1/regeln", NULL, json, strlen(json), "lokal", &j);
    nj_frei(&j);
    return st == 200;
}

// Aussehen am Display: Regel anzeige.aussehen.
// Ein Seitensatz, der noch nicht gebaut ist, wirkt nicht (Satz A bleibt); das sagt der Hinweis.
static void aussehen_setzen(nd_t *d, n_kern_t *k, char satz, int64_t ms)
{
    char json[40];
    snprintf(json, sizeof json, "{\"anzeige.aussehen\":\"%c\"}", satz);
    const char s[2] = {satz, 0};
    if (!regeln_setzen(k, json)) hinweis(d, NH_GESCHEITERT, NO_ZEILE, ms);
    else if (satz != 'A' && nd_aussehen_versatz(s, ND_AUSSEHEN_DA) == 0) hinweis(d, NH_SPAETER, NO_ZEILE, ms);
    else d->hinweis_bis = ms;
}

#ifdef DW_SEITE_ZIEL
// ------------------------------------------------------------------ Shot-Ziel am Display
// − und + für „von“, „bis“ und „zu lang ab“ auf der Seite DW_SEITE_ZIEL, geöffnet mit DW_TASTE_ZIEL, zurück über die Leiste.
// Ein Wert, der an seinen Nachbarn stößt, zieht ihn mit (nl_ziel_schritt, wie das − und + im Web), das sagt die
// Hinweiszeile. Wie bei den Sollwerten geht der Entwurf 1,5 s nach dem letzten Tippen hinaus, alle Werte in einem Aufruf,
// und gilt dann überall, auch im laufenden Bezug. Nicht gesetzte Werte legt nur die App fest (kein Vorschlag vom Display).
static void ziel_lesen(const nd_t *d, const n_kern_t *k, double w[NL_ZIEL_WERTE])
{
    if (d->ziel_aktiv) memcpy(w, d->ziel, sizeof d->ziel);
    else for (int i = 0; i < NL_ZIEL_WERTE; i++) w[i] = nk_regel_zahl(k, NL_ZIEL_ID[i], NAN);
}

static void ziel_taste(nd_t *d, n_kern_t *k, int feld, int richtung, int64_t ms)
{
    double w[NL_ZIEL_WERTE], bereich[NL_ZIEL_WERTE][2];
    ziel_lesen(d, k, w);
    for (int i = 0; i < NL_ZIEL_WERTE; i++) {
        int idx;
        const nv_regel_t *r = nv_regel(&k->v, NL_ZIEL_ID[i], &idx);
        bereich[i][0] = r ? r->lo : 0;
        bereich[i][1] = r ? r->hi : 0;
    }
    uint8_t mit;
    int grenze;
    if (!nl_ziel_schritt(w, feld, richtung, bereich, &mit, &grenze)) {
        hinweis(d, grenze < 0 ? NH_ZIEL_APP : NH_ZIEL_GRENZE, NO_ZEILE, ms);
        return;
    }
    memcpy(d->ziel, w, sizeof w);
    d->ziel_aktiv = true;
    d->ziel_taste_ms = ms;
    if (mit) hinweis(d, NH_ZIEL_MIT, NO_ZEILE, ms);
    else d->hinweis_bis = ms;
}

static void ziel_entwurf(nd_t *d, n_kern_t *k, int64_t ms)
{
    if (!d->ziel_aktiv || ms - d->ziel_taste_ms < ND_ENTWURF_MS) return;
    d->ziel_aktiv = false;
    char json[160] = "{";
    bool neu = false;
    for (int i = 0; i < NL_ZIEL_WERTE; i++) {
        if (isnan(d->ziel[i])) continue;
        size_t n = strlen(json);
        snprintf(json + n, sizeof json - n, "%s\"%s\":%d", n > 1 ? "," : "", NL_ZIEL_ID[i], (int)lround(d->ziel[i]));
        neu |= d->ziel[i] != nk_regel_zahl(k, NL_ZIEL_ID[i], NAN);
    }
    n_kopieren(json + strlen(json), sizeof json - strlen(json), "}");
    if (neu && !regeln_setzen(k, json)) hinweis(d, NH_GESCHEITERT, NO_ZEILE, ms);
}
#endif

// Standby oder Aus: Antippen schaltet ein, wenn das geht; sonst zeigt es die Seite Maschine mit dem Grund
static void einschalten(nd_t *d, n_kern_t *k, int64_t ms)
{
    d->wach_bis = ms + ND_WACH_MS;
    d->nav = DW_SEITE_MASCHINE;
    if (verfuegbar(k, RP_A_EIN)) absicht(d, k, RP_A_EIN, nw_null(), ms);
    else hinweis(d, hinweis_fuer(k, RP_A_EIN), NO_TASTE, ms);
}

static void taste(nd_t *d, n_kern_t *k, uint16_t code, int64_t ms)
{
    if (!nd_taste_bekannt(code)) {
        d->z.unbekannt++;
        return;
    }
    d->z.tasten++;
    if (ms < d->wach_bis) d->wach_bis = ms + ND_WACH_MS;   // jede Berührung hält das Display wach
    switch (code) {
    case DW_TASTE_NAV_MASCHINE: d->nav = DW_SEITE_MASCHINE; break;
    case DW_TASTE_NAV_SOLL: d->nav = d->blatt; break;
    case DW_TASTE_NAV_INFO: d->nav = DW_SEITE_INFO; break;
    case DW_TASTE_KARTE_KAFFEE:
    case DW_TASTE_BLATT_KAFFEE: d->nav = d->blatt = DW_SEITE_SOLL_KAFFEE; break;
    case DW_TASTE_KARTE_DAMPF:
    case DW_TASTE_BLATT_DAMPF: d->nav = d->blatt = DW_SEITE_SOLL_DAMPF; break;
    case DW_TASTE_HAUPTTASTE: absicht(d, k, ruht(k) ? RP_A_EIN : RP_A_STANDBY, nw_null(), ms); break;
    case DW_TASTE_KAFFEE_MINUS: soll_taste(d, k, 0, -1, ms); break;
    case DW_TASTE_KAFFEE_PLUS: soll_taste(d, k, 0, +1, ms); break;
    case DW_TASTE_DAMPF_MINUS: soll_taste(d, k, 1, -1, ms); break;
    case DW_TASTE_DAMPF_PLUS: soll_taste(d, k, 1, +1, ms); break;
    case DW_TASTE_DAMPFKESSEL: schalten(d, k, RP_A_DAMPFKESSEL, RP_W_KESSEL_DAMPF_AN, ms); break;
    case DW_TASTE_SPERRE: absicht(d, k, RP_A_SPERRE, nw_bool(!k->sperre), ms); break;
    case DW_TASTE_WARTUNG_ERLEDIGT: wartung_erledigt(d, k, ms); break;
    case DW_TASTE_AUSSEHEN_A: aussehen_setzen(d, k, 'A', ms); break;
    case DW_TASTE_AUSSEHEN_B: aussehen_setzen(d, k, 'B', ms); break;
    case DW_TASTE_AUSSEHEN_C: aussehen_setzen(d, k, 'C', ms); break;
    case DW_TASTE_ZURUECK: d->ergebnis_bis = N_KEINE; break;
    case DW_TASTE_EINSCHALTEN: einschalten(d, k, ms); break;
#ifdef DW_SEITE_ZIEL
    case DW_TASTE_ZIEL: d->nav = DW_SEITE_ZIEL; break;
    case DW_TASTE_ZIEL_VON_MINUS: ziel_taste(d, k, 0, -1, ms); break;
    case DW_TASTE_ZIEL_VON_PLUS: ziel_taste(d, k, 0, +1, ms); break;
    case DW_TASTE_ZIEL_BIS_MINUS: ziel_taste(d, k, 1, -1, ms); break;
    case DW_TASTE_ZIEL_BIS_PLUS: ziel_taste(d, k, 1, +1, ms); break;
    case DW_TASTE_ZIEL_WARN_MINUS: ziel_taste(d, k, 2, -1, ms); break;
    case DW_TASTE_ZIEL_WARN_PLUS: ziel_taste(d, k, 2, +1, ms); break;
#endif
    default: break;
    }
}

// Upload und Abfrage melden denselben Druck Byte für Byte gleich: Ein Code zählt nur, wenn die Taste
// scharf ist (nach dem Rücksetzen wurde 0 gelesen) oder wenn es ein anderer Code ist.
static void taste_gemeldet(nd_t *d, n_kern_t *k, uint16_t code, int64_t ms)
{
    if (code == 0) {
        d->scharf = true;
        return;
    }
    if (!d->scharf && code == d->letzter_code) {
        d->z.doppelt++;
        if (ms - d->null_ms > 500) d->ruecksetzen = true;    // steht immer noch: Das Rücksetzen ging verloren
        return;
    }
    d->scharf = false;
    d->letzter_code = code;
    d->ruecksetzen = true;
    d->aktiv_ms = ms;
    if (d->schoner) {   // Die erste Berührung im Bildschirmschoner weckt nur
        d->schoner = false;
        d->z.geweckt++;
        return;
    }
    taste(d, k, code, ms);
}

// ------------------------------------------------------------------ Bezüge
// nr-ter Bezug ohne Gesten (0 = neuester), wie bezug.letzter; NULL, wenn das Protokoll ihn nicht zeigt
static const nl_bezug_t *bezug(const n_kern_t *k, int nr)
{
    if (k->wert[RP_W_BEZUG_LETZTER].art != NW_OBJEKT) return NULL;
    for (int i = 0, n = 0; i < k->l.b_n; i++) {
        const nl_bezug_t *b = nl_bezug_nr(&k->l, i);
        if (b->klasse == NLK_GESTE) continue;
        if (n++ == nr) return b;
    }
    return NULL;
}

// ------------------------------------------------------------------ Seite (Konzept §3.3, Rangfolge von oben)
static int seite_waehlen(nd_t *d, n_kern_t *k, const nd_lage_t *lage, int64_t ms)
{
    bool still = strcmp(k->verbindung, "still") == 0;
    if (!still) d->daten = true;
    // Bezug: Shot bei steigender Flanke, danach 6 s Ergebnis (nicht nach einer Geste)
    bool laeuft = wahr(&k->wert[RP_W_BEZUG_LAEUFT]);
    if (laeuft && !d->bezug_vorher) {
        d->ergebnis_bis = N_KEINE;
    } else if (!laeuft && d->bezug_vorher) {
        const nl_bezug_t *b = k->l.b_n ? nl_bezug_nr(&k->l, 0) : NULL;
        d->ergebnis_bis = b && b->klasse != NLK_GESTE ? ms + ND_ERGEBNIS_MS : N_KEINE;
    }
    d->bezug_vorher = laeuft;
    if (d->ergebnis_bis != N_KEINE && ms >= d->ergebnis_bis) d->ergebnis_bis = N_KEINE;

    // Kein Strom von der Maschine (Versorgungspin = 0): An der Brückenplatine sind dann auch die Pegelwandler zum DWIN
    // stromlos (pins.md, Punkt 3), die Seite kommt dort nicht an. Mit dem Strom kommt der volle Abgleich.
    if (!lage->versorgt) return DW_SEITE_AUS;
    // Stille Leitung mit Strom von der Maschine ist ein Kabel- oder Steuerungsproblem: „Keine Daten“ mit der Uhrzeit der
    // letzten Daten. In den ersten 3 s nach dem Start, solange noch nie Daten kamen, bleibt „Verbinden“ stehen.
    if (still) return !d->daten && ms - d->start_ms < ND_VERBINDEN_MS ? DW_SEITE_VERBINDEN : DW_SEITE_KEINE_DATEN;
    const char *z = nk_zustand_text(k);
    // Geht die Maschine in Standby, zeigt das Display gleich die Standby-Uhr (ein Wecken von vorher gilt nicht weiter)
    bool standby = ist(z, "standby") || ist(z, "eco");
    if (standby && !d->standby_vorher) d->wach_bis = ms;
    d->standby_vorher = standby;
    if (ist(z, "fehler")) return DW_SEITE_FEHLER;   // vor dem Ergebnis: ein Fehler geht immer vor
    if (laeuft) return DW_SEITE_SHOT;
    if (d->ergebnis_bis != N_KEINE) return DW_SEITE_ERGEBNIS;
    if (standby && ms >= d->wach_bis) return DW_SEITE_STANDBY;
    return d->nav;
}

// ------------------------------------------------------------------ Felder
static uint16_t pille_links(n_kern_t *k)
{
    const char *z = nk_zustand_text(k);
    const n_wert_t *ph = &k->wert[RP_W_BEREITSCHAFT_PHASE];
    bool gruppe = ph->art == NW_TEXT && ist(ph->t, "gruppe");
    if (ist(z, "aus")) return DW_PILLE_L_AUS;
    if (ist(z, "start")) return DW_PILLE_L_START;
    if (ist(z, "standby")) return DW_PILLE_L_STANDBY;
    if (ist(z, "eco")) return DW_PILLE_L_ECO;
    if (ist(z, "aufheizen")) return gruppe ? DW_PILLE_L_FAST : DW_PILLE_L_HEIZT;
    if (ist(z, "bereit")) return gruppe ? DW_PILLE_L_FAST : DW_PILLE_L_BEREIT;
    if (ist(z, "bezug")) return DW_PILLE_L_BEZUG;
    if (ist(z, "fehler")) return DW_PILLE_L_FEHLER;
    return DW_PILLE_L_UNBEKANNT;   // unbekannt, ohne Wert: „–“
}

// Rechte Hälfte der Zustandspille: Prognose „etwa N min“ beim Heizen, sonst leer im Ton der Pille
static uint16_t pille_rechts(n_kern_t *k, uint16_t links)
{
    switch (links) {
    case DW_PILLE_L_HEIZT:
    case DW_PILLE_L_FAST: {
        const n_wert_t *rest = &k->wert[RP_W_BEREITSCHAFT_REST_S];
        if (rest->art != NW_ZAHL) return DW_PILLE_R_LEER_HEIZT;
        long min = (long)ceil(rest->z / 60.0);
        if (min < 1) min = 1;
        if (min <= DW_PILLE_R_B0_BIS) return (uint16_t)(DW_PILLE_R_B0_AB + min - DW_PILLE_R_B0_VON);
        if (min <= 15) return DW_PILLE_R_MIN15;
        if (min <= 20) return DW_PILLE_R_MIN20;
        if (min <= 25) return DW_PILLE_R_MIN25;
        if (min <= 30) return DW_PILLE_R_MIN30;
        return DW_PILLE_R_UEBER30;
    }
    case DW_PILLE_L_BEREIT: return DW_PILLE_R_LEER_BEREIT;
    case DW_PILLE_L_BEZUG: return DW_PILLE_R_LEER_BEZUG;
    case DW_PILLE_L_FEHLER: return DW_PILLE_R_LEER_FEHLER;
    default: return DW_PILLE_R_LEER_GRAU;
    }
}

// Temperatur groß (Zahlenpaar), „–“ ohne Wert (offen, Hypothese, noch nichts empfangen) oder über 139 °C
static void temperatur(uint16_t *s, int vp_a, int vp_b, const n_kern_t *k, int w)
{
    long n = 0;
    bool g = ganz(&k->wert[w], &n);
    paar(s, vp_a, vp_b, PAAR(IST_A, LEER, IST_B), g, n);
}

// Zusatz neben „Kaffee“/„Dampf“: am Soll meldet die Maschine den Sollwert statt einer Messung, sonst die Flamme beim Heizen
static uint16_t zusatz(const n_kern_t *k, int am_soll, int heizt, uint16_t flamme)
{
    if (wahr(&k->wert[am_soll])) return DW_ZUSATZ_AM_SOLL;
    if (wahr(&k->wert[heizt])) return flamme;
    return DW_ZUSATZ_LEER;
}

// „Soll 93 °C“ auf der Karte: eine Zahl aus den Bereichen der Sollwert-Absichten, sonst „–“
static uint16_t soll_karte(const n_kern_t *k, int w)
{
    long n = 0;
    if (!ganz(&k->wert[w], &n)) return DW_SOLL_K_STRICH;
    if (n >= DW_SOLL_K_B0_VON && n <= DW_SOLL_K_B0_BIS) return (uint16_t)(DW_SOLL_K_B0_AB + n - DW_SOLL_K_B0_VON);
    if (n >= DW_SOLL_K_B1_VON && n <= DW_SOLL_K_B1_BIS) return (uint16_t)(DW_SOLL_K_B1_AB + n - DW_SOLL_K_B1_VON);
    return DW_SOLL_K_STRICH;
}

// Skala unter dem großen Sollwert (Aussehen B): dieselbe Zahl wie soll_a/soll_b, als Füllstand im Bereich
static uint16_t soll_skala(bool g, long n)
{
    if (!g) return DW_SOLL_SKALA_STRICH;
    if (n >= DW_SOLL_SKALA_B0_VON && n <= DW_SOLL_SKALA_B0_BIS)
        return (uint16_t)(DW_SOLL_SKALA_B0_AB + n - DW_SOLL_SKALA_B0_VON);
    if (n >= DW_SOLL_SKALA_B1_VON && n <= DW_SOLL_SKALA_B1_BIS)
        return (uint16_t)(DW_SOLL_SKALA_B1_AB + n - DW_SOLL_SKALA_B1_VON);
    return DW_SOLL_SKALA_STRICH;
}

// Zahl neben dem Shot-Glas (Aussehen B) auf der Höhe ihrer Sekunde, außerhalb von vonmin … bismax keine
static uint16_t ziel_marke(bool ziel, long n, long vonmin, long bismax)
{
    if (!ziel || n < vonmin || n > bismax) return DW_ZIEL_MARKE_LEER;
    return (uint16_t)(DW_ZIEL_MARKE_B0_AB + n - DW_ZIEL_MARKE_B0_VON);
}

// Balken unter der Temperatur: Ist im Verhältnis zum Soll (macht „74 von 93“ sichtbar, Konzept §4 A)
static uint16_t balken(const n_kern_t *k, int ist_w, int soll_w)
{
    const n_wert_t *i = &k->wert[ist_w], *s = &k->wert[soll_w];
    if (i->art != NW_ZAHL || s->art != NW_ZAHL || s->z <= 0) return 0;
    long b = lround(i->z / s->z * DW_BALKEN_KAFFEE_STUFEN);
    return (uint16_t)(b < 0 ? 0 : b > DW_BALKEN_KAFFEE_STUFEN ? DW_BALKEN_KAFFEE_STUFEN : b);
}

static uint16_t schalter(const n_wert_t *v)
{
    if (v->art != NW_BOOL) return DW_SCHALTER_UNBEKANNT;
    return v->b ? DW_SCHALTER_AN : DW_SCHALTER_AUS;
}

static uint16_t wartung(const n_kern_t *k)
{
    int i = wartung_faellig(k);
    if (i >= 0) return WARTUNG[i].icon;
    // Nicht gesetzte Intervalle: nicht „alles in Ordnung“ behaupten, sondern auf die App verweisen
    for (int j = 0; j < k->v.n_wartung; j++)
        if (isnan(nk_regel_zahl(k, k->v.wartung[j].regel, NAN))) return DW_WARTUNG_FESTLEGEN;
    const n_wert_t *g = &k->wert[RP_W_WARTUNG_FAELLIG];
    return g->art == NW_BOOL && !g->b ? DW_WARTUNG_OK : DW_WARTUNG_STRICH;
}

// Meldungszeilen auf Info: die ersten drei Meldungen in der Reihenfolge des Zustands (Störung, Warnung, Hinweis)
static uint16_t meldung_icon(const char *id, size_t n)
{
    static const struct {
        const char *id;
        uint16_t icon;
    } M[] = {{"fehler", DW_MELDUNG_FEHLER},
             {"stoerung", DW_MELDUNG_FEHLER},
             {"leck", DW_MELDUNG_LECK},
             {"diag_heiz_kaffee", DW_MELDUNG_DIAG_HEIZ_KAFFEE},
             {"diag_heiz_dampf", DW_MELDUNG_DIAG_HEIZ_DAMPF},
             {"diag_nullpunkt", DW_MELDUNG_DIAG_NULLPUNKT},
             {"diag_neustarts", DW_MELDUNG_DIAG_NEUSTARTS},
             {"diag_fehler", DW_MELDUNG_DIAG_FEHLER},
             {"bootschutz", DW_MELDUNG_BOOTSCHUTZ},
             {"uhr", DW_MELDUNG_UHR},
             {"wartung", DW_MELDUNG_WARTUNG},
             {"wartung_liter", DW_MELDUNG_WARTUNG_LITER},
             {"sperre", DW_MELDUNG_SPERRE}};
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++)
        if (strlen(M[i].id) == n && strncmp(M[i].id, id, n) == 0) return M[i].icon;
    return DW_MELDUNG_ANDERE;
}

static void meldungen(nd_t *d, n_kern_t *k, int64_t ms)
{
    if (ms - d->meldung_ms < ND_MELDUNGEN_MS) return;
    d->meldung_ms = ms;
    n_json_t j;
    nj_init(&j, 512);
    nk_meldungen_json(k, &j);
    uint16_t m[3] = {DW_MELDUNG_KEINE, DW_MELDUNG_LEER, DW_MELDUNG_LEER};
    int n = 0;
    static const char KEY[] = "\"id\":\"";
    for (const char *p = j.fehler ? NULL : j.p; p && n < 3 && (p = strstr(p, KEY)) != NULL;) {
        p += sizeof KEY - 1;
        const char *e = strchr(p, '"');
        if (!e) break;
        m[n++] = meldung_icon(p, (size_t)(e - p));
        p = e;
    }
    nj_frei(&j);
    memcpy(d->meldung, m, sizeof m);
}

// Fehlerseite: Titel und Handlung je Nummer. Nummernkreis der Ersatzplatine, wenn sie die Titel liefert, sonst der
// Fehlertabelle des Protokolls. Unbekannte Nummer: „Unbekannter Fehler“ mit der allgemeinen Handlung.
typedef struct {
    int nr;
    uint16_t index;
} nd_nummer_t;
static const nd_nummer_t TITEL_M[] = DW_FEHLER_TITEL_M_LISTE, TITEL_R[] = DW_FEHLER_TITEL_R_LISTE,
                         TUN_M[] = DW_FEHLER_TUN_M_LISTE, TUN_R[] = DW_FEHLER_TUN_R_LISTE;

static int nachschlagen(const nd_nummer_t *t, size_t n, long nr)
{
    for (size_t i = 0; i < n; i++)
        if (t[i].nr == nr) return t[i].index;
    return -1;
}

static void fehlerseite(const n_kern_t *k, uint16_t *s)
{
    long nr = 0;
    bool hat = ganz(&k->wert[RP_W_FEHLER_NUMMER], &nr) && nr > 0;
    int titel = -1, tun = -1;
    if (hat && k->fehler_titel) {
        titel = nachschlagen(TITEL_R, sizeof TITEL_R / sizeof TITEL_R[0], nr);
        tun = nachschlagen(TUN_R, sizeof TUN_R / sizeof TUN_R[0], nr);
    } else if (hat) {
        titel = nachschlagen(TITEL_M, sizeof TITEL_M / sizeof TITEL_M[0], nr);
        tun = nachschlagen(TUN_M, sizeof TUN_M / sizeof TUN_M[0], nr);
    }
    s[F(DW_VP_FEHLER_TITEL)] = titel >= 0 ? (uint16_t)titel : DW_FEHLER_TITEL_UNBEKANNT;
    s[F(DW_VP_FEHLER_TUN)] = tun >= 0 ? (uint16_t)tun : DW_FEHLER_TUN_ALLGEMEIN;
    paar(s, DW_VP_NUMMER_A, DW_VP_NUMMER_B, PAAR(NUMMER_A, CODE, NUMMER_B), hat, nr);
}

#ifdef DW_VP_SKALA
// Satz mit umschaltbarer Skala (T5): 40 Stellen für 0 bis 40 s oder 0 bis 60 s. stelle() sagt, wie viele Stellen links von
// Sekunde n liegen; Band, Füllung und Linien runden damit gleich.
static int stelle(long n, bool lang)
{
    return (int)(lang ? lround(n * DW_STELLEN_ZEITLEISTE / (double)DW_ZIEL_MARKE_B0_BIS) : n);
}

// Band, Füllung, Zahlen am Glas und Skala. Lang gilt, sobald das Ziel oder „zu lang ab“ (nicht gesetzt: NAN oder INFINITY)
// über 40 s liegt. dauer_s NAN: nichts gefüllt.
static void zielband(uint16_t *s, double dauer_s, bool ziel, double von, double bis, double warn)
{
    long n1 = ziel ? lround(von) : 0, n2 = ziel ? lround(bis) : 0;
    bool band = ziel && n2 > n1;   // nur wenn das Fenster nach dem Runden mindestens eine Sekunde breit ist
    bool lang = (band && n2 > DW_STELLEN_ZEITLEISTE) || (isfinite(warn) && lround(warn) > DW_STELLEN_ZEITLEISTE);
    int voll = isnan(dauer_s) || dauer_s < 0 ? 0 : stelle((long)floor(dauer_s), lang);
    int zv = band ? stelle(n1, lang) : 0, zb = band ? stelle(n2, lang) : 0;
    if (band && zb <= zv) zb = zv + 1;
    for (int i = 0; i < DW_STELLEN_ZEITLEISTE; i++) {
        int pos = i == 0 ? DW_ZEITLEISTE_POS_LINKS
                : i == DW_STELLEN_ZEITLEISTE - 1 ? DW_ZEITLEISTE_POS_RECHTS : DW_ZEITLEISTE_POS_MITTE;
        int z = DW_ZEITLEISTE_ZIEL_KEIN;
        if (i >= zv && i < zb) {
            if (zb - zv == 1) z = DW_ZEITLEISTE_ZIEL_EINZELN;
            else if (i == zv) z = DW_ZEITLEISTE_ZIEL_ANFANG;
            else if (i == zb - 1) z = DW_ZEITLEISTE_ZIEL_ENDE;
            else z = DW_ZEITLEISTE_ZIEL_MITTE;
        }
        s[F(DW_VP_ZEITLEISTE) + i] = (uint16_t)DW_ZEITLEISTE_WERT(pos, i < voll ? 1 : 0, z);
    }
    uint16_t ton = (uint16_t)((lang ? DW_ZIEL_MARKE_TON_LANG : DW_ZIEL_MARKE_TON_KURZ) * DW_ZIEL_MARKE_JE_TON);
    s[F(DW_VP_SKALA)] = lang ? DW_SKALA_LANG : DW_SKALA_KURZ;
    s[F(DW_VP_ZIEL_MARKE_VON)] = (uint16_t)(ton + ziel_marke(band, n1, DW_ZIEL_MARKE_B0_VON, DW_ZIEL_MARKE_B0_BIS - 1));
    s[F(DW_VP_ZIEL_MARKE_BIS)] = (uint16_t)(ton + ziel_marke(band, n2, DW_ZIEL_MARKE_B0_VON + 1, DW_ZIEL_MARKE_B0_BIS));
}
#else
// Shot: Zeitleiste 0 bis 40 s, eine Stelle je Sekunde, gefüllt bis zur vollen Sekunde, Zielfeld aus dem Zielfenster
static void zeitleiste(uint16_t *s, double dauer_s, bool ziel, double von, double bis)
{
    long voll = isnan(dauer_s) || dauer_s < 0 ? 0 : (long)floor(dauer_s);
    long zv = ziel ? lround(von) : -1, zb = ziel ? lround(bis) : -1;   // Zielfeld: Stellen zv … zb − 1
    for (int i = 0; i < DW_STELLEN_ZEITLEISTE; i++) {
        int pos = i == 0 ? DW_ZEITLEISTE_POS_LINKS
                : i == DW_STELLEN_ZEITLEISTE - 1 ? DW_ZEITLEISTE_POS_RECHTS : DW_ZEITLEISTE_POS_MITTE;
        int z = DW_ZEITLEISTE_ZIEL_KEIN;
        if (ziel && i >= zv && i < zb) {
            if (zb - zv == 1) z = DW_ZEITLEISTE_ZIEL_EINZELN;
            else if (i == zv) z = DW_ZEITLEISTE_ZIEL_ANFANG;
            else if (i == zb - 1) z = DW_ZEITLEISTE_ZIEL_ENDE;
            else z = DW_ZEITLEISTE_ZIEL_MITTE;
        }
        s[F(DW_VP_ZEITLEISTE) + i] = (uint16_t)DW_ZEITLEISTE_WERT(pos, i < voll ? 1 : 0, z);
    }
}
#endif

static uint16_t urteil(const nl_bezug_t *b, bool gross)
{
    if (!b || b->klasse != NLK_BEZUG) return gross ? DW_URTEIL_GROSS_LEER : DW_URTEIL_LEER;
    switch (b->bewertung) {
    case NLB_ZIEL: return gross ? DW_URTEIL_GROSS_IM_ZIEL : DW_URTEIL_IM_ZIEL;
    case NLB_KURZ: return gross ? DW_URTEIL_GROSS_ZU_KURZ : DW_URTEIL_ZU_KURZ;
#ifdef DW_URTEIL_ZU_LANG_ROT   // sobald die Icons da sind: ab „zu lang ab“ rot wie im Web und auf dem Display D
    case NLB_WARNUNG: return gross ? DW_URTEIL_GROSS_ZU_LANG_ROT : DW_URTEIL_ZU_LANG_ROT;
#else
    case NLB_WARNUNG:
#endif
    case NLB_LANG: return gross ? DW_URTEIL_GROSS_ZU_LANG : DW_URTEIL_ZU_LANG;
    default: return gross ? DW_URTEIL_GROSS_OHNE : DW_URTEIL_OHNE;
    }
}

static void shot(n_kern_t *k, int seite, uint16_t *s)
{
    long n = 0;
    bool g = ganz(&k->wert[RP_W_KESSEL_KAFFEE_IST], &n);
    paar(s, DW_VP_SHOT_TEMP_A, DW_VP_SHOT_TEMP_B, PAAR(SHOT_TEMP_A, LEER, SHOT_TEMP_B), g, n);
    // Ziel wie die Bewertung im Kern, mit dem Rezept vom Start des Bezugs (gilt auch noch auf dem Ergebnis)
    nl_ziel_t zf;
    bool ziel = nl_ziel(k, nl_rezept_jetzt(k, k->l.lauf_rezept), &zf);
    double von = zf.von, bis = zf.bis;
    s[F(DW_VP_ZIEL_INFO)] = ziel ? DW_ZIEL_INFO_LEER : DW_ZIEL_INFO_OHNE;
    const n_wert_t *t = &k->wert[RP_W_BEZUG_DAUER_S];
    const nl_bezug_t *b0 = bezug(k, 0);
    double dauer = NAN;
    if (seite == DW_SEITE_ERGEBNIS) {
        if (b0) dauer = b0->dauer_s;
    } else if (wahr(&k->wert[RP_W_BEZUG_LAEUFT]) && t->art == NW_ZAHL) {
        dauer = t->z;
    }
    // Groß: laufende Sekunden (abgerundet), auf dem Ergebnis die gerundete Dauer des Bezugs
    long sek = isnan(dauer) ? -1 : seite == DW_SEITE_ERGEBNIS ? lround(dauer) : (long)floor(dauer);
    paar(s, DW_VP_TIMER_A, DW_VP_TIMER_B, PAAR(TIMER_A, LEER, TIMER_B), sek >= 0, sek);
#ifdef DW_VP_SKALA
    zielband(s, dauer, ziel, von, bis, zf.warn);
#else
    zeitleiste(s, dauer, ziel, von, bis);
    // Zahlen des Zielfensters am Shot-Glas: Anfang an der Unterkante von Stelle zv, Ende an der Oberkante von zb − 1
    // (nur wenn das Band nach dem Runden mindestens eine Stelle breit ist)
    long zv = ziel ? lround(von) : 0, zb = ziel ? lround(bis) : 0;
    bool band = ziel && zb > zv;
    s[F(DW_VP_ZIEL_MARKE_VON)] = ziel_marke(band, zv, DW_ZIEL_MARKE_B0_VON, DW_ZIEL_MARKE_B0_BIS - 1);
    s[F(DW_VP_ZIEL_MARKE_BIS)] = ziel_marke(band, zb, DW_ZIEL_MARKE_B0_VON + 1, DW_ZIEL_MARKE_B0_BIS);
#endif
    // Letzter Shot (Seite Shot): der neueste fertige Bezug; Ergebnis: dessen Urteil groß
    paar(s, DW_VP_LETZTER_SHOT_A, DW_VP_LETZTER_SHOT_B, PAAR(LETZTER_SHOT_A, LEER, LETZTER_SHOT_B), b0 != NULL,
         b0 ? lround(b0->dauer_s) : 0);
    s[F(DW_VP_URTEIL)] = urteil(b0, false);
    s[F(DW_VP_URTEIL_GROSS)] = urteil(b0, true);
}

static uint16_t hinweis_taste(int h)
{
    switch (h) {
    case NH_BEDIENUNG: return DW_HAUPTTASTE_BEDIENUNG;
    case NH_MASCHINE_AUS: return DW_HAUPTTASTE_MASCHINE_AUS;
    case NH_WEG: return DW_HAUPTTASTE_WEG;
    case NH_LAEUFT: return DW_HAUPTTASTE_LAEUFT;
    case NH_GESCHEITERT: return DW_HAUPTTASTE_GESCHEITERT;
    default: return DW_HAUPTTASTE_GESPERRT;   // gesperrt, sicherer Modus, unbekannt
    }
}

static uint16_t hinweis_zeile(int h)
{
    switch (h) {
    case NH_BEDIENUNG: return DW_HINWEIS_BEDIENUNG;
    case NH_SICHER: return DW_HINWEIS_SICHER;
    case NH_MASCHINE_AUS: return DW_HINWEIS_MASCHINE_AUS;
    case NH_WEG: return DW_HINWEIS_WEG;
    case NH_LAEUFT: return DW_HINWEIS_LAEUFT;
    case NH_GESCHEITERT: return DW_HINWEIS_GESCHEITERT;
    case NH_UNBEKANNT: return DW_HINWEIS_UNBEKANNT;
    case NH_SPAETER: return DW_HINWEIS_SPAETER;
#ifdef DW_SEITE_ZIEL
    case NH_ZIEL_MIT: return DW_HINWEIS_ZIEL_MIT;
    case NH_ZIEL_GRENZE: return DW_HINWEIS_ZIEL_GRENZE;
    case NH_ZIEL_APP: return DW_HINWEIS_ZIEL_APP;
#endif
    default: return DW_HINWEIS_GESPERRT;
    }
}

// Haupttaste auf Maschine: Einschalten oder Standby, ausgegraut ohne Weg; während der eigenen Absicht
// „Schaltet ein …“/„Geht in Standby …“, nach einer abgelehnten Taste 4 s der Grund
static uint16_t haupttaste(const nd_t *d, n_kern_t *k, int64_t ms)
{
    if (ms < d->hinweis_bis && d->hinweis_ort == NO_TASTE) return hinweis_taste(d->hinweis);
    if (d->abs_offen[RP_A_EIN]) return DW_HAUPTTASTE_SCHALTET_EIN;
    if (d->abs_offen[RP_A_STANDBY]) return DW_HAUPTTASTE_GEHT_STANDBY;
    bool r = ruht(k);
    bool frei = verfuegbar(k, r ? RP_A_EIN : RP_A_STANDBY);
    return r ? (frei ? DW_HAUPTTASTE_EINSCHALTEN : DW_HAUPTTASTE_EINSCHALTEN_AUS)
             : (frei ? DW_HAUPTTASTE_STANDBY : DW_HAUPTTASTE_STANDBY_AUS);
}

// Hinweiszeile (Soll, Info): 4 s nach einer Taste der Grund, dann „Wird übernommen …“ solange eine eigene Absicht
// läuft, sonst auf Soll der Bereich des Blatts (im sicheren Modus der Grund, warum Sollwerte gesperrt sind)
static uint16_t hinweis_jetzt(const nd_t *d, const n_kern_t *k, int seite, int64_t ms)
{
    if (ms < d->hinweis_bis && d->hinweis_ort == NO_ZEILE) return hinweis_zeile(d->hinweis);
    for (int a = 0; a < RP_A_ANZAHL; a++)
        if (d->abs_offen[a] && ort_von(a) == NO_ZEILE) return DW_HINWEIS_AUSSTEHEND;
    if (seite == DW_SEITE_SOLL_KAFFEE || seite == DW_SEITE_SOLL_DAMPF) {
        if (k->bs_aktiv) return DW_HINWEIS_SICHER;
        return seite == DW_SEITE_SOLL_KAFFEE ? DW_HINWEIS_BEREICH_KAFFEE : DW_HINWEIS_BEREICH_DAMPF;
    }
#ifdef DW_SEITE_ZIEL
    nl_ziel_t zf;   // das aktive Rezept geht vor: die Seite sagt, dass ihre Werte gerade nicht gelten
    if (seite == DW_SEITE_ZIEL && nl_ziel(k, nl_rezept_jetzt(k, k->rz.aktiv), &zf) && zf.rezept) return DW_HINWEIS_ZIEL_REZEPT;
#endif
    return DW_HINWEIS_LEER;
}

// Großer Sollwert: Entwurf, sonst das Ziel der eigenen ausstehenden Absicht, sonst der bestätigte Wert
static void soll_gross(nd_t *d, n_kern_t *k, int i, uint16_t *s)
{
    int w = 0;
    long n = 0;
    bool g = true;
    if (d->ent[i].aktiv) n = d->ent[i].wert;
    else if (soll_offen(d, k, i, &w)) n = w;
    else g = ganz(&k->wert[SOLL_WERT[i]], &n);
    paar(s, DW_VP_SOLL_A, DW_VP_SOLL_B, PAAR(SOLL_A, LEER, SOLL_B), g, n);
    s[F(DW_VP_SOLL_SKALA)] = soll_skala(g, n);
}

static uint16_t aussehen_icon(n_kern_t *k)
{
    const char *a = nk_regel_text(k, "anzeige.aussehen", "A");
    if (ist(a, "B")) return DW_AUSSEHEN_B;
    if (ist(a, "C")) return DW_AUSSEHEN_C;
    return DW_AUSSEHEN_A;
}

static void felder(nd_t *d, n_kern_t *k, const nd_lage_t *lage, int seite, int64_t ms, uint16_t *s)
{
    long n = 0;
    bool g;
    // Statuszeile
    uhr(s, DW_VP_UHR_HH, DW_VP_UHR_MM, DW_UHR_HH_STRICH, DW_UHR_HH_B0_AB, DW_UHR_MM_STRICH, DW_UHR_MM_B0_AB,
        lage->zeit_gueltig, k->ms);
    s[F(DW_VP_VERBINDUNG)] = lage->wlan ? DW_VERBINDUNG_VERBUNDEN : DW_VERBINDUNG_GETRENNT;
    // Maschine
    uint16_t pl = pille_links(k);
    s[F(DW_VP_PILLE_L)] = pl;
    s[F(DW_VP_PILLE_R)] = pille_rechts(k, pl);
    temperatur(s, DW_VP_KAFFEE_IST_A, DW_VP_KAFFEE_IST_B, k, RP_W_KESSEL_KAFFEE_IST);
    temperatur(s, DW_VP_DAMPF_IST_A, DW_VP_DAMPF_IST_B, k, RP_W_KESSEL_DAMPF_IST);
    // Kaffee groß in Aussehen C: dieselbe Zahl, beim Heizen in Glut, sonst in Bernstein (Konzept §4 C)
    uint16_t ton = (pl == DW_PILLE_L_HEIZT || pl == DW_PILLE_L_FAST) ? DW_IST_TON_A_TON_GLUT
                                                                     : DW_IST_TON_A_TON_BERNSTEIN;
    s[F(DW_VP_KAFFEE_TON_A)] = (uint16_t)(ton * DW_IST_TON_A_JE_TON + s[F(DW_VP_KAFFEE_IST_A)]);
    s[F(DW_VP_KAFFEE_TON_B)] = (uint16_t)(ton * DW_IST_TON_B_JE_TON + s[F(DW_VP_KAFFEE_IST_B)]);
    s[F(DW_VP_KAFFEE_ZUSATZ)] = zusatz(k, RP_W_KESSEL_KAFFEE_AM_SOLL, RP_W_KESSEL_KAFFEE_HEIZT, DW_ZUSATZ_HEIZT_KAFFEE);
    s[F(DW_VP_DAMPF_ZUSATZ)] = zusatz(k, RP_W_KESSEL_DAMPF_AM_SOLL, RP_W_KESSEL_DAMPF_HEIZT, DW_ZUSATZ_HEIZT_DAMPF);
    s[F(DW_VP_KAFFEE_SOLL_K)] = soll_karte(k, RP_W_KESSEL_KAFFEE_SOLL);
    s[F(DW_VP_DAMPF_SOLL_K)] = soll_karte(k, RP_W_KESSEL_DAMPF_SOLL);
    s[F(DW_VP_KAFFEE_BALKEN)] = balken(k, RP_W_KESSEL_KAFFEE_IST, RP_W_KESSEL_KAFFEE_SOLL);
    s[F(DW_VP_DAMPF_BALKEN)] = balken(k, RP_W_KESSEL_DAMPF_IST, RP_W_KESSEL_DAMPF_SOLL);
    // „Heute 1 Bezug“ / „Heute 12 Bezüge“
    g = ganz(&k->wert[RP_W_BEZUG_HEUTE], &n);
    if (g && n == 1) {
        s[F(DW_VP_HEUTE_A)] = DW_HEUTE_A_LEER;
        s[F(DW_VP_HEUTE_B)] = DW_HEUTE_B_EINS;
    } else {
        paar(s, DW_VP_HEUTE_A, DW_VP_HEUTE_B, PAAR(HEUTE_A, LEER, HEUTE_B), g, n);
    }
    const nl_bezug_t *b0 = bezug(k, 0);
    paar(s, DW_VP_LETZTER_A, DW_VP_LETZTER_B, PAAR(LETZTER_A, LEER, LETZTER_B), b0 != NULL,
         b0 ? lround(b0->dauer_s) : 0);
    s[F(DW_VP_HAUPTTASTE)] = haupttaste(d, k, ms);
    // Soll
    soll_gross(d, k, seite == DW_SEITE_SOLL_DAMPF ? 1 : 0, s);
    s[F(DW_VP_HINWEIS)] = hinweis_jetzt(d, k, seite, ms);
    s[F(DW_VP_DAMPFKESSEL)] =
        verfuegbar(k, RP_A_DAMPFKESSEL) ? schalter(&k->wert[RP_W_KESSEL_DAMPF_AN]) : DW_SCHALTER_GESPERRT;
    // Info
    s[F(DW_VP_SPERRE)] = !verfuegbar(k, RP_A_SPERRE) ? DW_SCHALTER_GESPERRT : k->sperre ? DW_SCHALTER_AN : DW_SCHALTER_AUS;
    s[F(DW_VP_WARTUNG)] = wartung(k);
    s[F(DW_VP_ERLEDIGT)] = wartung_faellig(k) < 0                        ? DW_ERLEDIGT_LEER
                           : verfuegbar(k, RP_A_WARTUNG_ERLEDIGT) ? DW_ERLEDIGT_FREI
                                                                  : DW_ERLEDIGT_AUS;
    meldungen(d, k, ms);
    memcpy(&s[F(DW_VP_MELDUNG)], d->meldung, sizeof d->meldung);
    s[F(DW_VP_AUSSEHEN)] = aussehen_icon(k);
    // Shot und Ergebnis
    shot(k, seite, s);
#ifdef DW_SEITE_ZIEL
    static const int ZIEL_VP[NL_ZIEL_WERTE][2] = {{DW_VP_ZIEL_VON_A, DW_VP_ZIEL_VON_B},
                                                  {DW_VP_ZIEL_BIS_A, DW_VP_ZIEL_BIS_B},
                                                  {DW_VP_ZIEL_WARN_A, DW_VP_ZIEL_WARN_B}};
    double zw[NL_ZIEL_WERTE];
    ziel_lesen(d, k, zw);
    for (int i = 0; i < NL_ZIEL_WERTE; i++)
        paar(s, ZIEL_VP[i][0], ZIEL_VP[i][1], PAAR(ZIEL_ZAHL_A, LEER, ZIEL_ZAHL_B), !isnan(zw[i]), isnan(zw[i]) ? 0 : lround(zw[i]));
    // Info und Shot-Ziel zeigen im Glas dasselbe wie in den Zeilen darunter: die Einstellung bzw. den Entwurf, nicht das
    // Ziel des letzten Bezugs (ein Rezept kann ein eigenes haben)
    if (seite == DW_SEITE_INFO || seite == DW_SEITE_ZIEL)
        zielband(s, NAN, !isnan(zw[0]) && !isnan(zw[1]), zw[0], zw[1], zw[2]);
#endif
    // Fehler
    fehlerseite(k, s);
    // Standby: Uhr groß, beide Temperaturen (dieselben Felder wie auf Maschine), Antippen
    uhr(s, DW_VP_SB_HH, DW_VP_SB_MM, DW_SB_HH_STRICH, DW_SB_HH_B0_AB, DW_SB_MM_STRICH, DW_SB_MM_B0_AB,
        lage->zeit_gueltig, k->ms);
    s[F(DW_VP_SB_HINWEIS)] = verfuegbar(k, RP_A_EIN) ? DW_SB_HINWEIS_EINSCHALTEN : DW_SB_HINWEIS_WECKEN;
    // Keine Daten: Uhrzeit der letzten Daten von der Maschine
    uhr(s, DW_VP_KD_HH, DW_VP_KD_MM, DW_UHR_HH_STRICH, DW_UHR_HH_B0_AB, DW_UHR_MM_STRICH, DW_UHR_MM_B0_AB,
        lage->zeit_gueltig, k->letzter_rahmen_md_ms);
    // Verbinden: Fortschritt der ersten 3 s
    int64_t t = ms - d->start_ms;
    long f = t >= ND_VERBINDEN_MS ? DW_FORTSCHRITT_STUFEN : (long)(t * DW_FORTSCHRITT_STUFEN / ND_VERBINDEN_MS);
    s[F(DW_VP_FORTSCHRITT)] = (uint16_t)(f < 0 ? 0 : f);
}

// ------------------------------------------------------------------ Helligkeit
// „HH:MM“ → Minute des Tages, -1 = ungültig
static int minute(const char *s)
{
    int h, m;
    if (!s || sscanf(s, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) return -1;
    return h * 60 + m;
}

static bool nacht(n_kern_t *k, const nd_lage_t *lage)
{
    if (!lage->zeit_gueltig) return false;   // ohne gestellte Uhr gilt Tag
    int von = minute(nk_regel_text(k, "anzeige.nacht_von", "22:00"));
    int bis = minute(nk_regel_text(k, "anzeige.nacht_bis", "06:00"));
    if (von < 0 || bis < 0 || von == bis) return false;
    struct tm t;
    nz_lokal(k->ms, &t);
    int jetzt = t.tm_hour * 60 + t.tm_min;
    return von < bis ? jetzt >= von && jetzt < bis : jetzt >= von || jetzt < bis;
}

static int prozent(double v)
{
    return v < 0 ? 0 : v > 100 ? 100 : (int)lround(v);
}

// Nachts anzeige.helligkeit_nacht, sonst anzeige.helligkeit_tag. Bildschirmschoner nach anzeige.schoner_min ohne
// Bedienung, nicht auf der Fehlerseite: gedimmt auf die Nacht-Helligkeit. Ein Bezug zählt als Bedienung.
// Der Schoner gilt nur, wenn er wirklich dunkler macht; nur dann weckt die erste Berührung bloß.
static int helligkeit(nd_t *d, n_kern_t *k, const nd_lage_t *lage, int seite, int64_t ms)
{
    if (wahr(&k->wert[RP_W_BEZUG_LAEUFT])) d->aktiv_ms = ms;
    int tag = prozent(nk_regel_zahl(k, "anzeige.helligkeit_tag", 100));
    int gedimmt = prozent(nk_regel_zahl(k, "anzeige.helligkeit_nacht", 40));
    int h = nacht(k, lage) ? gedimmt : tag;
    int64_t schoner_ms = (int64_t)(nk_regel_zahl(k, "anzeige.schoner_min", 10) * 60000);
    if (!schoner_ms) schoner_ms = INT64_MAX;     // 0 = aus
    // Ersatzplatine im Standby oder mit Netzschalter aus: dunkel (Hintergrundlicht 0), außer auf der Fehlerseite. Eine
    // Berührung weckt für die Schonerzeit (Einschalten aus dem Standby bleibt bedienbar); die erste Berührung weckt nur.
    if (n_kern_ruhe_dunkel(k) && seite != DW_SEITE_FEHLER && ms - d->aktiv_ms >= schoner_ms) {
        d->schoner = true;
        return 0;
    }
    d->schoner = seite != DW_SEITE_FEHLER && ms - d->aktiv_ms >= schoner_ms && gedimmt < h;
    return d->schoner ? gedimmt : h;
}

// ------------------------------------------------------------------ Schritt
size_t nd_schritt(nd_t *d, n_kern_t *k, const nd_lage_t *lage, int64_t ms, uint8_t *aus, size_t max)
{
    if (max < ND_AUS_MAX) return 0;
    size_t n = 0;
    // DWIN still oder wieder da (nach einem Neustart steht es auf Seite 0 mit den Anfangswerten)
    bool antwortet = d->letzte_antwort_ms != N_KEINE && ms - d->letzte_antwort_ms < ND_STUMM_MS;
    if (!antwortet && !d->stumm && ms - d->start_ms >= ND_STUMM_MS) {
        d->stumm = true;
    } else if (antwortet && d->stumm) {
        d->stumm = false;
        d->abgleich = true;
    }
    for (int i = 0; i < d->ein_n; i++) {
        const nd_meldung_t *m = &d->ein[i];
        if (m->vp == DW_VP_TASTE) {
            taste_gemeldet(d, k, m->wert, ms);
        } else if (m->vp == DW_VP_SEITE_AKTUELL && d->ist_seite >= 0 && ms - d->seite_ms >= ND_SEITE_RUHE_MS) {
            if (m->wert == d->ist_seite) {
                if (d->seite_gemeldet < 0) d->seite_gemeldet = m->wert;
                else if (m->wert != d->seite_gemeldet) d->seite_glaubt = true;
            } else if (d->seite_glaubt) {
                d->abgleich = true;
                d->z.abweichungen++;
            }
        }
    }
    d->ein_n = 0;
    absichten_verfolgen(d, k, ms);
    entwuerfe(d, k, ms);
#ifdef DW_SEITE_ZIEL
    ziel_entwurf(d, k, ms);
#endif
    int seite = seite_waehlen(d, k, lage, ms);
    int hell = helligkeit(d, k, lage, seite, ms);
    uint16_t soll[ND_WORTE];
    felder(d, k, lage, seite, ms, soll);

    // 1. Taste auf 0 setzen und gleich wieder lesen: liest N die 0, ist die Taste wieder scharf
    if (d->ruecksetzen) {
        const uint16_t null = 0;
        n += schreiben(aus + n, DW_VP_TASTE, &null, 1);
        n += lesen(aus + n, DW_VP_TASTE, 1);
        d->ruecksetzen = false;
        d->null_ms = ms;
        d->poll_ms = ms;
    }
    // 2. Felder vor der Seite, damit die neue Seite gleich mit den richtigen Werten erscheint
    if (d->abgleich || !d->bekannt || ms - d->abgleich_ms >= ND_ABGLEICH_MS) {
        // Nur ein ausgelöster Abgleich (Start, DWIN wieder da, Seite weicht ab) schreibt auch die Seite neu. Der
        // regelmäßige alle 5 s nicht: Ein Wechsel auf dieselbe Seite zeichnet sie womöglich neu (Flackern), und eine
        // falsche Seite (DWIN neu gestartet) findet die Abfrage von 0x0014 jede Sekunde. Die Helligkeit kommt jedes
        // Mal mit: Sie flackert nicht, und ein unbemerkter Neustart des DWIN stünde sonst auf dessen Grundwert.
        if (d->abgleich || !d->bekannt) d->ist_seite = -1;
        d->ist_hell = -1;
        n += schreiben(aus + n, ND_VP_AB, soll, ND_WORTE);
        memcpy(d->ist, soll, sizeof soll);
        d->bekannt = true;
        d->abgleich = false;
        d->abgleich_ms = ms;
        d->z.abgleiche++;
    } else {
        int von = -1, bis = -1;
        for (int i = 0; i < ND_WORTE; i++) {
            if (soll[i] == d->ist[i]) continue;
            if (von < 0) von = i;
            bis = i;
        }
        if (von >= 0) {
            n += schreiben(aus + n, (uint16_t)(ND_VP_AB + von), &soll[von], bis - von + 1);
            memcpy(&d->ist[von], &soll[von], sizeof soll[0] * (size_t)(bis - von + 1));
        }
    }
    // 3. Seite (VP 0x0084: 5A 01 00 <seite>) im Seitensatz des Aussehens. ist_seite merkt die Seite mit Versatz, so wie
    // das DWIN sie in 0x0014 meldet; ein anderes Aussehen schreibt damit sofort die Seite des neuen Satzes.
    seite += nd_aussehen_versatz(nk_regel_text(k, "anzeige.aussehen", "A"), ND_AUSSEHEN_DA);
    if (seite != d->ist_seite) {
        const uint16_t w[2] = {0x5A01, (uint16_t)seite};
        n += schreiben(aus + n, DW_VP_SEITE_WECHSELN, w, 2);
        d->ist_seite = seite;
        d->seite_ms = ms;
    }
    // 3b. Helligkeit
    if (hell != d->ist_hell) {
        n += helligkeit_schreiben(aus + n, hell);
        d->ist_hell = hell;
    }
    // 4. Abfragen
    if (ms - d->poll_ms >= ND_POLL_MS) {
        n += lesen(aus + n, DW_VP_TASTE, 1);
        d->poll_ms = ms;
    }
    if (ms - d->seite_poll_ms >= ND_SEITE_POLL_MS) {
        n += lesen(aus + n, DW_VP_SEITE_AKTUELL, 1);
        d->seite_poll_ms = ms;
    }
    return n;
}
