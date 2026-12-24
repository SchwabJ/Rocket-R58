// Kern und Dienst der Schutzprobe gegen den nachgebildeten Chip. Maßstab ist, wie das Modell eingestellt ist, nie die Meldung
// des Kerns. Aufruf: probe_test [-1] [Fall …]
#include "../kern/probe_kern.c"

#include <stdio.h>
#include <stdlib.h>

#include "probe_dienst.h"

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

static sp_t p;
static bdm_befund_t f;

static sp_ergebnis_t verbinden(void)
{
    E.bruecke = true;
    sim_einschalten();
    sp_start(&p, false);
    E.bruecke = false;
    return sp_verbinden(&p, &f);
}

static sp_ergebnis_t ganz(void)
{
    const sp_ergebnis_t e = verbinden();
    return e == SP_OK ? sp_probe(&p, E.uuid) : e;
}

// Was sp_probe bei SP_OK gemeldet hat, passt zur Einstellung des Modells
static bool stimmt(void)
{
    const uint8_t fz = E.art_fprot == SIM_IGNORIERT ? 0xFF : 0x7F, ez = E.art_eeprot == SIM_IGNORIERT ? 0x87 : 0x07;
    return p.fprot_zu == fz && p.eeprot_zu == ez && p.fprot_auf == (E.art_fprot == SIM_FEST ? 0x7F : 0xFF) &&
           p.eeprot_auf == (E.art_eeprot == SIM_FEST ? 0x07 : 0x87);
}

static void art(int nr)
{
    sim_grundwerte();
    E.art_fprot = (sim_schutz_t)(nr % 3);
    E.art_eeprot = (sim_schutz_t)(nr / 3);
}

// ------------------------------------------------------------------ Fälle

static void fall_liste(void)
{
    uint32_t erlaubt = 0;
    for (uint32_t adresse = 0; adresse < 0x10000; adresse++)
        for (uint32_t wert = 0; wert < 256; wert++)
            if (schreiben_erlaubt((uint16_t)adresse, (uint8_t)wert)) {
                erlaubt++;
                if (!(adresse == 0x3028 && (wert == 0x7F || wert == 0xFF)) && !(adresse == 0x3029 && (wert == 0x07 || wert == 0xFF))) erlaubt += 1000;
            }
    WAHR(erlaubt == 4, "%u", erlaubt);
    sim_grundwerte();
    WAHR(verbinden() == SP_OK && B.schreibbefehle == 0);
    uint8_t s;
    const uint32_t vorher = B.befehle;
    WAHR(schreibbefehl(&p.b, 0x3020, 0x08, &s) == BDM_VERBOTEN && schreibbefehl(&p.b, 0x3026, 0x80, &s) == BDM_VERBOTEN &&
         schreibbefehl(&p.b, 0x3028, 0x07, &s) == BDM_VERBOTEN && schreibbefehl(&p.b, 0x3029, 0x7F, &s) == BDM_VERBOTEN && B.befehle == vorher);
}

static void fall_ausgang(void)
{
    for (int nr = 0; nr < 9; nr++)
        for (uint32_t phase = 1; phase <= 3; phase++) {
            art(nr);
            E.phase = phase;
            E.takt_hz = 7.0e6 + 1.4e6 * phase;
            WAHR(ganz() == SP_OK && stimmt() && p.zustand == SP_Z_FERTIG, "%d", nr);
            WAHR(sim_register(0x3028) == p.fprot_auf && sim_register(0x3029) == p.eeprot_auf && p.b.wiederholt == 0, "%d", nr);
            const uint32_t befehle = B.befehle;
            WAHR(sp_probe(&p, E.uuid) == SP_ZUSTAND && sp_ende(&p) == SP_ZUSTAND && B.befehle == befehle);  // einmal je Einschalten
            sim_ruhe();
            WAHR(sim_pegel() == 0 && sim_verstoesse() == 0, "%d", nr);
            WAHR(verbinden() == SP_OK && p.fprot == 0xFF && p.eeprot == 0x87 && sp_ende(&p) == SP_OK && B.schreibbefehle == 0);  // nach dem Einschalten wie vorher
        }
}

