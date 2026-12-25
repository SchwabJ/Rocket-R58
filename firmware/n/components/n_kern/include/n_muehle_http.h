// HTTP mit einer Meross-Steckdose, tolerant. Der HTTP-Client von ESP-IDF taugt dafür nicht: Ohne Content-Length liest
// esp_http_client_perform nur, was im selben Paket wie der Kopf kam, und meldet trotzdem Erfolg.
//
// Belege: github.com/bytespider/Meross, TESTED_DEVICES.md und packages/lib/src/transport/http.ts: MSS310 2.1.16 und MSH300 4.1.26 (laut
// Nutzern auch MSS210 4.2.9) antworten mit „HTTP/1.1 200 OK\n“, danach „Content-Type: …\r\n\r\n“, ohne Content-Length. Das Ende ist
// das Schließen der Verbindung.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NMH_KOPF_MAX 256
// Kopfzeilen der Anfrage (POST /config). Rückgabe Länge, 0 = passt nicht
size_t nmh_kopf(char *aus, size_t max, const char *ip, const char *typ, size_t laenge);

typedef enum { NMH_WEITER = 0, NMH_FERTIG, NMH_KAPUTT } nmh_stand_t;
// Ist die Antwort ganz da? roh = alles bisher Empfangene, zu = die Gegenseite hat geschlossen. Bei NMH_FERTIG steht der Körper am
// Anfang von roh, *laenge lang. Ohne Content-Length reicht auch ein vollständiges JSON-Objekt, manche schließen spät
nmh_stand_t nmh_pruefen(char *roh, size_t n, bool zu, int *status, size_t *laenge);

// Ein POST an http://ip:port/config (main/muehle_http.c, reines POSIX). Rückgabe wie nmu_hole_t: HTTP-Status, < 0 = nicht erreicht,
// NMU_STUMM = verbunden, aber ohne Antwort geschlossen. Die Frist gilt für alles zusammen
int nmh_hole(const char *ip, int port, const char *typ, const char *koerper, size_t laenge, int frist_ms, char *antwort, size_t max,
             size_t *n);

#ifdef __cplusplus
}
#endif
