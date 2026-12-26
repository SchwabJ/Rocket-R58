// Seiten 35 „Wartung“ und 36 „Rückspülen“ am Display der Originalplatine, dazu der Countdown auf der Bezugsseite (auch beim
// Vorbrühen). Teil des
// Automaten aus n_anzeige.h, kennt weder n_kern noch n_regel.
//
// Geführtes Rückspülen: „Start“ tippen, danach steht immer genau eine Anweisung da. Die Maschine wird am Hebel bedient, die Seiten zählen mit:
// 5 × 10 s Pumpe und 10 s Pause mit Reiniger, Sieb ausspülen und „Weiter“, 5 × klar. Gezählt wird jeder Bezug von 5 bis 20 s. Solange die
// Anleitung läuft, ist das Vorbrühen aus (a.reinigung, lage.spuel_bereit) und Bezüge zählen als Reinigung (weder Shot-Statistik noch
// Wartungszähler). Sie endet beim Verlassen der Seite, nach einem langen Bezug, nach 3 min ohne Hebel,
// ohne Display und nach dem zehnten Durchgang: Dann ist „Rückspülen“ erledigt.
#include "n_anzeige.h"
#include "n_glyphen.h"

#include <string.h>

static uint16_t ziffer(int z) { return (uint16_t)(1 + z % 10); }

// Höchstens 99: Zehner (führende Null leer) und Einer
static void zwei(uint16_t *w, int v)
{
    w[0] = v >= 10 ? ziffer(v / 10) : 0;
    w[1] = ziffer(v);
}

static bool gefuehrt(uint8_t stand) { return stand == NANZ_SP_VOR || stand == NANZ_SP_AN || stand == NANZ_SP_SIEB; }

static void spuelen_setzen(nanz_t *n, uint8_t stand)
{
    const bool vorher = gefuehrt(n->sp), an = gefuehrt(stand);
    n->sp = stand;
    if (n->a.reinigung && vorher != an) n->a.reinigung(n->a.ctx, an);
}

// „Start“ und „Weiter“ liegen am selben Ort: Es gilt, was gerade zu sehen ist
static void start_taste(nanz_t *n)
{
    if (n->sp == NANZ_SP_SIEB) {
        n->sp_bewegt_ms = n->sp_wach_ms = n->jetzt_ms;
        n->sp_ende_ms = INT64_MIN / 2;      // ausgespült ist länger als die Pause
        spuelen_setzen(n, NANZ_SP_AN);
    } else if (n->sp == NANZ_SP_AUS && !n->lage.bezug) {
        n->sp_n = 0;
        n->sp_zug = false;
        n->sp_zug_ms = n->sp_bewegt_ms = n->sp_wach_ms = n->jetzt_ms;
        n->sp_ende_ms = INT64_MIN / 2;
        n->lage.spuel_bereit = false;       // gilt erst mit der nächsten Lage
        spuelen_setzen(n, NANZ_SP_VOR);
    }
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
        if (gefuehrt(n->sp) || n->jetzt_ms - n->sp_ende_ms < 10000) nanz_wuenschen(n, NANZ_S_SPUELEN);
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
            nanz_wuenschen(n, NANZ_S_SPUELEN);
        } else if (code == NANZ_T_W_ZURUECK) {
            n->frage = 0;
            nanz_wuenschen(n, NANZ_S_MENUE);
        }
    } else if (seite == NANZ_S_SPUELEN && code == NANZ_T_SP_START) {
        start_taste(n);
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
    // Der Hebel kam vor der Antwort auf das Vorbrühen: Es geht los wie ohne das Ausschalten
    if (n->sp == NANZ_SP_VOR && (n->lage.spuel_bereit || n->lage.bezug)) spuelen_setzen(n, NANZ_SP_AN);
    // Ohne Anleitung vor Augen nichts als Reinigung zählen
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
            if (n->sp == NANZ_SP_AN && ms - n->sp_zug_ms >= NANZ_ZUG_MIN_MS) {
                n->sp_n++;
                if (n->sp_n == NANZ_DURCHGAENGE) {
                    spuelen_setzen(n, NANZ_SP_SIEB);
                } else if (n->sp_n >= 2 * NANZ_DURCHGAENGE) {
                    spuelen_setzen(n, NANZ_SP_FERTIG);
                    if (n->a.wartung_erledigt) n->a.wartung_erledigt(n->a.ctx, 0);
                }
            }
        }
    }
    if (n->sp_zug ? ms - n->sp_zug_ms > NANZ_ZUG_MAX_MS : ms - n->sp_bewegt_ms > NANZ_RUHE_MS) {
        spuelen_setzen(n, NANZ_SP_AUS);
        return;
    }
    if (gefuehrt(n->sp) && n->seite == NANZ_S_SPUELEN && !n->wunsch && ms - n->sp_wach_ms >= NANZ_WACH_MS) {
        n->sp_wach_ms = ms;
        nanz_wuenschen(n, NANZ_S_SPUELEN);
    }
}

