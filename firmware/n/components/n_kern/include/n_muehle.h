// Kaffeemühle über eine smarte Steckdose (Meross, Shelly, Tasmota, Matter) im eigenen Netz. Plattformneutral.
// Zwei Teile: n_muehle.c ist der Automat samt Nachrichten (kennt weder n_kern noch Netz), n_muehle_kern.c liest Zustand,
// Bereitschaftsphase und Regel aus dem Kern. Netz, Ablage und REST: main/muehle.c.
//
// Regeln:
//   - Die Automatik wirkt nur auf Übergänge: Ein Handbefehl gilt bis zum nächsten.
//   - Einschalten (Regel muehle.einschalten): nie („hand“), mit der Maschine, oder „aufgeheizt“: wenn die Maschine
//     durchgewärmt ist, also die Bereitschaft „bereit“ meldet (Timer bereitschaft.n_min in n_logik.c) und die Hauptplatine
//     nicht mehr heizt, einmal je Einschalten. In ECO nichts.
//   - „bedarf“: nur zum Mahlen. An mit dem Schritt „Mahlen“ des geführten Ablaufs am Display, nach dem Wiegen
//     noch muehle.nachlauf_s weiter zum Nachmahlen (n_brauen.h), dann wieder aus. Ein
//     Handbefehl währenddessen gilt. Mit jedem Bezug geht sie aus, auch von Hand eingeschaltet.
//   - Ausschalten mit dem Standby (muehle.aus_mit_standby) gilt unabhängig davon, auch bei „hand“.
//   - Eine geänderte Regel schaltet eine längst warme Maschine nicht nachträglich ein.
//   - Unbekannte Werte sind kein Übergang, ein neuer Wert gilt erst nach NMU_STABIL_MS.
//   - Nach dem Start im Standby einmal aus.
//   - Start mit dem Netz direkt in den Betrieb ist ein Einschalten. Nach jedem anderen Neustart im Betrieb gilt der Stand
//     aus dem RTC-Speicher; wer noch wartete, wartet mindestens die Zeit zum Durchwärmen noch einmal (der Kern hält jeden
//     Neustart bei warmem Kessel für einen Warmstart). Ohne gemerkten Stand gilt eine warme Maschine als erledigt.
//   - Es gibt nur einen Wunsch, den neuesten. Ein Handbefehl verfällt nach NMU_HAND_MS.
//   - Geschaltet wird nur eine Adresse, die kurz zuvor mit der gemerkten uuid geantwortet hat.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NMU_STABIL_MS 3000            // so lange muss ein neuer Wert anstehen
#define NMU_EINSCHWINGEN_MS 30000     // nach dem Start: „bereit“ im schon laufenden Betrieb ist kein Übergang
#define NMU_LESEN_MS 30000            // Zustand der Steckdose (Siri und ihre Taste schalten sie auch)
#define NMU_BESTAETIGT_MS 45000       // so lange gilt eine Antwort mit der richtigen uuid
#define NMU_ALT_MS 90000              // so lange ohne Antwort: Das Display zeigt keinen alten Stand mehr
#define NMU_DURCHWAERMEN_MAX 60
#define NMU_HAND_MS 120000            // Handbefehl verfällt
#define NMU_ANZEIGE_MS 10000          // so lange zeigt das Display den Wunsch, dann „antwortet nicht“
#define NMU_PAUSE_MAX_MS 30000
#define NMU_FRAGEPAUSE_MS 1200000     // Suche: so lange keine zweite Abfrage ohne Unterschrift an dieselbe Adresse
#define NMU_FRIST_MS 4000             // je Anfrage

