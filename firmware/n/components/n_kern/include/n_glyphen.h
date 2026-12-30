// Erzeugt von firmware/dwin/glyphen.py, nicht von Hand ändern: Zeichen 0x20–0xFF in 23_glyphen.BIN (Montserrat, 17 px).
// 0x80 –, 0x81 ★, 0x82 ☆, 0x83–0x87 fünf Sterne mit 1–5 vollen, sonst Latin-1. b = 0: kein Bild
#pragma once
#include <stdint.h>

typedef struct { uint8_t b; int8_t dx, dy; uint16_t vor8; } nsh_glyphe_t;    // Breite, Lage zur Schreibmarke, Vorschub in 1/8 px
static const nsh_glyphe_t NSH_GLYPHE[224] = {
    {0,0,0,36},{3,1,-15,36},{5,1,-15,54},{12,0,-15,96},{10,0,-17,84},{14,0,-15,114},{12,0,-15,94},{2,1,-15,28},
    {4,1,-16,46},{4,0,-16,46},{7,0,-16,54},{8,1,-13,80},{2,1,-5,30},{5,1,-8,52},{3,0,-5,30},{8,-1,-17,48},
    {11,0,-15,90},{5,0,-15,50},{10,0,-15,78},{9,0,-15,78},{12,0,-15,90},{10,0,-15,78},{10,0,-15,84},{10,0,-15,82},
    {11,0,-15,88},{10,0,-15,84},{3,0,-12,30},{3,0,-12,30},{8,1,-12,80},{8,1,-12,80},{8,1,-12,80},{9,0,-15,78},
    {17,0,-15,140},{13,0,-15,100},{11,1,-15,102},{12,0,-15,98},{13,1,-15,112},{10,1,-15,92},{10,1,-15,86},{12,0,-15,106},
    {11,1,-15,110},{3,1,-15,42},{7,0,-15,70},{11,1,-15,98},{9,1,-15,80},{14,1,-15,130},{11,1,-15,110},{14,0,-15,114},
    {11,1,-15,98},{14,0,-15,114},{11,1,-15,98},{10,0,-15,84},{10,0,-15,80},{11,1,-15,108},{12,0,-15,96},{19,0,-15,154},
    {11,0,-15,92},{11,0,-15,88},{11,0,-15,90},{5,1,-16,46},{8,-1,-17,48},{4,0,-16,46},{8,1,-13,80},{9,0,-3,68},
    {4,2,-16,82},{9,0,-12,82},{10,1,-16,92},{9,0,-12,78},{10,0,-16,92},{10,0,-12,84},{7,0,-16,48},{11,0,-12,94},
    {9,1,-16,92},{3,1,-16,38},{6,-2,-16,38},{10,1,-16,84},{3,1,-16,38},{16,1,-12,144},{9,1,-12,92},{10,0,-12,86},
    {10,1,-12,92},{10,0,-12,92},{6,1,-12,56},{8,0,-12,68},{7,0,-14,56},{9,1,-12,92},{10,0,-12,76},{15,0,-12,122},
    {9,0,-12,76},{11,-1,-12,76},{9,0,-12,70},{5,1,-16,48},{3,1,-16,40},{5,0,-16,48},{8,1,-10,80},{0,0,0,0},
    {9,0,-8,68},{16,0,-14,136},{16,0,-14,136},{84,0,-14,680},{84,0,-14,680},{84,0,-14,680},{84,0,-14,680},{84,0,-14,680},
    {0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},
    {0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},
    {0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},{0,0,0,0},
    {0,0,0,36},{3,1,-12,36},{9,0,-14,78},{11,0,-15,88},{11,0,-14,96},{12,0,-15,96},{3,1,-16,40},{8,0,-15,68},
    {6,2,-15,82},{13,0,-15,110},{6,0,-16,54},{7,1,-11,68},{8,1,-10,80},{0,0,0,0},{13,0,-15,110},{6,2,-15,82},
    {7,0,-15,56},{8,1,-14,80},{7,0,-16,58},{7,0,-16,58},{4,4,-16,82},{9,1,-12,92},{10,0,-16,88},{3,1,-9,36},
    {4,3,-3,82},{6,1,-16,58},{7,0,-16,56},{8,0,-11,68},{16,1,-15,140},{16,1,-15,140},{17,0,-15,140},{9,1,-12,78},
    {13,0,-18,100},{13,0,-18,100},{13,0,-18,100},{13,0,-18,100},{13,0,-18,100},{13,0,-20,100},{17,0,-15,142},{12,0,-15,98},
    {10,1,-18,92},{10,1,-18,92},{10,1,-18,92},{10,1,-18,92},{4,0,-18,42},{5,1,-18,42},{6,0,-18,42},{5,0,-18,42},
    {14,0,-15,114},{11,1,-18,110},{14,0,-18,114},{14,0,-18,114},{14,0,-18,114},{14,0,-18,114},{14,0,-18,114},{6,2,-12,80},
    {14,0,-16,114},{11,1,-18,108},{11,1,-18,108},{11,1,-18,108},{11,1,-18,108},{11,0,-18,88},{11,1,-15,98},{10,1,-16,92},
    {9,0,-16,82},{9,0,-16,82},{9,0,-16,82},{9,0,-16,82},{9,0,-15,82},{9,0,-17,82},{16,0,-12,134},{9,0,-12,78},
    {10,0,-16,84},{10,0,-16,84},{10,0,-16,84},{10,0,-15,84},{5,-1,-16,38},{5,1,-16,38},{5,0,-16,38},{5,0,-15,38},
    {11,0,-15,88},{9,1,-16,92},{10,0,-16,86},{10,0,-16,86},{10,0,-16,86},{10,0,-16,86},{10,0,-15,86},{8,1,-13,80},
    {10,0,-13,86},{9,1,-16,92},{9,1,-16,92},{9,1,-16,92},{9,1,-15,92},{11,-1,-16,76},{10,1,-16,92},{11,-1,-15,76},
};

