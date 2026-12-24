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
                          [NANZ_BL_VORBRUEHEN] = {NANZ_VP_VORBRUEHEN, NANZ_VORBRUEHEN_WORTE}};

static bool kal_seite(uint8_t s) { return (s >= NANZ_S_KOPIERT && s <= NANZ_S_KAL_EIN1) || (s >= NANZ_S_KAL_AUS1 && s <= NANZ_S_KAL_LEER); }
static bool wlan_seite(uint8_t s) { return s == NANZ_S_WLAN || s == NANZ_S_EINRICHTEN || s == NANZ_S_KEIN_WLAN; }

static bool anzeigen_seite(uint8_t s) { return s >= NANZ_S_ANZEIGEN && s <= NANZ_S_LED; }

// Kodierung je Wort der Seiten 31–34, aus der Feldertabelle (Reihenfolge wie nanz_regel_t)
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
    if (seite == NANZ_S_VORBRUEHEN) return NANZ_BL_VORBRUEHEN;
    return NANZ_BL_KEINER;
}

// Alle Blöcke einer Seite als Bitmaske
static uint16_t bloecke_von(const nanz_t *n, uint8_t seite)
{
    const uint8_t b = block_von(n, seite);
    return (uint16_t)((b == NANZ_BL_KEINER ? 0 : NANZ_BIT(b)) | (seite == NANZ_S_MENUE ? NANZ_BIT(NANZ_BL_VORBRUEHEN) : 0) |
                      nanz_info_bloecke(seite));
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
    } else if (b == NANZ_BL_WARTUNG || b == NANZ_BL_SPUELEN) {
        nanz_w_werte(n, b, w);
    } else if (b == NANZ_BL_VORBRUEHEN) {
        if (l->vorbr.kann) {
            w[NANZ_F_VORBR_AN - NANZ_VP_VORBRUEHEN] = l->vorbr.wert[NANZ_V_AN] != 0;
            w[NANZ_F_VORBR_MS - NANZ_VP_VORBRUEHEN] =
                (uint16_t)((l->vorbr.wert[NANZ_V_MS] + NANZ_VORBR_SCHRITT_MS / 2) / NANZ_VORBR_SCHRITT_MS);
            w[NANZ_F_VORBR_PAUSE - NANZ_VP_VORBRUEHEN] =
                (uint16_t)((l->vorbr.wert[NANZ_V_PAUSE] + NANZ_VORBR_SCHRITT_MS / 2) / NANZ_VORBR_SCHRITT_MS);
        }
    } else if (b == NANZ_BL_ANZEIGEN) {
        for (int r = 0; r < NANZ_R_ANZAHL; r++) w[r] = regel_wort(r, l->regel[r]);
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
            n->feld = 0;                    // wie Rocket (11:18:31)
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
    if (n->wunsch == s) n->wunsch = 0;
    if (!neu) return;
    n->seit_ms = n->halten_ms = n->jetzt_ms;
    n->selbst = 0;
    // Die Sprachwahl führt ins Menü: von Seite 32 aus gehört man dorthin zurück
    const bool zurueck = n->sprache && vorher == NANZ_S_SPRACHE && s == NANZ_S_MENUE;
    n->sprache = vorher == NANZ_S_GROSS && s == NANZ_S_SPRACHE;
    if (s != NANZ_S_MENUE && rr_anz_seite_esp(s)) {
        if (!kal_seite(s) && !kal_seite(n->wunsch)) schliessen(n);   // eine neuere Taste kann den Kalender schon geöffnet haben
        nanz_w_seite(n, s);
        return;
    }
    schliessen(n);                          // fremde Seite: Entwurf und Wunsch verfallen
    n->wunsch = 0;
    if (zurueck) nanz_wuenschen(n, NANZ_S_GROSS);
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
        n->a.muehle_regel(n->a.ctx, NANZ_M_EINSCHALTEN, code - NANZ_T_MUEHLE_EIN + 1);
    }
    lage_holen(n);
}

// Seite 50: Der Schalter kippt, − und + gehen im Raster von 0,5 s und bleiben in den Grenzen der Hauptplatine
static void vorbr_taste(nanz_t *n, uint16_t code)
{
    if (!n->a.vorbruehen || !n->lage.vorbr.kann) return;
    const nanz_vorbr_t was = code == NANZ_T_VORBR_AN ? NANZ_V_AN : code <= NANZ_T_VORBR_MS_PLUS ? NANZ_V_MS : NANZ_V_PAUSE;
    const int32_t ist = n->lage.vorbr.wert[was], raster = NANZ_VORBR_SCHRITT_MS;
    int32_t neu = !ist;
    if (was != NANZ_V_AN) {             // Aufs Raster: 2300 wird 2500 bzw. 2000
        const bool plus = code == NANZ_T_VORBR_MS_PLUS || code == NANZ_T_VORBR_PAUSE_PLUS;
        neu = plus ? (ist / raster + 1) * raster : (ist - 1) / raster * raster;
        if (neu < n->lage.vorbr.min[was]) neu = n->lage.vorbr.min[was];
        if (neu > n->lage.vorbr.max[was]) neu = n->lage.vorbr.max[was];
    }
    if (neu == ist) return;
    n->a.vorbruehen(n->a.ctx, was, neu);
    lage_holen(n);                          // auch für die nächste Taste desselben Takts
}

