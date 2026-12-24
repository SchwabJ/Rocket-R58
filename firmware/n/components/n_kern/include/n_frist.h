// Wartebudget je Verbindung zum Webserver. Er bedient alle Anfragen nacheinander: Wer seine Kopfzeilen oder seinen Körper tröpfeln
// lässt, hielte ihn sonst beliebig lange fest, auch dort, wo ESP-IDF selbst liest (Kopfzeilen, Rest eines abgelehnten Körpers).
// Es zählt nur das Warten auf Daten. Wer Daten liefert, bekommt Zeit dazu, ein langes Update läuft also auch bei schwachem WLAN durch.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define NFR_BUDGET_US 30000000        // so viel darf eine Verbindung warten, höchstens
#define NFR_JE_BYTE_US 244            // 1 s je 4 KB
#define NFR_ERHOLUNG 10               // in Ruhe kommt 1 s je 10 s zurück

typedef struct {
    int64_t rest_us, stand_us;        // übriges Budget, Ende des letzten Lesens
} n_frist_t;

static inline void nfr_neu(n_frist_t *f, int64_t jetzt_us)
{
    f->rest_us = NFR_BUDGET_US;
    f->stand_us = jetzt_us;
}

// Nach jedem Lesen: von ab_us bis bis_us gewartet, bytes gekommen (≤ 0 = keine). false = Budget leer, Verbindung schließen
static inline bool nfr_gelesen(n_frist_t *f, int64_t ab_us, int64_t bis_us, int bytes)
{
    f->rest_us += (ab_us - f->stand_us) / NFR_ERHOLUNG - (bis_us - ab_us) + (bytes > 0 ? (int64_t)bytes * NFR_JE_BYTE_US : 0);
    if (f->rest_us > NFR_BUDGET_US) f->rest_us = NFR_BUDGET_US;
    f->stand_us = bis_us;
    return f->rest_us > 0;
}
