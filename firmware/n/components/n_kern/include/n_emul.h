// Display-Emulation zur Maschine (Betriebsart Brücke): N antwortet der Maschine so, wie es das
// Original-Display tut:
//   - jedes 0x82 (Schreiben) mit „OK“: 5A A5 05 82 4F 4B + CRC (ohne CRC: 5A A5 03 82 4F 4B),
//   - jedes 0x83 (Lesen VP ×n) mit den Wörtern aus dem VP-Speicher: 5A A5 LEN 83 VP n Wörter [CRC],
//   - CRC16/Modbus genau dann, wenn die Maschine sie im Rahmen benutzt (sie tut es immer).
// Tasten spielt N über VP 0x1000 (Code) und 0x1001 (Seite) ein, so wie das Display eine Berührung meldet.
// Die Maschine liest sie mit 0x83 und quittiert mit einem Schreiben auf 0x1000; erst dann kommt die nächste.
//
// Rein rechnend: kein UART, keine Uhr, kein Kern. Ob die Antwort gesendet wird, entscheidet die Plattform
// (nur mit Sendefreigabe, CONFIG_N_SENDEFREIGABE_MASCHINE). Geprüft mit test/emul_test.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "n_dgus.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NE_VP_TASTE 0x1000      // Tastencode (0 = keine), die Maschine quittiert mit 0
#define NE_VP_SEITE 0x1001      // aktuelle Seite (Maschine setzt sie, das Display meldet sie zurück)
#define NE_VP_SEITE_WECHSELN 0x0084   // DWIN-System: 5A01 <Seite>
#define NE_TASTE_FRIST_MS 2000  // so lange darf die Maschine zum Lesen und zum Quittieren je brauchen
#define NE_SCHLANGE 32

typedef struct {
    uint16_t code;   // Tastencode des Original-Displays für VP 0x1000
    uint16_t seite;  // Seite, auf der die Taste gedrückt wird (VP 0x1001)
    bool lokal;      // true = Berührung am eigenen DWIN (lokale Bedienung), false = N selbst (Absicht)
} ne_taste_t;

// Tabelle des VP-Speichers: nur VPs, die die Maschine (oder N) geschrieben hat.
// 512 Plätze (2 KB, 448 nutzbar) sind mehrfach Reserve.
// Mit -DNE_TABELLE=… änderbar (Zweierpotenz). Läuft sie voll, werden Schreibzugriffe ignoriert und gezählt.
#ifndef NE_TABELLE
#define NE_TABELLE 512
#endif
#define NE_MAX_BELEGT (NE_TABELLE - NE_TABELLE / 8)

typedef struct {
    uint32_t rahmen, crc_fehler, schreiben, lesen, unbekannt;
    uint32_t tasten_quittiert, tasten_verworfen, tasten_erneuert;
    uint32_t tabelle_voll;   // Schreibzugriffe, die wegen voller Tabelle verloren gingen
    // Für die Tastenfolgen (n_tasten.c): woran man sieht, was die Maschine gelesen und geschrieben hat
    uint32_t seite_gelesen;     // Lesen, das VP 0x1001 (Seite) einschließt
    uint32_t seite_geschrieben; // Schreiben der Maschine, das VP 0x1001 einschließt
    uint32_t seitenwechsel;     // Schreiben der Maschine auf 0x0084 mit 5A01 <Seite> (Seite steht dann in ne_t.seite)
} ne_zaehler_t;

typedef struct {
    struct {
        uint16_t vp, w;     // vp 0xFFFF = frei
    } tab[NE_TABELLE];      // der VP-Speicher des emulierten T5L: beschriebene VPs (nicht beschrieben = 0)
    uint16_t belegt;        // Einträge in tab
    dgus_kanal_t kanal;     // CRC-Erkennung und Zähler wie beim Mithören
    uint16_t seite;         // zuletzt über 0x0084 gewählte Seite (0xFFFF = noch keine)
    ne_taste_t schlange[NE_SCHLANGE];
    uint8_t kopf, anzahl;
    bool taste_steht;       // Code der vordersten Taste steht in 0x1000
    bool taste_gelesen;     // die Maschine hat 0x1000 mit diesem Code gelesen
    int64_t taste_seit_ms;  // seit wann der aktuelle Schritt (stehen bzw. gelesen) läuft
    bool letzte_lokal;      // Herkunft der zuletzt quittierten Taste (lokale Bedienung oder N)
    ne_zaehler_t z;
} ne_t;

ne_t *ne_neu(void);   // NULL, wenn der Speicher nicht reicht (≈ 4,5 KB)
// VP-Speicher, Seite und wartende Tasten vergessen wie ein Display nach dem Einschalten (Quellenwechsel auf der
// Trägerplatine). Zähler bleiben.
void ne_neu_beginnen(ne_t *e);
uint16_t ne_belegt(const ne_t *e);   // verschiedene VPs in der Tabelle
void ne_frei(ne_t *e);

// Ein vollständiger Rahmen der Maschine (wie ihn dgus_parser liefert, ab 5A A5). Schreibt die Antwort nach
// aus und gibt ihre Länge zurück (0 = keine Antwort: falsche CRC, unbekannter Befehl, kein Platz).
uint16_t ne_rahmen(ne_t *e, const uint8_t *f, uint16_t n, int64_t ms, uint8_t *aus, uint16_t max);

// Taste einreihen. false = Schlange voll.
bool ne_taste(ne_t *e, uint16_t code, uint16_t seite, bool lokal, int64_t ms);
// Alle wartenden Tasten verwerfen (Abbruch einer Tastenfolge). Steht ein Code in 0x1000, kommt dort wieder 0 hin.
void ne_tasten_verwerfen(ne_t *e, int64_t ms);
// Fristen prüfen: eine Taste, die die Maschine nicht liest oder nicht quittiert, wird verworfen.
void ne_schritt(ne_t *e, int64_t ms);
// Seitenwechsel, den das Original-Display selbst macht (z. B. Feld antippen → Seite 16/17): VP 0x1001.
void ne_seite_selbst(ne_t *e, uint16_t seite);

// Für Prüfungen: Wort lesen/schreiben ohne Nebenwirkung auf Tasten, Antwort auf „Lesen VP ×n“ bauen.
uint16_t ne_wort(const ne_t *e, uint16_t vp);
bool ne_beschrieben(const ne_t *e, uint16_t vp);
void ne_wort_setzen(ne_t *e, uint16_t vp, uint16_t w);
uint16_t ne_lese_antwort(const ne_t *e, uint16_t vp, uint8_t n, bool crc, uint8_t *aus, uint16_t max);
uint16_t ne_ok_antwort(bool crc, uint8_t *aus, uint16_t max);

#ifdef __cplusplus
}
#endif
