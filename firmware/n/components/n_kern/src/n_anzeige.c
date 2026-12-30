// Seiten des ESP am Display der Originalplatine: der Automat. Beschreibung in n_anzeige.h.
#include "n_anzeige.h"

#include <stdio.h>
#include <string.h>

#include "n_anzeige_auto.h"

const nanz_feld_t NANZ_FELD[] = {
#define NANZ_X(name, vp, worte, kod, bild, seiten) {#name, vp, worte, kod, bild, seiten},
    NANZ_FELDER(NANZ_X)
#undef NANZ_X
};
const size_t NANZ_FELD_N = sizeof NANZ_FELD / sizeof *NANZ_FELD;

static const struct {
    uint16_t vp;
    uint8_t worte;
} BLOCK[NANZ_BL_ANZAHL] = {[NANZ_BL_KAL] = {NANZ_VP_KAL, NANZ_KAL_WORTE},
                           [NANZ_BL_WLAN] = {NANZ_VP_WLAN, NANZ_WLAN_WORTE},
                           [NANZ_BL_ZUSTAND] = {NANZ_VP_ZUSTAND, NANZ_ZUSTAND_WORTE},
                           [NANZ_BL_MUEHLE] = {NANZ_VP_MUEHLE, NANZ_MUEHLE_WORTE},
                           [NANZ_BL_ANZEIGEN] = {NANZ_VP_ANZEIGEN, NANZ_ANZEIGEN_WORTE},
                          [NANZ_BL_QRWLAN] = {NANZ_VP_QRWLAN, NANZ_QRWLAN_WORTE},
                          [NANZ_BL_SCHLUESSEL] = {NANZ_VP_SCHLUESSEL, NANZ_SCHLUESSEL_WORTE},
                          [NANZ_BL_INFO] = {NANZ_VP_INFO, NANZ_INFO_WORTE},
                          [NANZ_BL_WARTUNG] = {NANZ_VP_WARTUNG, NANZ_WARTUNG_WORTE},
                          [NANZ_BL_SPUELEN] = {NANZ_VP_SPUELEN, NANZ_SPUELEN_WORTE},
                          [NANZ_BL_SP_BILD] = {NANZ_VP_SP_BILD, NANZ_SP_BILD_WORTE},
                          [NANZ_BL_UHR] = {NANZ_VP_UHR, NANZ_UHR_WORTE},
                          [NANZ_BL_UHR2] = {NANZ_VP_UHR2, NANZ_UHR2_WORTE},
                          [NANZ_BL_WAAGE] = {NANZ_VP_WAAGE, 1},
                          [NANZ_BL_SHOTS + NSH_B_SCHALTER] = {NSH_VP_SCHALTER, 2},
                          [NANZ_BL_SHOTS + NSH_B_STERNE] = {NSH_VP_STERNE, 5},
                          [NANZ_BL_SHOTS + NSH_B_ZIEL] = {NSH_VP_ZIEL, NSH_WORTE_ZIEL},
                          [NANZ_BL_SHOTS + NSH_B_LEISTE] = {NSH_VP_LEISTE, NSH_WORTE_LEISTE},
                          [NANZ_BL_SHOTS + NSH_B_KNOEPFE] = {NSH_VP_KNOEPFE, NSH_WORTE_KNOEPFE},
                          [NANZ_BL_SHOTS + NSH_B_NEU] = {NSH_VP_NEU, NSH_WORTE_NEU},
                          [NANZ_BL_SHOTS + NSH_B_DOSIS_KNOPF] = {NSH_VP_DOSIS_KNOPF, NSH_WORTE_DOSIS_KNOPF},
                          [NANZ_BL_SHOTS + NSH_B_ENDE_WORT] = {NSH_VP_ENDE_WORT, NSH_WORTE_ENDE_WORT},
                          [NANZ_BL_SHOTS + NSH_B_GERAET] = {NSH_VP_GERAET, NSH_WORTE_NEU},
                          [NANZ_BL_SHOTS + NSH_B_WAAGE] = {NSH_VP_WAAGE, NSH_WORTE_WAAGE},
                          [NANZ_BL_SHOTS + NSH_B_BRAU_ZAHL] = {NSH_VP_BRAU_ZAHL, NSH_WORTE_BRAU},
                          [NANZ_BL_SHOTS + NSH_B_ENDE] = {NSH_VP_ENDE, NSH_WORTE_ENDE}};
_Static_assert(NANZ_BL_ANZAHL <= 64, "die Blöcke stehen als Bits in uint64_t");

// Die Zeichen von „Shots“ stehen nicht in der Tafel: Ihre Blöcke liegen lückenlos hintereinander
static uint16_t block_vp(uint8_t b)
{
    const int i = b - NANZ_BL_SHOTS;
    if (i >= NSH_B_GERAET_TEXT && i < NSH_B_WAAGE) return (uint16_t)NSH_G_VP(NSH_VP_GERAET_TEXT, i - NSH_B_GERAET_TEXT);
    if (i >= NSH_B_WAAGE_TEXT && i < NSH_B_ENDE) return (uint16_t)NSH_G_VP(NSH_VP_WAAGE_TEXT, i - NSH_B_WAAGE_TEXT);
    if (i >= NSH_B_WERTE && i < NSH_B_BRAU_ZAHL) return (uint16_t)NSH_G_VP(NSH_VP_WERTE, i - NSH_B_WERTE);
    if (i < 0 || i >= NSH_B_SCHALTER) return BLOCK[b].vp;
    return (uint16_t)(i < NSH_B_REZEPT ? NSH_G_VP(NSH_VP_LISTE, i)
                      : i < NSH_B_SHOT ? NSH_G_VP(NSH_VP_REZEPT, i - NSH_B_REZEPT) : NSH_G_VP(NSH_VP_SHOT, i - NSH_B_SHOT));
}

static uint8_t block_worte(uint8_t b)
{
    const int i = b - NANZ_BL_SHOTS;
    if (i >= NSH_B_GERAET_TEXT && i < NSH_B_WAAGE) return i == NSH_B_GERAET_TEXT ? 32 : 30;
    if (i >= NSH_B_WAAGE_TEXT && i < NSH_B_ENDE) return i == NSH_B_WAAGE_TEXT ? 32 : 30;
    if (i >= NSH_B_WERTE && i < NSH_B_BRAU_ZAHL) return i == NSH_B_WERTE ? 32 : 30;
    return i < 0 || i >= NSH_B_SCHALTER ? BLOCK[b].worte : i == NSH_B_LISTE || i == NSH_B_REZEPT || i == NSH_B_SHOT ? 32 : 30;
}

static bool kal_seite(uint8_t s) { return (s >= NANZ_S_KOPIERT && s <= NANZ_S_KAL_EIN1) || (s >= NANZ_S_KAL_AUS1 && s <= NANZ_S_KAL_LEER); }
static bool wlan_seite(uint8_t s) { return s == NANZ_S_WLAN || s == NANZ_S_EINRICHTEN || s == NANZ_S_KEIN_WLAN; }

static bool anzeigen_seite(uint8_t s)
{
    return s == NANZ_S_ANZEIGEN || s == NANZ_S_GROSS || s == NANZ_S_KLEIN || s == NANZ_S_REGION || s == NANZ_S_LED;
}

// Kodierung je Wort der Seiten 31–34 und 51, aus der Feldertabelle (Reihenfolge wie nanz_regel_t)
static uint16_t regel_wort(int r, uint16_t v)
{
    for (size_t i = 0; i < NANZ_FELD_N; i++) {
        if (NANZ_FELD[i].vp != NANZ_VP_ANZEIGEN + r) continue;
        if (NANZ_FELD[i].kodierung == NANZ_K_HALBE) return (uint16_t)(100 + v / 30);
        if (NANZ_FELD[i].kodierung == NANZ_K_FUENFTEL) return (uint16_t)(100 + (v + 2) / 5);
    }
    return v;                               // Schalter und Auswahl stehen so im Wort
}

