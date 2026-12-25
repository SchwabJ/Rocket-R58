// Kern von N: Empfang der Display-Leitung, Dekodierung nach dem Vertrag, Zustand (§6),
// Absichten (§7), Matter-Lage und alle REST-Antworten (§3). Plattformunabhängig (ESP32 und Mac).
//
// Nebenläufigkeit: Der Kern hat KEINE eigene Sperre. Die Plattform ruft alle Funktionen
// unter einer gemeinsamen Sperre auf (ESP: Mutex in main, Mac-Tests: ein Faden).
//
// Senden: Der Kern sendet nie etwas auf der Display-Leitung. Absichten, die eine Tastenfolge
// brauchen, gehen an plattform.sendeweg (siehe n_sendeweg.h; Brücke „Eigenes DWIN“: n_tasten.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_json.h"
#include "n_sendeweg.h"
#include "n_vertrag.h"

#ifdef __cplusplus
extern "C" {
#endif

#define N_KEINE INT64_MIN   // keine Zeit (None)

typedef struct n_kern n_kern_t;
struct n_regel;

// Flashmodus: Das kleine Display bekommt gerade Software, zwischen zwei Byte dürfen höchstens 15 ms liegen. So lange ruht alles, was dafür
// nicht gebraucht wird: App und Ereignisse, Mühle, MQTT, Matter-Meldungen, Sprachbild, Speichern im Flash. Ohne Sperre fragbar, k darf NULL sein
bool n_kern_flashmodus(const n_kern_t *k);

typedef enum { N_RICHTUNG_M_D = 0, N_RICHTUNG_D_M = 1 } n_richtung_t;

typedef struct {
    const char *fw;
    int64_t laufzeit_s;
    int64_t heap_frei;          // < 0 = unbekannt
    int64_t psram_frei;         // < 0 = unbekannt
    int64_t heap_min;           // kleinster freier Heap seit dem Start, < 0 = unbekannt
    int64_t start_stapel_frei;  // Stapel des Start-Tasks, nie belegter Rest (Byte), < 0 = unbekannt
    const char *wlan_ssid;      // NULL = nicht verbunden
    int wlan_rssi;
    const char *wlan_ip;
    int8_t wlan_dauernd;        // ohne Stromsparen, −1 = unbekannt
    int8_t bluetooth;           // läuft, −1 = unbekannt
    bool hotspot;               // eigenes WLAN zum Einrichten offen
    uint16_t hotspot_kennung;   // XXXX in „Rocket-R58-XXXX“
    bool ntp_ok;
    int64_t ntp_letzte_ms;      // N_KEINE = nie
    // Brücke (Durchreichen oder Eigenes Display): Zähler der Plattform für /api/v1/system → leitung.brücke
    const char *betrieb;        // NULL = Mithören, keine Brücke
    bool senden;                // TX zur Maschine belegt und freigegeben
    uint32_t zur_maschine_bytes, zur_maschine_rahmen;   // was N tatsächlich zur Maschine geschickt hat
    uint32_t unterdrueckt;      // Antworten, die ohne Sendefreigabe nicht gesendet wurden
    uint32_t tasten_eingespeist, tasten_bestaetigt, tasten_unbestaetigt, tasten_verworfen;
    uint32_t seitenmeldungen;   // Seitenwechsel, die das Display selbst macht und die N gemeldet hat
    // Eigenes DWIN: Rahmen der Maschine in der Emulation, Tastenfolgen der Absichten (n_tasten.c)
    uint32_t von_maschine_rahmen, von_maschine_crc_fehler;
    uint32_t folgen_ok, folgen_abgebrochen;
    bool folge_laeuft;
    const char *folge_grund;    // Grund des letzten Abbruchs, NULL = keiner
    // Trägerplatine: welche Software auf der Originalplatine spricht (n_platine.h) → leitung.platine
    const char *platine_wahl;   // "auto" | "original" | "eigen", NULL = Board ohne Umschaltung
    const char *platine_erkannt;   // "original" | "eigen", NULL = noch nicht erkannt
    uint32_t platine_rahmen_original, platine_rahmen_eigen;   // gültige Rahmen je Sprache seit dem Start
    uint32_t platine_wechsel;   // Erkennungen und Wechsel seit dem Start
    uint32_t platine_zurueckgehalten;   // nicht gesendet, weil die Sprache nicht erkannt oder nicht mehr zu hören war
} n_system_info_t;

typedef struct {
    uint8_t fabric_index;
    char label[33];
    int32_t vendor_id;          // < 0 = unbekannt
    int64_t seit_ms;            // N_KEINE = unbekannt
} n_controller_t;

#define N_MAX_CONTROLLER 5

#define N_WLAN_NUR_AN_DER_MASCHINE (-2)

typedef struct {
    void *ctx;
    // Einstellungen (Regeln, Pläne, Sperre) als JSON dauerhaft ablegen
    void (*einstellungen_speichern)(void *ctx, const char *json);
    // POST /api/v1/matter {"aktion":"zuruecksetzen"}: alle Fabrics entfernen, Anzahl zurück (< 0 = Fehler)
    int (*matter_zuruecksetzen)(void *ctx);
    // POST /api/v1/matter {"aktion":"kopplung_starten"}: Kopplungsfenster öffnen, auch für eine weitere
    // Steuerung. Rückgabe: offen in Sekunden (> 0) oder < 0 = Fehler.
    int (*matter_kopplung_starten)(void *ctx);
    // /api/v1/wlan/netze: letztes Ergebnis der WLAN-Suche als JSON-Liste schreiben, HTTP-Status zurück. suchen (POST)
    // stößt vorher eine neue Suche an, GET liest nur
    int (*wlan_netze)(void *ctx, bool suchen, n_json_t *aus);
    // POST /api/v1/wlan {"ssid","passwort"}: Heim-WLAN hinterlegen und verbinden, 0 = angestoßen, < 0 = Fehler,
    // N_WLAN_NUR_AN_DER_MASCHINE = geänderte Daten, für diese Anfrage nicht erlaubt (n_hotspot_netz_erlaubt)
    int (*wlan_setzen)(void *ctx, const char *ssid, const char *passwort);
    // Eigenes WLAN zum Einrichten für 15 min öffnen (n_kern_wlan_oeffnen), NULL = Gerät ohne WLAN
    void (*wlan_oeffnen)(void *ctx);
    // Schlüssel des eigenen WLANs (n_kern_wlan_schluessel), NULL = keiner
    bool (*wlan_schluessel)(void *ctx, char *puffer, size_t n);
    // GET /api/v1/system: Laufzeitdaten der Plattform
    void (*system_info)(void *ctx, n_system_info_t *info);
    // Uhr (n_uhr.h), alle NULL = Plattform ohne stellbare Uhr. Quelle: bei manuell darf SNTP die Uhr nicht stellen.
    // uhr_zone: POSIX-TZ-Text. uhr_stellen: Systemuhr auf ms (UTC)
    void (*uhr_quelle)(void *ctx, bool manuell);
    void (*uhr_zone)(void *ctx, const char *posix);
    void (*uhr_stellen)(void *ctx, int64_t ms);
    // Sendeweg für Absichten mit Tastenfolge (NULL = keiner, Stufe 1a)
    n_sendeweg_t sendeweg;
    // Diese Firmware darf der Maschine nichts senden (keine Sendefreigabe, nur mithören). Der Kern lehnt Befehle an die Maschine
    // dann sofort mit Grund ab, statt sie in die Frist laufen zu lassen, und meldet es als verbindung.senden = false.
    bool ohne_senden;
    // Daten über Neustarts (Bezüge, Aufheizungen, Tage, Verlauf): ein Flash-Bereich ohne Partition.
    // speicher_groesse = 0: keiner, alles nur im RAM. Versatz relativ zum Bereich, löschen je Sektor (4096 Byte).
    uint32_t speicher_groesse;
    bool (*speicher_lesen)(void *ctx, uint32_t versatz, void *daten, uint32_t n);
    bool (*speicher_schreiben)(void *ctx, uint32_t versatz, const void *daten, uint32_t n);
    bool (*speicher_loeschen)(void *ctx, uint32_t versatz);
} n_plattform_t;

// ------------------------------------------------------------------ Leben
// vertrag_json muss gültig bleiben (eingebettet im Flash). stufe: "1a" usw.
n_kern_t *n_kern_neu(const char *vertrag_json, size_t len, const char *stufe, const n_plattform_t *pf,
                     int64_t ms, char *fehler, size_t fehler_max);
void n_kern_frei(n_kern_t *k);
// Wunsch an der Maschine oder in der Oberfläche: das eigene WLAN „Rocket-R58-XXXX“ für 15 min öffnen, auch wenn verbunden
// und gekoppelt. Endet früher, 15 s nachdem neue WLAN-Daten zur Verbindung geführt haben (n_hotspot.h)
void n_kern_wlan_oeffnen(n_kern_t *k);
// WPA2-Schlüssel des eigenen WLANs für die Anzeige an der Maschine (QR „WIFI:T:WPA;S:…;P:…;;“). true nur, solange es mit
// Schlüssel läuft, sonst false und puffer leer. Der Schlüssel sind 12 Zeichen 0–9 und A–F, n also mindestens 13. Nie ins Journal, in REST, MQTT oder die Sicherung.
bool n_kern_wlan_schluessel(n_kern_t *k, char *puffer, size_t n);
const n_vertrag_t *n_kern_vertrag(const n_kern_t *k);
const char *n_kern_stufe(const n_kern_t *k);
bool n_kern_stufe_setzen(n_kern_t *k, const char *stufe);   // nur gültige Stufen
// Einstellungen aus dem Speicher (JSON wie einstellungen_speichern), beim Start
void n_kern_einstellungen_laden(n_kern_t *k, const char *json);

// ------------------------------------------------------------------ Quelle Regelrechner (Ersatzplatine)
// Schaltet die Werte von der Display-Leitung auf den Regelrechner um (siehe n_regel_kern.c). r muss so lange leben
// wie der Kern. Den Sendeweg für die Absichten liefert n_kern_regel_sendeweg (in n_plattform_t.sendeweg eintragen).
void n_kern_regel_anbinden(n_kern_t *k, struct n_regel *r);
// Trägerplatine: die Quelle zur Laufzeit wechseln (n_platine.h entscheidet, wann). r = Regelrechner unserer eigenen Software auf
// der Originalplatine (mit n_regel_neu_beginnen frisch begonnen), NULL = Originalsoftware, Werte aus der Display-Leitung.
// weg = Sendeweg zu dieser Software, NULL oder leer = keiner (ohne Sendefreigabe). Beim Wechsel enden ausstehende Absichten
// über den bisherigen Sendeweg, alte Messwerte und Laufendes verschwinden; Bezüge, Tage, Verlauf und Einstellungen bleiben.
// Ändert sich die Quelle nicht, wird nur der Sendeweg übernommen.
void n_kern_quelle_setzen(n_kern_t *k, struct n_regel *r, const n_sendeweg_t *weg);
// Einstellung „platine.software“ (Regel): 0 automatisch, 1 Originalsoftware, 2 eigene Software (nsw_wahl_t)
int n_kern_platine_wahl(const n_kern_t *k);
bool n_kern_bluetooth_aus(const n_kern_t *k);   // Regel funk.bluetooth
// Ruhe ohne Licht (nur Ersatzplatine): Regelrechner meldet Netzschalter aus oder Standby. Dann sind Zustands-LED und
// Unterboden aus und das DWIN dunkel (Standby-Verbrauch); false ohne Regelrechner oder ohne Status.
bool n_kern_ruhe_dunkel(const n_kern_t *k);
// Brühhebel und Standby laut unserer Software auf der Hauptplatine; false = nicht zu sehen
bool n_kern_hebel(const n_kern_t *k, bool *standby, bool *oben);
// Sendeweg für n_plattform_t.sendeweg: Absichten gehen als BEFEHL oder EINST_SCHREIBEN an den STM32
n_sendeweg_t n_kern_regel_sendeweg(struct n_regel *r);
// REST-Aufträge an den STM32 sind asynchron: n_kern_api antwortet 202 und merkt sich den Auftrag. Die Plattform
// wartet AUSSERHALB der Kern-Sperre und fragt dann das Ergebnis ab.
uint32_t n_kern_regel_job(n_kern_t *k);   // Auftrag der letzten REST-Anfrage, 0 = keiner (setzt zurück)
// Ergebnis eines Auftrags als Antwort. Rückgabe HTTP-Status, 0 = noch offen
int n_kern_regel_job_antwort(n_kern_t *k, uint32_t job, n_json_t *aus);

// ------------------------------------------------------------------ Empfang
// Ein vollständiger Rahmen des Parsers (dgus_parser_t, Art RAHMEN) aus einer Richtung
void n_kern_rahmen(n_kern_t *k, n_richtung_t r, const uint8_t *f, uint16_t n, int64_t ms);
void n_kern_bruch(n_kern_t *k, n_richtung_t r);
void n_kern_roh_bytes(n_kern_t *k, n_richtung_t r, uint32_t n);
// Externe Quellen (shelly, box): Feld und Wert, z. B. ("shelly", "apower", 1234.5)
void n_kern_extern(n_kern_t *k, const char *quelle, const char *feld, n_wert_t wert, int64_t ms);

// Eine ausstehende Absicht scheitert mit Grund (der Sendeweg hat ihre Tastenfolge abgebrochen). false = keine
// ausstehende Absicht mit dieser ID (schon erledigt, ersetzt oder abgelaufen).
bool n_kern_absicht_scheitern(n_kern_t *k, uint16_t id, const char *grund);

// ------------------------------------------------------------------ Takt
// Ein Rechenschritt (alle ~200 ms): Verbindung, Dekodierung, Logik, Absichten, Verlauf, Pläne.
void n_kern_schritt(n_kern_t *k, int64_t ms);
// Die Uhr von N ist gesprungen (erste NTP-Zeit): Zeitbezogene Zustände neu beginnen.
void n_kern_zeitsprung(n_kern_t *k, int64_t alt_ms, int64_t neu_ms);
// Daten über Neustarts jetzt sichern (vor einem geplanten Neustart oder Update; admin/neustart tut es selbst)
void n_kern_daten_sichern(n_kern_t *k);
// Nur für Tests: Verbindung vorgeben (NULL = wieder selbst erkennen)
void n_kern_verbindung_vorgeben(n_kern_t *k, const char *verbindung);

// ------------------------------------------------------------------ Ausgabe
// Zustand als JSON (Sicht "web" oder "lokal"); der Web-Zustand liegt nach jedem Schritt fertig vor.
const char *n_kern_zustand_web(n_kern_t *k);
void n_kern_zustand(n_kern_t *k, const char *quelle, n_json_t *aus);
// true, wenn der Zustand per SSE hinaus soll (Änderung oder 0,5 s seit dem letzten Mal)
bool n_kern_push_faellig(n_kern_t *k, int64_t jetzt_ms);
// Ereignisse für SSE (journal, absicht, bezug, meldung). Rückgabe false = keins.
// daten gehört danach dem Aufrufer (free).
bool n_kern_ereignis_holen(n_kern_t *k, char *art, size_t art_max, char **daten);

// REST: Methode, Pfad (ohne Query), Query-Text (ohne „?“, darf NULL sein), Körper (NULL = keiner).
// Rückgabe HTTP-Status, Antwort-JSON in aus. Danach ggf. n_kern_nach_antwort aufrufen.
int n_kern_api(n_kern_t *k, const char *methode, const char *pfad, const char *query, const char *koerper,
               size_t koerper_len, const char *quelle, n_json_t *aus);
// Darf eine schreibende Anfrage (POST, PUT, DELETE) mit diesen Kopfzeilen durch? host und origin: NULL oder leer = fehlt.
// Es gibt keine Anmeldung, das Heimnetz gilt als vertraut. Eine Webseite aus dem Internet gehört nicht dazu, auch wenn der
// Browser im Heimnetz steht: Ihr Origin ist ein anderer als die Adresse des ESP, und ein Name, den jemand draußen auf
// die Adresse des ESP zeigen lässt, ist kein Name aus dem Heimnetz.
bool n_web_schreiben_erlaubt(const char *host, const char *origin);
// Aufgaben nach der Antwort (Neustart). true = Plattform soll neu starten.
bool n_kern_neustart_angefordert(n_kern_t *k);
// Neustart aus eigenem Anlass: sichert die Daten und schreibt text ins Journal. false = gerade nicht (Bezug, Hebel oben, Update)
bool n_kern_neustart_leise(n_kern_t *k, const char *text);

// ------------------------------------------------------------------ Matter
void n_kern_matter_kopplungsdaten(n_kern_t *k, uint16_t diskriminator, uint32_t passcode);
void n_kern_matter_codes_frei(n_kern_t *k, bool frei);   // nur noch Anzeige (LED), die Codes stehen immer im Web
void n_kern_matter_lage(n_kern_t *k, const n_controller_t *c, int anzahl);
// Apple Home übernimmt Namen nur von überbrückten Geräten: Ein Sammelpunkt (Aggregator) führt alle Endpunkte des Vertrags.
// Seine ID liegt hinter jeder, die der Vertrag vergeben kann (1…NV_MAX_ENDPUNKTE).
#define N_MATTER_SAMMELPUNKT (NV_MAX_ENDPUNKTE + 1)
// „Mühle“: die Steckdose als überbrücktes Gerät. Nur da, solange eine eingerichtet ist, die nicht selbst Matter kann (muehle_matter_stand). Steht nicht im
// Vertrag, weil sie keinen Wert der Maschine meldet. Die Nummer liegt fest hinter dem Sammelpunkt: So bleibt jede andere, wie sie ist
#define N_MATTER_MUEHLE (N_MATTER_SAMMELPUNKT + 1)
#define N_MATTER_NAME_ZEICHEN 32   // NodeLabel und UniqueID, in Byte
// Name eines Endpunkts aus dem Vertrag (oder „Mühle“), zwischen ganzen UTF-8-Zeichen gekürzt. Unbekannte ID: leer.
void n_kern_matter_name(const n_kern_t *k, int endpunkt_id, char aus[N_MATTER_NAME_ZEICHEN + 1]);
// Beim Start den NodeLabel neu schreiben? Ja, solange keine Steuerung gekoppelt ist oder noch keiner gespeichert ist. Ein in
// der Home-App vergebener Name bleibt so über Neustarts und Updates stehen.
bool n_kern_matter_name_schreiben(const char *gespeichert, int steuerungen);
// Gerätekennung für die UniqueID: bleibt im NVS. Fehlt sie, wird sie aus der Chipkennung errechnet und nicht gewürfelt:
// Bei vollem NVS kommt so nach jedem Start dieselbe heraus, und Apple Home behält die Geräte.
enum { N_UID_DA = 0, N_UID_FEHLT, N_UID_UNLESBAR };   // Antwort von lesen
typedef struct {
    void *ctx;
    int (*lesen)(void *ctx, uint8_t geraet[8]);
    bool (*speichern)(void *ctx, const uint8_t geraet[8]);   // erst true, wenn sie sicher im Flash steht
} n_uid_speicher_t;
typedef enum {
    N_UID_GELADEN = 0, N_UID_NEU,
    N_UID_NICHT_GESPEICHERT,       // Schreiben scheitert (NVS voll)
    N_UID_OHNE_SPEICHER,           // nicht lesbar, darum auch nicht überschrieben
} n_uid_t;
n_uid_t n_kern_matter_geraet(const n_uid_speicher_t *sp, const uint8_t chip[6], uint8_t geraet[8]);   // sp NULL = nicht geöffnet
// UniqueID eines überbrückten Endpunkts aus der Kennung des Geräts: je Gerät und Endpunkt eigen, bleibt gleich
void n_kern_matter_uid(const uint8_t geraet[8], int endpunkt_id, char aus[N_MATTER_NAME_ZEICHEN + 1]);
// Legt N den Endpunkt an? (nicht geplant; Stufen spielen keine Rolle mehr)
bool n_kern_matter_anlegen(const n_kern_t *k, int endpunkt_id);
// Aktueller Matter-Wert eines Endpunkts: Temperatur in 0,01 °C, Energiesensor Leistung in mW, sonst bool.
// false = unbekannt (null).
bool n_kern_matter_wert(n_kern_t *k, int endpunkt_id, int32_t *zahl, bool *b);
void n_kern_matter_muehle(n_kern_t *k, uint8_t stand);   // nmu_matter, für GET /api/v1/matter
// Zustand eines Kontakts, solange der Wert unbekannt ist. Meldet er Schlechtes durch Öffnen (gleich: false), bleibt er
// geschlossen: Sonst käme nach jedem Start des ESP ein Fehlalarm in Apple Home. Sonst false (offen). Zurzeit hat das Protokoll
// keinen solchen Kontakt.
bool n_kern_matter_ruhe(const n_kern_t *k, int endpunkt_id);
// Energiesensor: Gesamtenergie seit Einbau in mWh (über Neustarts erhalten). false = keine Quelle oder Wert nicht verwertbar.
bool n_kern_matter_energie(n_kern_t *k, int endpunkt_id, int64_t *energie_mwh);
// Gezählter Verbrauch in Wh seit Einbau (Messung oder Schätzung), Stand im Flash. NAN = noch nicht geladen
double n_kern_energie_gesichert_wh(const n_kern_t *k);
// Ein Controller schaltet einen Ein/Aus-Endpunkt (Quelle matter). Rückgabe HTTP-artiger Status
// (202 angenommen, 400/404/409 abgelehnt) und Grund (Text) für das Journal und die Antwort.
int n_kern_matter_befehl(n_kern_t *k, int endpunkt_id, bool an, char *grund, size_t grund_max);
// So viele angenommene Befehle eines Controllers sind seit dem Start gescheitert. Ändert sich die Zahl, steht im
// Controller der gewünschte statt des wirklichen Zustands: Die Plattform meldet ihre Ein/Aus-Endpunkte dann neu.
uint32_t n_kern_matter_gescheitert(const n_kern_t *k);

// ------------------------------------------------------------------ Sicherer Modus (früher Boot-Schutz, §11.3)
// Gleich nach n_kern_einstellungen_laden, noch vor WLAN und Matter: unerwartet = Absturz, Watchdog oder
// Brownout (nicht Einschalten, nicht geplanter Neustart). Speichert sofort. true = Sperre greift jetzt.
bool n_kern_bootschutz_start(n_kern_t *k, int64_t ms, bool unerwartet, const char *anlass);
// Sicherer Modus: N bedient die Maschine nur noch wie das Original-Display (Tasten am Display laufen durch);
// Automationen, Zeitpläne, Fern-Ein und Sollwerte aus, Web und Matter nur lesend (API 423)
bool n_kern_bootschutz_aktiv(const n_kern_t *k);

// ------------------------------------------------------------------ Journal
void n_kern_journal(n_kern_t *k, const char *art, const char *text);

// ------------------------------------------------------------------ Kopplungscodes (matter.py)
bool nm_passcode_gueltig(uint32_t p);
bool nm_manueller_code(uint16_t diskriminator, uint32_t passcode, char aus[12]);
void nm_manueller_code_lesbar(const char *code, char *aus, size_t max);
bool nm_qr_nutzlast(uint16_t vendor_id, uint16_t product_id, uint16_t diskriminator, uint32_t passcode,
                    uint8_t entdeckung, char *aus, size_t max);
char nm_verhoeff_pruefziffer(const char *ziffern);

#ifdef __cplusplus
}
#endif
