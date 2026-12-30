// Bezug nach Gewicht und Zeit beenden: Null, Durchfluss, Vorhersage, Lernen. Ohne Hardware, ohne Heap, ohne JSON.
// Gewicht in 0,01 g (cg), Zeiten in ms, „jetzt“ läuft immer gleichmäßig weiter (nicht die Wanduhr).
//
// Grundsatz: Dieser Teil kann einen Bezug nur beenden, nie starten oder verlängern. Fehlt die Waage oder ihr Funk, beendet das nie
// einen Bezug: Dann gilt nur noch die Zeit, falls sie gewählt ist, sonst der Hebel. Die Höchstdauer überwacht weiter die Hauptplatine.
//
// Lagen:
//   Lücke bis 1,6 s      mit dem letzten Durchfluss weitergerechnet
//   Lücke darüber        kein Stopp nach Gewicht, bis wieder Werte kommen. Der Nullwert gilt dann noch
//   Nullwert verloren    Waage aus und wieder an, neu gestartet oder tariert: Das Gewicht zählt für diesen Bezug nicht mehr. Ausnahme: Es
//                        kann noch kein Kaffee in der Tasse sein (kein Tropfen, höchstens NWG_WARTE_MS nach dem Hebel), dann neu auf null
//   Tasse später gestellt   Sprung vor dem ersten Tropfen, oder ab 30 g, solange höchstens 5 g gelaufen sind: neu auf null
//   Tasse weg            Gewicht fällt um mehr als 5 g: Automatik für diesen Bezug aus
//   Stoß                 schneller als 15 g/s: Werte verwerfen, bis es ruhig ist
//   Hebel beim Start des ESP schon oben   dieser Bezug bleibt von Hand, auch nach Zeit
//   Stopp abgelehnt      nicht wiederholen
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NWG_WARTE_MS 6000            // so spät nach dem Hebel darf der Nullwert noch entstehen: vorher ist kein Kaffee in der Tasse
#define NWG_FRISCH_MS 1000           // längere Lücke: aus diesem Bezug nicht lernen, das Gewicht danach auf Sprünge prüfen
#define NWG_WEG_MS 2000              // älter: „Waage weg“

// Empfehlung nach dem Bezug (empfehlung() in n_waage.c). Ein Hinweis zur Dosis kommt erst, wenn beide Grenzen erreicht sind,
// bei 18 g also ab 0,6 g: Das Leergewicht des Siebträgers schwankt um ±0,2 g, kleine Abweichungen bleiben ohne Hinweis
#define DOSIS_ABWEICH_DG 3           // 0,3 g in Zehntelgramm
#define DOSIS_ABWEICH_PROZENT 3      // 3 % der eingestellten Menge (ganzzahlig: 180*3/100 = 5 → 0,5 g)
#define ZEIT_ZU_LANGSAM_PROZENT 15   // Nach Gewicht beendet und so viel Prozent über der eingestellten Zeit

typedef enum { NWG_G_KEINER, NWG_G_LESEFEHLER, NWG_G_UEBERLAST, NWG_G_AUS } nwg_grund_t;   // warum ein Wert ungültig ist
typedef struct {
    uint32_t start;                  // ändert sich mit jedem Neustart der Waage
    uint32_t nr, ms;                 // laufende Nummer, Laufzeit der Waage beim Lesen
    int32_t cg;
    bool ok;
    uint8_t grund;                   // nwg_grund_t
} nwg_probe_t;

// ZUERST: Gewicht oder Zeit, was eher eintritt. VERHAELTNIS (Brew Ratio) kennt nur n_waage_kern.c: Hier kommt es als GEWICHT an, das Ziel
// ist dann schon ausgerechnet
typedef enum { NWG_ART_AUS, NWG_ART_GEWICHT, NWG_ART_ZEIT, NWG_ART_ZUERST, NWG_ART_VERHAELTNIS, NWG_ART_ANZAHL } nwg_art_t;
typedef struct {                     // Einstellungen, allgemein oder je Rezept
    uint8_t art;                     // nwg_art_t
    int32_t ziel_cg;                 // was in die Tasse soll
    uint32_t ziel_ms;                // Bezugszeit
    bool zeit_ersatz;                // Brew Ratio: Die Bezugszeit beendet nur, wenn das Gewicht ausgefallen ist
    bool ab_tropfen;                 // Zeit zählt ab dem ersten Tropfen statt wie auf den Displays
    uint32_t grenze_ms;              // spätestens so lange nach dem Hebel, bei jeder Art außer AUS; 0 = keine
    uint32_t schnell_ms;             // Zielgewicht vor dieser Bezugszeit erreicht: „zu schnell“; 0 = kein Hinweis
    // Für die Empfehlung nach dem Bezug (empfehlung() in n_waage.c) werden beide nur getragen, zum Beenden
    // brauchen sie niemand. 0 heißt „unbekannt": Dann gibt es keine Dosis-Empfehlung.
    uint16_t dosis_ist_dg;           // gewogenes Kaffeemehl in 0,1 g; 0 = nicht gewogen
    uint16_t dosis_soll_dg;          // Kaffeemehl laut Rezept oder Regel in 0,1 g; 0 = unbekannt
    bool ohne_empfehlung;            // abgeschaltet: nach dem Bezug kommt kein Hinweis
    uint8_t empf_dosis_prozent;      // Schwellen für Kaffeemehl und Mahlgrad, 0 = DOSIS_ABWEICH_PROZENT und ZEIT_ZU_LANGSAM_PROZENT
    uint8_t empf_zeit_prozent;
} nwg_wahl_t;

