// Neue Software für die Originalplatine über CN4, mit dem Lader im Chip (firmware/gemeinsam/rr_protokoll.h, RR_LADER). Plattformneutral.
// Die Vorsilbe nl_ gehört schon n_logik.
//
// Ablauf eines Updates: Einstieg → BEGINN (löscht) → SCHREIBEN → ABSCHLUSS (Lader prüft die CRC-32) → START → prüfen, dass genau
// die neue Version mit der richtigen Prüfsumme läuft. Der Chip hat keinen Platz für zwei Programme: Bricht es ab, bleibt er im
// Lader stehen (alle Lasten aus), das Abbild liegt weiter im ESP, und ein neuer Lauf beginnt von vorn.
//
// Drei Wege hinein:
//   Programm läuft      nur im Standby oder im Zustand FEHLER, nur geraet = 2. n_regel schickt RR_B_BOOTLOADER (Rückruf einstieg)
//   Chip im Lader       er meldet sich alle 500 ms von selbst: Programm fehlt, ist beschädigt oder startet immer wieder neu
//   Rettung             es ist nichts zu hören: INFO ununterbrochen senden, während jemand die Maschine aus- und wieder einschaltet.
//                       Der Lader hört nach dem Einschalten 5 s zu (LADER_FENSTER in lader.s). In der Maschine geht der ESP mit aus:
//                       Den Wunsch merkt sich n_api_flash im NVS und beginnt gleich nach dem Start wieder (n_flash_fortsetzen)
//
// Von selbst schreibt n_lader nie. Er beginnt nur auf nla_starten(), also auf Befehl des Benutzers. Einzige Ausnahme nach einem
// Neustart des ESP ist die Rettung, die der Benutzer vor dem Ausschalten begonnen hat.
//
// Anbindung (main/leitung.c), alles unter der Kern-Sperre:
//   - nla_empfang bekommt JEDES empfangene Byte, auch solange nla_aktiv() falsch ist: Hier liest er STATUS, HALLO_ANTWORT und die
//     Meldungen des Laders mit. nla_aktiv() entscheidet nur, ob n_regel dieselben Bytes auch bekommt und senden darf.
//   - nla_takt spätestens alle 10 ms.
//   - Fällt nla_aktiv() von wahr auf falsch, läuft ein anderes Programm als vorher: n_regel_neu_beginnen().
//   - Während des Einstiegs ist nla_aktiv() noch falsch, denn den Befehl schickt n_regel. Sein Ergebnis bringt
//     nla_einstieg_ergebnis(). Kommt es nicht, entscheidet, ob STATUS verstummt.
//   - ms ist eine monoton laufende Zeit, nicht die Wanduhr.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rr_protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

// ------------------------------------------------------------------ Abbild (rocket_app.bin: Bytes ab 0x8000 samt Kopf)
#define NLA_ANFANG 0x8000u             // wie HAL_KOPF und HAL_LADER (firmware/original/hal/hal_konst.h)
#define NLA_ENDE 0xF800u
#define NLA_ABBILD_MAX (NLA_ENDE - NLA_ANFANG)   // 30.720 Byte, harte Grenze im Plan
#define NLA_KOPF 40u                   // HAL_K_CODE: Kopf und Sprungtabelle

typedef struct {
    const uint8_t *d;                  // muss bis zum Ende des Laufs stehen bleiben
    uint32_t n;                        // Byte, = Länge im Kopf
    uint32_t crc;                      // CRC-32 aus dem Kopf, dieselbe wie bild_crc in HALLO_ANTWORT und prog_crc im Lader
    uint16_t version;                  // wie fw_version
    uint16_t start;                    // Adresse von hal_start
} nla_abbild_t;

// Kopf, Länge, Aufbau, Sprungtabelle und CRC-32 prüfen. false: *grund = Text für den Benutzer
bool nla_abbild_pruefen(const uint8_t *d, size_t n, nla_abbild_t *a, const char **grund);

// ------------------------------------------------------------------ Automat
typedef struct {
    void *ctx;
    // Bytes auf die Leitung, durch das Sendetor (nsw_senden). false = Tor zu, nichts gesendet
    bool (*raus)(void *ctx, const uint8_t *d, size_t n);
    // Nur Rettung: dieselben Bytes ohne vorher etwas gehört zu haben. Nur mit Sendefreigabe, nur an CN4, nur solange die Maschine
    // Strom liefert. Kommt nur nach nla_starten(), und nur RR_L_INFO. NULL = nicht an CN4: keine Rettung, und die Baudrate bleibt,
    // wie sie ist, solange kein Lauf sie braucht
    bool (*raus_blind)(void *ctx, const uint8_t *d, size_t n);
    // Baudrate der Leitung umstellen, nachdem alles Gesendete hinaus ist; den Empfangspuffer verwerfen
    void (*baud)(void *ctx, uint32_t baudrate);
    // n_regel soll RR_B_BOOTLOADER mit RR_BOOTLOADER_MAGIE schicken. false = nicht angenommen
    bool (*einstieg)(void *ctx);
    uint16_t s3_version;               // im HALLO nach dem Start, wie bei n_regel_init
} nla_rueckrufe_t;

