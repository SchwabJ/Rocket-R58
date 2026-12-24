// Welcher Seitensatz im DWIN liegt: DWIN T5 oder T5L (firmware/dwin/DWIN_SET).
// Einzige Stelle, die einen der erzeugten Header wählt. Kern und Tests binden nur diese Datei ein.
//
// Auf dem ESP kommt CONFIG_N_DWIN_T5 aus sdkconfig.h. Ohne die Einbindung hier wäre der Name unbekannt, der Präprozessor
// läse still 0, und N spräche T5L ohne CRC. Am Mac setzt test/pruefen.sh den Schalter mit -D.
#pragma once
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#if CONFIG_N_DWIN_T5
#include "dwin_t5.h"
#else
#include "dwin.h"
#endif
