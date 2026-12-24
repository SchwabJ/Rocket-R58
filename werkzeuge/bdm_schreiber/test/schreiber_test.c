// Kern und Dienst des Schreibers gegen den nachgebildeten Chip. Aufruf: schreiber_test [-1] [Fall …]
// Der Kern wird als Quelltext eingebunden, um auch sb_fdiv und die Adressliste direkt zu prüfen.
#include "../kern/schreiber_kern.c"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

#include "schreiber_dienst.h"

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

static sb_t s;
static bdm_befund_t f;
static uint8_t alt[32768], soll[32768];
static jmp_buf weg;
static bool strom_weg;
static uint32_t verstoesse;  // über mehrere Einschaltvorgänge gesammelt

static void ausfall(bool strom)
{
    strom_weg = strom;
    longjmp(weg, 1);
}

// Der zweite Sektor der Reihen: FC00 und FE00 unterscheiden sich in einem einzigen Adressbit
#define ZWEITER 0xFC00u

// Alter Inhalt im Chip, neuer in soll[]: Sektor 0x9000 und ZWEITER sind verschieden, FE00–FFFF bleibt immer gleich
static void anfang(void)
{
    verstoesse = 0;
    sim_ausfall = ausfall;
    sim_grundwerte();
    for (uint32_t i = 0; i < sizeof alt; i++) alt[i] = (uint8_t)(i * 7 ^ i >> 5 ^ 0x5A);
    memset(&alt[0x7000], 0xFF, 0xC00);
    memcpy(&alt[0x7F7C], (const uint8_t[]){0xFF, 0xFF, 0xFF, 0xFE}, 4);
    memset(&alt[0x7F78], 0xFF, 4);
    memcpy(soll, alt, sizeof soll);
    for (uint32_t i = 0; i < 512; i++) soll[0x1000 + i] = (uint8_t)(i * 5 + 1);
    memset(&soll[0x1010], 0xFF, 480);  // wenige Phrasen, damit die Reihen kurz bleiben
    for (uint32_t i = 0x7C00; i < 0x7E00; i++) soll[i] = i >= 0x7DF0 ? (uint8_t)(i * 3) : 0xFF;
    memcpy(sim_flash, alt, sizeof alt);
    for (uint32_t i = 0; i < 256; i++) sim_eeprom[i] = (uint8_t)(255 - i);
}

static void einschalten(void)
{
    verstoesse += sim_verstoesse();
    E.bruecke = true;
    sim_einschalten();
    sb_start(&s, false);
    E.bruecke = false;
}

static bool verbinden(void)
{
    sb_verbinden(&s, &f);
    return f.ergebnis == BDM_OK && f.urteil == BDM_OFFEN;
}

static sb_ergebnis_t sektor(uint16_t adresse)
{
    memcpy(s.soll, &soll[adresse - 0x8000u], SB_SEKTOR);
    return sb_sektor(&s, adresse, adresse == ZWEITER ? 0x1F8 : 0x000);
}

static bool bereit_machen(void)
{
    einschalten();
    return verbinden() && sb_freigeben(&s, E.uuid) == SB_OK;
}

// Inhalt richtig und nirgends abgebrochene Zellen
static bool fertig_ist(void)
{
    for (uint32_t i = 0; i < sizeof sim_schwach; i++)
        if (sim_schwach[i]) return false;
    for (uint32_t i = 0; i < sizeof sim_schwach_ee; i++)
        if (sim_schwach_ee[i]) return false;
    return memcmp(sim_flash, soll, sizeof soll) == 0;
}

static uint32_t alle_verstoesse(void)
{
    sim_ruhe();
    return verstoesse + sim_verstoesse();
}

// ------------------------------------------------------------------ Fälle

static void fall_takt(void)
{
    for (uint32_t khz = 4000; khz <= 12000; khz += 5) {
        const uint32_t n = sb_fdiv((uint32_t)(240000.0 * 128 / khz + 0.5));
        for (int p = -2; p <= 2; p += 2) {
            const double fclk = khz / 1000.0 * (1 + p / 100.0) / (n + 1);
            WAHR(fclk <= 1.0505 && fclk >= 0.78, "%u kHz %+d %%: FDIV %u, %.3f MHz", khz, p, n, fclk);
        }
        const double genau = khz / 1000.0 / (n + 1);
        WAHR(genau >= 0.8 && genau <= 1.05, "%u kHz: %.3f MHz", khz, genau);
        const uint32_t tabelle = (uint32_t)((khz - 601) / 1000);  // RM Tab. 4-7: FDIV = n für (n+0,6; n+1,6] MHz
        WAHR(n == tabelle || n == tabelle + 1, "%u kHz: %u, Tabelle %u", khz, n, tabelle);
    }
}