typedef enum { NMU_EIN_HAND = 0, NMU_EIN_MASCHINE, NMU_EIN_AUFGEHEIZT, NMU_EIN_BEDARF } nmu_einschalten_t;
typedef struct {
    nmu_einschalten_t einschalten;     // muehle.einschalten
    uint8_t durchwaermen_min;          // bereitschaft.n_min, 0–NMU_DURCHWAERMEN_MAX
    bool aus_mit_standby;              // muehle.aus_mit_standby
} nmu_regeln_t;
typedef enum { NMU_P_UNBEKANNT = 0, NMU_P_AUFHEIZEN, NMU_P_GRUPPE, NMU_P_BEREIT } nmu_phase_t;   // bereitschaft.phase
typedef enum { NMU_B_UNBEKANNT = 0, NMU_B_NEIN, NMU_B_JA } nmu_betrieb_t;
typedef struct {
    nmu_betrieb_t betrieb;
    nmu_phase_t phase;
    bool heizt;                        // die Hauptplatine meldet noch „aufheizen“ (z. B. Dampfkessel kalt)
    bool eco;
    bool mahlen;                       // der geführte Ablauf am Display ist beim Mahlen (n_brauen.h)
    bool bezug;
} nmu_lage_t;
typedef enum { NMU_Q_KEINE = 0, NMU_Q_WEB, NMU_Q_DISPLAY, NMU_Q_MQTT, NMU_Q_MATTER, NMU_Q_EIN, NMU_Q_BEREIT, NMU_Q_MAHLEN, NMU_Q_STANDBY } nmu_quelle_t;
typedef enum { NMU_TUN_NICHTS = 0, NMU_TUN_LESEN, NMU_TUN_SCHALTEN } nmu_tun_t;
typedef enum { NMU_E_OK = 0, NMU_E_NETZ, NMU_E_SCHLUESSEL, NMU_E_FREMD, NMU_E_UNVERSTAENDLICH } nmu_ergebnis_t;

// Was über einen Neustart des ESP ohne Netz-Aus im RTC-Speicher bleibt (main/muehle.c)
typedef enum { NMU_G_NICHTS = 0, NMU_G_WARTET, NMU_G_BEREIT } nmu_gemerkt_t;   // Betrieb: „aufgeheizt“ noch nicht bzw. schon erreicht

typedef struct {
    nmu_tun_t tun;
    bool an;                          // bei NMU_TUN_SCHALTEN
    uint32_t nr;                      // Nummer des Wunsches, mit nmu_ergebnis zurückgeben
} nmu_auftrag_t;

typedef struct {
    // Maschine
    nmu_betrieb_t betrieb, neu;       // gültiger Stand und Anwärter
    int64_t neu_ms, einschwingen_bis;
    int64_t stabil_ms;                // seit wann durchgewärmt, -1 = nicht
    int64_t bereit_erst_ms;               // Übergang: seit wann nach einem Neustart „bereit“, -1 = noch nie
    bool war_bereit;                  // „aufgeheizt“ in diesem Einschalten schon gezählt
    bool neustart;                    // ESP kam im Betrieb neu: „bereit“ sagt zunächst nichts
    nmu_einschalten_t regel;          // zuletzt gesehen, für den Wechsel
    bool regel_da;
    bool mahlen, bezug;               // zuletzt gesehen, für „bedarf“
    bool mahlen_an;                   // zum Mahlen eingeschaltet, danach geht sie wieder aus
    bool netz_ein;                    // ESP kam mit dem Netz: Der erste Betrieb ist ein Einschalten
    nmu_gemerkt_t gemerkt;            // von vor dem Neustart
    // Wunsch
    bool offen, wunsch, unterwegs, gesendet;   // gesendet: für diesen Wunsch ging ein Schaltbefehl hinaus
    nmu_quelle_t quelle;
    uint32_t nr;
    int64_t wunsch_ms, ab_ms;         // ab_ms: frühester nächster Versuch
    // Steckdose
    int ist;                          // -1 unbekannt, 0 aus, 1 an
    bool erreichbar, schluessel_falsch;
    bool abgelehnt;                   // Meross hat den Schlüssel abgelehnt: nur noch ein Versuch je Handbefehl (nmu_anhalten)
    int fehler, stufe;                // Fehlschläge in Folge, Stufe des Abstands
    int64_t gelesen_ms, bestaetigt_ms;
    // erledigter Schaltvorgang, für das Journal (nmu_geschaltet)
    bool melden, melden_an;
    nmu_quelle_t melden_quelle;
} nmu_t;

