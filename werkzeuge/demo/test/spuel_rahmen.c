// Rahmen für display_test.mjs und test_glyphen.py: Anleitung zum Rückspülen, wie n_anzeige_wartung.c sie ans Display schreibt.
// Je Zeile der Eingabe „Seite Sprache Stand(nanz_spuelen_t) Züge Hebel Zehntelsekunden“ (−1 = noch kein Zug), aus kommt „Fall VP Wert“
#include "n_anzeige.h"

#include <stdio.h>
#include <string.h>

static void aus(int fall, int vp, const uint16_t *w, int n)
{
    for (int i = 0; i < n; i++) printf("%d %d %d\n", fall, vp + i, w[i]);
}

int main(void)
{
    static nanz_t n;
    int seite, sprache, stand, zuege, hebel, ds;
    for (int i = 0; scanf("%d %d %d %d %d %d", &seite, &sprache, &stand, &zuege, &hebel, &ds) == 6; i++) {
        memset(&n, 0, sizeof n);
        n.jetzt_ms = 1000000;
        n.seite = (uint8_t)seite;
        n.lage.shots.sprache = (uint8_t)sprache;
        n.lage.shots.da = true;
        n.sp = (uint8_t)stand;
        n.sp_n = (uint8_t)zuege;
        n.sp_zug = hebel;
        n.sp_zug_ms = n.sp_ende_ms = ds < 0 ? -1000000 : n.jetzt_ms - 100 * ds;
        uint16_t w[RR_ANZ_WORTE] = {0};
        nanz_w_werte(&n, NANZ_BL_SPUELEN, w);
        aus(i, NANZ_VP_SPUELEN, w, NANZ_SPUELEN_WORTE);
        memset(w, 0, sizeof w);
        nanz_w_werte(&n, NANZ_BL_SP_BILD, w);
        aus(i, NANZ_VP_SP_BILD, w, NANZ_SP_BILD_WORTE);
        memset(w, 0, sizeof w);
        if (seite == NANZ_S_HAUPT) n.wunsch = NANZ_S_SPUELEN;    // nach dem Zug, kurz bevor 36 wieder steht
        const bool haupt = seite == NANZ_S_HAUPT;
        if ((haupt || seite == NANZ_S_BEZUG) && nanz_w_tafel(&n, haupt, w)) aus(i, haupt ? NSH_VP_LEISTE : NSH_VP_WAAGE, w, NSH_WORTE_WAAGE);
    }
    return 0;
}
