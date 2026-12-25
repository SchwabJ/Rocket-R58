// Meross-Steckdose ohne Konto anlernen. Plattformneutral: Funk, Netz, Zeit und Krypto sind Rückrufe (main/muehle_anlernen.c).
//
// Der ESP sucht das offene Einrichtungsnetz der Steckdose („Meross_…“) noch aus dem Heimnetz heraus, wechselt kurz hinein, gibt ihr einen
// eigenen zufälligen Schlüssel und das WLAN, das er selbst benutzt, geht zurück und findet sie dort über ihre Hardwareadresse.
//
// Reihenfolge, damit ein Abbruch möglichst nichts verändert: lesen (All, Ability), Schlüsseltausch, WifiList, Uhr, Config.Key, zuletzt
// Config.Wifi. Vor Config.Key ist der neue Schlüssel gespeichert (vormerken): Sonst sperrte ein Neustart mittendrin die Steckdose aus.
// Geschaltet wird nie.
//
// Belege, nur für das Protokoll (kein Code übernommen):
//   github.com/bytespider/Meross (ISC), PAIRING.md, TESTED_DEVICES.md, packages/lib/src: Ablauf, Felder von Config.Key, Config.Wifi, Config.WifiX,
//     Encrypt.ECDHE; geprüft dort an MSS110 7.3.46, MSS310 2.1.16, MSH300 4.1.26, MSH300HK 5.5.29. MSS210 nur aus Nutzerberichten
//   github.com/arandall/meross, doc/protocol.md: Eine Steckdose im Einrichtungsmodus prüft die Unterschrift nicht. Nach Config.Wifi startet
//     sie neu, bei einem Fehler wartet sie wieder auf die Einrichtung
//   - Config.Wifi: ssid und password in Base64. Config.WifiX (wenn sie es anbietet): password zuvor mit AES-256-CBC verschlüsselt,
//     Schlüssel = MD5 in Hex von type + uuid + macAddress aus System.All, Startwert 16-mal „0“, mit Nullen aufgefüllt
//   - bssid, channel, encryption und cipher unverändert aus ihrer eigenen WLAN-Liste. SSIDs stehen dort in Base64 oder als Text
//   - Encrypt.ECDHE (wenn sie es anbietet): P-256, danach sind alle Nachrichten verschlüsselt mit MD5 in Hex des gemeinsamen Geheimnisses
//   - Config.Key verlangt einen MQTT-Server, sie spricht nur TLS mit ihm. Wir haben keinen: Sie bekommt unsere eigene Adresse, dort hört
//     auf dem Port niemand zu, und nichts geht ins Internet
// Ohne erreichbaren Server: github.com/krahabb/meross_lan, Issue 276 (MSS210) und Discussion 63 (MSG100): HTTP geht weiter, die LED
//   blinkt dauernd grün. Issue 508 (MSS305): nach Tagen ohne Internet keine Antwort mehr, vermutet wird die Uhr. Darum bekommt sie die Zeit.
#pragma once
#include "n_json.h"
#include "n_muehle.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NMA_ADRESSE "10.10.10.1"                   // die Steckdose in ihrem eigenen Netz
#define NMA_MQTT_PORT 8883
#define NMA_FUNK_MS 75000                          // so lange höchstens fort, main holt den ESP nach 90 s in jedem Fall zurück
#define NMA_HEIM_MS 60000                          // Warten auf das Heimnetz
#define NMA_FINDEN_MS 150000                       // danach suchen
#define NMA_OFFEN_AB_MS 60000                      // ab dann nachsehen, ob sie wieder auf die Einrichtung wartet
#define NMA_FRIST_MS 5000                          // je Anfrage
#define NMA_NETZE_MAX 8

