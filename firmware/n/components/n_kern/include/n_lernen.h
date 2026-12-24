// Selbstlernender Regler, Rechenteil: Aus Temperatur und wirklicher Stellgröße eines Kessels sein Verhalten bestimmen (Heiztempo,
// Verzug, Haltebedarf) und daraus Kp, Ki, Kd. Ohne Kern und ohne Hardware prüfbar (test/lernen_test.c mit echten Messungen).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NLN_TAKT_MS 500                // Abstand der Messwerte
#define NLN_MAX 1200                   // 10 min

typedef struct {
    float tempo;                       // K/s bei voller Leistung
    float verzug;                      // s, bis die Wärme am Fühler ankommt
    float halten;                      // % Leistung, um die Temperatur zu halten
    float fehler;                      // mittlere Abweichung zwischen Messung und Modell in K
} nln_modell_t;

// Raster über Totzeit und Glättung, je Schritt ein Punkt: Der Kern rechnet zwischen seinen Takten, ohne zu stocken
typedef struct {
    const int16_t *t;                  // 0,01 °C
    const uint8_t *u;                  // %
    int n, punkt, tot, spanne;
    int kante;                         // bester Punkt liegt am Rand des Rasters
    nln_modell_t m;
} nln_rechner_t;

void nln_rechnen_start(nln_rechner_t *r, const int16_t *t, const uint8_t *u, int n);
bool nln_rechnen(nln_rechner_t *r);    // true = fertig
bool nln_brauchbar(const nln_rechner_t *r);   // nach dem Ende: Ist das Modell belastbar?

// Kp, Ki, Kd × 1000 wie die Einstellungen der Platine. false = Modell unbrauchbar, pid bleibt unberührt
bool nln_regler(const nln_modell_t *m, int32_t pid[3]);

#ifdef __cplusplus
}
#endif
