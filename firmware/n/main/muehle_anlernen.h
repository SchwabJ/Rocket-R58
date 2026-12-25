// Meross-Steckdose ohne Konto anlernen: Auftrag, Stand und Ablage (muehle_anlernen.c), aufgerufen aus muehle.c. Ablauf: n_muehle_anlernen.h
#pragma once
#include "n_muehle_anlernen.h"

void manl_start(void);
// Aus dem Web, nur angemeldet. netz = Name des Einrichtungsnetzes, NULL = suchen. NULL = läuft, sonst der Code des Fehlers:
// „laeuft“, „belegt“ (Bezug, Update, Zustand unbekannt), „wlan“, „eingabe“, „speicher“, „nichts“
const char *manl_beginnen(const char *netz);
const char *manl_noch_einmal(void);                // die vorgemerkte Steckdose noch einmal im Heimnetz suchen
void manl_abbrechen(void);                         // nur bevor der ESP das WLAN verlässt. Räumt auch ein altes Ergebnis weg
void manl_ruhen(void);                             // eine andere Steckdose ist eingerichtet: nicht mehr von selbst nach der vorgemerkten suchen
void manl_zuruecknehmen(void);                     // der Auftrag eben hat keine Aufgabe, die ihn ausführt
void manl_vergessen(void);                         // auch die Vormerkung (Steckdose entfernt)
void manl_json(n_json_t *j, bool angemeldet);

// Aus der Mühlen-Aufgabe
bool manl_zu_tun(bool wlan);
bool manl_ausfuehren(nmu_dose_t *neu);             // dauert bis zu fünf Minuten. true = gefunden und geprüft, neu speichern, dann:
void manl_abschluss(bool gespeichert);

// Aus muehle.c: eigene Adresse und Netzmaske, Hardwareadresse aus der ARP-Tabelle („“ = unbekannt)
bool muehle_netz(uint8_t ip[4], uint8_t maske[4]);
void muehle_mac(const uint8_t ip[4], char mac[13]);
