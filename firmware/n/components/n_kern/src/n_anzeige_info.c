// Seiten „Weitere Einstellungen“ (37), Tastensperre (38) und „WLAN einrichten“ (27). Plattformneutral, Teil des Automaten.
//
//   - 37: QR-Code zur App (das Display zeichnet ihn selbst, Typ 0x25), Apple Home mit Kopplungscode, „WLAN ändern“, „Zustand“.
//   - 38: zum Putzen. Nur Temperaturen (Werte des Kerns) und „3× tippen“. Die Sperre liegt im RAM des ESP: Ein Neustart des
//     ESP hebt sie auf, ohne ESP zeigt der Kern Seite 39 – ausgesperrt ist niemand. Bezug, Standby und Fehler gehen vor,
//     danach sperrt der ESP wieder.
//   - 27: QR zum eigenen WLAN der Maschine mit Name und Passwort. Das Passwort geht nur ans Display, nie in ein Protokoll und
//     nicht über die Schnittstelle. Steht Seite 27 nicht mehr, überschreibt der ESP es im Display mit Nullen.
#include <stdio.h>
#include <string.h>

#include "n_anzeige_auto.h"

#define TIPP_MS 3000                   // so lange zählen Tipps ab dem ersten
#define SPERREN_MS 1000                // Abstand der Versuche, Seite 38 zurückzuholen
#define WECHSEL_DAUER_MS (15 * 60000)  // „WLAN ändern“ und Kopplung: 15 Minuten
#define WECHSEL_WARTEN_MS 15000        // so lange darf das eigene WLAN brauchen, bis es offen ist
#define HALTEN_SEITE27_MS (15 * 60000)
#define HALTEN_KOPPELN_MS (3 * 60000)  // so lange bleibt der Kopplungscode stehen

_Static_assert(NANZ_QRWLAN_WORTE <= RR_ANZ_WORTE && NANZ_INFO_WORTE <= RR_ANZ_WORTE, "ein Block passt in einen Rahmen");

uint64_t nanz_info_bloecke(uint8_t seite)
{
    if (seite == NANZ_S_EINRICHTEN) return NANZ_BIT(NANZ_BL_QRWLAN) | NANZ_BIT(NANZ_BL_SCHLUESSEL);
    if (seite == NANZ_S_INFO) return NANZ_BIT(NANZ_BL_INFO);
    return 0;
}

// Passwort und WLAN-Code bleiben nicht im Speicher des Displays: Ohne Seite 27 ist ihr Sollwert 0. Was der ESP selbst geschickt
// hat, löscht er sofort; nach seinem Neustart, sobald das Menü, eine eigene Seite oder Standby steht (dort liest der Tunnel)
uint64_t nanz_info_loeschen(nanz_t *n)
{
    const uint64_t beide = NANZ_BIT(NANZ_BL_QRWLAN) | NANZ_BIT(NANZ_BL_SCHLUESSEL);
    bool leer = n->bekannt[NANZ_BL_QRWLAN] && n->bekannt[NANZ_BL_SCHLUESSEL];
    for (int i = 0; leer && i < NANZ_QRWLAN_WORTE; i++) leer = !n->ist[NANZ_BL_QRWLAN][i];
    for (int i = 0; leer && i < NANZ_SCHLUESSEL_WORTE; i++) leer = !n->ist[NANZ_BL_SCHLUESSEL][i];
    if (leer) n->rest = 0;
    const uint8_t s = n->seite;
    if (n->rest == 2) return beide;
    return n->rest && (s == NANZ_S_MENUE || s == NANZ_S_STANDBY || (rr_anz_seite_esp(s) && s != RR_SEITE_OHNE_ESP)) ? beide : 0;
}

void nanz_info_gesendet(nanz_t *n, uint8_t b, const uint16_t *w)
{
    if (b != NANZ_BL_QRWLAN && b != NANZ_BL_SCHLUESSEL) return;
    const int worte = b == NANZ_BL_QRWLAN ? NANZ_QRWLAN_WORTE : NANZ_SCHLUESSEL_WORTE;
    for (int i = 0; i < worte; i++)
        if (w[i]) n->rest = 2;
}

static void ascii(const char *t, uint16_t *w, int worte)
{
    for (int i = 0; t[i] && i < 2 * worte; i++) w[i / 2] |= (uint16_t)((uint8_t)t[i] << (i % 2 ? 0 : 8));
}

static uint16_t hex_wert(char c) { return c >= '0' && c <= '9' ? (uint16_t)(1 + c - '0') : c >= 'A' && c <= 'F' ? (uint16_t)(11 + c - 'A') : 0; }

