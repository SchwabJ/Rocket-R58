// MQTT für Home Assistant und Homebridge (mqtt_n.c; Themen und Automat: components/n_kern/include/n_mqtt.h).
#pragma once
#include <stdbool.h>

#include "esp_http_server.h"
#include "n_mqtt.h"

#ifdef __cplusplus
extern "C" {
#endif

void mqtt_start(void);                    // nach muehle_start, vor web_start
void mqtt_web(httpd_handle_t server);     // aus web_start, vor den allgemeinen Wegen: /api/v1/mqtt

// ------------------------------------------------------------------ Steckdose der Mühle über MQTT (Typ „mqtt“)
// Alle Aufrufe kehren sofort zurück; gesendet und gehorcht wird in der MQTT-Aufgabe. Sie fassen die Kern-Sperre nicht an.
void mqtt_dose_setzen(const nmq_dose_t *d);   // Themen übernehmen und abonnieren, NULL = keine Dose
bool mqtt_bereit(void);                       // mit dem Server verbunden
bool mqtt_dose_schalten(bool an);             // false = keine Dose oder nicht verbunden; verfällt nach NMQ_BEFEHL_MS
int mqtt_dose_stand(void);                    // 0 aus, 1 an, -1 unbekannt (auch nach dem Trennen)

// Schaltet die Mühle so wie ein Befehl der App. Hier nur schwach vorbelegt (false), muehle.c liefert sie
bool muehle_mqtt_schalten(bool an);

#ifdef __cplusplus
}
#endif
