// „Shots“ am großen Display der Originalplatine: Rezepte und Verlauf (Seite 26), „Rezept“ (31), „Shot“ (33) und das gemeinsame
// Shot-Ziel (Seiten 2, 3, 4, 99). Plattformneutral wie n_anzeige.c, das diesen Teil ruft; Daten und Taten über die Rückrufe.
// Texte setzt der ESP Zeichen für Zeichen in der Schrift der Oberfläche: Das Element „Basisgrafik“ (Typ 0x21) zeichnet je Paket
// (x, y, Icon) ein Zeichen aus 23_glyphen.BIN, Maße in n_glyphen.h, transparent. Ein Paket aus Nullen ist unsichtbar.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_brauen.h"
#include "n_waage_stand.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NSH_ZEILEN 5
#define NSH_NAME_MAX 65                 // 16 Zeichen in UTF-8

// ------------------------------------------------------------------ VPs
#define NSH_VP_LISTE 0x3A00             // Seite 26: Befehl, Anzahl, dann Pakete zu drei Worten
#define NSH_VP_REZEPT 0x3B40            // Seite 31
#define NSH_VP_SHOT 0x3C40              // Seite 33
#define NSH_VP_SCHALTER 0x3954          // Strich unter Rezepte (1) oder Verlauf (2), Pfeile (1 zurück, 2 weiter, 3 beide)
#define NSH_VP_STERNE 0x39B0            // Bewertung auf Seite 33: je Stern 1 voll, 2 leer
#define NSH_VP_ZIEL 0x39F0              // Shot-Ziel: von − 25, bis − 30 (0 = 25–30, wie ohne ESP)
#define NSH_VP_LEISTE 0x3D00            // Leiste mit „Shots“, kopiert von Seite NSH_LEISTE_SEITE; alles Null = eingebaute Leiste
#define NSH_WORTE_LEISTE 31             // eine Kopie; beim Rückspülen vier über die ganze Seite (nanz_w_tafel)
#define NSH_VP_KNOEPFE 0x3D60           // Seite 31: Tasten mit ihrem Zustand, kopiert von NSH_KNOPF_SEITE; alles Null = Tasten des Seitenbilds
#define NSH_VP_NEU 0x3D80               // Seite 26: deckt „Neues Rezept“ zu, wo es das nicht gibt; alles Null = Taste des Seitenbilds
#define NSH_WORTE_NEU 10
#define NSH_WORTE_KNOEPFE 24            // Befehl, Anzahl, drei Pakete zu sieben Worten, Ende
// Bezug mit Waage auf Seite 3: Kopien (leeres Glas, Füllung, „Automatik“, − und +), darüber Zeit, Gewicht und Ziel. Alles Null = der
// Bezug wie ohne Waage. Seite 58 „Ende des Bezugs“: die beiden Ziele, dahinter die Wahl (1 aus, 2 Gewicht, 3 Zeit, 4 was zuerst eintritt)
#define NSH_VP_WAAGE 0x3E00
#define NSH_WORTE_WAAGE 31              // Befehl, Anzahl, vier Pakete zu sieben Worten, Ende
#define NSH_VP_WAAGE_TEXT 0x3E40
#define NSH_BL_WAAGE 4
#define NSH_VP_ENDE_WORT 0x3EC0         // Seite 58: Name der oberen Zeile, „Gewicht“ oder „Brew Ratio“
#define NSH_WORTE_ENDE_WORT 32          // Befehl, Anzahl, zehn Zeichen
// „Dosis“ (59) benutzt die Pakete von „Shot“ (33) mit, solange sie oder „Rezept“ steht: Beide sind nie zugleich zu sehen
#define NSH_VP_GERAET 0x3DA0            // Seite 55: deckt „Waage unter der Tasse“ zu, wenn sie einen eigenen Namen hat; alles Null = Text des Seitenbilds
#define NSH_VP_GERAET_TEXT 0x3DB0       // darauf der Name
#define NSH_BL_GERAET 2                 // 16 Zeichen oder die ersten samt „...“
#define NSH_VP_DOSIS_KNOPF 0x3D90       // deckt „Übernehmen“ zu, solange nichts zu übernehmen ist; alles Null = Taste des Seitenbilds
#define NSH_WORTE_DOSIS_KNOPF 10
#define NSH_VP_ENDE 0x3F00
#define NSH_WORTE_ENDE 30               // Befehl, Anzahl, neun Zeichen, Wahl
#define NSH_VP_WERTE 0x3F20             // Seite 99: Name und Werte des gewählten Rezepts
#define NSH_BL_WERTE 7
#define NSH_WERTE_AB {0, 6, 12, 15, 18, 23, 29, 33}   // erstes Zeichen je Zeile, dann „Ende“ und der Name
#define NSH_WERTE_ENDE 33
#define NSH_WERTE_NAME 45
#define NSH_FW_BEZUG_TASTEN 0x0110      // Hauptplatine 1.16: Tasten ab 216 kommen auch im Bezug beim ESP an
// Geführter Kaffee nach Brew Ratio (n_brauen.h): liegt als Kopie der ganzen Seite über „Shots“, denn deren Pfeil führt schon zur Hauptseite.
// Bild und Taste in den Worten 0x3130 (n_anzeige.h › NANZ_VP_SP_BILD), die Ziffern des Gewichts in eigenen, die Texte in denen der Liste
#define NSH_VP_BRAU_ZAHL 0x3150
#define NSH_WORTE_BRAU 31               // Befehl, Anzahl, vier Pakete zu sieben Worten, Ende
#define NSH_BL_BRAU 9                   // so viele Pakete der Liste: Der Rest bleibt, wie er ist, die Anzahl im Kopf schließt ihn aus
#define NSH_T_START 242                 // Hauptseite unten rechts. Steht „Start“ nicht da, liegt dort die rechte Hälfte von „Ein/Aus“
#define NSH_BL_LISTE 10                 // Blöcke zu zehn Paketen; der erste trägt dazu Befehl und Anzahl
#define NSH_BL_REZEPT 8
#define NSH_BL_SHOT 6
#define NSH_G_WORTE(bloecke) (2 + 30 * (bloecke))
#define NSH_G_VP(vp, i) ((vp) + ((i) ? 2 + 30 * (i) : 0))
#define NSH_G_BEFEHL 0x1707             // Icons aus Datei 23 setzen, transparent: Sie decken nichts zu
#define NSH_G_KOPIE 0x0006              // Ausschnitt eines Seitenbilds, deckend
#define NSH_WORTE_ZIEL 6

