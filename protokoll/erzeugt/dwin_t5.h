/* Erzeugt aus protokoll/dwin.yaml (Block t5) von firmware/dwin/dwin_bau.py --chip t5. Nicht von Hand ändern.
 * Satz für den DWIN T5 (firmware/dwin/T5). Alles, was hier nicht steht, gilt aus dwin.h. */
#pragma once

#include "dwin.h"

/* Ohne CFG: Die Original-CFG bleibt im Display */
#define DW_T5 1
#define DW_CRC 1  /* jeder Rahmen mit CRC16/Modbus, in beide Richtungen */
#define DW_TASTEN_ABFRAGEN 1  /* das Display meldet nichts von sich aus */
#define DW_HELLIGKEIT_MAX 63  /* DW_VP_HELLIGKEIT: <0–63> 00, dann 0000 */

/* Geändert gegenüber dwin.h */
#undef DW_SEITEN_ANZAHL
#define DW_SEITEN_ANZAHL 12
#undef DW_IST_B_B0_BIS
#define DW_IST_B_B0_BIS 139
#undef DW_IST_B_ANZAHL
#define DW_IST_B_ANZAHL 141
#undef DW_HEUTE_B_B0_BIS
#define DW_HEUTE_B_B0_BIS 99
#undef DW_HEUTE_B_ANZAHL
#define DW_HEUTE_B_ANZAHL 102
#undef DW_LETZTER_B_B0_BIS
#define DW_LETZTER_B_B0_BIS 99
#undef DW_LETZTER_B_ANZAHL
#define DW_LETZTER_B_ANZAHL 101
#undef DW_SOLL_B_B0_BIS
#define DW_SOLL_B_B0_BIS 129
#undef DW_SOLL_B_ANZAHL
#define DW_SOLL_B_ANZAHL 131
#undef DW_HINWEIS_ANZAHL
#define DW_HINWEIS_ANZAHL 17
#undef DW_SHOT_TEMP_B_B0_BIS
#define DW_SHOT_TEMP_B_B0_BIS 139
#undef DW_SHOT_TEMP_B_ANZAHL
#define DW_SHOT_TEMP_B_ANZAHL 141
#undef DW_TIMER_B_B0_BIS
#define DW_TIMER_B_B0_BIS 99
#undef DW_TIMER_B_ANZAHL
#define DW_TIMER_B_ANZAHL 101
#undef DW_LETZTER_SHOT_B_B0_BIS
#define DW_LETZTER_SHOT_B_B0_BIS 99
#undef DW_LETZTER_SHOT_B_ANZAHL
#define DW_LETZTER_SHOT_B_ANZAHL 101
#undef DW_URTEIL_ANZAHL
#define DW_URTEIL_ANZAHL 6
#undef DW_URTEIL_GROSS_ANZAHL
#define DW_URTEIL_GROSS_ANZAHL 6
#undef DW_NUMMER_B_B0_BIS
#define DW_NUMMER_B_B0_BIS 99
#undef DW_NUMMER_B_ANZAHL
#define DW_NUMMER_B_ANZAHL 102
#undef DW_ZIEL_MARKE_B0_BIS
#define DW_ZIEL_MARKE_B0_BIS 60
#undef DW_ZIEL_MARKE_ANZAHL
#define DW_ZIEL_MARKE_ANZAHL 104
#undef DW_IST_TON_B_JE_TON
#define DW_IST_TON_B_JE_TON 141
#undef DW_IST_TON_B_B0_BIS
#define DW_IST_TON_B_B0_BIS 139
#undef DW_IST_TON_B_ANZAHL
#define DW_IST_TON_B_ANZAHL 282

/* Neu */
#define DW_SEITE_ZIEL 11
#define DW_TASTE_ZIEL 0x0701
#define DW_TASTE_ZIEL_VON_MINUS 0x0702
#define DW_TASTE_ZIEL_VON_PLUS 0x0703
#define DW_TASTE_ZIEL_BIS_MINUS 0x0704
#define DW_TASTE_ZIEL_BIS_PLUS 0x0705
#define DW_TASTE_ZIEL_WARN_MINUS 0x0706
#define DW_TASTE_ZIEL_WARN_PLUS 0x0707
#define DW_VP_ZIEL_VON_A 0x515F
#define DW_STELLEN_ZIEL_VON_A 1
#define DW_VP_ZIEL_VON_B 0x5160
#define DW_STELLEN_ZIEL_VON_B 1
#define DW_VP_ZIEL_BIS_A 0x5161
#define DW_STELLEN_ZIEL_BIS_A 1
#define DW_VP_ZIEL_BIS_B 0x5162
#define DW_STELLEN_ZIEL_BIS_B 1
#define DW_VP_ZIEL_WARN_A 0x5163
#define DW_STELLEN_ZIEL_WARN_A 1
#define DW_VP_ZIEL_WARN_B 0x5164
#define DW_STELLEN_ZIEL_WARN_B 1
#define DW_VP_SKALA 0x5165
#define DW_STELLEN_SKALA 1
#define DW_HINWEIS_ZIEL_MIT 13  /* Nachbarwert mitgezogen */
#define DW_HINWEIS_ZIEL_GRENZE 14  /* Grenze erreicht */
#define DW_HINWEIS_ZIEL_APP 15  /* Erst in der App festlegen */
#define DW_HINWEIS_ZIEL_REZEPT 16  /* Rezept hat ein eigenes Ziel */
#define DW_URTEIL_ZU_LANG_ROT 5  /* zu lang */
#define DW_URTEIL_GROSS_ZU_LANG_ROT 5  /* Zu lang */
#define DW_ZIEL_MARKE_TON_KURZ 0
#define DW_ZIEL_MARKE_TON_LANG 1
#define DW_ZIEL_MARKE_JE_TON 52
#define DW_SKALA_KURZ 0
#define DW_SKALA_LANG 1
#define DW_SKALA_ANZAHL 2
#define DW_ZIEL_ZAHL_A_LEER 0
#define DW_ZIEL_ZAHL_A_B0_AB 1
#define DW_ZIEL_ZAHL_A_B0_VON 1
#define DW_ZIEL_ZAHL_A_B0_BIS 9
#define DW_ZIEL_ZAHL_A_ANZAHL 10
#define DW_ZIEL_ZAHL_B_STRICH 0  /* – */
#define DW_ZIEL_ZAHL_B_B0_AB 1
#define DW_ZIEL_ZAHL_B_B0_VON 0
#define DW_ZIEL_ZAHL_B_B0_BIS 99
#define DW_ZIEL_ZAHL_B_ANZAHL 101
