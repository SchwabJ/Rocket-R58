// Erstes Aufspielen der Originalplatine über CNP am Tisch (cnp.c, Logik in components/n_kern n_cnp und components/n_cnp)
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void cnp_start(void);      // nach abbild_original_start(), vor web_start(). Andere Boards: nichts
// cnp_funk.cpp. aus: WLAN und Bluetooth ruhen, wahr erst, wenn das WLAN wirklich aus ist
bool cnp_funk_aus(void);
void cnp_funk_an(void);
bool cnp_funk_ruht(void);
bool funk_fremd(void);     // CNP oder das Anlernen der Mühle (anlern_funk.h): So lange darf nichts anderes WLAN oder Bluetooth anfassen

#ifdef __cplusplus
}
#endif