void nmu_init(nmu_t *m);
// Gleich nach nmu_init. netz_ein = der ESP startet, weil die Maschine Strom bekam (ESP_RST_POWERON); sonst gilt gemerkt
void nmu_start(nmu_t *m, bool netz_ein, nmu_gemerkt_t gemerkt);
nmu_gemerkt_t nmu_merken(const nmu_t *m);                  // für den RTC-Speicher, nach jedem nmu_maschine
nmu_einschalten_t nmu_einschalten_aus_text(const char *t);  // „hand“ | „maschine“ | „aufgeheizt“ | „bedarf“, sonst aufgeheizt
const char *nmu_einschalten_text(nmu_einschalten_t e);
nmu_phase_t nmu_phase(const char *phase);                   // bereitschaft.phase (NULL erlaubt)
nmu_betrieb_t nmu_betrieb(const char *zustand);             // Zustand der Maschine (NULL erlaubt); „eco“ ist Betrieb, „fehler“ nicht
void nmu_maschine(nmu_t *m, int64_t ms, const nmu_lage_t *l, const nmu_regeln_t *r);
void nmu_hand(nmu_t *m, int64_t ms, bool an, nmu_quelle_t q);
nmu_auftrag_t nmu_schritt(nmu_t *m, int64_t ms);            // höchstens ein Auftrag unterwegs
// nr aus dem Auftrag; an = Zustand der Steckdose (nur bei NMU_E_OK, nach SETACK der gesendete)
void nmu_ergebnis(nmu_t *m, int64_t ms, const nmu_auftrag_t *a, nmu_ergebnis_t e, bool an);
// Nach nmu_ergebnis, wenn Meross die Unterschrift ablehnt: nicht mehr von selbst fragen, bis die Einrichtung neu ist oder ein
// Handbefehl kommt. Nach mehreren falschen Unterschriften antwortet die Steckdose eine Weile gar nicht (beobachtet)
void nmu_anhalten(nmu_t *m);
void nmu_neu_verbinden(nmu_t *m);                           // andere Adresse oder anderer Schlüssel: nichts mehr gilt als bestätigt
bool nmu_geschaltet(nmu_t *m, bool *an, nmu_quelle_t *q);   // einmal je Schaltvorgang
const char *nmu_quelle_text(nmu_quelle_t q);
// Anzeige am Display: 0 nicht eingerichtet, 1 aus, 2 an, 3 antwortet nicht
uint8_t nmu_anzeige(const nmu_t *m, int64_t ms, bool eingerichtet);
// Für den Matter-Endpunkt „Mühle“: 0 nicht eingerichtet, 1 aus, 2 an, 3 antwortet nicht, 4 noch nichts Neues (nie gelesen oder ein
// Schalten läuft noch). Meldet nie den Wunsch, nur was die Steckdose bestätigt hat
uint8_t nmu_matter(const nmu_t *m, int64_t ms, bool eingerichtet);

// ------------------------------------------------------------------ Nachrichten
void nmu_md5_hex(const void *d, size_t n, char aus[33]);
// Umschlag von Meross um eine Nutzlast (JSON). schluessel NULL = ohne Unterschrift. Rückgabe Länge, 0 = passt nicht
size_t nmu_umschlag(char *aus, size_t max, const char *schluessel, const char *ip, bool setzen, const char *was, const char *nutz,
                    const char *id, int64_t zeit_s);
