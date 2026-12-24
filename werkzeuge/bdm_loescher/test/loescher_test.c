// Kern und Dienst des Löschers gegen den nachgebildeten Chip. Aufruf: loescher_test [-1] [Fall …]
#include "../kern/loescher_kern.c"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

#include "ansehen_kern.h"
#include "bild.h"
#include "loescher_dienst.h"

static int fehler, gesamt;
static const char *fall = "";
static bool nur_erster;  // für die Gegenproben: beim ersten Fehler aufhören
#define WAHR(x, ...)                                                       \
    do {                                                                   \
        gesamt++;                                                          \
        if (!(x)) {                                                        \
            fehler++;                                                      \
            if (fehler < 40) {                                             \
                printf("  FEHLER %s, Zeile %d: %s  ", fall, __LINE__, #x); \
                printf("" __VA_ARGS__);                                    \
                printf("\n");                                              \
            }                                                              \
            if (nur_erster) exit(1);                                       \
        }                                                                  \
    } while (0)

static lo_t l, frisch;
static lo_puffer_t pl, pfrisch;
static bdm_befund_t f;
static uint8_t rocket[32768], soll[32768], soll_ee[256];
static jmp_buf weg;
static uint32_t verstoesse;

static void ausfall(bool strom) { longjmp(weg, strom ? 1 : 2); }

static uint16_t summe(void) { return summe_dazu(summe_dazu(0xFFFFu, soll, sizeof soll), soll_ee, sizeof soll_ee); }

// Rockets Programm im gesperrten Chip (FSEC FC wie am echten), das eigene Abbild mit wenigen Phrasen
static void anfang(void)
{
    verstoesse = 0;
    sim_ausfall = ausfall;
    sim_grundwerte();
    E.loeschbar = true;
    rocket_bauen(rocket);
    memcpy(sim_flash, rocket, sizeof rocket);
    for (uint32_t i = 0; i < 256; i++) sim_eeprom[i] = (uint8_t)(255 - i);
    bild_bauen(soll, soll_ee);
}

static void einschalten(void)
{
    verstoesse += sim_verstoesse();
    E.bruecke = true;
    sim_einschalten();
    lo_start(&l, false, &pl);
    E.bruecke = false;
}

static bool abbild(lo_t *z)
{
    for (uint32_t v = 0; v < sizeof soll; v += 128)
        if (!lo_daten(z, v, &soll[v], 128)) return false;
    return lo_daten(z, 0x8000, soll_ee, 128) && lo_daten(z, 0x8080, &soll_ee[128], 128) && !lo_abbild(z, summe());
}

static bool verbinden(void)
{
    lo_verbinden(&l, &f);
    return f.ergebnis == BDM_OK && l.lage != LO_UNBEKANNT;
}

static sb_ergebnis_t schreiben(void)
{
    sb_ergebnis_t e = SB_OK;
    for (uint32_t a = 0x8000; a < 0x10000 && e == SB_OK; a += 512) e = lo_flash(&l, (uint16_t)a);
    if (e == SB_OK) e = lo_eeprom(&l);
    for (uint32_t i = 0; i < LO_TEILE && e == SB_OK; i++) e = lo_vergleichen(&l, i);
    return e == SB_OK ? lo_einstieg(&l) : e;
}

static bool sauber(void)
{
    for (uint32_t i = 0; i < sizeof sim_schwach; i++)
        if (sim_schwach[i]) return false;
    for (uint32_t i = 0; i < sizeof sim_schwach_ee; i++)
        if (sim_schwach_ee[i]) return false;
    return true;
}

static bool fertig_ist(void)
{
    return sauber() && memcmp(sim_flash, soll, sizeof soll) == 0 && memcmp(sim_eeprom, soll_ee, sizeof soll_ee) == 0;
}

static bool unberuehrt(void) { return memcmp(sim_flash, rocket, sizeof rocket) == 0 && sim_eeprom[0] == 255 && sauber() && B.starts == 0; }

static uint32_t alle_verstoesse(void)
{
    sim_ruhe();
    return verstoesse + sim_verstoesse();
}

// ------------------------------------------------------------------ Fälle

static void fall_ablauf(void)
{
    for (int i = 0; i < 9; i++) {
        anfang();
        E.takt_hz = 4.1e6 + i * 0.97e6;
        E.phase = (uint32_t)i + 1;
        E.fsec_still = i % 2;
        if (i == 4) {  // voll
            for (uint32_t k = 40; k < 0x7F6E; k++) soll[k] = (uint8_t)(k * 5 ^ k >> 7);
            bild_siegeln(soll);
        }
        einschalten();
        WAHR(verbinden() && l.lage == LO_GESPERRT, "%.2f MHz: %d/%d", E.takt_hz / 1e6, f.ergebnis, l.lage);
        WAHR(abbild(&l));
        WAHR(lo_loeschen(&l, E.uuid) == SB_OK, "bdm %d fstat %02X", l.s.bdm, l.s.fstat);
        WAHR(B.alles == 1 && l.loeschungen == 1 && l.geloescht && sim_flash[0x7F7F] == 0xFE && sim_flash[0x7FFE] == 0xFF);
        const double t0 = sim_zeit_us();
        const sb_ergebnis_t e = schreiben();
        WAHR(e == SB_OK, "%d bei %04X, bdm %d fstat %02X", e, l.fehler_bei, l.s.bdm, l.s.fstat);
        if (i == 4) printf("  volles Abbild bei %.1f MHz: %.0f s\n", E.takt_hz / 1e6, (sim_zeit_us() - t0) / 1e6);
        WAHR(fertig_ist());
        uint8_t w[4];
        WAHR(sb_abschluss(&l.s, &w[0], &w[1], &w[2], &w[3]) == SB_OK && w[0] == 0x80 && w[1] == 0 && w[2] == 0xFE && w[3] == 0xC8);
        WAHR(alle_verstoesse() == 0, "%u", alle_verstoesse());
        // Nach dem nächsten Einschalten offen und lesbar
        sim_ausschalten();
        einschalten();
        uint8_t b[128];
        WAHR(verbinden() && l.lage == LO_OFFEN && !l.s.warm && !l.geloescht);
        WAHR(sb_lesen(&l.s, 0x8000, 128, b) == BDM_OK && memcmp(b, soll, 128) == 0);
        WAHR(alle_verstoesse() == 0);
    }
}

static void fall_ansehen(void)
{
    static const struct { uint8_t fprot, eeprot; } schutz[] = {{0xFF, 0xFF}, {0x7F, 0xFF}, {0xDF, 0x07}, {0xFF, 0x01}};
    for (int i = 0; i < 4; i++) {
        anfang();
        sim_flash[0x7F7C] = rocket[0x7F7C] = schutz[i].fprot;
        sim_flash[0x7F7D] = rocket[0x7F7D] = schutz[i].eeprot;
        einschalten();
        WAHR(verbinden() && l.lage == LO_GESPERRT);
        WAHR(memcmp(l.s.uuid, E.uuid, 8) == 0 && l.fsec == 0xFC);
        WAHR(l.fprot == (schutz[i].fprot | 0x40) && l.eeprot == (schutz[i].eeprot & 0x87), "%02X %02X", l.fprot, l.eeprot);
        WAHR(B.schreibbefehle == 0 && unberuehrt(), "%u Schreibbefehle", B.schreibbefehle);
        uint8_t b[8];
        WAHR(sb_lesen(&l.s, 0x8000, 8, b) == BDM_ZUSTAND);
        WAHR(alle_verstoesse() == 0);
    }
    anfang();  // läuft statt im Hintergrundmodus zu stehen
    E.bruecke = false;
    sim_einschalten();
    lo_start(&l, true, &pl);
    WAHR(!verbinden());
    WAHR(abbild(&l) && lo_loeschen(&l, E.uuid) == SB_ZUSTAND && unberuehrt() && B.schreibbefehle == 0);
}

// Das reine Ansehen (ansehen_kern.c, benutzt der ESP32-S3): dieselbe Auskunft wie lo_verbinden, und nie ein Schreibbefehl
static bool nur_ansehen(an_befund_t *z)
{
    const uint32_t vorher = B.schreibbefehle, starts = B.starts;
    const bool ok = an_ansehen(z);
    WAHR(B.schreibbefehle == vorher && B.starts == starts, "%u Schreibbefehle", B.schreibbefehle - vorher);
    return ok;
}

static void fall_nur_ansehen(void)
{
    an_befund_t z;
    static const struct { uint8_t fsec, fprot; bool schwach; lo_lage_t lage; } chip[] = {
        {0xFC, 0xFF, false, LO_GESPERRT}, {0xFF, 0xFF, false, LO_GESPERRT}, {0xFC, 0x7F, false, LO_GESPERRT},
        {0xFC, 0xFF, true, LO_RESETFEHLER}, {0xFE, 0xFF, false, LO_OFFEN}};
    for (uint32_t i = 0; i < sizeof chip / sizeof chip[0]; i++) {
        anfang();
        sim_flash[0x7F7F] = rocket[0x7F7F] = chip[i].fsec;
        sim_flash[0x7F7C] = rocket[0x7F7C] = chip[i].fprot;
        sim_schwach[0x7F7C / 4] = chip[i].schwach;
        einschalten();
        for (int k = 0; k < 3; k++) {  // beliebig oft hintereinander
            WAHR(nur_ansehen(&z) && z.a.lage == chip[i].lage && !z.a.warm, "%u: %d/%d", i, z.f.ergebnis, z.a.lage);
            WAHR(memcmp(z.a.uuid, E.uuid, 8) == 0 && z.gelesen == (chip[i].lage == LO_OFFEN) && z.f.sdidl[0] == 0x40);
        }
        WAHR(!z.gelesen || (memcmp(z.anfang, rocket, 16) == 0 && memcmp(z.vektor, &rocket[0x7FFE], 2) == 0));
        WAHR(B.starts == 0 && B.schreibbefehle == 0 && memcmp(sim_flash, rocket, sizeof rocket) == 0 && alle_verstoesse() == 0);
    }
    // Ohne Hintergrundmodus, ohne Spannung, mit Brücke: keine Auskunft
    for (int i = 0; i < 3; i++) {
        anfang();
        E.ohne_spannung = i == 1;
        if (i == 0) {
            E.bruecke = false;
            sim_einschalten();
        } else einschalten();
        E.bruecke = i == 2;
        WAHR(!nur_ansehen(&z) && z.a.lage == LO_UNBEKANNT && z.f.ergebnis == (i ? BDM_LEITUNG_LOW : BDM_STATUSFEHLER), "%d: %d", i, z.f.ergebnis);
        WAHR(B.schreibbefehle == 0 && B.starts == 0);
    }
    // Gestörte Leitung bei jedem Befehl: richtig oder keine Auskunft
    anfang();
    einschalten();
    WAHR(nur_ansehen(&z));
    const uint32_t befehle = B.befehle + B.syncs;
    for (uint32_t n = 1; n <= befehle + 1; n++)
        for (uint32_t art = 0; art < 3; art++) {
            anfang();
            E.stoer_befehl = n;
            E.stoer_flanke = (uint32_t[]){3, 27, 36}[art];
            E.stoer_anzahl = (uint32_t[]){1, 2, 9}[art];
            E.phase = n;
            einschalten();
            WAHR(!nur_ansehen(&z) || (z.a.lage == LO_GESPERRT && memcmp(z.a.uuid, E.uuid, 8) == 0 && z.a.fsec == 0xFC), "n %u art %u", n, art);
            WAHR(B.starts == 0 && memcmp(sim_flash, rocket, sizeof rocket) == 0 && alle_verstoesse() == 0, "n %u art %u", n, art);
            E.stoer_befehl = 0;
            WAHR(nur_ansehen(&z) && z.a.lage == LO_GESPERRT);
        }
    // Warm: Der Löscher war dran und wurde mittendrin verlassen
    anfang();
    einschalten();
    WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && lo_flash(&l, 0xF800) == SB_OK);
    sim_ruhe();  // der Lauf im ESP endet mit einer Pause, siehe an_ansehen()
    WAHR(nur_ansehen(&z) && z.a.lage == LO_OFFEN && z.a.warm && z.gelesen && z.vektor[0] == 0xFF && z.anfang[0] == 0xFF);
    WAHR(verbinden() && lo_loeschen(&l, E.uuid) == SB_OK);  // nach jedem neuen Verbinden beginnt es beim Löschen
    const sb_ergebnis_t e = schreiben();
    WAHR(e == SB_OK && fertig_ist(), "%d bei %04X bdm %d", e, l.fehler_bei, l.s.bdm);
    sim_ruhe();
    WAHR(nur_ansehen(&z) && z.vektor[0] == 0xF8 && memcmp(z.anfang, soll, 16) == 0, "%d %d %02X", z.f.ergebnis, z.a.lage, z.vektor[0]);
    WAHR(alle_verstoesse() == 0);
}

