// Seiten des ESP am Display der Originalplatine: Kalender, „WLAN und App“, „Zustand“, „Mühle“. Plattformneutral.
//
// Das Display hängt an CN5 des Mainboards, dessen Kern bedient es und reicht durch (rr_protokoll.h, „Display an CN5“): Werte mit
// RR_ANZ_SCHREIBEN, Tasten und Seitenwechsel mit RR_ANZEIGE, eine andere Seite mit RR_B_ANZEIGE_SEITE. Der Kalender liegt im ESP,
// Webinterface und Display bearbeiten denselben Zeitplan (n_kern: plan[]).
//
// Zwei Teile: n_anzeige.c ist der Automat (kennt weder n_kern noch n_regel, nur die Rückrufe in nanz_anbindung_t),
// n_anzeige_kern.c bindet ihn an beide. Die Vorsilbe na_ gehört schon n_absichten.
//
// Regeln für den Verkehr:
//   - nanz_empfang läuft mitten in n_regel_rein und ändert nur den Zustand. Gesendet und gespeichert wird nur in nanz_takt.
//   - Geschrieben wird nur für die Seite, die steht oder gleich kommt, nur Geändertes, höchstens ein Rahmen je NANZ_ABSTAND_MS und
//     nie zwei gleichzeitig: Als geschrieben gilt ein Wert erst mit RR_OK.
//   - Auf der Hauptseite (2) und im Menü (4) schreibt er nur die Felder der Mühle und verlangt dort von sich aus keine Seite. Einzige
//     Ausnahme: Nach Seite 34 → Sprachwahl (11, gehört dem Kern) → Menü holt er Seite 34 wieder.
//   - Ausnahmen davon, nur für Info und Tastensperre (n_anzeige_info.c): Bei gesperrtem Display holt er Seite 38 auch von den
//     Seiten 2 und 4 zurück, beim ersten Start ohne WLAN Seite 27 von Seite 60. Die Seiten 27, 37 und 38 hält er mit einem
//     wiederholten Seitenbefehl über den 60-s-Rückfall.
//   - Eine Seite verlangt der ESP sonst nur als Antwort auf eine Taste oder von einer seiner Seiten zur nächsten. Ausnahme: Beim
//     geführten Rückspülen holt er Seite 36 nach jedem Bezug von der Hauptseite zurück (n_anzeige_wartung.c). Meldet der Kern eine
//     fremde Seite (Fehler, Bezug, Standby, 60-s-Rückfall), verfallen der Wunsch und der Entwurf des Kalenders.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_shots.h"
#include "rr_protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

// ------------------------------------------------------------------ Seiten
#define NANZ_S_STANDBY 1               // gehört dem Kern
#define NANZ_S_HAUPT 2                 // gehört dem Kern, der ESP beschreibt dort nur die Felder der Mühle
#define NANZ_S_MENUE 4                 // gehört dem Kern, der ESP darf nur dorthin zurück
#define NANZ_S_KOPIERT 8               // Kalender: „kopiert“, NANZ_KOPIERT_MS lang
#define NANZ_S_KOPIEREN 9              // Kalender: Rückfrage „Zeiten kopieren?“
#define NANZ_S_KAL_EIN1 10             // Kalender: Feld 0–1 (Uhrzeit 1, Ein)
#define NANZ_S_KAL_AUS1 18             // Feld 2–3 (Uhrzeit 1, Aus)
#define NANZ_S_KAL_EIN2 19             // Feld 4–5 (Uhrzeit 2, Ein)
#define NANZ_S_KAL_AUS2 20             // Feld 6–7 (Uhrzeit 2, Aus)
#define NANZ_S_KAL_LEER 21             // keine Uhrzeit an
#define NANZ_S_HINWEIS 24              // Hinweis vor dem Einschalten des Kalenders
#define NANZ_S_WLAN 25                 // verbunden: fester QR http://rocket.local, IP, Signal
#define NANZ_S_ZUSTAND 53              // Versionen, letzter Fehler, Update; wechselt das Display selbst (von 37 aus). 26 gehört „Shots“
#define NANZ_S_EINRICHTEN 27           // eigenes WLAN „Rocket-R58-XXXX“ offen: fester QR http://192.168.4.1, Name
#define NANZ_S_KEIN_WLAN 28            // weder verbunden noch eigenes WLAN offen, keine Felder
#define NANZ_S_MUEHLE 29               // „Mühle“, von „Geräte“ aus: schalten und ihre Regeln. Wechselt das Display selbst
#define NANZ_S_AUFHEIZEN 30            // „Aufheizen“: das Durchwärmen
#define NANZ_S_ANZEIGEN 55             // „Geräte“: Wege zu 32, 52, 51 und 29, Waage und Mühle schalten, Nacht von/bis; wechselt das Display selbst. 31 gehört „Shots“
#define NANZ_S_GROSS 32                // „Großes Display“: Helligkeit, Tastensperre
#define NANZ_S_KLEIN 52                // „Kleines Display“; wechselt das Display selbst. 33 gehört „Shots“
#define NANZ_S_REGION 34               // „Region“: Weg zur Sprache (Seite 11, gehört dem Kern), Einheiten °C/°F
#define NANZ_S_INFO 37                 // „Weitere Einstellungen“ (ⓘ im Menü): QR zur App, Apple Home, WLAN ändern, Zustand
#define NANZ_S_SPERRE 38               // Tastensperre zum Putzen: Temperaturen und „3× tippen“, sonst nichts
#define NANZ_S_EINRICHTUNG 60          // gehört dem Kern: Einrichtung nötig, davor zeigt der ESP ohne WLAN einmal Seite 27
#define NANZ_S_WARTUNG 35              // „Wartung“: Rückspülen, Wasserfilter, Entkalken
#define NANZ_S_SPUELEN 36              // geführtes Rückspülen
#define NANZ_S_BEZUG 3                 // gehört dem Kern, beim geführten Rückspülen zeigt der ESP dort den Countdown
#define NANZ_S_VORBRUEHEN 50           // wechselt das Display selbst (Menüzeile und Pfeil), der ESP verlangt sie nie
#define NANZ_S_UHR 57                  // „Uhrzeit“ (Zeile auf 34): Internet oder manuell, Stellen von Hand; wechselt das Display selbst
#define NANZ_S_LED 51                  // „Status-LED“: wechselt ebenso selbst (Zeile auf 31 und Pfeil), der ESP verlangt sie nie
#define NANZ_S_SPRACHE 11              // gehört dem Kern: Von dort führt der Pfeil zurück ins Menü, der ESP holt danach Seite 34 wieder

