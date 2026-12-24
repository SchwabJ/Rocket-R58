// Neue Software für den Shot-Timer über dieselbe Ader. Benutzen Programm, Lader und ESP.
//
// Alle Zahlen haben das obere Byte zuerst, am Ende steht immer CRC-16/CCITT-FALSE über alles davor.
//   Befehl, 12 Byte:   0xA5, ST_BEFEHL, ST_B_*, ST_TYP, Länge (2), Prüfsumme (2), Version (2), CRC
//   Sektor, 517 Byte:  0xA5, ST_SEKTOR, Nummer, 512 Byte (hinter dem Ende 0xFF), CRC
//   Antwort, 10 Byte:  0x5A, ST_VON_*, ST_E_*, Nummer, Prüfsumme (2), Version (2), CRC
//
// Der Chip antwortet auf derselben Ader, indem er sie nach unten zieht (Open Drain). Vor jedem Rahmen muss die Leitung mindestens
// ST_PAUSE_MS ruhig sein, daran erkennt der Lader den Anfang. Sektoren dürfen in jeder Reihenfolge und beliebig oft kommen.
//
// Aufbau des Programms ab 0xC000 (so liegt es auch in der Datei für den ESP):
//   0  'S', 'T'   2  Länge (2)   4  Prüfsumme über Byte 16..Ende (2)   6  Version (2), also 2..7 wie im Befehl
//   8  8 Byte 0xFF; der Lader beschreibt sie, wenn das Programm auf Befehle antwortet („bestätigt“)
//  16  Startadresse, danach Code
#pragma once
#include <stdint.h>

#define ST_BEFEHL 0x4Cu
#define ST_SEKTOR 0x53u
#define ST_ANTWORT 0x5Au
#define ST_TYP 0x16u              // MC9S08PA16A

#define ST_B_FRAGE 1u             // Wer läuft, welche Version? Länge, Prüfsumme und Version sind dabei 0
#define ST_B_ANFANG 2u            // Dieses Programm kommt jetzt. Das laufende Programm geht dafür in den Lader
#define ST_B_ENDE 3u              // Alles geschickt: prüfen und starten

#define ST_VON_PROGRAMM 1u
#define ST_VON_LADER 2u
#define ST_E_GUT 0u
#define ST_E_GLEICH 1u            // läuft schon
#define ST_E_WECHSELT 2u          // Programm geht in den Lader
#define ST_E_FEHLT 3u             // Nummer = erster fehlender Sektor
#define ST_E_UNPASSEND 4u         // kein ANFANG vorher, Nummer oder Länge unmöglich
#define ST_E_FLASH 5u             // Löschen oder Schreiben misslungen
#define ST_E_CRC 6u               // alles da, aber die Prüfsumme stimmt nicht: noch einmal von vorn

#define ST_BEFEHL_LAENGE 12u
#define ST_SEKTOR_BYTES 512u
#define ST_SEKTOR_LAENGE 517u
#define ST_ANTWORT_LAENGE 10u
#define ST_PAUSE_MS 25u

#define ST_K_LAENGE 2u
#define ST_K_PRUEFSUMME 4u
#define ST_K_VERSION 6u
#define ST_K_BESTAETIGT 8u
#define ST_K_START 16u
#define ST_PROGRAMM_MAX 0x3800u   // 0xC000..0xF7FF
#define ST_PROGRAMM_MIN 32u
