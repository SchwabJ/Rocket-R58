// Verbindung von N (ESP32-S3) zum Regelrechner. Plattformneutral. Regelrechner ist der STM32G071 der Ersatzplatine oder
// unsere eigene Software auf dem Rocket-Chip der Originalplatine (Trägerplatine, siehe n_platine.h); beide sprechen dasselbe
// Protokoll und unterscheiden sich durch die Gerätekennung (n_regel_geraet).
// Protokoll: protokoll/regel_protokoll.md, Umsetzung firmware/gemeinsam/rr_protokoll.h.
//
// Aufgaben: Rahmen empfangen, HALLO beim Start und nach Verbindungsverlust, HERZ spätestens alle 200 ms,
// Aufträge (BEFEHL, EINST_SCHREIBEN) der Reihe nach mit Folgenummer senden, bei fehlender Antwort nach 100 ms
// wiederholen (höchstens 3 ×, dieselbe Folgenummer), ANTWORT und EINST dem Auftrag zuordnen, nach HALLO_ANTWORT alle
// Einstellungen einlesen und zwischenspeichern. Letzter STATUS, ROH und die jüngsten EREIGNISSE bleiben für den Kern.
//
// Nebenläufigkeit: keine eigene Sperre. Auf dem Gerät läuft alles unter der Sperre des Kerns (np_sperren). Das Senden
// geht über den Rückruf `senden`, der nur in einen UART-Puffer schreiben darf (kein Warten).
//
// Zeit: ms ist eine monoton laufende Zeit (nicht die Wanduhr). Der Kern liest nur Altersangaben daraus.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_takt.h"
#include "rr_protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NRG_JOBS 8                 // Aufträge auf Vorrat (offene und die jüngsten fertigen)
#define NRG_EREIGNISSE 16          // jüngste EREIGNISse
#define NRG_PROBEN 3               // Wiederholungen eines unbeantworteten Auftrags
#define NRG_HALLO_MS 500           // HALLO wiederholen, solange keine HALLO_ANTWORT kommt
#define NRG_NACHLESEN_MS 1000      // danach liest N jede Sekunde eine Einstellung neu (der STM32 ändert manche selbst)
#define NRG_ENDE_STATUS_MS 3000    // so lange ohne STATUS gilt der STM32 für den Kern als still
#define NRG_EIN_FRIST_MS 1000      // so lange wartet EIN nach STANDBY bei Hebel oben höchstens auf den neuen STATUS

typedef enum {
    NRG_AUS = 0,        // noch nichts vom STM32 gehört
    NRG_HALLO,          // HALLO gesendet, wartet auf HALLO_ANTWORT
    NRG_LESEN,          // liest die Einstellungen ein
    NRG_BEREIT,         // alles eingelesen
} nrg_stufe_t;

// Originalplatine: Diese vier Einstellungen ändert auch das Display am Mainboard,
// ohne dass ein Rahmen es N sagt. Beim Nachlesen kommt darum jede zweite Sekunde eine davon dran (jede also alle 8 s), dazu
// sofort die, deren wirksamer Sollwert sich im STATUS geändert hat. Bits für lesen_sofort und fremd.
enum { NRG_B_SOLL_KAFFEE = 0, NRG_B_SOLL_DAMPF, NRG_B_DAMPF_AN, NRG_B_ECO_AN, NRG_BEDIENBAR };

// Wie es um die Leitung steht (n_regel_lage)
typedef enum {
    NRG_L_STILL = 0,               // kein gültiger Rahmen
    NRG_L_OK,
    NRG_L_EINSEITIG,               // die Platine ist zu hören, antwortet aber nicht: Sie hört N nicht
    NRG_L_VERSION,                 // es kommen Rahmen einer anderen Protokollversion
    NRG_L_LADER,                   // Originalplatine: der Lader spricht, das Programm läuft nicht
    NRG_L_UPDATE,                  // die Leitung gehört dem Flasher
} nrg_lage_t;
#define NRG_HALLOS_OFFEN 4         // so viele unbeantwortete HALLO (alle NRG_HALLO_MS) bis „einseitig“

