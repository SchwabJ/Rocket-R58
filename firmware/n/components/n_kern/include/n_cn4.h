// Leitung an CN4 der Originalplatine (SCI1): verteilt die empfangenen Bytes und gibt die Leitung zwischen dem Betrieb (n_regel)
// und dem Update über den Lader im Chip (n_lader) weiter. Plattformneutral, damit der Host-Test denselben Code prüft wie das Gerät.
//
// n_lader hört immer mit. Braucht er die Leitung (nla_aktiv), schweigt n_regel und bekommt nichts, offene Aufträge enden. Gibt er
// sie zurück, kann ein anderes Programm laufen: n_regel beginnt von vorn. Was hinausgeht, geht immer durch das Tor (n_platine.h).
//
// Nebenläufigkeit: alles unter der Sperre des Kerns, auch das Tor. Zeit: monoton, nicht die Wanduhr.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_lader.h"
#include "n_platine.h"
#include "n_regel.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    nsw_t *tor;
    n_regel_t *regel;
    nla_t lader;
    int64_t ms;
    bool beim_lader;                   // nla_aktiv beim letzten Hinsehen
    uint32_t einstieg;                 // Auftrag RR_B_BOOTLOADER, 0 = keiner
    void (*baud)(void *ctx, uint32_t baudrate);   // Baudrate umstellen, wenn alles hinaus ist, und den Empfang verwerfen
    void *ctx;
} nc4_t;

// tor und regel sind schon eingerichtet (nsw_init mit fester Wahl NSW_W_EIGEN, n_regel_init)
void nc4_init(nc4_t *c, nsw_t *tor, n_regel_t *regel, void (*baud)(void *ctx, uint32_t baudrate), void *ctx);
void nc4_rein(nc4_t *c, const uint8_t *d, size_t n, int64_t ms);
// Alle ≤ 10 ms
void nc4_takt(nc4_t *c, int64_t ms);

#ifdef __cplusplus
}
#endif