typedef enum { NSH_B_LISTE = 0, NSH_B_REZEPT = NSH_B_LISTE + NSH_BL_LISTE, NSH_B_SHOT = NSH_B_REZEPT + NSH_BL_REZEPT,
               NSH_B_SCHALTER = NSH_B_SHOT + NSH_BL_SHOT, NSH_B_STERNE, NSH_B_ZIEL, NSH_B_LEISTE, NSH_B_KNOEPFE, NSH_B_NEU,
               NSH_B_DOSIS_KNOPF, NSH_B_ENDE_WORT,
               NSH_B_GERAET, NSH_B_GERAET_TEXT, NSH_B_WAAGE = NSH_B_GERAET_TEXT + NSH_BL_GERAET,
               NSH_B_WAAGE_TEXT, NSH_B_ENDE = NSH_B_WAAGE_TEXT + NSH_BL_WAAGE,
               NSH_B_WERTE, NSH_B_BRAU_ZAHL = NSH_B_WERTE + NSH_BL_WERTE, NSH_B_ANZAHL } nsh_block_t;

// ------------------------------------------------------------------ Seiten und Tasten
#define NSH_S_LISTE 26
#define NSH_S_REZEPT 31
#define NSH_S_SHOT 33
#define NSH_S_BEZUG 3
#define NSH_S_ZIEL 99
#define NSH_S_ENDE 58
#define NSH_S_DOSIS 59                  // vom Rezept aus (Zeile „Menge“), das Display wechselt selbst
#define NSH_T_LOESCHEN 160              // Seite 31: fragt nach, der zweite Tipp löscht
#define NSH_T_REZEPTE 176
#define NSH_T_VERLAUF 177
#define NSH_T_MENUE_REZEPTE 178         // Menüzeile „Rezepte“: immer die Übersicht der Rezepte
#define NSH_T_NEU 179                   // Seite 26: „Neues Rezept“
#define NSH_T_LEISTE 180                // Hauptseite
#define NSH_T_MENUE 181                 // Menüzeile „Shots“: immer der Verlauf
#define NSH_T_ZEILE 182                 // 182–186
#define NSH_T_ZURUECK_BLATT 187
#define NSH_T_WEITER_BLATT 188
#define NSH_T_STERN 190                 // 190–194
#define NSH_T_SPEICHERN 196             // Seite 33
#define NSH_T_TASTE_AN 197              // Seite 32: Taste „Shots“
#define NSH_T_EMPFEHLUNG 200            // Seite 29: Mahlempfehlung nach dem Bezug
#define NSH_T_VERWENDEN 198
#define NSH_T_STANDARD 199
// Was der Satz wo zeigt: X(Name, erste VP, Worte, "Seiten"). firmware/dwin/dwin_pruef.py liest das wie NANZ_FELDER
#define NSH_FELDER(X)                                                                                                        \
    X(SH_LEISTE,  0x3D00, 31, "2")                                                                                           \
    X(SH_UHR,     0x3D20, 38, "57")               /* Uhrzeit und Datum (n_anzeige.h › NANZ_VP_UHR) */                       \
    X(SH_UHR_WAHL, 0x3D46, 2, "57")                                                                                          \
    X(SH_LISTE,   0x3A00, 302, "26")                                                                                         \
    X(SH_SCHALTER, 0x3954, 2, "26")                                                                                          \
    X(SH_NEU,     0x3D80, 10, "26")                                                                                          \
    X(SH_KNOEPFE, 0x3D60, 24, "31")                                                                                          \
    X(SH_REZEPT,  0x3B40, 242, "31")                                                                                         \
    X(SH_SHOT,    0x3C40, 182, "33, 59")                                                                                       \
    X(SH_WAAGE,   0x3E00, 31, "3")                /* Bezug mit Waage */                                                      \
    X(SP_BILD,    0x3130, 31, "26, 36")           /* Rückspülen und geführter Kaffee: Anweisung und Taste */                 \
    X(SH_BRAU_ZAHL, 0x3150, 31, "26")                                                                                         \
    X(SH_WAAGE_TEXT, 0x3E40, 122, "3")                                                                                       \
    X(SH_DOSIS_KNOPF, 0x3D90, 10, "59")                                                                                      \
    X(SH_GERAET,  0x3DA0, 10, "55")                                                                                          \
    X(SH_GERAET_TEXT, 0x3DB0, 62, "55")                                                                                      \
    X(SH_ENDE_WORT, 0x3EC0, 32, "58")                                                                                        \
    X(SH_ENDE,    0x3F00, 29, "58")                                                                                          \
    X(SH_ENDE_WAHL, 0x3F1D, 1, "58")                                                                                         \
    X(SH_WERTE,   0x3F20, 212, "99")              /* „Rezept“: Werte, Ende und Name */                                             \
    X(SH_STERNE,  0x39B0,  5, "33")                                                                                          \
    X(SH_ZIEL,    0x39F0,  2, "3")                /* Linien und Marken */                                                    \
    X(SH_ZIFFERN, 0x39F2,  4, "3, 4")             /* die Zahlen, Ziffer für Ziffer */