typedef enum { NRG_J_FREI = 0, NRG_J_WARTET, NRG_J_GESENDET, NRG_J_FERTIG } nrg_jstand_t;
typedef enum { NRG_A_BEFEHL = 1, NRG_A_EINST_SCHREIBEN = 2 } nrg_art_t;

// Ergebnis eines fertigen Auftrags: rr_ergebnis_t, oder NRG_E_ZEIT (keine Antwort nach allen Versuchen)
#define NRG_E_ZEIT 255
#define NRG_E_LADER 254            // der Chip steht im Lader, dort gibt es keine Befehle und Einstellungen

typedef struct {
    uint32_t id;                   // 0 = frei; fortlaufend, nie 0
    uint8_t stand;                 // nrg_jstand_t
    uint8_t art;                   // nrg_art_t
    uint8_t folge;
    uint8_t versuche;              // bisher gesendet
    uint8_t ergebnis;              // bei FERTIG
    uint8_t befehl;                // rr_befehl_t
    uint16_t schluessel;           // EINST_SCHREIBEN
    int32_t arg;                   // Argument bzw. Wert
    int32_t wert, min, max;        // Antwort auf EINST_SCHREIBEN (STM32-Stand)
    int64_t gesendet_ms;
    uint32_t absicht;              // Absicht-ID im Kern (0 = keine), für die Meldung bei Ablehnung
    bool gemeldet;                 // der Kern hat das Ergebnis schon ins Journal geschrieben
} nrg_job_t;

typedef enum { NRG_AT_KEINE = 0, NRG_AT_LAEUFT, NRG_AT_FERTIG, NRG_AT_ABGEBROCHEN } nrg_at_t;

typedef struct {
    bool gueltig;
    int32_t wert, min, max;
} nrg_einst_t;

typedef struct {
    int64_t ms;
    uint32_t nr;                   // fortlaufend ab 1
    rr_ereignis_t e;
} nrg_ereignis_t;

typedef void (*nrg_senden_fn)(void *ctx, const uint8_t *daten, size_t n);
// Nachrichten, die nur die Originalplatine schickt (RR_ANZEIGE, RR_DIAG, RR_LADER_ANTWORT), unverändert weitergegeben
typedef void (*nrg_zusatz_fn)(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms);
#define NRG_ZUSATZ 6               // so viele Empfänger (n_anzeige, n_api_platine, n_mini, n_display_roh, n_sprache, Reserve)
#define NRG_DIAG_MS 10000          // so oft fragt n_regel RR_DIAG ab
#define NRG_LADER_MS 1500          // so lange gilt „im Lader“ nach seiner letzten Meldung (er sendet alle 500 ms)
#define NRG_STAU_US 25000          // n_regel_roh wartet, solange mehr als das im Sendepuffer steht (rund 290 Byte)
#define NRG_NOCHMAL_MS 2000        // abgelehnte oder unbeantwortete Nebenaufträge nach so langer Zeit noch einmal