// ------------------------------------------------------------------ Tasten. 26–46: Rockets Codes
#define NANZ_T_KALENDER 26             // Menü: Kalender öffnen
#define NANZ_T_HINWEIS_OK 27           // Seite 24
#define NANZ_T_TAG 28                  // nächster Tag, nach Sonntag wieder Montag
#define NANZ_T_UHRZEIT1 30             // Schalter
#define NANZ_T_UHRZEIT2 31
#define NANZ_T_FELD 32                 // 32–39 = Feld 0–7; 32 selbst nie gesehen, aus der Reihe geschlossen
#define NANZ_T_MINUS 40
#define NANZ_T_PLUS 41
#define NANZ_T_KOPIEREN 42             // → Seite 9
#define NANZ_T_ZURUECK 43              // Pfeil zurück: im Kalender speichern und ins Menü, auf Seite 9 ohne Kopieren zurück
#define NANZ_T_SCHALTER 44             // Menü: Kalender ein/aus
#define NANZ_T_UEBERNEHMEN 46          // Seite 9: Zeiten des gezeigten Tages auf alle Tage kopieren, noch nicht speichern
#define NANZ_T_WLAN 100                // Menü und Seite 60: Seite 25, 27 oder 28, je nach Lage
#define NANZ_T_ZUSTAND 101             // Menü: Seite 37 (von dort wechselt das Display selbst auf 53)
#define NANZ_T_MENUE 102               // Seiten 25, 27–30, 35 und 37: zurück ins Menü
#define NANZ_T_MUEHLE 103              // Seiten 2 und 29: Mühle ein/aus
#define NANZ_T_MUEHLE_SEITE 104        // Menü: Seite 29, ohne eingerichtete Steckdose 30
#define NANZ_T_MUEHLE_EIN 105          // Seite 29: 105 nur von Hand, 106 mit der Maschine, 107 wenn aufgeheizt
#define NANZ_T_MUEHLE_MINUS 108        // Seiten 29 und 30: Durchwärmen (bereitschaft.n_min) in Schritten von NANZ_MUEHLE_SCHRITT
#define NANZ_T_MUEHLE_PLUS 109
#define NANZ_T_MUEHLE_STANDBY 110      // „Mit Standby aus“ umschalten
// 111–114 sind frei: „Geräte“ und seine Unterseiten wechselt das Display selbst
#define NANZ_T_NACHT_VON_MINUS 115     // Seite 31, in halben Stunden, läuft über Mitternacht. Die geraden Codes daneben sind Plus
#define NANZ_T_NACHT_VON_PLUS 116
#define NANZ_T_NACHT_BIS_MINUS 117
#define NANZ_T_NACHT_BIS_PLUS 118
#define NANZ_T_HELL_TAG_MINUS 119      // Seite 32. Helligkeit: bis 20 % in Schritten von 5, darüber 10
#define NANZ_T_HELL_TAG_PLUS 120
#define NANZ_T_HELL_NACHT_MINUS 121
#define NANZ_T_HELL_NACHT_PLUS 122
#define NANZ_T_HELL_STANDBY_MINUS 123
#define NANZ_T_HELL_STANDBY_PLUS 124
#define NANZ_T_MINI_AN 125             // Seite 33: Schalter
#define NANZ_T_MINI_TIMER 126
#define NANZ_T_MINI_HEIZEN 127
#define NANZ_T_MINI_PUMPE 128
#define NANZ_T_MINI_BEREIT 129
#define NANZ_T_MINI_HALTEN_MINUS 130   // letzte Zeit bleibt stehen, Schritt 5 s, 0–60
#define NANZ_T_MINI_HALTEN_PLUS 131
#define NANZ_T_MINI_TAG_MINUS 132
#define NANZ_T_MINI_TAG_PLUS 133
#define NANZ_T_MINI_NACHT_MINUS 134
#define NANZ_T_MINI_NACHT_PLUS 135
#define NANZ_T_LED_AN 136              // Seite 51: Schalter
#define NANZ_T_LED_STANDBY 137         // 137 aus, 138 leuchtet, 139 blinkt
#define NANZ_T_LED_AUFHEIZEN 140       // Schalter: blinkt beim Aufheizen
#define NANZ_T_LED_FEHLER 141          // Schalter: blinkt bei Fehlern
#define NANZ_T_WAAGE 144               // Seite 2: Waage ein/aus
#define NANZ_T_WECKEN 145              // Seite 2, links unten: „Aufwärmen“, wenn die Kessel abgesenkt sind. Tut selbst nichts, jede Taste weckt (beruehrt)
#define NANZ_T_EINHEIT_C 142           // Seite 34: setzen °C bzw. °F (anzeige.temperatur), nicht umschalten wie RR_TASTE_EINHEIT
#define NANZ_T_EINHEIT_F 143
#define NANZ_T_UHR_QUELLE 204          // Seite 57: 204 Internet, 205 manuell
#define NANZ_T_UHR_STELLEN 206         // 206–215: − und + für Stunde, Minute, Tag, Monat, Jahr
#define NANZ_T_TIPP 170                // Seite 38: Tipp auf den Hinweis, dreimal entsperrt
#define NANZ_T_DANEBEN 171             // Seite 38: Tipp daneben, die Zählung beginnt neu
#define NANZ_T_WLAN_AENDERN 172        // Seite 37: eigenes WLAN öffnen, Seite 27
#define NANZ_T_KOPPELN 173             // Seite 37: Apple-Home-Kopplung 15 Minuten öffnen
#define NANZ_T_SPERREN 174             // Seite 32: Tastensperre ein
// Wartung (n_anzeige_wartung.c), 150–159
#define NANZ_T_WARTUNG 150             // Menü: Seite 35
#define NANZ_T_ERLEDIGT 151            // 151–153: „Erledigt“ der Zeile Rückspülen, Wasserfilter, Entkalken
#define NANZ_T_SICHER 154              // 154–156: „Sicher?“ derselben Zeilen
#define NANZ_T_SPUELEN 157             // Seite 35: geführtes Rückspülen
#define NANZ_T_SP_START 227            // Seite 36: „Start“, nach fünf Durchgängen „Weiter“
#define NANZ_T_W_ZURUECK 158           // Seite 35: ins Menü, Seite 36: auf 35
// Vorbrühen, Seite 50: Schalter, dann − und + für „Pumpe an“ und „Pause“
#define NANZ_T_VORBR_AN 160
#define NANZ_T_VORBR_MS_MINUS 161
#define NANZ_T_VORBR_MS_PLUS 162
#define NANZ_T_VORBR_PAUSE_MINUS 163
#define NANZ_T_VORBR_PAUSE_PLUS 164
#define NANZ_VORBR_SCHRITT_MS 500
#define NANZ_WARTUNGEN 3
#define NANZ_FRAGE_MS 6000             // so lange steht „Sicher?“
#define NANZ_MUEHLE_SCHRITT 5
#define NANZ_MUEHLE_MIN_MAX 60

