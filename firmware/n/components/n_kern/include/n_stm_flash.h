// Update des Regelrechners (STM32G071) über den USART-Bootloader im Systemspeicher, nach ST AN3155 (Rev. 22).
// Plattformneutral: Pins und UART kommen über nsf_hal_t (ESP: main/regel.c, Test: test/flash_test.c mit
// simuliertem Bootloader). Festlegungen aus firmware/regel/PERIPHERIE.md §B und §C:
//   - 8E1, Baudraten-Erkennung mit 0x7F. Danach Get (0x00), Get ID (0x02, PID 0x0460), Read Memory (0x11) der
//     Bootloader-ID bei 0x1FFF6FFE (erwartet 0xB4 = V11.4), Extended Erase (0x44) mit GENAU EINER Seite je Befehl
//     (V11.3 verträgt nicht mehr) und 40 ms Wartezeit danach, Write Memory (0x31) in Blöcken zu höchstens 256 Byte
//     (4-Byte-ausgerichtet), Prüfen mit Read Memory.
//   - NIE gesendet: Go (0x21), Write Unprotect (0x73), Readout Protect (0x82), Readout Unprotect (0x92),
//     Write Protect (0x63), Erase (0x43), Mass Erase.
//   - Nach dem Schreiben BOOT0 = 0 und NRST-Puls (kein Go). Danach mindestens 2 s KEIN NRST und keine neue
//     Update-Runde: Die Anwendung schreibt beim ersten Start die Option-Bytes (nBOOT_SEL = 0) und löst OBL_LAUNCH aus,
//     ein Abbruch dabei kann den Chip sperren. nsf_flashen kehrt sofort zurück und verweigert bis zum Ablauf
//     der 2 s jeden neuen Aufruf (NSF_GESPERRT). Auch sonst darf in dieser Zeit niemand NRST geben (main/regel.c).
//   - Erstes Flashen eines LEEREN Chips: BOOT0 wirkt im Werkszustand nicht (nBOOT_SEL = 1). Ab Bootloader V11.3 bootet
//     ein NRST-Puls in den leeren Flash und der Bootloader ist erst nach Netz aus/ein wieder da. Darum NSF_START_OHNE_RESET:
//     nur 0x7F senden, kein NRST. Antwortet nichts: „Netz aus/ein und erneut versuchen“.
//   - Rückfall BEFEHL BOOTLOADER (Magie): Der STM32 springt nach der ANTWORT über einen Software-Reset in den Systemspeicher.
//     NSF_START_BEFEHL wartet 100 ms und sendet 0x7F, ohne NRST.
//   - Antwortet der Bootloader nach BOOT0 = 1 und NRST nicht: „nach SWD-Zugriff erst Netz aus/ein“ (SWD sperrt BOOT0 bis zum
//     nächsten Power-on-Reset, RM0444 S. 69).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rr_protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NSF_FLASH_BASIS 0x08000000u
#define NSF_FLASH_MAX (128u * 1024u)      // STM32G071RB
#define NSF_SEITE 2048u                   // Seitengröße STM32G07x
#define NSF_BLOCK 256u
#define NSF_BL_ID_ADRESSE 0x1FFF6FFEu
#define NSF_BL_ID_V114 0xB4
#define NSF_PID_G071 0x0460
#define NSF_NACHLAUF_MS 2000              // nach dem Reset: kein NRST, kein neuer Versuch

typedef enum {
    NSF_OK = 0,
    NSF_KEIN_ABBILD,        // „kein STM32-Abbild eingebettet“
    NSF_ABBILD_GROSS,       // größer als der Flash
    NSF_GESPERRT,           // weniger als 2 s seit dem letzten Reset
    NSF_KEIN_SYNC,          // der Bootloader antwortet nicht auf 0x7F
    NSF_NACK,               // Bootloader lehnt einen Befehl ab
    NSF_ZEIT,               // Zeitüberschreitung (keine Antwort)
    NSF_PROTOKOLL,          // unerwartete Antwort
    NSF_ID_FALSCH,          // Chip-ID ist nicht 0x0460
    NSF_BL_ID_FALSCH,       // Bootloader-ID ist nicht 0xB4
    NSF_BEFEHL_FEHLT,       // Get meldet einen nötigen Befehl nicht
    NSF_PRUEFFEHLER,        // Lesen nach dem Schreiben weicht ab
} nsf_ergebnis_t;