// Seite 99 „Rezept“, von oben nach unten. Tasten 228–241: je Zeile − und +
typedef enum { NSH_W_DOSIS = 0, NSH_W_AUSBEUTE, NSH_W_VON, NSH_W_BIS, NSH_W_KAFFEE, NSH_W_VORBR, NSH_W_PAUSE, NSH_W_ANZAHL } nsh_wert_t;
#define NSH_T_WERT 228

#define NSH_T_AUTOMATIK 216             // Seite 3, nur für diesen Bezug: von selbst enden oder nicht
#define NSH_T_GRAMM 217                 // 217 −, 218 + (Zielgewicht)
#define NSH_T_ENDE 219                  // Seite 58: 219 aus, 220 Gewicht, 221 Zeit, 222 was zuerst eintritt
#define NSH_T_VERHAELTNIS 161           // Seite 58: Brew Ratio
// Seite 59. − und + sind 228 und 229 wie „Dosis“ auf 99, gelten hier aber nur für den nächsten Kaffee
#define NSH_T_NEHMEN 162                // gewogene Dosis übernehmen
#define NSH_T_LEER 163                  // der leere Siebträger steht auf der Waage
#define NSH_T_WAAGE_AN 164              // Tipp auf das Gewicht: Waage wieder einschalten
#define NSH_T_ENDE_ZIEL 223             // 223 Gewicht −, 224 +, 225 Zeit −, 226 +

