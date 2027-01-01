// Akku der Waagen: was sie in GET /stand melden und wann das eine Warnung ist (n_waage_zwei.c)
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { NWK_TASSE, NWK_SIEB, NWK_WAAGEN } nwk_waage_t;   // unter der Tasse, für den Siebträger

// GET /stand › „akku“ gibt es ab Waage 1.16
#define NWZ_AKKU_ABSTAND_MS (5 * 60000)   // so selten wird gefragt
#define NWZ_AKKU_NOCHMAL_MS 20000         // ein erstes „fast leer“ wird bald bestätigt, ebenso „lädt“ bei einem Balken
typedef struct {
    struct { int8_t balken; bool laedt; } w[2];   // [0] die letzte Meldung, [1] die davor; balken −1 = unbekannt
    uint8_t n;                        // so viele davon gelten
    bool gefragt;
    int64_t ms, gefragt_ms;           // w[0] kam, zuletzt gefragt
} nwz_akku_t;

// Antwort auf GET /stand samt Kopfzeilen: 1 = „akku“ gelesen, 0 = die Waage kennt es nicht (balken −1), −1 = keine brauchbare Antwort
int nwz_akku_lesen(const char *antwort, int8_t *balken, bool *laedt);
void nwz_akku_merken(nwz_akku_t *a, int64_t ms, int balken, bool laedt);
void nwz_akku_gefragt(nwz_akku_t *a, int64_t ms);
bool nwz_akku_faellig(const nwz_akku_t *a, int64_t ms);
bool nwz_akku_warnung(const nwz_akku_t *a);   // zweimal in Folge 1 Balken oder weniger, ohne Laden

#ifdef __cplusplus
}
#endif
