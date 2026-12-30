// Eine Verbindung zur Funkwaage vom Aufbau bis zum Ende (Inhalt: n_waage_ws.h). Nur Sockets, darum auch im Host-Test (test/waage_ws_test.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_waage_ws.h"

typedef struct {
    int64_t (*uhr)(void *ctx);        // ms, gleichmäßig
    bool (*takt)(void *ctx);          // mindestens alle 100 ms, holt die Meldungen ab. false = Verbindung beenden
    void *ctx;
} wtcp_umfeld_t;

// Kehrt erst zurück, wenn die Verbindung zu Ende ist. Rückgabe: Grund, NULL = takt wollte das Ende
const char *wtcp_lauf(nww_t *w, const uint8_t ip[4], uint16_t port, const wtcp_umfeld_t *u);

// GET /stand neben der laufenden Verbindung (Akku der Waage): ein Schritt je Takt, keiner wartet
#define WTCP_ABRUF_MS 2000            // so lange höchstens
typedef struct {
    bool laeuft, steht;               // steht: verbunden
    int fd;
    int64_t ab;
    size_t gesendet, frage_n, n, max;
    char *puffer;                     // die Antwort samt Kopfzeilen, endet mit 0
    char frage[160];
} wtcp_abruf_t;

bool wtcp_abruf_start(wtcp_abruf_t *a, const uint8_t ip[4], uint16_t port, int64_t ms, char *puffer, size_t max);
// Ebenso POST /name: Die Waage speichert ihren neuen Namen und startet gleich danach neu
bool wtcp_name_start(wtcp_abruf_t *a, const uint8_t ip[4], uint16_t port, int64_t ms, const char *name, char *puffer, size_t max);
bool wtcp_antwort_ok(const char *puffer);              // die Antwort war 200
int wtcp_abruf_schritt(wtcp_abruf_t *a, int64_t ms);   // 0 läuft, 1 Antwort da (auch eine am Puffer abgeschnittene), −1 gescheitert
void wtcp_abruf_ende(wtcp_abruf_t *a);