#define NSH_NOCHMAL_MS 500              // nach einem Lesefehler
#define NSH_NEU_S 600                   // so lange gilt ein Shot als neu: „Shots“ öffnet den Verlauf

typedef enum { NSH_TEXT = 0, NSH_GOLD, NSH_GRAU } nsh_stil_t;    // Reihenfolge wie STILE in firmware/dwin/glyphen.py

#define NSH_OHNE_REZEPT UINT32_MAX      // Zeile „Ohne Rezept“: steht oben, solange keins aktiv ist
typedef struct {                        // eine Zeile der Liste
    uint32_t id;                        // Rezept-ID bzw. Bezug-Nummer
    char name[NSH_NAME_MAX];            // nur Rezepte
    bool aktiv, standard;
    bool uhr;                           // Shot: Zeitpunkt bekannt
    uint8_t tag, monat, stunde, minute;
    uint16_t dauer_s;
    uint8_t sterne;                     // 0–5
    uint16_t dg;                        // in der Tasse in 0,1 g, 0 = nicht gewogen
} nsh_zeile_t;

typedef struct {
    uint32_t id;                        // 0 = ohne Rezept: was allgemein eingestellt ist
    char name[NSH_NAME_MAX];
    uint8_t kaffee;                     // °C, 0 = nicht gesetzt
    uint8_t vorbr;                      // 0 nicht gesetzt, 1 aus, 2 an
    uint16_t vorbr_ms, pause_ms;
    uint8_t von, bis;                   // 0 = nicht gesetzt
    uint16_t dosis, ausbeute;           // 0,1 g
    uint8_t ende_art;                   // womit der Bezug endet, wie nsh_waage_t.art
    bool aktiv, standard;
} nsh_rezept_t;

typedef struct {
    bool uhr;
    uint8_t tag, monat, stunde, minute;
    uint16_t dauer_s;
    uint8_t kaffee;                     // Soll beim Bezug, 0 = unbekannt
    uint8_t sterne;
    uint16_t dg, dosis_dg;              // in der Tasse und Kaffeemehl in 0,1 g, 0 = nicht gewogen bzw. unbekannt
    uint8_t hinweis;                    // was beim nächsten zu ändern ist (nwg_hinweis_t): 0 nichts, 1 feiner, 2 gröber, 3 mehr, 4 weniger Kaffeemehl
    char gespeichert[NSH_NAME_MAX];     // Name des Rezepts aus diesem Shot, "" = noch nicht
} nsh_shot_t;

typedef enum { NSH_A_KEINS = 0, NSH_A_LAEUFT, NSH_A_WARTET, NSH_A_OK, NSH_A_FEHLER } nsh_anw_t;

