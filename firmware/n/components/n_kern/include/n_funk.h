// Funk des ESP: wann das WLAN ohne Stromsparen läuft, wann Bluetooth aus ist (main/matter_n.cpp), und wie lange die Werte der Waage
// unterwegs sind (n_waage_kern.c). Plattformunabhängig, Tests: test/funk_test.c
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool bereit;                     // Matter läuft. Vorher ist Bluetooth zwar auch aus, geht aber gleich an
    bool bt_an;                      // der Bluetooth-Controller läuft
    bool bt_soll_aus;                // Regel funk.bluetooth = aus
    bool selbst_aus;                 // seit dem Start wegen dieser Regel beendet
    bool gekoppelt;
    bool koppelt;                    // gerade läuft eine Kopplung
    bool fremd;                      // CNP oder das Anlernen der Mühle hat das WLAN (funk_fremd)
    bool ruhe;                       // Standby und Hebel unten. Fehlt die Verbindung zur Hauptplatine, gilt es nicht
} nfk_lage_t;

typedef enum { NFK_NICHTS, NFK_BT_AUS, NFK_NEUSTART } nfk_tat_t;

// WLAN ohne Stromsparen, gespart wird nur im Standby. Mit laufendem Bluetooth geht es nicht: Beide teilen sich die Antenne
bool nfk_dauernd(const nfk_lage_t *l);
// Beendetes Bluetooth kommt nur mit einem Neustart zurück (sein Speicher ist weg). Der Neustart ist nur nötig, solange niemand gekoppelt ist
nfk_tat_t nfk_tat(const nfk_lage_t *l);

// Verzug der Waage in einem Bezug: Ankunft minus Uhr der Waage, bezogen auf den schnellsten Wert dieses Bezugs
#define NFK_FACH_MS 20
#define NFK_FAECHER 256              // −1 s bis +4,1 s um den ersten Wert
typedef struct {
    uint32_t start, n, waage_vor;
    int64_t waage_ms;                // Uhr der Waage über ihren Überlauf hinweg
    int64_t erster, kleinster, groesster, zuletzt;
    int32_t pause_ms;                // längste Zeit ohne Wert
    uint16_t fach[NFK_FAECHER];
} nfk_verzug_t;
void nfk_verzug_neu(nfk_verzug_t *v);
void nfk_verzug_wert(nfk_verzug_t *v, int64_t jetzt, uint32_t start, uint32_t waage_ms);
bool nfk_verzug(const nfk_verzug_t *v, int *p95_ms, int *hoechstens_ms);   // false = zu wenig Werte

#ifdef __cplusplus
}
#endif