// Sekunden bis zum Ende von Pumpe oder Pause
static int rest_s(const nanz_t *n)
{
    const int64_t seit = n->jetzt_ms - (n->sp_zug ? n->sp_zug_ms : n->sp_ende_ms);
    return seit < NANZ_SPUEL_S * 1000 ? (int)((NANZ_SPUEL_S * 1000 - seit + 999) / 1000) : 0;
}

// Die eine Anweisung, NSH_SP_N = keine: vor dem Start und bis das Vorbrühen aus ist
static nsh_spuel_t anweisung(const nanz_t *n)
{
    if (n->sp == NANZ_SP_FERTIG) return NSH_SP_FERTIG;
    if (n->sp != NANZ_SP_AN && n->sp != NANZ_SP_SIEB) return NSH_SP_N;
    if (n->sp_zug) return rest_s(n) ? NSH_SP_SPUELEN : NSH_SP_RUNTER;
    if (n->sp == NANZ_SP_SIEB) return NSH_SP_SIEB;
    return rest_s(n) ? NSH_SP_PAUSE : NSH_SP_HOCH;
}

static int sprache(const nanz_t *n) { return n->lage.shots.sprache < 5 ? n->lage.shots.sprache : 2; }

// Bild oder große Zahl und darunter der Text, auf jeder Seite am selben Ort. zahl 0 = keine, dann das Bild
#define BILD_Y 64
static void anweisung_kopieren(const nanz_t *n, nsh_spuel_t was, int zahl, uint16_t *w)
{
    if (zahl) {
        const int x = (zahl - 1) % 2 * NSH_SPUEL_ZAHL_B, y = (zahl - 1) / 2 * NSH_SPUEL_ZAHL_H;
        nsh_kopie_nach(w, NSH_SPUEL_ZAHL, x, y, x + NSH_SPUEL_ZAHL_B - 1, y + NSH_SPUEL_ZAHL_H - 1, 160 - NSH_SPUEL_ZAHL_B / 2,
                       BILD_Y + (NSH_SPUEL_B - NSH_SPUEL_ZAHL_H) / 2);
    } else {
        const int oben = was % 3 * NSH_SPUEL_B;
        nsh_kopie(w, NSH_SPUEL_SEITE + was / 3, 0, oben, 319, oben + NSH_SPUEL_B - 1, BILD_Y);
    }
    const int i = NSH_SP_N * sprache(n) + was, oben = i % 10 * NSH_SPUEL_H;
    nsh_kopie(w, NSH_SPUEL_TEXT + i / 10, 0, oben, 319, oben + NSH_SPUEL_H - 1, BILD_Y + NSH_SPUEL_B);
}

// Die Anleitung läuft oder ist gerade fertig: Bis Seite 36 wieder steht, decken die Tafeln zu
static bool deckt(const nanz_t *n)
{
    return n->lage.shots.da && (gefuehrt(n->sp) || (n->sp == NANZ_SP_FERTIG && n->jetzt_ms - n->sp_ende_ms < NANZ_SPUEL_S * 1000));
}

bool nanz_w_nach_zug(const nanz_t *n) { return deckt(n) && n->seite == NANZ_S_BEZUG && !n->sp_zug && n->sp_ende_ms >= n->seit_ms; }

