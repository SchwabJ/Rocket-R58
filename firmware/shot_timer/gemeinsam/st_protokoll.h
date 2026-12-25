// Leitung vom ESP zum Shot-Timer: 9600 Baud, 8N1, Ruhe high. Antworten gibt es nur auf Befehle (st_update.h). Ein Rahmen alle 100 ms, 12 Byte = 12,5 ms.
// Der Rahmen trägt immer den ganzen Stand, die Uhr zählt also nicht selbst: Fehlt ein Rahmen, stimmt der nächste trotzdem.
// Dieselbe Datei benutzen der OLED-Chip (SDCC) und der ESP (GCC).
//
//   0  0xA5
//   1  Version (ST_VERSION)
//   2  Lage (st_lage_t)
//   3  Dauer des laufenden oder letzten Bezugs in 0,1 s, oberes Byte zuerst. Bei ST_HEIZT mit ST_REST: Vorwärmen, siehe unten
//   5  was gerade läuft (ST_L_*), ungefiltert: Dass Heizungen takten, gleicht der Timer aus
//   6  Helligkeit 0..100 %
//   7  Bits 0–1 Drehung in 90°-Schritten, Bit 2 Controller (0 SSD1306, 1 SH1106), Rest 0
//   8  Bildmitte: obere 4 Bit waagrecht, untere 4 Bit senkrecht, je -8..7 Pixel
//   9  so lange bleibt die letzte Zeit nach dem Bezug stehen, Sekunden (0..60). Bei ST_BEZUG mit Waage: das Gewicht, siehe unten
//  10  CRC-16/CCITT-FALSE über Byte 0..9, oberes Byte zuerst
//
// Vorwärmen (ab Version 6 des Displays): Die Kessel haben ihr Soll, die Durchwärmzeit läuft noch. Das ist keine eigene Lage, denn ältere Displays
// verwerfen eine unbekannte und zeigen „Keine Daten“, und ihre Version erfährt der ESP über die Hauptplatine nicht. Der Rahmen heißt deshalb weiter
// ST_HEIZT und trägt statt der Dauer ST_REST | Restzeit in Sekunden. Ältere Displays lesen die Dauer nur im ersten Rahmen nach einem Bezug und
// zeigen sonst „Heizt“ wie bisher. Gleich nach einem Bezug schickt der ESP deshalb noch die echte Dauer.
//
// Gewicht (ab Version 7 des Displays): Im Bezug braucht die Haltezeit niemand, Byte 9 trägt dann ST_GEWICHT + ganze Gramm. Ältere Displays beachten
// das Feld im Bezug nicht und zeigen die Symbole wie bisher. Ein älterer ESP schickt dort höchstens 60, Version 7 hält das nie für ein Gewicht. Mit
// dem Ende des Bezugs steht wieder die Haltezeit darin.
//
// Die Sprache der Wörter kommt in einem eigenen Rahmen derselben Länge: Byte 2 = ST_SPRACHE, Byte 3 = Nummer, Rest 0. Ab Version 5 des
// Displays, ältere verwerfen ihn wie jede unbekannte Lage. Der ESP wiederholt ihn, denn das Display merkt sich die Sprache nur bis zum Ausschalten.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "st_crc.h"
#include "st_update.h"

#define ST_BAUD 9600u
#define ST_KENNUNG 0xA5u
#define ST_VERSION 2u
#define ST_LAENGE 12u

#define ST_L_PUMPE 1u    // Pumpe, auch beim Bezug
#define ST_L_FUELLT 2u   // Füllventil offen oder Zustand Füllen
#define ST_L_KAFFEE 4u   // Kaffee: Bezug oder Aufheizen, nicht das Warmhalten. Der ESP entscheidet mit st_symbole()
#define ST_L_DAMPF 8u    // Dampf: ebenso, dazu Dampf ziehen
#define ST_L_ALLE 15u

typedef enum {
    ST_DUNKEL = 0,  // Maschine aus, Eco oder Anzeige abgeschaltet
    ST_HEIZT,       // Aufheizen
    ST_BEREIT,
    ST_BEZUG,
    ST_SPUELT,
    ST_ENTKALKT,
    ST_SERVICE,
    ST_FEHLER,
    ST_VORBRUEHEN,   // Bezug läuft an: Pumpe kurz an, Pause. Ab Version 4, ältere lehnen den Rahmen ab
    ST_LAGEN
} st_lage_t;
#define ST_REST 0x8000u            // in dauer_ds bei ST_HEIZT: Vorwärmen, die unteren 15 Bit sind die Restzeit in s
#define ST_REST_MAX 5999u          // 99:59. Darüber: Restzeit unbekannt, das Display zeigt keine Zahl
#define ST_REST_UNBEKANNT 0x7FFFu
#define st_vorwaermt(r) ((r)->lage == ST_HEIZT && ((r)->dauer_ds & ST_REST))
#define ST_GEWICHT 61u             // in halten_s bei ST_BEZUG: ab hier ST_GEWICHT + Gramm
#define ST_GEWICHT_MAX 194u        // mehr passt nicht in das Byte, darüber schickt der ESP keins
#define ST_SPRACHE 0x80u   // statt einer Lage: ein Rahmen mit der Sprache
#define ST_SPRACHEN 5u     // wie die Einstellung „sprache“ der Hauptplatine: 0 Italiano, 1 English, 2 Deutsch, 3 Français, 4 Svenska
#define ST_DEUTSCH 2u

typedef struct {
    uint8_t lage;        // st_lage_t
    uint16_t dauer_ds;   // bei ST_HEIZT auch ST_REST | Sekunden
    uint8_t laeuft;      // ST_L_*
    uint8_t helligkeit;
    uint8_t drehung;     // 0..3, im Uhrzeigersinn
    uint8_t sh1106;      // 0 oder 1
    int8_t mitte_x, mitte_y;
    uint8_t halten_s;    // bei ST_BEZUG auch ST_GEWICHT + Gramm
} st_rahmen_t;

typedef struct {
    uint8_t puffer[ST_LAENGE], n;
} st_empfaenger_t;  // Anfang: alles 0

// false: ein Wert liegt außerhalb seines Bereichs, aus bleibt unberührt
bool st_kodieren(const st_rahmen_t *r, uint8_t aus[ST_LAENGE]);
bool st_kodieren_sprache(uint8_t sprache, uint8_t aus[ST_LAENGE]);
// ST_KAM_RAHMEN: Mit diesem Byte ist ein gültiger Rahmen fertig und steht in r. ST_KAM_BEFEHL: ein Befehl, er steht noch in e->puffer.
// ST_KAM_SPRACHE: st_sprache(e) sagt welche
enum { ST_NICHTS = 0, ST_KAM_RAHMEN, ST_KAM_BEFEHL, ST_KAM_SPRACHE };
#define st_sprache(e) ((e)->puffer[3])
uint8_t st_empfange(st_empfaenger_t *e, uint8_t byte, st_rahmen_t *r);