static void fall_abbild(void)
{
    WAHR(crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u);
    static const struct { uint32_t v; uint8_t w; const char *grund; } schlecht[] = {
        {0x7F7F, 0xFF, "SICHERHEIT"}, {0x7F7F, 0xFC, "SICHERHEIT"}, {0x7F7F, 0xBE, "SICHERHEIT"}, {0x7F7C, 0x7F, "SICHERHEIT"},
        {0x7F7D, 0x07, "SICHERHEIT"}, {0x7F7E, 0x00, "SICHERHEIT"}, {0x7F78, 0x00, "SICHERHEIT"}, {0x7FFE, 0xFF, "EINSTIEG"},
        {0x7FFE, 0x80, "EINSTIEG"},   {0x7FFE, 0x31, "EINSTIEG"},   {0x7FFE, 0xF7, "EINSTIEG"},   {0x7FFE, 0xF9, "EINSTIEG"},
        {0x7800, 0xFF, "EINSTIEG"},   {0x0000, 0xFF, "PROGRAMM"},   {0x0004, 0x00, "PROGRAMM"},   {0x0008, 0x77, "PROGRAMM"},
        {0x0009, 0x04, "PROGRAMM"},   {0x000F, 0x02, "PROGRAMM"},   {0x0030, 0x00, "PROGRAMM"},   {0x77FF, 0x00, "PROGRAMM"},
        {0x8000, 0x52, "EEPROM"},
        {0x80BF, 0x00, "EEPROM"},     {0x80C0, 0xFF, "FUELLMARKE"}, {0x80C1, 0xEF, "FUELLMARKE"}, {0x80FF, 0xFF, "FUELLMARKE"},
    };
    for (uint32_t i = 0; i < sizeof schlecht / sizeof schlecht[0] + 3; i++) {
        anfang();
        einschalten();
        WAHR(verbinden());
        const char *grund = "";
        if (i < sizeof schlecht / sizeof schlecht[0]) {
            if (schlecht[i].v < 0x8000) soll[schlecht[i].v] = schlecht[i].w;
            else soll_ee[schlecht[i].v - 0x8000] = schlecht[i].w;
            if (schlecht[i].v == 0x0009 || schlecht[i].v == 0x000F) bild_siegeln(soll);  // stimmige Prüfsumme, falscher Kopf
            WAHR(!abbild(&l));
            grund = schlecht[i].grund;
        } else if (i == sizeof schlecht / sizeof schlecht[0]) {
            WAHR(abbild(&l));
            WAHR(lo_daten(&l, 0x100, soll, 8) && !l.abbild_gut);  // danach zählt nur eine neue Prüfung
            soll[0x101] ^= 1;
            grund = "SUMME";
        } else if (i == sizeof schlecht / sizeof schlecht[0] + 1) {
            for (uint32_t v = 0; v < 0x8000; v += 128) lo_daten(&l, v, &soll[v], v == 0x4000 ? 127 : 128);
            lo_daten(&l, 0x8000, soll_ee, 128);
            lo_daten(&l, 0x8080, &soll_ee[128], 128);
            grund = "UNVOLLSTAENDIG";
        } else {
            grund = "UNVOLLSTAENDIG";
        }
        const char *g = lo_abbild(&l, summe());
        WAHR(g && strcmp(g, grund) == 0, "%u: %s statt %s", i, g ? g : "gut", grund);
        WAHR(lo_loeschen(&l, E.uuid) == SB_VERBOTEN);
        WAHR(unberuehrt() && B.schreibbefehle == 0 && alle_verstoesse() == 0, "%u", i);
    }
    anfang();
    einschalten();
    uint8_t w[129] = {0};
    WAHR(!lo_daten(&l, 0x80F0, w, 17) && !lo_daten(&l, 0, w, 129) && !lo_daten(&l, 0, w, 0) && lo_daten(&l, 0x80F0, w, 16));
}