// Leiste der Hauptseite mit „Shots“: je Sprache ein Streifen über die ganze Breite, untereinander auf dieser Seite
#define NSH_LEISTE_SEITE 40
#define NSH_GESENKT_SEITE 44          // je Sprache „Ein/Aus“ und „Aufwärmen“, wie NSH_HAUPT_ORT
#define NSH_LEISTE_Y 416              // Ort auf der Hauptseite
#define NSH_LEISTE_H 64

// Tasten von „Rezept“ in ihren Zuständen: je Zustand eine Seite, je Sprache ein Streifen, untereinander
#define NSH_KNOPF_SEITE 41
#define NSH_KNOPF_H 52
typedef enum { NSH_K_AKTIV, NSH_K_WARTET, NSH_K_STANDARD } nsh_knopf_t;
#define NSH_KNOPF_Y {310, 310, 362}    // Ort auf „Rezept“ je Zustand

// Bezug mit Waage: Zeichen in eigenen Größen (Icon-Nummer des ersten, Zeichen, Maße) …
#define NSH_GROSS_AB 673
#define NSH_GROSS_ZEICHEN "0123456789,.\x80"
static const nsh_glyphe_t NSH_GROSS[13] = {{35,2,-44,310},{16,0,-44,172},{32,0,-44,266},{32,-1,-44,266},{38,1,-44,310},{32,0,-44,266},{33,2,-44,286},{32,1,-44,278},{34,2,-44,298},{33,1,-44,286},{9,2,-11,106},{9,2,-11,106},{31,-1,-21,232}};
#define NSH_EINHEIT_AB 686
#define NSH_EINHEIT_ZEICHEN "sg"
static const nsh_glyphe_t NSH_EINHEIT[2] = {{14,0,-18,112},{16,1,-18,154}};
#define NSH_MARKE_AB 688
#define NSH_MARKE_ZEICHEN "0123456789,."
static const nsh_glyphe_t NSH_MARKE[12] = {{11,0,-15,90},{5,0,-15,50},{10,0,-15,78},{9,0,-15,78},{12,0,-15,90},{9,0,-15,78},{10,0,-15,84},{10,0,-15,82},{11,0,-15,88},{10,0,-15,84},{2,1,-5,30},{3,0,-5,30}};
// … und die Seiten zum Kopieren: Fläche mit leerem Glas (ab y NSH_WAAGE_AB am Ort der Seite 3), + 1 volles Glas, + 2 die Reihe mit
// „Automatik“ (links) und − + (ab x NSH_REIHE_TEILUNG), je Sprache an und aus untereinander
#define NSH_WAAGE_SEITE 46
#define NSH_WAAGE_AB 80
#define NSH_GLAS_X 50
#define NSH_GLAS_Y 206
#define NSH_GLAS_B 220
#define NSH_GLAS_H 196
#define NSH_GLAS_LINIE 239          // so hoch steht das Zielgewicht
#define NSH_REIHE_Y 422
#define NSH_REIHE_H 48
#define NSH_REIHE_TEILUNG 152