typedef struct {                        // Waage und Ende des Bezugs
    bool bezug;                         // er läuft
    bool da;                            // verbunden, vielleicht noch aus: Der nächste Bezug zeigt die Fassung mit Waage
    bool bereit;                        // die Waage meldet sich, und ihr Nullwert gilt noch oder kommt noch
    bool weg;                           // in diesem Bezug kommt kein Gewicht mehr
    bool misst;                         // netto_dg gilt
    bool hand;                          // dieser Bezug endet von Hand
    bool tasten;                        // „Automatik“ und − + kommen im Bezug an
    uint8_t art;                        // wie dieser Bezug endet: 0 aus, 1 Gewicht, 2 Zeit, 3 was zuerst eintritt (nwg_art_t)
    uint8_t hinweis;                    // zum beendeten Bezug, wie nsh_shot_t.hinweis
    uint16_t zeit_s, netto_dg, ziel_dg, dosis_dg;   // 0 = kein Ziel, Kaffeemehl unbekannt
    uint8_t ende_art;                   // Seite 58, allgemein eingestellt: wie art
    uint16_t ende_dg, ende_s;           // 0 = kein Zielgewicht
    uint16_t ende_dosis_dg;             // Kaffeemehl dazu, für das Verhältnis (ende_art 4)
} nsh_waage_t;

typedef struct {                        // Seite „Dosis“: Kaffeemehl auf der zweiten Waage und was daraus folgt
    uint8_t lage;                       // nwz_lage_t
    bool aktiv;                         // das gezeigte Rezept ist das aktive: Nur ihm gilt eine gewogene Dosis
    bool wert, ruhig;                   // wie nwz_stand_t
    bool passt;                         // netto_dg liegt nahe genug an der Dosis des Rezepts
    bool gewogen;                       // dosis_dg ist gewogen, sonst die des Rezepts
    bool steht;                         // genau das liegt gerade auf der Waage: schon übernommen
    uint16_t netto_dg, brutto_dg, leer_dg;   // leer_dg 0 = Siebträger nicht gewogen
    uint16_t dosis_dg, ziel_dg;         // was für den nächsten Kaffee gilt, 0 = nichts
} nsh_dosis_t;

enum { NSH_AKKU_SIEB = 1, NSH_AKKU_TASSE };
typedef struct {                        // Geführter Kaffee nach Brew Ratio
    uint8_t stand;                      // nbr_stand_t, NBR_AUS = läuft nicht
    int8_t zu;                          // zu wenig (−1) oder zu viel (1) Kaffee
    bool gewogen;                       // dosis_dg liegt fest
    bool passt;                         // netto_dg liegt nahe genug an soll_dg
    bool start;                         // die Taste auf der Hauptseite steht da
    bool frei;                          // „Weiter“ sowie − und + stehen da
    bool hand;                          // dosis_dg ist mit − und + eingestellt
    uint8_t akku;                       // der Akku dieser Waage ist fast leer: NSH_AKKU_*, 0 = keiner
    uint16_t soll_dg, raus_dg;          // laut Rezept: Kaffee und in der Tasse
    uint16_t netto_dg, dosis_dg, ziel_dg;   // auf der Waage; festgelegt und was daraus in der Tasse wird
    char name[NSH_NAME_MAX];            // erkannter Siebträger, "" = unbekannt
} nsh_brauen_t;

typedef struct {                        // Seite 99: das gewählte Rezept, ohne Wahl das aktive, sonst allgemein
    uint16_t w[NSH_W_ANZAHL];           // 0,1 g, 0,1 g, s, s, °C, ms, ms; 0 = nicht gesetzt, bei Vorbrühen aus
    uint8_t ende_art;                   // wie nsh_waage_t.art
    char name[NSH_NAME_MAX];            // "" = kein Rezept aktiv
    bool weg;                           // das gewählte Rezept gibt es nicht mehr
} nsh_stellen_t;