static void fall_vorpruefung(void)
{
    static const struct { uint8_t fsec, fprot, eeprot, fclkdiv; } FALSCH[] = {
        {0xFE, 0xFF, 0x87, 0}, {0xFC, 0x7F, 0x87, 0}, {0xFC, 0xFF, 0x07, 0}, {0xFC, 0xFF, 0x80, 0}, {0xFC, 0xFF, 0x87, 0x88}, {0xFC, 0xDF, 0x87, 0}};
    for (uint32_t i = 0; i < sizeof FALSCH / sizeof FALSCH[0]; i++) {
        sim_grundwerte();
        E.fsec = FALSCH[i].fsec;
        E.fprot = FALSCH[i].fprot;
        E.eeprot = FALSCH[i].eeprot;
        E.fclkdiv = FALSCH[i].fclkdiv;
        WAHR(verbinden() == SP_VORPRUEFUNG && p.zustand == SP_Z_FEHLER && sp_probe(&p, E.uuid) == SP_ZUSTAND && B.schreibbefehle == 0, "%u", i);
    }
    sim_grundwerte();
    sim_einschalten();
    sp_start(&p, false);
    WAHR(sp_probe(&p, E.uuid) == SP_ZUSTAND && sp_verbinden(&p, &f) == SP_LEITUNG && p.zustand == SP_Z_HALTEN);  // Brücke steckt noch
    E.bruecke = false;
    WAHR(sp_verbinden(&p, &f) == SP_OK && p.spmsc1 == 0x1C && p.spmsc2 == 0 && p.sopt1 == 0x0C && memcmp(p.uuid, E.uuid, 8) == 0);
    for (int i = 0; i < 64; i++) {  // fremde Chipnummer
        uint8_t u[8];
        memcpy(u, E.uuid, 8);
        u[i / 8] ^= (uint8_t)(1 << i % 8);
        WAHR(sp_probe(&p, u) == SP_CHIP && B.schreibbefehle == 0 && p.zustand == SP_Z_BEREIT);
    }
    WAHR(sp_probe(&p, E.uuid) == SP_OK);
    sp_start(&p, true);  // der ESP hat neu gestartet, BKGD war dabei frei
    WAHR(sp_verbinden(&p, &f) == SP_ZUSTAND);
    sim_grundwerte();  // ohne Brücke eingeschaltet: Die Originalsoftware läuft
    E.bruecke = false;
    sim_einschalten();
    sp_start(&p, false);
    WAHR(sp_verbinden(&p, &f) != SP_OK && B.schreibbefehle == 0 && p.zustand == SP_Z_FEHLER);
}

// Ein SP_OK zählt nur, wenn es stimmt. Danach hält der ESP BKGD low, und nach dem Ausschalten steht alles wie vorher
static void pruefen(const char *was, uint32_t n, uint32_t k, sp_ergebnis_t e)
{
    if (e == SP_OK) WAHR(stimmt() && p.zustand == SP_Z_FERTIG, "%s %u/%u: gemeldet %02X %02X %02X %02X", was, n, k, p.fprot_zu, p.fprot_auf, p.eeprot_zu, p.eeprot_auf);
    else WAHR(p.zustand == SP_Z_FEHLER || (e == SP_LEITUNG && p.bdm == BDM_LEITUNG_LOW), "%s %u/%u: Ergebnis %d", was, n, k, e);
}