typedef struct n_regel {
    rr_empfang_t emp;
    uint8_t stufe;                 // nrg_stufe_t
    // Zeiten
    int64_t letzter_rahmen_ms;     // letzter gültiger Rahmen vom STM32, -1 = keiner
    int64_t gesendet_ms;           // letzte Sendung irgendeiner Art
    int64_t hallo_ms;              // letztes HALLO, -1 = keins
    uint8_t hallo_folge;
    // Aufträge (FIFO über die Reihenfolge der id)
    nrg_job_t job[NRG_JOBS];
    // Einlesen der Einstellungen
    nrg_einst_t einst[RR_E_ANZAHL];
    uint16_t lese_index;           // nächster zu lesender Schlüssel
    bool lese_offen;               // EINST_LESEN gesendet, Antwort offen
    uint8_t lese_versuche;
    int64_t lese_ms;
    uint16_t gelesen;              // Anzahl gültiger Einträge im Cache
    // Nachlesen im Betrieb: Der STM32 ändert Einstellungen selbst (Einrichtung: Kennlinie, Aufheizraten, Regler; Lernen der
    // Heizströme) und meldet das nicht. Reihum jede Sekunde ein Schlüssel; nach EREIGNIS Einrichtung oder Abstimmung sofort alle.
    uint16_t nach_index;
    bool nach_alle;
    int64_t nach_ms;
    // Nur Originalplatine, siehe NRG_B_*
    uint8_t bedien_index;
    bool nach_bedien;              // zuletzt war eine der vier dran, jetzt wieder die volle Runde
    uint8_t lesen_sofort;
    uint16_t lesen_eine;           // n_regel_nachlesen: Schlüssel + 1, 0 = keiner
    uint8_t fremd;                 // anders als zuletzt bekannt und nicht von N geschrieben; der Kern löscht die Bits
    // Letzter Stand
    bool hallo_da;
    rr_hallo_antwort_t hallo;
    bool status_da;
    rr_status_t status;
    int64_t status_ms;             // Ankunft, -1 = keiner
    uint32_t status_n;
    bool standby_offen;            // STANDBY ist bestätigt: EIN wartet bei Hebel oben auf den STATUS danach (NRG_EIN_FRIST_MS)
    uint32_t standby_status_n;     // status_n bei der Bestätigung
    int64_t standby_ms;
    bool roh_da;
    rr_roh_t roh;
    int64_t roh_ms;
    // Zähler
    uint32_t hallos, verluste, antworten, doppelte, fremde, zeitueberschreitungen;
    uint8_t hallos_offen;          // HALLO seit der letzten HALLO_ANTWORT, bleibt bei 255 stehen
    int64_t version_ms;            // letzter sonst einwandfreier Rahmen mit anderer Protokollversion, -1 = keiner
    bool verloren_gemeldet;
    // Update des STM32 (Ablauf in main/regel.c, Flasher in n_stm_flash.c)
    bool flash_wunsch;             // REST hat ein Update verlangt
    bool flash_erzwingen;          // ... auch bei Versionsgleichheit und ohne Standby-Prüfung des Kerns
    uint8_t flash_start;           // Startart: 0 = nach Lage wählen, 1 = ohne Reset (leerer Chip), 2 = BOOT0 + NRST, 3 = nach BEFEHL BOOTLOADER
    bool flash_ruhe;               // der Flasher hat die Leitung: nichts senden, nichts auswerten
    uint8_t ruhe_lage;             // nrg_lage_t währenddessen (n_cn4.c: Er kann auch nur die Baudrate suchen)
    char flash_text[64];           // Stand für die Anzeige
    int flash_prozent;             // -1 = kein Update
    // Nur Originalplatine
    bool diag_da;
    rr_diag_t diag;
    int64_t diag_ms;
    bool lader_da;                 // zuletzt sprach der Lader, nicht das Programm
    rr_lader_antwort_t lader;
    int64_t lader_ms;
    int64_t diag_frage_ms;         // letzte Abfrage, -1 = seit dem letzten HALLO_ANTWORT keine
    bool diag_fremd;               // die Software auf dem Chip kennt RR_DIAG_LESEN nicht
    bool kalender_offen;           // muss noch hinaus
    uint32_t kalender_job;
    int64_t kalender_ab_ms;        // frühestens dann der nächste Versuch
    bool licht_offen;              // ebenso für RR_B_ANZEIGE_LICHT
    uint32_t licht_job;
    int64_t licht_ab_ms;
    bool schoner_offen;            // ebenso für RR_B_ANZEIGE_SCHONER
    uint32_t schoner_job;
    int64_t schoner_ab_ms;
    int64_t anz_roh_ms;            // letzte RR_ANZ_ROH mit Daten, 0 = kein Roh-Modus: Solange lehnt der Chip Befehle ab
    bool befehle_halten;           // n_sprache.c hat den Roh-Modus: Befehle warten auf dessen Ende, statt abgelehnt zu werden
    // ---- Ab hier lässt n_regel_neu_beginnen alles stehen (senden ist das erste Feld davon): was von außen gesetzt wird und was
    // weiterzählt. Neue Felder dieser Art gehören hierher, alles andere darüber
    nrg_senden_fn senden;
    void *ctx;
    uint16_t s3_version;           // wird in HALLO gesendet
    uint8_t geraet_vorgabe;        // rr_geraet_t, was die Plattform über den Partner weiß (0 = Ersatzplatine); HALLO_ANTWORT geht vor
    bool ohne_senden;              // die Plattform darf nicht senden (keine Sendefreigabe): keine Aufträge annehmen
    int64_t jetzt_ms;              // zuletzt übergebene Zeit
    // Rückruf bei jedem gültigen STATUS (alle 100 ms), nachdem er in status steht (Diagnose, Bezug mit Waage im Kern)
    void (*status_hook)(void *ctx, const rr_status_t *s, int64_t ms);
    void *status_hook_ctx;
    struct { nrg_zusatz_fn f; void *ctx; } zusatz[NRG_ZUSATZ];
    int8_t kalender_soll;          // -1 = nicht gesetzt
    int32_t licht_soll;            // arg von RR_B_ANZEIGE_LICHT, -1 = nicht gesetzt
    int32_t schoner_soll;          // arg von RR_B_ANZEIGE_SCHONER, -1 = nicht gesetzt
    bool abbild_da;                // ein STM32-Abbild ist in die Firmware eingebettet
    uint32_t abbild_groesse, abbild_crc;   // Größe und CRC32 (IEEE) des eingebetteten Abbilds
    // Vorbrühen beim geführten Rückspülen (n_spuelen.c): an der Platine aus, nach außen gilt der Wunsch
    struct {
        bool an;                   // Platine und Wunsch sind getrennt
        int32_t wunsch;            // was App, Display und Rezepte lesen und schreiben
        int32_t ist;               // zuletzt von der Platine gemeldet, -1 = noch nichts
    } vorbr;
    // Selbstabstimmung: Stand und Reglerwerte VOR dem Start je Kessel (Kp, Ki, Kd ×1000), damit „Alte Werte zurück“
    // nach dem Neuladen der Seite noch geht. Gilt bis zum nächsten Start oder Neustart von N.
    uint8_t at_stand[2];           // nrg_at_t
    bool at_alt_da[2];
    int32_t at_alt[2][3];
    // Folgenummern: Befehle und EINST_SCHREIBEN teilen sich eine Zählung
    uint8_t folge;
    uint32_t naechste_job;         // zuletzt vergebene Auftragsnummer
    int64_t leitung_frei_us;       // bis dahin ist die Sendeleitung mit dem beschäftigt, was schon im Puffer steht
    // Der Kern und die Diagnose merken sich, bis wohin sie gelesen haben: Diese Zähler laufen nie zurück
    nrg_ereignis_t ereignis[NRG_EREIGNISSE];
    uint32_t ereignis_n;           // Anzahl seit dem Start (die jüngsten liegen im Ring)
    uint32_t hallo_antworten;
    // Takt des Chips gegen den Quarz von N, aus laufzeit_ms im STATUS. n_takt erkennt Neustarts und Lücken selbst und
    // vergäße sonst, was schon geschrieben ist
    ntk_t takt;
} n_regel_t;