// ------------------------------------------------------------------ Felder: hiernach baut firmware/dwin die Seiten
// Das T5-Display zeigt je Wort ein Bild aus einem Bildersatz („variables Icon“): Das Wort ist die Nummer des Bildes. Es gibt weder
// Schriften noch einen QR-Baustein, die beiden QR-Codes sind feste Bilder im Satz. 0 = leer (kein Bild), wo nichts anderes steht.
typedef enum {
    NANZ_K_TAG = 1,       // 1–7 = Montag–Sonntag
    NANZ_K_TAGTEXT,       // 10 · (Tag − 1) + 2, Rockets Text-Index; unser Satz zeigt ihn nicht
    NANZ_K_FELD,          // 0–7, welches Zeitfeld die Marke trägt
    NANZ_K_ZEIT,          // 100 + Stunde bzw. Minute, vier Worte je Uhrzeit: Ein h, Ein min, Aus h, Aus min
    NANZ_K_SCHALTER,      // 0 aus, 1 an
    // Zeichen einer Zahl mit Punkten: c + 16 · q. c = 1–10 für „0“–„9“, 11 „.“, 12 „:“; q = so viele Punkte stehen im Text rechts
    // von diesem Zeichen (ein Punkt ist schmaler als eine Ziffer, der Satz rückt das Bild um q auf).
    NANZ_K_RECHTS,        // Wort 0 = letztes Zeichen, nach links weiter, Rest 0. „10.0.0.5“ = 6, 11, 17, 27, 33, 43, 49, 50, 0 …
    NANZ_K_LINKS,         // Wort 0 = erstes Zeichen, nur c (q immer 0), Rest 0
    NANZ_K_HEX,           // 1–16 = „0“–„F“
    NANZ_K_BALKEN,        // 0–4 Balken
    NANZ_K_FEHLER,        // Fehlernummer 1–31 (rr_fehler_t), 0 = keiner
    NANZ_K_HINWEIS,       // 0 nichts, 1 = Hinweis zeigen
    NANZ_K_MUEHLE,        // 0 nicht eingerichtet, 1 aus, 2 an, 3 Steckdose antwortet nicht
    NANZ_K_WAHL,          // 0 leer, 1 nur von Hand, 2 mit der Maschine, 3 wenn aufgeheizt
    NANZ_K_MINUTEN,       // 100 + Minuten, 0 = leer
    NANZ_K_DURCH,         // Durchwärmen: 0 kein ESP oder unbekannt, 1 ruht (Standby, aus, ECO), 2 durchwärmen („MM:SS“),
                          // 3 durchgewärmt, 4 aufheizen mit Restminuten (Zehner, Einer, Rest leer), 5 aufheizen ohne
    NANZ_K_FUENFTEL,      // 100 + Wert / 5 (0–20 = 0–100 % bzw. 0–12 = 0–60 s), krumme Werte aus der App gerundet
    NANZ_K_HALBE,         // 100 + halbe Stunde des Tages (0–47 = „00:00“–„23:30“), krumme Zeiten abgerundet
    NANZ_K_DREI,          // 1 aus, 2 leuchtet, 3 blinkt
    NANZ_K_ASCII,         // Text für die QR-Variable (Typ 0x25): zwei Zeichen je Wort, das erste oben, Ende beim ersten 0-Byte
    NANZ_K_HALBSEK,       // halbe Sekunden 1–20 = „0,5 s“–„10,0 s“, 0 = „–“ (die Hauptplatine kann es nicht oder noch nicht gelesen)
} nanz_kodierung_t;

typedef enum {            // Bildersatz
    NANZ_B_ROCKET = 1,    // wie in Rockets Satz an dieser VP (protokoll/dwin_rocket.yaml)
    NANZ_B_ZEICHEN,       // Ziffern, Punkt, Doppelpunkt
    NANZ_B_HEX,           // 0–9, A–F in der Schrift des WLAN-Namens
    NANZ_B_SIGNAL,        // Empfang
    NANZ_B_FEHLER,        // Nummer oder Name des Fehlers
    NANZ_B_UPDATE,        // „Update verfügbar“
    NANZ_B_MUEHLE,        // Schild „Mühle“: aus, an, antwortet nicht
    NANZ_B_ANZEIGEN,      // Prozent, Sekunden, Uhrzeit, Auswahl der Seiten 31–34
    NANZ_B_QR,            // QR-Code, den das Display selbst zeichnet
    NANZ_B_WARTUNG,       // Seiten 3, 35, 36: nur vorhandene Bilder (Ziffern, Marke, Auswahl, Stoppuhr, Bohne, Abdeckung)
    NANZ_B_HALBSEK,       // ganze Zahlen mit „s“ der Seite 50
} nanz_bild_t;

// Kalender in einem Block, 13 Worte. 0x1107–0x110F und 0x111D–0x1123 schreibt der ESP nie: Die Bedeutung von 0x1107 ist offen, die
// sieben Worte ab 0x111D gehören zu Rockets Tagesauswahl beim Kopieren, die unser Satz nicht hat.
#define NANZ_VP_KAL 0x1110
#define NANZ_KAL_WORTE 13
#define NANZ_VP_WLAN 0x3000            // „WLAN und App“ in einem Block, 21 Worte
#define NANZ_WLAN_WORTE 21
#define NANZ_VP_ZUSTAND 0x3020         // „Zustand“ in einem Block, 29 Worte
#define NANZ_ZUSTAND_WORTE 29
// Mühle und Durchwärmen in einem Block (Seiten 2, 4, 29, 30; welche Seite welches Wort zeigt, steht bei den Feldern): Mühlenstand, Wahl, Minuten, mit Standby aus, Stand des
// Durchwärmens, Restzeit „MM:SS“ (nur Seite 2, führende Null leer)
#define NANZ_VP_MUEHLE 0x303D
#define NANZ_MUEHLE_WORTE 10
#define NANZ_VP_WAAGE 0x305A           // Seiten 2 und 55: ein Wort
#define NANZ_VP_ANZEIGEN 0x3047        // Seiten 55, 32, 52, 34 in einem Block
#define NANZ_ANZEIGEN_WORTE 19
// Obere Hälfte des VP-Bereichs des ESP: Info, Tastensperre und WLAN einrichten (ab 0x3800)
#define NANZ_VP_QRWLAN 0x3800          // Seite 27: „WIFI:T:…“, höchstens 45 Zeichen und ein 0-Byte
#define NANZ_QRWLAN_WORTE 24
#define NANZ_VP_SCHLUESSEL 0x3818      // Seite 27: Passwort des eigenen WLANs, 12 Hex-Ziffern (0 = offen)
#define NANZ_SCHLUESSEL_WORTE 12
#define NANZ_VP_INFO 0x3830            // Seite 37: Adresse der App (13 Worte), Kopplungscode (11), Kopplung offen (1)
#define NANZ_INFO_WORTE 25

