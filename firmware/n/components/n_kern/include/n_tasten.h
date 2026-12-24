// Tastenfolgen der Absichten im Betrieb „Eigenes DWIN“ (Brücke mit Display-Emulation, n_emul.c).
//
// Der Kern berechnet aus dem Vertrag eine Tastenfolge (n_weg_t: Taste + Seite je Schritt, Taste 0 = Seitenwechsel,
// den das Original-Display selbst macht). Dieses Modul spielt sie Schritt für Schritt über die Emulation ein, so wie
// das echte Display es täte:
//   - Seitenmeldung (Taste 0): VP 1001 = neue Seite. Weiter erst, wenn die Maschine die Seite zweimal gelesen hat.
//   - Taste: VP 1000 = Code, VP 1001 = Seite. Die Maschine liest sie (Lesen VP 1000 ×3) und quittiert mit einem
//     Schreiben auf VP 1000. Danach muss ihre Wirkung kommen: Seitenwechsel per VP 0084 bzw. VP 1001 auf die belegte
//     Folgeseite, bei Soll-Tasten der neue Wert (VP 1103/1104 genau ±1), bei Schaltern der Zielwert der Absicht.
//   - Vor jeder Taste muss das Display auf der Seite der Taste stehen, sonst Abbruch.
//   - Schalter (ECO VP 1101, Dampfkessel VP 1105): Zielwert aus dem Auftrag (wert 0/1). Unmittelbar vor der Taste
//     wird der Wert gelesen; steht er schon am Ziel, gibt es keine Taste (steht er es schon beim Start, auch keine
//     Navigation). Die Taste auf einer anderen Seite (Dampfkessel: 8 auf 6 statt 5) nur, wenn ihre belegte Wirkung
//     genau vom Ist- zum Zielwert führt.
//   - Beendet der Kern die Absicht (ersetzt, gescheitert, gesperrt), bricht nt_abbrechen die Folge ab.
//   - Nur Tasten aus der Tabelle in n_tasten.c. Alles andere lehnt nt_start ab.
//   - Höchstens eine Folge zugleich. Jeder Abbruch hat einen Grund im Klartext (nt_ergebnis), den die Plattform
//     mit n_kern_absicht_scheitern an den Kern gibt. Eine fertige Folge bestätigt nichts: Erledigt ist die Absicht
//     erst, wenn der Kern den Zielwert auf der Leitung sieht.
//
// Rein rechnend: kein UART, keine Uhr, keine Sperre. Die Plattform ruft alles unter der Sperre der Emulation.
// Geprüft mit test/tasten_test.c gegen eine nachgebaute Maschine.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_emul.h"
#include "n_sendeweg.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NT_FRIST_MS 2500       // je Schritt: Seitenmeldung gelesen bzw. Wirkung nach der Quittung
#define NT_TASTE_FRIST_MS 5000 // Taste gelesen und quittiert (die Emulation selbst gibt je 2 s)
#define NT_ABSTAND_MS 500      // frühestens so lange nach der letzten Taste die nächste
#define NT_GELESEN_MIN 2       // so oft muss die Maschine eine gemeldete Seite gelesen haben
#define NT_GRUND_MAX 160

typedef struct {
    uint32_t folgen_ok, folgen_abgebrochen, abgelehnt;
    uint32_t tasten, seitenmeldungen;
    uint32_t kipp_am_ziel;     // Schalter-Taste weggelassen, weil der Wert schon am Ziel stand
} nt_zaehler_t;

typedef struct {
    bool laeuft;
    uint16_t id;               // Absicht-ID aus dem Auftrag
    int absicht;               // RP_A_*
    bool lokal;                // Quelle lokal (Berührung am eigenen DWIN)
    int16_t ziel;              // Zielwert der Schalter (0/1), -1 = keiner
    n_weg_t weg;
    int64_t frist_ms;          // Uhr des Aufrufers: bis dahin muss die Folge durch sein
    uint8_t i;                 // aktueller Schritt
    uint8_t phase;             // NT_P_* (n_tasten.c)
    int64_t seit_ms;           // Beginn der Phase
    int64_t naechste_ms;       // frühestens dann die nächste Taste
    uint16_t seite;            // Seite, auf der das Display (für die Maschine) gerade steht
    uint8_t eintrag;           // Tabellenzeile der laufenden Taste
    uint16_t wert0;            // Wert der Prüf-VP vor der Taste
    uint32_t gelesen0, geschrieben0, wechsel0, quitt0, verworfen0;
    // Ergebnis der zuletzt beendeten Folge, bis nt_ergebnis es abholt
    bool ergebnis_da, ergebnis_ok;
    uint16_t ergebnis_id;
    char grund[NT_GRUND_MAX];
    char letzter_grund[NT_GRUND_MAX];   // letzter Abbruch oder letzte Ablehnung (für /api/v1/system)
    nt_zaehler_t z;
} nt_t;

void nt_init(nt_t *t);
// Folge beginnen. frist_ms in der Uhr von nt_schritt. false = abgelehnt, Grund in grund (läuft schon, Taste
// nicht belegt, Seite oder Wert der Emulation unbekannt, leere Folge).
bool nt_start(nt_t *t, ne_t *e, const n_sendeauftrag_t *a, int64_t frist_ms, int64_t ms, char *grund, size_t max);
// Laufende Folge der Absicht id abbrechen (der Kern hat sie beendet): verwirft eingereihte Tasten, kein Ergebnis
// für nt_ergebnis. false = diese Absicht hat keine laufende Folge.
bool nt_abbrechen(nt_t *t, ne_t *e, uint16_t id, int64_t ms, const char *grund);
// Fortschritt, nach jedem Rahmen der Maschine oder periodisch (≤ 20 ms).
void nt_schritt(nt_t *t, ne_t *e, int64_t ms);
// Ergebnis der zuletzt beendeten Folge abholen (einmal). false = keins da.
bool nt_ergebnis(nt_t *t, uint16_t *id, bool *ok, char *grund, size_t max);
// Ist die Taste auf dieser Seite belegt (Tabelle)?
bool nt_belegt(uint16_t taste, uint16_t seite);

#ifdef __cplusplus
}
#endif
