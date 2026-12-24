// Plattform für den Host-Test: Der Kern steuert statt eines Pins den nachgebildeten Chip.
#pragma once

#include "probe_modell.h"

#define BDM_TAKT_HZ (SIM_MHZ * 1000000u)
#define BDM_SCHNELL
#define BDM_SCHNELL_INLINE inline

static inline uint32_t bdm_takt(void) { return sim_takt(); }
static inline void bdm_warte_bis(uint32_t t) { sim_warte_bis(t); }
static inline void bdm_low(void) { sim_pin(0); }
static inline void bdm_high(void) { sim_pin(1); }
static inline void bdm_los(void) { sim_pin(-1); }
static inline uint32_t bdm_pegel(void) { return sim_pegel(); }
static inline uint32_t bdm_sperren(void) { return sim_sperren(); }
static inline void bdm_freigeben(uint32_t alt) { sim_freigeben(alt); }
static inline void bdm_pause_us(uint32_t us) { sim_pause_us(us); }
static inline void bdm_pull(int richtung) { sim_pull(richtung); }
