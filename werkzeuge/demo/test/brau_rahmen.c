// Rahmen für display_test.mjs: geführter Kaffee nach Brew Ratio, wie n_shots.c (nsh_brauen) ihn ans Display schreibt.
// Je Zeile „Sprache Stand zu gewogen passt Start frei hand soll raus netto dosis ziel Name“ („-“ = unbekannt), aus kommt „Fall VP Wert“
#include "n_shots.h"

#include <stdio.h>
#include <string.h>

static void aus(int fall, int vp, const uint16_t *w, int n)
{
    for (int i = 0; i < n; i++) printf("%d %d %d\n", fall, vp + i, w[i]);
}

int main(void)
{
    static nsh_t s;
    int sprache, stand, zu, gewogen, passt, start, frei, hand, soll, raus, netto, dosis, ziel;
    char name[NSH_NAME_MAX];
    for (int i = 0; scanf("%d %d %d %d %d %d %d %d %d %d %d %d %d %60s", &sprache, &stand, &zu, &gewogen, &passt, &start, &frei, &hand, &soll, &raus, &netto, &dosis, &ziel, name) == 14; i++) {
        nsh_lage_t l = {.da = true, .echt = true, .taste = true, .sprache = (uint8_t)sprache,
                        .brauen = {.stand = (uint8_t)stand, .zu = (int8_t)zu, .gewogen = gewogen, .passt = passt, .start = start, .frei = frei, .hand = hand, .soll_dg = (uint16_t)soll,
                                   .raus_dg = (uint16_t)raus, .netto_dg = (uint16_t)netto, .dosis_dg = (uint16_t)dosis, .ziel_dg = (uint16_t)ziel}};
        if (strcmp(name, "-")) snprintf(l.brauen.name, sizeof l.brauen.name, "%s", name);
        memset(&s, 0, sizeof s);
        nsh_brauen(&s, &l, stand != 0);
        if (stand) {
            aus(i, NSH_VP_LISTE, s.br_text, (int)(sizeof s.br_text / sizeof *s.br_text));
            aus(i, 0x3130, s.br_bild, NSH_WORTE_BRAU);
            aus(i, NSH_VP_BRAU_ZAHL, s.br_zahl, NSH_WORTE_BRAU);
        }
        uint16_t w[NSH_WORTE_LEISTE] = {0};
        nsh_werte(&s, &l, NSH_B_LEISTE, w);
        aus(i, NSH_VP_LEISTE, w, NSH_WORTE_LEISTE);
    }
    return 0;
}
