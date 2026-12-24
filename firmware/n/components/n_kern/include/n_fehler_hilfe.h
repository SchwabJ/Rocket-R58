// Fehlerhilfe: was jeder Fehler bedeutet, was die Maschine tut, woran es liegt und was man prüft. Eine Quelle für
// `GET platine/fehler`, die Hilfe im Webinterface und die Kurztexte der Fehlerseiten am Display. Nur für die Originalplatine
// (geraet = 2): Folgen und Grenzen aus firmware/original/kern, Stecker und Messwerte aus docs/originalplatine.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NFH_LISTE 6                // Einträge je Liste, dahinter immer ein NULL
#define NFH_TITEL_ZEICHEN 20       // Displayseite 60 + Nummer: Titel genau zwei Zeilen
#define NFH_HANDLUNG_ZEICHEN 27    // Handlung höchstens drei Zeilen, Schrift 18 px

typedef enum {
    NFH_KERN = 0,                  // F01 bis F27, Nummer wie rr_fehler_t
    NFH_GRUND,                     // Grund hinter F20, Nummer wie HAL_G_* bzw. NFH_G_*
    NFH_ESP,                       // sieht nur der ESP, Nummer ab 101 (Anzeige E01 = 101)
} nfh_gruppe_t;

// Gründe für den sicheren Zustand, Werte aus firmware/original/hal/hal_konst.h (dort nicht einbindbar, der ESP-Bau kennt den Pfad
// nicht). Der Test vergleicht beide Listen.
enum {
    NFH_G_OHNE = 0,                // Watchdog ohne notierten Grund
    NFH_G_NEUSTART = 1, NFH_G_EINTRITT = 2, NFH_G_VEKTOR = 3, NFH_G_TAKT = 4, NFH_G_ABGLEICH = 5, NFH_G_PRUEFSUMME = 6,
    NFH_G_CRC = 7, NFH_G_STAPEL = 8, NFH_G_ZEIT = 9, NFH_G_ABLAUF = 10, NFH_G_AUSGANG = 11, NFH_G_NVM = 12, NFH_G_ENDE = 13,
    NFH_G_EINSPRUNG = 14, NFH_G_LADER = 15, NFH_G_UEBERGABE = 16,
    NFH_G_UNTERSPANNUNG = 255,     // Resetursache 5, die HAL notiert dafür keinen Grund
};

typedef enum {
    NFH_E_KEINE_VERBINDUNG = 101,
    NFH_E_LADER = 102,
    NFH_E_FALSCHE_SOFTWARE = 103,
    NFH_E_EINE_RICHTUNG = 104,
    NFH_E_DISPLAY = 105,
    NFH_E_TAKT = 106,
    NFH_E_SPEICHER = 107,
    NFH_E_ENDE = 108,
} nfh_esp_t;

typedef struct {
    uint8_t gruppe;                        // nfh_gruppe_t
    uint8_t nr;
    bool quittierbar;                      // verriegelt, bis jemand quittiert. false = verschwindet von selbst oder ist kein Fehler
    bool moeglich;                         // kann auf der Originalplatine auftreten
    const char *moeglich_grund;            // wie er erkannt wird bzw. warum es ihn hier nicht gibt
    const char *name;                      // F01 bis F27: gleich rr_fehler_text()
    const char *bedeutung;
    const char *folge;                     // was die Maschine tut
    const char *ursachen[NFH_LISTE + 1];   // wahrscheinlichste zuerst
    const char *pruefen[NFH_LISTE + 1];    // in dieser Reihenfolge; am Gerät nur mit gezogenem Netzstecker
    const char *titel[2];                  // Display, je Zeile höchstens NFH_TITEL_ZEICHEN
    const char *handlung[3];               // Display, je Zeile höchstens NFH_HANDLUNG_ZEICHEN, freie Zeilen NULL
    const char *werte[NFH_LISTE + 1];      // passende Livewerte: Pfad in `GET platine/diagnose`, mit „software.“ davor in `GET platine/software`
} n_fehler_hilfe_t;

const n_fehler_hilfe_t *n_fehler_hilfe(int nr);         // 1..27 und 101..107, sonst NULL
const n_fehler_hilfe_t *n_fehler_hilfe_grund(int grund);   // NFH_G_*, sonst NULL
// Eintrag zu einem Neustart. ursache wie im STATUS (3 = Watchdog oder Störung, 5 = Unterspannung), grund aus RR_DIAG. NULL, wenn der
// Neustart gewollt war (1 Netz, 2 Pin, 4 Befehl).
const n_fehler_hilfe_t *n_fehler_hilfe_neustart(int ursache, int grund);
const n_fehler_hilfe_t *n_fehler_hilfe_alle(size_t *anzahl);