// Wartung: Seite 35 in einem Block, je Zeile 10 Worte: Stand 3 (letzte Ziffer zuerst), Intervall 4 (erste zuerst), fällig (1),
// Abdeckung von „Sicher?“ und vom Schrägstrich (ohne Intervall), je 1 verdeckt, 2 frei. Ziffer im Wort: 1–10 = „0“–„9“, 0 leer.
// Seiten 3 und 36 in einem zweiten Block
#define NANZ_VP_WARTUNG 0x3100
#define NANZ_WARTUNG_ZEILE 10
#define NANZ_WARTUNG_WORTE 30
#define NANZ_VP_SPUELEN 0x3120
#define NANZ_SPUELEN_WORTE 10
#define NANZ_VP_SP_BILD 0x3130         // Seite 36: Kopien von NSH_SPUEL_SEITE ff. (Bild, Anweisung, Taste)
#define NANZ_SP_BILD_WORTE 24          // Befehl, Anzahl, drei Pakete zu sieben Worten, Ende
#define NANZ_VP_SP_ZAHL 0x3150         // darüber die Sekunden der Pause in großen Ziffern
#define NANZ_SP_ZAHL_WORTE 12          // Befehl, Anzahl, drei Zeichen, Ende
// Vorbrühen (Seite 50). Schon mit dem Menü geschrieben: Das Display wechselt selbst, die Zahlen müssen dann stehen
#define NANZ_VP_VORBRUEHEN 0x312A
#define NANZ_VORBRUEHEN_WORTE 3
// Seite 57: Ziffern als Basisgrafik (n_shots.h, zwölf Pakete), dahinter die Quelle (1 Internet, 2 manuell) und ob − und + zu sehen sind
#define NANZ_VP_UHR 0x3D20
#define NANZ_UHR_WORTE 32
#define NANZ_VP_UHR2 0x3D40
#define NANZ_UHR2_WORTE 8
#define NANZ_VP_UHR_WAHL 0x3D46

#define NANZ_FELDER_WARTUNG(X)                                                                                                     \
    X(W1_STAND,      0x3100,  3, NANZ_K_RECHTS,   NANZ_B_WARTUNG,   "35")                                                          \
    X(W1_INTERVALL,  0x3103,  4, NANZ_K_LINKS,    NANZ_B_WARTUNG,   "35")                                                          \
    X(W1_FAELLIG,    0x3107,  1, NANZ_K_HINWEIS,  NANZ_B_WARTUNG,   "35")                                                          \
    X(W1_FRAGE,      0x3108,  1, NANZ_K_SCHALTER, NANZ_B_WARTUNG,   "35")                                                          \
    X(W1_STRICH,     0x3109,  1, NANZ_K_SCHALTER, NANZ_B_WARTUNG,   "35")                                                          \
    X(W2_STAND,      0x310A,  3, NANZ_K_RECHTS,   NANZ_B_WARTUNG,   "35")                                                          \
    X(W2_INTERVALL,  0x310D,  4, NANZ_K_LINKS,    NANZ_B_WARTUNG,   "35")                                                          \
    X(W2_FAELLIG,    0x3111,  1, NANZ_K_HINWEIS,  NANZ_B_WARTUNG,   "35")                                                          \
    X(W2_FRAGE,      0x3112,  1, NANZ_K_SCHALTER, NANZ_B_WARTUNG,   "35")                                                          \
    X(W2_STRICH,     0x3113,  1, NANZ_K_SCHALTER, NANZ_B_WARTUNG,   "35")                                                          \
    X(W3_STAND,      0x3114,  3, NANZ_K_RECHTS,   NANZ_B_WARTUNG,   "35")                                                          \
    X(W3_INTERVALL,  0x3117,  4, NANZ_K_LINKS,    NANZ_B_WARTUNG,   "35")                                                          \
    X(W3_FAELLIG,    0x311B,  1, NANZ_K_HINWEIS,  NANZ_B_WARTUNG,   "35")                                                          \
    X(W3_FRAGE,      0x311C,  1, NANZ_K_SCHALTER, NANZ_B_WARTUNG,   "35")                                                          \
    X(W3_STRICH,     0x311D,  1, NANZ_K_SCHALTER, NANZ_B_WARTUNG,   "35")                                                          \
    X(SP_UHR,       0x3120,  1, NANZ_K_HINWEIS,  NANZ_B_WARTUNG,   "3")           /* 2 = Stoppuhr */                               \
    X(SP_ZEIT,      0x3121,  2, NANZ_K_LINKS,    NANZ_B_WARTUNG,   "3")           /* Zehner, Einer */                              \
    X(SP_REINIGER,  0x3126,  1, NANZ_K_LINKS,    NANZ_B_WARTUNG,   "36")          /* 0–5 Durchgänge */                             \
    X(SP_KLAR,      0x3128,  1, NANZ_K_LINKS,    NANZ_B_WARTUNG,   "36")                                                           \
    X(VORBR_AN,     0x312A,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "50")                                                           \
    X(VORBR_MS,     0x312B,  1, NANZ_K_HALBSEK,  NANZ_B_HALBSEK,   "50")          /* Pumpe an */                                   \
    X(VORBR_PAUSE,  0x312C,  1, NANZ_K_HALBSEK,  NANZ_B_HALBSEK,   "50")

