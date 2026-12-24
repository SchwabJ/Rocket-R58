// Display-Emulation zur Maschine, siehe n_emul.h.
#include "n_emul.h"
#include <stdlib.h>
#include <string.h>

#define NE_PAUSE_MS 100   // Abstand nach einer quittierten Taste, bevor die nächste in 0x1000 steht

// Dünne Tabelle statt 64K Wörtern: offene Adressierung mit linearem Sondieren, nie gelöscht.
// vp == NE_LEER heißt frei (VP 0xFFFF kommt auf der Leitung nicht vor und wird nicht gespeichert).
#define NE_LEER 0xFFFF

static uint32_t streuen(uint16_t vp) { return ((uint32_t)vp * 2654435761u) >> 16; }

// Platz der VP: gefunden (true) oder der freie Platz, an den sie gehört (false). Tabelle nie ganz voll (NE_MAX_BELEGT).
static bool suchen(const ne_t *e, uint16_t vp, uint16_t *platz)
{
    uint16_t i = (uint16_t)(streuen(vp) & (NE_TABELLE - 1));
    for (uint16_t n = 0; n < NE_TABELLE; n++, i = (uint16_t)((i + 1) & (NE_TABELLE - 1))) {
        if (e->tab[i].vp == vp) {
            *platz = i;
            return true;
        }
        if (e->tab[i].vp == NE_LEER) {
            *platz = i;
            return false;
        }
    }
    return false;   // unerreichbar: NE_MAX_BELEGT lässt Plätze frei
}

ne_t *ne_neu(void)
{
    ne_t *e = calloc(1, sizeof *e);
    if (e) ne_neu_beginnen(e);
    return e;
}

void ne_neu_beginnen(ne_t *e)
{
    for (uint16_t i = 0; i < NE_TABELLE; i++) {
        e->tab[i].vp = NE_LEER;
        e->tab[i].w = 0;
    }
    e->belegt = 0;
    e->seite = 0xFFFF;
    e->kopf = e->anzahl = 0;
    e->taste_steht = e->taste_gelesen = e->letzte_lokal = false;
    e->taste_seit_ms = 0;
}

void ne_frei(ne_t *e) { free(e); }

uint16_t ne_belegt(const ne_t *e) { return e->belegt; }

uint16_t ne_wort(const ne_t *e, uint16_t vp)
{
    uint16_t i;
    return suchen(e, vp, &i) ? e->tab[i].w : 0;
}

bool ne_beschrieben(const ne_t *e, uint16_t vp)
{
    uint16_t i;
    return suchen(e, vp, &i);
}

void ne_wort_setzen(ne_t *e, uint16_t vp, uint16_t w)
{
    uint16_t i;
    if (vp == NE_LEER) {
        e->z.tabelle_voll++;
        return;
    }
    if (!suchen(e, vp, &i)) {
        if (e->belegt >= NE_MAX_BELEGT) {   // voll: Schreiben ignorieren und zählen, nie abstürzen
            e->z.tabelle_voll++;
            return;
        }
        e->tab[i].vp = vp;
        e->belegt++;
    }
    e->tab[i].w = w;
}

void ne_seite_selbst(ne_t *e, uint16_t seite) { ne_wort_setzen(e, NE_VP_SEITE, seite); }

// Rahmenende: Länge und (bei crc) CRC16/Modbus über CMD … Daten
static uint16_t abschliessen(uint8_t *aus, uint16_t n, bool crc)
{
    if (crc) {
        const uint16_t c = dgus_crc16_modbus(aus + 3, (size_t)(n - 3));
        aus[n++] = (uint8_t)(c & 0xFF);
        aus[n++] = (uint8_t)(c >> 8);
    }
    aus[2] = (uint8_t)(n - 3);
    return n;
}

uint16_t ne_ok_antwort(bool crc, uint8_t *aus, uint16_t max)
{
    if (max < 8) return 0;
    aus[0] = 0x5A;
    aus[1] = 0xA5;
    aus[3] = 0x82;
    aus[4] = 0x4F;   // 'O'
    aus[5] = 0x4B;   // 'K'
    return abschliessen(aus, 6, crc);
}

uint16_t ne_lese_antwort(const ne_t *e, uint16_t vp, uint8_t n, bool crc, uint8_t *aus, uint16_t max)
{
    // LEN = 1 (CMD) + 3 (VP, n) + 2n (+ 2 CRC) muss in ein Byte passen
    const uint32_t gesamt = 3u + 1u + 3u + 2u * n + (crc ? 2u : 0u);
    if (n == 0 || gesamt - 3u > 255u || gesamt > max) return 0;
    aus[0] = 0x5A;
    aus[1] = 0xA5;
    aus[3] = 0x83;
    aus[4] = (uint8_t)(vp >> 8);
    aus[5] = (uint8_t)(vp & 0xFF);
    aus[6] = n;
    uint16_t i = 7;
    for (uint16_t k = 0; k < n; k++) {
        const uint16_t w = ne_wort(e, (uint16_t)(vp + k));
        aus[i++] = (uint8_t)(w >> 8);
        aus[i++] = (uint8_t)(w & 0xFF);
    }
    return abschliessen(aus, i, crc);
}

// ------------------------------------------------------------------ Tasten
static void taste_auflegen(ne_t *e, int64_t ms)
{
    if (e->anzahl == 0 || e->taste_steht || ms < e->taste_seit_ms) return;
    const ne_taste_t *t = &e->schlange[e->kopf];
    ne_wort_setzen(e, NE_VP_TASTE, t->code);
    ne_wort_setzen(e, NE_VP_SEITE, t->seite);
    e->taste_steht = true;
    e->taste_gelesen = false;
    e->taste_seit_ms = ms;
}