static void fall_schreiben(void)
{
    for (int i = 0; i < 9; i++) {
        anfang();
        E.takt_hz = 4.1e6 + i * 0.97e6;
        E.phase = (uint32_t)i + 1;
        for (uint32_t k = 0; k < 512; k++) soll[0x1000 + k] = (uint8_t)(k * 5 + 1);
        WAHR(bereit_machen(), "%.2f MHz: %d/%d", E.takt_hz / 1e6, f.ergebnis, f.urteil);
        const double t0 = sim_zeit_us();
        WAHR(sektor(0x9000) == SB_OK, "bdm %d", s.bdm);
        const double ms = (sim_zeit_us() - t0) / 1000;
        if (i == 4) printf("  ein voller Sektor bei %.1f MHz: %.0f ms\n", E.takt_hz / 1e6, ms);
        WAHR(B.loeschungen == 1 && B.programmierungen == 64);
        WAHR(sektor(ZWEITER) == SB_OK);
        WAHR(fertig_ist() && s.zustand == SB_Z_FREI);
        uint8_t w[4];
        WAHR(sb_abschluss(&s, &w[0], &w[1], &w[2], &w[3]) == SB_OK);
        WAHR(w[0] == 0x80 && w[1] == 0 && w[2] == 0xFE && w[3] == 0xC8);
        WAHR(alle_verstoesse() == 0, "%u", alle_verstoesse());
        WAHR(sektor(0x9000) == SB_ZUSTAND);
    }
    // Ein Takt, der um 2 % wegläuft, ändert am Ergebnis nichts
    for (uint32_t ab = 400; ab < 1500; ab += 150)
        for (int p = -1; p <= 1; p += 2) {
            anfang();
            E.takt_hz = 8.23e6;  // knapp unter der Grenze zum nächsten Teiler
            E.drift = 1 + 0.02 * p;
            E.drift_ab = ab;
            WAHR(bereit_machen());
            WAHR(sektor(0x9000) == SB_OK && sektor(ZWEITER) == SB_OK);
            WAHR(fertig_ist() && alle_verstoesse() == 0, "Drift ab %u: %u/%u", ab, B.takt_zu_hoch, B.takt_zu_niedrig);
        }
    // Ein Chip, der länger braucht als im Datenblatt
    anfang();
    E.langsam = 2.5;
    WAHR(bereit_machen() && sektor(0x9000) == SB_OK && sektor(ZWEITER) == SB_OK && fertig_ist() && alle_verstoesse() == 0);
    WAHR(s.versuche == 1 && B.loeschungen == 2);  // abgewartet, nicht noch einmal versucht
    // 8 % sind zu viel: Vor dem nächsten Sektor ist Schluss
    anfang();
    WAHR(bereit_machen());
    E.drift = 1.08;
    E.drift_ab = B.befehle + 1;
    uint8_t w;
    sb_lesen(&s, 0x9000, 1, &w);
    WAHR(sektor(0x9000) != SB_OK && B.loeschungen == 0 && memcmp(sim_flash, alt, sizeof alt) == 0);
}

