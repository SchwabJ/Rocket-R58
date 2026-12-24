// Der Leser als Host-Programm: derselbe Kern und dasselbe Zeilenprotokoll wie auf dem ESP, dahinter der nachgebildete
// Chip statt eines Pins. bdm_lesen.py --trocken und die Python-Tests reden damit über stdin/stdout.
// Aufruf: leser_host [Szenario]. Liste unten.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bdm_dienst.h"
#include "s08_modell.h"

static const char *const LISTE =
    "offen gesperrt leer laeuft kein_chip leitung_low unklar bitfehler bitfehler2 eeprom2 vektor reset usb neustart "
    "ohne_bruecke bruecke register ecc";

int main(int argc, char **argv)
{
    const char *s = argc > 1 ? argv[1] : "offen";
    char suche[40], liste[300];
    snprintf(suche, sizeof suche, " %s ", s);
    snprintf(liste, sizeof liste, " %s ", LISTE);
    if (!strstr(liste, suche)) {
        fprintf(stderr, "Szenarien: %s\n", LISTE);
        return 64;
    }
#define IST(x) (strcmp(s, (x)) == 0)
    sim_einstellung_t e;
    sim_grundwerte(&e);
    e.bruecke = !IST("ohne_bruecke");
    if (IST("gesperrt")) e.fsec = 0xFC;
    if (IST("leer")) e.art = SIM_LEER_OFFEN;
    if (IST("laeuft")) e.laeuft = true;
    if (IST("kein_chip")) e.art = SIM_KEIN_CHIP_HIGH;
    if (IST("leitung_low")) e.ohne_spannung = true;
    if (IST("unklar")) e.fstat = 0x81;
    if (IST("bitfehler")) e.flip[0] = (sim_flip_t){0x9234, 0x08, 1, 1};
    if (IST("bitfehler2")) e.flip[0] = (sim_flip_t){0xC3C1, 0x80, 2, 2};
    if (IST("eeprom2")) e.flip[0] = (sim_flip_t){0x3142, 0x01, 2, 2};
    if (IST("register")) e.nvfsec = 0xC2;
    if (IST("ecc")) e.ferstat = 0x01;
    if (IST("reset")) e.reset_ab = 9000;
    if (IST("vektor")) sim_flash[0x7FFE] = 0x01;
    sim_start(&e);

    static bdm_dienst_t d;
    const char *geraet = "mac=00:00:00:00:00:00 pin=10 grund=TROCKEN";
    bdm_dienst_start(&d, 0x5EED0001u, geraet, IST("ohne_bruecke"));

    char zeile[400];
    unsigned nr = 0;
    while (fgets(zeile, sizeof zeile, stdin)) {
        zeile[strcspn(zeile, "\r\n")] = '\0';
        nr++;
        if (strstr(zeile, " VERBINDEN") && !IST("bruecke")) sim_bruecke_ziehen();
        if (IST("neustart") && nr == 40) {  // ESP und Chip starten neu, die Brücke ist schon gezogen
            sim_start(sim_einstellung());
            bdm_dienst_start(&d, 0x5EED0002u, geraet, true);
        }
        if (IST("usb")) {
            if (nr % 9 == 4) zeile[strlen(zeile) / 2] ^= 0x04;  // gestörte Anfrage
            if (nr % 37 == 7) continue;                         // verlorene Anfrage
        }
        const char *a = bdm_dienst_zeile(&d, zeile);
        if (!a) continue;
        char antwort[BDM_ANTWORT_MAX];
        snprintf(antwort, sizeof antwort, "%s", a);
        if (IST("usb")) {
            if (nr % 7 == 5) antwort[strlen(antwort) - 9] ^= 0x01;       // gestörte Antwort
            if (nr % 11 == 8) antwort[strlen(antwort) / 3] = '\0';       // abgeschnitten
            if (nr % 41 == 9) continue;                                  // verlorene Antwort
            if (nr % 19 == 3) printf("I (%u) boot: fremde Zeile\n", nr);
            if (nr % 23 == 6) printf("%s\n", antwort);                   // doppelt
        }
        printf("%s\n", antwort);
        fflush(stdout);
    }
    if (!sim_fehlerfrei()) {
        fprintf(stderr, "LESERFEHLER: verbotener Befehl oder Zugriff\n");
        return 70;
    }
    return 0;
}
