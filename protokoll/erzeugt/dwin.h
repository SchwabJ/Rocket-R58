/* Erzeugt aus protokoll/dwin.yaml von firmware/dwin/dwin_bau.py. Nicht von Hand ändern. */
#pragma once

#define DW_VERSION 2
#define DW_BAUD 115200
#define DW_VP_TASTE 0x5000
#define DW_VP_SEITE_WECHSELN 0x0084  /* 5A 01 00 <seite> */
#define DW_VP_SEITE_AKTUELL 0x0014
#define DW_VP_HELLIGKEIT 0x0082  /* <aktiv 0–100> <Ruhe 0–100>, dann Ruhezeit in 10 ms */

/* Seiten */
#define DW_SEITE_VERBINDEN 0
#define DW_SEITE_MASCHINE 1
#define DW_SEITE_SOLL_KAFFEE 2
#define DW_SEITE_SOLL_DAMPF 3
#define DW_SEITE_INFO 4
#define DW_SEITE_SHOT 5
#define DW_SEITE_ERGEBNIS 6
#define DW_SEITE_FEHLER 7
#define DW_SEITE_STANDBY 8
#define DW_SEITE_AUS 9
#define DW_SEITE_KEINE_DATEN 10
#define DW_SEITEN_ANZAHL 11

/* Aussehen (Regel anzeige.aussehen): Seitensatz je Aussehen. Seite id des Satzes = Bild versatz + id in
 * 32.ICL. DA = 0: Satz noch nicht gebaut, N zeigt dann Satz A. */
#define DW_AUSSEHEN_A_VERSATZ 0  /* Klar */
#define DW_AUSSEHEN_A_DA 1
#define DW_AUSSEHEN_B_VERSATZ 20  /* Crema */
#define DW_AUSSEHEN_B_DA 1
#define DW_AUSSEHEN_C_VERSATZ 40  /* Glimmlicht */
#define DW_AUSSEHEN_C_DA 1

/* Tastencodes (stehen nach dem Antippen in DW_VP_TASTE) */
#define DW_TASTE_NAV_MASCHINE 0x0101
#define DW_TASTE_NAV_SOLL 0x0102
#define DW_TASTE_NAV_INFO 0x0103
#define DW_TASTE_HAUPTTASTE 0x0201
#define DW_TASTE_KARTE_KAFFEE 0x0202
#define DW_TASTE_KARTE_DAMPF 0x0203
#define DW_TASTE_BLATT_KAFFEE 0x0301
#define DW_TASTE_BLATT_DAMPF 0x0302
#define DW_TASTE_KAFFEE_MINUS 0x0303
#define DW_TASTE_KAFFEE_PLUS 0x0304
#define DW_TASTE_DAMPF_MINUS 0x0305
#define DW_TASTE_DAMPF_PLUS 0x0306
#define DW_TASTE_DAMPFKESSEL 0x0307
#define DW_TASTE_SPERRE 0x0401
#define DW_TASTE_WARTUNG_ERLEDIGT 0x0402
#define DW_TASTE_AUSSEHEN_A 0x0403
#define DW_TASTE_AUSSEHEN_B 0x0404
#define DW_TASTE_AUSSEHEN_C 0x0405
#define DW_TASTE_ZURUECK 0x0501
#define DW_TASTE_EINSCHALTEN 0x0601