static void fall_chip(void)
{
    anfang();
    einschalten();
    uint8_t falsch[8];
    for (int i = 0; i < 64; i++) {
        memcpy(falsch, E.uuid, 8);
        falsch[i / 8] ^= (uint8_t)(1u << i % 8);
        if (l.lage == LO_UNBEKANNT) WAHR(verbinden() && verbinden() && abbild(&l));  // auch zweimal hintereinander
        WAHR(lo_loeschen(&l, falsch) == SB_KENNUNG && unberuehrt() && B.schreibbefehle == 0);
    }
    // Ohne Löschen geht nichts
    WAHR(lo_flash(&l, 0x8000) == SB_ZUSTAND && lo_eeprom(&l) == SB_ZUSTAND && lo_vergleichen(&l, 0) == SB_ZUSTAND && lo_einstieg(&l) == SB_ZUSTAND);
    WAHR(unberuehrt() && B.schreibbefehle == 0 && alle_verstoesse() == 0);
    WAHR(lo_loeschen(&l, E.uuid) == SB_OK);
    WAHR(abbild(&l) && lo_flash(&l, 0x8000) == SB_ZUSTAND && lo_eeprom(&l) == SB_ZUSTAND);  // neues Abbild heißt: neu löschen
    WAHR(lo_loeschen(&l, E.uuid) == SB_OK && B.alles == 2);
    // Und der Resetvektor erst nach dem Vergleich von allem
    WAHR(lo_flash(&l, 0x8100) == SB_VERBOTEN && lo_vergleichen(&l, LO_TEILE) == SB_VERBOTEN);
    WAHR(lo_einstieg(&l) == SB_ZUSTAND);
    for (uint32_t a = 0x8000; a < 0x10000; a += 512) WAHR(lo_flash(&l, (uint16_t)a) == SB_OK);
    WAHR(lo_vergleichen(&l, 64) == SB_VERGLEICH);  // EEPROM fehlt noch
    WAHR(verbinden() && l.geloescht && lo_loeschen(&l, E.uuid) == SB_OK && B.alles == 3);
    for (uint32_t a = 0x8000; a < 0x10000; a += 512) WAHR(lo_flash(&l, (uint16_t)a) == SB_OK);
    WAHR(lo_eeprom(&l) == SB_OK);
    for (uint32_t i = 0; i < LO_TEILE; i++) {
        WAHR(lo_einstieg(&l) == SB_ZUSTAND && sim_flash[0x7FFE] == 0xFF);
        WAHR(lo_vergleichen(&l, i) == SB_OK);
    }
    WAHR(lo_flash(&l, 0x8000) == SB_OK && lo_einstieg(&l) == SB_ZUSTAND);  // Geschrieben heißt: neu vergleichen
    for (uint32_t i = 0; i < LO_TEILE; i++) WAHR(lo_vergleichen(&l, i) == SB_OK);
    WAHR(lo_einstieg(&l) == SB_OK && lo_einstieg(&l) == SB_OK && fertig_ist() && alle_verstoesse() == 0);
}

