// Zweite Waage: wiegt vor dem Bezug das Kaffeemehl im Siebträger (Brew Ratio). Hier steckt, wann sie gebraucht wird und was von ihren
// Werten zu halten ist, ohne Netz und ohne Hardware. Verbindung und Einrichtung: main/waage_zwei.c.
//
// Sie ist nur verbunden, solange jemand in der App das Blatt „Dosis“ offen hat (nwz_wiegen, läuft von selbst ab). Mit „Hebel hoch“, im
// Standby und ohne Hauptplatine ist Schluss. Der Bezug kennt sie nicht: Ihre Werte gehen nie an n_waage.h, und der Hebel schaltet sie nie.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "n_waage_kern.h"
#include "n_waage_ws.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NWZ_WIEGEN_MS 6000            // so lange bleibt sie nach der letzten Anfrage der App verbunden
#define NWZ_WERTE 24
#define NWZ_LEER_MIN_CG 5000          // leichter ist kein Siebträger
#define NWZ_LEER_MAX_CG 200000

typedef struct {
    int64_t bis;                      // Ende des Wiegens, 0 = niemand wiegt
    int32_t leer_cg;                  // Siebträger ohne Kaffee, 0 = nicht gewogen
    struct { int64_t ms; int32_t cg; } wert[NWZ_WERTE];   // Ring der letzten Gewichte
    uint8_t n, i;
    bool aus;                         // sie meldet: ausgeschaltet
} nwz_t;

void nwz_wiegen(nwz_t *z, int64_t ms);                                     // die App fragt nach dem Gewicht
bool nwz_gebraucht(const nwz_t *z, int64_t ms, const nwk_maschine_t *m);   // verbinden oder verbunden bleiben
void nwz_leeren(nwz_t *z);                                                 // neue Verbindung: alte Werte zählen nicht
void nwz_meldung(nwz_t *z, const nww_meldung_t *q);
bool nwz_brutto(const nwz_t *z, int64_t ms, int32_t *cg);                  // false = kein frisches Gewicht
bool nwz_ruhig(const nwz_t *z, int64_t ms);                                // steht still, darf übernommen werden
bool nwz_leer_von_hand(double g, int32_t *cg);                             // Leergewicht eingetragen statt gewogen; false = kann nicht sein
int32_t nwz_netto(const nwz_t *z, int32_t brutto_cg);                      // Kaffee ohne Siebträger

#ifdef __cplusplus
}
#endif
