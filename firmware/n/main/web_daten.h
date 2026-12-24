// Oberfläche von N, beim Bauen aus firmware/n/web gepackt (main/web_packen.py, gzip).
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *pfad;      // z. B. "/seiten/live.js"
    const char *typ;       // Content-Type wie im Simulator
    const uint8_t *d;      // gzip
    uint32_t n;
    const char *etag;      // Prüfsumme des Inhalts, in Anführungszeichen wie im Kopf „ETag“
} web_datei_t;

extern const web_datei_t web_dateien[];
extern const size_t web_anzahl;