// Spannung und RESET-Pin, unmittelbar vor dem Löschen
static void fall_vorprobe(void)
{
    static const struct { double vdd; uint8_t stufe; } v[] = {{3.3, 4}, {3.02, 4}, {2.95, 3}, {2.85, 2}, {2.78, 1}, {2.65, 0}};
    for (uint32_t i = 0; i < sizeof v / sizeof v[0]; i++) {
        anfang();
        E.vdd = v[i].vdd;
        einschalten();
        WAHR(verbinden() && abbild(&l));
        const sb_ergebnis_t e = lo_loeschen(&l, E.uuid);
        WAHR(l.stufe == v[i].stufe, "%.2f V: Stufe %u", v[i].vdd, l.stufe);
        if (v[i].stufe >= 2) WAHR(e == SB_OK && l.vorprobe == LO_VP_GUT && !l.einbruch && schreiben() == SB_OK && fertig_ist());
        else WAHR(e == SB_ZUSTAND && l.vorprobe == LO_VP_SPANNUNG && unberuehrt() && l.loeschungen == 0);
        WAHR(alle_verstoesse() == 0);
    }
    for (uint32_t i = 0; i < 3; i++) {  // ein Register nimmt nichts an
        anfang();
        E.register_tot = (uint32_t[]){0x3004, 0x3040, 0x3041}[i];
        einschalten();
        WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) != SB_OK && l.vorprobe != LO_VP_GUT && unberuehrt(), "%u: %d", i, l.vorprobe);
    }
    anfang();  // Einbruch während 08: wird gemeldet
    E.vdd_tief = 2.7;
    einschalten();
    WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && l.einbruch);
    anfang();  // RESET-Pin zuckt während 08: wirkungslos
    E.reset_start = 1;
    einschalten();
    WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && B.resets == 0 && schreiben() == SB_OK && fertig_ist());
    WAHR(alle_verstoesse() == 0);
    anfang();  // das 08 dauert zehnmal so lang wie im Datenblatt: abwarten, nicht noch einmal löschen
    E.langsam = 10;
    einschalten();
    WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && B.alles == 1, "%u-mal gelöscht", B.alles);
}

