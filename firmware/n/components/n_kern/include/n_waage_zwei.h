// Zweite Waage: wiegt vor dem Bezug das Kaffeemehl im Siebträger (Brew Ratio). Hier steckt, wann sie gebraucht wird und was von ihren
// Werten zu halten ist, ohne Netz und ohne Hardware. Verbindung und Einrichtung: main/waage_zwei.c.
//
// Sie ist nur verbunden, solange jemand „Dosis“ offen hat (App oder Display) oder der geführte Kaffee läuft (n_brauen.h): Das schont ihren
// Akku. Es läuft über nwz_wiegen und von selbst ab. Mit „Hebel hoch“, im Standby und ohne Hauptplatine ist Schluss, und hat die Rocket sie
// eingeschaltet, schaltet sie sie vorher aus. Der Bezug kennt sie nicht: Ihre Werte gehen nie an n_waage.h.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "n_waage_kern.h"
#include "n_waage_ws.h"
#include "n_waage_stand.h"
#include "n_waage_akku.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NWZ_WIEGEN_MS 6000            // so lange bleibt sie nach der letzten Anfrage der App verbunden
#define NWZ_AUS_MS 1500               // so lange hält „aus“ die Verbindung höchstens noch
#define NWZ_WERTE 24
#define NWZ_LEER_MIN_CG 5000          // leichter ist kein Siebträger
#define NWZ_LEER_MAX_CG 200000

typedef struct {
    int64_t bis;                      // Ende des Wiegens, 0 = niemand wiegt
    int32_t leer_cg;                  // Siebträger ohne Kaffee, 0 = nicht gewogen
    struct { int64_t ms; int32_t cg; } wert[NWZ_WERTE];   // Ring der letzten Gewichte
    uint8_t n, i;
    bool aus;                         // sie meldet: ausgeschaltet
    bool an;                          // die Rocket hat sie eingeschaltet
    int64_t aus_ms;                   // „aus“ ist unterwegs seit, 0 = nein
} nwz_t;

void nwz_an(nwz_t *z);                                                     // „an“ ist bestellt
void nwz_schluss(nwz_t *z);                                                // niemand wiegt mehr
bool nwz_ausschalten(nwz_t *z, int64_t ms, nww_t *w);                      // statt zu trennen: true = noch verbunden bleiben, „aus“ ist unterwegs
void nwz_wiegen(nwz_t *z, int64_t ms);                                     // jemand will das Gewicht sehen (App oder Display)
bool nwz_gebraucht(const nwz_t *z, int64_t ms, const nwk_maschine_t *m);   // verbinden oder verbunden bleiben
void nwz_leeren(nwz_t *z);                                                 // neue Verbindung: alte Werte zählen nicht
void nwz_meldung(nwz_t *z, const nww_meldung_t *q);
bool nwz_brutto(const nwz_t *z, int64_t ms, int32_t *cg);                  // false = kein frisches Gewicht
bool nwz_ruhig(const nwz_t *z, int64_t ms);                                // steht still, darf übernommen werden
nwz_lage_t nwz_lage(bool eingerichtet, const char *zustand, bool aus);      // zustand wie in der App: „ruht“, „verbindet“, „verbunden“ oder ein Grund
nwz_grund_t nwz_leer_wiegen(const nwz_t *z, int64_t ms, int32_t *cg);      // was gerade darauf steht, ist der leere Siebträger
bool nwz_leer_von_hand(double g, int32_t *cg);                             // Leergewicht eingetragen statt gewogen; false = kann nicht sein
int32_t nwz_netto(const nwz_t *z, int32_t brutto_cg);                      // Kaffee ohne Siebträger

// Antwortet sie nicht: Pause bis zum nächsten Versuch, und ob dafür ihr Name neu aufgelöst wird (sonst gilt die letzte Adresse)
uint32_t nwz_pause_ms(uint32_t vergebens);
bool nwz_name_fragen(bool adresse, uint32_t vergebens);

#ifdef __cplusplus
}
#endif
