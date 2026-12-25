// ESP-Seite von st_update.h: fragt den Shot-Timer nach seiner Version und schickt ihm ein neues Programm. Kein Puffer, keine Hardware.
//
// Benutzung: st_sender_frage() oder st_sender_start(), dann alle paar ms st_sender_takt(). Liefert es n > 0, die n Byte aus `aus` sofort senden.
// Jedes empfangene Byte an st_sender_byte() geben, auch das eigene Echo: Beide Richtungen teilen sich eine Ader. Solange st_sender_laeuft(),
// dürfen keine Anzeigerahmen dazwischen.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "st_update.h"

typedef enum {
    ST_S_LAEUFT = 0,
    ST_S_FERTIG,          // Frage beantwortet oder neues Programm läuft und hat sich gemeldet
    ST_S_SCHON_DA,        // dieses Programm lief schon
    ST_S_DATEI,           // Datei passt nicht zu diesem Chip oder ist beschädigt
    ST_S_STUMM,           // keine Antwort: Leitung, Brücke an J2 oder Chip
    ST_S_FLASH,           // der Chip kann nicht schreiben
    ST_S_STARTET_NICHT    // angekommen und geprüft, aber das Programm meldet sich nicht
} st_s_ergebnis_t;

typedef struct {
    const uint8_t *datei;
    uint16_t laenge;
    uint8_t ergebnis;     // st_s_ergebnis_t
    uint8_t phase, sektor, versuche, runden;
    bool wartet;          // auf eine Antwort
    uint32_t ab;          // ms: vorher nichts senden, beim Warten: so lange gilt die Frage noch
    uint32_t hoert_ab;    // ms: vorher ist alles Echo
    uint32_t schluss;     // ms: dann ist diese Phase gescheitert
    uint8_t fenster[ST_ANTWORT_LAENGE];
    uint8_t fortschritt;  // 0..100 %
    uint8_t von;          // Wer zuletzt geantwortet hat, ST_VON_*
    uint16_t pruefsumme, version;  // was er meldete; beim Lader: die des laufenden Auftrags
} st_sender_t;

bool st_datei_gut(const uint8_t *datei, uint32_t laenge);
void st_sender_frage(st_sender_t *s, uint32_t ms);
bool st_sender_start(st_sender_t *s, const uint8_t *datei, uint32_t laenge, uint32_t ms);
uint16_t st_sender_takt(st_sender_t *s, uint32_t ms, uint8_t aus[ST_SEKTOR_LAENGE]);
void st_sender_byte(st_sender_t *s, uint8_t b, uint32_t ms);
static inline bool st_sender_laeuft(const st_sender_t *s) { return s->ergebnis == ST_S_LAEUFT; }

// Dasselbe ohne Antworten, für den Weg ESP -> Hauptplatine -> CN9. Ob es geklappt hat, sieht man nur am Glas.
//
// Benutzung: st_blind_start(), dann st_blind_byte() rufen, sobald die Hauptplatine das vorige Byte abgenommen hat. Es liefert das nächste Byte oder
// -1 für Pause (dann nach ein paar ms wieder fragen). Innerhalb eines Rahmens dürfen zwischen zwei Bytes höchstens ST_BLIND_LUECKE_MS liegen,
// sonst verwirft der Lader ihn. War die Lücke größer, kommt der Rahmen noch einmal, spätestens nach ST_BLIND_ERNEUT Malen gibt der Sender auf
// (laeuft = false, fortschritt < 100). Zwischen zwei Rahmen muss die Leitung ruhig sein, dafür sorgen die Pausen.
#define ST_BLIND_LUECKE_MS 15u
#define ST_BLIND_ERNEUT 100u

typedef struct {
    const uint8_t *datei;
    uint16_t laenge, n, stelle;
    uint8_t phase, sektor, mal, runde, runden;
    bool laeuft;
    uint8_t fortschritt;  // 0..100 %
    uint32_t ab;          // ms: vorher Pause
    uint32_t letztes;     // ms: voriges Byte
    uint16_t wiederholt;  // Rahmen, die wegen einer Lücke noch einmal kamen
    uint8_t erneut;       // dieser Rahmen bisher
    uint8_t rahmen[ST_SEKTOR_LAENGE];
} st_blind_t;

bool st_blind_start(st_blind_t *s, const uint8_t *datei, uint32_t laenge, uint8_t runden, uint32_t ms);   // false: Datei passt nicht
int16_t st_blind_byte(st_blind_t *s, uint32_t ms);