typedef struct {                        // Teil der Lage, billig zu lesen (kein Flash)
    bool da;                    // Rezepte und Logbuch gibt es
    bool echt;                  // von einem Kern gefüllt: dann gehen auch die Nullen hinaus
    uint32_t stand;                     // ändert sich mit jeder Änderung an Rezepten oder Logbuch
    uint32_t shot_nr;                   // neuester Shot, 0 = keiner
    int32_t shot_alter_s;               // −1 = unbekannt
    uint32_t anw_id;                    // Rezept, das gerade bzw. zuletzt angewendet wurde
    uint8_t anw;                        // nsh_anw_t
    uint8_t ziel_von, ziel_bis;         // gemeinsames Shot-Ziel in s, 0 = unbekannt
    uint8_t sprache;                    // 0 it, 1 en, 2 de, 3 fr, 4 sv
    bool fahrenheit;
    bool taste;                         // Taste „Shots“ an
    bool voll;                          // alle Plätze für Rezepte sind belegt
    bool gesenkt;                       // Kessel abgesenkt: neben „Ein/Aus“ steht „Aufwärmen“
    nsh_waage_t waage;
    nsh_stellen_t stellen;
    nsh_dosis_t dosis;
    nsh_brauen_t brauen;
    char waage_name[NSH_NAME_MAX];      // selbst vergebener Name der Waage unter der Tasse (Seite 55), "" = keiner
} nsh_lage_t;

typedef struct {                        // NULL = dieser Teil fehlt
    void *ctx;
    int (*liste)(void *ctx, bool verlauf, int ab, nsh_zeile_t out[NSH_ZEILEN]);   // Rückgabe: Anzahl insgesamt
    bool (*rezept)(void *ctx, uint32_t id, nsh_rezept_t *r);   // id 0 = das aktive, sonst was ohne Rezept gilt
    bool (*shot)(void *ctx, uint32_t nr, nsh_shot_t *s);
    bool (*verwenden)(void *ctx, uint32_t id);
    bool (*standard)(void *ctx, uint32_t id);
    bool (*bewerten)(void *ctx, uint32_t nr, int sterne);
    int (*speichern)(void *ctx, uint32_t nr);            // 201 neu, 200 schon da, 409 voll, sonst Fehler
    void (*wert)(void *ctx, nsh_wert_t was, int richtung);   // − / + auf „Rezept“ (99)
    void (*von_hand)(void *ctx);                         // „Automatik“ für diesen Bezug umschalten
    void (*gramm)(void *ctx, int richtung);              // Zielgewicht dieses Bezugs
    void (*ende_art)(void *ctx, int art);                // Seite 58: 0–3 wie nsh_waage_t.art
    void (*ende_ziel)(void *ctx, bool zeit, int richtung);
    int (*neu)(void *ctx, const char *wort, uint32_t *id);   // „wort N“ anlegen mit dem, was gerade gilt. 201 neu, 200 das unberührte vorige, 409 voll
    bool (*loeschen)(void *ctx, uint32_t id);
    void (*dosis)(void *ctx, int richtung);              // Seite 59: − / + für den nächsten Kaffee
    void (*dosis_nehmen)(void *ctx);
    uint8_t (*dosis_leer)(void *ctx);                    // nwz_grund_t
    void (*dosis_an)(void *ctx);                         // zweite Waage einschalten
} nsh_anbindung_t;

