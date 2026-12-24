// Die Schutzprobe als Host-Programm: Kern und Dienst wie auf dem ESP, dahinter der nachgebildete Chip. Ein Aufruf ist ein
// Einschalten. Aufruf: probe_host [name=wert …], Namen unten. Ende: 0 gut, 70 Verstoß
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "probe_dienst.h"
#include "probe_modell.h"

int main(int argc, char **argv)
{
    sim_grundwerte();
    double usb = 0, ohne_bruecke = 0, leser = 0, neustart = 0, fprot = 0, eeprot = 0, offen = 0, zu = 0, ausfall = 0, chip = 0, mac = 0,
           kennung = 0, grund = 1;
    const struct { const char *name; double *ziel; } NAMEN[] = {
        {"usb", &usb}, {"ohne_bruecke", &ohne_bruecke}, {"leser", &leser}, {"neustart", &neustart}, {"fprot", &fprot}, {"eeprot", &eeprot},
        {"offen", &offen}, {"zu", &zu}, {"ausfall", &ausfall}, {"chip", &chip}, {"mac", &mac}, {"kennung", &kennung}, {"grund", &grund},
    };
    const char *c3 = "";  // das eingetragene Board, gibt bdm_schutzprobe.py mit
    for (int i = 1; i < argc; i++) {
        if (strncmp(argv[i], "c3=", 3) == 0) { c3 = argv[i] + 3; continue; }
        const char *g = strchr(argv[i], '=');
        bool gefunden = false;
        for (size_t k = 0; g && k < sizeof NAMEN / sizeof NAMEN[0]; k++)
            if (strlen(NAMEN[k].name) == (size_t)(g - argv[i]) && strncmp(NAMEN[k].name, argv[i], (size_t)(g - argv[i])) == 0) {
                *NAMEN[k].ziel = strtod(g + 1, NULL);
                gefunden = true;
            }
        if (!gefunden) return 64;
    }
    E.art_fprot = (sim_schutz_t)(int)fprot;  // 0 lösbar, 1 fest, 2 ignoriert
    E.art_eeprot = (sim_schutz_t)(int)eeprot;
    if (offen > 0) E.fsec = 0xFE;
    if (zu > 0) E.fprot = 0x7F;
    if (chip > 0) E.uuid[7] ^= 1;
    E.ausfall_befehl = (uint32_t)ausfall;
    E.bruecke = ohne_bruecke == 0;
    sim_einschalten();

    static sp_dienst_t d;
    static char geraet[80];
    snprintf(geraet, sizeof geraet, "mac=%s pin=10 takt=160 grund=%d", mac > 0 ? "00:00:00:00:00:00" : c3, (int)grund);
    sp_dienst_start(&d, 0x10E50001u + (uint32_t)kennung, geraet, ohne_bruecke > 0);
    static char zeile[BDM_ANFRAGE_MAX + 80], antwort[BDM_ANTWORT_MAX];
    unsigned nr = 0;
    while (fgets(zeile, sizeof zeile, stdin)) {
        zeile[strcspn(zeile, "\r\n")] = '\0';
        nr++;
        if (strstr(zeile, " VERBINDEN")) E.bruecke = false;
        if (neustart > 0 && nr == (unsigned)neustart) {
            sim_pin(-1);  // der ESP lässt BKGD beim Neustart los
            sim_pause_us(1000000);
            sp_dienst_start(&d, 0x20E50000u, geraet, true);
        }
        if (usb > 0 && nr % 9 == 4) zeile[strlen(zeile) / 2] ^= 0x04;  // gestörte Anfrage
        if (usb > 0 && nr % 37 == 7) continue;                         // verlorene Anfrage
        const char *a = sp_dienst_zeile(&d, zeile);
        if (!a) continue;
        snprintf(antwort, sizeof antwort, "%s", a);
        if (leser > 0) {  // auf dem ESP läuft noch der Leser
            char *v = strstr(antwort, "version=S1"), *stern = strrchr(antwort, '*');
            if (v && stern) {
                v[9] = '7';
                snprintf(stern, 6, "*%04X", (unsigned)bdm_crc(antwort, (size_t)(stern - antwort)));
            }
        }
        if (usb > 0 && nr % 7 == 5) antwort[strlen(antwort) - 9] ^= 0x01;  // gestörte Antwort
        if (usb > 0 && nr % 41 == 9) continue;                             // verlorene Antwort
        if (usb > 0 && nr % 23 == 6) printf("%s\n", antwort);              // doppelt
        printf("%s\n", antwort);
        fflush(stdout);
    }
    sim_ruhe();
    // Fällt die Spannung mitten im Befehl weg, treibt der ESP unvermeidlich noch kurz high
    return sim_verstoesse() - (ausfall > 0 ? B.high_ohne_spannung : 0) ? 70 : 0;
}