// ------------------------------------------------------------------ „Anzeigen“, Seiten 31–34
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
    if (regel < 0 || neu == n->lage.regel[regel]) return;
    n->a.regel(n->a.ctx, (nanz_regel_t)regel, neu);
    lage_holen(n);                          // auch für die nächste Taste desselben Takts
}

static void taste(nanz_t *n, uint8_t seite, uint16_t code)
{
    if (code == RR_TASTE_EINHEIT) {
        if (n->a.einheit_wechseln) n->a.einheit_wechseln(n->a.ctx);
    } else if (nanz_info_taste(n, seite, code)) {
        schliessen(n);
    } else if (code >= NANZ_T_WARTUNG && code <= NANZ_T_W_ZURUECK) {
        schliessen(n);
        nanz_w_taste(n, seite, code);
    } else if (code == NANZ_T_WLAN || code == NANZ_T_ZUSTAND) {
        const uint8_t ziel = code == NANZ_T_WLAN ? wlan_ziel(n) : seite == NANZ_S_MENUE ? NANZ_S_INFO : NANZ_S_ZUSTAND;
        schliessen(n);
        if (ziel != seite) nanz_wuenschen(n, ziel);
    } else if (code == NANZ_T_MUEHLE) {
        if ((seite == NANZ_S_HAUPT || seite == NANZ_S_MUEHLE) && n->lage.muehle && n->a.muehle_schalten) {
            n->a.muehle_schalten(n->a.ctx);
            lage_holen(n);                  // gleich der Wunsch am Display
        }
    } else if (code == NANZ_T_MENUE) {
        if (seite >= NANZ_S_WLAN && seite <= NANZ_S_ANZEIGEN) nanz_wuenschen(n, NANZ_S_MENUE);
        else if (anzeigen_seite(seite)) nanz_wuenschen(n, NANZ_S_ANZEIGEN);
    } else if (seite == NANZ_S_MENUE && code == NANZ_T_ANZEIGEN) {
        schliessen(n);
        nanz_wuenschen(n, NANZ_S_ANZEIGEN);
    } else if (seite == NANZ_S_ANZEIGEN && code >= NANZ_T_GROSS && code <= NANZ_T_LED) {
        nanz_wuenschen(n, (uint8_t)(NANZ_S_GROSS + code - NANZ_T_GROSS));
    } else if (anzeigen_seite(seite) && code > NANZ_T_LED) {
        anzeigen_taste(n, seite, code);
    } else if (seite == NANZ_S_MENUE && code == NANZ_T_MUEHLE_SEITE) {
        schliessen(n);
        nanz_wuenschen(n, n->lage.muehle ? NANZ_S_MUEHLE : NANZ_S_AUFHEIZEN);
    } else if ((seite == NANZ_S_MUEHLE || seite == NANZ_S_AUFHEIZEN) && code >= NANZ_T_MUEHLE_EIN && code <= NANZ_T_MUEHLE_STANDBY) {
        muehle_taste(n, code);
    } else if (seite == NANZ_S_VORBRUEHEN && code >= NANZ_T_VORBR_AN && code <= NANZ_T_VORBR_PAUSE_PLUS) {
        vorbr_taste(n, code);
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
        } else if (m->seite == NANZ_S_SPUELEN) {
            nanz_w_beginnen(n);
        }
        break;
    case RR_ANZ_WEG: werte_unbekannt(n); break;
    case RR_ANZ_SEITE: seite_gemeldet(n, m->seite); break;
    case RR_ANZ_TASTE:
        seite_gemeldet(n, m->seite);
        if (rr_anz_taste_esp(m->taste) || m->taste == RR_TASTE_EINHEIT) {
            lage_holen(n);                  // auch nach der vorigen Taste desselben Takts
            taste(n, m->seite, m->taste);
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
            n->bekannt[b] = vorher || n->u_n == BLOCK[b].worte;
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
    uint8_t a = 0, e = BLOCK[b].worte;
    // Nichts zu zeigen (keine Mühle, Durchwärmen unbekannt): Die Hauptseite bleibt unbeschrieben, nach dem Start steht dort 0.
    // Menü und „Aufheizen“ brauchen die Minuten trotzdem
    if (b == NANZ_BL_MUEHLE && !n->bekannt[b] && !w[0] && !w[NANZ_F_DURCH - NANZ_VP_MUEHLE] && !n->lage.muehle_min &&
        n->seite != NANZ_S_MENUE && n->wunsch != NANZ_S_MENUE && n->seite != NANZ_S_AUFHEIZEN && n->wunsch != NANZ_S_AUFHEIZEN)
        return 0;
    // Kann die Hauptplatine kein Vorbrühen, schreibt erst die Seite selbst ihre „–“. Im Menü steht nach dem Start ohnehin 0
    if (b == NANZ_BL_VORBRUEHEN && !n->bekannt[b] && !n->lage.vorbr.kann && n->seite != NANZ_S_VORBRUEHEN) return 0;
    // Ohne Anleitung bleibt die Bezugsseite unbeschrieben, nach dem Start steht dort 0
    if (b == NANZ_BL_SPUELEN && n->seite == NANZ_S_BEZUG && !n->bekannt[b]) {
        bool leer = true;
        for (int i = 0; i < NANZ_SPUELEN_WORTE; i++) leer = leer && !w[i];
        if (leer) return 0;
    }
    if (n->bekannt[b]) {
        while (a < e && w[a] == n->ist[b][a]) a++;
        while (e > a && w[e - 1] == n->ist[b][e - 1]) e--;
    }
    *von = a;
    return e - a;
}

static bool rahmen_senden(nanz_t *n)
{
    uint8_t nutz[RR_NUTZ_MAX];
    const size_t l = rr_pack_anz_schreiben((uint16_t)(BLOCK[n->u_block].vp + n->u_von), n->u_wort, n->u_n, nutz);
    if (!l || !n->a.senden(n->a.ctx, RR_ANZ_SCHREIBEN, nutz, l)) return false;
    n->u_ms = n->gesendet_ms = n->jetzt_ms;
    n->u_versuche++;
    return true;
}

static void senden(nanz_t *n)
{
    const int64_t ms = n->jetzt_ms;
    if (n->wunsch && ms - n->wunsch_ms > NANZ_WUNSCH_MS) n->wunsch = 0;
    if (!n->lage.verbunden || !n->lage.display) return;
    const uint16_t m_seite = bloecke_von(n, n->seite), m_wunsch = n->wunsch ? bloecke_von(n, n->wunsch) : 0;
    const uint16_t m_loeschen = nanz_info_loeschen(n);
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
    if (ms - n->gesendet_ms < NANZ_ABSTAND_MS) return;
    // Erst die Werte der kommenden Seite, dann die der stehenden, zuletzt das Löschen
    bool fertig = true;
    for (int i = 0; i < 3 && !n->fremd; i++) {
        const uint16_t maske = i == 0 ? m_wunsch : i == 1 ? m_seite : m_loeschen;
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
    if (n->wunsch && fertig && (!n->wunsch_raus || ms - n->wunsch_raus_ms >= NANZ_SEITE_MS)) {
        uint8_t nutz[8];
        const size_t l = rr_pack_befehl(RR_B_ANZEIGE_SEITE, n->wunsch, nutz);
        if (!n->a.senden(n->a.ctx, RR_BEFEHL, nutz, l)) return;
        if (!n->wunsch_raus) n->wunsch_ms = ms;
        n->wunsch_raus = true;
        n->wunsch_raus_ms = n->gesendet_ms = ms;
        // Wachhalten beim Rückspülen: Die Seite steht schon, eine Meldung kommt nicht
        if (n->wunsch == n->seite && n->wunsch == NANZ_S_SPUELEN) n->wunsch = 0;
    } else if (!n->wunsch && ms - n->halten_ms >= NANZ_HALTEN_MS && nanz_info_halten(n)) {
        // Dieselbe Seite noch einmal verlangen setzt nur die Ruhe des Kerns zurück (or_anzeige_seite)
        uint8_t nutz[8];
        const size_t l = rr_pack_befehl(RR_B_ANZEIGE_SEITE, n->seite, nutz);
        if (n->a.senden(n->a.ctx, RR_BEFEHL, nutz, l)) n->halten_ms = n->gesendet_ms = ms;
    }
}

// ------------------------------------------------------------------ Takt
void nanz_init(nanz_t *n, const nanz_anbindung_t *a)
{
    memset(n, 0, sizeof *n);
    n->a = *a;
    n->lage_ms = n->gesendet_ms = n->pause_bis = INT64_MIN / 2;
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
    // Steckdose entfernt oder eingerichtet, während „Aufheizen“ steht: Die Seite wechselt mit
    if ((n->seite == NANZ_S_MUEHLE || n->seite == NANZ_S_AUFHEIZEN) && !n->wunsch) {
        const uint8_t ziel = n->lage.muehle ? NANZ_S_MUEHLE : NANZ_S_AUFHEIZEN;
        if (ziel != n->seite && ziel != n->selbst) {
            nanz_wuenschen(n, ziel);
            n->selbst = ziel;
        }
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
