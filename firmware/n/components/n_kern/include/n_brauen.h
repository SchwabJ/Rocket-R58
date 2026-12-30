// Geführter Kaffee nach Brew Ratio: Die Maschine nennt immer genau den nächsten Schritt, bedient wird nur sie. Hier steckt der Ablauf und
// was von einem Gewicht auf der zweiten Waage zu halten ist, ohne Kern, Netz und Anzeige. Anzeige: n_shots.c (nsh_brauen), Waage: main/waage_zwei.c.
//
//   Start → Waage geht an → leeren Siebträger auflegen → mahlen → wieder auflegen, die Dosis gilt → abnehmen → Hebel hoch
//
// Solange er steht, bleibt das Gewicht groß da und eine Korrektur gilt sofort; wieder aufgelegt ist es wieder da. Gefüllt aufgestellt wird gleich gewogen. Ohne Waage gilt die Menge des Rezepts. Zwischen Start und Hebel tippt niemand etwas.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "n_waage_stand.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NBR_SIEBE 6
#define NBR_NAME 65                   // 16 Zeichen in UTF-8, wie der Name eines Rezepts
typedef struct {
    uint8_t id;                       // 1–255, bleibt beim Umbenennen. Darauf zeigt das Rezept
    char name[NBR_NAME];
    int32_t leer_cg;
} nbr_sieb_t;
typedef struct {
    uint8_t n;
    nbr_sieb_t s[NBR_SIEBE];
} nbr_siebe_t;

bool nbr_name_ok(const char *name);                                          // 1 bis 16 Zeichen, nichts Unsichtbares
int nbr_sieb(const nbr_siebe_t *l, uint8_t id);                              // Platz in der Liste, −1 = gibt es nicht
uint8_t nbr_sieb_setzen(nbr_siebe_t *l, uint8_t id, const char *name, int32_t leer_cg);   // id 0 = neu; Rückgabe: seine id, 0 = kein Platz
bool nbr_sieb_loeschen(nbr_siebe_t *l, uint8_t id);
bool nbr_leer_merken(nbr_siebe_t *l, uint8_t wunsch, int32_t cg, const char *name);   // Seite „Dosis“: gewogen, ohne ihn zu benennen. false = kein Platz
bool nbr_siebe_ok(const nbr_siebe_t *l);                                     // aus dem Flash gelesen: Kann das stimmen?

typedef enum { NBR_D_UNBEKANNT = 0, NBR_D_LEER, NBR_D_VOLL, NBR_D_OFFEN } nbr_art_t;   // OFFEN: gefüllt passen mehrere, i ist der beste
typedef struct {
    uint8_t art;
    int8_t i;                         // Platz in der Liste, −1 = keiner
} nbr_deutung_t;
bool nbr_passt(int32_t netto_cg, uint16_t soll_dg);                          // so viel Kaffee kann das sein
// Welcher Siebträger ist das, und ist er leer? wunsch: der des Rezepts, 0 = keiner
nbr_deutung_t nbr_deuten(const nbr_siebe_t *l, uint8_t wunsch, int32_t cg, uint16_t soll_dg);
int32_t nbr_leer(const nbr_siebe_t *l, uint8_t wunsch, int32_t cg, uint16_t soll_dg);   // sein Leergewicht für die Seite „Dosis“, 0 = keins

typedef enum { NBR_AUS = 0, NBR_WAAGE, NBR_LEER, NBR_MAHLEN, NBR_WIEGEN, NBR_HEBEL, NBR_FEHLT } nbr_stand_t;
enum { NBR_T_AN = 1, NBR_T_DOSIS = 2, NBR_T_AUS = 4, NBR_T_MUEHLE = 8, NBR_T_MERKEN = 16 };
// zu tun: Waage an, dosis_cg übernehmen, Waage aus, Mühle an, leer_cg als neuen Siebträger merken
#define NBR_FEHLT_MS 15000            // so lange darf die Waage weg sein
#define NBR_ENDE_MS 600000            // ohne Fortschritt ist Schluss

typedef struct {
    int64_t ms;
    nwz_stand_t w;                    // lage, wert, ruhig, brutto_cg
    const nbr_siebe_t *siebe;
    uint8_t wunsch;                   // Siebträger des Rezepts, 0 = keiner
    uint16_t soll_dg;                 // Kaffee laut Rezept
    bool hebel;                       // oben, oder der Bezug läuft
    bool bereit;                      // die Maschine ist an und die Hauptplatine da
} nbr_ein_t;

typedef struct {
    uint8_t stand;                    // nbr_stand_t
    int8_t zu;                        // im Stand WIEGEN: −1 zu wenig, 1 zu viel, 0 passt (dann ist gewogen wahr) oder ist noch unruhig
    int8_t sieb;                      // erkannter Siebträger, −1 = unbekannt
    bool gewogen;                     // dosis_cg ist gewogen
    bool hand;                        // dosis_cg ist mit − und + eingestellt
    int32_t netto_cg, dosis_cg;
    // intern
    int32_t null_cg, leer_cg;
    int8_t vielleicht;                // gefüllt aufgestellt, aber mehrere passen
    bool fest;                        // „Weiter“ getippt: Die Waage ändert nichts mehr
    bool ab;                          // seit dem leeren Siebträger abgenommen
    int64_t schritt_ms, da_ms, an_ms;
} nbr_t;

void nbr_start(nbr_t *b, int64_t ms);
int nbr_takt(nbr_t *b, const nbr_ein_t *e);                                  // Rückgabe: NBR_T_*
bool nbr_frei(const nbr_t *b);                                               // noch nichts gewogen: Es gibt „Weiter“ sowie − und +
void nbr_weiter(nbr_t *b, int64_t ms);                                       // ohne zu wiegen zum Hebel, es gilt die eingestellte Menge oder die des Rezepts
int nbr_hand(nbr_t *b, uint16_t soll_dg, int schritt, int64_t ms);           // Kaffee um 0,1 g ändern. Rückgabe wie nbr_takt, 0 = geht nicht
// Soll die Mühle laufen? Auch beim Nachmahlen und, wenn die Waage fehlt. nachlauf_ms: Regel muehle.nachlauf_s, 0 = beim Abnehmen sofort aus
bool nbr_mahlt(const nbr_t *b, bool bisher, int64_t ms, int32_t nachlauf_ms);
int nbr_ende(nbr_t *b);                                                      // abgebrochen; Rückgabe wie nbr_takt

#ifdef __cplusplus
}
#endif
