// Kleines Display an CN9 (Shot-Timer) der Originalplatine: Der ESP schickt den Stand Byte für Byte mit RR_MINI, die Hauptplatine reicht sie
// durch. Aufbau der Rahmen und was daraus wird: firmware/shot_timer/gemeinsam/st_protokoll.h. Eingestellt über die Regeln mini.*.
//
// Update des kleinen Displays: nmi_datei() einmal beim Start, danach über REST (GET und POST platine/mini, Beispiele in
// docs/plans/2026-12-22-api-platine.json). Dauert rund 5,5 Minuten, eine Antwort gibt es auf diesem Weg nicht. Solange kommen keine Rahmen mit
// dem Stand, und zwischen zwei Byte dürfen höchstens 15 ms liegen, über mehr als 500 Byte hinweg. Unter der Sperre des Kerns geht das nicht:
// Der hält sie alle 200 ms länger (das Update brach an der Maschine nach Sekunden ab). Deshalb schickt nmi_schnell() die Bytes ohne
// Sperre, gerufen bei jedem Zeichen und nach nmi_wecken() ms, immer aus derselben Aufgabe. Alles andere hier läuft unter der Sperre des Kerns.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "n_json.h"

struct n_kern;
struct n_regel;
struct cJSON;
typedef struct nmi nmi_t;

#define NMI_FW_AB 0x0105   // erste Hauptplatine, die RR_MINI kennt

nmi_t *nmi_neu(struct n_kern *k, struct n_regel *r);   // NULL = kein Speicher oder kein Platz an der Leitung
void nmi_takt(nmi_t *m, int64_t ms);                   // nach n_regel_schritt, höchstens ein Byte je Aufruf
// Update, ohne Sperre: rein = neue Zeichen der Hauptplatine, stau_us = was der Sendepuffer noch vor sich hat. raus liefert false, wenn nichts
// hinausging. Rückgabe: Jetzt ist Zeit für anderes, bevor das nächste Byte fällig wird
typedef bool (*nmi_raus_t)(void *ctx, const uint8_t *d, size_t n);
bool nmi_schnell(nmi_t *m, const uint8_t *rein, size_t n, int64_t us, int64_t stau_us, nmi_raus_t raus, void *ctx);
int nmi_wecken(const nmi_t *m, int64_t us);            // so viele ms bis zum nächsten nötigen nmi_schnell(), 0 = der übliche Takt reicht
void nmi_datei(nmi_t *m, const uint8_t *datei, uint32_t laenge);   // bleibt liegen, NULL = keine; was nicht passt, gilt als keine
bool nmi_update(const nmi_t *m);                       // nmi_schnell() ist am Zug, darf ohne Sperre gefragt werden
void nmi_kern_dauer(nmi_t *m, int64_t us);             // so lange war die Aufgabe beim Kern, samt Warten auf die Sperre: längste im Update → kern_ms
int nmi_get(const nmi_t *m, n_json_t *aus);            // m darf NULL sein
int nmi_post(nmi_t *m, const struct cJSON *b, n_json_t *aus);
void nmi_frei(nmi_t *m);
