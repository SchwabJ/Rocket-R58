// Teile des Automaten (n_anzeige.c) für die Seiten in n_anzeige_info.c.
#pragma once
#include "n_anzeige.h"

#define NANZ_BIT(b) (UINT64_C(1) << (b))

void nanz_wuenschen(nanz_t *n, uint8_t seite);

// Info (37), Tastensperre (38), WLAN einrichten (27)
uint64_t nanz_info_bloecke(uint8_t seite);                  // Bitmaske der zusätzlichen Blöcke der Seite
uint64_t nanz_info_loeschen(nanz_t *n);                      // Blöcke, die auch ohne ihre Seite auf 0 gehören
void nanz_info_gesendet(nanz_t *n, uint8_t b, const uint16_t *w);   // w = der ganze Block
bool nanz_info_soll(const nanz_t *n, uint8_t b, uint16_t *w);   // falsch = der Block gehört nicht hierher
bool nanz_info_taste(nanz_t *n, uint8_t seite, uint16_t code);  // wahr = erledigt
bool nanz_info_wlan_vorrang(const nanz_t *n);               // „WLAN ändern“: Seite 27 geht vor
void nanz_info_takt(nanz_t *n);
bool nanz_info_halten(const nanz_t *n);                     // die stehende Seite soll über den 60-s-Rückfall bleiben