typedef struct {                        // Zustand, liegt in nanz_t
    bool verlauf;
    uint8_t blatt;                      // Seite der Liste, ab 0
    bool gewaehlt;                      // im Menü „Shots“ oder „Rezepte“ getippt: gilt, bis das Menü verlassen ist
    uint32_t rezept, shot;              // gewählter Eintrag; rezept gilt auf 31, 99 und 58, 0 = das aktive bzw. allgemein
    uint32_t gezeigt;                   // Rezept, das auf 31 wirklich steht, 0 = ohne Rezept
    uint32_t zeile[NSH_ZEILEN];         // IDs der gezeigten Zeilen, 0 = leer
    uint32_t gesehen;                   // neuester Shot, den der Verlauf schon gezeigt hat
    uint8_t meldung;                    // nach einer Taste, siehe n_shots.c
    int64_t frage_ms;                   // auf „Löschen“ steht „Wirklich?“ seit, 0 = nein
    // fertig gerechnete Worte (Flash wird nur beim Neuaufbau gelesen)
    int64_t fehler_ms;                  // Liste nicht gelesen seit, 0 = gut
    bool gueltig;
    nsh_lage_t stand;                   // womit gerechnet wurde
    uint16_t liste[NSH_G_WORTE(NSH_BL_LISTE)];
    uint16_t rezept_g[NSH_G_WORTE(NSH_BL_REZEPT)];
    uint16_t shot_g[NSH_G_WORTE(NSH_BL_SHOT)];
    uint16_t schalter[2], sterne[5], knoepfe[NSH_WORTE_KNOEPFE], neu[NSH_WORTE_NEU];
    bool dosis_an;                      // in shot_g stehen die Zeichen von „Dosis“
    uint8_t d_grund, d_sprache;         // warum der leere Siebträger nicht gewogen ist (nwz_grund_t), bis d_ms
    int64_t d_ms;
    nsh_dosis_t dosis;                  // womit gerechnet wurde
    uint16_t dosis_knopf[NSH_WORTE_DOSIS_KNOPF], ende_wort[NSH_WORTE_ENDE_WORT];
    // Bezug mit Waage: ändert sich im Bezug laufend, braucht aber kein Flash
    bool lief;                          // seit Seite 3 steht, läuft oder lief ein Bezug
    bool mit;                           // Fassung mit Waage, steht ab dem Hebel fest
    bool w_gueltig;
    uint8_t w_sprache, w_von, w_bis;
    nsh_waage_t waage;                  // womit gerechnet wurde
    uint16_t w_kopie[NSH_WORTE_WAAGE], w_text[NSH_G_WORTE(NSH_BL_WAAGE)], ende[NSH_WORTE_ENDE];
    bool st_gueltig, st_fahrenheit;     // Seite 99
    bool st_neu;                        // seitdem hat 31 noch nicht neu gerechnet
    uint8_t st_sprache;
    nsh_stellen_t stellen;
    uint16_t werte[NSH_G_WORTE(NSH_BL_WERTE)];
    // Geführter Kaffee: steht auf 26, bis die Seite wechselt, auch wenn er schon zu Ende ist
    char g_name[NSH_NAME_MAX];          // Seite 55: womit gerechnet wurde
    uint16_t g_deck[NSH_WORTE_NEU], g_text[NSH_G_WORTE(NSH_BL_GERAET)];
    bool br_an;
    uint8_t br_sprache;
    nsh_brauen_t br;                    // womit gerechnet wurde
    uint16_t br_bild[NSH_WORTE_BRAU], br_zahl[NSH_WORTE_BRAU], br_text[NSH_G_WORTE(NSH_BL_BRAU)];
} nsh_t;

struct nsh_umgebung {                   // was n_shots von n_anzeige.c braucht
    const nsh_anbindung_t *a;
    const nsh_lage_t *l;
    int64_t jetzt_ms;
    uint8_t seite;
};

// Taste verarbeiten. Rückgabe: verlangte Seite, 0 = keine. wahr in *erledigt, wenn der Code zu „Shots“ gehört
uint8_t nsh_taste(nsh_t *s, const struct nsh_umgebung *u, uint16_t code, bool *erledigt);
// Vor dem Schreiben: Inhalte neu rechnen, falls sich etwas geändert hat
void nsh_takt(nsh_t *s, const struct nsh_umgebung *u);
// Soll-Worte eines Blocks
// Seite 57 „Uhrzeit“: Stunde, Minute, Tag, Monat, Jahr als Ziffern in w (38 Worte); von Hand weiß und mittig zwischen − und +,
// sonst grau und rechtsbündig. Ohne Uhrzeit ein Strich je Zeile
void nsh_uhr(uint16_t *w, bool manuell, bool gueltig, const uint16_t feld[5]);
// Für die Anleitung zum Rückspülen: einen Ausschnitt an die Reihe w hängen, eine Zahl mit „s“ in großen Ziffern mittig setzen
void nsh_kopie(uint16_t *w, int seite, int x0, int y0, int x1, int y1, int nach_y);
void nsh_kopie_nach(uint16_t *w, int seite, int x0, int y0, int x1, int y1, int nach_x, int nach_y);
void nsh_brauen(nsh_t *s, const nsh_lage_t *l, bool an);   // geführter Kaffee auf 26: an, neu rechnen oder weg
void nsh_werte(const nsh_t *s, const nsh_lage_t *l, nsh_block_t b, uint16_t *w);

#ifdef __cplusplus
}
#endif