static void fall_schutz(void)
{
    for (int i = 0; i < 8; i++) {
        anfang();
        E.schutz_loesbar = i & 1;
        sim_flash[0x7F7C] = rocket[0x7F7C] = i & 2 ? 0x7F : 0xFF;
        sim_flash[0x7F7D] = rocket[0x7F7D] = i & 4 ? 0x07 : 0xFF;
        einschalten();
        WAHR(verbinden() && abbild(&l));
        const sb_ergebnis_t e = lo_loeschen(&l, E.uuid);
        if (i < 2 || E.schutz_loesbar) {
            WAHR(e == SB_OK && schreiben() == SB_OK && fertig_ist(), "%d: %d", i, e);
        } else {
            WAHR(e == SB_SCHUTZ && l.loeschungen == 0 && !l.geloescht && unberuehrt(), "%d: %d", i, e);
            // Und wenn erst der Chip selbst den Befehl abweist: nicht als gelöscht zählen
            WAHR(verbinden() && bereit(&l.s) == SB_SCHUTZ);
            WAHR(flash_befehl(&l, LO_ALLES_LOESCHEN, 0, NULL) == SB_SCHUTZ && l.loeschungen == 0);
            WAHR(memcmp(sim_flash, rocket, sizeof rocket) == 0);
        }
        WAHR(alle_verstoesse() == 0);
    }
}

// Der Reset trifft auf ein beschädigtes Sicherheitsfeld: ganz geschützt und gesperrt [RM S. 78]
static void fall_doppelbit(void)
{
    for (int i = 0; i < 2; i++) {
        anfang();
        E.schutz_loesbar = i;
        sim_schwach[0x7F7C / 4] = 1;
        einschalten();
        WAHR(verbinden() && l.lage == LO_RESETFEHLER && l.fprot == 0x7F && l.eeprot == 7);
        WAHR(abbild(&l));
        const sb_ergebnis_t e = lo_loeschen(&l, E.uuid);
        WAHR(i ? e == SB_OK && schreiben() == SB_OK && fertig_ist() : e == SB_SCHUTZ && l.loeschungen == 0 && B.starts == 0, "%d", e);
        WAHR(alle_verstoesse() == 0);
    }
}

// Läuft im Kindprozess, nachdem der Strom weg war
static bool nach_stromausfall(void)
{
    // Unsere Sicherheitsphrase steht und der Resetvektor ist angefangen: Alles andere ist vollständig
    const bool vektor = sim_flash[0x7FFE] != 0xFF || sim_flash[0x7FFF] != 0xFF || sim_schwach[0x7FFC / 4];
    if (sim_flash[0x7F7F] == 0xFE && vektor &&
        (memcmp(sim_flash, soll, LO_EINSTIEG - 0x8000u) != 0 || memcmp(sim_eeprom, soll_ee, sizeof soll_ee) != 0))
        return false;
    const uint8_t fstat = sim_register(0x3026);
    lo_start(&frisch, false, &pfrisch);
    lo_verbinden(&frisch, &f);
    if (f.ergebnis != BDM_OK || frisch.lage == LO_UNBEKANNT) return false;
    if ((frisch.lage == LO_RESETFEHLER) != ((fstat & 3) != 0)) return false;
    if (!abbild(&frisch)) return false;
    const sb_ergebnis_t e = lo_loeschen(&frisch, E.uuid);
    sim_verloren = frisch.lage == LO_RESETFEHLER && e == SB_SCHUTZ;
    return e == SB_OK && sim_verstoesse() == 0;
}

static void fall_strom(void)
{
    uint32_t proben[2] = {0}, verloren[2] = {0};
    for (uint32_t i = 0; i < 6; i++) {
        anfang();
        E.schutz_loesbar = i & 1;
        E.phase = i + 1;
        einschalten();
        sim_probe = nach_stromausfall;
        E.strom_ueberall = true;
        WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && schreiben() == SB_OK && fertig_ist());
        WAHR(B.proben == 2 * B.starts && B.proben > 80 && B.proben_schlecht == 0, "%u von %u", B.proben_schlecht, B.proben);
        WAHR(alle_verstoesse() == 0);
        proben[i & 1] += B.proben;
        verloren[i & 1] += B.proben_verloren;
    }
    printf("  Strom weg, Schutz über BDM aufhebbar:       %u Proben, %u-mal Chip verloren\n", proben[1], verloren[1]);
    printf("  Strom weg, Schutz über BDM nicht aufhebbar: %u Proben, %u-mal Chip VERLOREN. Welcher Fall gilt, sagt nur ../../bdm_schutzprobe\n",
           proben[0], verloren[0]);
    WAHR(verloren[1] == 0);
    WAHR(verloren[0] > 0);  // sonst zeigte das Modell die Gefahr nicht mehr
    // Einige Stellen ganz: Strom weg, alles von vorn, danach ist der Chip richtig
    for (uint32_t i = 1; i < 45; i += 3) {
        anfang();
        E.schutz_loesbar = true;
        E.strom_start = i;
        E.strom_phase = i % 3;
        E.phase = i;
        einschalten();
        const int grund = setjmp(weg);
        if (grund == 0) {
            WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && schreiben() == SB_OK);
            WAHR(false, "Strom fiel nicht aus");
        }
        sim_ausschalten();
        E.strom_start = 0;
        einschalten();
        WAHR(verbinden() && !l.geloescht && lo_flash(&l, 0x8000) == SB_ZUSTAND);
        WAHR(abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && schreiben() == SB_OK && fertig_ist() && alle_verstoesse() == 0, "%u", i);
    }
}

