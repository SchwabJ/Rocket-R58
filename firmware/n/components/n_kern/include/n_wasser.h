// Wasser im Dampfkessel, geschätzt aus der Wärmebilanz. Nur Hinweise, geschaltet wird nichts.
//   H7 Füllventil hängt offen: Mit der Pumpe läuft kaltes Wasser in den Dampfkessel, er verliert im Bezug Wärme.
//   H8 Sonde meldet immer nass: Der Dampf nimmt Wärme und Wasser mit, und es wird nie nachgefüllt.
// Der Regler heizt sofort gegen, die Temperatur allein zeigt darum wenig. Gerechnet wird
//   Verlust = Temperatursturz + Tempo × (Leistung − Halteleistung), die Leistung um den Verzug des Kessels verschoben.
// Zahlen und ihre Herkunft stehen in n_wasser.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "n_lernen.h"
#include "rr_protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NWA_RING 160                   // Sekunden: 90 s Bezug, davor 10 s, danach 20 s, dazu der Verzug

typedef struct {
    // dauerhaft
    float verdampft_g;                 // seit der letzten Füllung
    uint8_t kalt;                      // Bezüge in Folge, in denen der Dampfkessel kaltes Wasser bekam
    float groesste_g;                  // meiste Verdampfung zwischen zwei Füllungen
    float laengste_s;                  // längste Nachfüllung (ohne Erstfüllung)
    float bezug_ks;                    // Verlust im jüngsten bewerteten Bezug, K/s
    float fuellung_ks;                 // Verlust je Sekunde der jüngsten Nachfüllung: so sieht ein offenes Ventil aus
    bool geaendert;                    // etwas davon ist neu, der Aufrufer sichert und löscht das
    // flüchtig: eine Probe je Sekunde
    int16_t t[NWA_RING];               // 0,01 °C
    uint8_t u[NWA_RING];               // %
    int32_t n;                         // Proben seit der letzten Lücke, die jüngste ist n − 1
    bool da, pumpe_s, fuellt_s;
    int64_t vor_ms, probe_ms;
    int32_t t_summe, u_summe;
    int16_t t_n, u_n, soll;
    uint8_t trocken;                   // STATUS in Folge mit trockener Sonde
    // Bezug
    bool pumpe;
    int32_t b_von, b_bis;              // Proben, −1 = keiner
    int32_t fuell_n;                   // Probe der letzten Füllung, −1 = keine
    // Nachfüllung
    int32_t f_von, f_bis;
    float f_s;
    bool fuellt, f_erst;
    // Dampfentnahme
    bool warm, entnahme;
    int16_t e_t0;
    float e_k;
    uint8_t e_ruhig;
} nwa_t;

void nwa_neu(nwa_t *w);                // nur das Flüchtige: neue Verbindung, Lücke
// Jeder STATUS. m = Modell des Dampfkessels (gelernt), NULL = Messung vom 23.12.2026. kalt_ks = Schwelle für H7 in K/s
void nwa_status(nwa_t *w, const rr_status_t *s, int64_t ms, const nln_modell_t *m, float kalt_ks);

// Wasserzufuhr: Fließt im Bezug Wasser, fällt die Kaffeetemperatur. Läuft die Pumpe lange und sie fällt
// nicht, ist vermutlich der Hahn zu. Auch ein Blindsieb oder ein dichter Puck sehen so aus. Nur ein Hinweis.
#define NZL_BEZUEGE 3                  // in Folge, wie beim Füllventil: ein Ausreißer löst nichts aus

typedef struct {
    uint8_t trocken;                   // dauerhaft: Bezüge in Folge ohne Temperatursturz
    bool geaendert;                    // der Aufrufer sichert und löscht das
    // flüchtig
    bool vor_da, bezug, gueltig, im_band;
    int16_t start, tief;               // 0,01 °C
    int32_t pumpe_ms;
    int64_t vor_ms;
} nzl_t;

void nzl_neu(nzl_t *z);                // nur das Flüchtige
void nzl_status(nzl_t *z, const rr_status_t *s, int64_t ms);   // jeder STATUS

#ifdef __cplusplus
}
#endif
