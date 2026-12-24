// Durchreichen (Brückenplatine mit Original-Display, Kconfig „Original-Display durchreichen“).
//
// Die Platine sitzt in der aufgetrennten TFT-Leitung. Die Plattform reicht jedes Byte unverändert weiter:
//   Maschine → Display: roh und sofort (leitung.c), dieses Modul sieht die Rahmen nur zur Beobachtung.
//   Display → Maschine: roh über ndr_display_bytes. Ohne anstehende Taste kommt jedes Byte unverändert heraus.
// Grundsatz: nichts reparieren, nichts neu zusammensetzen, kaputt bleibt kaputt.
//
// Einschleusen einer Taste:
//   Die Maschine fragt etwa 5-mal je Sekunde „Lesen VP 1000 ×3“, das Display antwortet mit
//   5A A5 0C 83 10 00 03 <Taste> <Seite> <1002> <CRC lo hi> (15 Byte, ≈ 1,3 ms bei 115200 Bd).
//   Steht eine Taste an und sind die Vorbedingungen erfüllt, hält das Modul genau diese echte Antwort,
//   bis sie vollständig ist, und prüft: CRC gültig, VP 1000 = 0 (keine echte Berührung), erwartete Seite.
//   Nur dann ersetzt es Wort 0 durch den Tastencode, rechnet die CRC neu und gibt den Rahmen in gleicher
//   Länge weiter. Sonst geht die echte Antwort unverändert durch und die Taste wird verworfen.
//   Eine echte Taste im gehaltenen Rahmen sperrt Fernbefehle für 60 s.
//   Die Maschine quittiert mit einem Schreiben auf VP 1000 (Maschine → Display, geht auch ans Display).
// Zusätzliche Latenz nur in der gehaltenen Antwort: ≈ 1,3 ms (das Original antwortet in ≈ 2 ms).
//
// Seitenmeldungen (Weg zu einer Taste auf einer anderen Seite als der, auf der das echte Display steht):
//   Das Original-Display wechselt manche Seiten selbst (2 → 23 → 4, Feld antippen → 16/17), ohne Tastencode. Die Maschine
//   erfährt es nur aus Wort 1 (VP 1001) der Antwort auf „Lesen VP 1000 ×3“.
//   ndr_seite reiht so eine Meldung ein: Die Antwort geht mit Taste 0 und der neuen Seite hinaus. Danach trägt jede
//   Antwort die gemeldete Seite (das echte Display steht ja noch woanders), bis die Folge fertig ist, 8 s vergehen
//   oder die Maschine selbst die Seite wechselt (Schreiben VP 0084). Taste und Seite werden dann gegen diese Seite geprüft.
//
// Rein rechnend: kein UART, keine Uhr, kein Kern, keine Sperre (die Plattform sperrt).
// Ob überhaupt etwas zur Maschine geht, entscheidet die Plattform (nur mit Sendefreigabe).
// Geprüft mit test/durch_test.c (Byte-Treue, feste Fälle zum Einschleusen).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "n_dgus.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NDR_ANTWORT_N 15          // Antwort auf „Lesen VP 1000 ×3“ mit CRC
#define NDR_SCHLANGE 32
#define NDR_SEITE_EGAL 0xFFFF     // Taste ohne Seitenprüfung (nur für Tests und Sonderfälle)
#define NDR_RUHIG_MIN 3           // so viele Abfragen in Folge mit VP 1000 = 0 vor dem Einschleusen
#define NDR_BERUEHRUNG_MS 10000   // letzte echte Taste mindestens so lange her
#define NDR_SPERRE_MS 60000       // nach einer echten Taste in der gehaltenen Antwort
#define NDR_HALTEN_MAX_MS 5       // eine gehaltene Antwort muss so schnell vollständig sein, sonst geht sie weiter
#define NDR_WARTEN_MAX_MS 5000    // so lange darf eine Taste auf eine passende Abfrage warten
#define NDR_QUITTUNG_MS 2000      // so lange darf die Maschine zum Quittieren brauchen
#define NDR_PAUSE_MS 100          // Abstand nach einer quittierten Taste
#define NDR_VIRT_MS 8000          // so lange gilt eine gemeldete Seite ohne neue Meldung oder Taste

