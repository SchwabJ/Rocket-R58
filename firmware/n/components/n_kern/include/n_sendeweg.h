// Sendeweg von N: wie eine Absicht die Maschine erreicht.
//
// Eine Absicht wie „ein“ oder „standby“ wird in der Maschine durch eine Tastenfolge ausgelöst
// (protokoll.yaml, absichten[].weg). Umsetzungen:
//   - Ersatzplatine: direkt als BEFEHL oder EINST_SCHREIBEN an den STM32 (n_kern_regel_sendeweg, direkt = true).
//   - Brücke „Eigenes DWIN“: Tastenfolge über die Display-Emulation (n_tasten.c, main/leitung.c), nur mit
//     Sendefreigabe (CONFIG_N_SENDEFREIGABE_MASCHINE). Ohne Sendefreigabe trägt die Plattform keinen Sendeweg ein.
// Ohne Sendeweg (ausfuehren NULL) nimmt der Kern die Absicht an, sendet nichts, und sie scheitert an der Frist
// („keine Bestätigung von der Maschine“).
//
// Bestätigt wird eine Absicht nie durch den Sendeweg, sondern nur durch Beobachtung des
// Zielwerts auf der Leitung (z. B. maschine.standby == false nach „ein“). Scheitert eine Tastenfolge, meldet die
// Plattform das mit n_kern_absicht_scheitern (Grund im Klartext).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define N_WEG_MAX 32   // längste Tastenfolge (soll_kaffee: bis 20 Wiederholungen plus Hin- und Rückweg)

// Die fertig berechnete Tastenfolge einer Absicht (aus dem Vertrag, mit Wiederholungen und Kippen)
typedef struct {
    uint8_t n;
    struct {
        uint16_t taste;   // Tastencode des Original-Displays für VP 1000
        uint16_t seite;   // Seite, auf der das Display dabei stehen muss (VP 1001)
    } s[N_WEG_MAX];
} n_weg_t;

typedef struct {
    uint16_t id;            // Absicht-ID (1…65535)
    int absicht;            // RP_A_* aus protokoll.h
    const char *art;        // z. B. "ein"
    const char *quelle;     // lokal, web, matter, zeitplan …
    bool hat_wert;
    double wert;            // bei bool 0/1
    int64_t frist_ms;       // bis dahin muss der Zielwert zu sehen sein
    int64_t ms;             // Uhr des Kerns beim Auftrag (dieselbe Uhr wie frist_ms)
    n_weg_t weg;            // die Tastenfolge, nie leer (ist nichts zu tun, ruft der Kern den Sendeweg nicht); bei direkt leer
} n_sendeauftrag_t;

typedef struct {
    void *ctx;
    // true = der Sendeweg setzt die Absicht selbst um (Ersatzplatine: BEFEHL oder EINST_SCHREIBEN an den STM32).
    // Der Kern berechnet dann keine Tastenfolge (auftrag.weg.n = 0) und ruft den Sendeweg auch bei unbekanntem Istwert.
    bool direkt;
    // Startet die Tastenfolge. false = nicht möglich (die Absicht scheitert dann an der Frist).
    // Muss sofort zurückkehren; die Ausführung läuft in der Plattform.
    bool (*ausfuehren)(void *ctx, const n_sendeauftrag_t *auftrag);
    // Optional: Grund der letzten Ablehnung durch ausfuehren (Klartext, z. B. „es läuft schon eine Tastenfolge“).
    // Liefert er einen Text, beendet der Kern die Absicht sofort als gescheitert mit diesem Grund, statt die Frist
    // abzuwarten. NULL bzw. leerer Text: wie bisher nur ein Eintrag im Journal.
    const char *(*grund)(void *ctx);
    // Optional: Der Kern hat die Absicht beendet (ersetzt, gescheitert, Sperre eingeschaltet), solange ihre Folge noch
    // läuft. Bricht die Folge ab und verwirft eingereihte Tasten. Unter der Kern-Sperre, muss sofort zurückkehren.
    void (*abbrechen)(void *ctx, uint16_t id);
} n_sendeweg_t;

#ifdef __cplusplus
}
#endif