// Der ESP startet neu, der Chip behält Strom
static void fall_neustart(void)
{
    for (uint32_t i = 1; i < 45; i += 2)
        for (uint32_t still = 0; still < 2; still++) {
            anfang();
            E.esp_start = i;
            E.esp_phase = i % 3;
            E.phase = i;
            E.fsec_still = still;
            einschalten();
            const int grund = setjmp(weg);
            if (grund == 0) {
                WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && schreiben() == SB_OK);
                WAHR(false, "der ESP startete nicht neu");
            }
            sim_esp_weg();
            E.esp_start = 0;
            lo_start(&l, true, &pl);
            WAHR(verbinden() && !l.geloescht, "%u: %d", i, f.ergebnis);
            const lo_lage_t lage = sim_flash[0x7F7F] == 0xFE ? LO_OFFEN : sim_flash[0x7F7F] == 0xFF ? LO_OFFEN_BIS_AUS : LO_GESPERRT;
            WAHR(l.lage == lage, "%u: %d statt %d", i, l.lage, lage);
            WAHR(abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && schreiben() == SB_OK && fertig_ist() && alle_verstoesse() == 0, "%u", i);
        }
}

// Gestörte Leitung bei jedem Befehl des Löschens, auch mehrmals hintereinander
static void fall_leitung(void)
{
    anfang();
    einschalten();
    WAHR(verbinden() && abbild(&l));
    const uint32_t ab = B.befehle + B.syncs;
    WAHR(lo_loeschen(&l, E.uuid) == SB_OK);
    const uint32_t bis = B.befehle + B.syncs;
    uint32_t aufgegeben = 0, zahl_ = 0;
    for (uint32_t n = ab > 4 ? ab - 4 : 1; n < bis + 3; n += 1 + (n > ab + 60 ? 3 : 0))
        for (uint32_t art = 0; art < 3; art++) {
            anfang();
            E.stoer_befehl = n;
            E.stoer_flanke = (uint32_t[]){3, 27, 36}[art];
            E.stoer_anzahl = (uint32_t[]){1, 2, 9}[art];
            E.phase = n;
            einschalten();
            if (!verbinden()) continue;
            WAHR(abbild(&l));
            sb_ergebnis_t e = lo_loeschen(&l, E.uuid);
            zahl_++;
            if (e != SB_OK) {  // dann reicht neu verbinden, solange der Chip Strom hat
                aufgegeben++;
                E.stoer_befehl = 0;
                WAHR(verbinden(), "n %u art %u", n, art);
                e = lo_loeschen(&l, E.uuid);
            }
            WAHR(e == SB_OK && sim_flash[0x7F7F] == 0xFE && l.geloescht, "n %u art %u: %d", n, art, e);
            WAHR(alle_verstoesse() == 0, "n %u art %u", n, art);
        }
    printf("  %u gestörte Löschungen, %u erst nach neuem Verbinden\n", zahl_, aufgegeben);
    WAHR(zahl_ > 200);
    // Und beim Schreiben
    for (uint32_t n = 400; n < 4000; n += 97) {
        anfang();
        E.stoer_befehl = n;
        E.stoer_flanke = 30;
        E.stoer_anzahl = 1 + n % 3;
        einschalten();
        WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK);
        const sb_ergebnis_t e = schreiben();
        WAHR(e == SB_OK && fertig_ist(), "n %u: %d bei %04X", n, e, l.fehler_bei);
        WAHR(alle_verstoesse() == 0);
    }
}

// Der Chip versteht einen Schreibbefehl falsch, ohne dass es an der Leitung auffällt
static void fall_kippen(void)
{
    anfang();
    einschalten();
    WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_OK && lo_flash(&l, 0x8000) == SB_OK);
    const uint32_t n = B.schreibbefehle;
    for (uint32_t nr = 1; nr <= n; nr++)
        for (uint32_t bit = 0; bit < 8; bit += nr < 90 ? 1 : 3) {
            anfang();
            E.kipp_nr = nr;
            E.kipp_wert = 1u << bit;
            einschalten();
            WAHR(verbinden() && abbild(&l));
            sb_ergebnis_t e = lo_loeschen(&l, E.uuid);
            if (e == SB_OK) e = lo_flash(&l, 0x8000);
            if (e != SB_OK && B.starts == 0 && (B.resets || l.vorprobe == LO_VP_REGISTER)) {
                WAHR(unberuehrt());  // SOPT1 und LVDV gelten bis zum nächsten Einschalten: ohne Schaden aufgehört
                continue;
            }
            if (e != SB_OK) {
                E.kipp_nr = 0;
                WAHR(verbinden() && lo_loeschen(&l, E.uuid) == SB_OK && lo_flash(&l, 0x8000) == SB_OK, "nr %u bit %u: %d", nr, bit, e);
            }
            WAHR(memcmp(sim_flash, soll, 512) == 0 && sim_flash[0x7F7F] == 0xFE, "nr %u bit %u", nr, bit);
            // Falscher Teiler, falscher Befehl, falsches Ziel: nie gestartet
            WAHR(B.einmalfeld + B.flash_befehl_fremd + B.takt_zu_hoch + B.takt_zu_niedrig + B.doppelt_programmiert + B.massenloeschen == 0,
                 "nr %u bit %u", nr, bit);
        }
}

