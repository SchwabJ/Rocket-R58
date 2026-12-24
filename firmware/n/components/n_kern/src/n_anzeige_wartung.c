// Seiten 35 „Wartung“ und 36 „Rückspülen“ am Display der Originalplatine, dazu der Countdown auf der Bezugsseite (auch beim
// Vorbrühen). Teil des
// Automaten aus n_anzeige.h, kennt weder n_kern noch n_regel.
//
// Geführtes Rückspülen: Die Maschine wird am Hebel bedient, die Seiten zählen mit: 5 × 10 s Pumpe und 10 s Pause mit Reiniger,
// Sieb ausspülen, 5 × klar. Gezählt wird jeder Bezug von 5 bis 20 s. Solange die Anleitung läuft, zählen Bezüge als Reinigung
// (weder Shot-Statistik noch Wartungszähler). Sie endet beim Verlassen der Seite, nach einem langen Bezug, nach 3 min ohne Hebel,
// ohne Display und nach dem zehnten Durchgang: Dann ist „Rückspülen“ erledigt.
#include "n_anzeige.h"

#include <string.h>

static uint16_t ziffer(int z) { return (uint16_t)(1 + z % 10); }

// Höchstens 99: Zehner (führende Null leer) und Einer
static void zwei(uint16_t *w, int v)
{
    w[0] = v >= 10 ? ziffer(v / 10) : 0;
    w[1] = ziffer(v);
}

static void spuelen_setzen(nanz_t *n, uint8_t stand)
{
    const bool vorher = n->sp == NANZ_SP_AN;
    n->sp = stand;
    if (n->a.reinigung && vorher != (stand == NANZ_SP_AN)) n->a.reinigung(n->a.ctx, stand == NANZ_SP_AN);
}

void nanz_w_beginnen(nanz_t *n)
{
    n->sp_n = 0;
    n->sp_zug = n->lage.bezug;
    n->sp_zug_ms = n->sp_bewegt_ms = n->sp_wach_ms = n->jetzt_ms;
    n->sp_ende_ms = INT64_MIN / 2;
    spuelen_setzen(n, NANZ_SP_AN);
}

void nanz_w_ende(nanz_t *n)
{
    n->frage = 0;
    spuelen_setzen(n, NANZ_SP_AUS);
}

void nanz_w_seite(nanz_t *n, uint8_t seite)
{
    if (seite != NANZ_S_WARTUNG) n->frage = 0;
    if (!n->sp) return;
    if (seite == NANZ_S_HAUPT) {
        // Nach jedem Bezug führt der Kern auf die Hauptseite. Nach dem letzten holt der ESP die Seite noch einmal (Bohne),
        // fällt der Kern später ohne Taste zurück, bleibt es dabei
        if (n->sp == NANZ_SP_AN || n->jetzt_ms - n->sp_ende_ms < 10000) nanz_wuenschen(n, NANZ_S_SPUELEN);
    } else if (seite != NANZ_S_BEZUG && seite != NANZ_S_SPUELEN && seite) {
        spuelen_setzen(n, NANZ_SP_AUS);
    }
}

void nanz_w_taste(nanz_t *n, uint8_t seite, uint16_t code)
{
    if (seite == NANZ_S_MENUE && code == NANZ_T_WARTUNG) {
        n->frage = 0;
        nanz_wuenschen(n, NANZ_S_WARTUNG);
    } else if (seite == NANZ_S_WARTUNG) {
        if (code >= NANZ_T_ERLEDIGT && code < NANZ_T_ERLEDIGT + NANZ_WARTUNGEN) {
            n->frage = (uint8_t)(code - NANZ_T_ERLEDIGT + 1);
            n->frage_ms = n->jetzt_ms;
        } else if (code >= NANZ_T_SICHER && code < NANZ_T_SICHER + NANZ_WARTUNGEN) {
            // „Sicher?“ wirkt nur, solange es zu sehen ist
            const int zeile = code - NANZ_T_SICHER;
            if (n->frage == zeile + 1 && n->jetzt_ms - n->frage_ms < NANZ_FRAGE_MS && n->a.wartung_erledigt)
                n->a.wartung_erledigt(n->a.ctx, zeile);
            n->frage = 0;
        } else if (code == NANZ_T_SPUELEN) {
            n->frage = 0;
            nanz_w_beginnen(n);
            nanz_wuenschen(n, NANZ_S_SPUELEN);
        } else if (code == NANZ_T_W_ZURUECK) {
            n->frage = 0;
            nanz_wuenschen(n, NANZ_S_MENUE);
        }
    } else if (seite == NANZ_S_SPUELEN && code == NANZ_T_W_ZURUECK) {
        spuelen_setzen(n, NANZ_SP_AUS);
        nanz_wuenschen(n, NANZ_S_WARTUNG);
    }
}