//  X(Name, VP, Worte, Kodierung, Bildersatz, Seiten)
#define NANZ_FELDER(X)                                                                                                             \
    X(KAL_TAGTEXT,  0x1110,  1, NANZ_K_TAGTEXT,  NANZ_B_ROCKET,    "10, 18–21")                                                    \
    X(KAL_TAG,      0x1111,  1, NANZ_K_TAG,      NANZ_B_ROCKET,    "9, 10, 18–21")                                                 \
    X(KAL_FELD,     0x1112,  1, NANZ_K_FELD,     NANZ_B_ROCKET,    "10, 18–20")                                                    \
    X(KAL_ZEIT1,    0x1113,  4, NANZ_K_ZEIT,     NANZ_B_ROCKET,    "10, 18–21")                                                    \
    X(KAL_ZEIT2,    0x1117,  4, NANZ_K_ZEIT,     NANZ_B_ROCKET,    "10, 18–21")                                                    \
    X(KAL_SCHALTER, 0x111B,  2, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "10, 18–21")   /* Uhrzeit 1, Uhrzeit 2 */                       \
    X(IP,           0x3000, 15, NANZ_K_RECHTS,   NANZ_B_ZEICHEN,   "25")          /* „192.168.100.200“ */                          \
    X(KENNUNG,      0x3010,  4, NANZ_K_HEX,      NANZ_B_HEX,       "27")          /* XXXX in „Rocket-R58-XXXX“, von links */       \
    X(SIGNAL,       0x3014,  1, NANZ_K_BALKEN,   NANZ_B_SIGNAL,    "25")                                                           \
    X(FW_PLATINE,   0x3020,  8, NANZ_K_RECHTS,   NANZ_B_ZEICHEN,   "53")          /* „1.0“ */                                      \
    X(FW_ESP,       0x3028,  8, NANZ_K_RECHTS,   NANZ_B_ZEICHEN,   "53")          /* „0.1.0“ */                                    \
    X(FEHLER,       0x3030,  1, NANZ_K_FEHLER,   NANZ_B_FEHLER,    "53")          /* zuletzt aufgetretener Fehler */               \
    X(FEHLER_ZEIT,  0x3031, 11, NANZ_K_LINKS,    NANZ_B_ZEICHEN,   "53")          /* „TT.MM.HH:MM“, 0 = Zeit unbekannt */          \
    X(UPDATE,       0x303C,  1, NANZ_K_HINWEIS,  NANZ_B_UPDATE,    "53")          /* neuere Software für das Mainboard im ESP */   \
    X(MUEHLE,       0x303D,  1, NANZ_K_MUEHLE,   NANZ_B_MUEHLE,    "2, 4, 29, 55")                                                     \
    X(MUEHLE_EIN,   0x303E,  1, NANZ_K_WAHL,     NANZ_B_MUEHLE,    "29")                                                           \
    X(MUEHLE_NACH,  0x303F,  1, NANZ_K_MINUTEN,  NANZ_B_MUEHLE,    "4, 30")          /* Durchwärmen */                                 \
    X(MUEHLE_STANDBY, 0x3040, 1, NANZ_K_SCHALTER, NANZ_B_ROCKET,   "29")                                                           \
    X(DURCH,        0x3041,  1, NANZ_K_DURCH,    NANZ_B_MUEHLE,    "2")                                                         \
    X(DURCH_ZEIT,   0x3042,  5, NANZ_K_LINKS,    NANZ_B_ZEICHEN,   "2")           /* „ 9:41“, „18   “ */                         \
    X(NACHT_VON,    0x3047,  1, NANZ_K_HALBE,    NANZ_B_ANZEIGEN,  "55")                                                           \
    X(NACHT_BIS,    0x3048,  1, NANZ_K_HALBE,    NANZ_B_ANZEIGEN,  "55")                                                           \
    X(HELL_TAG,     0x3049,  1, NANZ_K_FUENFTEL, NANZ_B_ANZEIGEN,  "32")                                                           \
    X(HELL_NACHT,   0x304A,  1, NANZ_K_FUENFTEL, NANZ_B_ANZEIGEN,  "32")                                                           \
    X(HELL_STANDBY, 0x304B,  1, NANZ_K_FUENFTEL, NANZ_B_ANZEIGEN,  "32")                                                           \
    X(MINI_AN,      0x304C,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "52")                                                           \
    X(MINI_TIMER,   0x304D,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "52")                                                           \
    X(MINI_HEIZEN,  0x304E,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "52")                                                           \
    X(MINI_PUMPE,   0x304F,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "52")                                                           \
    X(MINI_BEREIT,  0x3050,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "52")                                                           \
    X(MINI_HALTEN,  0x3051,  1, NANZ_K_FUENFTEL, NANZ_B_ANZEIGEN,  "52")          /* Sekunden */                                   \
    X(MINI_TAG,     0x3052,  1, NANZ_K_FUENFTEL, NANZ_B_ANZEIGEN,  "52")                                                           \
    X(MINI_NACHT,   0x3053,  1, NANZ_K_FUENFTEL, NANZ_B_ANZEIGEN,  "52")                                                           \
    X(LED_AN,       0x3054,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "51")                                                           \
    X(LED_STANDBY,  0x3055,  1, NANZ_K_DREI,     NANZ_B_ANZEIGEN,  "51")                                                           \
    X(LED_AUFHEIZEN, 0x3056, 1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "51")                                                           \
    X(LED_FEHLER,   0x3057,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "51")                                                           \
    X(EINHEIT,      0x3058,  1, NANZ_K_DREI,     NANZ_B_ANZEIGEN,  "34")          /* 1 °C, 2 °F */                                \
    X(WAAGE,        0x305A,  1, NANZ_K_MUEHLE,   NANZ_B_MUEHLE,    "2, 55")       /* Taste der Waage, Stand wie die Mühle */       \
    X(SHOTS_TASTE,  0x3059,  1, NANZ_K_SCHALTER, NANZ_B_ROCKET,    "32")          /* Taste „Shots“ auf der Hauptseite */            \
    X(QR_WLAN,      0x3800, 24, NANZ_K_ASCII,    NANZ_B_QR,        "27")                                                           \
    X(SCHLUESSEL,   0x3818, 12, NANZ_K_HEX,      NANZ_B_HEX,       "27")          /* drei Gruppen zu vier */                       \
    X(QR_APP,       0x3830, 13, NANZ_K_ASCII,    NANZ_B_QR,        "37")          /* „http://<IP>/“ */                             \
    X(CODE,         0x383D, 11, NANZ_K_LINKS,    NANZ_B_ZEICHEN,   "37")          /* Apple Home „XXXX-XXX-XXXX“ */                 \
    X(KOPPLUNG,     0x3848,  1, NANZ_K_DREI,     NANZ_B_ROCKET,    "37")          /* 1 Kopplung offen, 2 verbunden */                   \
    NANZ_FELDER_WARTUNG(X)