#define NMU_UHR 2                     // statt an/aus: nur Meross, Uhr auf zeit_s stellen (Appliance.System.Time), schaltet nichts
// HTTP-Körper. schluessel NULL = Probe ohne Schlüssel (Suche: die Fehlerantwort nennt die uuid). an < 0 = lesen (System.All),
// sonst schalten (ToggleX). id = 32 Hex-Zeichen. Rückgabe Länge, 0 = passt nicht
size_t nmu_nachricht(char *aus, size_t max, const char *schluessel, const char *ip, int an, const char *id, int64_t zeit_s);
typedef enum { NMU_A_UNGUELTIG = 0, NMU_A_ZUSTAND, NMU_A_SETACK, NMU_A_SIGNATUR, NMU_A_FEHLER } nmu_art_t;
typedef struct {
    nmu_art_t art;
    bool an;                          // bei NMU_A_ZUSTAND
    char uuid[40];                    // "" = keine
    bool echt;                        // Meross: mit unserem Schlüssel unterschrieben (nmu_dose_ausfuehren), nur dann uuid merken
    bool krypt;                       // Meross: ging verschlüsselt (n_muehle_krypt.h)
    int64_t zeit_s;                   // Meross: Uhr der Steckdose, 0 = nicht genannt
} nmu_antwort_t;
void nmu_antwort(const char *text, size_t n, nmu_antwort_t *a);
// Meross prüft die Zeit in der Unterschrift. Ohne Internet läuft ihre Uhr weg, und nach Tagen antwortet sie nicht mehr
// (github.com/krahabb/meross_lan, Issue 508). true = um mehr als NMU_UHR_ABSTAND_S daneben
#define NMU_UHR_ABSTAND_S 30
bool nmu_uhr_daneben(const nmu_antwort_t *a, int64_t zeit_s);
// Hat die Steckdose diese Antwort mit dem Schlüssel unterschrieben? sign = MD5(messageId + Schlüssel + timestamp), wie beim Senden
bool nmu_antwort_echt(const char *text, size_t n, const char *schluessel, const char *id);
// Antwortet eine andere Steckdose als die gemerkte? Beim Lesen muss die uuid da sein und passen. Die Bestätigung des Schaltens
// darf ohne kommen: Vor jedem Schalten ging eine geprüfte Antwort derselben Adresse voraus
bool nmu_fremd(const char *gemerkt, const char *uuid, nmu_art_t art);
// Nur eine ausgeschriebene IPv4-Adresse im eigenen Netz (nicht die eigene, nicht Netz oder Rundruf). ip in Netzbytefolge a.b.c.d
bool nmu_adresse(const char *text, const uint8_t eigene[4], const uint8_t maske[4], uint8_t aus[4]);

// ------------------------------------------------------------------ Steckdosen (n_muehle_dose.c)
// Drei Dinge kann jede: lesen, schalten, erkennen. Der Netzverkehr ist ein Rückruf, alles andere steht hier und ist auf dem
// Rechner geprüft. Befehle und Antworten nur aus den Dokumentationen der Hersteller (Quellen an den Funktionen).
// Eine weitere Sprache (etwa MQTT) ist ein Wert mehr hier und je ein Zweig in nmu_dose_ausfuehren und nmu_dose_erkennen
// Matter läuft nicht über HTTP: Netz, Kopplung und Zugang macht main/matter_dose.cpp. Hier ist es nur ein Typ ohne Adresse,
// eingerichtet durch die Kopplung (kennung), nie über nmu_entwerfen
typedef enum { NMU_T_MEROSS = 0, NMU_T_SHELLY, NMU_T_TASMOTA, NMU_T_MATTER, NMU_TYPEN } nmu_typ_t;
#define NMU_NAME_MAX 40                            // Name eines gefundenen Geräts in Byte, mit Schluss-0
typedef struct {
    nmu_typ_t typ;
    char ip[16];
    char schluessel[65];                           // Meross
    char benutzer[33], passwort[65];               // Shelly, Tasmota
    char kennung[40];                              // uuid, MAC bzw. device_id des gemerkten Geräts, „“ = noch keine
    char name[NMU_NAME_MAX];                       // wie das Gerät sich nennt, „“ = keiner
    bool krypt;                                    // Meross: zuletzt ging es nur verschlüsselt. Nur im RAM
} nmu_dose_t;
typedef struct {
    char url[400];
    bool post;
    char koerper[640];                             // Meross verschlüsselt: Base64
    size_t laenge;                                 // 0 = ohne Körper
    const char *benutzer, *passwort;               // für die HTTP-Anmeldung (Basic/Digest), NULL = keine
} nmu_anfrage_t;
// Führt eine Anfrage aus. Rückgabe HTTP-Status, < 0 = nicht erreicht, NMU_STUMM = verbunden, aber ohne Antwort geschlossen.
// antwort endet nicht zwingend mit 0
#define NMU_STUMM (-2)
typedef int (*nmu_hole_t)(void *ctx, const nmu_anfrage_t *q, char *antwort, size_t max, size_t *n);

