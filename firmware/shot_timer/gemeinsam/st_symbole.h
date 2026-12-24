// ESP-Seite: Welche Symbole gehören in das Byte „läuft gerade“ (st_rahmen_t.laeuft)? Keine Hardware, kein Puffer.
//
// „Heizung an“ taugt dafür nicht: Zum Warmhalten heizt der Dampfkessel dauernd mit 6 bis 8 % (gemessen 23.12.2026), es stünden fast immer beide da.
//   Kaffee   Bezug, oder der Kaffeekessel heizt spürbar unter seinem Soll
//   Dampf    es wird Dampf (oder heißes Wasser) gezogen, oder der Dampfkessel heizt spürbar unter seinem Soll. Im Bezug zählt nur das Ziehen
// Ist die Maschine eben bereit geworden, zählt nur noch ein neuer Einbruch: Die letzten Zehntel vom Aufheizen sind keiner mehr.
// Ziehen erkennt man daran, dass die Temperatur viel schneller fällt als beim Abkühlen (höchstens 0,043 K/s, gemessen 23.12.2026).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ST_SYM_PROBEN 9u          // alle 500 ms eine: 4 s
#define ST_SYM_FALL 40            // 0,01 K in 4 s. VORLÄUFIG: An der Maschine ist noch keine Dampfentnahme gemessen
#define ST_SYM_STEIGT 10          // 0,01 K in 4 s: Der Kessel erholt sich, also ist der Hahn zu
#define ST_SYM_NACH_FUELLEN_MS 30000u   // Kaltes Wasser kühlt den Kessel auch. VORLÄUFIG

typedef struct {
    int16_t t_kaffee, t_dampf, soll_kaffee, soll_dampf;   // 0,01 °C wie im STATUS, INT16_MIN = ungültig
    uint8_t stell_kaffee, stell_dampf;                    // %
    bool pumpe, fuellt, bezug, heizt_auf;                 // heizt_auf: Zustand der Hauptplatine „Aufheizen“
    bool durchgewaermt;                                   // die ganze Maschine ist bereit (Bereitschaft des ESP)
} st_maschine_t;

typedef struct {
    int16_t probe[ST_SYM_PROBEN];
    uint8_t zahl;
    bool kaffee_kalt, dampf_kalt, zieht, fuellte, durchgewaermt;
    uint32_t ms, fuell_ms;
} st_symbole_t;                   // zu Beginn alles 0

uint8_t st_symbole(st_symbole_t *s, const st_maschine_t *m, uint32_t ms);   // mit jedem STATUS aufrufen, Rückgabe: Bits ST_L_*
