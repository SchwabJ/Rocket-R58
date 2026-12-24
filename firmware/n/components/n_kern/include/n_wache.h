// Selbstüberwachung des ESP: Welche Aufgabe meldet sich nicht mehr? Reine Rechnung, der Hardware-Watchdog dazu steht in main/wache.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { NWA_LEITUNG, NWA_MATTER, NWA_ANZAHL };
#define NWA_KEINER (-1)

#define NWA_LEITUNG_MS 20000u    // liest alle 10 bis 20 ms; das erste Zeichen gibt, wer die Aufgabe anlegt
#define NWA_MATTER_MS 180000u    // Kopplung und Netzwechsel dürfen dauern

typedef struct {
    volatile uint32_t zuletzt[NWA_ANZAHL];   // ms seit dem Start, läuft nach 49 Tagen über
    volatile bool aktiv[NWA_ANZAHL];
} n_wache_t;

void n_wache_neu(n_wache_t *w, uint32_t ms);
void n_wache_puls(n_wache_t *w, int teil, uint32_t ms);      // ab dem ersten Zeichen wird der Teil erwartet
int n_wache_haengt(const n_wache_t *w, uint32_t ms);         // NWA_KEINER oder der erste, der seine Frist überzogen hat
