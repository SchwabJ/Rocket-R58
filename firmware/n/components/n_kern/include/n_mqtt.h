// MQTT für Home Assistant und Homebridge: Themen, Nachrichten, Automat. Plattformneutral.
// Zwei Teile: n_mqtt.c kennt weder n_kern noch Netz, n_mqtt_kern.c liest den Stand aus dem Kern und stellt Absichten.
// Netz, Ablage und REST: main/mqtt_n.c.
//
// Quellen:
//   Discovery  https://www.home-assistant.io/integrations/mqtt/ (Abschnitt MQTT Discovery: eine Nachricht je Teil unter
//              <präfix>/<komponente>/<object_id>/config, object_id = unique_id, Entfernen mit leerer behaltener Nachricht,
//              Geburtsmeldung „online“ auf homeassistant/status)
//   Schalter   https://www.home-assistant.io/integrations/switch.mqtt/
//   Zahl       https://www.home-assistant.io/integrations/number.mqtt/   (min/max Standard 1/100, deshalb immer mitgesendet)
//   Sensor     https://www.home-assistant.io/integrations/sensor.mqtt/   („None“ = unbekannt)
//   Binär      https://www.home-assistant.io/integrations/binary_sensor.mqtt/
//   Homebridge https://github.com/arachnetech/homebridge-mqttthing/blob/master/docs/Accessories.md (true/false, Zahlen mit
//              höchstens einer Nachkommastelle)
//
// Regeln:
//   - MQTT ist ab Werk aus. Nichts ist auf eine bestimmte Anlage zugeschnitten: Server, Basisthema, Präfix und Name sind
//     einstellbar, die Kennung kommt aus der MAC.
//   - Befehle sind Absichten der Quelle „mqtt“ (nk_absicht, gleiche Prüfungen und Sperren wie die App).
//   - Behaltene Befehle (retain) verfallen: Beim Verbinden schaltet nichts von allein ein. Je Befehlsart gilt der neueste,
//     er verfällt nach NMQ_BEFEHL_MS und beim Trennen.
//   - Unveränderte Werte werden nicht wiederholt. Nach einem Befehl geht der wirkliche Stand erzwungen hinaus (Ablehnung:
//     sofort, Annahme: wenn die Absicht endet), damit kein Schalter auf dem Wunsch stehen bleibt.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NMQ_SERVER_MAX 64
#define NMQ_BENUTZER_MAX 65
#define NMQ_PASSWORT_MAX 129
#define NMQ_BASIS_MAX 48
#define NMQ_PRAEFIX_MAX 32
#define NMQ_NAME_MAX 33
#define NMQ_THEMA_MAX 128
#define NMQ_TEXT_MAX 768              // eine Discovery-Nachricht
#define NMQ_BEFEHL_MS 5000            // so lange wartet ein Befehl auf den Kern
#define NMQ_IST_ABSTAND_MS 5000       // Ist-Temperaturen höchstens so oft
#define NMQ_PORT 1883
#define NMQ_PORT_TLS 8883
#define NMQ_UNBEKANNT (-1)
#define NMQ_FEHLT (-2)                // Teil gibt es hier nicht (Mühle ohne Steckdose)

typedef struct {
    char server[NMQ_SERVER_MAX];      // IPv4-Adresse oder Name, „“ = nicht eingerichtet
    uint16_t port;                    // 0 = Standard (1883, mit TLS 8883)
    bool tls;
    char benutzer[NMQ_BENUTZER_MAX];
    char passwort[NMQ_PASSWORT_MAX];
    char basis[NMQ_BASIS_MAX];        // Wurzel aller Themen
    char praefix[NMQ_PRAEFIX_MAX];    // Discovery-Präfix, Standard „homeassistant“
    bool discovery;
    char name[NMQ_NAME_MAX];          // Gerätename in Home Assistant
} nmq_konfig_t;