// Offener Chip mit älterer eigener Software: Die Sicherheitsphrase steht schon da und beweist kein Löschen
static uint32_t alt_loeschen(uint32_t stoer, uint32_t anzahl, uint32_t kipp, uint32_t bit)
{
    anfang();
    memcpy(sim_flash, soll, sizeof soll);
    memcpy(sim_eeprom, soll_ee, sizeof soll_ee);
    memset(&sim_flash[0x1000], 0x5A, 512);  // das steht im neuen Abbild nicht mehr
    E.stoer_befehl = stoer;
    E.stoer_flanke = 27;
    E.stoer_anzahl = anzahl;
    E.kipp_nr = kipp;
    E.kipp_wert = 1u << bit;
    einschalten();
    if (!verbinden()) return 0;
    WAHR(l.lage == LO_OFFEN && abbild(&l));
    const sb_ergebnis_t e = lo_loeschen(&l, E.uuid);
    WAHR(e != SB_OK || (B.alles >= 1 && sim_flash[0x7FFE] == 0xFF && sim_flash[0x7FFF] == 0xFF && sim_flash[0x1000] == 0xFF && l.geloescht),
         "Störung %u/%u, Kippen %u/%u: %u-mal gelöscht", stoer, anzahl, kipp, bit, B.alles);
    WAHR(alle_verstoesse() == 0 || kipp);
    return e == SB_OK;
}

static void fall_offen(void)
{
    WAHR(alt_loeschen(0, 0, 0, 0));
    const uint32_t befehle = B.befehle + B.syncs, schreib = B.schreibbefehle;
    uint32_t gut = 0;
    for (uint32_t n = 1; n <= befehle + 2; n++) gut += alt_loeschen(n, 1 + n % 4, 0, 0);
    for (uint32_t n = 1; n <= schreib; n++)
        for (uint32_t bit = 0; bit < 8; bit++) gut += alt_loeschen(0, 0, n, bit);
    WAHR(gut > 200, "%u", gut);
}

static void fall_flashfehler(void)
{
    for (int i = 0; i < 9; i++)
        for (uint32_t n = 1; n < 12; n += 2) {
            anfang();
            uint32_t *const feld[] = {&E.prog_fehler, &E.prog_still, &E.prog_schwach, &E.loesch_fehler, &E.haengt};
            *feld[i % 5] = i == 3 ? 1 : n;
            E.anzahl = i == 3 ? n % 4 + 1 : i >= 5 ? 2 : 1;
            einschalten();
            WAHR(verbinden() && abbild(&l));
            sb_ergebnis_t e = lo_loeschen(&l, E.uuid);
            WAHR(e != SB_OK || memcmp(&sim_flash[0x7F78], &soll[0x7F78], 8) == 0, "%d/%u", i, n);
            if (e == SB_OK) e = schreiben();
            if (i % 5 == 4) {  // hängt für immer: erkannt, mehr geht nicht
                WAHR(e == SB_HAENGT, "%u: %d", n, e);
                continue;
            }
            for (int k = 0; k < 3 && e != SB_OK; k++) {  // wie das Skript: neu verbinden, alles von vorn
                WAHR(sim_flash[0x7FFE] == 0xFF || i % 5 < 3);
                WAHR(verbinden(), "%d/%u", i, n);
                e = lo_loeschen(&l, E.uuid);
                if (e == SB_OK) e = schreiben();
            }
            WAHR(e == SB_OK && fertig_ist(), "%d/%u: %d", i, n, e);
            WAHR(alle_verstoesse() == 0, "%d/%u", i, n);
        }
    // Der Chip meldet Erfolg, bleibt aber gesperrt: nie als gelungen melden
    anfang();
    E.sperre_bleibt = true;
    einschalten();
    WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) != SB_OK && !l.geloescht && l.loeschungen == VERSUCHE_LOESCHEN);
    // Löschen scheitert jedes Mal
    anfang();
    E.loesch_fehler = 1;
    E.anzahl = 100;
    einschalten();
    WAHR(verbinden() && abbild(&l) && lo_loeschen(&l, E.uuid) == SB_FLASHFEHLER && !l.geloescht && lo_flash(&l, 0x8000) == SB_ZUSTAND, "%d", l.s.fstat);
    WAHR(alle_verstoesse() == 0);
}

static lo_dienst_t d;
static unsigned nr_;

static const char *anfrage(const char *befehl)
{
    static char z[400];
    snprintf(z, sizeof z, ":%u %s %s", ++nr_, strcmp(befehl, "HALLO") == 0 ? "00000000" : d.kennung, befehl);
    snprintf(z + strlen(z), 6, "*%04X", (unsigned)sb_crc(z, strlen(z)));
    const char *a = lo_dienst_zeile(&d, z);
    // Dieselbe Anfrage noch einmal: gleiche Antwort, nichts gestartet
    static char erste[SB_ANTWORT_MAX];
    snprintf(erste, sizeof erste, "%s", a);
    const uint32_t starts = B.starts, befehle = B.befehle;
    WAHR(strcmp(lo_dienst_zeile(&d, z), erste) == 0 && B.starts == starts && B.befehle == befehle, "%s", befehl);
    return erste;
}
#define OK(befehl) WAHR(strstr(anfrage(befehl), " OK "), "%s", befehl)
#define NEIN(befehl) WAHR(!strstr(anfrage(befehl), " OK"), "%s", befehl)

static void daten_senden(void)
{
    char z[300];
    for (uint32_t v = 0; v < 0x8100; v += 128) {
        int n = snprintf(z, sizeof z, "DATEN %04X ", v);
        for (uint32_t i = 0; i < 128; i++) n += snprintf(z + n, sizeof z - (size_t)n, "%02X", v < 0x8000 ? soll[v + i] : soll_ee[v - 0x8000 + i]);
        WAHR(strstr(anfrage(z), " OK"));
    }
}

