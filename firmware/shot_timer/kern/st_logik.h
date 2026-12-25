// Entscheidet, was auf dem Glas steht. Keine Hardware, Zeit in 0,1 s von außen.
#pragma once
#include "st_protokoll.h"

#define ST_EINBAU 1u               // Drehung bis zum ersten Rahmen: So sitzt das Glas in der R58 (Foto vom)
#define ST_LOGO_DS 20u             // so lange steht das Logo mindestens, wenn die Maschine angeht
#define ST_ERSTE_MELDUNG_DS 100u   // so lange wartet es nach dem Einschalten auf Daten: Die Hauptplatine beginnt erst nach gut 5 s
#define ST_STILLE_DS 20u           // ohne gültigen Rahmen: „Keine Daten“
#define ST_STILLE_DUNKEL_DS 6000u  // danach ganz aus: schont das OLED
#define ST_HEIZT_DS 50u            // Heizungen takten und wechseln sich alle 3 s ab: So lange gilt eine noch als laufend
#define ST_WANDERN_DS 600u         // so oft wandert das Bild ohne Bezug um ein Pixel, gegen Einbrennen

#define ST_SYMBOLE 4u              // eins je Bit ST_L_*

typedef enum {
    ST_ART_AUS = 0,
    ST_ART_LOGO,
    ST_ART_ZUSTAND,      // große Symbole und ein Wort; ohne Symbol steht das Wort in der Mitte
    ST_ART_BEREIT,       // darunter klein, was gerade heizt
    ST_ART_BEZUG,        // Sekunden, darunter klein, was gerade läuft, oder das Gewicht
    ST_ART_ENDE,         // letzte Zeit, groß
    ST_ART_FEHLER,
    ST_ART_KEINE_DATEN,
    ST_ART_VORWAERMEN    // Stoppuhr, Restzeit M:SS und das Wort; ohne Restzeit nur Stoppuhr und Wort
} st_art_t;
typedef enum {
    ST_W_HEIZT = 0, ST_W_FUELLT, ST_W_PUMPE, ST_W_SPUELT, ST_W_ENTKALKT, ST_W_SERVICE, ST_W_FEHLER, ST_W_UPDATE, ST_W_KEINE, ST_W_DATEN, ST_W_VORBRUEHEN,
    ST_W_VORWAERMEN,
    ST_WORTE
} st_wort_t;

typedef struct {
    uint8_t art;       // st_art_t
    uint8_t wort;      // st_wort_t, bei ST_ART_ZUSTAND
    uint8_t sprache;   // der Wörter, 0..ST_SPRACHEN-1
    uint8_t laeuft;    // ST_L_*, höchstens drei
    uint16_t sekunden; // bei ST_ART_VORWAERMEN die Restzeit, über ST_REST_MAX = unbekannt
    uint8_t drehung;
    int8_t dx, dy;     // Bildmitte samt Wandern, in Richtung des Betrachters
    uint8_t gewicht;   // bei ST_ART_BEZUG: ab ST_GEWICHT das Gewicht statt der Symbole
} st_bild_t;

typedef struct {
    st_rahmen_t r;
    bool gueltig;      // es kam schon ein Rahmen
    bool im_bezug, haelt;
    uint8_t logo;      // 0,1 s, die es noch steht
    uint8_t kaffee, dampf;  // 0,1 s, die die Heizung noch als laufend gilt
    uint16_t still;    // 0,1 s seit dem letzten Rahmen, bleibt oben stehen
    uint16_t halt;     // 0,1 s seit dem Ende des Bezugs
    uint16_t letzte;   // Dauer des letzten Bezugs, 0,1 s
    uint16_t wandern;
    uint8_t ort;
    uint8_t sprache;   // zuletzt gemeldet, beim Start Deutsch
} st_logik_t;

void st_logik_start(st_logik_t *l);
void st_logik_rahmen(st_logik_t *l, const st_rahmen_t *r);
void st_logik_zehntel(st_logik_t *l);
void st_logik_bild(const st_logik_t *l, st_bild_t *b);