// FE00–FFFF: kein Weg führt dorthin, und träfe doch etwas den Sektor, fällt es auf, solange der Chip noch Strom hat
static void fall_letzter(void)
{
    anfang();
    WAHR(bereit_machen());
    const uint32_t befehle = B.befehle;
    for (uint32_t a = 0; a <= 0xFFFF; a++) {
        memset(s.soll, 0xFF, sizeof s.soll);
        if (a >= SB_LETZTER || a < 0x8000 || a % 512) WAHR(sb_sektor(&s, (uint16_t)a, SB_KEINE_PHRASE) == SB_VERBOTEN, "%04X", a);
    }
    WAHR(sektor(SB_LETZTER) == SB_VERBOTEN);
    WAHR(sb_sektor(&s, 0x9000, 4) == SB_VERBOTEN && sb_sektor(&s, 0x9000, 0x200) == SB_VERBOTEN);
    WAHR(B.befehle == befehle);  // nicht einmal gemessen
    // Die Schranke direkt vor dem Flash-Controller, ohne die darüber
    static const uint8_t w[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    for (uint32_t a = 0xFE00; a <= 0xFFFF; a += 4) {
        WAHR(nvm(&s, NVM_FLASH_SEKTOR, (uint16_t)a, NULL, 0) == SB_VERBOTEN, "%04X", a);
        WAHR(nvm(&s, NVM_FLASH_PROGRAMMIEREN, (uint16_t)a, w, 4) == SB_VERBOTEN, "%04X", a);
        WAHR(nvm(&s, NVM_EEPROM_SEKTOR, (uint16_t)a, NULL, 0) == SB_VERBOTEN, "%04X", a);
        WAHR(nvm(&s, NVM_EEPROM_PROGRAMMIEREN, (uint16_t)a, w, 2) == SB_VERBOTEN, "%04X", a);
    }
    WAHR(nvm(&s, NVM_FLASH_SEKTOR, 0x3100, NULL, 0) == SB_VERBOTEN && nvm(&s, NVM_EEPROM_SEKTOR, 0x3200, NULL, 0) == SB_VERBOTEN);
    WAHR(B.schreibbefehle == 0 || B.starts == 0);
    WAHR(B.starts == 0 && alle_verstoesse() == 0 && memcmp(sim_flash, alt, sizeof alt) == 0);

    // Zur Probe trifft ein Löschen doch FE00: einmal (der zweite Anlauf gelingt) und immer
    for (int immer = 0; immer < 2; immer++)
        for (int eeprom = 0; eeprom < 2; eeprom++) {
            anfang();
            WAHR(bereit_machen());
            uint8_t m[4];
            if (eeprom) {
                sim_flash[0x7F7F] = 0xFF;
                const uint8_t neu[2] = {1, 2};
                if (immer) E.prog_still = 1, E.anzahl = 1000;
                WAHR(sb_eeprom(&s, 0, neu, 2) == SB_FSEC && s.zustand == SB_Z_FEHLER);
            } else {
                E.daneben = 1;
                E.anzahl = immer ? 1000 : 1;
                WAHR(sektor(0x9000) == SB_FSEC && s.zustand == SB_Z_FEHLER);
            }
            // Neu verbinden: Der Chip ist noch offen, sein Flash nicht mehr. Das ist nicht „offen“ und nicht „gesperrt“
            WAHR(!verbinden() && f.ergebnis == BDM_OK && f.urteil == BDM_UNKLAR, "%d/%d", f.ergebnis, f.urteil);
            WAHR(f.n_nvfsec > 0 && (f.fsec[0] & 3) == 2 && (f.nvfsec[0] & 3) == 3);
            WAHR(sb_freigeben(&s, E.uuid) == SB_ZUSTAND && sb_abschluss(&s, &m[0], &m[1], &m[2], &m[3]) == SB_ZUSTAND);
        }
    anfang();
    WAHR(bereit_machen());
    sim_flash[0x7F7F] = 0xFF;
    uint8_t m[4];
    WAHR(sb_abschluss(&s, &m[0], &m[1], &m[2], &m[3]) == SB_FSEC && s.zustand == SB_Z_FEHLER);
}

static volatile uint32_t lauf_starts;

// Schreibt die zwei Sektoren. true = durchgelaufen, false = ausgefallen
static bool lauf(void)
{
    if (setjmp(weg)) return false;
    const bool ok = sektor(0x9000) == SB_OK && sektor(ZWEITER) == SB_OK;
    lauf_starts = B.starts;
    WAHR(ok);
    return true;
}

static void fall_strom(void)
{
    anfang();
    WAHR(bereit_machen() && lauf());
    const uint32_t n = lauf_starts;
    uint32_t geheilt = 0;
    for (uint32_t start = 1; start <= n; start++)
        for (uint32_t phase = 0; phase < 3; phase++)
            for (uint32_t z = 1; z <= (phase == 1 ? 6u : 1u); z++) {
                anfang();
                E.phase = z;
                WAHR(bereit_machen());
                E.strom_start = start;
                E.strom_phase = phase;
                WAHR(!lauf() && strom_weg);
                E.strom_start = 0;
                einschalten();
                WAHR(verbinden(), "Start %u/%u: Urteil %d", start, phase, f.urteil);
                // Wie das Skript zuerst alles lesen: Dabei melden die abgebrochenen Zellen Lesefehler
                uint8_t w[4], puffer[128];
                for (uint16_t i = 0; i < 512; i = (uint16_t)(i + 128))
                    WAHR(sb_lesen(&s, (uint16_t)(0x9000 + i), 128, puffer) == BDM_OK);
                WAHR(sb_freigeben(&s, E.uuid) == SB_OK && lauf());
                WAHR(fertig_ist(), "Start %u/%u", start, phase);
                WAHR(sb_abschluss(&s, &w[0], &w[1], &w[2], &w[3]) == SB_OK && w[1] == 0, "Start %u/%u: FERSTAT %02X", start, phase, w[1]);
                geheilt++;
                WAHR(alle_verstoesse() == 0, "Start %u/%u: doppelt %u", start, phase, B.doppelt_programmiert);
            }
    printf("  Stromausfall an %u Stellen: jedes Mal offen und fortgesetzt\n", geheilt);
}

static void fall_esp(void)
{
    anfang();
    WAHR(bereit_machen() && lauf());
    const uint32_t n = lauf_starts;
    for (uint32_t start = 1; start <= n; start++)
        for (uint32_t phase = 0; phase < 3; phase++) {
            anfang();
            WAHR(bereit_machen());
            E.esp_start = start;
            E.esp_phase = phase;
            WAHR(!lauf() && !strom_weg);
            E.esp_start = 0;
            sim_esp_weg();
            sb_start(&s, true);  // der Zero startet neu, der Chip hat noch Strom und macht den Befehl fertig
            WAHR(verbinden() && s.warm, "Start %u/%u: %d/%d", start, phase, f.ergebnis, f.urteil);
            WAHR(sb_freigeben(&s, E.uuid) == SB_OK);
            WAHR(lauf() && fertig_ist(), "Start %u/%u", start, phase);
            WAHR(alle_verstoesse() == 0, "Start %u/%u: doppelt %u", start, phase, B.doppelt_programmiert);
        }
    // Dasselbe nach jedem 7. BDC-Befehl, also auch mitten in einer Befehlsfolge
    anfang();
    WAHR(bereit_machen());
    const uint32_t erster = B.befehle;
    WAHR(lauf());
    const uint32_t letzter = B.befehle;
    for (uint32_t b = erster + 1; b < letzter; b += 7) {
        anfang();
        E.esp_befehl = b;
        WAHR(bereit_machen());
        WAHR(!lauf());
        E.esp_befehl = 0;
        sim_esp_weg();
        sb_start(&s, true);
        WAHR(verbinden() && sb_freigeben(&s, E.uuid) == SB_OK, "Befehl %u: %d/%d", b, f.ergebnis, f.urteil);
        WAHR(lauf() && fertig_ist() && alle_verstoesse() == 0, "Befehl %u", b);
    }
}

static void fall_gesperrt(void)
{
    static const uint8_t fsec[] = {0xFF, 0xFC, 0xFD, 0x00, 0x7F};
    for (uint32_t i = 0; i < sizeof fsec; i++) {
        anfang();
        sim_flash[0x7F7F] = fsec[i];
        memcpy(alt, sim_flash, sizeof alt);
        einschalten();
        WAHR(!verbinden() && f.urteil == BDM_GESPERRT && s.zustand == SB_Z_GESPERRT, "%d/%d", f.ergebnis, f.urteil);
        uint8_t w[4];
        WAHR(sb_freigeben(&s, E.uuid) == SB_ZUSTAND && sektor(0x9000) == SB_ZUSTAND && sektor(SB_LETZTER) == SB_ZUSTAND);
        WAHR(sb_eeprom(&s, 0, alt, 2) == SB_ZUSTAND && sb_abschluss(&s, &w[0], &w[1], &w[2], &w[3]) == SB_ZUSTAND);
        WAHR(sb_lesen(&s, 0x8000, 1, w) == BDM_ZUSTAND);
        sb_verbinden(&s, &f);
        WAHR(f.ergebnis == BDM_ZUSTAND);
        WAHR(B.schreibbefehle == 0 && B.starts == 0 && alle_verstoesse() == 0);
        WAHR(memcmp(sim_flash, alt, sizeof alt) == 0);
    }
}

static void fall_chip(void)
{
    // fremde Chipnummer, ein Bit daneben
    for (int i = 0; i < 64; i += 9) {
        anfang();
        einschalten();
        WAHR(verbinden() && memcmp(s.uuid, E.uuid, 8) == 0);
        uint8_t u[8];
        memcpy(u, E.uuid, 8);
        u[i / 8] ^= (uint8_t)(1 << i % 8);
        WAHR(sb_freigeben(&s, u) == SB_KENNUNG && s.zustand == SB_Z_FEHLER);
        WAHR(sektor(0x9000) == SB_ZUSTAND && B.schreibbefehle == 0 && alle_verstoesse() == 0);
    }
    // ohne Freigabe kein Schreiben
    anfang();
    einschalten();
    WAHR(sb_freigeben(&s, E.uuid) == SB_ZUSTAND);
    WAHR(verbinden() && sektor(0x9000) == SB_ZUSTAND && B.schreibbefehle == 0);
    // Chip läuft (ohne Brücke gestartet), hat keine Spannung oder die Brücke steckt noch
    for (int i = 0; i < 3; i++) {
        anfang();
        E.bruecke = i == 2;
        E.ohne_spannung = i == 1;
        sim_einschalten();
        sb_start(&s, i == 0);
        WAHR(!verbinden() && f.ergebnis == (i == 0 ? BDM_STATUSFEHLER : BDM_LEITUNG_LOW), "%d: %d", i, f.ergebnis);
        WAHR(i != 0 || f.urteil == BDM_LAEUFT);
        WAHR(B.schreibbefehle == 0 && alle_verstoesse() == 0);
        if (i == 2) {  // Brücke jetzt ziehen, ohne neuen Einstieg
            E.bruecke = false;
            WAHR(verbinden());
        }
    }
    // Der Chip startet mittendrin neu: kein Schreibbefehl mehr, sobald der Status nicht stimmt
    anfang();
    WAHR(bereit_machen());
    E.bruecke = false;
    sim_einschalten();
    WAHR(sektor(0x9000) != SB_OK && B.schreibbefehle == 0 && s.zustand == SB_Z_FEHLER);
}

static void fall_schutz(void)
{
    static const struct { uint8_t fprot, eeprot; bool flash; } p[] = {
        {0x7F, 0xFF, true}, {0xDF, 0xFF, true}, {0xFB, 0xFF, true}, {0xFF, 0x7F, false}, {0xFF, 0x00, false}};
    for (uint32_t i = 0; i < sizeof p / sizeof p[0]; i++)
        for (int loesbar = 0; loesbar < 2; loesbar++) {
            anfang();
            sim_flash[0x7F7C] = alt[0x7F7C] = soll[0x7F7C] = p[i].fprot;
            sim_flash[0x7F7D] = alt[0x7F7D] = soll[0x7F7D] = p[i].eeprot;
            E.schutz_loesbar = loesbar;
            einschalten();
            WAHR(verbinden());
            const sb_ergebnis_t e = sb_freigeben(&s, E.uuid);
            if (loesbar) {
                WAHR(e == SB_OK && lauf() && fertig_ist());
                const uint8_t w[2] = {1, 2};
                WAHR(sb_eeprom(&s, 0, w, 2) == SB_OK && sim_eeprom[0] == 1 && sim_eeprom[1] == 2);
            } else {
                WAHR(e == SB_SCHUTZ && sektor(0x9000) == SB_ZUSTAND, "%d", e);
                WAHR(B.starts == 0 && memcmp(sim_flash, alt, sizeof alt) == 0);
            }
            WAHR(alle_verstoesse() == 0);
        }
}

static void fall_flashfehler(void)
{
    anfang();
    WAHR(bereit_machen() && lauf());
    const uint32_t starts = lauf_starts, progs = B.programmierungen, loesch = B.loeschungen;
    for (int art = 0; art < 5; art++) {
        const uint32_t n = art == 2 ? loesch : art == 3 ? starts : progs;
        for (uint32_t i = 1; i <= n; i++)
            for (int dauerhaft = 0; dauerhaft < 2; dauerhaft++) {
                anfang();
                if (art == 0) E.prog_fehler = i;
                if (art == 1) E.prog_still = i;
                if (art == 2) E.loesch_fehler = i;
                if (art == 3) E.haengt = i;
                if (art == 4) E.prog_schwach = i;
                E.anzahl = dauerhaft ? 1000000 : 1;
                WAHR(bereit_machen());
                sb_ergebnis_t e = sektor(0x9000);
                if (e == SB_OK) e = sektor(ZWEITER);
                if (art == 3) {  // ein hängender Befehl endet nur mit dem Strom
                    WAHR(e == SB_HAENGT && s.zustand == SB_Z_FEHLER, "%u: %d", i, e);
                } else if (!dauerhaft) {
                    WAHR(e == SB_OK && fertig_ist(), "Art %d, %u: %d", art, i, e);
                } else {
                    WAHR(e != SB_OK && s.zustand == SB_Z_FEHLER, "Art %d, %u: %d", art, i, e);
                    WAHR(B.loeschungen <= 4, "%u", B.loeschungen);
                }
                WAHR((sim_flash[0x7F7F] & 3) == 2);
                WAHR(alle_verstoesse() == 0, "Art %d, %u: %u", art, i, B.doppelt_programmiert);
            }
    }
}

// Die Leitung wird gestört: Der ESP merkt es am Pegel und bricht ab oder wiederholt.
static void fall_leitung(void)
{
    anfang();
    WAHR(bereit_machen());
    WAHR(lauf());
    const uint32_t befehle = B.befehle;
    uint32_t ok = 0, neu = 0;
    for (uint32_t i = 0; i < 400; i++) {
        anfang();
        E.phase = i + 1;
        WAHR(bereit_machen());
        E.stoer_befehl = 400 + i * 2654435761u % (befehle - 300);
        E.stoer_flanke = 1 + (i * 2246822519u >> 16) % 40;
        E.stoer_anzahl = i % 3 == 2 ? 16 : i % 3 == 1 ? 6 : 1;  // sechs heilt ein neuer Anlauf am Sektor, sechzehn nicht
        sb_ergebnis_t e = sektor(0x9000);
        for (int k = 0; k < 16 && e != SB_OK; k++) {
            neu++;
            if (!verbinden() || sb_freigeben(&s, E.uuid) != SB_OK) continue;
            e = sektor(0x9000);
        }
        e = sektor(ZWEITER);
        for (int k = 0; k < 16 && e != SB_OK; k++) {
            neu++;
            if (verbinden() && sb_freigeben(&s, E.uuid) == SB_OK) e = sektor(ZWEITER);
        }
        WAHR(e == SB_OK && fertig_ist(), "%u: Befehl %u, Flanke %u: %d", i, E.stoer_befehl, E.stoer_flanke, e);
        ok += s.b.wiederholt > 0;
        // Eine gestörte 1 darf den Chip in den nächsten Befehl bringen, aber nie zu einem fremden Flash-Befehl
        WAHR(B.massenloeschen + B.einmalfeld + B.flash_befehl_fremd + B.doppelt_programmiert + B.verbotenes_register +
                 B.lesen_im_betrieb + B.schreiben_im_betrieb + B.takt_zu_hoch + B.takt_zu_niedrig == 0, "%u", i);
    }
    // Direkt nach dem letzten Bit des Werts bleibt die Leitung low: Der Chip hat den Befehl schon, der ESP sieht einen
    // Fehler. War es der Start, darf er nicht wiederholt werden.
    for (uint32_t b = 1; b < 160; b++) {
        anfang();
        WAHR(bereit_machen());
        E.stoer_befehl = B.befehle + b;
        E.stoer_flanke = 32;
        E.stoer_dauer = 40;
        const sb_ergebnis_t e = sektor(0x9000);
        WAHR(e == SB_OK && memcmp(&sim_flash[0x1000], &soll[0x1000], 512) == 0, "Befehl %u: %d", b, e);
        WAHR(B.schreiben_im_betrieb + B.lesen_im_betrieb + B.doppelt_programmiert == 0, "Befehl %u", b);
    }
    WAHR(ok > 100 && neu > 20, "%u/%u", ok, neu);
    printf("  400 gestörte Läufe, %u-mal wiederholt, %u-mal neu verbunden\n", ok, neu);
}

// Der Chip versteht ein Bit anders, und der ESP merkt an der Leitung nichts. Nie alles löschen, nie ein fremder Sektor,
// nie „OK“ bei falschem Inhalt.
static void fall_kippen(void)
{
    anfang();
    WAHR(bereit_machen());
    const uint32_t vor = B.schreibbefehle;
    WAHR(lauf());
    const uint32_t nach = B.schreibbefehle;
    uint32_t gemerkt = 0;
    for (uint32_t n = vor + 1; n <= nach; n++)
        for (uint32_t bit = 0; bit < 24; bit++) {
            if ((n * 5 + bit) % 6) continue;
            anfang();
            WAHR(bereit_machen());
            E.kipp_nr = n;
            if (bit < 8) E.kipp_wert = 1u << bit;
            else E.kipp_adresse = 1u << (bit - 8);
            const sb_ergebnis_t a = sektor(0x9000);
            const sb_ergebnis_t e = a == SB_OK ? sektor(ZWEITER) : a;
            gemerkt += e != SB_OK;
            WAHR(B.massenloeschen + B.einmalfeld + B.flash_befehl_fremd + B.doppelt_programmiert == 0, "%u/%u", n, bit);
            WAHR(B.takt_zu_niedrig + B.takt_zu_hoch == 0, "%u/%u", n, bit);
            WAHR(e != SB_OK || fertig_ist(), "%u/%u: OK trotz falschem Inhalt", n, bit);
            // alles außer den zwei Sektoren ist unberührt
            WAHR(memcmp(sim_flash, alt, 0x1000) == 0 && memcmp(&sim_flash[0x1200], &alt[0x1200], ZWEITER - 0x9200) == 0, "%u/%u", n, bit);
            WAHR(B.letzter_sektor == 0 && memcmp(&sim_flash[0x7E00], &alt[0x7E00], 512) == 0, "%u/%u: FE00 getroffen", n, bit);
        }
    printf("  %u gekippte Schreibbefehle, %u-mal mit Fehler beendet, sonst geheilt\n", nach - vor, gemerkt);
}

// Der gefährlichste Kippfehler: Bei der Adresse des zweiten Sektors wird im Chip aus FC ein FE. Jeder Schreibbefehl an ihn
// einmal mit genau diesem Bit. Nur das Zurücklesen vor dem Start steht dazwischen.
static void fall_nachbar(void)
{
    anfang();
    WAHR(bereit_machen() && sektor(0x9000) == SB_OK);
    const uint32_t vor = B.schreibbefehle;
    WAHR(sektor(ZWEITER) == SB_OK);
    const uint32_t nach = B.schreibbefehle;
    uint32_t geladen = 0;
    for (uint32_t n = vor + 1; n <= nach; n++) {
        anfang();
        WAHR(bereit_machen() && sektor(0x9000) == SB_OK);
        E.kipp_nr = n;
        E.kipp_wert = 0x02;
        const uint32_t starts = B.starts;
        const sb_ergebnis_t e = sektor(ZWEITER);
        WAHR(B.letzter_sektor == 0 && memcmp(&sim_flash[0x7E00], &alt[0x7E00], 512) == 0, "Schreibbefehl %u: FE00 getroffen", n);
        WAHR(e != SB_OK || fertig_ist(), "Schreibbefehl %u", n);
        geladen += B.kipp_fe00;
        WAHR(B.starts > starts || e != SB_OK, "Schreibbefehl %u", n);
    }
    WAHR(geladen >= 2, "%u", geladen);  // mindestens beim Löschen und bei einer Phrase stand wirklich FE im Chip
    printf("  %u Schreibbefehle mit gekipptem Bit, %u-mal stand eine Adresse ab FE00 im Chip, nie gestartet\n", nach - vor, geladen);
}

static void fall_eeprom(void)
{
    anfang();
    WAHR(bereit_machen());
    uint8_t w[256];
    for (int i = 0; i < 256; i++) w[i] = (uint8_t)(i % 16 < 8 ? 255 - i : i % 3 == 0 ? 0xFF : i * 9);
    WAHR(sb_eeprom(&s, 0, w, 128) == SB_OK && sb_eeprom(&s, 128, &w[128], 128) == SB_OK);
    WAHR(memcmp(sim_eeprom, w, 256) == 0 && B.loeschungen == 128, "%u", B.loeschungen);
    WAHR(sb_eeprom(&s, 0, w, 256) == SB_OK && B.loeschungen == 256);  // auch wenn es schon passt, siehe unten: schwache Zellen
    WAHR(memcmp(sim_eeprom, w, 256) == 0);
    WAHR(sb_eeprom(&s, 1, w, 2) == SB_VERBOTEN && sb_eeprom(&s, 0, w, 3) == SB_VERBOTEN);
    WAHR(sb_eeprom(&s, 254, w, 4) == SB_VERBOTEN && sb_eeprom(&s, 0, w, 0) == SB_VERBOTEN);
    WAHR(memcmp(sim_flash, alt, sizeof alt) == 0 && alle_verstoesse() == 0);
    const uint32_t n = B.starts / 2;
    // Abbruch über den ganzen Lauf verteilt, abwechselnd beim Löschen und beim Schreiben, danach noch einmal
    for (uint32_t start = 1; start <= n; start += 9)
        for (uint32_t phase = 0; phase < 3; phase++) {
            anfang();
            WAHR(bereit_machen());
            E.strom_start = start;
            E.strom_phase = phase;
            if (!setjmp(weg)) {
                (void)sb_eeprom(&s, 0, w, 256);
                WAHR(false, "Start %u nicht erreicht", start);
            }
            E.strom_start = 0;
            WAHR(bereit_machen() && sb_eeprom(&s, 0, w, 256) == SB_OK);
            WAHR(memcmp(sim_eeprom, w, 256) == 0 && memcmp(sim_flash, alt, sizeof alt) == 0 && alle_verstoesse() == 0);
            for (uint32_t i = 0; i < sizeof sim_schwach_ee; i++) WAHR(!sim_schwach_ee[i], "Start %u/%u: %u", start, phase, i);
        }
    for (int art = 0; art < 4; art++)
        for (int dauerhaft = 0; dauerhaft < 2; dauerhaft++) {
            anfang();
            if (art == 0) E.prog_fehler = 3;
            if (art == 1) E.prog_still = 3;
            if (art == 2) E.loesch_fehler = 3;
            if (art == 3) E.prog_schwach = 3;
            E.anzahl = dauerhaft ? 1000 : 1;
            WAHR(bereit_machen());
            const sb_ergebnis_t e = sb_eeprom(&s, 0, w, 256);
            WAHR(dauerhaft ? e == SB_VERGLEICH : e == SB_OK && memcmp(sim_eeprom, w, 256) == 0, "%d: %d", art, e);
            for (uint32_t i = 0; !dauerhaft && i < sizeof sim_schwach_ee; i++) WAHR(!sim_schwach_ee[i], "%d: %u", art, i);
            WAHR(alle_verstoesse() == 0);
        }
}

// ------------------------------------------------------------------ Dienst

static sb_dienst_t d;
static unsigned nr;
static char anfrage[SB_ANFRAGE_MAX + 40];

static const char *fragen(const char *kennung, const char *befehl)
{
    char t[SB_ANFRAGE_MAX + 20];
    snprintf(t, sizeof t, ":%u %s %s", ++nr, kennung, befehl);
    snprintf(anfrage, sizeof anfrage, "%s*%04X", t, sb_crc(t, strlen(t)));
    const char *a = sb_dienst_zeile(&d, anfrage);
    const char *stern = a ? strrchr(a, '*') : NULL;
    WAHR(stern && strtoul(stern + 1, NULL, 16) == sb_crc(a, (size_t)(stern - a)), "%s", a ? a : "nichts");
    return a ? a : "";
}

static bool ist(const char *antwort, const char *ergebnis)
{
    char t[80];
    const int n = snprintf(t, sizeof t, "=%u 0BADCAFE %s", nr, ergebnis);
    return strncmp(antwort, t, (size_t)n) == 0 && (antwort[n] == ' ' || antwort[n] == '*');
}

static void daten_senden(uint16_t adresse, uint32_t bis)
{
    for (uint32_t v = 0; v < bis; v += 128) {
        char t[300];
        int n = snprintf(t, sizeof t, "DATEN %X ", v);
        for (uint32_t i = 0; i < 128; i++) n += snprintf(t + n, sizeof t - (size_t)n, "%02X", soll[adresse - 0x8000u + v + i]);
        WAHR(ist(fragen("0BADCAFE", t), "OK"));
    }
}

static void fall_dienst(void)
{
    anfang();
    E.bruecke = true;
    sim_einschalten();
    E.bruecke = false;
    sb_dienst_start(&d, 0x0BADCAFE, "mac=00:00:00:00:00:00 pin=10 grund=TEST", false);
    const char *a = fragen("00000000", "HALLO");
    WAHR(ist(a, "OK") && strstr(a, "version=S2") && strstr(a, "zustand=HALTEN"), "%s", a);
    WAHR(strstr(fragen("12345678", "VERBINDEN"), " NEUSTART"));
    WAHR(ist(fragen("0BADCAFE", "SEKTOR 9000 0000 -"), "VERBOTEN"));
    a = fragen("0BADCAFE", "VERBINDEN");
    WAHR(ist(a, "OK") && strstr(a, "urteil=OFFEN") && strstr(a, "uuid=1122334455667788"), "%s", a);
    WAHR(ist(fragen("0BADCAFE", "FREIGABE 112233445566778"), "VERBOTEN"));
    WAHR(ist(fragen("0BADCAFE", "FREIGABE 11223344556677880"), "VERBOTEN"));
    WAHR(B.schreibbefehle == 0);
    a = fragen("0BADCAFE", "FREIGABE 1122334455667788");
    WAHR(ist(a, "OK") && strstr(a, "fdiv=07") && strstr(a, "fprot=FF"), "%s", a);

    char t[64];
    const uint16_t summe = sb_crc(&soll[0x1000], 512);
    snprintf(t, sizeof t, "SEKTOR 9000 %04X 0", summe);
    const uint32_t starts = B.starts;
    daten_senden(0x9000, 384);
    WAHR(ist(fragen("0BADCAFE", t), "VERBOTEN"));  // letztes Viertel fehlt
    daten_senden(0x9000, 512);
    snprintf(t, sizeof t, "SEKTOR 9000 %04X 0", summe ^ 1);
    WAHR(ist(fragen("0BADCAFE", t), "VERBOTEN") && B.starts == starts);
    snprintf(t, sizeof t, "SEKTOR 9000 %04X 0", summe);
    a = fragen("0BADCAFE", t);
    WAHR(ist(a, "OK") && strstr(a, "versuche=1") && strstr(a, "geloescht=1"), "%s", a);
    WAHR(memcmp(&sim_flash[0x1000], &soll[0x1000], 512) == 0);
    // Wiederholte Anfrage: dieselbe Antwort, kein zweites Löschen
    char merken[SB_ANTWORT_MAX];
    snprintf(merken, sizeof merken, "%s", a);
    const uint32_t loesch = B.loeschungen;
    for (int i = 0; i < 3; i++) WAHR(strcmp(sb_dienst_zeile(&d, anfrage), merken) == 0 && B.loeschungen == loesch);
    // Der Puffer gilt nur für einen Sektor
    snprintf(t, sizeof t, "SEKTOR 9200 %04X -", summe);
    WAHR(ist(fragen("0BADCAFE", t), "VERBOTEN") && B.loeschungen == loesch);
    // Gestörte Zeile
    anfrage[9] ^= 2;
    WAHR(strstr(sb_dienst_zeile(&d, anfrage), "PRUEFSUMME"));

    daten_senden(SB_LETZTER, 512);
    snprintf(t, sizeof t, "SEKTOR FE00 %04X 1F8", sb_crc(&soll[0x7E00], 512));
    WAHR(ist(fragen("0BADCAFE", t), "VERBOTEN") && B.loeschungen == loesch);
    daten_senden(ZWEITER, 512);
    snprintf(t, sizeof t, "SEKTOR %X %04X 1F8", ZWEITER, sb_crc(&soll[ZWEITER - 0x8000], 512));
    WAHR(ist(fragen("0BADCAFE", t), "OK"));
    WAHR(fertig_ist());
    WAHR(ist(fragen("0BADCAFE", "EEPROM 10 0102AAFF"), "OK") && sim_eeprom[0x11] == 2 && sim_eeprom[0x13] == 0xFF);
    WAHR(ist(fragen("0BADCAFE", "EEPROM 10 010"), "VERBOTEN") && ist(fragen("0BADCAFE", "EEPROM FF 0102"), "VERBOTEN"));
    a = fragen("0BADCAFE", "BLOCK F 7F70 128");
    WAHR(ist(a, "OK") && strstr(a, "daten="));
    WAHR(ist(fragen("0BADCAFE", "BLOCK F 7FF0 32"), "VERBOTEN") && ist(fragen("0BADCAFE", "BLOCK X 0 1"), "VERBOTEN"));
    WAHR(ist(fragen("0BADCAFE", "BLOCK E 0 128"), "OK"));
    a = fragen("0BADCAFE", "REGISTER");
    WAHR(ist(a, "OK") && strstr(a, "r30FF=8888"));
    WAHR(ist(fragen("0BADCAFE", "LEITUNG"), "ZUSTAND") && ist(fragen("0BADCAFE", "LOESCHEN"), "UNBEKANNT"));
    a = fragen("0BADCAFE", "ABSCHLUSS");
    WAHR(ist(a, "OK") && strstr(a, "nvfsec=FE") && strstr(a, "ferstat=00"), "%s", a);
    WAHR(ist(fragen("0BADCAFE", "FREIGABE 1122334455667788"), "ZUSTAND"));
    WAHR(alle_verstoesse() == 0);
}

// ------------------------------------------------------------------

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*f)(void); } FAELLE[] = {
        {"takt", fall_takt},         {"schreiben", fall_schreiben},       {"letzter", fall_letzter},
        {"strom", fall_strom},       {"esp", fall_esp},                   {"gesperrt", fall_gesperrt},
        {"chip", fall_chip},         {"schutz", fall_schutz},             {"flashfehler", fall_flashfehler},
        {"leitung", fall_leitung},   {"kippen", fall_kippen},             {"nachbar", fall_nachbar},
        {"eeprom", fall_eeprom},     {"dienst", fall_dienst},
    };
    int gelaufen = 0;
    if (argc > 1 && strcmp(argv[1], "-1") == 0) {
        nur_erster = true;
        argc--;
        argv++;
    }
    for (size_t i = 0; i < sizeof FAELLE / sizeof FAELLE[0]; i++) {
        bool will = argc < 2;
        for (int k = 1; k < argc; k++) will |= strcmp(argv[k], FAELLE[i].name) == 0;
        if (!will) continue;
        fall = FAELLE[i].name;
        const int vorher = fehler;
        FAELLE[i].f();
        gelaufen++;
        printf("%s %s\n", fehler == vorher ? "gut " : "ROT ", fall);
    }
    printf("%d Fälle, %d Prüfungen, %d Fehler\n", gelaufen, gesamt, fehler);
    return gelaufen == 0 ? 64 : fehler != 0;
}