void n_regel_init(n_regel_t *r, nrg_senden_fn senden, void *ctx, uint16_t s3_version, uint8_t folge_start);
// Empfangene Bytes der Leitung. Gültige Rahmen werden sofort verarbeitet (Antworten können gesendet werden).
void n_regel_rein(n_regel_t *r, const uint8_t *daten, size_t n, int64_t ms);
// Alles Gehörte und alle Aufträge vergessen, als wäre N neu gestartet (Quellenwechsel, Ende eines Updates oder der Suche nach der
// Baudrate auf der Trägerplatine). Stehen bleibt der letzte Teil der Struktur: alles von außen Gesetzte (Rückrufe, Vorgaben),
// Folgenummer und Auftragszählung, damit eine alte Auftragsnummer nie einen neuen Auftrag meint, Ereignisse und Taktmessung.
void n_regel_neu_beginnen(n_regel_t *r);
// Auf welcher Platine sitzt der Regelrechner? rr_geraet_t: Kennung aus HALLO_ANTWORT, sonst die Vorgabe der Plattform
int n_regel_geraet(const n_regel_t *r);
// Takt, alle 10–20 ms: HALLO, Wiederholungen, Einlesen, HERZ, Verbindungsverlust.
void n_regel_schritt(n_regel_t *r, int64_t ms);

