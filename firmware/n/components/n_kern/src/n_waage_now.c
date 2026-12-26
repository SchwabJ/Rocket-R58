// Funkwaage im Direktfunk: siehe n_waage_now.h. Die Pakete kommen aus der Luft, jedes Feld ist fremd
#include "n_waage_now.h"

#include <stdio.h>
#include <string.h>

#define SPRUNG_MAX 20
#define JE_WERT_MS 40                 // schneller schickt keine Waage. Die Nano: 107 ms

void nwn_init(nwn_t *n, uint32_t zufall)
{
    memset(n, 0, sizeof *n);
    n->maschine = zufall ? zufall : 1;
}

void nwn_koppeln(nwn_t *n, const uint8_t mac[6])
{
    n->gekoppelt = mac != NULL;
    if (mac) memcpy(n->mac, mac, 6);
    n->da = false;
    n->cmd = 0;
    n->aus_n = 0;
    nwn_messen(n);
}

void nwn_suchen(nwn_t *n, bool an)
{
    if (an) n->funde = 0;
    n->sucht = an;
}

void nwn_messen(nwn_t *n)
{
    memset(&n->mess, 0, sizeof n->mess);
    n->zuletzt = 0;
}

static bool meine(const nwn_t *n, const uint8_t mac[6]) { return n->gekoppelt && !memcmp(n->mac, mac, 6); }

// Ist der Ausgang voll, fällt das Paket weg: Suchen und Befehle werden beide wiederholt
static uint8_t *platz(nwn_t *n, const uint8_t mac[6], int l)
{
    if (n->aus_n == NWN_AUS) return NULL;
    nwn_paket_t *p = &n->aus[n->aus_n++];
    memcpy(p->mac, mac, 6);
    p->n = (uint8_t)l;
    return p->daten;
}

bool nwn_aus(nwn_t *n, nwn_paket_t *p)
{
    if (!n->aus_n) return false;
    *p = n->aus[0];
    memmove(n->aus, n->aus + 1, sizeof n->aus[0] * (size_t)--n->aus_n);
    return true;
}

static void suche(nwn_t *n, const uint8_t mac[6], const nwp_suche_t *s, int8_t rssi)
{
    if (n->sucht) {
        int i = 0;
        while (i < n->funde && memcmp(n->fund[i].mac, mac, 6)) i++;
        if (i < NWN_FUNDE) {
            if (i == n->funde) n->funde++;
            memcpy(n->fund[i].mac, mac, 6);
            nww_name(n->fund[i].name, sizeof n->fund[i].name, s->name);
            n->fund[i].rssi = rssi;
        }
    }
    const bool g = meine(n, mac);
    if (!n->kanal || (!g && !n->sucht)) return;
    uint8_t *d = platz(n, mac, NWP_L_FUND);
    if (d) nwp_fund_bauen(d, &(nwp_fund_t){.waage = s->waage, .nr = s->nr, .maschine = n->maschine, .kanal = n->kanal, .gekoppelt = g});
}