enum {   // NANZ_F_IP = 0x3000 usw.
#define NANZ_X(name, vp, worte, kod, bild, seiten) NANZ_F_##name = vp,
    NANZ_FELDER(NANZ_X)
#undef NANZ_X
};

typedef enum { NANZ_M_EINSCHALTEN = 0, NANZ_M_DURCHWAERMEN, NANZ_M_STANDBY } nanz_muehle_regel_t;   // Wert: NANZ_K_WAHL, Minuten, 0/1

// Regeln der Seiten 55, 32, 52, 34 und 51, je ein Wort ab NANZ_VP_ANZEIGEN in dieser Reihenfolge. Wert in lage.regel[] und beim Schreiben:
// Nacht in Minuten seit 00:00, Helligkeit in Prozent, letzte Zeit in Sekunden, Schalter 0/1, LED im Standby 1 aus, 2 an, 3 blinkt, Temperatur 1 °C, 2 °F
typedef enum {
    NANZ_R_NACHT_VON = 0, NANZ_R_NACHT_BIS, NANZ_R_HELL_TAG, NANZ_R_HELL_NACHT, NANZ_R_HELL_STANDBY, NANZ_R_MINI_AN, NANZ_R_MINI_TIMER,
    NANZ_R_MINI_HEIZEN, NANZ_R_MINI_PUMPE, NANZ_R_MINI_BEREIT, NANZ_R_MINI_HALTEN, NANZ_R_MINI_TAG, NANZ_R_MINI_NACHT, NANZ_R_LED_AN,
    NANZ_R_LED_STANDBY, NANZ_R_LED_AUFHEIZEN, NANZ_R_LED_FEHLER, NANZ_R_TEMPERATUR, NANZ_R_SHOTS_TASTE, NANZ_R_ANZAHL
} nanz_regel_t;

typedef struct {
    const char *name;
    uint16_t vp;
    uint8_t worte;
    uint8_t kodierung;                 // nanz_kodierung_t
    uint8_t bild;                      // nanz_bild_t
    const char *seiten;
} nanz_feld_t;
extern const nanz_feld_t NANZ_FELD[];  // dieselbe Tabelle zur Laufzeit, für Prüfungen
extern const size_t NANZ_FELD_N;

// ------------------------------------------------------------------ Zeiten
#define NANZ_ABSTAND_MS 100            // höchstens ein Rahmen (Werte oder Seite) je Zeitraum, damit der Kern des Mainboards nie stockt
#define NANZ_ABSTAND_ZEICHEN_MS 50     // Zeichen von „Shots“: bis zu zehn Rahmen je Seite, beim Öffnen soll niemand warten. Ein Rahmen
                                       // braucht auf beiden Leitungen zusammen rund 15 ms
#define NANZ_ANTWORT_MS 300            // so lange auf die Antwort warten, dann dieselben Bytes noch einmal
#define NANZ_NACHLAUF_MS 100           // Nach einer Wiederholung nichts Neues, solange noch eine Antwort auf den letzten der gleichen Rahmen
                                       // kommen kann (Abstand vom ersten zum letzten, plus diese Reserve): Sie gälte sonst für den falschen
#define NANZ_ABGELEHNT_MS 500          // nach einer Ablehnung oder RR_WIEDERHOLUNGEN ohne Antwort
#define NANZ_SEITE_MS 500              // Seite ausgeblieben: noch einmal verlangen. Vorher wiederholt n_regel den Befehl selbst (4 × 100 ms)
#define NANZ_WUNSCH_MS 2000            // so lange gilt eine verlangte Seite, danach ist die Taste zu alt
#define NANZ_HALTEN_MS 20000           // so oft hält der ESP die Seiten 27, 37 und 38 über den 60-s-Rückfall
#define NANZ_LAGE_MS 200               // so oft fragt der Automat Lage und Zeitplan ab
#define NANZ_KOPIERT_MS 6000           // Seite 8 steht 6 s, danach wieder der Tag
#define NANZ_ENTWURF_MS 65000          // Der Kern verlässt die Seiten 60 s nach der letzten Taste (RUHE_S, or_anzeige.c). Geht seine
                                       // Meldung verloren, verfällt der Entwurf trotzdem, 5 s später

// ------------------------------------------------------------------ Kalender: zwei Zeitfenster je Wochentag, wie Rocket
typedef struct {
    bool an;
    uint8_t t[4];                      // Ein h, Ein min, Aus h, Aus min
    bool abgesenkt;                    // Modus „abgesenkt“ statt „bereit“ und „bereit um“ statt „ein um“: nur im Web zu wählen, das
    bool bereit_um;                    // Display behält sie bei und nimmt sie beim Kopieren mit
    char plan[24];                     // ID des Plans dahinter, "" = keiner. Zählt beim Vergleichen nicht
} nanz_zeit_t;
typedef struct {
    nanz_zeit_t z[7][2];               // Montag–Sonntag, Uhrzeit 1 und 2
} nanz_woche_t;

// Vorbrühen: Einstellungen der Hauptplatine (RR_E_VORBRUEHEN_*)
typedef enum { NANZ_V_AN = 0, NANZ_V_MS, NANZ_V_PAUSE, NANZ_V_ANZAHL } nanz_vorbr_t;

