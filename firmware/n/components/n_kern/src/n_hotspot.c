#include <string.h>

#include "n_hotspot.h"

static const char ZEICHEN[] = "0123456789ABCDEF";   // diese Zeichen liegen schon im Display
_Static_assert(sizeof ZEICHEN == 17, "4 Bit je Zeichen");

void n_hotspot_wunsch(n_hotspot_t *h, int64_t ms)
{
    h->wunsch_bis_ms = ms + N_HOTSPOT_WUNSCH_MS;
    h->wlan_neu = false;   // nur WLAN-Daten, die jetzt noch kommen, beenden den Wunsch
}

void n_hotspot_wlan_neu(n_hotspot_t *h, int64_t ms)
{
    h->wlan_neu = true;
    h->wechsel_ms = ms;   // „verbunden“ zählt neu, auch wenn die kurze Trennung beim Netzwechsel niemand sieht
}

void n_hotspot_wlan_verworfen(n_hotspot_t *h) { h->wlan_neu = false; }

n_hotspot_art_t n_hotspot_schritt(n_hotspot_t *h, bool gekoppelt, bool hinterlegt, bool verbunden, int64_t ms)
{
    if (verbunden != h->verbunden) {
        h->verbunden = verbunden;
        h->wechsel_ms = ms;
    }
    const int64_t seit = ms - h->wechsel_ms;
    const bool stabil = verbunden && seit >= (h->wlan_neu ? N_HOTSPOT_DA_NEU_MS : N_HOTSPOT_DA_MS);
    if (gekoppelt) h->nach_regel = false;
    else if (!hinterlegt) h->nach_regel = true;
    else if (stabil) h->nach_regel = false;
    else if (!verbunden && seit >= N_HOTSPOT_WEG_MS) h->nach_regel = true;

    if (h->wlan_neu && stabil) {
        h->wlan_neu = false;
        h->wunsch_bis_ms = 0;
    }
    if (ms >= h->wunsch_bis_ms) h->wunsch_bis_ms = 0;

    n_hotspot_art_t art = N_HOTSPOT_WPA2;
    if (!h->nach_regel && !h->wunsch_bis_ms) art = N_HOTSPOT_AUS;
    else if (!gekoppelt && !hinterlegt) art = N_HOTSPOT_OFFEN;                       // nichts zu schützen
    // Nur mit abgeschaltetem Schlüssel (CONFIG_N_HOTSPOT_SCHLUESSEL=n) wie früher offen. Ein Fenster, das schon mit Schlüssel läuft, wird dabei nicht geöffnet
    else if (!gekoppelt && h->nach_regel && !h->schluessel_ohne_kopplung && (!h->wunsch_bis_ms || h->art == N_HOTSPOT_OFFEN))
        art = N_HOTSPOT_OFFEN;
    // Erste Verbindung der Einrichtung: Das offene WLAN bleibt, bis es zugeht, das Handy fliegt nicht vorher hinaus
    else if (!gekoppelt && h->art == N_HOTSPOT_OFFEN && verbunden && h->nach_regel) art = N_HOTSPOT_OFFEN;
    h->art = art;
    return art;
}

void n_hotspot_schluessel_erzeugen(char aus[N_HOTSPOT_SCHLUESSEL_ZEICHEN + 1], uint32_t (*zufall)(void))
{
    for (int i = 0; i < N_HOTSPOT_SCHLUESSEL_ZEICHEN; i++) aus[i] = ZEICHEN[zufall() >> 28];
    aus[N_HOTSPOT_SCHLUESSEL_ZEICHEN] = 0;
}

bool n_hotspot_schluessel_gueltig(const char *s)
{
    return strlen(s) == N_HOTSPOT_SCHLUESSEL_ZEICHEN && strspn(s, ZEICHEN) == N_HOTSPOT_SCHLUESSEL_ZEICHEN;
}

n_hotspot_art_t n_hotspot_ohne_schluessel(n_hotspot_art_t soll, bool schluessel_da)
{
    return soll == N_HOTSPOT_WPA2 && !schluessel_da ? N_HOTSPOT_AUS : soll;
}

bool n_hotspot_netz_erlaubt(bool eingerichtet, bool ueber_eigenes_wlan, bool mit_schluessel, bool wunsch)
{
    return wunsch || (ueber_eigenes_wlan && (mit_schluessel || !eingerichtet));
}

bool n_hotspot_schon_verbunden(int merker, bool netz_gespeichert, bool verbunden)
{
    if (verbunden) return true;
    return merker < 0 ? netz_gespeichert : merker != 0;
}

void n_wlanwechsel_beginnen(n_wlanwechsel_t *w, int64_t ms)
{
    w->laeuft = true;
    w->seit_ms = ms;
}

n_ww_t n_wlanwechsel_schritt(n_wlanwechsel_t *w, bool neues_verbunden, int64_t ms)
{
    if (!w->laeuft || ms - w->seit_ms < N_WLANWECHSEL_ANLAUF_MS) return N_WW_WARTEN;
    if (!neues_verbunden && ms - w->seit_ms < N_WLANWECHSEL_FRIST_MS) return N_WW_WARTEN;
    w->laeuft = false;
    return neues_verbunden ? N_WW_UEBERNEHMEN : N_WW_ZURUECK;
}