typedef enum {
    NLA_RUHE = 0,                      // kein Lauf
    NLA_VORBEREITEN,
    NLA_EINSTIEG,
    NLA_LOESCHEN,
    NLA_SCHREIBEN,
    NLA_PRUEFEN,
    NLA_STARTEN,
    NLA_FERTIG,                        // Ergebnis des letzten Laufs, bleibt bis zum nächsten stehen
    NLA_FEHLER,
} nla_schritt_t;

typedef enum { NLA_M_UNBEKANNT = 0, NLA_M_PROGRAMM, NLA_M_LADER, NLA_M_ORIGINAL } nla_modus_t;

typedef struct nla {
    nla_rueckrufe_t r;
    int64_t ms;                        // zuletzt übergebene Zeit
    // Was auf dem Chip läuft, nur mitgehört. Zeiten: -1 = nichts
    rr_empfang_t emp;
    int64_t programm_ms, lader_ms;     // letzter gültiger Rahmen des Programms bzw. des Laders
    int64_t status_ms;
    uint8_t zustand;                   // rr_zustand_t
    uint32_t fehler_bits;              // aktiv und verriegelt aus demselben STATUS, Bit = Fehlernummer
    bool hallo_da;                     // seit das Programm zuletzt neu zu hören war
    rr_hallo_antwort_t hallo;
    rr_lader_antwort_t lader;
    uint8_t lader_version;             // aus RR_LADER_ANTWORT oder RR_DIAG, 0 = unbekannt
    uint32_t roh;                      // Byte seit dem letzten gültigen Rahmen
    uint8_t davor;                     // vorletztes Byte, für 5A A5
    int64_t rocket_ms;                 // zuletzt 5A A5 gesehen: So beginnt jeder Rahmen von Rockets Software (DGUS)
    // Baudrate suchen (nur zuhören)
    uint32_t baudrate;
    bool sucht;
    uint8_t stufe;                     // Platz in der Folge 0, +1, -1 … -4 %
    uint8_t runden;
    int64_t stufe_ms, gut_ms, pause_ms;   // Beginn der Stufe, letzter gültiger Rahmen, nächste Suche ohne Lauf frühestens dann
    // Lauf
    uint8_t schritt;                   // nla_schritt_t
    uint8_t phase;                     // P_* in n_lader.c
    int64_t phase_ms, lauf_ms, ende_ms;
    nla_abbild_t a;
    uint32_t stelle;                   // nächster Block, Versatz ab NLA_ANFANG
    bool offen;                        // eine Anfrage wartet auf Antwort
    uint8_t op, folge, versuche;
    int64_t gefragt_ms, hallo_frage_ms;
    uint8_t von_vorn, suchen, einstiege, starts;   // begrenzte Neuanfänge je Lauf
    bool gebeten, abbruch;
    int prozent;
    char text[96], fehler[128];
    void (*ende)(void *ctx, bool ok, const char *text);   // am Ende jedes Laufs, unter der Kern-Sperre
    void *ende_ctx;
} nla_t;

void nla_init(nla_t *n, const nla_rueckrufe_t *r);
void nla_empfang(nla_t *n, const uint8_t *d, size_t len);
void nla_takt(nla_t *n, int64_t ms);
// Wahr: Die Leitung gehört n_lader (er sucht die Baudrate oder spricht mit dem Lader). n_regel bekommt keine Bytes und sendet nichts
bool nla_aktiv(const nla_t *n);
// Ergebnis von RR_B_BOOTLOADER aus n_regel (rr_ergebnis_t oder NRG_E_*). Außerhalb des Einstiegs ohne Wirkung
void nla_einstieg_ergebnis(nla_t *n, int ergebnis);

// Darf ein Update jetzt beginnen? NULL = ja, sonst der Grund für den Benutzer
const char *nla_sperre(const nla_t *n);
// Lauf beginnen. a->d muss bis zum Ende stehen bleiben. NULL = begonnen, sonst der Grund
const char *nla_starten(nla_t *n, const nla_abbild_t *a);
// Laufendes Update nach dem laufenden Block beenden. Der Chip bleibt, wo er ist (nach dem Löschen im Lader). false = es läuft keins
bool nla_abbrechen(nla_t *n);
bool nla_laeuft(const nla_t *n);
bool nla_wartet(const nla_t *n);             // Rettung: Der Benutzer soll die Maschine aus- und wieder einschalten

nla_modus_t nla_modus(const nla_t *n);
int nla_prozent(const nla_t *n);
const char *nla_text(const nla_t *n);       // was gerade geschieht, "" = nichts
const char *nla_fehler(const nla_t *n);     // NULL = keiner
int64_t nla_seit_ms(const nla_t *n);        // Dauer des laufenden, sonst Zeit seit dem Ende des letzten Laufs; -1 = noch keiner

#ifdef __cplusplus
}
#endif
