// BDM-Schreiber für den MC9S08PA32A, plattformneutraler Kern: Flash und EEPROM sektorweise löschen, schreiben und
// zurücklesen, bei angehaltenem Prozessor und nur über BDC-Befehle. Belege und Ablauf: ../LIESMICH.md („RM“ ist das
// MC9S08PA60 Reference Manual Rev. 3, „DS“ das Datenblatt Rev. 4).
//
// Die Bitebene ist die des Lesers: schreiber_kern.c bindet ../../bdm_leser/kern/bdm_kern.c unverändert ein. Neu ist genau
// ein BDC-Befehl (WRITE_BYTE_WS), und er erreicht nur die Register des Flash-Controllers.
//
// Der letzte Sektor FE00–FFFF (NV_FSEC, Vektoren) wird nie gelöscht und nie beschrieben. Damit kann kein Abbruch den Chip
// sperren. Ein gesperrter Chip wird abgelehnt. Einen Weg daran vorbei gibt es in diesem Programm nicht.
#pragma once

#include "../../bdm_leser/kern/bdm_kern.h"

#define SB_SEKTOR 512u
#define SB_PHRASE 8u
#define SB_LETZTER 0xFE00u        // Sektor mit NV_FSEC (0xFF7F) und Vektoren: nur lesen
#define SB_KEINE_PHRASE 0xFFFFu   // „zuletzt“ ohne Angabe

typedef enum {
    SB_OK = 0,
    SB_VERBOTEN,     // Anfrage steht nicht auf der Liste, nichts gesendet
    SB_ZUSTAND,      // jetzt nicht erlaubt (nicht verbunden, nicht freigegeben)
    SB_LEITUNG,      // Fehler der Bitebene, Einzelheit in sb_t.bdm
    SB_KENNUNG,      // Chipnummer passt nicht zur Freigabe
    SB_TAKT,         // FCLKDIV steht nicht, wie geschrieben
    SB_SCHUTZ,       // FPROT oder EEPROT schützt und lässt sich nicht aufheben
    SB_RUECKLESEN,   // der Flash-Controller zeigt nicht den geladenen Befehl, nicht gestartet
    SB_ZWEIFEL,      // unklar, ob ein Befehl gestartet ist
    SB_FLASHFEHLER,  // der Chip meldet einen Fehler, Einzelheit in sb_t.fstat
    SB_HAENGT,       // Befehl wird nicht fertig
    SB_VERGLEICH,    // zurückgelesen steht etwas anderes im Speicher
    SB_FSEC          // 0xFF7F ist nicht mehr „offen“, das darf nie vorkommen: Strom nicht trennen
} sb_ergebnis_t;

typedef enum {
    SB_Z_HALTEN = 0,  // BKGD low, wartet
    SB_Z_OFFEN,       // verbunden, Chip offen, Lesen erlaubt
    SB_Z_FREI,        // freigegeben, Schreiben erlaubt
    SB_Z_GESPERRT,    // BKGD low, Schluss
    SB_Z_FERTIG,      // BKGD low, Abschluss gelesen
    SB_Z_FEHLER       // BKGD low, neu verbinden (ohne den Strom zu trennen)
} sb_zustand_t;

typedef struct {
    bdm_t b;
    sb_zustand_t zustand;
    bool startpegel;         // BKGD war beim Start des ESP high
    bool warm;               // der Chip war schon im Hintergrundmodus und FCLKDIV gesetzt
    uint8_t uuid[8];
    uint8_t fdiv;            // Wert für FCLKDIV, vor jedem Sektor aus dem gemessenen Takt
    uint8_t fprot, eeprot, ics_s;  // gelesen bei der Freigabe
    uint8_t fstat;           // letzter Stand nach einem Flash-Befehl
    bdm_ergebnis_t bdm;      // letzter Fehler der Bitebene
    uint32_t versuche;       // Anläufe beim zuletzt geschriebenen Sektor
    uint32_t geloescht, programmiert;  // Zähler gestarteter Befehle
    uint8_t soll[SB_SEKTOR], ist[SB_SEKTOR];
} sb_t;

uint8_t sb_fdiv(uint32_t sync);  // FCLKDIV zur SYNC-Messung (CPU-Takte für 128 BDC-Takte)

void sb_start(sb_t *s, bool startpegel);
bdm_ergebnis_t sb_leitungstest(sb_t *s, bdm_leitung_t *l);
// Verbinden und Sperre auswerten. Geht auch warm, also nach einem Fehler oder Neustart des ESP ohne Stromausfall.
void sb_verbinden(sb_t *s, bdm_befund_t *f);
bdm_ergebnis_t sb_lesen(sb_t *s, uint16_t adresse, uint32_t laenge, uint8_t *ziel);
bdm_ergebnis_t sb_register(sb_t *s, uint8_t *ziel);
// Chipnummer vergleichen, Flash-Takt setzen, Schutz prüfen. Erst danach sind sb_sektor und sb_eeprom erlaubt.
sb_ergebnis_t sb_freigeben(sb_t *s, const uint8_t uuid[8]);
// Schreibt s->soll in den Sektor, erlaubt unter 0xFE00. zuletzt: Versatz der Phrase, die als letzte kommt, oder SB_KEINE_PHRASE.
sb_ergebnis_t sb_sektor(sb_t *s, uint16_t adresse, uint16_t zuletzt);
sb_ergebnis_t sb_eeprom(sb_t *s, uint32_t versatz, const uint8_t *daten, uint32_t laenge);  // gerade Werte
sb_ergebnis_t sb_abschluss(sb_t *s, uint8_t *fstat, uint8_t *ferstat, uint8_t *nvfsec, uint8_t *status);
