// Uhr des ESP: Quelle „internet“ (SNTP, ab Werk) oder „manuell“, dazu die Zeitzone. Regeln uhr.quelle und uhr.zone.
// Alle Funktionen mit n_kern_t unter der Kern-Sperre aufrufen, ms = np_ms().
#pragma once
#include <stddef.h>

#include "n_kern.h"

#ifdef __cplusplus
extern "C" {
#endif

#define N_UHR_JAHR_VON 2026        // davor nimmt die Hauptplatine keine Uhrzeit
#define N_UHR_JAHR_BIS 2037        // danach läuft ihre 32-Bit-Zeit über
#define N_UHR_UEBERNAHME_MS 3000   // so lange nach dem letzten ±1 wird die Uhr gestellt

typedef struct {
    bool manuell;                  // Quelle
    bool gueltig;                  // der ESP hat eine Uhrzeit
    bool entwurf;                  // wird gerade gestellt: Die Felder zeigen den Entwurf, noch nicht die Uhr
    uint16_t jahr;                 // ohne Uhrzeit und ohne Entwurf: 01.01.2026 00:00 als Ausgang zum Stellen
    uint8_t monat, tag, stunde, minute;
} n_uhr_lage_t;

typedef enum { N_UHR_STUNDE, N_UHR_MINUTE, N_UHR_TAG, N_UHR_MONAT, N_UHR_JAHR } n_uhr_feld_t;

void n_uhr_lage(const n_kern_t *k, int64_t ms, n_uhr_lage_t *aus);
// Quelle umstellen (gespeichert, gilt sofort). Ein offener Entwurf wird bei „internet“ verworfen, außer der ESP hat keine Uhrzeit.
void n_uhr_quelle(n_kern_t *k, bool manuell);
// Ein Feld um delta (±1) ändern. Jedes Feld läuft in sich um (23 → 0, 59 → 0, Dezember → Januar, letzter Tag → 1.), ohne
// Übertrag; der Tag wird an die Monatslänge angepasst. Geändert wird ein Entwurf; die Uhr wird N_UHR_UEBERNAHME_MS nach dem
// letzten Aufruf gestellt (Sekunden auf 0), damit nicht jeder Tipp die Uhr springen lässt. false = nicht möglich
// (Quelle internet und der ESP hat eine Uhrzeit).
bool n_uhr_aendern(n_kern_t *k, int64_t ms, n_uhr_feld_t feld, int delta);
// Offenen Entwurf sofort übernehmen (z. B. beim Verlassen der Seite). Die neue Zeit zeigt np_ms() ab dem nächsten Aufruf.
void n_uhr_uebernehmen(n_kern_t *k, int64_t ms);

// --- Zeitzonen: IANA-Name → POSIX-TZ. false = unbekannt. name: die Kurzform zum Speichern (höchstens 23 Zeichen)
bool n_uhr_zone(const char *iana, char *name, size_t max, const char **posix);

// --- SNTP neben der Uhr von Hand (main/geraet.c). lauf_ms läuft nur vorwärts.
typedef struct {
    bool manuell, da;
    int64_t sntp_ms, lauf_ms;      // letzte Meldung und wann sie kam
} n_uhr_sntp_t;
bool n_uhr_sntp_meldung(n_uhr_sntp_t *s, int64_t sntp_ms, int64_t lauf_ms);                // true = Systemuhr stellen
bool n_uhr_sntp_quelle(n_uhr_sntp_t *s, bool manuell, int64_t lauf_ms, int64_t *stellen);  // true = jetzt auf *stellen

#ifdef __cplusplus
}
#endif