static void fall_dienst(void)
{
    char z[300];
    anfang();
    E.bruecke = true;
    sim_einschalten();
    lo_dienst_start(&d, 0x1234ABCD, "mac=0 pin=10 grund=TEST", false);
    E.bruecke = false;
    WAHR(strstr(anfrage("HALLO"), "version=L2 zustand=HALTEN"));
    snprintf(z, sizeof z, "LOESCHEN 1122334455667788 %04X", summe());
    NEIN(z);
    WAHR(strstr(anfrage("VERBINDEN"), "lage=GESPERRT") && strstr(d.antwort, "uuid=1122334455667788") && strstr(d.antwort, "fprot=FF eeprot=87"), "%s", d.antwort);
    NEIN(z);  // noch kein Abbild
    // Was der Schreiber kann, gibt es hier nicht, und nichts davon erreicht den Chip
    static const char *const fremd[] = {"SEKTOR 8000 0000 -", "FREIGABE 1122334455667788", "EEPROM 00 FFFF", "REGISTER", "LOESCHEN", "LOESCHEN ",
                                        "LOESCHEN 1122334455667788", "LOESCHEN 1122334455667788 ", "FLASH", "FLASH 8000", "FLASH 80", "EINSTIEG", "EEPROM",
                                        "VERGLEICH 0", "VERGLEICH", "VERGLEICH x", "VERGLEICH 0x1", "BLOCK F 0000 128", "BLOCK G 0000 1", "ABBILD", "ABBILD 0", "DATEN 8100 00",
                                        "DATEN 0000 0", "loeschen 1122334455667788 0000", "BLOCK ", "BLOCK F"};
    for (uint32_t i = 0; i < sizeof fremd / sizeof fremd[0]; i++) NEIN(fremd[i]);
    WAHR(unberuehrt() && B.schreibbefehle == 0);
    daten_senden();
    NEIN("LOESCHEN 1122334455667788 0000");
    NEIN("LOESCHEN 1122334455667789 0000");
    WAHR(unberuehrt() && B.schreibbefehle == 0);
    snprintf(z, sizeof z, "ABBILD %04X", summe());
    OK(z);
    snprintf(z, sizeof z, "LOESCHEN 1122334455667789 %04X", summe());
    WAHR(strstr(anfrage(z), "KENNUNG") && unberuehrt());
    snprintf(z, sizeof z, "LOESCHEN 1122334455667788 %04X", summe());
    WAHR(strstr(anfrage(z), " OK ") && strstr(d.antwort, "loeschungen=1 geloescht=1"), "%s", d.antwort);
    WAHR(strstr(anfrage("DATEN 7E10 8E"), " OK"));  // ein anderes Abbild heißt: neu löschen
    NEIN("FLASH 8000");
    snprintf(z, sizeof z, "LOESCHEN 1122334455667788 %04X", summe());
    NEIN(z);
    daten_senden();
    OK(z);
    for (uint32_t a = 0x8000; a < 0x10000; a += 512) {
        snprintf(z, sizeof z, "FLASH %04X", a);
        OK(z);
    }
    OK("EEPROM");
    NEIN("EINSTIEG");
    for (int i = 0; i < 65; i++) {
        snprintf(z, sizeof z, "VERGLEICH %d", i);
        OK(z);
    }
    OK("EINSTIEG");
    OK("BLOCK F 7F80 128");
    OK("BLOCK E 0080 128");
    NEIN("BLOCK F 7FFF 2");
    WAHR(strstr(anfrage("ABSCHLUSS"), "nvfsec=FE bdcscr=C8"));
    WAHR(fertig_ist() && alle_verstoesse() == 0);
    // Rahmen
    WAHR(!lo_dienst_zeile(&d, "") && !lo_dienst_zeile(&d, "ESP-ROM") && strstr(lo_dienst_zeile(&d, ":1 1234ABCD HALLO*0000"), "PRUEFSUMME"));
    snprintf(z, sizeof z, ":9 99999999 VERBINDEN");
    snprintf(z + strlen(z), 6, "*%04X", (unsigned)sb_crc(z, strlen(z)));
    WAHR(strstr(lo_dienst_zeile(&d, z), "NEUSTART"));
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*f)(void); } faelle[] = {
        {"ablauf", fall_ablauf},   {"ansehen", fall_ansehen},   {"nur_ansehen", fall_nur_ansehen}, {"abbild", fall_abbild},   {"chip", fall_chip},
        {"vorprobe", fall_vorprobe}, {"schutz", fall_schutz},   {"doppelbit", fall_doppelbit}, {"strom", fall_strom},   {"neustart", fall_neustart},
        {"leitung", fall_leitung}, {"kippen", fall_kippen}, {"offen", fall_offen},     {"flashfehler", fall_flashfehler}, {"dienst", fall_dienst},
    };
    int n = 0, gewaehlt = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-1") == 0) nur_erster = true;
        else gewaehlt++;
    }
    for (size_t i = 0; i < sizeof faelle / sizeof faelle[0]; i++) {
        bool dran = gewaehlt == 0;
        for (int k = 1; k < argc; k++) dran |= strcmp(argv[k], faelle[i].name) == 0;
        if (!dran) continue;
        const int vorher = fehler;
        fall = faelle[i].name;
        faelle[i].f();
        printf("%s %s\n", fehler == vorher ? "gut " : "ROT ", fall);
        fflush(stdout);
        n++;
    }
    printf("%d Fälle, %d Prüfungen, %d Fehler\n", n, gesamt, fehler);
    return fehler || n == 0;
}
