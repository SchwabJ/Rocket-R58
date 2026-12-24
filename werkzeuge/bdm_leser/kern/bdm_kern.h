// BDM-Leser für den MC9S08PA32A, plattformneutraler Kern. Er kann nur lesen: SYNC, Status lesen (0xE4) und
// ein Byte mit Status lesen (0xE1). Andere Befehle gibt es hier nicht.
// („§“ meint dieses Dokument, „RM“ das MC9S08PA60 Reference Manual Rev. 3).
//
// Die Plattform liefert bdm_port.h (ESP: esp/components/bdm_kern/port, Test: test/bdm_port.h) mit:
//   bdm_takt()        Taktzähler (CPU-Takte, läuft über)      bdm_warte_bis(t)  wartet, bis bdm_takt() >= t
//   bdm_low()         Leitung low treiben                     bdm_high()        Leitung high treiben (nur nach low)
//   bdm_los()         Leitung freigeben                       bdm_pegel()       1 = high
//   bdm_sperren()/bdm_freigeben(x)  Unterbrechungen           bdm_pause_us(us)  lange Pause, Unterbrechungen frei
//   bdm_pull(r)       nur für den Leitungstest: 1 = Pull-up, -1 = Pull-down, 0 = aus
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define BDM_SYNC_ANZAHL 8
#define BDM_KENNUNG_ANZAHL 16
#define BDM_ZUSTAND_ANZAHL 3
#define BDM_BLOCK_MAX 128
#define BDM_REGISTER_LESEN 2
#define BDM_REGISTER_MAX 32

#define BDM_FLASH_ANFANG 0x8000u
#define BDM_FLASH_LAENGE 32768u
#define BDM_EEPROM_ANFANG 0x3100u
#define BDM_EEPROM_LAENGE 256u

typedef enum {
    BDM_OK = 0,
    BDM_VERBOTEN,       // Befehl oder Adresse steht nicht auf der Liste, nichts gesendet
    BDM_LEITUNG_LOW,    // steigt nach dem Loslassen nicht: Brücke steckt noch, kein Chip oder Chip ohne Spannung
    BDM_LEITUNG_HIGH,   // lässt sich nicht auf low ziehen: Kurzschluss nach 3,3 V
    BDM_UNRUHIG,        // Leitung bleibt in der Ruhezeit nicht high
    BDM_KEINE_ANTWORT,  // kein SYNC
    BDM_SYNC_SCHWANKT,  // SYNC-Messungen über 2 % auseinander oder Takt gegenüber dem Anfang verschoben
    BDM_TAKT_BEREICH,   // BDC-Takt außerhalb 4…12 MHz
    BDM_ZEITFEHLER,     // eigene Flanke zu spät, Befehl abgebrochen
    BDM_PEGELFEHLER,    // Leitung folgt nicht, Befehl abgebrochen
    BDM_STATUSFEHLER,   // Statusbyte nicht 0xC8
    BDM_ZUSTAND         // im jetzigen Zustand nicht erlaubt
} bdm_ergebnis_t;

typedef enum {
    BDM_KEIN_URTEIL = 0,  // Verbindung nicht bewiesen
    BDM_LAEUFT,           // Status dauerhaft 0x00: normaler Start statt Hintergrundmodus (§4.4)
    BDM_OFFEN,
    BDM_GESPERRT,
    BDM_RESETFEHLER,      // FSTAT Bits 1–0 gesetzt (§5.3)
    BDM_UNKLAR
} bdm_urteil_t;

typedef enum {
    BDM_Z_HALTEN = 0,  // BKGD low, wartet
    BDM_Z_OFFEN,       // verbunden, Urteil „offen“, Lesen erlaubt
    BDM_Z_GESPERRT,    // BKGD low, nichts mehr erlaubt
    BDM_Z_FERTIG,      // BKGD low, Abschluss gelesen
    BDM_Z_FEHLER       // BKGD low, Versuch gescheitert
} bdm_zustand_t;