// ------------------------------------------------------------------ Was die Seiten zeigen
typedef struct {
    bool verbunden;                    // die eigene Software der Originalplatine spricht
    bool display;                      // RR_FL_ANZEIGE: Das Display an CN5 antwortet
    bool kalender;                     // Schalter „Kalender“, im Web „Zeitplan“
    bool wlan;                         // verbunden, mit Adresse
    uint8_t ip[4];
    uint8_t balken;                    // 0–4
    bool hotspot;                      // eigenes WLAN zum Einrichten offen
    uint16_t kennung;                  // XXXX in „Rocket-R58-XXXX“
    uint16_t fw_platine;               // Major << 8 | Minor, 0 = unbekannt
    char fw_esp[16];                   // „0.1.0“
    uint8_t fehler;                    // zuletzt aufgetretener Fehler, 0 = keiner
    bool fehler_zeit;                  // Zeit bekannt
    uint8_t tag, monat, stunde, minute;
    bool update;
    uint8_t muehle;                    // NANZ_K_MUEHLE, 0 = keine Steckdose: dann gelten auch die drei Regeln nicht
    uint8_t waage;                     // NANZ_K_MUEHLE: 2 heißt, sie ist wirklich an. 0 = keine Waage
    uint8_t muehle_einschalten;        // NANZ_K_WAHL
    uint8_t muehle_min;                // Durchwärmen in Minuten (auch ohne Steckdose)
    bool muehle_standby;               // mit Standby aus
    uint8_t durch;                     // NANZ_K_DURCH
    uint16_t durch_s;                  // Restzeit: bei 2 in Sekunden, bei 4 in Minuten
    uint16_t regel[NANZ_R_ANZAHL];     // Seiten 31–34 und 51
    bool matter;                       // Apple Home ist möglich
    bool gekoppelt;                    // mindestens eine Steuerung ist verbunden
    char code[12];                     // elfstelliger Kopplungscode, "" = unbekannt
    char schluessel[13];               // Passwort des eigenen WLANs, "" = offen. Nie loggen
    bool bezug;                        // die Pumpe läuft (Hebel oben)
    bool spuel_bereit;                 // Rückspülen: Das Vorbrühen ist aus, oder es geht nicht aus (dann läuft die Anleitung mit)
    uint16_t vorbr_ms;                 // es wird vorgebrüht: so lange dauern Pumpe und Pause zusammen, 0 = nicht
    struct {                           // Seite 35: Rückspülen, Wasserfilter, Entkalken
        int32_t seit;                  // Bezüge bzw. Tage, −1 = unbekannt
        int32_t intervall;             // Bezüge bzw. Tage, 0 = aus
        bool faellig;
    } wartung[NANZ_WARTUNGEN];
    struct {                           // Seite 50
        bool kann;                     // gelesen und von der Hauptplatine unterstützt, sonst gilt nichts davon
        int32_t wert[NANZ_V_ANZAHL], min[NANZ_V_ANZAHL], max[NANZ_V_ANZAHL];
    } vorbr;
    struct {                           // Seite 57, n_uhr.h
        bool manuell, gueltig;
        uint16_t feld[5];              // Stunde, Minute, Tag, Monat, Jahr
    } uhr;
    nsh_lage_t shots;                  // „Shots“ und Shot-Ziel
} nanz_lage_t;

// ------------------------------------------------------------------ Automat
typedef struct {
    void *ctx;
    // wie n_regel_roh: falsch = nicht gesendet, im nächsten Takt noch einmal
    bool (*senden)(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n);
    void (*lage)(void *ctx, nanz_lage_t *l);
    void (*woche_lesen)(void *ctx, nanz_woche_t *w);
    bool (*woche_schreiben)(void *ctx, const nanz_woche_t *w);   // falsch = nicht gespeichert, nichts geändert
    void (*kalender_setzen)(void *ctx, bool an);
    void (*muehle_schalten)(void *ctx);                          // Taste 103; NULL = keine Mühle
    void (*muehle_regel)(void *ctx, nanz_muehle_regel_t regel, int wert);   // Tasten 105–110
    void (*regel)(void *ctx, nanz_regel_t regel, int wert);                 // Tasten 115–143
    void (*wlan_oeffnen)(void *ctx);                             // Taste 172: eigenes WLAN für 15 Minuten
    bool (*kopplung_starten)(void *ctx);                         // Taste 173: Apple-Home-Kopplung für 15 Minuten
    void (*wartung_erledigt)(void *ctx, int zeile);                         // Tasten 154–156, 0–2
    void (*reinigung)(void *ctx, bool an);                                  // Bezüge ab jetzt als Reinigung zählen
    void (*einheit_wechseln)(void *ctx);                                    // Taste 7 auf Seite 5 und 6: °C ↔ °F
    void (*vorbruehen)(void *ctx, nanz_vorbr_t was, int32_t wert);          // Tasten 160–164; lage zeigt den Wert sofort
    nsh_anbindung_t shots;                                                   // Tasten 176–199 (ohne 189, 195), 216–226, 228–241
    void (*uhr_quelle)(void *ctx, bool manuell);                            // Tasten 204, 205; NULL = keine stellbare Uhr
    void (*uhr_aendern)(void *ctx, int feld, int delta);                    // Tasten 206–215
    void (*waage_schalten)(void *ctx);                                      // Taste 144; NULL = keine Funkwaage
    void (*beruehrt)(void *ctx);                                            // jemand bedient das Display, nicht im Bezug
} nanz_anbindung_t;

typedef enum { NANZ_BL_KAL = 0, NANZ_BL_WLAN, NANZ_BL_ZUSTAND, NANZ_BL_MUEHLE, NANZ_BL_ANZEIGEN, NANZ_BL_QRWLAN, NANZ_BL_SCHLUESSEL,
               NANZ_BL_INFO, NANZ_BL_WARTUNG, NANZ_BL_SPUELEN, NANZ_BL_SP_BILD, NANZ_BL_SP_ZAHL, NANZ_BL_VORBRUEHEN, NANZ_BL_UHR, NANZ_BL_UHR2, NANZ_BL_WAAGE,
               NANZ_BL_SHOTS,                    // erster der NSH_B_ANZAHL Blöcke von „Shots“ (n_shots.h)
               NANZ_BL_ENDE_SHOTS = NANZ_BL_SHOTS + NSH_B_ANZAHL - 1,
               NANZ_BL_ANZAHL, NANZ_BL_KEINER = 255 } nanz_block_t;
typedef enum { NANZ_A_ZU = 0, NANZ_A_TAG, NANZ_A_KOPIEREN, NANZ_A_KOPIERT } nanz_ansicht_t;   // Kalender
#define NANZ_MELDUNGEN 16

