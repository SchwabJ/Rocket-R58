// Der Löscher als Host-Programm: Kern und Dienst wie auf dem ESP, dahinter der nachgebildete Chip. Sein Speicher steht in
// einer Datei und überdauert den Lauf, der Lauf selbst ist die Zeit unter Spannung.
// Aufruf: loescher_host <Chipdatei> [name=wert …], Namen unten. Ohne Datei entsteht ein gesperrter Chip mit fremdem Programm.
// Am Ende schreibt es <Chipdatei>.bericht. Ende: 0 gut, 70 Verstoß des Löschers, 75 Stromausfall
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loescher_dienst.h"
#include "pa32_modell.h"

static jmp_buf weg;
static uint32_t brueche;

static void ausfall(bool strom) { longjmp(weg, strom ? 1 : 2); }

static int schluss(const char *datei, int ende)
{
    char name[1100];
    const uint32_t v = sim_verstoesse();
    if (!sim_datei(datei, true)) return 74;
    snprintf(name, sizeof name, "%s.bericht", datei);
    FILE *f = fopen(name, "w");
    if (!f) return 74;
    fprintf(f, "ende=%d verstoesse=%u starts=%u alles=%u programmiert=%u schreibbefehle=%u neustarts=%u\n", ende, v, B.starts, B.alles,
            B.programmierungen, B.schreibbefehle, brueche);
    fclose(f);
    return v && ende == 0 ? 70 : ende;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 64;
    const char *datei = argv[1];
    sim_grundwerte();
    E.loeschbar = true;
    for (uint32_t i = 0; i < sizeof sim_flash; i++) sim_flash[i] = (uint8_t)(i * 7 ^ i >> 5 ^ 0x5A);
    memset(&sim_flash[0x7F70], 0xFF, 15);
    sim_flash[0x7F7F] = 0xFC;
    sim_datei(datei, false);
    uint32_t usb = 0, spannung = 330, ohne_bruecke = 0, fremd = 0, leser = 0, still = 0, bleibt = 0, geschuetzt = 0;
    const struct { const char *name; uint32_t *ziel; } NAMEN[] = {
        {"strom_start", &E.strom_start}, {"strom_phase", &E.strom_phase},     {"esp_start", &E.esp_start}, {"esp_phase", &E.esp_phase},
        {"prog_fehler", &E.prog_fehler}, {"prog_still", &E.prog_still},       {"loesch_fehler", &E.loesch_fehler},
        {"haengt", &E.haengt},           {"phase", &E.phase},                 {"anzahl", &E.anzahl},       {"usb", &usb},
        {"ohne_bruecke", &ohne_bruecke}, {"fremd", &fremd},                   {"leser", &leser},           {"still", &still},
        {"sperre_bleibt", &bleibt},      {"geschuetzt", &geschuetzt}, {"reset_start", &E.reset_start}, {"spannung", &spannung},
    };
    for (int i = 2; i < argc; i++) {
        const char *g = strchr(argv[i], '=');
        bool gefunden = false;
        for (size_t k = 0; g && k < sizeof NAMEN / sizeof NAMEN[0]; k++)
            if (strlen(NAMEN[k].name) == (size_t)(g - argv[i]) && strncmp(NAMEN[k].name, argv[i], (size_t)(g - argv[i])) == 0) {
                *NAMEN[k].ziel = (uint32_t)strtoul(g + 1, NULL, 0);
                gefunden = true;
            }
        if (!gefunden) return 64;
    }
    if (fremd) E.uuid[3] ^= 0x01;
    if (geschuetzt) sim_flash[0x7F7C] = 0x7F;
    E.schutz_loesbar = !geschuetzt;
    E.fsec_still = still != 0;
    E.sperre_bleibt = bleibt != 0;
    E.bruecke = !ohne_bruecke;
    E.vdd = spannung / 100.0;
    E.reset_hart = true;
    sim_ausfall = ausfall;
    sim_einschalten();

    static lo_dienst_t d;
    static const char *const geraet = "mac=00:00:00:00:00:00 pin=10 grund=TROCKEN";
    lo_dienst_start(&d, 0x10E50001u, geraet, ohne_bruecke);
    static char zeile[SB_ANFRAGE_MAX + 80], antwort[SB_ANTWORT_MAX];
    static volatile unsigned nr;
    while (fgets(zeile, sizeof zeile, stdin)) {
        zeile[strcspn(zeile, "\r\n")] = '\0';
        nr++;
        if (strstr(zeile, " VERBINDEN")) E.bruecke = false;
        if (usb && nr % 9 == 4) zeile[strlen(zeile) / 2] ^= 0x04;  // gestörte Anfrage
        if (usb && nr % 97 == 7) continue;                         // verlorene Anfrage
        const int grund = setjmp(weg);
        if (grund == 1) {
            sim_ausschalten();
            return schluss(datei, 75);
        }
        if (grund == 2) {
            brueche++;
            sim_esp_weg();
            lo_dienst_start(&d, 0x10E50001u + brueche, geraet, true);
            continue;
        }
        const char *a = lo_dienst_zeile(&d, zeile);
        if (!a) continue;
        snprintf(antwort, sizeof antwort, "%s", a);
        if (leser) {  // auf dem ESP läuft noch der Leser
            char *v = strstr(antwort, "version=L2"), *stern = strrchr(antwort, '*');
            if (v && stern) {
                v[9] = '7';
                snprintf(stern, 6, "*%04X", (unsigned)sb_crc(antwort, (size_t)(stern - antwort)));
            }
        }
        if (usb && nr % 7 == 5) antwort[strlen(antwort) - 9] ^= 0x01;  // gestörte Antwort
        if (usb && nr % 101 == 9) continue;                             // verlorene Antwort
        if (usb && nr % 23 == 6) printf("%s\n", antwort);              // doppelt
        printf("%s\n", antwort);
        fflush(stdout);
    }
    sim_ruhe();
    sim_ausschalten();
    return schluss(datei, 0);
}
