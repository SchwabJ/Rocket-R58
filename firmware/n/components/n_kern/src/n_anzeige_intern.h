// Zeitplan des Kerns (np_plan_t) als Kalender mit zwei Fenstern je Tag und zurück. Reine Funktionen, für n_anzeige_kern.c und Tests.
//
// Ein Plan im Web gilt für mehrere Tage, am Display hat jeder Tag seine zwei Uhrzeiten. Regeln:
//   - Uhrzeit 1 und 2 sind die Pläne des Tages mit Aus-Zeit und Modus bereit oder abgesenkt, in der Reihenfolge der Liste. Pläne ohne
//     Aus-Zeit und Modus „aus“ kennt Rockets Kalender nicht, sie laufen weiter, ohne am Display zu erscheinen. Ebenso ab dem dritten
//     Plan eines Tages, eingeschaltete gehen vor.
//   - Vom Display angelegte Pläne heißen in der ID u1-… und u2-…: So bleibt „Uhrzeit 2“ die zweite, auch wenn es keine erste gibt.
//   - Beim Speichern ändert sich nur, was am Display geändert wurde. Gehört der Plan nur zu diesem Tag, wird er geändert, sonst
//     verlässt der Tag den Plan und bekommt einen gleichen vorhandenen oder einen neuen. Name und Modus bleiben.
#pragma once
#include "n_anzeige.h"
#include "n_intern.h"

void nanz_woche_aus_plaenen(const np_plan_t *plan, int n, nanz_woche_t *w);
// Falsch = mehr als NP_MAX Pläne nötig, dann bleibt alles, wie es war
bool nanz_plaene_aus_woche(np_plan_t *plan, uint8_t *n, const nanz_woche_t *w);
