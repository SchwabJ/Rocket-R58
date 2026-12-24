// Software der Originalplatine im ESP: mitgeliefertes Abbild, Ablage für ein hochgeladenes (Partition „platine“) und das
// Hochladen per Web. REST und Ablage selbst: components/n_kern (n_api_flash.h).
#pragma once
#include "n_kern.h"
#include "n_lader.h"

#ifdef __cplusplus
extern "C" {
#endif

// Einmal, nach leitung_start und vor web_start. Nimmt selbst die Kern-Sperre. l = leitung_lader(), NULL = nicht an CN4
void abbild_original_start(n_kern_t *k, nla_t *l);

#ifdef __cplusplus
}
#endif