// Zeigt auf der Bezugsseite und der Hauptseite Punkt für Punkt dasselbe wie Seite 36: ihr Seitenbild, Zahl oder Bild, Text, beide Zähler.
// So bleibt es am Glas ein Bildschirm, auch wenn die Hauptplatine nach dem Hebel noch 5 s auf der Bezugsseite bleibt und dann erst über die
// Hauptseite geht (or_anzeige.c, NACH_BEZUG_S). Auf der Hauptseite nur, solange 36 verlangt ist: Kommt sie nicht, ist dort alles wie immer
bool nanz_w_tafel(const nanz_t *n, bool haupt, uint16_t *w)
{
    const bool dort = n->seite == NANZ_S_BEZUG;
    if (!deckt(n)) return false;
    if (haupt ? !nanz_w_nach_zug(n) && !(n->seite == NANZ_S_HAUPT && n->wunsch == NANZ_S_SPUELEN) : !dort && !gefuehrt(n->sp)) return false;
    // Vor dem Zug steht über der Bezugsseite schon die 10 bereit, auch wenn der Hebel mitten in der Pause wieder hochgeht
    const bool bevor = !haupt && !n->sp_zug && !nanz_w_nach_zug(n);
    const nsh_spuel_t was = bevor ? NSH_SP_SPUELEN : anweisung(n);
    if (was == NSH_SP_N) return false;
    nsh_kopie(w, NANZ_S_SPUELEN, 0, 0, 319, 479, 0);
    anweisung_kopieren(n, was, bevor ? NANZ_SPUEL_S : was == NSH_SP_SPUELEN || was == NSH_SP_PAUSE ? rest_s(n) : 0, w);
    const int x = n->sp_n * NSH_SPUEL_STAND_B;
    nsh_kopie_nach(w, NSH_SPUEL_SEITE + 1, x, NSH_SPUEL_STAND_AB, x + NSH_SPUEL_STAND_B - 1, NSH_SPUEL_STAND_AB + NSH_SPUEL_STAND_H - 1,
                   NSH_SPUEL_STAND_X, NSH_SPUEL_STAND_Y);
    return true;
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
    if (block == NANZ_BL_SP_BILD) {
        const nsh_spuel_t was = anweisung(n);
        if (was != NSH_SP_N) anweisung_kopieren(n, was, was == NSH_SP_PAUSE || was == NSH_SP_SPUELEN ? rest_s(n) : 0, w);
        const bool weiter = was == NSH_SP_SIEB;
        if (n->sp == NANZ_SP_AUS || weiter) {
            const int oben = NSH_SPUEL_H * (2 * sprache(n) + weiter);
            nsh_kopie(w, NSH_SPUEL_KNOPF, 0, oben, 319, oben + NSH_SPUEL_H - 1, 410);
        }
        return;
    }
    const int64_t ms = n->jetzt_ms;
    const bool dort = n->seite == NANZ_S_SPUELEN || n->wunsch == NANZ_S_SPUELEN;
    if (!n->sp && !dort) {                  // sonst alles 0: nichts zu sehen
        // Vorbrühen: Die Sekunden der Hauptplatine stehen auf 0, die Stoppuhr darunter zählt bis zum Beginn des Shots
        const int64_t bis = n->vorbr_lief ? n->lage.vorbr_ms - (ms - n->vorbr_ab_ms) : 0;
        if (bis > 0) {
            w[NANZ_F_SP_UHR - NANZ_VP_SPUELEN] = 2;
            zwei(&w[NANZ_F_SP_ZEIT - NANZ_VP_SPUELEN], (int)((bis + 999) / 1000));
        }
        return;
    }
    // Die Bezugsseite deckt die Tafel zu (nanz_w_tafel). Die kleine Stoppuhr zählt nur, wenn deren Worte nicht zu haben sind
    if (!n->lage.shots.da && gefuehrt(n->sp) && (n->sp_zug || anweisung(n) == NSH_SP_PAUSE)) {
        w[NANZ_F_SP_UHR - NANZ_VP_SPUELEN] = 2;
        zwei(&w[NANZ_F_SP_ZEIT - NANZ_VP_SPUELEN], rest_s(n));
    }
    const int fertig = n->sp ? n->sp_n : 0, rein = fertig < NANZ_DURCHGAENGE ? fertig : NANZ_DURCHGAENGE;
    w[NANZ_F_SP_REINIGER - NANZ_VP_SPUELEN] = ziffer(rein);
    w[NANZ_F_SP_KLAR - NANZ_VP_SPUELEN] = ziffer(fertig - rein);
}