typedef enum {
    NSF_START_RESET,        // BOOT0 = 1, NRST-Puls (Anwendung läuft, nBOOT_SEL = 0)
    NSF_START_OHNE_RESET,   // leerer Chip, erstes Flashen: nur 0x7F, kein NRST
    NSF_START_BEFEHL,       // nach BEFEHL BOOTLOADER: 100 ms warten, 0x7F, kein NRST
} nsf_start_t;

// Zugriff auf die Hardware. Alle Rückrufe laufen im Flasher-Aufruf (blockierend).
typedef struct {
    void *ctx;
    void (*boot0)(void *ctx, bool hoch);            // GPIO21 zum STM32-Pin BOOT0
    void (*nrst)(void *ctx, bool reset);            // true = STM32 im Reset (GPIO38 high, N-FET zieht NRST)
    void (*uart_modus)(void *ctx, bool gerade);     // true = 8E1 (Bootloader), false = 8N1 (Regelprotokoll)
    void (*leeren)(void *ctx);                      // Empfangspuffer verwerfen
    void (*senden)(void *ctx, const uint8_t *d, size_t n);
    size_t (*lesen)(void *ctx, uint8_t *d, size_t n, uint32_t timeout_ms);   // liefert bis n Byte, weniger bei Zeitüberschreitung
    void (*warten)(void *ctx, uint32_t ms);
    int64_t (*zeit_ms)(void *ctx);                  // monoton
    void (*fortschritt)(void *ctx, int prozent, const char *text);          // darf NULL sein
} nsf_hal_t;

typedef struct {
    int64_t sperre_bis;     // monotone Zeit; vor Ablauf kein neuer Aufruf
    char text[96];          // Meldung zum letzten Aufruf (für Web und Journal)
    uint16_t pid;           // gelesene Chip-ID
    uint8_t bl_id;          // gelesene Bootloader-ID
} nsf_t;

void nsf_init(nsf_t *f);
nsf_ergebnis_t nsf_flashen(nsf_t *f, const nsf_hal_t *h, nsf_start_t start, const uint8_t *abbild, size_t n);
const char *nsf_ergebnis_text(nsf_ergebnis_t e);

// Kennung eines regel.bin: Abbild + 4 Byte CRC32 (IEEE, rr_crc32, Little Endian) über das Abbild (protokoll/regel_protokoll.md,
// „Abbild und bild_crc“). Das ist der Wert, den der STM32 als HALLO_ANTWORT.bild_crc meldet. Liefert false, wenn die Datei zu
// kurz ist oder die angehängten 4 Byte nicht zum Abbild passen (dann nicht flashen). Geflasht wird die ganze Datei.
bool nsf_abbild_kennung(const uint8_t *datei, size_t n, uint32_t *crc);

// Automatisches Update beim Start? Nur bei abweichendem Abbild UND Standby UND beiden Kesseln unter 60 °C.
// Ohne gültige Temperatur gilt der Kessel als nicht kalt. Höchstens NSF_AUTO_VERSUCHE Versuche je Start von N.
#define NSF_AUTO_KALT_C 60
#define NSF_AUTO_VERSUCHE 1
typedef enum {
    NSF_AUTO_JA = 0,
    NSF_AUTO_KEIN_ABBILD,
    NSF_AUTO_GLEICH,        // Abbild-CRC stimmt mit dem laufenden überein
    NSF_AUTO_KEIN_STATUS,
    NSF_AUTO_NICHT_STANDBY,
    NSF_AUTO_NICHT_KALT,    // ein Kessel ≥ 60 °C oder unbekannt
    NSF_AUTO_VERSUCHE_VERBRAUCHT,
} nsf_auto_t;
nsf_auto_t nsf_auto_pruefen(bool abbild_da, uint32_t abbild_crc, bool hallo_da, const rr_hallo_antwort_t *hallo,
                            bool status_da, const rr_status_t *status, int versuche);
const char *nsf_auto_text(nsf_auto_t a);

#ifdef __cplusplus
}
#endif