static void gewicht(nwn_t *n, nww_t *w, int64_t ms, const nwp_gewicht_t *g, int8_t rssi)
{
    const int32_t schritt = (int32_t)(g->nr - n->nr);
    // War die Verbindung weg, darf die Nummer auch zurückgehen: Sonst sperrte eine einzige zu hohe alle echten danach aus
    const bool neu = !n->da || g->start != n->start || (!w->offen && schritt <= 0);
    if (!neu) {
        if (schritt > SPRUNG_MAX + (ms - n->gehoert) / JE_WERT_MS) {   // mehr, als die Waage in dieser Zeit schicken kann
            n->verworfen++;
            return;
        }
        if (schritt <= 0) {
            n->mess.doppelt++;
            return;
        }
        if (n->mess.pakete) n->mess.luecken += (uint32_t)schritt - 1;
    } else {
        n->cmd = 0;                   // galt der Waage vor ihrem Neustart
    }
    n->da = true;
    n->start = g->start;
    n->nr = g->nr;
    n->gehoert = ms;
    if (n->mess.pakete && ms - n->zuletzt > n->mess.pause_ms) n->mess.pause_ms = (int32_t)(ms - n->zuletzt);
    n->zuletzt = ms;
    n->mess.pakete++;
    n->mess.rssi = rssi;
    if (!n->mess.rssi_min || rssi < n->mess.rssi_min) n->mess.rssi_min = rssi;
    nfk_verzug_wert(&n->mess.verzug, ms, g->start, g->ms);
    // NWP_G_KEINER bis NWP_G_AUS sind dieselben Zahlen wie nwg_grund_t. Ungültig ohne Grund: Lesefehler
    nww_funk_gewicht(w, ms, &(nwg_probe_t){.start = g->start, .nr = g->nr, .ms = g->ms, .cg = g->ok ? g->cg : 0, .ok = g->ok,
                                           .grund = g->ok ? NWG_G_KEINER : g->grund ? g->grund : NWG_G_LESEFEHLER});
}
_Static_assert((int)NWP_G_LESEFEHLER == (int)NWG_G_LESEFEHLER && (int)NWP_G_UEBERLAST == (int)NWG_G_UEBERLAST && (int)NWP_G_AUS == (int)NWG_G_AUS, "Gründe");

void nwn_rein(nwn_t *n, nww_t *w, int64_t ms, const uint8_t mac[6], const uint8_t *d, int l, int8_t rssi)
{
    nwp_suche_t s;
    nwp_gewicht_t g;
    nwp_antwort_t a;
    if (nwp_suche_lesen(d, l, &s)) suche(n, mac, &s, rssi);
    else if (!meine(n, mac)) n->verworfen++;
    else if (nwp_gewicht_lesen(d, l, &g)) gewicht(n, w, ms, &g, rssi);
    else if (nwp_antwort_lesen(d, l, &a)) {
        if (!n->cmd || a.maschine != n->maschine || a.nr != n->befehl_nr || a.cmd != n->cmd) return;   // Wiederholung oder ein alter Befehl
        n->cmd = 0;
        nww_funk_antwort(w, ms, a.cmd, a.angenommen);
    } else n->verworfen++;
}

void nwn_takt(nwn_t *n, nww_t *w, int64_t ms)
{
    if (!w->offen) n->cmd = 0;
    if (w->funk_bis && ms > w->funk_bis) w->funk_cmd = 0, w->funk_bis = 0;
    if (!n->cmd) {
        if (!w->funk_cmd || !n->da) return;
        n->cmd = w->funk_cmd;
        w->funk_cmd = 0;
        n->befehl_nr++;
        n->versuche = 0;
    } else if (ms - n->befehl_ms < NWN_WIEDERHOLEN_MS) {
        return;
    }
    if (n->versuche == NWN_VERSUCHE) {
        n->cmd = 0;
        return;
    }
    uint8_t *d = platz(n, n->mac, NWP_L_BEFEHL);
    if (!d) return;
    nwp_befehl_bauen(d, &(nwp_befehl_t){.waage = n->start, .maschine = n->maschine, .nr = n->befehl_nr, .cmd = n->cmd});
    n->versuche++;
    n->befehl_ms = ms;
}

void nwn_mac_text(char z[18], const uint8_t m[6]) { snprintf(z, 18, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]); }

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

bool nwn_mac_lesen(const char *t, uint8_t mac[6])
{
    if (!t || strlen(t) != 17) return false;
    uint8_t alle = 0;
    for (int i = 0; i < 6; i++) {
        const int a = hex(t[3 * i]), b = hex(t[3 * i + 1]);
        if (a < 0 || b < 0 || (i < 5 && t[3 * i + 2] != ':')) return false;
        mac[i] = (uint8_t)(a << 4 | b);
        alle |= mac[i];
    }
    return alle && !(mac[0] & 1);
}