bool nanz_info_soll(const nanz_t *n, uint8_t b, uint16_t *w)
{
    const nanz_lage_t *l = &n->lage;
    char t[64] = "";
    // Das Passwort steht nur im Display, solange Seite 27 steht oder gleich kommt (der Update-Tunnel kann den Speicher lesen)
    const bool zeigen = l->hotspot && (n->seite == NANZ_S_EINRICHTEN || n->wunsch == NANZ_S_EINRICHTEN);
    if (b == NANZ_BL_QRWLAN) {
        if (zeigen) {
            if (l->schluessel[0]) snprintf(t, sizeof t, "WIFI:T:WPA;S:Rocket-R58-%04X;P:%s;;", l->kennung, l->schluessel);
            else snprintf(t, sizeof t, "WIFI:T:nopass;S:Rocket-R58-%04X;;", l->kennung);
        }
        ascii(t, w, NANZ_QRWLAN_WORTE);
    } else if (b == NANZ_BL_SCHLUESSEL) {
        for (int i = 0; zeigen && i < NANZ_SCHLUESSEL_WORTE && l->schluessel[i]; i++) w[i] = hex_wert(l->schluessel[i]);
    } else if (b == NANZ_BL_INFO) {
        if (l->wlan) snprintf(t, sizeof t, "http://%d.%d.%d.%d/", l->ip[0], l->ip[1], l->ip[2], l->ip[3]);
        else if (l->hotspot) snprintf(t, sizeof t, "http://192.168.4.1/");
        ascii(t, &w[NANZ_F_QR_APP - NANZ_VP_INFO], NANZ_F_CODE - NANZ_F_QR_APP);
        for (int i = 0; l->matter && (!l->gekoppelt || n->koppelt) && i < 11 && l->code[i] >= '0' && l->code[i] <= '9'; i++)
            w[NANZ_F_CODE - NANZ_VP_INFO + i] = (uint16_t)(1 + l->code[i] - '0');
        w[NANZ_F_KOPPLUNG - NANZ_VP_INFO] = n->koppelt ? 1 : l->matter && l->gekoppelt ? 2 : 0;
    } else {
        return false;
    }
    return true;
}

bool nanz_info_wlan_vorrang(const nanz_t *n) { return n->wechsel; }

static void sperren(nanz_t *n)
{
    n->gesperrt = true;
    n->tipps = 0;
    n->sperr_ms = n->jetzt_ms;
    nanz_wuenschen(n, NANZ_S_SPERRE);
}

bool nanz_info_taste(nanz_t *n, uint8_t seite, uint16_t code)
{
    const int64_t ms = n->jetzt_ms;
    // Gesperrt tut nichts außer dreimal tippen. Tasten, die der Kern selbst auswertet, kommen hier nicht an
    if (n->gesperrt || seite == NANZ_S_SPERRE) {
        if (code != NANZ_T_TIPP) {
            n->tipps = 0;
            return true;
        }
        if (!n->tipps || ms - n->tipp_ms > TIPP_MS) {
            n->tipps = 0;
            n->tipp_ms = ms;
        }
        if (++n->tipps >= 3) {
            n->gesperrt = false;
            n->tipps = 0;
            nanz_wuenschen(n, NANZ_S_MENUE);
        }
        return true;
    }
    if (seite == NANZ_S_GROSS && code == NANZ_T_SPERREN) {
        sperren(n);
    } else if (seite == NANZ_S_INFO && code == NANZ_T_WLAN_AENDERN) {
        if (n->a.wlan_oeffnen) n->a.wlan_oeffnen(n->a.ctx);
        n->wechsel = true;
        n->wechsel_gesehen = false;
        n->wechsel_ms = ms;
        nanz_wuenschen(n, NANZ_S_EINRICHTEN);
    } else if (seite == NANZ_S_INFO && code == NANZ_T_KOPPELN) {
        if (n->lage.matter && n->a.kopplung_starten && n->a.kopplung_starten(n->a.ctx)) {
            n->koppelt = true;
            n->koppelt_ms = n->halten_ms = ms;
        }
    } else if (seite == NANZ_S_INFO && code == NANZ_T_MENUE) {
        nanz_wuenschen(n, NANZ_S_MENUE);
    } else {
        if (seite == NANZ_S_EINRICHTEN && code == NANZ_T_MENUE) n->wechsel = false;
        return false;
    }
    return true;
}

void nanz_info_takt(nanz_t *n)
{
    const int64_t ms = n->jetzt_ms;
    const nanz_lage_t *l = &n->lage;
    if (n->koppelt && ms - n->koppelt_ms >= WECHSEL_DAUER_MS) n->koppelt = false;
    if (n->wechsel) {
        if (l->hotspot) n->wechsel_gesehen = true;
        if ((!l->hotspot && (n->wechsel_gesehen || ms - n->wechsel_ms >= WECHSEL_WARTEN_MS)) || ms - n->wechsel_ms >= WECHSEL_DAUER_MS)
            n->wechsel = false;
    }
    if (n->wunsch || !l->verbunden || !l->display) return;
    if (n->gesperrt) {
        // Seite 38 zurückholen, sobald der Kern Haupt- oder Menüseite bzw. eine Seite des ESP zeigt (nicht in Bezug, Standby, Fehler)
        const uint8_t s = n->seite;
        if (s != NANZ_S_SPERRE && (s == NANZ_S_HAUPT || rr_anz_seite_esp(s)) && ms - n->sperr_ms >= SPERREN_MS) {
            n->sperr_ms = ms;
            nanz_wuenschen(n, NANZ_S_SPERRE);
        }
    } else if (n->seite == NANZ_S_SPERRE) {
        nanz_wuenschen(n, NANZ_S_MENUE);   // der ESP wurde neu gestartet: nie aussperren
    } else if (n->seite == NANZ_S_EINRICHTUNG && !l->wlan && l->hotspot && !n->erst_gezeigt) {
        n->erst_gezeigt = true;
        nanz_wuenschen(n, NANZ_S_EINRICHTEN);
    }
}

bool nanz_info_halten(const nanz_t *n)
{
    const int64_t ms = n->jetzt_ms;
    if (n->seite == NANZ_S_SPERRE) return n->gesperrt;
    if (n->seite == NSH_S_LISTE) return n->sh.br_an && n->lage.shots.brauen.stand;     // mahlen dauert
    if (n->seite == NANZ_S_EINRICHTEN) return (n->lage.hotspot || n->wechsel) && ms - n->seit_ms < HALTEN_SEITE27_MS;
    return n->seite == NANZ_S_INFO && n->koppelt && ms - n->koppelt_ms < HALTEN_KOPPELN_MS;
}
