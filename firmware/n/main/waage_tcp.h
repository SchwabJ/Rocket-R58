// Eine Verbindung zur Funkwaage vom Aufbau bis zum Ende (Inhalt: n_waage_ws.h). Nur Sockets, darum auch im Host-Test (test/waage_ws_test.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "n_waage_ws.h"

typedef struct {
    int64_t (*uhr)(void *ctx);        // ms, gleichmäßig
    bool (*takt)(void *ctx);          // mindestens alle 100 ms, holt die Meldungen ab. false = Verbindung beenden
    void *ctx;
} wtcp_umfeld_t;

// Kehrt erst zurück, wenn die Verbindung zu Ende ist. Rückgabe: Grund, NULL = takt wollte das Ende
const char *wtcp_lauf(nww_t *w, const uint8_t ip[4], uint16_t port, const wtcp_umfeld_t *u);
