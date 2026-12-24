// REST für die Originalplatine mit eigener Software: /api/v1/platine/{diagnose,fehler,service,takt,einrichtung}. Plattformneutral, alles
// unter der Kern-Sperre. Antworten Feld für Feld wie docs/plans/2026-12-22-api-platine.json (test/api_platine_test.c vergleicht beides).
//
// Vier Aufgaben:
//   Fehler       F01 bis F27 aus dem STATUS und 101 bis 107, die nur der ESP sieht, mit Anzahl, Zeitpunkt und Verlauf. Dauerhaft in den
//                Einstellungen (NVS, Schlüssel „platine“): Ein Schreibvorgang gilt ganz oder gar nicht, auch bei Stromausfall
//   Diagnose     STATUS, ROH, DIAG und Taktmessung in Klartext
//   Service      Ausgänge einzeln schalten. Ob es erlaubt ist, entscheidet allein der Kern auf der Platine. Hier kommt nur dazu: AUS wird
//                wiederholt, bis die Platine es bestätigt, und jeder Ausgang geht nach seiner Zeit aus, auch wenn der Client weg ist
//   Einrichtung  Assistent für den ersten Start. Erst wenn Fühler, Wasser, Ausgänge und Zuordnung bestanden sind, schreibt er
//                kennlinie_belegt = 1, vorher heizt und füllt die Platine nicht
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_kern.h"
#include "rr_protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

struct cJSON;

// Leben, Laden, Sichern: hängen an den gleichnamigen Stellen von n_diag.c
void npl_neu(n_kern_t *k);
void npl_frei(n_kern_t *k);
void npl_laden(n_kern_t *k, const struct cJSON *dat);        // dat = alle Einstellungen, NULL = keine gespeichert
void npl_json_speichern(n_kern_t *k, n_json_t *j);           // in das offene Objekt der Einstellungen
bool npl_speichern_noetig(n_kern_t *k);
bool npl_ungesichert(const n_kern_t *k);                     // vor einem geplanten Neustart sichern?

void npl_status(n_kern_t *k, const rr_status_t *s);          // jeder STATUS (100 ms)
void npl_schritt(n_kern_t *k, int64_t ms);                   // jeder Takt des Kerns, auch ohne Verbindung zur Platine

// pfad ohne /api/v1/; -1 = nicht von hier. quelle wie bei n_kern_api
int npl_api(n_kern_t *k, const char *pfad, bool get, bool post, const char *quelle, const struct cJSON *b, n_json_t *aus);
// Schaltet diese Anfrage nur etwas ab (Service oder Ausgang aus)? Dann gilt sie auch bei Sperre und im sicheren Modus
bool npl_nur_aus(const char *pfad, const struct cJSON *b);
// Antwort auf einen Auftrag aus platine/*: -1 = nicht von hier, 0 = läuft noch, sonst HTTP-Status
int npl_job_antwort(n_kern_t *k, uint32_t id, n_json_t *aus);

// Von der Plattform: Einstellungen ließen sich nicht sichern (true) oder wieder sichern (false). Fehler 107
void npl_speicher_melden(n_kern_t *k, bool gestoert);

#ifdef __cplusplus
}
#endif