// Verbindung zum STM32: gültiger Rahmen in den letzten RR_VERBINDUNG_WEG_MS
bool n_regel_verbunden(const n_regel_t *r);
nrg_lage_t n_regel_lage(const n_regel_t *r);
const char *n_regel_lage_text(int lage);       // "still", "ok", "einseitig", "version", "lader", "update"
// Alter des letzten STATUS in ms, < 0 = noch keiner
int64_t n_regel_status_alter(const n_regel_t *r);
bool n_regel_bereit(const n_regel_t *r);       // alle Einstellungen im Cache

// Aufträge einreihen. Rückgabe: Job-Nummer (> 0) oder 0, wenn die Warteschlange voll ist oder N nicht senden darf (ohne_senden).
uint32_t n_regel_befehl(n_regel_t *r, uint8_t befehl, int32_t arg, uint32_t absicht);
uint32_t n_regel_einst_schreiben(n_regel_t *r, uint16_t schluessel, int32_t wert, uint32_t absicht);
void n_regel_nachlesen(n_regel_t *r, uint16_t schluessel);   // diese Einstellung gleich neu lesen (am Display geändert)
bool n_regel_job_nach_bezug(const n_regel_t *r, const nrg_job_t *j);   // offen und bis zum Bezugsende zurückgehalten
const nrg_job_t *n_regel_job(const n_regel_t *r, uint32_t id);   // NULL = unbekannt oder schon verdrängt
// Der Cache; NULL = unbekannter Schlüssel oder noch nicht gelesen
const nrg_einst_t *n_regel_einst(const n_regel_t *r, uint16_t schluessel);
// Schalter „Vorbrühen“ zeitweise anders stellen, als gewünscht ist. Von beginnen bis ende zeigen und ändern n_regel_einst und
// n_regel_einst_schreiben nur den Wunsch, an die Platine geht allein n_regel_vorbr_stellen. n_regel_vorbr_an: der echte Stand
void n_regel_vorbr_beginnen(n_regel_t *r, int32_t wunsch, int32_t ist);
void n_regel_vorbr_ende(n_regel_t *r);
uint32_t n_regel_vorbr_stellen(n_regel_t *r, int32_t wert);
bool n_regel_vorbr_offen(const n_regel_t *r);      // ein Auftrag dafür ist noch unterwegs
bool n_regel_vorbr_an(const n_regel_t *r);
// Vorbrühen läuft: Zustand Bezug, die Einstellung ist an und die Zeit steht noch auf 0 (Hauptplatine ab 1.12: bezug_ds zählt erst ab
// dem Ende der Pause; bis 1.11 zählt es ab dem Hebel, dann gilt hier nur der erste Augenblick). Die einzige Stelle dafür, alle anderen fragen sie
bool n_regel_vorbrueht(const n_regel_t *r);
const nrg_ereignis_t *n_regel_ereignis(const n_regel_t *r, uint32_t nr);   // nr ab 1; NULL = verdrängt oder noch nicht da