static uint8_t block_von(const nanz_t *n, uint8_t seite)
{
    if (kal_seite(seite)) return n->ansicht ? NANZ_BL_KAL : NANZ_BL_KEINER;
    if (seite == NANZ_S_WLAN || seite == NANZ_S_EINRICHTEN) return NANZ_BL_WLAN;
    if (seite == NANZ_S_ZUSTAND) return NANZ_BL_ZUSTAND;
    if (anzeigen_seite(seite)) return NANZ_BL_ANZEIGEN;
    if (seite == NANZ_S_HAUPT || seite == NANZ_S_MENUE || seite == NANZ_S_MUEHLE || seite == NANZ_S_AUFHEIZEN) return NANZ_BL_MUEHLE;
    if (seite == NANZ_S_WARTUNG) return NANZ_BL_WARTUNG;
    if (seite == NANZ_S_BEZUG || seite == NANZ_S_SPUELEN) return NANZ_BL_SPUELEN;
    return NANZ_BL_KEINER;
}

// Alle Blöcke einer Seite als Bitmaske
#define UHR_BLOECKE (NANZ_BIT(NANZ_BL_UHR) | NANZ_BIT(NANZ_BL_UHR2))
#define SHOTS_BIT(b) NANZ_BIT(NANZ_BL_SHOTS + (b))
#define SHOTS_REIHE(b, n) (((UINT64_C(1) << (n)) - 1) << (NANZ_BL_SHOTS + (b)))
#define SHOTS_LISTE (SHOTS_REIHE(NSH_B_LISTE, NSH_BL_LISTE) | SHOTS_BIT(NSH_B_SCHALTER) | SHOTS_BIT(NSH_B_NEU))
#define SHOTS_WERTE SHOTS_REIHE(NSH_B_WERTE, NSH_BL_WERTE)
#define SHOTS_REZEPT (SHOTS_REIHE(NSH_B_REZEPT, NSH_BL_REZEPT) | SHOTS_BIT(NSH_B_KNOEPFE))
#define SHOTS_DOSIS (SHOTS_REIHE(NSH_B_SHOT, NSH_BL_SHOT) | SHOTS_BIT(NSH_B_DOSIS_KNOPF))    // in den Paketen von „Shot“
#define SHOTS_ENDE (SHOTS_BIT(NSH_B_ENDE) | SHOTS_BIT(NSH_B_ENDE_WORT))
#define SHOTS_GERAET (SHOTS_BIT(NSH_B_GERAET) | SHOTS_REIHE(NSH_B_GERAET_TEXT, NSH_BL_GERAET))
#define SHOTS_WAAGE (SHOTS_BIT(NSH_B_WAAGE) | SHOTS_REIHE(NSH_B_WAAGE_TEXT, NSH_BL_WAAGE))
// Was eine Seite selbst zeigt. Das steht am Display, bevor der ESP sie verlangt
static uint64_t bloecke_von(const nanz_t *n, uint8_t seite)
{
    const uint8_t b = block_von(n, seite);
    // Über „Shots“ liegt der geführte Kaffee. Bild und Ziffern gehören immer dazu: Ohne ihn müssen sie leer sein
    const uint64_t liste = (n->sh.br_an ? SHOTS_REIHE(NSH_B_LISTE, NSH_BL_BRAU) : SHOTS_LISTE) | NANZ_BIT(NANZ_BL_SP_BILD) | SHOTS_BIT(NSH_B_BRAU_ZAHL);
    const uint64_t shots = seite == NSH_S_LISTE ? liste
                           : seite == NSH_S_REZEPT ? SHOTS_REZEPT : seite == NSH_S_DOSIS ? SHOTS_DOSIS
                           : seite == NSH_S_SHOT ? SHOTS_REIHE(NSH_B_SHOT, NSH_BL_SHOT) | SHOTS_BIT(NSH_B_STERNE)
                           : seite == NSH_S_BEZUG ? SHOTS_WAAGE : seite == NSH_S_ENDE ? SHOTS_ENDE
                           : seite == NSH_S_ZIEL ? SHOTS_WERTE : 0;
    return (b == NANZ_BL_KEINER ? 0 : NANZ_BIT(b)) | (seite == NANZ_S_HAUPT ? NANZ_BIT(NANZ_BL_WAAGE) : 0) |
           (seite == NANZ_S_ANZEIGEN ? NANZ_BIT(NANZ_BL_MUEHLE) | NANZ_BIT(NANZ_BL_WAAGE) | SHOTS_GERAET : 0) | shots |
           (seite == NANZ_S_MUEHLE ? NANZ_BIT(NANZ_BL_ANZEIGEN) : 0) |      // darin die Mahlempfehlung
           (seite == NANZ_S_UHR ? UHR_BLOECKE : 0) | (seite == NANZ_S_SPUELEN ? NANZ_BIT(NANZ_BL_SP_BILD) : 0) | nanz_info_bloecke(seite);
}

// Im Voraus, solange die Seite steht: für die Seiten, die das Display von dort selbst öffnet, und für die Taste „Shots“.
// Nie vor einem Seitenwechsel, sonst käme die verlangte Seite spät. 99: Rezept stellen. Aus dem Menü geöffnet, meldet
// der Kern dafür 4 (so steht es im Satz), nach dem Weg über „Ende des Bezugs“ 99.
// Den Bezug öffnet der Hebel, meist von der Hauptseite: Dort steht schon bereit, ob mit oder ohne Waage. Beim Rückspülen öffnet er ihn von 36.
// Von dort geht es nach jedem Zug über die Hauptseite zurück auf 36: Beide stehen vorher bereit, auf 36 bekommt die Hauptseite ihre Leiste wieder
static uint64_t bloecke_vorab(const nanz_t *n, uint8_t seite)
{
    if (seite == NANZ_S_HAUPT) return SHOTS_BIT(NSH_B_LEISTE) | SHOTS_BIT(NSH_B_ZIEL) | SHOTS_LISTE | SHOTS_WAAGE;
    if (seite == NANZ_S_MENUE) return NANZ_BIT(NANZ_BL_ANZEIGEN) | NANZ_BIT(NANZ_BL_WAAGE) | SHOTS_BIT(NSH_B_ZIEL) | SHOTS_ENDE | SHOTS_LISTE | SHOTS_WERTE | SHOTS_GERAET;
    if (seite == NANZ_S_INFO) return NANZ_BIT(NANZ_BL_ZUSTAND);
    if (seite == NANZ_S_SPUELEN || seite == NANZ_S_WARTUNG) return SHOTS_WAAGE | SHOTS_BIT(NSH_B_LEISTE);    // 35: nach „Zurück“ gleich wieder frei
    if (seite == NANZ_S_REGION) return UHR_BLOECKE;
    if (seite == NSH_S_ZIEL) return SHOTS_BIT(NSH_B_ZIEL) | SHOTS_ENDE;
    if (seite == NSH_S_REZEPT) return SHOTS_WERTE | SHOTS_DOSIS;    // „Bearbeiten“ öffnet 99, „Menge“ öffnet 59
    if (seite == NSH_S_ENDE) return SHOTS_WERTE;    // der Pfeil öffnet 99
    if (seite == NSH_S_DOSIS) return SHOTS_REZEPT;
    if (seite == NANZ_S_BEZUG) return SHOTS_BIT(NSH_B_ZIEL) | (nanz_w_nach_zug(n) ? NANZ_BIT(NANZ_BL_SP_BILD) | SHOTS_BIT(NSH_B_LEISTE) : 0);
    return 0;
}

// ------------------------------------------------------------------ Kodierung
static uint16_t zeichen(char c) { return c == '.' ? 11 : c == ':' ? 12 : (uint16_t)(1 + c - '0'); }