static void fall_ausfall(void)  // an jedem Befehl: Strom weg, Reset, Einschaltreset mit BKGD low
{
    for (int nr = 0; nr < 5; nr++) {  // 0 beide lösbar, 1 und 2 FPROT fest oder ignoriert, 3 EEPROT fest, 4 beide fest
        art(nr);
        WAHR(ganz() == SP_OK);
        const uint32_t alle = B.befehle;
        for (uint32_t n = 1; n <= alle; n++)
            for (int k = 0; k < 3; k++) {
                art(nr);
                E.ausfall_befehl = n;
                E.ausfall = (sim_ausfall_t)k;
                const sp_ergebnis_t e = ganz();
                pruefen("Ausfall", n, (uint32_t)k, e);
                WAHR(k == SIM_WACKLER || n > alle || e != SP_OK, "%u/%d: trotz Ausfall fertig", n, k);
                WAHR(B.fremd_geschrieben + B.starts + B.verbotener_befehl == 0 && B.chip_lief <= 1, "%u/%d", n, k);
                E.ausfall_befehl = 0;
                WAHR(verbinden() == SP_OK, "%u/%d", n, k);
            }
    }
}

static void fall_leitung(void)
{
    for (int nr = 0; nr < 5; nr += 4) {
        art(nr);
        WAHR(ganz() == SP_OK);
        const uint32_t befehle = B.befehle + B.syncs;
        uint32_t gut = 0;
        for (uint32_t n = 1; n <= befehle; n++)
            for (uint32_t k = 0; k < 3; k++) {
                art(nr);
                E.stoer_befehl = n;
                E.stoer_flanke = 1 + (n * 5 + k * 13) % 40;
                E.stoer_anzahl = 1 + k * 2;
                E.stoer_dauer = k == 2 ? 40 : 12;
                const sp_ergebnis_t e = ganz();
                pruefen("Störung", n, k, e);
                gut += e == SP_OK;
                sim_ruhe();
                WAHR(sim_verstoesse() == 0, "%u/%u: Verstoß", n, k);
            }
        // k = 2 stört fünf Befehle hintereinander, mehr als der Kern versucht. Von den übrigen zwei Dritteln darf fast nichts scheitern
        WAHR(gut * 10 > befehle * 3 * 6, "nur %u von %u gut", gut, befehle * 3);
    }
}

static void fall_kippen(void)  // jedes Bit jedes Schreibbefehls, unbemerkt an der Leitung
{
    for (int nr = 0; nr < 9; nr++) {
        art(nr);
        WAHR(ganz() == SP_OK);
        const uint32_t schreib = B.schreibbefehle;
        for (uint32_t n = 1; n <= schreib; n++)
            for (uint32_t bit = 0; bit < 24; bit++) {
                art(nr);
                E.kipp_nr = n;
                if (bit < 8) E.kipp_wert = 1u << bit;
                else E.kipp_adresse = 1u << (bit - 8);
                const sp_ergebnis_t e = ganz();
                pruefen("Kippen", n, bit, e);
                WAHR(B.starts == 0 && sim_verstoesse() == 0, "%u/%u: Verstoß", n, bit);
                if (bit == 11 && n == 1) WAHR(e == SP_NACHBAR && sim_register(0x3020) != 0 && B.schreibbefehle == 1);  // 3028 → 3020
                E.kipp_nr = 0;
                WAHR(verbinden() == SP_OK && p.fprot == 0xFF && p.eeprot == 0x87, "%u/%u", n, bit);
            }
    }
}

static sp_dienst_t d;
static unsigned nr;

static const char *frage_mit(unsigned n, const char *kennung, const char *befehl)
{
    char text[200], zeile[220];
    snprintf(text, sizeof text, ":%u %s %s", n, kennung, befehl);
    snprintf(zeile, sizeof zeile, "%s*%04X", text, (unsigned)bdm_crc(text, strlen(text)));
    return sp_dienst_zeile(&d, zeile);
}

static bool frage(const char *befehl, const char *erwartet)
{
    const char *antwort = frage_mit(++nr, "0000ABCD", befehl);
    const bool gut = antwort && strstr(antwort, erwartet);
    if (!gut) printf("  %s → %s\n", befehl, antwort ? antwort : "nichts");
    return gut;
}