// ------------------------------------------------------------------ Eingaben
typedef enum { NMQ_S_UNGUELTIG = 0, NMQ_S_IP, NMQ_S_HEIMNAME, NMQ_S_FREMDNAME } nmq_server_t;
nmq_server_t nmq_server_art(const char *server);   // Heimname: ohne Punkt oder .local, .lan, .fritz.box, .home.arpa, …
// Darf ohne TLS dorthin verbunden werden? IPv4 nur im eigenen Netz. Ein Heimname ja, die Plattform prüft dann die aufgelöste
// Adresse mit NMQ_S_IP. Ein fremder Name nie.
bool nmq_klartext_erlaubt(const char *server, const uint8_t eigene[4], const uint8_t maske[4]);
bool nmq_thema_gueltig(const char *t);             // druckbares ASCII, ohne + # und Leerzeichen, keine leere Ebene, kein $
void nmq_vorgaben(nmq_konfig_t *k, const char *kennung);   // Basis „rocket_<kennung>“, Präfix, Name, Discovery an
// NULL = in Ordnung, sonst der Name des Felds. Leerer Server = nicht eingerichtet (in Ordnung).
const char *nmq_pruefen(const nmq_konfig_t *k);
uint16_t nmq_port(const nmq_konfig_t *k);

// ------------------------------------------------------------------ Teile (Entitäten)
typedef enum {
    NMQ_E_MASCHINE = 0,   // switch
    NMQ_E_KAFFEE_SOLL,    // number
    NMQ_E_DAMPF_SOLL,     // number
    NMQ_E_DAMPFKESSEL,    // switch
    NMQ_E_MUEHLE,         // switch
    NMQ_E_KAFFEE_IST,     // sensor
    NMQ_E_DAMPF_IST,      // sensor
    NMQ_E_ZUSTAND,        // sensor
    NMQ_E_BEREIT,         // binary_sensor
    NMQ_E_FEHLER,         // sensor (Text)
    NMQ_E_FEHLER_AKTIV,   // binary_sensor
    NMQ_E_SHOT,           // sensor
    NMQ_E_LEISTUNG,       // sensor, W (Originalplatine: geschätzt)
    NMQ_E_ENERGIE,        // sensor, kWh, zählt nur aufwärts
    NMQ_E_ANZAHL
} nmq_e_t;

typedef struct {
    int8_t maschine, bereit, dampfkessel, fehler_aktiv;   // 0, 1, NMQ_UNBEKANNT
    int8_t muehle;                                        // auch NMQ_FEHLT
    bool fahrenheit;                                      // Originalsoftware in °F: Sollwerte nicht einstellbar
    double kaffee_soll, dampf_soll, kaffee_ist, dampf_ist, shot_s;   // NAN = unbekannt
    double leistung_w, energie_kwh;
    int16_t kaffee_lo, kaffee_hi, dampf_lo, dampf_hi;     // was die Maschine jetzt annimmt
    char zustand[12];                                     // „“ = unbekannt
    char fehler[128];                                     // „“ = unbekannt; Nummer und ganzer Text
} nmq_stand_t;
void nmq_stand_leer(nmq_stand_t *s);

bool nmq_gibt(nmq_e_t e, const nmq_stand_t *s);
bool nmq_hat_befehl(nmq_e_t e);
const char *nmq_objekt(nmq_e_t e);                 // „maschine“, „kaffee_soll“ …
void nmq_wert_text(nmq_e_t e, const nmq_stand_t *s, char *aus, size_t max);   // true/false, Zahl, Text, „None“
// Themen: <basis>/<objekt>, <basis>/<objekt>/set, <basis>/status, <präfix>/<komponente>/r58_<kennung>_<objekt>/config
void nmq_thema_stand(const nmq_konfig_t *k, nmq_e_t e, char *aus, size_t max);
void nmq_thema_befehl(const nmq_konfig_t *k, nmq_e_t e, char *aus, size_t max);
void nmq_thema_status(const nmq_konfig_t *k, char *aus, size_t max);
void nmq_thema_discovery(const nmq_konfig_t *k, const char *kennung, nmq_e_t e, char *aus, size_t max);
// JSON der Discovery. Rückgabe Länge, 0 = passt nicht. sw = Version der Firmware
size_t nmq_discovery(const nmq_konfig_t *k, const char *kennung, const char *sw, nmq_e_t e, const nmq_stand_t *s, char *aus,
                     size_t max);

// ------------------------------------------------------------------ Automat
typedef struct {
    char thema[NMQ_THEMA_MAX + 16];
    char text[NMQ_TEXT_MAX];          // „“ = leere Nachricht (entfernen)
    bool retain;
    // innen: für nmq_gesendet
    uint8_t art, e;
    uint32_t hash, stand;
} nmq_nachricht_t;