// Alle Zeiten in CPU-Takten ab der eigenen fallenden Flanke, nach jedem SYNC neu gerechnet
typedef struct {
    uint32_t low1, low0, high, low_l;   // Dauer low für 1, für 0, High-Impuls, low beim Lesen
    uint32_t pruef1, pruef0, abtast;    // Rücklesen einer 1 bzw. 0, Abtasten beim Lesen
    uint32_t bit, d, luecke;            // Bitlänge, Pause im Befehl, Ruhe vor jedem Befehl
    uint32_t spaet1, spaet_l, spaet_a, abstand_max;  // späteste erlaubte Zeitpunkte
    uint32_t unsicher;                  // so genau muss der Zeitpunkt der eigenen Flanke bekannt sein
} bdm_zeiten_t;

typedef struct {
    bdm_ergebnis_t ergebnis;
    bdm_urteil_t urteil;
    uint32_t anstieg;                    // CPU-Takte bis high beim ersten Loslassen, nur über den Pull-up
    uint32_t sync[BDM_SYNC_ANZAHL];      // CPU-Takte für 128 BDC-Takte
    uint8_t status[BDM_KENNUNG_ANZAHL], sdidh[BDM_KENNUNG_ANZAHL], sdidl[BDM_KENNUNG_ANZAHL], srs[BDM_KENNUNG_ANZAHL];
    uint8_t fclkdiv[BDM_ZUSTAND_ANZAHL], fstat[BDM_ZUSTAND_ANZAHL], fsec[BDM_ZUSTAND_ANZAHL], nvfsec[BDM_ZUSTAND_ANZAHL];
    uint8_t n_sync, n_status, n_sdidh, n_sdidl, n_srs, n_fclkdiv, n_fstat, n_fsec, n_nvfsec;  // wirklich gelesene Werte
} bdm_befund_t;

typedef struct {
    bdm_zustand_t zustand;
    bool startpegel;         // Pegel an BKGD beim Start des ESP, bevor er selbst low zog
    bdm_zeiten_t z;
    uint32_t sync, sync_anfang;  // letzte Messung, Mittel beim Verbinden
    uint32_t laufzeit;       // CPU-Takte vom Schalten bis zum gelesenen Pegel (Ausgang, Leitung, Eingang)
    uint32_t flanke, flanke_nach;  // letzte eigene fallende Flanke: Zeit direkt davor und direkt danach
    uint32_t abstand;        // Sollabstand zur nächsten
    uint32_t wiederholt;     // wegen Zeit- oder Pegelfehler wiederholte Befehle
    uint8_t letzter_status;
} bdm_t;

typedef struct {
    uint8_t pulldown, pullup, getrieben;  // gelesener Pegel mit Pull-down, mit Pull-up, beim Low-Treiben
} bdm_leitung_t;

extern const uint16_t bdm_register[];   // Registerstände fürs Protokoll, ohne Nebenwirkung beim Lesen
extern const uint8_t bdm_register_anzahl;

bool bdm_adresse_erlaubt(uint16_t adresse);

// Nach dem Start: startpegel = Pegel vor dem ersten eigenen Low. Danach hält der Kern BKGD low.
void bdm_start(bdm_t *b, bool startpegel);
void bdm_halten(void);
bdm_ergebnis_t bdm_leitungstest(bdm_t *b, bdm_leitung_t *l);
// Einstieg ab §4.3 Schritt 3, SYNC, Verbindung beweisen, Sperre auswerten
void bdm_verbinden(bdm_t *b, bdm_befund_t *f);
bdm_ergebnis_t bdm_block(bdm_t *b, uint16_t adresse, uint32_t laenge, uint8_t *ziel);
bdm_ergebnis_t bdm_register_lesen(bdm_t *b, uint8_t *ziel);  // bdm_register_anzahl × BDM_REGISTER_LESEN
// Endprüfung (0x3020, 0x3026, 0x3027 und Status je 3-mal), danach BKGD low und Schluss
bdm_ergebnis_t bdm_abschluss(bdm_t *b, uint8_t fclkdiv[3], uint8_t fstat[3], uint8_t ferstat[3], uint8_t status[3]);
