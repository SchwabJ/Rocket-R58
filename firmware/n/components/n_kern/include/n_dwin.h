// Eigenes DWIN-Display an N (Brückenplatine, UART2): Seiten, Felder und Tasten nach protokoll/dwin.yaml.
// Den erzeugten Header (dwin.h für den T5L, dwin_t5.h für den T5) wählt dwin_satz.h, nie kopieren.
//
// Rahmen, T5L ohne CRC, T5 mit CRC16/Modbus, 115200 8N1: 5A A5 <len> <cmd> …; 0x82 schreibt Wörter ab einer VP (Antwort 4F 4B),
// 0x83 liest (Antwort 5A A5 <len> 83 <vp> <n> <wörter>). Tasten schreibt das DWIN als Code in VP 0x5000
// und meldet sie von sich aus (nur T5L); N fragt die VP außerdem alle 100 ms ab und setzt sie nach dem Lesen auf 0.
// Seitenwechsel löst immer N aus (VP 0x0084). N schreibt nur die Feld-VPs, 0x5000, 0x0084 und die Helligkeit
// (0x0082: nachts anzeige.helligkeit_nacht, sonst _tag; Bildschirmschoner nach anzeige.schoner_min ohne Taste).
//
// Reine Logik ohne UART (wie n_emul): Die Plattform reicht empfangene Bytes ohne Kern-Sperre herein
// (nd_rein) und schickt nach dem Freigeben aus, was nd_schritt unter der Kern-Sperre geliefert hat.
// Tasten werden Absichten mit Quelle „lokal“ (nk_absicht): Stufe, Sperre und sicherer Modus prüft der Kern.
// Nie gehen DWIN-Tasten direkt als Tastencode an die Maschine.
//
// Zeiten: ms ist eine monotone Uhr der Plattform (Abstände, Fristen). Die Uhrzeit auf dem Display
// kommt aus dem Kern (Wanduhr des letzten Schritts).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_kern.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nd nd_t;

// Lage der Plattform, die der Kern nicht kennt
typedef struct {
    bool zeit_gueltig;      // Uhr von N gestellt (NTP); sonst zeigt das DWIN „–“ statt 01:00
    bool wlan;              // N im WLAN: Symbol „Verbindung“ in der Statusleiste
    bool versorgt;          // Strom von der Maschine (leitung_versorgt); sonst Seite „Maschine aus“
} nd_lage_t;

typedef struct {
    uint32_t rahmen;        // gültige Rahmen vom DWIN
    uint32_t kaputt;        // verworfene Bytefolgen (falscher Kopf, Länge, Befehl, Lücke)
    uint32_t quittungen;    // 4F 4B auf Schreibrahmen
    uint32_t tasten;        // ausgewertete Tastendrücke
    uint32_t unbekannt;     // Tastencodes, die N nicht kennt
    uint32_t doppelt;       // dieselbe Taste noch einmal gemeldet (Upload und Abfrage)
    uint32_t abgleiche;     // alle Felder und die Helligkeit neu geschrieben (nach Start, Stille, Abweichung auch Seite)
    uint32_t abweichungen;  // DWIN zeigte eine andere Seite (Neustart des DWIN), zählt erst nach zwei richtig gemeldeten
    uint32_t geweckt;       // Tasten, die nur den Bildschirmschoner beendet haben (§5: erste Berührung weckt nur)
} nd_zaehler_t;

nd_t *nd_neu(int64_t ms);
void nd_frei(nd_t *d);
// Bytes vom DWIN (UART2). Ohne Kern-Sperre, nur aus dem einen Faden, der auch nd_schritt ruft.
void nd_rein(nd_t *d, const uint8_t *b, size_t n, int64_t ms);
// Ein Schritt (alle ~50 ms) unter der Kern-Sperre: Tasten auswerten, Seite und Felder rechnen.
// Liefert die Bytes, die danach an das DWIN gehen (höchstens ND_AUS_MAX).
#define ND_AUS_MAX 288
size_t nd_schritt(nd_t *d, n_kern_t *k, const nd_lage_t *lage, int64_t ms, uint8_t *aus, size_t max);

void nd_zaehler(const nd_t *d, nd_zaehler_t *z);
const char *nd_satz_name(void);         // wofür übersetzt wurde (dwin_satz.h), steht beim Start im Protokoll
int nd_seite(const nd_t *d);            // zuletzt gesetzte Seite (mit Versatz des Seitensatzes), -1 = noch keine
// Versatz des Seitensatzes für ein Aussehen (Regel anzeige.aussehen, dwin.yaml › aussehen): „A“ 0, „B“ 20, „C“ 40.
// da: Bit 0/1/2 = Seitensatz A/B/C liegt auf dem DWIN. Unbekanntes Aussehen oder fehlender Satz: 0 (Satz A).
int nd_aussehen_versatz(const char *aussehen, unsigned da);
bool nd_taste_bekannt(uint16_t code);   // Tastencode aus dwin.yaml, den N behandelt

#ifdef __cplusplus
}
#endif