typedef enum {
    NMA_OK = 0,
    NMA_KEINE_DOSE,                                // kein Netz „Meross_…“ in der Nähe
    NMA_BELEGT,                                    // Bezug, Update … (main)
    NMA_VERBINDEN,                                 // Einrichtungsnetz nicht erreicht
    NMA_DOSE,                                      // die Steckdose antwortet nicht oder unverständlich
    NMA_KANN_NICHT,                                // sie lässt sich so nicht einrichten (etwa nur Matter)
    NMA_WLAN_FEHLT,                                // sie sieht unser WLAN nicht (2,4 GHz, Reichweite)
    NMA_ABGELEHNT,                                 // Schlüssel oder WLAN nicht angenommen
    NMA_FRIST,
    NMA_HEIM,                                      // der ESP ist (noch) nicht zurück im Heimnetz
    NMA_NICHT_GEFUNDEN,                            // eingerichtet, aber im Heimnetz nicht zu sehen
    NMA_WIEDER_OFFEN,                              // sie wartet wieder auf die Einrichtung: das WLAN hat sie nicht angenommen
    NMA_SCHLUESSEL,                                // sie ist da, unterschreibt aber nicht mit unserem Schlüssel
    NMA_SPEICHER
} nma_ergebnis_t;
const char *nma_text(nma_ergebnis_t e);            // Code für die API: „keine_dose“, „wlan_fehlt“ …

typedef enum {
    NMA_S_AUS = 0,
    NMA_S_SUCHT,                                   // nach dem Einrichtungsnetz, noch im Heimnetz
    NMA_S_WAHL,                                    // mehrere: Der Nutzer wählt
    NMA_S_GLEICH,                                  // verlässt gleich das WLAN (die App fragt noch einmal)
    NMA_S_DORT,                                    // im Netz der Steckdose
    NMA_S_ZURUECK,
    NMA_S_FINDET,
    NMA_S_FERTIG,
    NMA_S_FEHLER
} nma_schritt_t;
const char *nma_schritt_text(nma_schritt_t s);
bool nma_laeuft(nma_schritt_t s);

typedef struct {
    char ssid[33];
    uint8_t bssid[6];
    uint8_t kanal;
    int8_t rssi;
    bool offen;
    bool verborgen;                                // sendet keinen Namen: ssid ist vermutet und muss erst gezielt gefunden werden
} nma_netz_t;
// Nur offene Netze, deren Name mit „Meross_“ beginnt, das stärkste zuerst, jeder Name einmal (vorrangig mit Hardwareadresse
// von Meross). Manche Modelle mit HomeKit senden keinen
// Namen (PAIRING.md): Bei einer Hardwareadresse von Meross vermutet nma_vermuten „Meross_SW_“ + letzte vier Stellen, dann wird gezielt
// gesucht. So heißen sie in den Berichten (Meross_SW_C643, und Meross_MG_F72D zur Adresse …f7:2d)
bool nma_netz_ok(const char *ssid);
int nma_netze(nma_netz_t *n, int anzahl);          // an Ort und Stelle, Rückgabe neue Anzahl
bool nma_vermuten(const uint8_t bssid[6], char ssid[33]);
// Muss der Nutzer wählen? Bei mehreren, und bei einem, dessen Hardwareadresse nicht nach Meross aussieht: Dort geht das WLAN-Passwort hin
bool nma_nachfragen(const nma_netz_t *n, int anzahl);

typedef struct {
    char ssid[33], passwort[65], ip[16];           // unser WLAN und unsere Adresse darin
} nma_heim_t;
typedef struct {                                   // die neue Steckdose. Bis sie gefunden ist, nur vorgemerkt
    char schluessel[33], uuid[40], mac[2][13], art[16], ip[16];
} nma_neu_t;

