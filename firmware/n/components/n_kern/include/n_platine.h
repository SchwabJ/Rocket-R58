// Welche Software spricht auf der Originalplatine? Nur Trägerplatine Z1 (main/boards: N_PLATINE_WAEHLBAR). Plattformneutral.
//
// An derselben Leitung (UART 0 des Rocket-Chips am TFT-Stecker, 115200 8N1) hängt entweder
//   - die Originalsoftware: DGUS-Rahmen 5A A5 … mit CRC-16/Modbus, die Maschine ist Master, N antwortet wie das Display
//     (n_emul.c), oder
//   - unsere eigene Software: rr_protokoll (COBS, CRC-16/CCITT, firmware/gemeinsam) wie der STM32 der Ersatzplatine (n_regel.c).
//
// Erkannt wird nur durch Zuhören. Beide Seiten senden von sich aus zuerst: die Originalsoftware ihre Startrahmen etwa
// 5-mal je Sekunde, die eigene Software STATUS alle 100 ms, auch ohne HALLO
// (protokoll/regel_protokoll.md, „Eigene Software auf der Originalplatine“). Bis zur Erkennung sendet N nichts.
//
// Es zählen nur Rahmen in Richtung Maschine → N. Ein Echo der eigenen Sendung (z. B. ein Kurzschluss der Leitungen) hält
// deshalb keine Sprache am Leben.
//
// Nebenläufigkeit: keine eigene Sperre. Alles läuft in der Aufgabe, die die Leitung liest; andere Aufgaben lesen nur Zähler.
// Zeit: ms ist eine monoton laufende Zeit, nicht die Wanduhr.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rr_protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { NSW_UNBEKANNT = 0, NSW_ORIGINAL, NSW_EIGEN, NSW_SPRACHEN } nsw_sprache_t;
typedef enum { NSW_W_AUTO = 0, NSW_W_ORIGINAL, NSW_W_EIGEN } nsw_wahl_t;   // Einstellung „platine.software“

#define NSW_ERKENNEN 3          // so viele gültige Rahmen einer Sprache in Folge, dann gilt sie als erkannt
#define NSW_WECHSEL 5           // im Betrieb: so viele gültige Rahmen der anderen Sprache in Folge …
#define NSW_WECHSEL_STILL_MS 2000   // … und so lange kein gültiger Rahmen der bisherigen
#define NSW_LUECKE_MS 2000      // „in Folge“: liegt mehr dazwischen, beginnt die Zählung neu
#define NSW_GEHOERT_MS 2000     // gesendet wird nur, wenn die Sprache zuletzt vor höchstens so langer Zeit gültig zu hören war

typedef void (*nsw_raus_fn)(void *ctx, const uint8_t *d, size_t n);

typedef struct {
    bool freigabe;              // Sendefreigabe der Firmware (CONFIG_N_SENDEFREIGABE_MASCHINE) und TX-Pin belegt
    nsw_raus_fn raus;           // schreibt auf den UART; wird nur aus nsw_senden und nsw_wecken gerufen
    void *ctx;
    uint8_t wahl;               // nsw_wahl_t
    uint8_t sprache;            // nsw_sprache_t, erkannt
    bool versorgt;              // Strom von der Maschine (sonst nur USB, Leitungen offen)
    bool ruht;                  // CNP beschreibt den Chip: nichts geht auf die Leitung
    uint8_t kandidat, folge;    // gültige Rahmen in Folge einer noch nicht geltenden Sprache
    int64_t kandidat_ms;
    int64_t gehoert_ms[NSW_SPRACHEN];   // letzter gültiger Rahmen je Sprache, -1 = keiner
    rr_empfang_t rr;
    // Zähler
    uint32_t gueltig[NSW_SPRACHEN];
    uint32_t erkannt;           // Erkennungen und Wechsel seit dem Start
    uint32_t gesendet, gesendet_bytes;
    uint32_t unterdrueckt;      // wäre gesendet worden, es fehlt nur die Sendefreigabe
    uint32_t zurueckgehalten;   // Sprache nicht erkannt, nicht mehr zu hören oder Maschine ohne Strom
} nsw_t;

void nsw_init(nsw_t *p, bool freigabe, nsw_raus_fn raus, void *ctx);
// Einstellung übernehmen. Schließt sie die erkannte Sprache aus, gilt sofort wieder „unbekannt“.
void nsw_wahl(nsw_t *p, nsw_wahl_t wahl);
// Strom von der Maschine da oder weg. Ohne Strom beginnt die Erkennung neu (die Software kann getauscht worden sein).
void nsw_versorgung(nsw_t *p, bool versorgt);

// Ein vollständiger DGUS-Rahmen des Parsers (ab 5A A5). true = gültiger Rahmen der Maschine (CRC stimmt, Richtung passt).
bool nsw_dgus(nsw_t *p, const uint8_t *f, uint16_t n, int64_t ms);
// Jedes empfangene Byte (COBS). true = damit ist ein gültiger Rahmen der eigenen Software vollständig.
bool nsw_byte(nsw_t *p, uint8_t b, int64_t ms);

// Woher der Kern seine Werte nimmt: bei fester Einstellung diese Software, sonst die erkannte, vor der ersten Erkennung
// und nach Stromausfall die bisherige.
nsw_sprache_t nsw_quelle(const nsw_t *p, nsw_sprache_t bisher);

// Einziger Weg zur Maschine, für beide Sprachen (Ausnahme: nsw_wecken). Sendet nur mit Sendefreigabe, Strom von der Maschine und wenn genau diese
// Sprache erkannt und in den letzten NSW_GEHOERT_MS gültig zu hören war. true = ist hinaus.
bool nsw_senden(nsw_t *p, nsw_sprache_t s, const uint8_t *d, size_t n, int64_t ms);
// Die eine Ausnahme vom Zuhören: den Lader im Chip wecken (n_lader.h, Rettung). Er hört nach dem Einschalten 5 s zu und sagt
// vorher nichts. Lässt nur RR_LADER mit RR_L_INFO durch, die nichts verändert, und nur mit Sendefreigabe, Strom von der Maschine
// und fester Wahl NSW_W_EIGEN (CN4). Nur auf Befehl des Benutzers rufen. true = ist hinaus.
bool nsw_wecken(nsw_t *p, const uint8_t *d, size_t n);
// Dieselbe Bedingung ohne die Freigabe: Würde jetzt etwas in dieser Sprache hinausgehen?
bool nsw_hoert(const nsw_t *p, nsw_sprache_t s, int64_t ms);

const char *nsw_sprache_text(int s);   // "unbekannt", "original", "eigen"
const char *nsw_wahl_text(int w);      // "auto", "original", "eigen" (Werte der Regel platine.software)
nsw_wahl_t nsw_wahl_aus_text(const char *t);   // Unbekanntes = NSW_W_AUTO

#ifdef __cplusplus
}
#endif
