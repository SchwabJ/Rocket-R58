// Einstellungen des Regelrechners: Werte im RAM, Prüfung gegen die Grenzen aus rr_einst.h,
// Flash-Abbild mit Kopf und CRC32, Auswahl der neueren von zwei Seiten (Entwurf §6.7, PERIPHERIE.md §8).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rr_protokoll.h"

#define RK_EINST_MAGIE 0x31454B52u      // "RKE1"
#define RK_EINST_LAYOUT 2               // Kopf-Layout; neue Einstellungen ändern es nicht (Anzahl steht im Kopf).
                                        // 2: wandler_ma_pro_v entfallen (Hauptrelais 16.12.2026), Schlüssel dahinter verschoben
// Kopf: Magie u32, Layout u16, Anzahl u16, Folge u32; dann Anzahl × i32; dann CRC32 über alles davor.
#define RK_EINST_ABBILD_MAX (12 + 4 * RR_E_ANZAHL + 4 + 8)   // + Auffüllen auf 8 Byte (Doppelwort)

typedef struct {
    int32_t wert[RR_E_ANZAHL];
    uint32_t folge;             // Schreibzähler (höher = neuer)
    bool geaendert;             // seit dem letzten Speichern
    uint32_t geaendert_ms;      // Zeitpunkt der letzten Änderung
} rk_einst_t;

void rk_einst_werk(rk_einst_t *e);
// Prüfung ohne Zustand: Grenzen aus der Liste und Zusammenhänge (z. B. kennlinie_belegt nur mit Kennlinie)
uint8_t rk_einst_pruefen(const rk_einst_t *e, uint16_t schluessel, int32_t wert);
// Abbild für den Flash (Länge auf 8 Byte aufgefüllt mit 0xFF). Rückgabe Länge.
size_t rk_einst_abbild(const rk_einst_t *e, uint8_t *puf, size_t max);
// Abbild laden. Rückgabe: 0 = ok, 1 = kein gültiges Abbild (Werkswerte), 2 = geladen, aber Werte ersetzt
// (außerhalb der Grenzen → Werkswert) – beides meldet der Kern als F22.
int rk_einst_laden(rk_einst_t *e, const uint8_t *puf, size_t n);
// Welche von zwei Seiten ist gültig und neuer? -1 keine, 0 oder 1.
int rk_einst_seite_waehlen(const uint8_t *s0, size_t n0, const uint8_t *s1, size_t n1);