typedef struct {
    void *ctx;
    bool (*hin)(void *ctx, const nma_netz_t *n);   // bis verbunden und mit Adresse, false = nicht erreicht
    void (*zurueck)(void *ctx);                    // ins Heimnetz, wartet nicht. Darf mehrfach kommen
    bool (*daheim)(void *ctx);                     // im Heimnetz mit Adresse?
    bool (*offen)(void *ctx, const char *ssid);    // im Heimnetz: sendet das Einrichtungsnetz (wieder)?
    bool (*finden)(void *ctx, const char mac[2][13], char ip[16]);   // ein Durchgang im eigenen Netz
    // POST /config, Rückgabe wie nmu_hole_t. krypt = Körper ist Base64
    int (*hole)(void *ctx, const char *ip, const char *koerper, size_t laenge, bool krypt, char *antwort, size_t max, size_t *n);
    bool (*vormerken)(void *ctx, const nma_neu_t *n);
    bool (*ecdh_neu)(void *ctx, uint8_t eigen[65]);                               // P-256, neues Schlüsselpaar, unkomprimiert
    bool (*ecdh_geheim)(void *ctx, const uint8_t fremd[65], uint8_t geheim[32]);
    int64_t (*ms)(void *ctx);
    int64_t (*zeit_s)(void *ctx);                  // seit 1970, 0 = Uhr nicht gestellt
    void (*warten)(void *ctx, int ms);
    void (*zufall)(void *ctx, uint8_t *aus, size_t n);
    void (*schritt)(void *ctx, nma_schritt_t s);
    bool (*abbruch)(void *ctx);                    // im Heimnetz: nicht weiter suchen
} nma_welt_t;

#define NMA_ANTWORT_MAX 16384                      // die WLAN-Liste kann lang sein, verschlüsselt noch ein Drittel länger
typedef struct {                                   // Arbeitsplatz, gehört ins PSRAM, wird am Ende überschrieben
    char klar[1024], koerper[1600], antwort[NMA_ANTWORT_MAX + 1];
    char krypt[33];                                // Schlüssel nach dem Tausch, „“ = Klartext
    char wlan[384];                                // Nutzlast für Config.Wifi oder Config.WifiX
    char hw_mac[24];                               // macAddress, wie die Steckdose sie schreibt
    bool ecdhe, wifi, wifix, key;
    int alt;                                       // welcher der bisherigen Schlüssel gilt
} nma_arbeit_t;

// Einrichten im Netz der Steckdose. vorher = von einem abgebrochenen Versuch vorgemerkt, NULL oder leer = nichts. Kommt immer über
// zurueck() heraus, sobald hin() gerufen war. NMA_OK: Sie hat Schlüssel und WLAN angenommen, weiter mit nma_finden
nma_ergebnis_t nma_einrichten(const nma_netz_t *n, const nma_heim_t *h, const nma_neu_t *vorher, const nma_welt_t *w, nma_arbeit_t *a,
                              nma_neu_t *aus);
// Wieder im Heimnetz: warten, finden, mit einer unterschriebenen Antwort prüfen. ssid = ihr Einrichtungsnetz, „“ = unbekannt
nma_ergebnis_t nma_finden(nma_neu_t *neu, const char *ssid, const nma_welt_t *w, nma_arbeit_t *a);
// Die gefundene Steckdose als Einrichtung
void nma_uebernehmen(const nma_neu_t *neu, nmu_dose_t *d);

// Für GET /api/v1/muehle: {"zustand","fehler","netze":[…],"art","rest_s"}. Nie WLAN-Name oder Passwort des Heimnetzes, Schlüssel oder uuid
typedef struct {
    nma_schritt_t schritt;
    nma_ergebnis_t ergebnis;
    nma_netz_t netze[NMA_NETZE_MAX];
    int netze_n;
    char art[16];
    int rest_s;                                    // längstens noch bis zum nächsten Ergebnis, 0 = läuft nicht
    bool vorgemerkt;                               // eingerichtet, aber noch nicht gefunden: noch einmal suchen lohnt
} nma_stand_t;
void nma_json(n_json_t *j, const nma_stand_t *s, bool angemeldet);

#ifdef __cplusplus
}
#endif