// NANZ_K_RECHTS: letztes Zeichen zuerst, je Zeichen die Zahl der Punkte rechts davon
static void rechts(const char *t, uint16_t *w, int max)
{
    int l = 0, punkte = 0;
    while (l < max && ((t[l] >= '0' && t[l] <= '9') || t[l] == '.')) l++;   // „0.2.0-dirty“ endet am Strich
    for (int i = 0; i < l; i++) {
        const char c = t[l - 1 - i];
        w[i] = (uint16_t)(zeichen(c) + 16 * punkte);
        if (c == '.') punkte++;
    }
}

static void soll_werte(const nanz_t *n, uint8_t b, uint16_t *w)
{
    const nanz_lage_t *l = &n->lage;
    char t[24];
    memset(w, 0, sizeof(uint16_t) * RR_ANZ_WORTE);
    if (nanz_info_soll(n, b, w)) return;
    if (b >= NANZ_BL_SHOTS + NSH_B_WAAGE && b < NANZ_BL_SHOTS + NSH_B_ENDE) {   // Bezug mit Waage: beim Rückspülen Kopien statt des Gewichts
        uint16_t tafel[RR_ANZ_WORTE] = {0};
        if (nanz_w_tafel(n, false, tafel)) {
            if (b == NANZ_BL_SHOTS + NSH_B_WAAGE) memcpy(w, tafel, sizeof tafel);
            return;
        }
    }
    if (b == NANZ_BL_SHOTS + NSH_B_LEISTE && nanz_w_tafel(n, true, w)) return;
    if (b == NANZ_BL_SP_BILD && (n->wunsch == NSH_S_LISTE || (n->seite == NSH_S_LISTE && n->wunsch != NANZ_S_SPUELEN))) {
        if (n->sh.br_an) memcpy(w, n->sh.br_bild, sizeof n->sh.br_bild);
        return;
    }
    if (b >= NANZ_BL_SHOTS) {
        nsh_werte(&n->sh, &l->shots, (nsh_block_t)(b - NANZ_BL_SHOTS), w);
        return;
    }
    if (b == NANZ_BL_KAL) {
        const nanz_zeit_t *z = n->entwurf.z[n->tag];
        w[NANZ_F_KAL_TAGTEXT - NANZ_VP_KAL] = (uint16_t)(10 * n->tag + 2);
        w[NANZ_F_KAL_TAG - NANZ_VP_KAL] = n->tag + 1;
        w[NANZ_F_KAL_FELD - NANZ_VP_KAL] = n->feld;
        for (int i = 0; i < 4; i++) {
            w[NANZ_F_KAL_ZEIT1 - NANZ_VP_KAL + i] = 100 + z[0].t[i];
            w[NANZ_F_KAL_ZEIT2 - NANZ_VP_KAL + i] = 100 + z[1].t[i];
        }
        w[NANZ_F_KAL_SCHALTER - NANZ_VP_KAL] = z[0].an;
        w[NANZ_F_KAL_SCHALTER - NANZ_VP_KAL + 1] = z[1].an;
    } else if (b == NANZ_BL_WLAN) {
        if (l->wlan) {
            snprintf(t, sizeof t, "%d.%d.%d.%d", l->ip[0], l->ip[1], l->ip[2], l->ip[3]);
            rechts(t, &w[NANZ_F_IP - NANZ_VP_WLAN], 15);
            w[NANZ_F_SIGNAL - NANZ_VP_WLAN] = l->balken > 4 ? 4 : l->balken;
        }
        if (l->hotspot)
            for (int i = 0; i < 4; i++) w[NANZ_F_KENNUNG - NANZ_VP_WLAN + i] = 1 + (l->kennung >> (12 - 4 * i) & 15);
    } else if (b == NANZ_BL_WARTUNG || b == NANZ_BL_SPUELEN || b == NANZ_BL_SP_BILD) {
        nanz_w_werte(n, b, w);
    } else if (b == NANZ_BL_UHR || b == NANZ_BL_UHR2) {
        uint16_t alle[38];
        nsh_uhr(alle, l->uhr.manuell, l->uhr.gueltig, l->uhr.feld);
        if (b == NANZ_BL_UHR) {
            memcpy(w, alle, NANZ_UHR_WORTE * sizeof *w);
        } else {
            memcpy(w, alle + NANZ_UHR_WORTE, 6 * sizeof *w);
            w[NANZ_VP_UHR_WAHL - NANZ_VP_UHR2] = l->uhr.manuell ? 2 : 1;
            w[NANZ_VP_UHR_WAHL - NANZ_VP_UHR2 + 1] = l->uhr.manuell;
        }
    } else if (b == NANZ_BL_ANZEIGEN) {
        for (int r = 0; r < NANZ_R_ANZAHL; r++) w[r + (r >= NANZ_R_EMPFEHLUNG)] = regel_wort(r, l->regel[r]);
        w[NANZ_VP_WAAGE - NANZ_VP_ANZEIGEN] = l->waage;      // liegt mitten im Block, gleicher Wert wie in NANZ_BL_WAAGE
    } else if (b == NANZ_BL_WAAGE) {
        w[0] = l->waage;
    } else if (b == NANZ_BL_MUEHLE) {
        w[0] = l->muehle;
        if (l->muehle) {
            w[NANZ_F_MUEHLE_EIN - NANZ_VP_MUEHLE] = l->muehle_einschalten;
            w[NANZ_F_MUEHLE_STANDBY - NANZ_VP_MUEHLE] = l->muehle_standby;
        }
        w[NANZ_F_MUEHLE_NACH - NANZ_VP_MUEHLE] = 100 + l->muehle_min;
        w[NANZ_F_DURCH - NANZ_VP_MUEHLE] = l->durch;
        uint16_t *uhr = &w[NANZ_F_DURCH_ZEIT - NANZ_VP_MUEHLE];
        if (l->durch == 4) {            // Restminuten beim Aufheizen, ändern sich selten
            uhr[0] = l->durch_s >= 10 ? zeichen((char)('0' + l->durch_s / 10 % 10)) : 0;
            uhr[1] = zeichen((char)('0' + l->durch_s % 10));
        } else if (l->durch == 2 && (n->seite == NANZ_S_HAUPT || n->wunsch == NANZ_S_HAUPT)) {
            snprintf(t, sizeof t, "%2u:%02u", (unsigned)(l->durch_s / 60 % 100), (unsigned)(l->durch_s % 60));
            for (int i = 0; i < 5; i++) uhr[i] = t[i] == ' ' ? 0 : zeichen(t[i]);
        } else if (l->durch == 2 && n->bekannt[b] && n->ist[b][NANZ_F_DURCH - NANZ_VP_MUEHLE] == 2) {
            // Die Restzeit ändert sich jede Sekunde: abseits der Hauptseite bleibt, was dort steht
            memcpy(uhr, &n->ist[b][NANZ_F_DURCH_ZEIT - NANZ_VP_MUEHLE], 5 * sizeof *w);
        }
    } else {
        if (l->fw_platine) {
            snprintf(t, sizeof t, "%d.%d", l->fw_platine >> 8, l->fw_platine & 255);
            rechts(t, &w[NANZ_F_FW_PLATINE - NANZ_VP_ZUSTAND], 8);
        }
        rechts(l->fw_esp, &w[NANZ_F_FW_ESP - NANZ_VP_ZUSTAND], 8);
        if (l->fehler > 0 && l->fehler < 32) {
            w[NANZ_F_FEHLER - NANZ_VP_ZUSTAND] = l->fehler;
            if (l->fehler_zeit) {
                snprintf(t, sizeof t, "%02d.%02d.%02d:%02d", l->tag % 100, l->monat % 100, l->stunde % 100, l->minute % 100);
                for (int i = 0; i < 11; i++) w[NANZ_F_FEHLER_ZEIT - NANZ_VP_ZUSTAND + i] = zeichen(t[i]);
            }
        }
        w[NANZ_F_UPDATE - NANZ_VP_ZUSTAND] = l->update;
    }
}

