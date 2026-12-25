// Eine Sprache für die ganze Maschine: Einstellung „sprache“ der Hauptplatine (RR_E_SPRACHE: 0 Italiano, 1 English, 2 Deutsch, 3 Français,
// 4 Svenska). Umstellen kann man sie am großen Display oder in der App. Dieser Teil bringt das große Display nach:
//
//   Wörter als Icons     folgen VP 1100. Den schreibt nur die Hauptplatine, und nur wenn sie das Display neu beschreibt. Hat die App
//                        umgestellt, öffnet und schließt der ESP dafür einmal den Roh-Modus (n_display_roh.h)
//   feste Seiten         (Menü, Wartung …) haben den Text im Seitenbild. Die Bilder der fünf Sprachen trägt der ESP (n_seitenbild.h). Er
//                        schreibt sie wie werkzeuge/display_update: ins RAM ab VP 8000, zurücklesen und vergleichen, dann der Auftrag 0xA6
//
// Nur im Standby mit ruhigem Hebel, nie neben einem Update. Will jemand einschalten (Hebel, App, Zeitplan, Home), hört er sofort auf und lässt
// den Befehl durch. Der Rest folgt im nächsten Standby. Welche Seite in welcher Sprache und Fassung im Display steht, merkt sich der ESP
// über Neustarts. Vor dem Schreiben gilt eine Seite als unbestimmt: Fällt der Strom aus, schreibt er sie noch einmal. Was schon stimmt,
// schreibt er nie. Ohne Eintrag gilt eine Seite als deutsch, so kommt sie mit dem Satz ins Display.
//
// nspr_takt() läuft unter der Kern-Sperre alle ≤ 10 ms und rechnet nie lange. Auspacken, Kodieren und Speichern macht nspr_arbeiten() in einem
// eigenen Lauf ohne Sperre.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_seitenbild.h"

#ifdef __cplusplus
extern "C" {
#endif

struct n_kern;
struct n_regel;
struct ndp;
typedef struct nspr nspr_t;

#define NSPR_UNBESTIMMT 0xFFu
#define NSPR_DEUTSCH 2
#define NSPR_RUHE_MS 15000             // so lange Standby und Hebel in Ruhe, bevor er Seiten schreibt
#define NSPR_NACH_WAHL_MS 3000         // wer in der App durch die Sprachen tippt, löst nur einen Lauf aus

typedef struct {
    uint8_t seite, sprache;            // sprache: 0 … 4 oder NSPR_UNBESTIMMT. Deutsche Seiten haben keinen Eintrag
    uint32_t crc;                      // Fassung: CRC-32 des JPEG
} nspr_eintrag_t;
typedef struct {
    uint32_t form;                     // NSPR_FORM, sonst gilt nichts davon
    uint32_t kennung;                  // Satz, der beim letzten Mal auf dem Display lag
    uint32_t n;
    nspr_eintrag_t e[NSB_SEITEN_MAX];
} nspr_merk_t;
#define NSPR_FORM 0x31525053u          // „SPR1“

typedef struct {
    void *ctx;
    const uint8_t *bilder;             // protokoll/erzeugt/seitenbilder.bin, NULL = nur VP 1100
    size_t bilder_n;
    bool (*merk_lesen)(void *ctx, nspr_merk_t *m);
    bool (*merk_schreiben)(void *ctx, const nspr_merk_t *m);      // aus nspr_arbeiten(), ohne Sperre
    void *(*holen)(void *ctx, size_t n);                          // großer Speicher (PSRAM), nur während er schreibt
    void (*geben)(void *ctx, void *p);
    void (*sperren)(void *ctx);                                   // Kern-Sperre für nspr_arbeiten(), beide NULL = keine
    void (*freigeben)(void *ctx);
} nspr_anbindung_t;

typedef enum {
    NSPR_FERTIG = 0,                   // Display und Einstellung stimmen überein
    NSPR_WARTET,                       // auf Standby, Ruhe oder den nächsten Versuch
    NSPR_LAEUFT,
    NSPR_SATZ_ANDERS,                  // auf dem Display liegt ein anderer Satz als in dieser Firmware: Display-Update nötig
} nspr_lage_t;

nspr_t *nspr_neu(struct n_kern *k, struct n_regel *r, struct ndp *d, const nspr_anbindung_t *a);   // unter der Sperre, NULL = kein Speicher
void nspr_takt(nspr_t *s, int64_t ms);                                      // s darf NULL sein
bool nspr_arbeiten(nspr_t *s);                                              // true = es gab etwas zu tun
nspr_lage_t nspr_lage(const nspr_t *s, int *seiten_offen);                  // seiten_offen darf NULL sein
const char *nspr_lage_text(nspr_lage_t l);                                  // fertig, wartet, laeuft, satz_anders
void nspr_frei(nspr_t *s);

int nspr_sprache(const struct n_regel *r);                                  // 0 … 4, -1 = unbekannt (r darf NULL sein)
const char *nspr_kuerzel(int sprache);                                      // it, en, de, fr, sv; sonst de

#ifdef __cplusplus
}
#endif
