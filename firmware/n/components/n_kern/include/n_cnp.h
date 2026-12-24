// Erstes Aufspielen und Rettung der Originalplatine über CNP (BKGD), nur am Tisch: Zustand, Freigabe und REST (platine/cnp).
// Plattformneutral. Beispiele: docs/plans/2026-12-22-api-platine.json.
//
// DAS LÖSCHEN IST ENDGÜLTIG: Rockets Software lässt sich nicht sichern. Deshalb startet hier nie etwas von selbst, und
// „aufspielen“ verlangt alles zugleich: kein Strom aus der Maschine, einen Chip, der in dieser Sitzung gerade erst angesehen
// wurde, dieselbe Chipnummer in der Anfrage, das gute Ergebnis der Schutzprobe für genau diesen Chip, die getippte Bestätigung
// und ein vollständiges, geprüftes Abbild.
//
// Der Ablauf am Chip selbst (nc_lauf) steht in components/n_cnp/n_cnp_lauf.c und benutzt den Kern aus werkzeuge/bdm_loescher.
// Diese Datei hier kennt keinen einzigen Befehl an den Chip.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_api_flash.h"
#include "n_kern.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NC_BESTAETIGUNG "ENDGÜLTIG LÖSCHEN"   // genau so zu tippen
#define NC_CHIP 17                          // 16 Hexziffern und Ende

// ------------------------------------------------------------------ Abbild (werkzeuge/bdm_loescher/abbild_esp.py)
// Kopf mit 64 Byte, dann Flash 8000–FFFF und EEPROM 3100–31FF, so wie sie in den Chip kommen
#define NC_KOPF 64u
#define NC_FLASH 32768u
#define NC_EEPROM 256u
#define NC_DATEI (NC_KOPF + NC_FLASH + NC_EEPROM)

typedef struct {
    const uint8_t *bild;               // Flash, dahinter EEPROM. NULL = kein Abbild in dieser Firmware
    uint16_t summe;                    // CRC-16 (CCITT, Anfang FFFF) über beides
    char version[12], crc[9];          // Programm, wie in rocket.json
    char trimm_chip[5];                // Endung der Chipnummer, für die der Taktabgleich gilt. Leer = künstliches Abbild
} nc_abbild_t;

// Länge, Kennung und Prüfsumme. Was im Abbild stehen darf, prüft zusätzlich der Kern des Löschers unmittelbar vor dem Löschen.
bool nc_abbild_lesen(const uint8_t *d, size_t n, nc_abbild_t *a);

// ------------------------------------------------------------------ Zustand
typedef enum {
    NC_LEER = 0,
    NC_LAEUFT,
    NC_BRUECKE,        // „bruecke_ziehen“: Der Zero hält BKGD selbst auf low, die Drahtbrücke darf jetzt heraus
    NC_FERTIG,
    NC_FEHLER
} nc_zustand_t;
typedef enum { NC_NICHTS = 0, NC_ANSEHEN, NC_AUFSPIELEN } nc_art_t;
typedef enum {
    NC_S_VORBEREITEN = 0, NC_S_EINSTIEG, NC_S_LOESCHEN, NC_S_SCHREIBEN, NC_S_PRUEFEN, NC_S_STARTEN, NC_S_FERTIG, NC_S_FEHLER
} nc_schritt_t;
typedef enum {
    NC_SW_UNBEKANNT = 0,
    NC_SW_ROCKET,      // gesperrt mit Rockets eigenem Sperrwert
    NC_SW_EIGENE,      // offen, unser Kopf und unser Lader
    NC_SW_LEER,        // offen, kein Resetvektor: gelöscht oder ein abgebrochenes Aufspielen
    NC_SW_UNLESBAR,    // gesperrt, aber nicht von Rocket: ein abgebrochenes Löschen
    NC_SW_FREMD        // offen und fremd: lesbar, also erst sichern. Wird nie gelöscht
} nc_software_t;

// Was „ansehen“ über den Chip weiß
typedef struct {
    char chip[NC_CHIP];
    uint8_t uuid[8];
    uint16_t sdid;
    bool gesperrt;
    uint8_t fsec, fprot, eeprot;
    nc_software_t software;
} nc_ansicht_t;

