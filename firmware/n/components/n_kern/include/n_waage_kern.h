// Waage im Kern: woher die Werte kommen, wann ein Bezug enden soll, Logbuch und REST (n_waage_kern.c). Gerechnet wird in n_waage.c.
// Werte kommen von der Funkwaage (main/waage_ws.c) oder von der Waage der Ersatzplatine (STATUS). Eine eingerichtete Funkwaage geht vor.
// Alle Aufrufe unter der Kern-Sperre. „mono_ms“ ist dieselbe Uhr wie bei n_regel_schritt (läuft gleichmäßig, nicht die Wanduhr).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "n_kern.h"
#include "n_waage.h"
#include "n_waage_akku.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {                     // vom Treiber, nur zum Anzeigen
    bool eingerichtet, verbunden;
    char adresse[16];                // leer = über den Namen gesucht
    char modell[24];
    int8_t rssi;                     // Empfang an der Waage, 0 = unbekannt
    bool schlaeft;                   // verbunden, aber ausgeschaltet, obwohl sie das nicht selbst meldet (HDS)
    char eigen[65];                  // selbst vergebener Name (NBR_NAME), leer = keiner
} nwk_netz_t;

typedef struct {                     // was der Treiber zum Ein- und Ausschalten braucht
    bool bekannt;                    // Verbindung zur Hauptplatine steht
    bool standby, hebel, bezug;
    bool misst;                      // n_waage_bezug(): läuft oder tropft noch nach
    uint8_t aus_nach_min;            // waage.aus_nach_min, 0 = nur mit dem Standby
    bool ratio;                      // das Rezept endet nach Brew Ratio: Die gewogene Dosis bestimmt das Ziel
    bool ohne;                       // das Rezept endet nicht nach Gewicht: Der Hebel schaltet sie nicht ein
} nwk_maschine_t;

void n_waage_netz(n_kern_t *k, const nwk_netz_t *n);
void n_waage_probe(n_kern_t *k, int64_t mono_ms, const nwg_probe_t *p);
void n_waage_tara(n_kern_t *k, int64_t mono_ms, bool sprung);        // die Waage meldet: tariert. sprung: der nächste Wert ist der erste danach
void n_waage_an(n_kern_t *k, int neustart, int rest_s);              // Antwort auf „an“, nur fürs Logbuch. −1 = nicht genannt
bool n_waage_maschine(n_kern_t *k, nwk_maschine_t *m);         // false = Zustand der Maschine unbekannt
const char *n_waage_eigener_name(const n_kern_t *k);       // leer = keiner oder keine Waage eingerichtet
// Akku je Waage (n_waage_akku.h, main/waage_ws.c und waage_zwei.c). Warnung: zwei Meldungen „fast leer“ und die Regel an
void n_waage_akku_setzen(n_kern_t *k, nwk_waage_t w, const nwz_akku_t *a);
bool n_waage_akku_warnung(const n_kern_t *k, nwk_waage_t w);
uint8_t nwk_sieb(n_kern_t *k, uint16_t *soll_dg);                    // Siebträger des aktiven Rezepts (nbr_sieb_t.id), 0 = keiner; dazu sein Kaffeemehl
bool nwk_dosis_passt(n_kern_t *k, double g);                         // nahe genug an der Dosis des aktiven Rezepts
const char *nwk_dosis(n_kern_t *k, double g);                        // gewogenes Kaffeemehl für den nächsten Kaffee, NAN = wieder das eingestellte. NULL oder warum nicht
bool n_waage_bezug(const n_kern_t *k);                               // Bezug läuft oder tropft noch nach: jetzt nicht tarieren

#ifdef __cplusplus
}
#endif