/* Felder: erste VP und Anzahl Stellen (je Stelle ein Wort) */
#define DW_VP_UHR_HH 0x5100
#define DW_STELLEN_UHR_HH 1
#define DW_VP_UHR_MM 0x5101
#define DW_STELLEN_UHR_MM 1
#define DW_VP_VERBINDUNG 0x5102
#define DW_STELLEN_VERBINDUNG 1
#define DW_VP_PILLE_L 0x5103
#define DW_STELLEN_PILLE_L 1
#define DW_VP_PILLE_R 0x5104
#define DW_STELLEN_PILLE_R 1
#define DW_VP_KAFFEE_IST_A 0x5105
#define DW_STELLEN_KAFFEE_IST_A 1
#define DW_VP_KAFFEE_IST_B 0x5106
#define DW_STELLEN_KAFFEE_IST_B 1
#define DW_VP_DAMPF_IST_A 0x5107
#define DW_STELLEN_DAMPF_IST_A 1
#define DW_VP_DAMPF_IST_B 0x5108
#define DW_STELLEN_DAMPF_IST_B 1
#define DW_VP_KAFFEE_ZUSATZ 0x5109
#define DW_STELLEN_KAFFEE_ZUSATZ 1
#define DW_VP_DAMPF_ZUSATZ 0x510A
#define DW_STELLEN_DAMPF_ZUSATZ 1
#define DW_VP_KAFFEE_SOLL_K 0x510B
#define DW_STELLEN_KAFFEE_SOLL_K 1
#define DW_VP_DAMPF_SOLL_K 0x510C
#define DW_STELLEN_DAMPF_SOLL_K 1
#define DW_VP_KAFFEE_BALKEN 0x510D
#define DW_STELLEN_KAFFEE_BALKEN 1
#define DW_VP_DAMPF_BALKEN 0x510E
#define DW_STELLEN_DAMPF_BALKEN 1
#define DW_VP_HEUTE_A 0x510F
#define DW_STELLEN_HEUTE_A 1
#define DW_VP_HEUTE_B 0x5110
#define DW_STELLEN_HEUTE_B 1
#define DW_VP_LETZTER_A 0x5111
#define DW_STELLEN_LETZTER_A 1
#define DW_VP_LETZTER_B 0x5112
#define DW_STELLEN_LETZTER_B 1
#define DW_VP_HAUPTTASTE 0x5113
#define DW_STELLEN_HAUPTTASTE 1
#define DW_VP_SOLL_A 0x5114
#define DW_STELLEN_SOLL_A 1
#define DW_VP_SOLL_B 0x5115
#define DW_STELLEN_SOLL_B 1
#define DW_VP_HINWEIS 0x5116
#define DW_STELLEN_HINWEIS 1
#define DW_VP_DAMPFKESSEL 0x5117
#define DW_STELLEN_DAMPFKESSEL 1
#define DW_VP_SPERRE 0x5118
#define DW_STELLEN_SPERRE 1
#define DW_VP_WARTUNG 0x5119
#define DW_STELLEN_WARTUNG 1
#define DW_VP_ERLEDIGT 0x511A
#define DW_STELLEN_ERLEDIGT 1
#define DW_VP_MELDUNG 0x511B
#define DW_STELLEN_MELDUNG 3
#define DW_VP_AUSSEHEN 0x511E
#define DW_STELLEN_AUSSEHEN 1
#define DW_VP_SHOT_TEMP_A 0x511F
#define DW_STELLEN_SHOT_TEMP_A 1
#define DW_VP_SHOT_TEMP_B 0x5120
#define DW_STELLEN_SHOT_TEMP_B 1
#define DW_VP_TIMER_A 0x5121
#define DW_STELLEN_TIMER_A 1
#define DW_VP_TIMER_B 0x5122
#define DW_STELLEN_TIMER_B 1
#define DW_VP_ZIEL_INFO 0x5123
#define DW_STELLEN_ZIEL_INFO 1
#define DW_VP_ZEITLEISTE 0x5124
#define DW_STELLEN_ZEITLEISTE 40
#define DW_VP_LETZTER_SHOT_A 0x514C
#define DW_STELLEN_LETZTER_SHOT_A 1
#define DW_VP_LETZTER_SHOT_B 0x514D
#define DW_STELLEN_LETZTER_SHOT_B 1
#define DW_VP_URTEIL 0x514E
#define DW_STELLEN_URTEIL 1
#define DW_VP_URTEIL_GROSS 0x514F
#define DW_STELLEN_URTEIL_GROSS 1
#define DW_VP_FEHLER_TITEL 0x5150
#define DW_STELLEN_FEHLER_TITEL 1
#define DW_VP_FEHLER_TUN 0x5151
#define DW_STELLEN_FEHLER_TUN 1
#define DW_VP_NUMMER_A 0x5152
#define DW_STELLEN_NUMMER_A 1
#define DW_VP_NUMMER_B 0x5153
#define DW_STELLEN_NUMMER_B 1
#define DW_VP_SB_HH 0x5154
#define DW_STELLEN_SB_HH 1
#define DW_VP_SB_MM 0x5155
#define DW_STELLEN_SB_MM 1
#define DW_VP_SB_HINWEIS 0x5156
#define DW_STELLEN_SB_HINWEIS 1
#define DW_VP_KD_HH 0x5157
#define DW_STELLEN_KD_HH 1
#define DW_VP_KD_MM 0x5158
#define DW_STELLEN_KD_MM 1
#define DW_VP_FORTSCHRITT 0x5159
#define DW_STELLEN_FORTSCHRITT 1
#define DW_VP_SOLL_SKALA 0x515A
#define DW_STELLEN_SOLL_SKALA 1
#define DW_VP_ZIEL_MARKE_VON 0x515B
#define DW_STELLEN_ZIEL_MARKE_VON 1
#define DW_VP_ZIEL_MARKE_BIS 0x515C
#define DW_STELLEN_ZIEL_MARKE_BIS 1
#define DW_VP_KAFFEE_TON_A 0x515D
#define DW_STELLEN_KAFFEE_TON_A 1
#define DW_VP_KAFFEE_TON_B 0x515E
#define DW_STELLEN_KAFFEE_TON_B 1