void nanz_w_takt(nanz_t *n)
{
    const int64_t ms = n->jetzt_ms;
    if (n->frage && ms - n->frage_ms >= NANZ_FRAGE_MS) n->frage = 0;
    if (n->lage.vorbr_ms && !n->vorbr_lief) n->vorbr_ab_ms = ms;
    n->vorbr_lief = n->lage.vorbr_ms > 0;
    if (!n->sp) return;
    if (!n->lage.verbunden || !n->lage.display) {
        spuelen_setzen(n, NANZ_SP_AUS);
        return;
    }
    // Die Seite kam nie an (Wechsel abgelehnt): ohne Anleitung vor Augen nichts als Reinigung zählen
    if (n->seite == NANZ_S_WARTUNG && !n->wunsch) {
        spuelen_setzen(n, NANZ_SP_AUS);
        return;
    }
    // Nach dem letzten Durchgang gehört der nächste Zug nicht mehr dazu
    if (n->sp == NANZ_SP_FERTIG && n->lage.bezug) {
        spuelen_setzen(n, NANZ_SP_AUS);
        return;
    }
    if (n->lage.bezug != n->sp_zug) {
        n->sp_zug = n->lage.bezug;
        n->sp_bewegt_ms = ms;
        if (n->sp_zug) {
            n->sp_zug_ms = ms;
        } else {
            n->sp_ende_ms = ms;
            if (n->sp == NANZ_SP_AN && ms - n->sp_zug_ms >= NANZ_ZUG_MIN_MS && ++n->sp_n >= 2 * NANZ_DURCHGAENGE) {
                spuelen_setzen(n, NANZ_SP_FERTIG);
                if (n->a.wartung_erledigt) n->a.wartung_erledigt(n->a.ctx, 0);
            }
        }
    }
    if (n->sp_zug ? ms - n->sp_zug_ms > NANZ_ZUG_MAX_MS : ms - n->sp_bewegt_ms > NANZ_RUHE_MS) {
        spuelen_setzen(n, NANZ_SP_AUS);
        return;
    }
    if (n->sp == NANZ_SP_AN && n->seite == NANZ_S_SPUELEN && !n->wunsch && ms - n->sp_wach_ms >= NANZ_WACH_MS) {
        n->sp_wach_ms = ms;
        nanz_wuenschen(n, NANZ_S_SPUELEN);
    }
}

void nanz_w_werte(const nanz_t *n, uint8_t block, uint16_t *w)
{
    if (block == NANZ_BL_WARTUNG) {
        for (int z = 0; z < NANZ_WARTUNGEN; z++) {
            uint16_t *o = &w[z * NANZ_WARTUNG_ZEILE];
            int32_t seit = n->lage.wartung[z].seit, iv = n->lage.wartung[z].intervall;
            if (seit > 999) seit = 999;
            for (int i = 0; seit >= 0 && i < 3; i++, seit /= 10) {   // letzte Ziffer zuerst
                o[i] = ziffer((int)seit);
                if (seit < 10) break;
            }
            if (iv > 9999) iv = 9999;
            if (iv < 0) iv = 0;
            int stellen = iv ? 1 : 0;       // ohne Intervall nichts, auch kein Schrägstrich
            for (int32_t v = iv; v >= 10; v /= 10) stellen++;
            for (int i = stellen - 1; i >= 0; i--, iv /= 10) o[3 + i] = ziffer((int)iv);
            o[7] = n->lage.wartung[z].faellig;
            o[8] = n->frage == z + 1 ? 2 : 1;
            o[9] = n->lage.wartung[z].intervall > 0 ? 2 : 1;
        }
        return;
    }
    const int64_t ms = n->jetzt_ms;
    if (!n->sp) {                           // sonst alles 0: nichts zu sehen
        // Vorbrühen: Die Sekunden der Hauptplatine stehen auf 0, die Stoppuhr darunter zählt bis zum Beginn des Shots
        const int64_t bis = n->vorbr_lief ? n->lage.vorbr_ms - (ms - n->vorbr_ab_ms) : 0;
        if (bis > 0) {
            w[NANZ_F_SP_UHR - NANZ_VP_SPUELEN] = 2;
            zwei(&w[NANZ_F_SP_ZEIT - NANZ_VP_SPUELEN], (int)((bis + 999) / 1000));
        }
        return;
    }
    const int64_t seit = ms - (n->sp_zug ? n->sp_zug_ms : n->sp_ende_ms);
    int rest = seit < NANZ_SPUEL_S * 1000 ? (int)((NANZ_SPUEL_S * 1000 - seit + 999) / 1000) : 0;
    const bool pause = !n->sp_zug && rest > 0;
    if (n->sp == NANZ_SP_AN && (n->sp_zug || pause)) {
        w[NANZ_F_SP_UHR - NANZ_VP_SPUELEN] = 2;
        zwei(&w[NANZ_F_SP_ZEIT - NANZ_VP_SPUELEN], rest);
    }
    const int rein = n->sp_n < NANZ_DURCHGAENGE ? n->sp_n : NANZ_DURCHGAENGE;
    w[NANZ_F_SP_REINIGER - NANZ_VP_SPUELEN] = ziffer(rein);
    w[NANZ_F_SP_KLAR - NANZ_VP_SPUELEN] = ziffer(n->sp_n - rein);
    w[NANZ_F_SP_SIEB - NANZ_VP_SPUELEN] = n->sp_n == NANZ_DURCHGAENGE && !n->sp_zug ? 1 : 2;
    if (n->sp == NANZ_SP_FERTIG) {
        w[NANZ_F_SP_FERTIG - NANZ_VP_SPUELEN] = 3;
        return;
    }
    w[NANZ_F_SP_PHASE - NANZ_VP_SPUELEN] = n->sp_zug ? (rest ? 1 : 2) : pause && n->sp_n ? 3 : 1;
    if (pause && n->sp_n) zwei(&w[NANZ_F_SP_PAUSE - NANZ_VP_SPUELEN], rest);
}