typedef struct {
    nanz_anbindung_t a;
    nanz_lage_t lage;
    int64_t lage_ms;                   // -1 = noch nie gefragt
    // RR_ANZEIGE aus nanz_empfang, abgearbeitet in nanz_takt
    rr_anzeige_t meldung[NANZ_MELDUNGEN];
    uint8_t m_kopf, m_n;
    // Seiten
    uint8_t seite;                     // zuletzt gemeldet, 0 = unbekannt
    uint8_t wunsch;                    // verlangte Seite, 0 = keine
    bool wunsch_raus;                  // Befehl ist gesendet, die Meldung fehlt noch
    int64_t wunsch_ms, wunsch_raus_ms;
    uint8_t selbst;                    // Seite, zu der der ESP ohne Taste schon einmal wechseln wollte (nur ein Versuch)
    bool sprache;                      // von Seite 34 auf die Sprachwahl (11): Kommt danach das Menü, führt der ESP zurück auf 34
    // Werte am Display
    uint16_t ist[NANZ_BL_ANZAHL][RR_ANZ_WORTE];
    bool bekannt[NANZ_BL_ANZAHL];
    bool fremd;                        // der Kern des Mainboards kennt RR_ANZ_SCHREIBEN nicht
    // Rahmen unterwegs
    bool unterwegs;
    uint8_t u_block, u_von, u_n, u_versuche;
    uint16_t u_wort[RR_ANZ_WORTE];
    int64_t u_erst_ms, u_ms;           // erster und letzter Versuch
    int64_t pause_bis;
    int64_t gesendet_ms;
    bool dicht;                        // zuletzt gingen Zeichen hinaus: NANZ_ABSTAND_ZEICHEN_MS genügt
    int64_t jetzt_ms;
    // Kalender
    uint8_t ansicht;                   // nanz_ansicht_t
    uint8_t tag, feld;                 // 0–6, 0–7
    nanz_woche_t basis, entwurf;       // gespeicherter Stand und Bearbeitung
    int64_t taste_ms, kopiert_ms, abgleich_ms;
    // Info, Tastensperre, WLAN einrichten (n_anzeige_info.c). Alles nur im RAM: Nach einem Neustart ist nichts gesperrt
    int64_t seit_ms;                   // die gemeldete Seite steht seit
    int64_t halten_ms;                 // letzter wiederholter Seitenbefehl
    bool gesperrt;
    uint8_t rest;                      // Passwort im Speicher des Displays: 0 nein, 1 vielleicht von vor dem Neustart, 2 von hier
    uint8_t tipps;                     // Tipps auf den Hinweis seit tipp_ms
    int64_t tipp_ms, sperr_ms;
    bool wechsel;                      // „WLAN ändern“ läuft
    bool wechsel_gesehen;              // das eigene WLAN war dabei schon offen
    int64_t wechsel_ms;                // seit
    bool erst_gezeigt;                 // Seite 27 beim ersten Start schon einmal verlangt
    bool koppelt;                      // Kopplung am Display geöffnet
    int64_t koppelt_ms;
    // Wartung und geführtes Rückspülen (n_anzeige_wartung.c)
    uint8_t frage;                     // Zeile 1–3 mit „Sicher?“, 0 = keine
    int64_t frage_ms;
    uint8_t sp;                        // nanz_spuelen_t
    uint8_t sp_n;                      // gezählte Durchgänge 0–10
    bool sp_zug;                       // die Pumpe lief beim letzten Blick
    int64_t sp_zug_ms, sp_ende_ms, sp_bewegt_ms, sp_wach_ms;
    nsh_t sh;                          // „Shots“ (n_shots.c)
    bool vorbr_lief;                   // Vorbrühen läuft seit vorbr_ab_ms
    int64_t vorbr_ab_ms;
} nanz_t;

// ------------------------------------------------------------------ Wartung (n_anzeige_wartung.c), nur für n_anzeige.c
// VOR: „Start“ ist getippt, das Vorbrühen geht aus. SIEB: fünf mit Reiniger sind fertig, „Weiter“ fehlt noch. Ohne Start (AUS) zeigt Seite 36
// die Taste, und am Hebel ist alles wie immer
typedef enum { NANZ_SP_AUS = 0, NANZ_SP_VOR, NANZ_SP_AN, NANZ_SP_SIEB, NANZ_SP_FERTIG } nanz_spuelen_t;
#define NANZ_DURCHGAENGE 5             // je 5 mit Reiniger und 5 klar
#define NANZ_SPUEL_S 10                // Pumpe und Pause je 10 s
#define NANZ_ZUG_MIN_MS 5000           // kürzer zählt nicht als Durchgang
#define NANZ_ZUG_MAX_MS 20000          // länger ist ein Shot (Ziel 25–30 s): Anleitung endet
#define NANZ_RUHE_MS 180000            // ohne Hebel endet die Anleitung
#define NANZ_WACH_MS 30000             // der Kern verlässt Seiten nach 60 s ohne Taste, deshalb Seite 36 erneut verlangen
void nanz_wuenschen(nanz_t *n, uint8_t seite);
void nanz_w_werte(const nanz_t *n, uint8_t block, uint16_t *w);
void nanz_w_taste(nanz_t *n, uint8_t seite, uint16_t code);
void nanz_w_seite(nanz_t *n, uint8_t seite);     // das Display meldet eine Seite
bool nanz_w_tafel(const nanz_t *n, uint16_t *w);   // Seite 3: Countdown oder Anweisung über dem Glas, falsch = der Bezug wie immer
void nanz_w_ende(nanz_t *n);
void nanz_w_takt(nanz_t *n);

void nanz_init(nanz_t *n, const nanz_anbindung_t *a);
void nanz_empfang(nanz_t *n, uint8_t typ, const uint8_t *nutz, size_t len, int64_t ms);   // RR_ANZEIGE und RR_ANTWORT, sonst nichts
void nanz_takt(nanz_t *n, int64_t ms);
bool nanz_zeit_gleich(const nanz_zeit_t *a, const nanz_zeit_t *b);

// ------------------------------------------------------------------ Anbindung an Kern und Leitung (n_anzeige_kern.c)
struct n_kern;
struct n_regel;
typedef struct nanz_kern nanz_kern_t;
// Einmal nach n_regel_init, unter der Kern-Sperre. Meldet sich bei n_regel_zusatz an. NULL = kein Speicher
nanz_kern_t *nanz_kern_neu(struct n_kern *k, struct n_regel *r);
// Alle ≤ 10 ms direkt nach n_regel_schritt, unter der Kern-Sperre, mit derselben Zeit. Ohne eigene Software auf der Originalplatine
// tut er nichts. NULL ist erlaubt
void nanz_kern_takt(nanz_kern_t *a, int64_t ms);
// Hinweis „Update verfügbar“ auf Seite 26: Das Abbild im ESP ist neuer als die Software des Mainboards
void nanz_kern_update(nanz_kern_t *a, bool neuer);
// Mühle (main/muehle.c): Stand wie NANZ_K_MUEHLE und Umschalten. Beide laufen unter der Kern-Sperre und dürfen nie warten
void nanz_kern_muehle(nanz_kern_t *a, void *ctx, uint8_t (*stand)(void *ctx), void (*schalten)(void *ctx));
// Funkwaage (main/waage_ws.c): ein- oder ausschalten, ebenso unter der Kern-Sperre und ohne zu warten
void nanz_kern_waage(nanz_kern_t *a, void *ctx, void (*schalten)(void *ctx, bool an));
void nanz_kern_frei(nanz_kern_t *a);   // nur für Tests: r und k dürfen danach nicht weiterlaufen

#ifdef __cplusplus
}
#endif