// ------------------------------------------------------------------ Seiten und Rahmen
void nanz_wuenschen(nanz_t *n, uint8_t seite)
{
    n->wunsch = seite;
    n->wunsch_raus = false;
    n->wunsch_ms = n->jetzt_ms;
}

// Rahmen aufgeben. Bis zur letzten möglichen Antwort darauf geht nichts Neues hinaus: Der Automat kann eine Antwort keinem Rahmen
// zuordnen, die Folge vergibt n_regel
static void rahmen_vergessen(nanz_t *n, int64_t mindestens_ms)
{
    if (!n->unterwegs) return;
    n->unterwegs = false;
    n->bekannt[n->u_block] = false;
    int64_t bis = n->jetzt_ms + n->u_ms - n->u_erst_ms + NANZ_NACHLAUF_MS;
    if (bis < n->u_ms + NANZ_ANTWORT_MS) bis = n->u_ms + NANZ_ANTWORT_MS;
    if (bis < n->jetzt_ms + mindestens_ms) bis = n->jetzt_ms + mindestens_ms;
    n->pause_bis = bis;
}

static void werte_unbekannt(nanz_t *n)      // Display oder Mainboard neu: Dort steht nichts mehr von uns
{
    rahmen_vergessen(n, 0);
    memset(n->bekannt, 0, sizeof n->bekannt);
    n->fremd = false;
    n->wunsch = 0;
    n->selbst = 0;
    n->sprache = false;
    n->sh.gueltig = false;
    nanz_w_ende(n);
}

static void schliessen(nanz_t *n) { n->ansicht = NANZ_A_ZU; }

// ------------------------------------------------------------------ Kalender
bool nanz_zeit_gleich(const nanz_zeit_t *a, const nanz_zeit_t *b)
{
    return a->an == b->an && memcmp(a->t, b->t, sizeof a->t) == 0 && a->abgesenkt == b->abgesenkt && a->bereit_um == b->bereit_um;
}

static uint8_t kal_soll(const nanz_t *n)
{
    static const uint8_t je_feld[4] = {NANZ_S_KAL_EIN1, NANZ_S_KAL_AUS1, NANZ_S_KAL_EIN2, NANZ_S_KAL_AUS2};
    const nanz_zeit_t *z = n->entwurf.z[n->tag];
    if (n->ansicht == NANZ_A_KOPIEREN) return NANZ_S_KOPIEREN;
    if (n->ansicht == NANZ_A_KOPIERT) return NANZ_S_KOPIERT;
    return z[0].an || z[1].an ? je_feld[n->feld / 2] : NANZ_S_KAL_LEER;
}

// Feld nach den Schaltern: Uhrzeit 1 an → Feld 0, sonst Uhrzeit 2 an → Feld 4, sonst unverändert. Bleibt der Tag derselbe, behält
// Rocket ein Feld, dessen Uhrzeit an ist
static void feld_waehlen(nanz_t *n, bool behalten)
{
    const nanz_zeit_t *z = n->entwurf.z[n->tag];
    if (behalten && z[n->feld / 4].an) return;
    if (z[0].an) n->feld = 0;
    else if (z[1].an) n->feld = 4;
}

static void kal_zeigen(nanz_t *n)
{
    const uint8_t s = kal_soll(n), dort = n->wunsch && n->wunsch_raus ? n->wunsch : n->seite;
    if (s != dort) nanz_wuenschen(n, s);
    else if (!n->wunsch_raus) n->wunsch = 0;
}

static void kal_oeffnen(nanz_t *n)          // immer mit Montag
{
    n->a.woche_lesen(n->a.ctx, &n->basis);
    n->entwurf = n->basis;
    n->ansicht = NANZ_A_TAG;
    n->tag = n->feld = 0;
    n->taste_ms = n->abgleich_ms = n->jetzt_ms;
    feld_waehlen(n, false);
}

// Stand des Webinterface übernehmen, wo am Display nichts geändert ist. Beide am selben Fenster: Wer zuletzt speichert, gilt
static void kal_abgleichen(nanz_t *n)
{
    nanz_woche_t neu;
    n->a.woche_lesen(n->a.ctx, &neu);
    for (int d = 0; d < 7; d++)
        for (int s = 0; s < 2; s++)
            if (nanz_zeit_gleich(&n->entwurf.z[d][s], &n->basis.z[d][s])) n->entwurf.z[d][s] = neu.z[d][s];
    n->basis = neu;
    n->abgleich_ms = n->jetzt_ms;
}

static void kal_speichern(nanz_t *n)
{
    bool geaendert = false;
    kal_abgleichen(n);
    for (int d = 0; d < 7; d++)
        for (int s = 0; s < 2; s++) geaendert |= !nanz_zeit_gleich(&n->entwurf.z[d][s], &n->basis.z[d][s]);
    if (!geaendert || n->a.woche_schreiben(n->a.ctx, &n->entwurf)) {
        schliessen(n);
        nanz_wuenschen(n, NANZ_S_MENUE);
        return;
    }
    // Nicht gespeichert: Das Display zeigt wieder, was wirklich gilt, und bleibt stehen. Der nächste Pfeil zurück führt ins Menü
    n->entwurf = n->basis;
    feld_waehlen(n, true);
    kal_zeigen(n);
}

static void kal_taste(nanz_t *n, uint8_t seite, uint16_t code)
{
    if (n->ansicht == NANZ_A_ZU) {
        // Ohne Entwurf auf einer Kalenderseite (Meldung verloren): von vorn. Auf dem Weg ins Menü zählt sie nicht mehr
        if (n->wunsch) return;
        kal_oeffnen(n);
        kal_zeigen(n);
        return;
    }
    n->taste_ms = n->jetzt_ms;
    const bool tagesseite = seite != NANZ_S_KOPIEREN && seite != NANZ_S_KOPIERT;
    if (n->ansicht == NANZ_A_KOPIEREN && seite == NANZ_S_KOPIEREN) {
        if (code == NANZ_T_UEBERNEHMEN) {
            for (int d = 0; d < 7; d++)
                if (d != n->tag) memcpy(n->entwurf.z[d], n->entwurf.z[n->tag], sizeof n->entwurf.z[d]);
            n->ansicht = NANZ_A_KOPIERT;
            n->kopiert_ms = n->jetzt_ms;
            n->feld = 0;                    // Feld wieder zu
        } else if (code == NANZ_T_ZURUECK) {
            n->ansicht = NANZ_A_TAG;
        }
    } else if (n->ansicht == NANZ_A_TAG && tagesseite) {
        nanz_zeit_t *z = n->entwurf.z[n->tag];
        const bool an = z[n->feld / 4].an;
        if (code == NANZ_T_TAG) {
            n->tag = (uint8_t)((n->tag + 1) % 7);
            feld_waehlen(n, false);
        } else if (code == NANZ_T_UHRZEIT1 || code == NANZ_T_UHRZEIT2) {
            const uint8_t u = (uint8_t)(code - NANZ_T_UHRZEIT1);
            z[u].an = !z[u].an;
            if (z[u].an) n->feld = (uint8_t)(4 * u);
            else feld_waehlen(n, true);
        } else if (code >= NANZ_T_FELD && code < NANZ_T_FELD + 8) {
            const uint8_t f = (uint8_t)(code - NANZ_T_FELD);
            if (z[f / 4].an) n->feld = f;   // eine ausgeschaltete Uhrzeit hat kein Feld: Seite 21 hat keine Feldtasten
        } else if ((code == NANZ_T_PLUS || code == NANZ_T_MINUS) && an) {
            uint8_t *t = &z[n->feld / 4].t[n->feld % 4];
            const int max = n->feld % 2 ? 60 : 24;
            *t = (uint8_t)((*t + (code == NANZ_T_PLUS ? 1 : max - 1)) % max);
        } else if (code == NANZ_T_KOPIEREN && (z[0].an || z[1].an)) {   // Seite 21 hat die Taste nicht
            n->ansicht = NANZ_A_KOPIEREN;
        } else if (code == NANZ_T_ZURUECK) {
            kal_speichern(n);
            return;
        }
    }
    kal_zeigen(n);
}