// Geführtes Rückspülen: je Anweisung ein Bild (drei je Seite), je Sprache und Anweisung ein Streifen (zehn je Seite), je Sprache
// die Tasten „Start“ und „Weiter“. STAND: beide Zähler von 36 nach 0 bis 10 Durchgängen, nebeneinander ab y STAND_AB auf der zweiten Seite
typedef enum { NSH_SP_HOCH, NSH_SP_RUNTER, NSH_SP_SIEB, NSH_SP_FERTIG, NSH_SP_PAUSE, NSH_SP_SPUELEN, NSH_SP_N } nsh_spuel_t;
#define NSH_SPUEL_SEITE 92
#define NSH_SPUEL_B 160
#define NSH_SPUEL_TEXT 94
#define NSH_SPUEL_H 48
#define NSH_SPUEL_KNOPF 97
#define NSH_SPUEL_ZAHL 98
#define NSH_SPUEL_ZAHL_B 160
#define NSH_SPUEL_ZAHL_H 96
#define NSH_SPUEL_STAND_X 256
#define NSH_SPUEL_STAND_Y 304
#define NSH_SPUEL_STAND_B 16
#define NSH_SPUEL_STAND_H 80
#define NSH_SPUEL_STAND_AB 160

// Geführter Kaffee: Grund, Bilder (Waage, Mühle) mit den Tasten „Start“ darunter, Anweisungen je Sprache, Ziffern für das Gewicht
typedef enum { NSH_BR_WAAGE, NSH_BR_AUFLEGEN, NSH_BR_MAHLEN, NSH_BR_WIEGEN, NSH_BR_WENIG, NSH_BR_VIEL, NSH_BR_FEHLT, NSH_BR_N } nsh_brau_t;
#define NSH_BRAU_SEITE 45
#define NSH_BRAU_BILD 49
#define NSH_BRAU_TEXTE {50, 89, 90}
#define NSH_BRAU_H 40
#define NSH_BRAU_JE 12
#define NSH_HAUPT_X 20
#define NSH_HAUPT_Y 348
#define NSH_HAUPT_B 280
#define NSH_HAUPT_H 56
#define NSH_HAUPT_ORT {{49, 320}, {49, 376}, {91, 288}, {91, 344}, {91, 400}}      // je Sprache Seite und y
#define NSH_BRAU_ZAHL 91
#define NSH_BRAU_ZAHL_B 64
#define NSH_BRAU_ZAHL_H 96
#define NSH_BRAU_ZAHL_JE 5
#define NSH_BRAU_ZAHL_LINIE 72
#define NSH_BRAU_ZEICHEN "0123456789,."
static const nsh_glyphe_t NSH_BRAU_ZIFFER[12] = {{56,3,-70,490},{27,-1,-69,272},{53,-1,-70,422},{51,-1,-69,422},{60,2,-69,492},{51,0,-69,422},{53,3,-70,454},{52,1,-69,440},{55,2,-70,474},{53,1,-70,454},{15,3,-16,168},{16,2,-16,168}};
