// Der Abgleich als Host-Programm: Kern und Dienst wie auf dem ESP, dahinter der nachgebildete Chip.
// Aufruf: abgleich_host [name=wert …], Namen unten. Am Ende schreibt es den wahren Takt nach stderr, falls bericht=1.
// Ende: 0 gut, 70 Verstoß des Abgleichs
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "abgleich_dienst.h"
#include "pa32_modell.h"

int main(int argc, char **argv)
{
    sim_grundwerte();
    E.abgleich = true;
    E.takt_hz = 8.456e6;  // so lief der echte Chip am 22.12.2026: 2422 Takte bei 160 MHz
    E.zittern = 0.0002;
    memset(sim_flash, 0x5A, sizeof sim_flash);
    memset(&sim_flash[0x7F70], 0xFF, 15);
    sim_flash[0x7F7F] = 0xFC;
    double takt = 0, schritt = 0, sprung = 0, fein = 0, zittern = 0, usb = 0, ohne_bruecke = 0, leser = 0, kein_lock = 0, phase = 0, offen = 0,
           neustart = 0, wandern = 0, bericht = 0, tick = 0, starr = 0;
    const struct { const char *name; double *ziel; } NAMEN[] = {
        {"takt", &takt}, {"schritt", &schritt}, {"sprung", &sprung}, {"fein", &fein}, {"zittern", &zittern}, {"usb", &usb},
        {"ohne_bruecke", &ohne_bruecke}, {"leser", &leser}, {"kein_lock", &kein_lock}, {"phase", &phase}, {"offen", &offen},
        {"neustart", &neustart}, {"wandern", &wandern}, {"bericht", &bericht}, {"tick", &tick},
        {"starr", &starr},
    };
    for (int i = 1; i < argc; i++) {
        const char *g = strchr(argv[i], '=');
        bool gefunden = false;
        for (size_t k = 0; g && k < sizeof NAMEN / sizeof NAMEN[0]; k++)
            if (strlen(NAMEN[k].name) == (size_t)(g - argv[i]) && strncmp(NAMEN[k].name, argv[i], (size_t)(g - argv[i])) == 0) {
                *NAMEN[k].ziel = strtod(g + 1, NULL);
                gefunden = true;
            }
        if (!gefunden) return 64;
    }
    if (takt > 0) E.takt_hz = takt;
    if (schritt > 0) E.trimm_schritt = schritt;
    if (fein > 0) E.fein = fein;
    if (zittern > 0) E.zittern = zittern;
    if (phase > 0) E.phase = (uint32_t)phase;
    if (offen > 0) sim_flash[0x7F7F] = 0xFE;
    E.trimm_sprung = sprung;
    E.kein_lock = kein_lock > 0;
    E.starr = starr > 0;
    E.bruecke = ohne_bruecke == 0;
    sim_einschalten();

    static ab_dienst_t d;
    const char *const geraet = tick > 0 ? "mac=00:00:00:00:00:00 pin=10 takt=240 grund=TROCKEN" : "mac=00:00:00:00:00:00 pin=10 takt=160 grund=TROCKEN";
    ab_dienst_start(&d, 0x10E50001u, geraet, ohne_bruecke > 0);
    static char zeile[BDM_ANFRAGE_MAX + 80], antwort[BDM_ANTWORT_MAX];
    unsigned nr = 0;
    while (fgets(zeile, sizeof zeile, stdin)) {
        zeile[strcspn(zeile, "\r\n")] = '\0';
        nr++;
        if (strstr(zeile, " VERBINDEN")) E.bruecke = false;
        if (neustart > 0 && nr == (unsigned)neustart) {
            sim_esp_weg();
            ab_dienst_start(&d, 0x10E50002u, geraet, true);
        }
        if (wandern > 0) E.drift = 1 + wandern * nr;  // der Chip wird wärmer oder kälter
        if (usb > 0 && nr % 9 == 4) zeile[strlen(zeile) / 2] ^= 0x04;  // gestörte Anfrage
        if (usb > 0 && nr % 37 == 7) continue;                         // verlorene Anfrage
        const char *a = ab_dienst_zeile(&d, zeile);
        if (!a) continue;
        snprintf(antwort, sizeof antwort, "%s", a);
        if (leser > 0) {  // auf dem ESP läuft noch der Leser
            char *v = strstr(antwort, "version=T1"), *stern = strrchr(antwort, '*');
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
    if (bericht > 0) {  // wahrer Takt je Trimmwert, für den Test
        for (uint32_t t = 0; t < 512; t++) fprintf(stderr, "%u %.1f\n", t, sim_bustakt(t));
        fprintf(stderr, "ende %u %.0f %u\n", sim_trimm(), B.dco_max, B.starts);
    }
    return sim_verstoesse() ? 70 : 0;
}
