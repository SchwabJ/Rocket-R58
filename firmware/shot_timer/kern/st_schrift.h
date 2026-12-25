// Alle Bilder der Anzeige, erzeugt von werkzeuge/schrift.py
#pragma once
#include <stdint.h>
#include "st_logik.h"

typedef struct {
    const uint8_t *bits;   // je Zeile: wie oft sie sich wiederholt, dann ihre Bytes, höchstes Bit links
    uint8_t x, y;          // linke obere Ecke in den 64 x 64 Punkten des Betrachters
    uint8_t bytes, hoehe;  // Bytes je Zeile, Zahl der Zeilen
} st_form_t;

typedef struct {
    uint8_t breite, mitte;   // Vorschub je Ziffer, Mitte der ganzen Zahl
    st_form_t ziffer[10];    // x zählt hier ab dem Anfang der Ziffer
} st_ziffern_t;

typedef struct {
    st_form_t f;             // x zählt ab dem Anfang des Zeichens, y ab der Oberkante der Zeile
    uint8_t breite;          // Vorschub
} st_zeichen_t;

extern const st_ziffern_t st_gross, st_mittel, st_klein;   // nach dem Bezug, während, ab 100 s
extern const st_form_t st_symbole[ST_SYMBOLE][3];          // eins allein, das linke von zweien, das mittlere von dreien
extern const st_form_t st_reihe[ST_SYMBOLE];               // klein, unter der Zeit, einzeln in der Mitte
extern const uint8_t st_reihe_breite[ST_SYMBOLE];
extern const st_form_t st_warnung, st_logo, st_bereit;
extern const st_form_t st_stoppuhr, st_doppelpunkt;        // Vorwärmen; der Doppelpunkt in doppelter Größe wie die Ziffern, x ab seinem Anfang
// Wörter aus Buchstaben: Spalte und Zeile des Anfangs, dann die Nummern der Zeichen, das letzte mit ST_LETZTES. Sprachen wie im Protokoll
#define ST_LETZTES 0x80u
extern const st_zeichen_t st_buchstaben[];
#define ST_GRAMM 62u       // Nummer des „g“ mit 16 Punkten, prüft st_schrift.c beim Übersetzen
extern const uint8_t *const st_worte[ST_SPRACHEN][ST_WORTE];
