// Eigenes WLAN „Rocket-R58-XXXX“ und der Wechsel des Heim-WLANs. Reine Rechnung, WLAN schaltet main/matter_n.cpp.
//
// Offen (ohne Kennwort) ist es nur, solange die Maschine noch nie in einem WLAN war und nichts gekoppelt ist, dann sofort
// (auch während ein eingetragenes Netz nicht verbindet) und nach der ersten Verbindung noch bis zum Zugehen (15 s). Ab da
// zählt das Netz als „hinterlegt“, und das eigene WLAN läuft nur noch mit WPA2 und dem Schlüssel des Geräts:
//   gekoppelt: nie von selbst (ein gestörtes WLAN darf die Maschine nicht öffnen), nur auf Wunsch an der Maschine
//   ungekoppelt, WLAN hinterlegt: an nach 60 s ohne Verbindung, aus nach 60 s verbunden (15 s nach neuen WLAN-Daten).
//     Nur ohne den Schalter schluessel_ohne_kopplung (CONFIG_N_HOTSPOT_SCHLUESSEL=n, Gerät ohne Anzeige des Schlüssels) offen.
// Auf Wunsch 15 min, auch verbunden und gekoppelt.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define N_HOTSPOT_WEG_MS (60 * 1000)              // ungekoppelt: so lange getrennt, dann an
#define N_HOTSPOT_DA_MS (60 * 1000)               // so lange verbunden, dann aus
#define N_HOTSPOT_DA_NEU_MS (15 * 1000)           // nach neuen WLAN-Daten: Die Seite kennt dann die neue Adresse
#define N_HOTSPOT_WUNSCH_MS (15 * 60 * 1000)
#define N_HOTSPOT_SCHLUESSEL_ZEICHEN 12           // 0–9, A–F: 48 Bit

typedef enum { N_HOTSPOT_AUS = 0, N_HOTSPOT_OFFEN, N_HOTSPOT_WPA2 } n_hotspot_art_t;

typedef struct {   // lauter Nullen = gerade gestartet
    bool schluessel_ohne_kopplung;   // Schalter, von der Plattform gesetzt
    bool nach_regel, verbunden, wlan_neu;
    n_hotspot_art_t art;             // letztes Ergebnis
    int64_t wechsel_ms;              // seit wann verbunden oder getrennt
    int64_t wunsch_bis_ms;           // 0 = kein Wunsch
} n_hotspot_t;

void n_hotspot_wunsch(n_hotspot_t *h, int64_t ms);       // für 15 min öffnen
void n_hotspot_wlan_neu(n_hotspot_t *h, int64_t ms);     // neue WLAN-Daten werden gerade verbunden
void n_hotspot_wlan_verworfen(n_hotspot_t *h);           // sie haben nicht verbunden
// Regelmäßig (und bei Ereignissen). Rückgabe: wie soll das eigene WLAN laufen?
n_hotspot_art_t n_hotspot_schritt(n_hotspot_t *h, bool gekoppelt, bool hinterlegt /* war schon verbunden */, bool verbunden, int64_t ms);

void n_hotspot_schluessel_erzeugen(char aus[N_HOTSPOT_SCHLUESSEL_ZEICHEN + 1], uint32_t (*zufall)(void));
bool n_hotspot_schluessel_gueltig(const char *s);

// Ohne Schlüssel (nicht lesbar, nicht speicherbar) läuft statt „mit Schlüssel“ gar nichts
n_hotspot_art_t n_hotspot_ohne_schluessel(n_hotspot_art_t soll, bool schluessel_da);

// Darf diese Anfrage WLAN-Daten setzen? Nur im an der Maschine geöffneten Fenster (wunsch) oder über das eigene WLAN, wenn
// es mit Schlüssel läuft oder die Maschine noch nie in einem WLAN war. Die Daten selbst gehen nicht ein: Eine abgelehnte
// Anfrage sieht immer gleich aus, so lässt sich das gespeicherte Passwort nicht erraten.
bool n_hotspot_netz_erlaubt(bool eingerichtet, bool ueber_eigenes_wlan, bool mit_schluessel, bool wunsch);

// War die Maschine schon einmal in einem WLAN? Erst dann gilt eines als hinterlegt. merker: gespeicherter Stand, -1 = noch
// keiner (erster Start mit diesem Stand: ein gespeichertes Netz zählt als verbunden). verbunden: jetzt, mit Adresse
bool n_hotspot_schon_verbunden(int merker, bool netz_gespeichert, bool verbunden);

// Neues Netz erst übernehmen, wenn es wirklich verbunden hat (mit Adresse), sonst zurück auf das alte
#define N_WLANWECHSEL_FRIST_MS (60 * 1000)
#define N_WLANWECHSEL_ANLAUF_MS (3 * 1000)   // vorher kann „verbunden“ noch die alte Verbindung meinen

typedef enum { N_WW_WARTEN = 0, N_WW_UEBERNEHMEN, N_WW_ZURUECK } n_ww_t;
typedef struct {
    bool laeuft;
    int64_t seit_ms;
} n_wlanwechsel_t;

void n_wlanwechsel_beginnen(n_wlanwechsel_t *w, int64_t ms);
// UEBERNEHMEN und ZURUECK kommen genau einmal. Ohne laufenden Wechsel: WARTEN
n_ww_t n_wlanwechsel_schritt(n_wlanwechsel_t *w, bool neues_verbunden, int64_t ms);

#ifdef __cplusplus
}
#endif