// ------------------------------------------------------------------ Meldungen des Mainboards
static uint8_t wlan_ziel(const nanz_t *n)
{
    if (nanz_info_wlan_vorrang(n)) return NANZ_S_EINRICHTEN;
    return n->lage.wlan ? NANZ_S_WLAN : n->lage.hotspot ? NANZ_S_EINRICHTEN : NANZ_S_KEIN_WLAN;
}

static void seite_gemeldet(nanz_t *n, uint8_t s)
{
    const uint8_t vorher = n->seite;
    const bool neu = s != vorher;
    n->seite = s;
    // Von der Hauptseite ins Menü (4) oder zu einem Kessel (5 bis 7) kommt nur, wer tippt. Alle anderen Wechsel gibt es auch von allein
    if (neu && vorher == NANZ_S_HAUPT && n->wunsch != s && s >= NANZ_S_MENUE && s <= NANZ_S_MENUE + 3 && n->a.beruehrt) n->a.beruehrt(n->a.ctx);
    if (n->wunsch == s) n->wunsch = 0;
    if (!neu) return;
    n->seit_ms = n->halten_ms = n->jetzt_ms;
    n->selbst = 0;
    // Die Sprachwahl führt ins Menü: von Seite 34 aus gehört man dorthin zurück
    const bool zurueck = n->sprache && vorher == NANZ_S_SPRACHE && s == NANZ_S_MENUE;
    n->sprache = vorher == NANZ_S_REGION && s == NANZ_S_SPRACHE;
    if (s != NANZ_S_MENUE && rr_anz_seite_esp(s)) {
        if (!kal_seite(s) && !kal_seite(n->wunsch)) schliessen(n);   // eine neuere Taste kann den Kalender schon geöffnet haben
        nanz_w_seite(n, s);
        return;
    }
    schliessen(n);                          // fremde Seite: Entwurf und Wunsch verfallen
    n->wunsch = 0;
    if (zurueck) nanz_wuenschen(n, NANZ_S_REGION);
    nanz_w_seite(n, s);
}

static void lage_holen(nanz_t *n);

// Seite 29: eine Regel ändern. Gerechnet wird vom gerade geholten Stand, geschrieben wird nur die eine Regel
static void muehle_taste(nanz_t *n, uint16_t code)
{
    // Ohne Steckdose gibt es nur die Zeit zum Durchwärmen
    if (!n->a.muehle_regel || (!n->lage.muehle && code != NANZ_T_MUEHLE_MINUS && code != NANZ_T_MUEHLE_PLUS)) return;
    const int min = n->lage.muehle_min, raster = NANZ_MUEHLE_SCHRITT;
    if (code == NANZ_T_MUEHLE_STANDBY) {
        n->a.muehle_regel(n->a.ctx, NANZ_M_STANDBY, !n->lage.muehle_standby);
    } else if (code == NANZ_T_MUEHLE_MINUS || code == NANZ_T_MUEHLE_PLUS) {
        // Aufs Raster: 7 wird 10 bzw. 5
        int neu = code == NANZ_T_MUEHLE_PLUS ? (min / raster + 1) * raster : min > 0 ? (min - 1) / raster * raster : 0;
        if (neu > NANZ_MUEHLE_MIN_MAX) neu = NANZ_MUEHLE_MIN_MAX;
        if (neu != min) n->a.muehle_regel(n->a.ctx, NANZ_M_DURCHWAERMEN, neu);
    } else {
        n->a.muehle_regel(n->a.ctx, NANZ_M_EINSCHALTEN, code == NANZ_T_MUEHLE_BEDARF ? 4 : code - NANZ_T_MUEHLE_EIN + 1);
    }
    lage_holen(n);
}

// ------------------------------------------------------------------ „Anzeigen“, Seiten 31–34 und 51
// Tasten 115–135: − und + einer Regel. Nacht in halben Stunden über Mitternacht; Helligkeit bis 20 % in Schritten von 5, darüber
// 10; letzte Zeit in Schritten von 5 s. Krumme Werte aus der App rasten zuerst aufs Raster
static const struct {
    uint8_t minus, plus, regel, seite, min;
} STUFEN[] = {
    {NANZ_T_NACHT_VON_MINUS, NANZ_T_NACHT_VON_PLUS, NANZ_R_NACHT_VON, NANZ_S_ANZEIGEN, 0},
    {NANZ_T_NACHT_BIS_MINUS, NANZ_T_NACHT_BIS_PLUS, NANZ_R_NACHT_BIS, NANZ_S_ANZEIGEN, 0},
    {NANZ_T_HELL_TAG_MINUS, NANZ_T_HELL_TAG_PLUS, NANZ_R_HELL_TAG, NANZ_S_GROSS, 5},
    {NANZ_T_HELL_NACHT_MINUS, NANZ_T_HELL_NACHT_PLUS, NANZ_R_HELL_NACHT, NANZ_S_GROSS, 5},
    {NANZ_T_HELL_STANDBY_MINUS, NANZ_T_HELL_STANDBY_PLUS, NANZ_R_HELL_STANDBY, NANZ_S_GROSS, 5},
    {NANZ_T_MINI_HALTEN_MINUS, NANZ_T_MINI_HALTEN_PLUS, NANZ_R_MINI_HALTEN, NANZ_S_KLEIN, 0},
    {NANZ_T_MINI_TAG_MINUS, NANZ_T_MINI_TAG_PLUS, NANZ_R_MINI_TAG, NANZ_S_KLEIN, 0},
    {NANZ_T_MINI_NACHT_MINUS, NANZ_T_MINI_NACHT_PLUS, NANZ_R_MINI_NACHT, NANZ_S_KLEIN, 0},
};
static const struct {
    uint8_t taste, regel, seite;
} SCHALTER[] = {
    {NANZ_T_MINI_AN, NANZ_R_MINI_AN, NANZ_S_KLEIN},           {NANZ_T_MINI_TIMER, NANZ_R_MINI_TIMER, NANZ_S_KLEIN},
    {NANZ_T_MINI_HEIZEN, NANZ_R_MINI_HEIZEN, NANZ_S_KLEIN},   {NANZ_T_MINI_PUMPE, NANZ_R_MINI_PUMPE, NANZ_S_KLEIN},
    {NANZ_T_MINI_BEREIT, NANZ_R_MINI_BEREIT, NANZ_S_KLEIN},   {NANZ_T_LED_AN, NANZ_R_LED_AN, NANZ_S_LED},
    {NANZ_T_LED_AUFHEIZEN, NANZ_R_LED_AUFHEIZEN, NANZ_S_LED}, {NANZ_T_LED_FEHLER, NANZ_R_LED_FEHLER, NANZ_S_LED},
    {NSH_T_TASTE_AN, NANZ_R_SHOTS_TASTE, NANZ_S_GROSS},       {NSH_T_EMPFEHLUNG, NANZ_R_EMPFEHLUNG, NANZ_S_MUEHLE},
};

static int stufe(uint8_t regel, int v, bool plus, int min)
{
    if (regel == NANZ_R_NACHT_VON || regel == NANZ_R_NACHT_BIS)
        return (plus ? (v / 30 + 1) * 30 : (v + 24 * 60 - 1) / 30 * 30) % (24 * 60);
    const int max = regel == NANZ_R_MINI_HALTEN ? 60 : 100;
    const int s = regel == NANZ_R_MINI_HALTEN || v < 20 || (!plus && v == 20) ? 5 : 10;
    const int neu = plus ? (v / s + 1) * s : v > 0 ? (v - 1) / s * s : 0;
    return neu > max ? max : neu < min ? min : neu;
}

