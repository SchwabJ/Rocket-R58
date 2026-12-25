// Freiwilliges Kennwort für die Weboberfläche (ab Werk aus). Bedienen und Lesen bleibt für alle im WLAN frei, einrichten, aufspielen und
// Automatiken ändern darf dann nur, wer sich an diesem Browser einmal angemeldet hat. Reine Rechnung, Ablage und Zufall gibt main/zugang.c.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NZ_KENNWORT_MIN 6
#define NZ_KENNWORT_MAX 64
#define NZ_COOKIE "rocket_zugang"
#define NZ_COOKIE_ZEICHEN 65              // 32 Byte als Hex und die Null

typedef struct {                          // so liegt es in der Ablage
    uint8_t version;                      // 1; 0 = kein Kennwort
    uint8_t salz[16], hash[32];
    uint8_t schluessel[32];               // steht im Cookie jedes angemeldeten Browsers, neu mit jedem neuen Kennwort
} nz_satz_t;

typedef struct {
    void (*zufall)(uint8_t *ziel, size_t n);
    bool (*hash)(const char *kennwort, size_t n, const uint8_t salz[16], uint8_t aus[32]);   // absichtlich langsam
} nz_krypto_t;

typedef struct {
    nz_satz_t satz;
    const nz_krypto_t *krypto;
    uint8_t falsch;                       // Fehlversuche in Folge
    int64_t gesperrt_bis;
    int64_t hebel_ab;                     // Kennwort vergessen: Hebel
    uint8_t hebel_n;
    int8_t hebel_oben;                    // −1 = noch nicht gesehen
} nz_t;

typedef enum { NZ_OK, NZ_FALSCH, NZ_WARTEN, NZ_LAENGE, NZ_FEHLER } nz_ergebnis_t;

void nz_init(nz_t *z, const nz_krypto_t *krypto);
void nz_laden(nz_t *z, const void *ablage, size_t n);       // Unlesbares gilt als „kein Kennwort“, sonst käme niemand mehr hinein
static inline bool nz_aktiv(const nz_t *z) { return z->satz.version != 0; }

// Darf das jeder im WLAN? Bedienen der Maschine und Lesen ja, der Rest nur angemeldet
bool nz_frei(const char *methode, const char *pfad);
bool nz_ist_absicht(const char *pfad);    // auch mit Schrägstrich am Ende, so wie der Kern den Weg liest
bool nz_absicht_frei(const char *art);   // POST absicht: Ein, Standby, Sollwerte frei, die Automatiken nicht
bool nz_angemeldet(const nz_t *z, const char *cookie_kopf);   // true auch ohne Kennwort

nz_ergebnis_t nz_pruefen(nz_t *z, const char *kennwort, int64_t ms);
nz_ergebnis_t nz_setzen(nz_t *z, const char *bisher, const char *neu, int64_t ms);   // bisher zählt nur, wenn eines gesetzt ist
nz_ergebnis_t nz_entfernen(nz_t *z, const char *bisher, int64_t ms);
void nz_cookie(const nz_t *z, char aus[NZ_COOKIE_ZEICHEN]);

// Vergessen: in Standby den Brühhebel dreimal in 10 s heben. true = Kennwort ist gelöscht (dann sichern)
bool nz_hebel(nz_t *z, bool standby, bool oben, int64_t ms);

#ifdef __cplusplus
}
#endif