typedef struct {
    void *ctx;
    // Liefert die Maschine Strom? Dann geht hier nichts: Netz und die 3,3 V des Zero dürfen nie zugleich an der Platine hängen
    bool (*versorgt)(void *ctx);
    // Aufgabe wecken, sie ruft nc_lauf ohne Kern-Sperre auf. Erst die Antwort hinauslassen, dann das WLAN abschalten
    void (*anstossen)(void *ctx);
    int64_t (*wanduhr_ms)(void *ctx);  // ohne gestellte Uhr: Laufzeit
    void (*sperren)(void *ctx);        // Kern-Sperre, nc_lauf nimmt sie nur zum Eintragen
    void (*freigeben)(void *ctx);
    void (*atmen)(void *ctx);          // zwischen zwei Teilen: andere Aufgaben laufen lassen. Nie zwischen Löschen und Sicherheitsphrase
    // „Dieser Chip ist angefangen“ über einen Neustart hinweg merken, chip = NULL: wieder vergessen
    bool (*merken)(void *ctx, const char *chip);          // false = nicht gespeichert
    // Chipnummer mit guter Schutzprobe dauerhaft ablegen, NULL = löschen. Falsch, wenn es nicht gelang
    bool (*probe_merken)(void *ctx, const char *chip, int64_t zeit_s);
} nc_plattform_t;

typedef struct n_cnp {
    n_kern_t *k;
    nc_plattform_t pf;
    nc_abbild_t abbild;
    nc_zustand_t zustand;
    nc_art_t art;                      // des laufenden oder letzten Laufs
    volatile nc_schritt_t schritt;     // nc_lauf schreibt, alle anderen lesen nur
    volatile uint8_t prozent;
    uint8_t auftrag[8];                // Chipnummer, die gelöscht werden darf. Setzt allein nc_api nach allen Prüfungen
    bool da;                           // ansicht gilt: zuletzt angesehen, seither nichts verändert
    nc_ansicht_t ansicht;
    char probe[NC_CHIP];               // Chip mit gutem Ergebnis der Schutzprobe (werkzeuge/bdm_schutzprobe), "" = keiner
    char angefangen[NC_CHIP];          // Chip mit einem abgebrochenen Aufspielen, "" = keiner
    char text[320];
    int64_t zeit_s;                    // Ende des letzten Laufs, bei jedem Lauf eine andere Zahl
    int64_t beginn_ms;
    bool letztes_da, letztes_ok;       // letztes Aufspielen
    int64_t letztes_ms;
    char letztes_text[320];
} n_cnp_t;

// Einmal, bevor das Web läuft. abbild darf leer sein, dann geht nur „ansehen“. angefangen, probe: gemerkte Chips oder NULL
void n_cnp_neu(n_cnp_t *c, const nc_plattform_t *pf, const nc_abbild_t *abbild, const char *angefangen, const char *probe);
// c muss so lange leben wie der Kern. Ohne Anbindung antwortet platine/cnp mit 404 und „eingebaut“ ist falsch
// Nach n_flash_anbinden: trägt sich dort für GET platine/software ein
void n_cnp_anbinden(n_kern_t *k, n_cnp_t *c);
// Nach dem Einschalten am Tisch: Hält der Zero BKGD (Brücke steckte), oder fehlt sie?
void nc_start(n_cnp_t *c, bool haelt);

bool nc_aktiv(const n_cnp_t *c);       // Läuft etwas über CNP? Dann kein Neustart, kein Update, kein WLAN

// Der ganze Lauf am Chip (components/n_cnp). Nur aus der Aufgabe, die pf.anstossen weckt
void nc_lauf(n_cnp_t *c);

// Für nc_lauf: eintragen, was herauskam. Unter der Kern-Sperre
void nc_schritt(n_cnp_t *c, nc_schritt_t s, unsigned prozent);
void nc_fertig(n_cnp_t *c, const nc_ansicht_t *a, const char *text);   // a = NULL: Ansicht gilt nicht mehr
void nc_gescheitert(n_cnp_t *c, const char *text);
void nc_bruecke(n_cnp_t *c, const char *text);     // Leitung blieb low: Die Brücke steckt noch
// Gilt der Auftrag für den Chip, der gerade gelesen wurde? NULL = ja, sonst der Grund. Unmittelbar vor dem Löschen zu fragen
const char *nc_darf(const n_cnp_t *c, const char *gelesen);

// ------------------------------------------------------------------ REST
// platine/cnp, platine/cnp/ansehen, …/schutzprobe, …/aufspielen. pfad ohne „/api/v1/“. −1 = nicht zuständig, sonst HTTP-Status
struct cJSON;
int nc_api(n_kern_t *k, const char *pfad, bool get, bool post, const char *quelle, const struct cJSON *b, n_json_t *aus);
// Blöcke für GET platine/software (nfl_cnp_t in n_api_flash.h), ctx = n_cnp_t
void nc_json(void *ctx, n_json_t *aus);
bool nc_lauf_json(void *ctx, n_json_t *aus);
bool nc_letztes_json(void *ctx, n_json_t *aus, int64_t seit_ms);
bool nc_laeuft(void *ctx);

#ifdef __cplusplus
}
#endif
