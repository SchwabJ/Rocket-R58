// DGUS-Rahmen der Display-Leitung (DWIN): 5A A5 LEN CMD Daten [CRC16/Modbus lo hi].
// C-Übertragung von lauscher/rocket_lauscher_v2/dgus.h (gleiche Regeln, gleiche Namen).
// LEN zählt alle Bytes nach LEN. Ob eine Richtung CRC benutzt, erkennt N je Rahmen selbst.
// Hier wird nur zerlegt. Antworten an die Maschine baut die Display-Emulation (n_emul.h, nur Brücke).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { DGUS_CRC_KEINE = -1, DGUS_CRC_FALSCH = 0, DGUS_CRC_OK = 1 };

typedef struct {
    uint8_t cmd;
    const uint8_t *d;   // Daten nach CMD (ohne CRC)
    uint16_t dn;        // Datenbytes laut Kopf (ohne CRC)
    uint16_t da;        // davon vorhanden
    int8_t crc;         // DGUS_CRC_*
    bool gueltig;
} dgus_rahmen_t;

uint16_t dgus_crc16_modbus(const uint8_t *d, size_t n);

// crc_bekannt: 2 = selbst prüfen, sonst DGUS_CRC_* übernehmen
dgus_rahmen_t dgus_zerlegen(const uint8_t *f, uint16_t n, bool crc_erwartet, int crc_bekannt);
bool dgus_ist_ok_antwort(const dgus_rahmen_t *r);

// Ruft fn(ctx, adr, wort) für jedes VP-Wort eines Schreib- (0x82) oder Datenrahmens (0x83).
typedef void (*dgus_wort_fn)(void *ctx, uint16_t adr, uint16_t wort);
int dgus_vp_woerter(const dgus_rahmen_t *r, dgus_wort_fn fn, void *ctx);
// Erste Adresse und Anzahl der Wörter (0 = kein VP-Rahmen)
uint16_t dgus_vp_bereich(const dgus_rahmen_t *r, uint16_t *adr);

// Byteweiser Parser
typedef enum { DGUS_ART_RAHMEN, DGUS_ART_ROH, DGUS_ART_BRUCH } dgus_art_t;
typedef void (*dgus_ausgabe_fn)(void *ctx, dgus_art_t art, const uint8_t *d, uint16_t n);

#define DGUS_MAX (3 + 255)

typedef struct {
    uint8_t buf[DGUS_MAX];
    uint16_t n, soll;
    uint8_t roh[64];
    uint16_t roh_n;
    uint8_t zustand;
    uint32_t letztes_us;
    dgus_ausgabe_fn aus;
    void *ctx;
} dgus_parser_t;

void dgus_parser_init(dgus_parser_t *p, dgus_ausgabe_fn aus, void *ctx);
void dgus_parser_rein(dgus_parser_t *p, uint8_t b, uint32_t jetzt_us);
// Schließt halbe Rahmen nach einer Pause > luecke_us ab (Bruch)
void dgus_parser_ruhe(dgus_parser_t *p, uint32_t jetzt_us, uint32_t luecke_us);

// Kanal: merkt sich, ob die Richtung CRC benutzt (ab dem ersten Rahmen mit gültiger CRC)
typedef struct {
    bool crc_erwartet;
    uint32_t rahmen, crc_ok, crc_fehler, brueche, roh_bytes;
} dgus_kanal_t;

// Zerlegt einen vollständigen Rahmen des Parsers und führt die Zähler des Kanals
dgus_rahmen_t dgus_kanal_rahmen(dgus_kanal_t *k, const uint8_t *f, uint16_t n);

#ifdef __cplusplus
}
#endif