// ------------------------------------------------------------------ Nur Originalplatine mit eigener Software (geraet = 2)
// Empfänger für RR_ANZEIGE, RR_DIAG, RR_LADER_ANTWORT, RR_ANZ_ROH_ANTWORT und RR_ANTWORT auf RR_ANZ_SCHREIBEN, RR_ANZ_ROH und RR_MINI
// anmelden (dieselbe Funktion mit demselben ctx nur einmal). Er läuft unter der Sperre des Kerns, mitten in n_regel_rein. Bleibt über n_regel_neu_beginnen hinweg angemeldet.
// false = kein Platz (NRG_ZUSATZ).
bool n_regel_zusatz(n_regel_t *r, nrg_zusatz_fn f, void *ctx);
// Nachricht ohne Auftrag senden, z. B. RR_ANZ_SCHREIBEN. Ohne Wiederholung, eine Antwort sieht nur der Empfänger oben.
// false = nicht gesendet: keine Originalplatine, keine Verbindung, keine Sendefreigabe, zu lang oder diese Runde schon genug
// gesendet (dann im nächsten Takt noch einmal). RR_BEFEHL geht als Auftrag mit Wiederholung hinaus wie bei n_regel_befehl.
bool n_regel_roh(n_regel_t *r, uint8_t typ, const uint8_t *nutz, size_t n);
// Letzte RR_DIAG, NULL = noch keine seit dem Beginn der Verbindung. n_regel fragt sie selbst regelmäßig ab.
const rr_diag_t *n_regel_diag(const n_regel_t *r, int64_t *alter_ms);
// Steht der Chip im Lader? Seine letzte Meldung (er sendet alle 500 ms von selbst), sonst NULL. Solange sie gilt, sendet
// n_regel nichts, n_regel_verbunden ist falsch und offene Aufträge enden mit NRG_E_LADER.
const rr_lader_antwort_t *n_regel_lader(const n_regel_t *r, int64_t *alter_ms);
// Schalter „Kalender“ im Menü des Displays (RR_B_ANZEIGE_KALENDER). n_regel schickt ihn bei jeder Änderung, nach jedem
// Neustart des Chips und wenn das Display neu da ist.
void n_regel_kalender(n_regel_t *r, bool an);
// Helligkeit des Displays und Status-LED (RR_B_ANZEIGE_LICHT, arg wie in rr_protokoll.h). n_regel schickt ihn bei jeder Änderung,
// nach jedem Verbinden und wenn das Display neu da ist, nur an die Originalplatine ab fw_version RR_ANZ_LICHT_AB.
void n_regel_licht(n_regel_t *r, int32_t arg);
// Abdunkeln des großen Displays (RR_B_ANZEIGE_SCHONER), ebenso, ab fw_version RR_SCHONER_AB
void n_regel_schoner(n_regel_t *r, int32_t arg);
// Gemessene Taktabweichung ausgleichen: schreibt den Vorschlag (ntk_ergebnis) nach takt_korrektur. Nur auf Befehl des
// Benutzers rufen. Rückgabe wie n_regel_einst_schreiben, 0 auch, wenn nichts Verlässliches gemessen oder nichts nötig ist. Wirkt nach RR_B_NEUSTART.
uint32_t n_regel_takt_uebernehmen(n_regel_t *r, uint32_t absicht);

// Update: solange ruhe = true, sendet und liest n_regel nichts (die Leitung gehört dem Flasher). Offene Aufträge und solche, die
// währenddessen kommen, enden mit NRG_E_ZEIT: Ein „Ein“ von vor dem Update darf danach nicht mehr ankommen.
// Beim Ende (ruhe = false) beginnt die Verbindung neu mit HALLO, alle Einstellungen werden neu gelesen.
void n_regel_ruhe(n_regel_t *r, bool ruhe);
// Vor dem Start einer Selbstabstimmung: Reglerwerte des Kessels (0 Kaffee, 1 Dampf) aus dem Cache merken
void n_regel_at_merken(n_regel_t *r, int kessel);

const char *n_regel_stufe_text(int stufe);
const char *n_regel_ergebnis_text(int ergebnis);   // rr_ergebnis_t oder NRG_E_ZEIT

#ifdef __cplusplus
}
#endif