typedef enum { NWG_S_KEINER, NWG_S_GEWICHT, NWG_S_ZEIT, NWG_S_GRENZE } nwg_stopp_t;      // wodurch beendet
typedef enum { NWG_H_KEINER, NWG_H_ZU_SCHNELL, NWG_H_ZU_LANGSAM, NWG_H_MEHR_KAFFEE, NWG_H_WENIG_KAFFEE, NWG_H_ANZAHL }
    nwg_hinweis_t;   // ZU_SCHNELL: der Bezug lief zu schnell, also feiner mahlen. ZU_LANGSAM: er lief zu langsam, also gröber.
                     // MEHR/WENIG_KAFFEE ist die Dosis. NWG_H_ANZAHL ist die Zahl der Einträge
// Warum das Gewicht diesen Bezug nicht (mehr) beendet
typedef enum {
    NWG_AUS_KEINER, NWG_AUS_WAAGE_WEG, NWG_AUS_TASSE_WEG, NWG_AUS_STOSS, NWG_AUS_NEUSTART, NWG_AUS_ABGELEHNT,
    NWG_AUS_ABGESCHALTET, NWG_AUS_TARA, NWG_AUS_LIEF_SCHON, NWG_AUS_ANZAHL
} nwg_aus_t;

typedef struct {
    bool bezug;                      // ein Bezug läuft
    bool hebel;                      // Hebel oben. Nach einem Stopp ist „bezug“ schon false, der Hebel aber noch oben
    bool pumpe;                      // false in der Pause des Vorbrühens
    bool automatik;                  // darf beenden, auch nach Zeit (beim Rückspülen und „für diesen Bezug aus“ false)
    uint32_t shot_ms;                // Bezugszeit wie auf den Displays: 0 bis nach der Pause des Vorbrühens
    uint32_t rezept;                 // Kennung des Rezepts, 0 = keins
    nwg_wahl_t wahl;
} nwg_lage_t;

enum { NWG_E_STOPP = 1, NWG_E_AUTO_AUS = 2, NWG_E_FERTIG = 4 };                         // Rückgabe von nwg_takt

#define NWG_REZEPTE 20
#define NWG_LERN_FASSUNG 1
typedef struct {                     // dauerhaft
    uint32_t bezuege;
    float v_s, rest_g;               // Nachlauf = Durchfluss × v_s + rest_g + Anteil des Rezepts
    float p00, p01, p11;             // Unsicherheit der beiden Größen
    struct {
        uint32_t id, zuletzt;        // Rezept (0 = frei) und wann zuletzt gelernt, in Bezügen
        float g;
    } rezept[NWG_REZEPTE];
} nwg_lern_t;

typedef struct {                     // Ergebnis eines Bezugs
    nwg_stopp_t stopp;
    nwg_hinweis_t hinweis;
    nwg_aus_t grund;
    bool gewogen;                    // end_cg ist das Gewicht in der Tasse. Sonst gab es keine Waage oder keinen Nullwert
    bool gelernt, ungenau;           // ungenau: über 3 g/s, die Vorhersage trifft dann nicht verlässlich
    int32_t end_cg, ziel_cg, stopp_cg;
    uint32_t shot_ms, dauer_ms;      // Bezugszeit wie angezeigt und ab Hebel, bis zum Stopp oder Hebel unten
    uint32_t tropf_ms;               // Hebel bis zum ersten Tropfen, 0 = unbekannt
    uint32_t hebel_ms;               // Stopp bis Hebel unten, 0 = noch oben oder ohne Stopp
    bool bis_hebel;                  // gewogen bis „Hebel runter“: Das Wasser aus der Brühgruppe danach zählt nicht
    float fluss, abweichung_g;       // Durchfluss kurz vor dem Stopp
} nwg_erg_t;