// Übernimmt nur ganze, gültige UTF-8-Zeichen ohne Steuerzeichen, soweit sie passen. s darf NULL sein
void nmu_name_nehmen(char ziel[NMU_NAME_MAX], const char *s);
const char *nmu_typ_text(nmu_typ_t t);             // „meross“ | „shelly“ | „tasmota“ | „matter“
bool nmu_typ_aus_text(const char *t, nmu_typ_t *aus);
bool nmu_dose_eingerichtet(const nmu_dose_t *d);
// an < 0 = lesen, sonst schalten. q ist der Arbeitsplatz für die Anfragen (vom Aufrufer, damit er nicht auf dem Stapel liegt).
// aus->uuid = Kennung des Geräts, das geantwortet hat. Shelly und Tasmota werden vor jedem Schalten erkannt: Antwortet ein
// anderes Gerät als das gemerkte, geht kein Schaltbefehl hinaus
nmu_ergebnis_t nmu_dose_ausfuehren(const nmu_dose_t *d, int an, nmu_hole_t hole, void *ctx, nmu_anfrage_t *q, char *puffer,
                                   size_t max, const char *id, int64_t zeit_s, nmu_antwort_t *aus);
// Suche, immer ohne Schlüssel und Zugangsdaten. true = an ip antwortet eine bekannte Steckdose. name = wie das Gerät sich
// selbst nennt (Shelly ab Gen2 und shelly-homekit), gültiges UTF-8 ohne Steuerzeichen, „“ = keiner.
// mac = Hardwareadresse aus der ARP-Tabelle, 12 Hex-Zeichen klein, „“ = unbekannt. Eine Adresse von Meross reicht als Beleg,
// wenn das Gerät weder Shelly noch Tasmota ist: Es bekommt keine Abfrage ohne Unterschrift (sie könnte die Steckdose sperren),
// kennung bleibt dann leer. Alle anderen bekommen höchstens eine, mit fragen = false keine
bool nmu_meross_mac(const char *mac);
bool nmu_dose_erkennen(const char *ip, const char *mac, bool fragen, nmu_hole_t hole, void *ctx, nmu_anfrage_t *q, char *puffer, size_t max, const char *id,
                       int64_t zeit_s, nmu_typ_t *typ, char kennung[40], char name[NMU_NAME_MAX]);

