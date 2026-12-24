// Selbstlernender Regler der Originalplatine: misst jeden Kessel, rechnet Kp, Ki, Kd (n_lernen.h) und trägt sie ein.
//   Auf Knopfdruck: Soll um wenige Kelvin senken und zurück, dabei messen. Nie über das Soll. Danach kurz Standby (nur dort nimmt die
//   Platine Reglerwerte an), wieder ein, 3 min prüfen; schwingt es, kommen die alten Werte zurück.
//   Von selbst (Grundeinstellung): jedes Aufheizen auswerten. Erst wenn drei zueinander passen und die Werte deutlich abweichen, wird
//   nachgeführt, beim nächsten Standby. Die Vorsteuerung lernt aus jedem Bezug ab 15 s.
// REST: GET und POST platine/lernen, Beispiele in docs/plans/2026-12-22-api-platine.json. Eingehängt neben n_api_platine.c.
#pragma once
#include "n_kern.h"
#include "n_json.h"
#include "n_lernen.h"
#include "rr_protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

struct cJSON;

void nla_neu(n_kern_t *k);
void nla_frei(n_kern_t *k);
void nla_laden(n_kern_t *k, const struct cJSON *dat);
void nla_json_speichern(n_kern_t *k, n_json_t *j);
void nla_status(n_kern_t *k, const rr_status_t *s);          // jeder STATUS (100 ms)
void nla_schritt(n_kern_t *k, int64_t ms);                   // jeder Takt des Kerns
const nln_modell_t *nla_modell(const n_kern_t *k, int kessel);   // 0 Kaffee, 1 Dampf. NULL = noch nichts gelernt
int nla_get(n_kern_t *k, n_json_t *aus);
int nla_post(n_kern_t *k, const char *quelle, const struct cJSON *b, n_json_t *aus);

#ifdef __cplusplus
}
#endif
