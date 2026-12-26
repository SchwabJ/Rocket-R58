// Funkwaage im Direktfunk (ESP-NOW), ohne Router dazwischen. Hier nur Pakete, Kopplung, Befehle und Zähler, ohne Funk und ohne Hardware:
// Der Funk steckt in main/waage_now.c, die Pakete beschreibt n_waage_paket.h. Wann die Waage an- und ausgeht, entscheidet n_waage_ws.c wie
// beim WLAN. Kein Heap, alles gehört der Aufgabe der Waage.
//
// Die Waage sucht auf allen Kanälen, der ESP antwortet mit seinem. Gewichte gelten nur von der eingerichteten Funkadresse. Verschlüsselt ist
// nichts, eine Funkadresse lässt sich fälschen: Mehr als einen Bezug beenden kann ein Gewicht aber nie (n_waage.h).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "n_funk.h"
#include "n_waage_paket.h"
#include "n_waage_ws.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NWN_FUNDE 6
#define NWN_AUS 4
#define NWN_WIEDERHOLEN_MS 200        // ohne Antwort auf einen Befehl
#define NWN_VERSUCHE 6                // danach gilt er als verloren
typedef struct {
    uint8_t mac[6];
    char name[NWP_L_NAME + 1];
    int8_t rssi;
} nwn_fund_t;
typedef struct {
    uint8_t mac[6], n, daten[NWP_L_SUCHE];
} nwn_paket_t;
typedef struct {                      // seit nwn_messen
    uint32_t pakete, luecken, doppelt;   // luecken: fehlende Nummern
    int32_t pause_ms;                 // längste Zeit ohne Gewicht
    int8_t rssi, rssi_min;            // 0 = noch keins
    nfk_verzug_t verzug;
} nwn_messung_t;

typedef struct {
    uint32_t maschine;                // Kennung dieses Starts, nie 0
    uint8_t kanal;
    bool gekoppelt;
    uint8_t mac[6];                   // der eingerichteten Waage
    bool sucht;
    nwn_fund_t fund[NWN_FUNDE];
    int funde;
    // Empfang
    bool da;
    uint32_t start, nr;
    int64_t gehoert;                  // letztes gültiges Gewicht
    int64_t zuletzt;                  // dasselbe für die Zähler, seit nwn_messen
    uint32_t verworfen;               // unverständlich oder von einer fremden Waage
    nwn_messung_t mess;
    // offener Befehl
    uint8_t cmd, versuche;            // cmd 0 = keiner
    uint32_t befehl_nr;
    int64_t befehl_ms;
    nwn_paket_t aus[NWN_AUS];
    uint8_t aus_n;
} nwn_t;

void nwn_init(nwn_t *n, uint32_t zufall);
void nwn_koppeln(nwn_t *n, const uint8_t mac[6]);   // NULL = keine
void nwn_suchen(nwn_t *n, bool an);                 // an: Liste leeren und sammeln. aus: die Liste bleibt stehen
void nwn_messen(nwn_t *n);                          // Zähler auf null
void nwn_rein(nwn_t *n, nww_t *w, int64_t ms, const uint8_t mac[6], const uint8_t *d, int l, int8_t rssi);   // ein empfangenes Paket
void nwn_takt(nwn_t *n, nww_t *w, int64_t ms);      // Befehle von w holen, wiederholen
bool nwn_aus(nwn_t *n, nwn_paket_t *p);             // nächstes zu sendendes Paket

void nwn_mac_text(char z[18], const uint8_t mac[6]);
bool nwn_mac_lesen(const char *t, uint8_t mac[6]);  // nur „AA:BB:CC:DD:EE:FF“, keine Gruppenadresse

#ifdef __cplusplus
}
#endif