static void fall_dienst(void)
{
    sim_grundwerte();
    sim_einschalten();
    sp_dienst_start(&d, 0xABCD, "mac=00 takt=160", false);
    WAHR(frage("HALLO", " 0000ABCD OK version=S1 zustand=HALTEN startpegel=0 mac=00 takt=160*"));
    WAHR(frage("PROBE 1122334455667788", " ZUSTAND bdm=OK ") && frage("ENDE", " ZUSTAND ") && frage("LEITUNG", " OK pulldown="));
    WAHR(frage("VERBINDEN", " LEITUNG bdm=LEITUNG_LOW "));
    E.bruecke = false;
    WAHR(frage("VERBINDEN", " OK bdm=OK urteil=GESPERRT ") &&
         strstr(d.antwort, " fprot=FF eeprot=87 ics=04208000 spmsc1=1C spmsc2=00 sopt1=0C uuid=1122334455667788*"));
    const uint32_t vorher = B.befehle;
    static const char *const SCHLECHT[] = {"PROBE 1122334455667789", "PROBE 112233445566778", "PROBE 11223344556677889", "PROBE 1122334455667788x", "PROBE  122334455667788", "PROBE 11223344556677gg", "PROBE "};
    for (uint32_t i = 0; i < sizeof SCHLECHT / sizeof SCHLECHT[0]; i++) WAHR(frage(SCHLECHT[i], " CHIP "));
    static const char *const FREMD[] = {"PROBE", "BLOCK F 0000 8", "REGISTER", "ABSCHLUSS", "LOESCHEN 1", "SCHREIBEN 3028 7F", "PUNKT 1 1", "probe", ""};
    for (uint32_t i = 0; i < sizeof FREMD / sizeof FREMD[0]; i++) WAHR(frage(FREMD[i], " UNBEKANNT*"));
    WAHR(strstr(frage_mit(++nr, "0000ABCE", "PROBE 1122334455667788"), " NEUSTART*") != NULL);
    WAHR(strstr(sp_dienst_zeile(&d, ":1 0000ABCD ENDE*0000"), " PRUEFSUMME*") != NULL && sp_dienst_zeile(&d, "ENDE") == NULL && B.befehle == vorher);
    WAHR(frage("PROBE 1122334455667788", " OK bdm=OK wiederholt=0 fprot_zu=7F fprot_auf=FF eeprot_zu=07 eeprot_auf=87*"));
    const uint32_t befehle = B.befehle;
    WAHR(strstr(frage_mit(nr, "0000ABCD", "PROBE 1122334455667788"), " OK bdm=OK ") && B.befehle == befehle);  // Antwort ging verloren: nicht noch einmal
    WAHR(frage("HALLO", " zustand=FERTIG ") && sim_verstoesse() == 0);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*f)(void); } FAELLE[] = {
        {"liste", fall_liste}, {"ausgang", fall_ausgang}, {"vorpruefung", fall_vorpruefung}, {"ausfall", fall_ausfall},
        {"leitung", fall_leitung}, {"kippen", fall_kippen}, {"dienst", fall_dienst},
    };
    int k = 1, faelle = 0;
    if (argc > 1 && strcmp(argv[1], "-1") == 0) {
        nur_erster = true;
        k = 2;
    }
    for (uint32_t i = 0; i < sizeof FAELLE / sizeof FAELLE[0]; i++) {
        bool dran = argc <= k;
        for (int j = k; j < argc; j++) dran |= strcmp(argv[j], FAELLE[i].name) == 0;
        if (!dran) continue;
        faelle++;
        fall = FAELLE[i].name;
        const int vorher = fehler;
        FAELLE[i].f();
        printf("%s %s\n", fehler == vorher ? "gut " : "ROT ", fall);
    }
    printf("%d Fälle, %d Prüfungen, %d Fehler\n", faelle, gesamt, fehler);
    return fehler || !faelle ? 1 : 0;
}