static void anzeigen_taste(nanz_t *n, uint8_t seite, uint16_t code)
{
    int regel = -1, neu = 0;
    for (size_t i = 0; i < sizeof STUFEN / sizeof *STUFEN; i++)
        if (STUFEN[i].seite == seite && (code == STUFEN[i].minus || code == STUFEN[i].plus)) {
            regel = STUFEN[i].regel;
            neu = stufe(STUFEN[i].regel, n->lage.regel[regel], code == STUFEN[i].plus, STUFEN[i].min);
        }
    for (size_t i = 0; i < sizeof SCHALTER / sizeof *SCHALTER; i++)
        if (SCHALTER[i].seite == seite && code == SCHALTER[i].taste) {
            regel = SCHALTER[i].regel;
            neu = !n->lage.regel[regel];
        }
    if (seite == NANZ_S_LED && code >= NANZ_T_LED_STANDBY && code < NANZ_T_LED_STANDBY + 3) {
        regel = NANZ_R_LED_STANDBY;
        neu = code - NANZ_T_LED_STANDBY + 1;
    }
    if (seite == NANZ_S_REGION && (code == NANZ_T_EINHEIT_C || code == NANZ_T_EINHEIT_F)) {
        regel = NANZ_R_TEMPERATUR;
        neu = code - NANZ_T_EINHEIT_C + 1;
    }
    if (regel < 0 || neu == n->lage.regel[regel]) return;
    n->a.regel(n->a.ctx, (nanz_regel_t)regel, neu);
    lage_holen(n);                          // auch für die nächste Taste desselben Takts
}

// „Uhrzeit“ (57): Quelle wählen, von Hand je Feld − und +
static void uhr_taste(nanz_t *n, uint16_t code)
{
    if (!n->a.uhr_quelle || !n->a.uhr_aendern) return;
    if (code < NANZ_T_UHR_STELLEN) n->a.uhr_quelle(n->a.ctx, code != NANZ_T_UHR_QUELLE);
    else if (n->lage.uhr.manuell) n->a.uhr_aendern(n->a.ctx, (code - NANZ_T_UHR_STELLEN) / 2, (code - NANZ_T_UHR_STELLEN) % 2 ? 1 : -1);
    lage_holen(n);
}

static struct nsh_umgebung shots_umgebung(const nanz_t *n)
{
    return (struct nsh_umgebung){&n->a.shots, &n->lage.shots, n->jetzt_ms, n->seite};
}

// Tasten von „Shots“, „Rezept“ und „Ende des Bezugs“ (n_shots.c)
static bool shots_taste(nanz_t *n, uint16_t code)
{
    struct nsh_umgebung u = shots_umgebung(n);
    bool erledigt;
    const uint8_t ziel = nsh_taste(&n->sh, &u, code, &erledigt);
    if (!erledigt) return false;
    schliessen(n);
    lage_holen(n);                          // neues Ziel, neuer Stand des Anwendens
    u = shots_umgebung(n);
    nsh_takt(&n->sh, &u);
    if (ziel && ziel != n->seite) nanz_wuenschen(n, ziel);
    return true;
}

// Geführter Kaffee: Er gehört zu Seite 26. Wer sie verlässt (Pfeil, Hebel, Fehler), beendet ihn
static void brauen_takt(nanz_t *n)
{
    if (!n->sh.br_an) return;
    const bool da = n->seite == NSH_S_LISTE || n->wunsch == NSH_S_LISTE;
    if (!da && n->lage.shots.brauen.stand && n->a.brauen) {
        n->a.brauen(n->a.ctx, NANZ_BR_ABBRUCH);
        lage_holen(n);
    }
    nsh_brauen(&n->sh, &n->lage.shots, da);
}

static bool brauen_taste(nanz_t *n, uint8_t seite, uint16_t code)
{
    brauen_takt(n);
    if (seite == NSH_S_LISTE && n->sh.br_an) {             // darunter liegen die Tasten von „Shots“
        const nanz_brauen_t tat = code == NSH_T_NEU ? NANZ_BR_WEITER : code == NSH_T_ZURUECK_BLATT ? NANZ_BR_MINUS : code == NSH_T_WEITER_BLATT ? NANZ_BR_PLUS : NANZ_BR_START;
        if (tat != NANZ_BR_START && n->lage.shots.brauen.frei && n->a.brauen) {
            n->a.brauen(n->a.ctx, tat);
            lage_holen(n);
        }
        return true;
    }
    if (code != NSH_T_START) return false;
    if (seite != NANZ_S_HAUPT || n->sh.br_an) return true;  // ein zweiter Tipp, bevor die Seite kommt
    schliessen(n);
    if (n->lage.shots.gesenkt) return true;                 // „Aufwärmen“: Geweckt wird nach jeder Taste (beruehrt)
    if (n->lage.shots.brauen.start && n->a.brauen) {
        n->a.brauen(n->a.ctx, NANZ_BR_START);
        lage_holen(n);
    }
    if (n->lage.shots.brauen.stand) {
        nsh_brauen(&n->sh, &n->lage.shots, true);
        nanz_wuenschen(n, NSH_S_LISTE);
    } else if (n->jetzt_ms - n->start_ms > NANZ_START_NACH_MS && n->a.aus) n->a.aus(n->a.ctx);   // ohne „Start“ liegt hier „Ein/Aus“
    return true;
}

static void taste(nanz_t *n, uint8_t seite, uint16_t code)
{
    if (code == RR_TASTE_EINHEIT) {
        if (n->a.einheit_wechseln) n->a.einheit_wechseln(n->a.ctx);
    } else if (brauen_taste(n, seite, code)) {
        return;
    } else if (nanz_info_taste(n, seite, code)) {
        schliessen(n);
    } else if (shots_taste(n, code)) {
        return;
    } else if ((code >= NANZ_T_WARTUNG && code <= NANZ_T_W_ZURUECK) || code == NANZ_T_SP_START) {
        schliessen(n);
        nanz_w_taste(n, seite, code);
    } else if (code == NANZ_T_WLAN || code == NANZ_T_ZUSTAND) {
        const uint8_t ziel = code == NANZ_T_WLAN ? wlan_ziel(n) : NANZ_S_INFO;   // „Zustand“ öffnet das Display selbst
        schliessen(n);
        if (ziel != seite) nanz_wuenschen(n, ziel);
    } else if (code == NANZ_T_MUEHLE) {
        if ((seite == NANZ_S_HAUPT || seite == NANZ_S_MUEHLE || seite == NANZ_S_ANZEIGEN) && n->lage.muehle && n->a.muehle_schalten) {
            n->a.muehle_schalten(n->a.ctx);
            lage_holen(n);                  // gleich der Wunsch am Display
        }
    } else if (code == NANZ_T_WAAGE) {
        if ((seite == NANZ_S_HAUPT || seite == NANZ_S_ANZEIGEN) && n->lage.waage && n->a.waage_schalten) {
            n->a.waage_schalten(n->a.ctx);
            lage_holen(n);
        }
    } else if (code == NANZ_T_MENUE) {
        if (seite >= NANZ_S_WLAN && seite <= NANZ_S_AUFHEIZEN && seite != NSH_S_LISTE) nanz_wuenschen(n, NANZ_S_MENUE);
    } else if ((anzeigen_seite(seite) || seite == NANZ_S_MUEHLE) && code >= NANZ_T_NACHT_VON_MINUS) {
        anzeigen_taste(n, seite, code);
    } else if ((seite == NANZ_S_MENUE || seite == NANZ_S_HAUPT) && code == NANZ_T_MUEHLE_SEITE) {
        schliessen(n);
        nanz_wuenschen(n, NANZ_S_AUFHEIZEN);
    } else if ((seite == NANZ_S_MUEHLE || seite == NANZ_S_AUFHEIZEN) && code >= NANZ_T_MUEHLE_EIN && code <= NANZ_T_MUEHLE_BEDARF) {
        muehle_taste(n, code);
    } else if (seite == NANZ_S_UHR && code >= NANZ_T_UHR_QUELLE && code < NANZ_T_UHR_STELLEN + 10) {
        uhr_taste(n, code);
    } else if (seite == NANZ_S_MENUE && code == NANZ_T_KALENDER) {
        kal_oeffnen(n);
        kal_zeigen(n);
    } else if (seite == NANZ_S_MENUE && code == NANZ_T_SCHALTER) {
        if (n->lage.kalender) n->a.kalender_setzen(n->a.ctx, false);
        else nanz_wuenschen(n, NANZ_S_HINWEIS);
    } else if (seite == NANZ_S_HINWEIS && code == NANZ_T_HINWEIS_OK) {
        n->a.kalender_setzen(n->a.ctx, true);
        nanz_wuenschen(n, NANZ_S_MENUE);
    } else if (kal_seite(seite)) {
        kal_taste(n, seite, code);
    }
}