typedef struct {
    uint16_t code;    // Tastencode für VP 1000; 0 = Seitenmeldung (nur seite)
    uint16_t seite;   // Seite, auf der das Display stehen muss (VP 1001), oder NDR_SEITE_EGAL
    bool lokal;
    int64_t seit_ms;  // eingereiht um
} ndr_taste_t;

typedef struct {
    uint32_t abfragen;            // echte Antworten auf „Lesen VP 1000“
    uint32_t ersetzt, quittiert;  // eingeschleust bzw. von der Maschine quittiert
    uint32_t verworfen_frist;     // keine passende Abfrage oder keine Quittung in der Frist
    uint32_t abbruch_taste;       // echte Berührung in der gehaltenen Antwort (Sperre 60 s)
    uint32_t abbruch_seite;       // Display steht nicht auf der erwarteten Seite
    uint32_t abbruch_crc;         // gehaltene Antwort mit falscher CRC
    uint32_t halten_frist;        // gehaltene Antwort kam nicht vollständig, unverändert weitergegeben
    uint32_t halten_anders;       // gehaltener Rahmen war keine Antwort auf VP 1000 ×3
    uint32_t seitenmeldungen;     // Meldungen „Display steht jetzt auf Seite …“ eingeschleust
    uint32_t ueberlagert;         // Antworten, die nur die gemeldete Seite bekamen
} ndr_zaehler_t;

typedef struct {
    ndr_taste_t schlange[NDR_SCHLANGE];
    uint8_t kopf, anzahl;
    bool ersetzt;             // vorderste Taste ist eingeschleust, wartet auf die Quittung
    int64_t ersetzt_ms;
    int64_t naechste_ms;      // frühestens dann die nächste Taste
    bool erlaubt;             // Einschleusen erlaubt (Plattform: Strom von der Maschine, kein sicherer Modus)
    // Rahmengrenzen im Strom Display → Maschine
    uint8_t spur;             // 0 zwischen Rahmen, 1 nach 5A, 2 nach A5, 3 im Rahmen
    uint8_t rest;
    // gehaltene Antwort
    bool haelt;
    uint8_t halt[NDR_ANTWORT_N];
    uint8_t halt_n;
    int64_t halt_ms;
    // Beobachtung der echten Antworten des Displays
    dgus_parser_t beob;
    int64_t jetzt_ms;
    uint8_t ruhig;            // Abfragen in Folge mit VP 1000 = 0
    uint16_t seite;           // VP 1001 aus der letzten echten Antwort
    bool virt;                // eine Seite ist gemeldet (virt_seite), echte Antworten werden überlagert
    uint16_t virt_seite;
    int64_t virt_bis_ms;
    bool halt_taste;          // die gehaltene Antwort ist für die vorderste Taste bzw. Seitenmeldung bestimmt
    bool beruehrt;            // schon eine echte Taste gesehen
    int64_t beruehrung_ms;
    int64_t sperre_bis_ms;
    ndr_zaehler_t z;
} ndr_t;

void ndr_init(ndr_t *d);
void ndr_erlauben(ndr_t *d, bool erlaubt);

// Taste einreihen. false = Schlange voll, Code 0 oder Fernbefehle gesperrt.
bool ndr_taste(ndr_t *d, uint16_t code, uint16_t seite, bool lokal, int64_t ms);
// Seitenmeldung einreihen (siehe oben). false = Schlange voll, Seite 0 oder Fernbefehle gesperrt.
bool ndr_seite(ndr_t *d, uint16_t seite, int64_t ms);

// Vollständiger Rahmen Maschine → Display (zur Beobachtung, weitergereicht hat ihn die Plattform schon).
void ndr_maschine_rahmen(ndr_t *d, const uint8_t *f, uint16_t n, int64_t ms);

// Bytes vom Display. Schreibt nach aus, was jetzt zur Maschine gehen soll, und gibt die Anzahl zurück.
// aus braucht Platz für n + NDR_ANTWORT_N Byte.
uint16_t ndr_display_bytes(ndr_t *d, const uint8_t *in, uint16_t n, int64_t ms, uint8_t *aus, uint16_t max);

// Fristen. Gibt eine gehaltene, nicht vollständige Antwort frei (nach aus, Platz NDR_ANTWORT_N).
uint16_t ndr_schritt(ndr_t *d, int64_t ms, uint8_t *aus, uint16_t max);

bool ndr_haelt(const ndr_t *d);   // eine Antwort wird gerade gehalten (Plattform: schneller nachsehen)

#ifdef __cplusplus
}
#endif
