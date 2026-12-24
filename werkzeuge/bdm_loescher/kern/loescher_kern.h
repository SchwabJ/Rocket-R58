// BDM-Löscher für den gesperrten MC9S08PA32A, plattformneutraler Kern: ganzen Chip löschen und in derselben Sitzung das
// vollständige eigene Abbild schreiben. Rockets Software ist danach endgültig weg. Belege und Ablauf: ../LIESMICH.md
// („RM“ ist das MC9S08PA60 Reference Manual Rev. 3, „DS“ das Datenblatt Rev. 4).
//
// Bitebene, SYNC und das bewachte Starten eines Flash-Befehls sind die des Lesers und des Schreibers, unverändert
// eingebunden. Neu sind genau drei Flash-Befehle an einer einzigen Stelle: alles löschen, Flash und EEPROM programmieren.
//
// Reihenfolge, vom Kern erzwungen:
//   1. Abbild vollständig und geprüft im ESP, erst dann ist Löschen möglich
//      und die Vorprobe am noch unveränderten Chip bestanden: Spannung reicht, RESET-Pin abgeschaltet
//   2. alles löschen und sofort die Phrase FF78–FF7F (offen, ohne Schutz) schreiben, ohne den Mac dazwischen
//   3. Flash und EEPROM (Füllmarke „voll“)
//   4. alles vergleichen, erst dann die letzte Phrase FFF8–FFFF mit dem Resetvektor
// Stehen unsere Sicherheitsphrase und ein Resetvektor im Chip, ist also auch alles andere da. Nach einem Stromausfall beginnt
// alles wieder bei 1. Fällt der Strom mitten im Löschen aus, können Reste von Rockets Programm samt Vektor stehen bleiben.
#pragma once

#include "../../bdm_schreiber/kern/schreiber_kern.h"
#include "lage_kern.h"

#define LO_SICHERHEIT 0xFF78u  // Phrase mit FPROT, EEPROT, FOPT und FSEC, nur in einem Zug zu programmieren [RM S. 86]
#define LO_EINSTIEG 0xFFF8u    // Phrase mit dem Resetvektor
#define LO_RING 192u           // Füllmarke im EEPROM: 32 Plätze zu 2 Byte (firmware/original/kern/or_einst.c)
#define LO_RING_PLAETZE 32u
#define LO_FOLGE 16u           // erste gültige Folgenummer
#define LO_VOLL 3u             // OR_M_VOLL
#define LO_TEILE 65u           // Vergleich: 64 Sektoren Flash, ein Teil EEPROM

// Aufteilung mit Lader (firmware/original/hal/hal_konst.h, test/quelltext.py vergleicht die Werte)
#define LO_LADER 0xF800u       // Lader samt Flash-Einstellungen und Vektoren. Der Resetvektor zeigt immer dorthin
#define LO_LADER_ENDE 0xFF6Eu  // dahinter liegen die Flash-Einstellungen
#define LO_KOPF_CRC 4u         // Kopf des Programms ab 8000: Kennung „R58H“, CRC-32 ab LO_KOPF_LAENGE, Länge, Aufbau
#define LO_KOPF_LAENGE 8u
#define LO_KOPF_AUFBAU 14u

// Das Abbild, so wie es in den Chip kommt. Im ESP32-S3 liegt es fertig in der Firmware, der ESP32-C3 bekommt es vom Mac.
typedef struct {
    uint8_t flash[BDM_FLASH_LAENGE], eeprom[BDM_EEPROM_LAENGE];
} lo_bild_t;

typedef struct {
    lo_bild_t bild;
    uint8_t da[sizeof(lo_bild_t) / 8u];  // welche Bytes angekommen sind
} lo_puffer_t;

// Unmittelbar vor dem ersten Löschbefehl, alles flüchtig. Ob sich der Schutz über BDM aufheben ließe, wenn das Löschen selbst
// abbricht [RM S. 78 f., 91], klärt vorher ein eigenes Werkzeug (../../bdm_schutzprobe). Ohne dessen Ergebnis startet hier nichts.
typedef enum {
    LO_VP_OFFEN = 0,     // noch nicht gelaufen oder an der Leitung gescheitert
    LO_VP_GUT,
    LO_VP_REGISTER,      // ein Register nahm den Wert nicht an: kein Beweis, also nicht löschen
    LO_VP_SPANNUNG       // unter 2,72–2,88 V, gebraucht werden 2,7 V [DS Tab. 4, 13]
} lo_vorprobe_t;

typedef struct {
    sb_t s;                  // samt Bitebene: gehört in den internen RAM des ESP
    lo_lage_t lage;
    uint8_t fsec, fprot, eeprot;
    const lo_bild_t *bild;
    lo_puffer_t *puffer;     // NULL = das Abbild steht fest, lo_daten nimmt nichts an
    bool abbild_gut;
    bool geloescht;          // in dieser Sitzung gelöscht und die Sicherheitsphrase steht
    bool verglichen[LO_TEILE];
    uint32_t loeschungen;    // ausgeführte Löschbefehle seit dem Start des ESP, im Zweifel mitgezählt
    uint16_t fehler_bei;     // Adresse, an der es zuletzt scheiterte
    lo_vorprobe_t vorprobe;
    uint8_t stufe;           // höchste Warnstufe der Spannung, die nicht anschlägt: 4 = über 2,92 V … 1 = über 2,62 V, 0 = keine
    bool einbruch;           // die Spannung fiel im Löschen unter Stufe 2, gelesen nach der Sicherheitsphrase
} lo_t;

void lo_start(lo_t *l, bool startpegel, lo_puffer_t *puffer);       // Abbild kommt mit lo_daten
void lo_start_fest(lo_t *l, bool startpegel, const lo_bild_t *bild);  // Abbild liegt schon da
// Verbinden und ansehen. Schreibt nichts, auch an einem gesperrten Chip nicht. Geht auch nach einem Fehler, ohne Stromausfall.
void lo_verbinden(lo_t *l, bdm_befund_t *f);
// Abbild in den Puffer. versatz: 0–7FFF Flash, 8000–80FF EEPROM
bool lo_daten(lo_t *l, uint32_t versatz, const uint8_t *w, uint32_t n);
// NULL = gut, sonst der Grund. summe: CRC-16 über Flash und EEPROM
const char *lo_abbild(lo_t *l, uint16_t summe);
// Endgültig. Ab hier trägt der Chip nichts mehr von Rocket.
sb_ergebnis_t lo_loeschen(lo_t *l, const uint8_t uuid[8]);
sb_ergebnis_t lo_flash(lo_t *l, uint16_t adresse);  // 512 Byte des Abbilds, ohne die beiden besonderen Phrasen
sb_ergebnis_t lo_eeprom(lo_t *l);
sb_ergebnis_t lo_vergleichen(lo_t *l, uint32_t teil);
sb_ergebnis_t lo_einstieg(lo_t *l);                 // der Resetvektor, erst nach dem Vergleich aller Teile