static void lage_holen(nanz_t *n)
{
    const bool da = n->lage.verbunden && n->lage.display;
    memset(&n->lage, 0, sizeof n->lage);
    n->a.lage(n->a.ctx, &n->lage);
    n->lage_ms = n->jetzt_ms;
    if (n->lage.shots.brauen.start || n->lage.shots.gesenkt) n->start_ms = n->jetzt_ms;
    // Auch ohne RR_ANZ_DA (verloren) steht nach einer Lücke nichts mehr fest
    if (da != (n->lage.verbunden && n->lage.display)) werte_unbekannt(n);
}

static void meldung(nanz_t *n, const rr_anzeige_t *m)
{
    switch (m->art) {
    case RR_ANZ_DA:
        werte_unbekannt(n);
        n->seite = 0;
        seite_gemeldet(n, m->seite);
        if (kal_seite(m->seite)) {          // ESP neu gestartet oder Verbindung kurz weg, das Display blieb stehen
            if (!n->ansicht) kal_oeffnen(n);
            kal_zeigen(n);
        }
        break;
    case RR_ANZ_WEG: werte_unbekannt(n); break;
    case RR_ANZ_SEITE: seite_gemeldet(n, m->seite); break;
    case RR_ANZ_TASTE:
        seite_gemeldet(n, m->seite);
        if (rr_anz_taste_esp(m->taste) || m->taste == RR_TASTE_EINHEIT) {
            lage_holen(n);                  // auch nach der vorigen Taste desselben Takts
            taste(n, m->seite, m->taste);
            if (n->a.beruehrt) n->a.beruehrt(n->a.ctx);
        }
        break;
    default: break;
    }
}

void nanz_empfang(nanz_t *n, uint8_t typ, const uint8_t *nutz, size_t len, int64_t ms)
{
    n->jetzt_ms = ms;
    if (typ == RR_ANZEIGE) {
        rr_anzeige_t m;
        if (!rr_unpack_anzeige(nutz, len, &m)) return;
        if (n->m_n == NANZ_MELDUNGEN) {     // die älteste verfällt: Die neueste sagt, welche Seite steht
            n->m_kopf = (n->m_kopf + 1) % NANZ_MELDUNGEN;
            n->m_n--;
        }
        n->meldung[(n->m_kopf + n->m_n++) % NANZ_MELDUNGEN] = m;
    } else if (typ == RR_ANTWORT) {
        rr_antwort_t a;
        if (!rr_unpack_antwort(nutz, len, &a) || a.auf_typ != RR_ANZ_SCHREIBEN || !n->unterwegs) return;
        const uint8_t b = n->u_block;
        const bool vorher = n->bekannt[b], einmal = n->u_versuche == 1;
        // „falscher Zustand“: Der Kern schreibt noch am vorigen Auftrag (rund 30 ms je 16 Worte) oder hat kein Display. Gleich noch einmal
        rahmen_vergessen(n, a.ergebnis == RR_OK || a.ergebnis == RR_FALSCHER_ZUSTAND ? 0 : NANZ_ABGELEHNT_MS);
        if (einmal && (a.ergebnis == RR_OK || a.ergebnis == RR_FALSCHER_ZUSTAND)) n->pause_bis = ms;   // keine weitere Antwort unterwegs
        if (a.ergebnis == RR_OK) {
            memcpy(&n->ist[b][n->u_von], n->u_wort, sizeof(uint16_t) * n->u_n);
            n->bekannt[b] = vorher || n->u_n == block_worte(b);
        } else {
            n->bekannt[b] = vorher && einmal;   // nichts davon steht am Display. Nach einer Wiederholung kann der erste angekommen sein
            n->fremd = a.ergebnis == RR_UNBEKANNT;
        }
    }
}

// ------------------------------------------------------------------ Senden
// Erstes bis letztes abweichendes Wort. 0 = alles steht schon da
static uint8_t abweichung(const nanz_t *n, uint8_t b, uint16_t *w, uint8_t *von)
{
    soll_werte(n, b, w);
    uint8_t a = 0, e = block_worte(b);
    // Nichts zu zeigen (keine Mühle, Durchwärmen unbekannt): Die Hauptseite bleibt unbeschrieben, nach dem Start steht dort 0.
    // Menü und „Aufheizen“ brauchen die Minuten trotzdem
    if (b == NANZ_BL_MUEHLE && !n->bekannt[b] && !w[0] && !w[NANZ_F_DURCH - NANZ_VP_MUEHLE] && !n->lage.muehle_min &&
        n->seite != NANZ_S_MENUE && n->wunsch != NANZ_S_MENUE && n->seite != NANZ_S_AUFHEIZEN && n->wunsch != NANZ_S_AUFHEIZEN)
        return 0;
    if (b == NANZ_BL_WAAGE && !n->bekannt[b] && !w[0]) return 0;
    // Kann die Hauptplatine kein Vorbrühen, schreibt erst die Seite selbst ihre „–“. Im Menü steht nach dem Start ohnehin 0
    // „Shots“: Nach jedem Start gehen auch die Nullen hinaus, denn nach einem Neustart nur des ESP steht im Display noch das Alte.
    // Nur ohne Kern (Prüfstand ohne Rezepte) bleibt alles unbeschrieben
    if (b >= NANZ_BL_SHOTS && !n->bekannt[b] && !n->lage.shots.da && !n->lage.shots.echt) return 0;
    // Ohne Anleitung bleibt die Bezugsseite unbeschrieben, nach dem Start steht dort 0
    if (b == NANZ_BL_SPUELEN && n->seite == NANZ_S_BEZUG && !n->bekannt[b]) {
        bool leer = true;
        for (int i = 0; i < NANZ_SPUELEN_WORTE; i++) leer = leer && !w[i];
        if (leer) return 0;
    }
    if (n->bekannt[b]) {
        while (a < e && w[a] == n->ist[b][a]) a++;
        while (e > a && w[e - 1] == n->ist[b][e - 1]) e--;
        // Die Hauptplatine schreibt Stücke zu 16 Worten, dazwischen zeichnet das Display. Ab einem Vielfachen von 16 endet jedes Stück
        // zwischen zwei Ausschnitten (2 + 7 + 7), sonst stünde kurz einer mit halb alten Koordinaten da: ein Strich
        if (e > a && (b == NANZ_BL_SP_BILD || b == NANZ_BL_SHOTS + NSH_B_BRAU_ZAHL)) a &= 0xF0;
    }
    *von = a;
    return e - a;
}

