// Direktfunk (ESP-NOW) zur Waage: nur der Funk, Inhalt in n_waage_now.h. Alles außer dem Empfang läuft in der Aufgabe der Waage
#pragma once
#include <stdbool.h>

#include "n_waage_now.h"
#include "waage_tcp.h"

bool wnow_an(void);                   // mehrfach erlaubt. Braucht laufendes WLAN
void wnow_aus(void);                  // vor allem, was das WLAN anhält
void wnow_runde(nwn_t *n, nww_t *w, int warten_ms);   // Empfangenes verarbeiten, Antworten und Befehle senden
// Hört zu, bis die Waage verstummt (Grund) oder takt das Ende will (NULL). Vor dem ersten Gewicht wartet es beliebig lange
const char *wnow_lauf(nwn_t *n, nww_t *w, const wtcp_umfeld_t *u);
