// REST für die Software der Originalplatine: /api/v1/platine/software (Beispiele: docs/plans/2026-12-22-api-platine.json) und die
// Ablage eines hochgeladenen Abbilds. Plattformneutral, alles unter der Kern-Sperre, wo nicht anders gesagt.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_kern.h"
#include "n_lader.h"

#ifdef __cplusplus
extern "C" {
#endif

// ------------------------------------------------------------------ Ablage: zwei Bänke im Flash
// Je Bank ein Sektor Kopf, dahinter das Abbild. Geschrieben wird immer die Bank, die gerade nicht gilt, der Kopf zuletzt: Fällt der
// Strom aus, gilt weiter die alte Datei. Gelesen wird die Bank mit gültigem Kopf und gültiger Prüfsumme und der höchsten Folge.
#define NFA_SEKTOR 4096u
#define NFA_BANK 0x10000u
#define NFA_GROESSE (2u * NFA_BANK)
#define NFA_NAME_MAX 64                // Byte samt Ende

typedef struct {
    void *ctx;
    uint32_t groesse;                  // ≥ NFA_GROESSE, sonst gibt es keine Ablage
    bool (*lesen)(void *ctx, uint32_t versatz, void *d, uint32_t n);
    bool (*schreiben)(void *ctx, uint32_t versatz, const void *d, uint32_t n);
    bool (*loeschen)(void *ctx, uint32_t versatz);   // ein Sektor
} nfa_flash_t;

// Ohne Kern-Sperre: beides liest und schreibt Flash. laden: Länge in *n, 0 = nichts abgelegt; d fasst NLA_ABBILD_MAX
bool nfa_laden(const nfa_flash_t *f, uint8_t *d, uint32_t *n, char name[NFA_NAME_MAX]);
bool nfa_ablegen(const nfa_flash_t *f, const uint8_t *d, uint32_t n, const char *name);

// ------------------------------------------------------------------ Anbindung an den Kern
// CNP (n_cnp, Paket F2) hängt sich hier ein, damit GET platine/software beides zeigt und nie zwei Läufe zugleich den Chip anfassen
typedef struct {
    void *ctx;
    // Jeder Rückruf schreibt nur den Wert (ein JSON-Objekt), den Schlüssel setzt n_api_flash
    // Block „cnp“: {eingebaut, moeglich, grund}
    void (*json)(void *ctx, n_json_t *aus);
    // Läuft gerade etwas über CNP oder ist zuletzt etwas gelaufen? Block „lauf“ schreiben und wahr zurückgeben, sonst nichts schreiben
    bool (*lauf_json)(void *ctx, n_json_t *aus);
    // Block „letztes“ schreiben, wenn der letzte Lauf jünger als seit_ms (Wanduhr) ist
    bool (*letztes_json)(void *ctx, n_json_t *aus, int64_t seit_ms);
    bool (*laeuft)(void *ctx);
} nfl_cnp_t;

// Rettung: Beim Aus- und Einschalten verliert auch der ESP den Strom. Der Wunsch des Benutzers steht deshalb im NVS, bis der Lauf endet
#define NFL_WUNSCH_STARTS 3            // so oft beginnt er nach einem Start von selbst wieder
typedef struct {
    uint32_t crc;                      // welches Abbild: nur genau dieses wird wieder aufgenommen
    uint8_t starts;
} nfl_wunsch_t;

typedef struct n_flash {
    nla_t *lader;                      // NULL = dieses Board hängt nicht an CN4
    nla_abbild_t eingebaut;            // d = NULL: kein Abbild in dieser Firmware
    nla_abbild_t datei;                // d = NULL: keine hochgeladen
    char datei_name[NFA_NAME_MAX];
    bool ablage;                       // Platz für eine hochgeladene Datei
    bool legt_ab;                      // eine Datei wird gerade geschrieben
    nfl_cnp_t cnp;                     // alle NULL = gibt es nicht
    bool letztes_da, letztes_ok;
    int64_t letztes_ms;                // Wanduhr
    char letztes_text[96];
    void *wunsch_ctx;                  // beide NULL = kein Gedächtnis, die Rettung geht dann nur, wenn der ESP eigenen Strom hat
    bool (*wunsch_lesen)(void *ctx, nfl_wunsch_t *w);          // false = keiner
    bool (*wunsch_schreiben)(void *ctx, const nfl_wunsch_t *w);   // NULL = löschen. false = der Speicher nahm es nicht an
    bool wunsch_da;
    n_kern_t *k;
} n_flash_t;

// f muss so lange leben wie der Kern. lader darf NULL sein, eingebaut ist geprüft (nla_abbild_pruefen) oder leer
void n_flash_anbinden(n_kern_t *k, n_flash_t *f);
// Einmal gleich nach dem Start, wenn die Leitung läuft: eine begonnene Rettung fortsetzen. Ohne Wunsch geschieht nichts
void n_flash_fortsetzen(n_kern_t *k);
// Hat gerade jemand (CN4 oder CNP) den Chip? CNP fragt vor jedem eigenen Lauf
bool n_flash_belegt(const n_flash_t *f);
// Läuft gerade etwas über CNP? Dann geht nichts an die Leitung zur Platine
bool n_flash_cnp_am_zug(const n_kern_t *k);
// Das mitgelieferte Abbild hat eine höhere Version als die Software auf der Platine. Ohne Abbild oder ohne bekannte Version false
bool n_flash_neuer(const n_kern_t *k);
// Solange darf der ESP nicht neu starten: Die Hauptplatine bliebe ohne Programm im Lader stehen
#define N_FLASH_BELEGT_GRUND "Der ESP beschreibt gerade die Hauptplatine. Bitte warten, bis das fertig ist"
#define N_ROH_BELEGT_GRUND "Gerade läuft das Update des großen Displays. Bitte warten, bis das fertig ist"
#define N_MINI_BELEGT_GRUND "Gerade läuft das Update des kleinen Displays. Bitte warten, bis das fertig ist"
// Eine Prüfung für alles, was weder Neustart noch ein zweites Update verträgt: Hauptplatine (CN4, CNP), großes Display
// (Roh-Modus), kleines Display. NULL = frei, sonst welcher Vorgang läuft
const char *n_kern_belegt(const struct n_kern *k);

// Hochladen, zwei Schritte, dazwischen schreibt die Plattform OHNE Kern-Sperre in die Ablage (nfa_ablegen).
// vor: Zugriff (sicherer Modus, Sperre), Zustand und Datei prüfen. 0 = ablegen und dann nach rufen, sonst HTTP-Status mit Antwort
int n_flash_datei_vor(n_kern_t *k, const char *name, const uint8_t *d, size_t n, const char *quelle, n_json_t *aus);
// nach: Ab hier gilt die neue Datei (d bleibt stehen, bis die nächste kommt). *frei = Speicher der bisherigen, danach freigeben.
// abgelegt = false: Es bleibt die alte Datei, *frei = d
int n_flash_datei_nach(n_kern_t *k, const char *name, const uint8_t *d, size_t n, bool abgelegt, const uint8_t **frei, n_json_t *aus);

#ifdef __cplusplus
}
#endif
