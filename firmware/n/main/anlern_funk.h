// Funk für das Anlernen einer Meross-Steckdose: kurz ins offene Einrichtungsnetz und zurück (anlern_funk.cpp, Ablauf n_muehle_anlernen.h)
#pragma once
#include "n_muehle_anlernen.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ANLERN_FRIST_MS 90000                      // dann holt der Zeitgeber den ESP zurück, egal, was die Aufgabe tut
#define ANLERN_NEUSTART_MS 30000                   // … und wenn auch das nicht geht, startet er neu: Im NVS steht immer das Heimnetz
#define ANLERN_HEIMWEG_MS 120000                   // ebenso einmal, wenn er so lange nach der Rückkehr nicht verbunden ist

bool anlern_funk_start(void);                      // einmal, vor allem anderen
bool anlern_funk_unterwegs(void);                  // so lange fasst nichts anderes das WLAN an, und das Web antwortet nicht
bool anlern_funk_heim(nma_heim_t *h);              // unser WLAN. false = nicht verbunden, eigenes WLAN an oder ein Wechsel läuft
int anlern_funk_suchen(const char *name, nma_netz_t *n, int max);   // aus dem Heimnetz. name = gezielt, NULL = alle. < 0 = ging nicht
bool anlern_funk_hin(const nma_netz_t *n, int frist_ms);
void anlern_funk_zurueck(void);                    // darf mehrfach kommen
bool anlern_funk_daheim(void);

bool matter_n_wlan_ruhig(void);                    // matter_n.cpp: kein Netzwechsel im Gang, eigenes WLAN aus

#ifdef __cplusplus
}
#endif