static void taste_fertig(ne_t *e, bool quittiert, int64_t ms)
{
    const ne_taste_t *t = &e->schlange[e->kopf];
    if (quittiert) {
        e->z.tasten_quittiert++;
        e->letzte_lokal = t->lokal;
    } else {
        e->z.tasten_verworfen++;
        if (ne_wort(e, NE_VP_TASTE) == t->code) ne_wort_setzen(e, NE_VP_TASTE, 0);
    }
    e->kopf = (uint8_t)((e->kopf + 1) % NE_SCHLANGE);
    e->anzahl--;
    e->taste_steht = false;
    e->taste_gelesen = false;
    e->taste_seit_ms = ms + NE_PAUSE_MS;   // frühestens dann die nächste
}

bool ne_taste(ne_t *e, uint16_t code, uint16_t seite, bool lokal, int64_t ms)
{
    if (e->anzahl >= NE_SCHLANGE || code == 0) return false;
    const uint8_t i = (uint8_t)((e->kopf + e->anzahl) % NE_SCHLANGE);
    e->schlange[i] = (ne_taste_t){.code = code, .seite = seite, .lokal = lokal};
    e->anzahl++;
    taste_auflegen(e, ms);
    return true;
}

void ne_tasten_verwerfen(ne_t *e, int64_t ms)
{
    while (e->anzahl > 0) {
        if (!e->taste_steht) {   // noch nicht aufgelegt: nur aus der Schlange nehmen
            e->kopf = (uint8_t)((e->kopf + 1) % NE_SCHLANGE);
            e->anzahl--;
            e->z.tasten_verworfen++;
            continue;
        }
        taste_fertig(e, false, ms);
    }
}

void ne_schritt(ne_t *e, int64_t ms)
{
    if (e->taste_steht && ms - e->taste_seit_ms > NE_TASTE_FRIST_MS) taste_fertig(e, false, ms);
    taste_auflegen(e, ms);
}

// ------------------------------------------------------------------ Rahmen der Maschine
uint16_t ne_rahmen(ne_t *e, const uint8_t *f, uint16_t n, int64_t ms, uint8_t *aus, uint16_t max)
{
    const dgus_rahmen_t r = dgus_kanal_rahmen(&e->kanal, f, n);
    e->z.rahmen++;
    if (!r.gueltig || r.da < r.dn) return 0;
    if (r.crc == DGUS_CRC_FALSCH) {
        e->z.crc_fehler++;   // das Display verwirft solche Rahmen ohne Antwort
        return 0;
    }
    const bool crc = r.crc == DGUS_CRC_OK;
    uint16_t antwort = 0;
    if (r.cmd == 0x82 && r.dn >= 4 && (r.dn % 2) == 0) {
        e->z.schreiben++;
        const uint16_t vp = (uint16_t)((r.d[0] << 8) | r.d[1]);
        const uint16_t k = (uint16_t)((r.dn - 2) / 2);
        bool taste_ueberschrieben = false;
        for (uint16_t i = 0; i < k; i++) {
            const uint16_t a = (uint16_t)(vp + i);
            const uint16_t w = (uint16_t)((r.d[2 + 2 * i] << 8) | r.d[3 + 2 * i]);
            ne_wort_setzen(e, a, w);
            if (a == NE_VP_TASTE) taste_ueberschrieben = true;
            if (a == NE_VP_SEITE) e->z.seite_geschrieben++;
        }
        if (vp == NE_VP_SEITE_WECHSELN && k >= 2 && ne_wort(e, NE_VP_SEITE_WECHSELN) == 0x5A01) {
            e->seite = ne_wort(e, NE_VP_SEITE_WECHSELN + 1);
            e->z.seitenwechsel++;
        }
        if (taste_ueberschrieben && e->taste_steht) {
            if (e->taste_gelesen) {
                taste_fertig(e, true, ms);   // Maschine hat gelesen und quittiert
            } else {
                // Die Maschine schreibt 0x1000, bevor sie die Taste gelesen hat (z. B. Seitenwechsel):
                // Taste wieder hinlegen, sonst ginge sie verloren.
                const ne_taste_t *t = &e->schlange[e->kopf];
                ne_wort_setzen(e, NE_VP_TASTE, t->code);
                ne_wort_setzen(e, NE_VP_SEITE, t->seite);
                e->z.tasten_erneuert++;
            }
        }
        antwort = ne_ok_antwort(crc, aus, max);
    } else if (r.cmd == 0x83 && r.dn == 3) {
        e->z.lesen++;
        const uint16_t vp = (uint16_t)((r.d[0] << 8) | r.d[1]);
        const uint8_t k = r.d[2];
        antwort = ne_lese_antwort(e, vp, k, crc, aus, max);
        if (antwort && vp <= NE_VP_SEITE && (uint32_t)vp + k > NE_VP_SEITE) e->z.seite_gelesen++;
        if (antwort && e->taste_steht && !e->taste_gelesen && vp <= NE_VP_TASTE &&
            (uint32_t)vp + k > NE_VP_TASTE && ne_wort(e, NE_VP_TASTE) == e->schlange[e->kopf].code) {
            e->taste_gelesen = true;
            e->taste_seit_ms = ms;
        }
    } else {
        e->z.unbekannt++;
    }
    taste_auflegen(e, ms);
    return antwort;
}