#define NWG_RING 40                  // bei höchstens 12 Werten je Sekunde (NWG_DICHT_MS) gut 3 s
#define NWG_ABSTAND_MS 180           // Stoß, Ruhe, Tropfen und Nullwert zählen Werte in diesem Abstand. Dichtere gehen nur in den Verlauf
#define NWG_DICHT_MS 80              // noch dichtere überspringen. Die Nano misst alle 107 ms
typedef struct {
    nwg_lern_t lern;
    bool lernen_an;
    float daneben_g;                 // letzter Bezug lag weit daneben: um so viel, sonst 0
    // Empfang
    bool da, aus;
    uint32_t start, nr, ms_vor;
    int64_t ms64, versatz, empfang;  // empfang: letzte Nachricht, auch ungültig
    int64_t wert_t, probe_t;         // letzter gültiger Wert und letzter, der als voller Wert zählte (NWG_ABSTAND_MS)
    int32_t letzt_cg;
    uint8_t spaet_n;
    // Verlauf
    int64_t t[NWG_RING];
    int32_t cg[NWG_RING];
    int n;
    // Bezug
    enum { NWG_RUHE, NWG_BEZUG, NWG_NACH } phase;
    bool war_unten;                  // seit dem letzten Bezug war es schon einmal keiner: Der nächste beginnt wirklich
    bool auto_an;                    // das Gewicht beendet diesen Bezug, wenn es so weit ist
    bool zeit_aus;                   // auch die Zeit nicht: abgelehnt oder mitten im Bezug gestartet
    bool null_da, null_weg;          // null_weg: für diesen Bezug endgültig verloren
    bool tropft, unruhig, pumpe_vor, gesprungen, hebel_unten;
    bool gestoert, lernbar;          // gestoert: Lücke oder Stoß in diesem Bezug, daraus wird nicht gelernt
    bool offen;                      // Ergebnis noch nicht gemeldet
    bool umsetzen;                   // sie steht seit dem nächsten Wert auf einer neuen Null
    uint16_t gemeldet;               // Gründe, die für diesen Bezug schon gemeldet sind
    nwg_aus_t grund;
    int32_t null_cg, netto, hoechst, roh_cg, null_kand;
    int64_t roh_t, stoss_seit, hebel_t, tropf_t, nach_seit, stopp_t;
    int64_t runter_t;                // „Hebel runter“ nach dem Stopp, 0 = noch oben. Werte danach zählen nicht
    int ruhig_n, fliesst_n, weg_n, ueber_n;
    float fluss, stopp_g, stopp_fluss;
    uint32_t rezept, rest_ms;        // rest_ms: geschätzt bis zum Stopp, 0 = unbekannt
    int32_t ziel_cg;
    uint16_t dosis_ist_dg, dosis_soll_dg;   // Kaffeemehl auf der Waage und das aus dem Rezept in 0,1 g, 0 = unbekannt
    // Wahl, die zum Stopp gehörte. abschluss() und empfehlung() laufen erst nach dem Stopp, und bis dahin
    // liest nwk_schritt() die Wahl bei jedem Schritt neu. Zielzeit, kürzeste Zeit und "ab Tropfen" müssen
    // die sein, mit denen der Bezug endete — nicht die des nächsten Bezugs
    uint32_t ziel_ms, schnell_ms;
    bool ab_tropfen, ohne_empfehlung;
    uint8_t empf_dosis_prozent, empf_zeit_prozent;
    nwg_erg_t erg;
} nwg_t;

void nwg_lern_werk(nwg_lern_t *l);
bool nwg_lern_gueltig(const nwg_lern_t *l);
bool nwg_wahl_gueltig(const nwg_wahl_t *w);
void nwg_init(nwg_t *w, const nwg_lern_t *gespeichert);                 // NULL oder ungültig: Werkswerte
void nwg_probe(nwg_t *w, int64_t jetzt, const nwg_probe_t *p);          // je empfangenem Wert, jetzt = Empfang
void nwg_tara(nwg_t *w, int64_t jetzt);                                 // die Waage hat tariert
void nwg_tara_sprung(nwg_t *w, int64_t jetzt);                          // … und der nächste Wert von nwg_probe ist der erste danach: im Bezug weiterrechnen
uint32_t nwg_takt(nwg_t *w, int64_t jetzt, const nwg_lage_t *l);        // alle 50 bis 200 ms
void nwg_abgelehnt(nwg_t *w);                                           // der Stopp ging nicht hinaus oder wurde abgelehnt
void nwg_getrennt(nwg_t *w);                                            // Hauptplatine weg: laufender Bezug endet ohne Ergebnis
bool nwg_frisch(const nwg_t *w, int64_t jetzt);                         // letzter gültiger Wert höchstens NWG_WEG_MS alt
bool nwg_letzter(const nwg_t *w, int64_t jetzt, int32_t *cg);           // was die Waage gerade zeigt
bool nwg_netto(const nwg_t *w, int32_t *cg);                            // in der Tasse seit dem Hebel, false = unbekannt
float nwg_nachlauf(const nwg_t *w, float fluss_gs, uint32_t rezept);    // in g
#ifdef __cplusplus
}
#endif