/* Werte der Icon-Sätze: benannte Werte, je Bereich Index der ersten Zahl (AB) und die Zahlen VON–BIS */
#define DW_UHR_HH_STRICH 0  /* –– */
#define DW_UHR_HH_B0_AB 1
#define DW_UHR_HH_B0_VON 0
#define DW_UHR_HH_B0_BIS 23
#define DW_UHR_HH_ANZAHL 25
#define DW_UHR_MM_STRICH 0  /* –– */
#define DW_UHR_MM_B0_AB 1
#define DW_UHR_MM_B0_VON 0
#define DW_UHR_MM_B0_BIS 59
#define DW_UHR_MM_ANZAHL 61
#define DW_VERBINDUNG_VERBUNDEN 0
#define DW_VERBINDUNG_GETRENNT 1
#define DW_VERBINDUNG_ANZAHL 2
#define DW_PILLE_L_UNBEKANNT 0  /* – */
#define DW_PILLE_L_START 1  /* Startet */
#define DW_PILLE_L_AUS 2  /* Aus */
#define DW_PILLE_L_STANDBY 3  /* Standby */
#define DW_PILLE_L_ECO 4  /* Eco */
#define DW_PILLE_L_HEIZT 5  /* Heizt auf */
#define DW_PILLE_L_FAST 6  /* Fast bereit */
#define DW_PILLE_L_BEREIT 7  /* Bereit */
#define DW_PILLE_L_BEZUG 8  /* Bezug läuft */
#define DW_PILLE_L_FEHLER 9  /* Fehler */
#define DW_PILLE_L_ANZAHL 10
#define DW_PILLE_R_LEER_GRAU 0
#define DW_PILLE_R_LEER_HEIZT 1
#define DW_PILLE_R_LEER_BEREIT 2
#define DW_PILLE_R_LEER_BEZUG 3
#define DW_PILLE_R_LEER_FEHLER 4
#define DW_PILLE_R_MIN15 5  /* etwa 15 min */
#define DW_PILLE_R_MIN20 6  /* etwa 20 min */
#define DW_PILLE_R_MIN25 7  /* etwa 25 min */
#define DW_PILLE_R_MIN30 8  /* etwa 30 min */
#define DW_PILLE_R_UEBER30 9  /* über 30 min */
#define DW_PILLE_R_B0_AB 10
#define DW_PILLE_R_B0_VON 1
#define DW_PILLE_R_B0_BIS 10
#define DW_PILLE_R_ANZAHL 20
#define DW_IST_A_LEER 0
#define DW_IST_A_B0_AB 1
#define DW_IST_A_B0_VON 1
#define DW_IST_A_B0_BIS 13
#define DW_IST_A_ANZAHL 14
#define DW_IST_B_STRICH 0  /* –°C */
#define DW_IST_B_B0_AB 1
#define DW_IST_B_B0_VON 0
#define DW_IST_B_B0_BIS 9
#define DW_IST_B_ANZAHL 11
#define DW_ZUSATZ_LEER 0
#define DW_ZUSATZ_HEIZT_KAFFEE 1
#define DW_ZUSATZ_HEIZT_DAMPF 2
#define DW_ZUSATZ_AM_SOLL 3
#define DW_ZUSATZ_ANZAHL 4
#define DW_SOLL_K_STRICH 0  /* Soll– */
#define DW_SOLL_K_B0_AB 1
#define DW_SOLL_K_B0_VON 90
#define DW_SOLL_K_B0_BIS 100
#define DW_SOLL_K_B1_AB 12
#define DW_SOLL_K_B1_VON 117
#define DW_SOLL_K_B1_BIS 126
#define DW_SOLL_K_ANZAHL 22
#define DW_BALKEN_KAFFEE_STUFEN 20
#define DW_BALKEN_KAFFEE_ANZAHL 21
#define DW_BALKEN_DAMPF_STUFEN 20
#define DW_BALKEN_DAMPF_ANZAHL 21
#define DW_HEUTE_A_LEER 0  /* Heute  */
#define DW_HEUTE_A_B0_AB 1
#define DW_HEUTE_A_B0_VON 1
#define DW_HEUTE_A_B0_BIS 9
#define DW_HEUTE_A_ANZAHL 10
#define DW_HEUTE_B_STRICH 0  /* – */
#define DW_HEUTE_B_EINS 1  /* 1 Bezug */
#define DW_HEUTE_B_B0_AB 2
#define DW_HEUTE_B_B0_VON 0
#define DW_HEUTE_B_B0_BIS 9
#define DW_HEUTE_B_ANZAHL 12
#define DW_LETZTER_A_LEER 0  /* Letzter  */
#define DW_LETZTER_A_B0_AB 1
#define DW_LETZTER_A_B0_VON 1
#define DW_LETZTER_A_B0_BIS 9
#define DW_LETZTER_A_ANZAHL 10
#define DW_LETZTER_B_STRICH 0  /* – */
#define DW_LETZTER_B_B0_AB 1
#define DW_LETZTER_B_B0_VON 0
#define DW_LETZTER_B_B0_BIS 9
#define DW_LETZTER_B_ANZAHL 11
#define DW_HAUPTTASTE_EINSCHALTEN 0  /* Einschalten */
#define DW_HAUPTTASTE_STANDBY 1  /* Standby */
#define DW_HAUPTTASTE_EINSCHALTEN_AUS 2  /* Einschalten */
#define DW_HAUPTTASTE_STANDBY_AUS 3  /* Standby */
#define DW_HAUPTTASTE_SCHALTET_EIN 4  /* Schaltet ein … */
#define DW_HAUPTTASTE_GEHT_STANDBY 5  /* Geht in Standby … */
#define DW_HAUPTTASTE_GESPERRT 6  /* Gesperrt */
#define DW_HAUPTTASTE_BEDIENUNG 7  /* Bedienung gesperrt */
#define DW_HAUPTTASTE_MASCHINE_AUS 8  /* Maschine ist aus */
#define DW_HAUPTTASTE_WEG 9  /* Weg noch unbekannt */
#define DW_HAUPTTASTE_LAEUFT 10  /* Läuft schon */
#define DW_HAUPTTASTE_GESCHEITERT 11  /* Nicht ausgeführt */
#define DW_HAUPTTASTE_ANZAHL 12
#define DW_SOLL_A_LEER 0
#define DW_SOLL_A_B0_AB 1
#define DW_SOLL_A_B0_VON 9
#define DW_SOLL_A_B0_BIS 12
#define DW_SOLL_A_ANZAHL 5
#define DW_SOLL_B_STRICH 0  /* –°C */
#define DW_SOLL_B_B0_AB 1
#define DW_SOLL_B_B0_VON 0
#define DW_SOLL_B_B0_BIS 9
#define DW_SOLL_B_ANZAHL 11
#define DW_HINWEIS_LEER 0
#define DW_HINWEIS_BEREICH_KAFFEE 1  /* Bereich 90–100 °C */
#define DW_HINWEIS_BEREICH_DAMPF 2  /* Bereich 117–126 °C */
#define DW_HINWEIS_AUSSTEHEND 3  /* Wird übernommen … */
#define DW_HINWEIS_GESPERRT 4  /* Gesperrt */
#define DW_HINWEIS_BEDIENUNG 5  /* Bedienung gesperrt */
#define DW_HINWEIS_SICHER 6  /* Sicherer Modus: Sollwerte gesperrt */
#define DW_HINWEIS_MASCHINE_AUS 7  /* Maschine ist aus */
#define DW_HINWEIS_WEG 8  /* Weg noch unbekannt */
#define DW_HINWEIS_LAEUFT 9  /* Läuft schon */
#define DW_HINWEIS_GESCHEITERT 10  /* Nicht übernommen */
#define DW_HINWEIS_UNBEKANNT 11  /* Wert noch unbekannt */
#define DW_HINWEIS_SPAETER 12  /* Am Display noch nicht gebaut */
#define DW_HINWEIS_ANZAHL 13
#define DW_SCHALTER_AUS 0
#define DW_SCHALTER_AN 1
#define DW_SCHALTER_UNBEKANNT 2
#define DW_SCHALTER_GESPERRT 3
#define DW_SCHALTER_ANZAHL 4
#define DW_WARTUNG_OK 0  /* Alles in Ordnung */
#define DW_WARTUNG_RUECKSPUELEN 1  /* Rückspülen fällig */
#define DW_WARTUNG_FILTER 2  /* Wasserfilter fällig */
#define DW_WARTUNG_ENTKALKEN 3  /* Entkalken fällig */
#define DW_WARTUNG_STRICH 4  /* – */
#define DW_WARTUNG_FESTLEGEN 5  /* In der App festlegen */
#define DW_WARTUNG_ANZAHL 6
#define DW_ERLEDIGT_LEER 0
#define DW_ERLEDIGT_FREI 1  /* Erledigt */
#define DW_ERLEDIGT_AUS 2  /* Erledigt */
#define DW_ERLEDIGT_ANZAHL 3
#define DW_MELDUNG_LEER 0
#define DW_MELDUNG_KEINE 1  /* Keine Meldungen */
#define DW_MELDUNG_FEHLER 2  /* Fehler an der Maschine */
#define DW_MELDUNG_LECK 3  /* Wasser im Gerät */
#define DW_MELDUNG_DIAG_HEIZ_KAFFEE 4  /* Heizstrom Kaffee weicht ab */
#define DW_MELDUNG_DIAG_HEIZ_DAMPF 5  /* Heizstrom Dampf weicht ab */
#define DW_MELDUNG_DIAG_NULLPUNKT 6  /* Strommessung ungenau */
#define DW_MELDUNG_DIAG_NEUSTARTS 7  /* Steuerung startet oft neu */
#define DW_MELDUNG_DIAG_FEHLER 8  /* Fehler kommen oft vor */
#define DW_MELDUNG_BOOTSCHUTZ 9  /* Sicherer Modus nach Neustarts */
#define DW_MELDUNG_UHR 10  /* Uhr der Maschine weicht ab */
#define DW_MELDUNG_WARTUNG 11  /* Wartung fällig */
#define DW_MELDUNG_WARTUNG_LITER 12  /* Filter oder Entkalken fällig */
#define DW_MELDUNG_SPERRE 13  /* Fernbedienung gesperrt */
#define DW_MELDUNG_ANDERE 14  /* Weitere Meldung, siehe App */
#define DW_MELDUNG_ANZAHL 15
#define DW_AUSSEHEN_A 0
#define DW_AUSSEHEN_B 1
#define DW_AUSSEHEN_C 2
#define DW_AUSSEHEN_ANZAHL 3
#define DW_SHOT_TEMP_A_LEER 0  /* Kaffee  */
#define DW_SHOT_TEMP_A_B0_AB 1
#define DW_SHOT_TEMP_A_B0_VON 1
#define DW_SHOT_TEMP_A_B0_BIS 13
#define DW_SHOT_TEMP_A_ANZAHL 14
#define DW_SHOT_TEMP_B_STRICH 0  /* – */
#define DW_SHOT_TEMP_B_B0_AB 1
#define DW_SHOT_TEMP_B_B0_VON 0
#define DW_SHOT_TEMP_B_B0_BIS 9
#define DW_SHOT_TEMP_B_ANZAHL 11
#define DW_TIMER_A_LEER 0
#define DW_TIMER_A_B0_AB 1
#define DW_TIMER_A_B0_VON 1
#define DW_TIMER_A_B0_BIS 9
#define DW_TIMER_A_ANZAHL 10
#define DW_TIMER_B_STRICH 0  /* – */
#define DW_TIMER_B_B0_AB 1
#define DW_TIMER_B_B0_VON 0
#define DW_TIMER_B_B0_BIS 9
#define DW_TIMER_B_ANZAHL 11
#define DW_ZIEL_INFO_LEER 0
#define DW_ZIEL_INFO_OHNE 1  /* Kein Zielfenster, in der App festlegen */
#define DW_ZIEL_INFO_ANZAHL 2
#define DW_ZEITLEISTE_POS_LINKS 0
#define DW_ZEITLEISTE_POS_MITTE 1
#define DW_ZEITLEISTE_POS_RECHTS 2
#define DW_ZEITLEISTE_VOLL 5
#define DW_ZEITLEISTE_ZIEL_KEIN 0
#define DW_ZEITLEISTE_ZIEL_ANFANG 1
#define DW_ZEITLEISTE_ZIEL_MITTE 2
#define DW_ZEITLEISTE_ZIEL_ENDE 3
#define DW_ZEITLEISTE_ZIEL_EINZELN 4
#define DW_ZEITLEISTE_WERT(pos, voll, ziel) ((pos) * 10 + (voll) * 5 + (ziel))
#define DW_ZEITLEISTE_ANZAHL 30
#define DW_LETZTER_SHOT_A_LEER 0
#define DW_LETZTER_SHOT_A_B0_AB 1
#define DW_LETZTER_SHOT_A_B0_VON 1
#define DW_LETZTER_SHOT_A_B0_BIS 9
#define DW_LETZTER_SHOT_A_ANZAHL 10
#define DW_LETZTER_SHOT_B_STRICH 0  /* – */
#define DW_LETZTER_SHOT_B_B0_AB 1
#define DW_LETZTER_SHOT_B_B0_VON 0
#define DW_LETZTER_SHOT_B_B0_BIS 9
#define DW_LETZTER_SHOT_B_ANZAHL 11
#define DW_URTEIL_LEER 0
#define DW_URTEIL_IM_ZIEL 1  /* im Ziel */
#define DW_URTEIL_ZU_KURZ 2  /* zu kurz */
#define DW_URTEIL_ZU_LANG 3  /* zu lang */
#define DW_URTEIL_OHNE 4  /* ohne Zielfenster */
#define DW_URTEIL_ANZAHL 5
#define DW_URTEIL_GROSS_LEER 0
#define DW_URTEIL_GROSS_IM_ZIEL 1  /* Im Ziel */
#define DW_URTEIL_GROSS_ZU_KURZ 2  /* Zu kurz */
#define DW_URTEIL_GROSS_ZU_LANG 3  /* Zu lang */
#define DW_URTEIL_GROSS_OHNE 4  /* Ohne Zielfenster */
#define DW_URTEIL_GROSS_ANZAHL 5
#define DW_FEHLER_TITEL_LEER 0
#define DW_FEHLER_TITEL_M_1 1  /* Kessel füllt nicht */
#define DW_FEHLER_TITEL_R_1 2  /* Temperaturfühler Kaffee defekt */
#define DW_FEHLER_TITEL_R_2 3  /* Temperaturfühler Dampf defekt */
#define DW_FEHLER_TITEL_R_3 4  /* Temperaturfühler 3 defekt */
#define DW_FEHLER_TITEL_R_4 5  /* Kaffeekessel zu heiß */
#define DW_FEHLER_TITEL_R_5 6  /* Dampfkessel zu heiß */
#define DW_FEHLER_TITEL_R_6 7  /* Kaffeekessel wird nicht warm */
#define DW_FEHLER_TITEL_R_7 8  /* Dampfkessel wird nicht warm */
#define DW_FEHLER_TITEL_R_8 9  /* Kaffeekessel heizt zu schnell */
#define DW_FEHLER_TITEL_R_9 10  /* Dampfkessel heizt zu schnell */
#define DW_FEHLER_TITEL_R_10 11  /* Kaffeeheizung schaltet nicht ab */
#define DW_FEHLER_TITEL_R_11 12  /* Dampfheizung schaltet nicht ab */
#define DW_FEHLER_TITEL_R_13 13  /* Wasserstand im Kessel unklar */
#define DW_FEHLER_TITEL_R_14 14  /* Wasser unter der Maschine */
#define DW_FEHLER_TITEL_R_15 15  /* Sicherheitsabschaltung gestört */
#define DW_FEHLER_TITEL_R_16 16  /* Steuerung zu heiß */
#define DW_FEHLER_TITEL_R_17 17  /* Strommessung stimmt nicht */
#define DW_FEHLER_TITEL_R_18 18  /* Sicherung für Sensoren oder Licht ausgelöst */
#define DW_FEHLER_TITEL_R_19 19  /* Zu wenig Wasser im Tank */
#define DW_FEHLER_TITEL_R_20 20  /* Steuerung hat neu gestartet */
#define DW_FEHLER_TITEL_R_21 21  /* Einrichtung nicht abgeschlossen */
#define DW_FEHLER_TITEL_R_22 22  /* Einstellungen zurückgesetzt */
#define DW_FEHLER_TITEL_R_23 23  /* Maschine braucht zu viel Strom */
#define DW_FEHLER_TITEL_R_24 24  /* Selbsttest fehlgeschlagen */
#define DW_FEHLER_TITEL_R_25 25  /* Pumpe macht eine Pause */
#define DW_FEHLER_TITEL_R_26 26  /* Maschine schaltet nicht ein (Sicherung F3) */
#define DW_FEHLER_TITEL_R_27 27  /* Relais klebt, Strom bleibt an */
#define DW_FEHLER_TITEL_UNBEKANNT 28  /* Unbekannter Fehler */
#define DW_FEHLER_TITEL_M_LISTE {{1, 1}}  /* {Nummer, Index} */
#define DW_FEHLER_TITEL_R_LISTE {{1, 2}, {2, 3}, {3, 4}, {4, 5}, {5, 6}, {6, 7}, {7, 8}, {8, 9}, {9, 10}, {10, 11}, {11, 12}, {12, 1}, {13, 13}, {14, 14}, {15, 15}, {16, 16}, {17, 17}, {18, 18}, {19, 19}, {20, 20}, {21, 21}, {22, 22}, {23, 23}, {24, 24}, {25, 25}, {26, 26}, {27, 27}}  /* {Nummer, Index} */
#define DW_FEHLER_TITEL_ANZAHL 29
#define DW_FEHLER_TUN_LEER 0
#define DW_FEHLER_TUN_ALLGEMEIN 1  /* Ursache beheben. Einzelheiten stehen in der App unter Meldungen. */
#define DW_FEHLER_TUN_M_1 2  /* Wasserzulauf und Hahn prüfen, dann die Maschine aus- und wieder einschalten. */
#define DW_FEHLER_TUN_R_1 3  /* Maschine ausschalten. Den Temperaturfühler und seinen Stecker prüfen lassen. */
#define DW_FEHLER_TUN_R_4 4  /* Maschine ausschalten und abkühlen lassen. Kommt es wieder: Service rufen. */
#define DW_FEHLER_TUN_R_6 5  /* Maschine aus- und wieder einschalten. Bleibt der Kessel kalt: Heizung prüfen lassen. */
#define DW_FEHLER_TUN_R_8 6  /* Vielleicht fehlt Wasser im Kessel. Maschine ausschalten und den Wasserzulauf prüfen. */
#define DW_FEHLER_TUN_R_10 7  /* Maschine sofort ausschalten und den Stecker ziehen. Service rufen. */
#define DW_FEHLER_TUN_R_13 8  /* Maschine aus- und wieder einschalten. Kommt es wieder: Service rufen. */
#define DW_FEHLER_TUN_R_14 9  /* Maschine ausschalten und den Stecker ziehen. Undichte Stelle suchen und trocknen. */
#define DW_FEHLER_TUN_R_18 10  /* Maschine aus- und wieder einschalten. Kommt es wieder: Kabel von Sensoren und Licht prüfen. */
#define DW_FEHLER_TUN_R_19 11  /* Wassertank auffüllen, dann die Maschine aus- und wieder einschalten. */
#define DW_FEHLER_TUN_R_21 12  /* Die Einrichtung in der App zu Ende führen. */
#define DW_FEHLER_TUN_R_22 13  /* Die Maschine nutzt die Werkseinstellungen. Eigene Werte in der App prüfen und neu setzen. */
#define DW_FEHLER_TUN_R_25 14  /* Die Pumpe kühlt ab. Kurz warten, dann weiter beziehen. */
#define DW_FEHLER_TUN_R_26 15  /* Sicherung F3 prüfen, dann die Maschine aus- und wieder einschalten. */
#define DW_FEHLER_TUN_M_LISTE {{1, 2}}  /* {Nummer, Index} */
#define DW_FEHLER_TUN_R_LISTE {{1, 3}, {2, 3}, {3, 3}, {4, 4}, {5, 4}, {6, 5}, {7, 5}, {8, 6}, {9, 6}, {10, 7}, {11, 7}, {12, 2}, {13, 8}, {14, 9}, {15, 8}, {16, 4}, {17, 8}, {18, 10}, {19, 11}, {20, 8}, {21, 12}, {22, 13}, {23, 8}, {24, 8}, {25, 14}, {26, 15}, {27, 7}}  /* {Nummer, Index} */
#define DW_FEHLER_TUN_ANZAHL 16
#define DW_NUMMER_A_LEER 0
#define DW_NUMMER_A_CODE 1  /* Nummer  */
#define DW_NUMMER_A_B0_AB 2
#define DW_NUMMER_A_B0_VON 1
#define DW_NUMMER_A_B0_BIS 9
#define DW_NUMMER_A_ANZAHL 11
#define DW_NUMMER_B_LEER 0
#define DW_NUMMER_B_STRICH 1  /* – */
#define DW_NUMMER_B_B0_AB 2
#define DW_NUMMER_B_B0_VON 0
#define DW_NUMMER_B_B0_BIS 9
#define DW_NUMMER_B_ANZAHL 12
#define DW_SB_HH_STRICH 0  /* –– */
#define DW_SB_HH_B0_AB 1
#define DW_SB_HH_B0_VON 0
#define DW_SB_HH_B0_BIS 23
#define DW_SB_HH_ANZAHL 25
#define DW_SB_MM_STRICH 0  /* –– */
#define DW_SB_MM_B0_AB 1
#define DW_SB_MM_B0_VON 0
#define DW_SB_MM_B0_BIS 59
#define DW_SB_MM_ANZAHL 61
#define DW_SB_HINWEIS_EINSCHALTEN 0  /* Antippen zum Einschalten */
#define DW_SB_HINWEIS_WECKEN 1  /* Antippen zeigt die Maschine */
#define DW_SB_HINWEIS_ANZAHL 2
#define DW_FORTSCHRITT_STUFEN 10
#define DW_FORTSCHRITT_ANZAHL 11
#define DW_SOLL_SKALA_STRICH 0
#define DW_SOLL_SKALA_B0_AB 1
#define DW_SOLL_SKALA_B0_VON 90
#define DW_SOLL_SKALA_B0_BIS 100
#define DW_SOLL_SKALA_B1_AB 12
#define DW_SOLL_SKALA_B1_VON 117
#define DW_SOLL_SKALA_B1_BIS 126
#define DW_SOLL_SKALA_ANZAHL 22
#define DW_ZIEL_MARKE_LEER 0
#define DW_ZIEL_MARKE_B0_AB 1
#define DW_ZIEL_MARKE_B0_VON 10
#define DW_ZIEL_MARKE_B0_BIS 40
#define DW_ZIEL_MARKE_ANZAHL 32
#define DW_IST_TON_A_TON_BERNSTEIN 0
#define DW_IST_TON_A_TON_GLUT 1
#define DW_IST_TON_A_JE_TON 14
#define DW_IST_TON_A_LEER 0
#define DW_IST_TON_A_B0_AB 1
#define DW_IST_TON_A_B0_VON 1
#define DW_IST_TON_A_B0_BIS 13
#define DW_IST_TON_A_ANZAHL 28
#define DW_IST_TON_B_TON_BERNSTEIN 0
#define DW_IST_TON_B_TON_GLUT 1
#define DW_IST_TON_B_JE_TON 11
#define DW_IST_TON_B_STRICH 0  /* – */
#define DW_IST_TON_B_B0_AB 1
#define DW_IST_TON_B_B0_VON 0
#define DW_IST_TON_B_B0_BIS 9
#define DW_IST_TON_B_ANZAHL 22