typedef struct {
    bool verbunden;
    uint32_t stand;                   // zählt Verbindungen und erzwungene Wiederholungen
    bool online_gesendet;
    uint32_t disc[NMQ_E_ANZAHL];      // Prüfsumme der zuletzt gesendeten Discovery, 0 = offen
    uint32_t wert[NMQ_E_ANZAHL];      // ebenso der Stand
    int64_t wert_ms[NMQ_E_ANZAHL];
    struct { bool da; double wert; int64_t ms; } befehl[NMQ_E_ANZAHL];
    uint16_t offen[NMQ_E_ANZAHL];     // Absicht, deren Ende abgewartet wird, 0 = keine
} nmq_t;

void nmq_init(nmq_t *m);
void nmq_verbunden(nmq_t *m);         // alles neu senden
void nmq_getrennt(nmq_t *m);          // wartende Befehle verfallen
// Eine empfangene Nachricht (Thema und Daten ohne Abschluss-0). Behaltene Befehle, Bruchstücke und alles Unverständliche
// verfallen. true = angenommen (Befehl gemerkt oder Geburtsmeldung)
bool nmq_empfang(nmq_t *m, const nmq_konfig_t *k, int64_t ms, const char *thema, size_t thema_n, const char *daten, size_t n,
                 bool retain, size_t versatz, size_t gesamt);
bool nmq_befehl_holen(nmq_t *m, int64_t ms, nmq_e_t *e, double *wert);   // abgelaufene verfallen
void nmq_erneut(nmq_t *m, nmq_e_t e); // diesen Stand noch einmal senden
// Nächste fällige Nachricht: Discovery, dann Stände, zuletzt „online“. false = nichts zu tun
bool nmq_naechste(nmq_t *m, const nmq_konfig_t *k, const char *kennung, const char *sw, const nmq_stand_t *s, int64_t ms,
                  nmq_nachricht_t *aus);
void nmq_gesendet(nmq_t *m, const nmq_nachricht_t *n, int64_t ms);
// Beim Entfernen: i = 0, 1, … bis false. Leere Discovery und Stände, zuletzt „offline“
bool nmq_abmelden(const nmq_konfig_t *k, const char *kennung, int i, nmq_nachricht_t *aus);

// ------------------------------------------------------------------ Steckdose der Mühle über MQTT (Typ „mqtt“)
// Nur die Schnittstelle: n_muehle.* bindet sie ein. Senden und Horchen: main/mqtt_n.h
typedef struct {
    char thema_ein[NMQ_THEMA_MAX], text_ein[33];
    char thema_aus[NMQ_THEMA_MAX], text_aus[33];
    char thema_stand[NMQ_THEMA_MAX], stand_ein[33], stand_aus[33];   // thema_stand „“ = kein Rückkanal
} nmq_dose_t;
bool nmq_dose_gueltig(const nmq_dose_t *d);
void nmq_dose_befehl(const nmq_dose_t *d, bool an, const char **thema, const char **text);
bool nmq_dose_im_kreis(const nmq_dose_t *d, const nmq_konfig_t *k);   // schaltet über die eigenen Befehlsthemen: nie senden
int nmq_dose_stand(const nmq_dose_t *d, const char *thema, size_t thema_n, const char *daten, size_t n);   // -1 = sagt nichts

// ------------------------------------------------------------------ aus dem Kern (n_mqtt_kern.c), unter der Kern-Sperre
struct n_kern;
void nmq_kern_stand(const struct n_kern *k, nmq_stand_t *s);   // muehle bleibt NMQ_FEHLT, die setzt die Plattform
// Befehl als Absicht der Quelle „mqtt“. Rückgabe wie n_kern_api (202 angenommen, 400/404/409 abgelehnt, mit Grund und
// Journaleintrag). absicht = Nummer, 0 = keine. Mühle ist keine Absicht: 404
int nmq_kern_befehl(struct n_kern *k, nmq_e_t e, double wert, char *grund, size_t max, uint16_t *absicht);
bool nmq_kern_beendet(const struct n_kern *k, uint16_t absicht);   // nicht mehr ausstehend

#ifdef __cplusplus
}
#endif