static bool rahmen_senden(nanz_t *n)
{
    uint8_t nutz[RR_NUTZ_MAX];
    const size_t l = rr_pack_anz_schreiben((uint16_t)(block_vp(n->u_block) + n->u_von), n->u_wort, n->u_n, nutz);
    if (!l || !n->a.senden(n->a.ctx, RR_ANZ_SCHREIBEN, nutz, l)) return false;
    n->u_ms = n->gesendet_ms = n->jetzt_ms;
    n->dicht = n->u_block >= NANZ_BL_SHOTS && (n->u_block < NANZ_BL_SHOTS + NSH_B_SCHALTER || (n->u_block >= NANZ_BL_SHOTS + NSH_B_WAAGE && n->u_block < NANZ_BL_SHOTS + NSH_B_ENDE) ||
               n->u_block == NANZ_BL_SHOTS + NSH_B_ENDE_WORT || (n->u_block >= NANZ_BL_SHOTS + NSH_B_WERTE && n->u_block < NANZ_BL_SHOTS + NSH_B_BRAU_ZAHL));
    n->u_versuche++;
    return true;
}

static void senden(nanz_t *n)
{
    const int64_t ms = n->jetzt_ms;
    if (n->wunsch && ms - n->wunsch_ms > NANZ_WUNSCH_MS) n->wunsch = 0;
    if (!n->lage.verbunden || !n->lage.display) return;
    const uint64_t m_seite = bloecke_von(n, n->seite) | bloecke_vorab(n, n->seite), m_wunsch = n->wunsch ? bloecke_von(n, n->wunsch) : 0;
    const uint64_t m_loeschen = nanz_info_loeschen(n);
    if (n->unterwegs) {
        // Ein Rahmen mit dem Passwort wird nicht wiederholt, sobald Seite 27 weg ist: Dann gilt nur noch das Löschen
        bool nullen = true;
        for (int i = 0; i < n->u_n; i++) nullen = nullen && !n->u_wort[i];
        if (!((m_seite | m_wunsch | (nullen ? m_loeschen : 0)) & NANZ_BIT(n->u_block))) {
            rahmen_vergessen(n, 0);         // die Seite ist weg, niemand braucht ihn mehr
        } else if (ms - n->u_ms >= NANZ_ANTWORT_MS) {
            if (n->u_versuche > RR_WIEDERHOLUNGEN) rahmen_vergessen(n, NANZ_ABGELEHNT_MS);
            else rahmen_senden(n);          // dieselben Bytes: Es ist egal, welcher von beiden ankommt
        }
        return;
    }
    if (ms - n->gesendet_ms < (n->dicht ? NANZ_ABSTAND_ZEICHEN_MS : NANZ_ABSTAND_MS)) return;
    // Erst die Werte der kommenden Seite und sie selbst, dann die der stehenden, zuletzt das Löschen: Was im Voraus kommt
    // (bloecke_vorab), hielte die verlangte Seite sonst bis zu einer Sekunde auf
    bool fertig = true;
    const bool faellig = n->wunsch && (!n->wunsch_raus || ms - n->wunsch_raus_ms >= NANZ_SEITE_MS);
    for (int i = 0; i < 3 && !n->fremd && !(i && faellig && fertig); i++) {
        const uint64_t maske = i == 0 ? m_wunsch : i == 1 ? m_seite : m_loeschen;
        for (uint8_t b = 0; b < NANZ_BL_ANZAHL; b++) {
            uint16_t w[RR_ANZ_WORTE];
            uint8_t von, anzahl;
            if (!(maske & NANZ_BIT(b)) || !(anzahl = abweichung(n, b, w, &von))) continue;
            if (!i) fertig = false;
            if (ms < n->pause_bis) continue;
            n->u_block = b;
            n->u_von = von;
            n->u_n = anzahl;
            n->u_versuche = 0;
            memcpy(n->u_wort, &w[von], sizeof(uint16_t) * anzahl);
            if (rahmen_senden(n)) {
                nanz_info_gesendet(n, b, w);
                n->unterwegs = true;
                n->u_erst_ms = ms;
            }
            return;
        }
    }
    // Noch einmal, wenn die Seite ausbleibt: Kurz nach einem Wechsel lehnt der Kern den nächsten ab (or_anzeige_seite)
    if (faellig && fertig) {
        uint8_t nutz[8];
        const size_t l = rr_pack_befehl(RR_B_ANZEIGE_SEITE, n->wunsch, nutz);
        if (!n->a.senden(n->a.ctx, RR_BEFEHL, nutz, l)) return;
        if (!n->wunsch_raus) n->wunsch_ms = ms;
        n->wunsch_raus = true;
        n->wunsch_raus_ms = n->gesendet_ms = ms;
        n->dicht = false;
        // Wachhalten beim Rückspülen: Die Seite steht schon, eine Meldung kommt nicht
        if (n->wunsch == n->seite && n->wunsch == NANZ_S_SPUELEN) n->wunsch = 0;
    } else if (!n->wunsch && ms - n->halten_ms >= NANZ_HALTEN_MS && nanz_info_halten(n)) {
        // Dieselbe Seite noch einmal verlangen setzt nur die Ruhe des Kerns zurück (or_anzeige_seite)
        uint8_t nutz[8];
        const size_t l = rr_pack_befehl(RR_B_ANZEIGE_SEITE, n->seite, nutz);
        if (n->a.senden(n->a.ctx, RR_BEFEHL, nutz, l)) n->halten_ms = n->gesendet_ms = ms, n->dicht = false;
    }
}

// ------------------------------------------------------------------ Takt
void nanz_init(nanz_t *n, const nanz_anbindung_t *a)
{
    memset(n, 0, sizeof *n);
    n->a = *a;
    n->lage_ms = n->gesendet_ms = n->pause_bis = n->start_ms = INT64_MIN / 2;
    n->rest = 1;
}

void nanz_takt(nanz_t *n, int64_t ms)
{
    n->jetzt_ms = ms;
    if (ms - n->lage_ms >= NANZ_LAGE_MS) lage_holen(n);
    while (n->m_n) {
        const rr_anzeige_t m = n->meldung[n->m_kopf];
        n->m_kopf = (n->m_kopf + 1) % NANZ_MELDUNGEN;
        n->m_n--;
        meldung(n, &m);
    }
    nanz_w_takt(n);
    brauen_takt(n);
    {
        const struct nsh_umgebung u = shots_umgebung(n);
        nsh_takt(&n->sh, &u);
    }
    if (n->ansicht && ms - n->taste_ms > NANZ_ENTWURF_MS) schliessen(n);
    if (n->ansicht && ms - n->abgleich_ms >= NANZ_LAGE_MS) {
        const uint8_t vorher = kal_soll(n);
        kal_abgleichen(n);
        if (n->ansicht == NANZ_A_TAG) feld_waehlen(n, true);
        if (kal_soll(n) != vorher) kal_zeigen(n);
    }
    if (n->ansicht == NANZ_A_KOPIERT && ms - n->kopiert_ms >= NANZ_KOPIERT_MS) {
        n->ansicht = NANZ_A_TAG;
        feld_waehlen(n, false);
        kal_zeigen(n);
    }
    // Keine Steckdose eingerichtet (oder gerade entfernt), und „Mühle“ steht: „Weitere Einstellungen“ mit dem Weg in die App. Von „Geräte“
    // aus wechselt das Display selbst, denn von 55 holt der Kern niemanden weg
    if (n->seite == NANZ_S_MUEHLE && !n->lage.muehle && !n->wunsch && n->selbst != NANZ_S_INFO) {
        nanz_wuenschen(n, NANZ_S_INFO);
        n->selbst = NANZ_S_INFO;
    }
    nanz_info_takt(n);
    // Die Lage hat sich geändert, während eine der drei WLAN-Seiten steht. Ein Versuch je Ziel, der Auftrag wiederholt sich selbst
    if (wlan_seite(n->seite) && !n->wunsch) {
        const uint8_t ziel = wlan_ziel(n);
        if (ziel == n->seite) n->selbst = 0;
        else if (ziel != n->selbst) {
            nanz_wuenschen(n, ziel);
            n->selbst = ziel;
        }
    }
    senden(n);
}