// Trefferliste der Suche. Ist sie voll, kommt die eingerichtete Steckdose (gemerkt = ihre Kennung) trotzdem hinein, anstelle
// der letzten. Rückgabe: neue Anzahl
#define NMU_FUNDE_MAX 32
typedef struct {
    nmu_typ_t typ;
    char ip[16], kennung[40], name[NMU_NAME_MAX];
    char mac[13];                                  // 12 Hex-Zeichen klein, „“ = unbekannt
    bool alt;                                      // aus der Suche davor, in dieser noch nicht wieder gesehen
} nmu_fund_t;
// Ist der Fund das Gerät mit dieser Kennung? Ohne uuid zählt bei Meross die Hardwareadresse: Sie sind die letzten 12 Zeichen der uuid
bool nmu_selbe_dose(nmu_typ_t typ, const char *kennung, const nmu_fund_t *f);
int nmu_fund_melden(nmu_fund_t f[NMU_FUNDE_MAX], int n, const nmu_fund_t *neu, const char *gemerkt);
// Neue Suche: Die bekannten Treffer bleiben stehen und werden ersetzt (gleiche Adresse), am Ende fällt weg, was fehlt.
// Wer in den letzten NMU_FRAGEPAUSE_MS schon ohne Unterschrift gefragt wurde, wird es nicht noch einmal
typedef struct {
    int64_t ms[256];                               // je letzter Stelle der Adresse, 0 = nie
} nmu_gefragt_t;
bool nmu_fragen(nmu_gefragt_t *g, uint8_t wirt, int64_t ms);     // true = darf, und gilt damit als gefragt
void nmu_funde_beginnen(nmu_fund_t *f, int n);
// Antwortet das Gerät, wurde aber nicht gefragt: Gilt der alte Treffer noch? mac „“ = unbekannt
bool nmu_fund_gilt_noch(nmu_fund_t *f, int n, const char *ip, const char *mac);
// Nimmt gerade keine Verbindung an, ist aber im Netz (mac aus der ARP-Tabelle): Bekanntes bleibt, eine Hardwareadresse von Meross ist
// auch so ein Treffer. Rückgabe: neue Anzahl
int nmu_fund_stumm(nmu_fund_t f[NMU_FUNDE_MAX], int n, const char *ip, const char *mac, const char *gemerkt);
int nmu_funde_ende(nmu_fund_t *f, int n);                         // Rückgabe: neue Anzahl

// Meldet die Suche die eingerichtete Steckdose unter einer anderen Adresse? Mit gespeichertem Passwort zieht sie nicht von
// selbst um: Kennung und Art lassen sich vortäuschen, und ältere Shelly und Tasmota bekommen das Passwort lesbar. Meross
// unterschreibt nur mit seinem Schlüssel, er geht nie hinaus
typedef enum { NMU_F_NEIN = 0, NMU_F_JA, NMU_F_FRAGEN } nmu_folgen_t;
nmu_folgen_t nmu_folgen(const nmu_dose_t *d, const nmu_fund_t *f);

// Einrichtung aus {"typ"?, "adresse"?, "schluessel"?, "benutzer"?, "passwort"?}. Fehlende Felder bleiben, leere löschen (außer
// „schluessel“: leer = bleibt). Anderer Typ: alles von vorn. Andere Adresse oder an der Adresse ein anderes Gerät (Suche):
// Schlüssel, Benutzer und Passwort sind weg, sonst bekäme sie, wer die Mühle auf sein eigenes Gerät umbiegt. eigene/maske = das WLAN, NULL = keines.
// NULL = in Ordnung, sonst der Code des Fehlers: „typ“, „adresse“, „wlan“, „schluessel“, „zugang“
struct cJSON;
const char *nmu_entwerfen(const struct cJSON *b, nmu_dose_t *k, const uint8_t eigene[4], const uint8_t maske[4],
                          const nmu_fund_t *funde, int n);

// ------------------------------------------------------------------ aus dem Kern (n_muehle_kern.c), unter der Kern-Sperre
struct n_kern;
void nmu_kern_regeln(const struct n_kern *k, nmu_regeln_t *r);                  // wie eingestellt
void nmu_kern_lage(const struct n_kern *k, nmu_lage_t *l, nmu_regeln_t *r);   // sicherer Modus: keine Automatik
// Darf der ESP jetzt für das Anlernen das WLAN verlassen? Nur bei bekanntem Zustand ohne Bezug und ohne laufendes Update
bool nmu_kern_ruhig(const struct n_kern *k);

#ifdef __cplusplus
}
#endif
