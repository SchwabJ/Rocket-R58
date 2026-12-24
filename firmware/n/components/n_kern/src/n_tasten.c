// Tastenfolgen über die Display-Emulation, siehe n_tasten.h.
#include "n_tasten.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum { NT_P_BEREIT, NT_P_MELDUNG, NT_P_TASTE, NT_P_WIRKUNG };

// Belegte Tasten des Original-Displays mit ihrer Wirkung.
//   folge, folge2: Seite nach der Taste (folge2 = zweite Möglichkeit, 0 = keine)
//   vp, delta: Prüfwert nach der Taste; delta ±1 = genau um so viel; vp 0 = kein Wert
//   kipp: Schalter, die Taste kippt VP vp zwischen 0 und 1. Gedrückt wird sie nur, wenn der Wert noch nicht am Ziel
//     der Absicht steht, und danach muss er GLEICH dem Ziel sein.
//   von, nach: Wert vor und nach der Taste, wenn das von der Seite abhängt (Dampfkessel: Taste 8 auf Seite 5 schaltet
//     aus, auf Seite 6 ein); -1 = beide Richtungen (ECO).
typedef struct {
    uint16_t taste, seite, folge, folge2, vp;
    int8_t delta;
    bool kipp;
    int8_t von, nach;
} nt_eintrag_t;

static const nt_eintrag_t TAB[] = {
    {11, 1, 2, 0, 0, 0, false, -1, -1},          // aufwecken: Seite 1 → 2 (144255.log 14:46:58)
    {10, 23, 1, 0, 0, 0, false, -1, -1},         // ⏻ Standby: Seite 23 → 1 (144255.log, Start 14:42:55; Tastencode-Tabelle)
    {1, 4, 5, 6, 0, 0, false, -1, -1},           // Menü → Heizkessel: Seite 5 (144255.log 15:22:15, 15:58:15); bei Dampfkessel aus
                                    // zeigt das Display Seite 6 (15:22:20), welche Seite Taste 1 dann öffnet, ist offen:
                                    // beides wird angenommen, die nächste Taste prüft ihre Seite selbst
    {9, 4, 4, 0, 0x1101, 0, true, -1, -1},       // ECO-Schalter kippt VP 1101, Seite bleibt (14:57:58 0 → 1,
                                                 // 15:05:05 1 → 0)
    {3, 5, 5, 0, 0x1103, +1, false, -1, -1},     // Kaffee-Soll +1 (15:58:19, 15:58:21)
    {4, 5, 5, 0, 0x1103, -1, false, -1, -1},     // Kaffee-Soll −1 (15:58:27)
    {8, 5, 6, 0, 0x1105, 0, true, 1, 0},         // Dampfkessel aus: VP 1105 1 → 0, Seite 6 (15:22:19/20)
    {8, 6, 5, 0, 0x1105, 0, true, 0, 1},         // Dampfkessel an: VP 1105 0 → 1, Seite 5 (15:23:01)
    {47, 5, 4, 0, 0, 0, false, -1, -1},          // Heizkessel, Pfeil zurück → Menü (15:58:36)
    {2, 5, 7, 0, 0, 0, false, -1, -1},           // Dampf-Soll antippen → Seite 7 (181945.log 18:21:01)
    {5, 7, 7, 0, 0x1104, +1, false, -1, -1},     // Dampf-Soll +1 (18:21:05)
    {6, 7, 7, 0, 0x1104, -1, false, -1, -1},     // Dampf-Soll −1 (18:21:10)
    {47, 7, 4, 0, 0, 0, false, -1, -1},          // Dampf-Soll, Pfeil zurück → Menü (18:21:14)
};
#define NT_TAB_N ((int)(sizeof TAB / sizeof TAB[0]))

// Seitenwechsel, die das Original-Display selbst macht (protokoll.yaml › seitenwechsel_lokal)
static const uint16_t MELDUNG[][2] = {{2, 23}, {23, 4}, {4, 2}, {12, 16}, {16, 17}};

static int eintrag(uint16_t taste, uint16_t seite)
{
    for (int i = 0; i < NT_TAB_N; i++)
        if (TAB[i].taste == taste && TAB[i].seite == seite) return i;
    return -1;
}

bool nt_belegt(uint16_t taste, uint16_t seite) { return eintrag(taste, seite) >= 0; }

static bool meldung_belegt(uint16_t von, uint16_t nach)
{
    for (size_t i = 0; i < sizeof MELDUNG / sizeof MELDUNG[0]; i++)
        if (MELDUNG[i][0] == von && MELDUNG[i][1] == nach) return true;
    return false;
}

static bool meldung_ziel_belegt(uint16_t nach)
{
    for (size_t i = 0; i < sizeof MELDUNG / sizeof MELDUNG[0]; i++)
        if (MELDUNG[i][1] == nach) return true;
    return false;
}

void nt_init(nt_t *t) { memset(t, 0, sizeof *t); }

static void text(char *aus, size_t max, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void text(char *aus, size_t max, const char *fmt, ...)
{
    if (!aus || !max) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(aus, max, fmt, ap);
    va_end(ap);
}

static void beenden(nt_t *t, ne_t *e, int64_t ms, bool ok)
{
    t->ergebnis_da = true;
    if (!ok) {
        ne_tasten_verwerfen(e, ms);   // keine Taste der abgebrochenen Folge darf noch zur Maschine
        t->z.folgen_abgebrochen++;
        memcpy(t->letzter_grund, t->grund, sizeof t->grund);
    } else {
        t->z.folgen_ok++;
        t->grund[0] = 0;
    }
    t->laeuft = false;
    t->ergebnis_ok = ok;
    t->ergebnis_id = t->id;
}

bool nt_start(nt_t *t, ne_t *e, const n_sendeauftrag_t *a, int64_t frist_ms, int64_t ms, char *grund, size_t max)
{
    char g[NT_GRUND_MAX] = "";
    if (t->laeuft) {
        text(g, sizeof g, "es läuft schon eine Tastenfolge (Absicht #%u)", (unsigned)t->id);
    } else if (a->weg.n == 0) {
        text(g, sizeof g, "leere Tastenfolge");
    } else if (e->anzahl > 0) {
        text(g, sizeof g, "in der Display-Emulation wartet noch eine andere Taste");
    } else if (!ne_beschrieben(e, NE_VP_SEITE)) {
        text(g, sizeof g, "Seite des Displays unbekannt: Die Maschine hat seit dem Start des ESP noch keine Seite gesetzt");
    } else {
        for (uint8_t i = 0; i < a->weg.n && !g[0]; i++) {
            const uint16_t ta = a->weg.s[i].taste, se = a->weg.s[i].seite;
            if (ta == 0) {
                if (!meldung_ziel_belegt(se))
                    text(g, sizeof g, "Seitenwechsel nach Seite %u ist an dieser Maschine noch nicht belegt", (unsigned)se);
                continue;
            }
            const int x = eintrag(ta, se);
            if (x < 0) {
                text(g, sizeof g, "Taste %u auf Seite %u ist an dieser Maschine noch nicht belegt", (unsigned)ta,
                     (unsigned)se);
            } else if (TAB[x].vp && !ne_beschrieben(e, TAB[x].vp)) {
                text(g, sizeof g, "Wert in VP %04X unbekannt: Die Maschine hat ihn seit dem Start des ESP nicht gesendet",
                     (unsigned)TAB[x].vp);
            } else if (TAB[x].kipp && (!a->hat_wert || (a->wert != 0 && a->wert != 1))) {
                text(g, sizeof g, "Schalter-Taste %u ohne Zielwert (an/aus) in der Absicht", (unsigned)ta);
            }
        }
    }
    if (g[0]) {
        t->z.abgelehnt++;
        memcpy(t->letzter_grund, g, sizeof g);
        text(grund, max, "%s", g);
        return false;
    }
    t->ziel = a->hat_wert && (a->wert == 0 || a->wert == 1) ? (int16_t)a->wert : -1;
    // Schalter schon am Ziel (z. B. Dampfkessel schon aus): keine Taste, auch keine Navigation. Sonst könnte die
    // Kipp-Taste das Gegenteil bewirken.
    {
        int kipp = 0, am_ziel = 0;
        for (uint8_t i = 0; i < a->weg.n; i++) {
            const int x = a->weg.s[i].taste ? eintrag(a->weg.s[i].taste, a->weg.s[i].seite) : -1;
            if (x < 0 || !TAB[x].kipp) continue;
            kipp++;
            if (ne_wort(e, TAB[x].vp) == (uint16_t)t->ziel) am_ziel++;
        }
        if (kipp > 0 && am_ziel == kipp) {
            t->z.kipp_am_ziel++;
            t->z.folgen_ok++;
            t->id = a->id;
            t->grund[0] = 0;
            t->ergebnis_da = true;
            t->ergebnis_ok = true;
            t->ergebnis_id = a->id;
            if (grund && max) grund[0] = 0;
            return true;
        }
    }
    t->laeuft = true;
    t->id = a->id;
    t->absicht = a->absicht;
    t->lokal = a->quelle && strcmp(a->quelle, "lokal") == 0;
    t->weg = a->weg;
    t->frist_ms = frist_ms;
    t->i = 0;
    t->phase = NT_P_BEREIT;
    t->seit_ms = ms;
    t->seite = ne_wort(e, NE_VP_SEITE);
    t->grund[0] = 0;
    t->ergebnis_da = false;
    if (grund && max) grund[0] = 0;
    nt_schritt(t, e, ms);
    return true;
}

// Eine Phase weiter. true = gleich noch einmal prüfen (Phase hat gewechselt).
static bool weiter(nt_t *t, ne_t *e, int64_t ms);

void nt_schritt(nt_t *t, ne_t *e, int64_t ms)
{
    for (int n = 0; n < 8 && t->laeuft; n++)
        if (!weiter(t, e, ms)) break;
}

#define ABBRUCH(...)                                    \
    do {                                                \
        text(t->grund, sizeof t->grund, __VA_ARGS__);   \
        beenden(t, e, ms, false);                       \
        return false;                                   \
    } while (0)

static bool weiter(nt_t *t, ne_t *e, int64_t ms)
{
    if (ms > t->frist_ms) ABBRUCH("Frist der Absicht abgelaufen (Schritt %u von %u)", t->i + 1u, (unsigned)t->weg.n);
    switch (t->phase) {
    case NT_P_BEREIT: {
        if (t->i >= t->weg.n) {
            beenden(t, e, ms, true);
            return false;
        }
        const uint16_t ta = t->weg.s[t->i].taste, se = t->weg.s[t->i].seite;
        t->gelesen0 = e->z.seite_gelesen;
        t->geschrieben0 = e->z.seite_geschrieben;
        t->wechsel0 = e->z.seitenwechsel;
        if (ta == 0) {   // das Display wechselt selbst die Seite
            if (!meldung_belegt(t->seite, se))
                ABBRUCH("Display steht auf Seite %u, der Wechsel nach Seite %u ist nicht belegt", (unsigned)t->seite,
                        (unsigned)se);
            ne_seite_selbst(e, se);
            t->seite = se;
            t->z.seitenmeldungen++;
            t->phase = NT_P_MELDUNG;
            t->seit_ms = ms;
            return true;
        }
        const int soll = eintrag(ta, se);
        if (soll < 0)
            ABBRUCH("Taste %u auf Seite %u ist an dieser Maschine noch nicht belegt", (unsigned)ta, (unsigned)se);
        if (TAB[soll].vp && !ne_beschrieben(e, TAB[soll].vp))
            ABBRUCH("Wert in VP %04X unbekannt: Die Maschine hat ihn seit dem Start des ESP nicht gesendet",
                    (unsigned)TAB[soll].vp);
        int x = soll;
        if (TAB[soll].kipp) {
            // Schalter: unmittelbar vor der Taste den Wert lesen. Steht er schon am Ziel, keine Taste.
            const uint16_t w = ne_wort(e, TAB[soll].vp);
            if (t->ziel < 0) ABBRUCH("Schalter-Taste %u ohne Zielwert", (unsigned)ta);
            if (w == (uint16_t)t->ziel) {
                t->z.kipp_am_ziel++;
                t->i++;
                return true;
            }
            // Die Taste auf der Seite, auf der das Display steht (Dampfkessel aus: Seite 6 statt 5). Nur wenn ihre
            // belegte Wirkung genau vom Ist- auf den Zielwert führt.
            x = eintrag(ta, t->seite);
            if (x < 0 || !TAB[x].kipp || TAB[x].vp != TAB[soll].vp)
                ABBRUCH("Seite stimmt nicht: Taste %u gehört auf Seite %u, das Display steht auf Seite %u", (unsigned)ta,
                        (unsigned)se, (unsigned)t->seite);
            if ((TAB[x].von >= 0 && TAB[x].von != w) || (TAB[x].nach >= 0 && TAB[x].nach != t->ziel))
                ABBRUCH("Taste %u auf Seite %u passt nicht: VP %04X steht auf %u, Ziel %d", (unsigned)ta,
                        (unsigned)t->seite, (unsigned)TAB[x].vp, (unsigned)w, (int)t->ziel);
        } else if (t->seite != se) {
            ABBRUCH("Seite stimmt nicht: Taste %u gehört auf Seite %u, das Display steht auf Seite %u", (unsigned)ta,
                    (unsigned)se, (unsigned)t->seite);
        }
        if (ms < t->naechste_ms) return false;
        if (e->anzahl > 0) ABBRUCH("in der Display-Emulation wartet noch eine andere Taste");
        t->eintrag = (uint8_t)x;
        t->wert0 = TAB[x].vp ? ne_wort(e, TAB[x].vp) : 0;
        t->quitt0 = e->z.tasten_quittiert;
        t->verworfen0 = e->z.tasten_verworfen;
        if (!ne_taste(e, ta, t->seite, t->lokal, ms)) ABBRUCH("Taste %u ließ sich nicht einreihen", (unsigned)ta);
        t->z.tasten++;
        t->phase = NT_P_TASTE;
        t->seit_ms = ms;
        return true;
    }
    case NT_P_MELDUNG:
        if (e->z.seitenwechsel != t->wechsel0 || e->z.seite_geschrieben != t->geschrieben0)
            ABBRUCH("die Maschine hat während der Seitenmeldung %u selbst die Seite gesetzt", (unsigned)t->seite);
        if (e->z.seite_gelesen - t->gelesen0 >= NT_GELESEN_MIN) {
            t->i++;
            t->phase = NT_P_BEREIT;
            return true;
        }
        if (ms - t->seit_ms > NT_FRIST_MS)
            ABBRUCH("die Maschine fragt das Display nicht ab (Seitenmeldung %u)", (unsigned)t->seite);
        return false;
    case NT_P_TASTE: {
        const nt_eintrag_t *x = &TAB[t->eintrag];
        if (e->z.tasten_quittiert != t->quitt0) {
            t->phase = NT_P_WIRKUNG;
            t->seit_ms = ms;
            t->naechste_ms = ms + NT_ABSTAND_MS;
            return true;
        }
        if (e->z.tasten_verworfen != t->verworfen0 || ms - t->seit_ms > NT_TASTE_FRIST_MS)
            ABBRUCH("keine Quittung der Maschine für Taste %u auf Seite %u", (unsigned)x->taste, (unsigned)x->seite);
        return false;
    }
    case NT_P_WIRKUNG: {
        const nt_eintrag_t *x = &TAB[t->eintrag];
        // Seite: Schreiben auf 0x0084 (Seitenwechsel) zählt vor einem Schreiben auf VP 1001
        bool signal = false;
        uint16_t neu = 0;
        if (e->z.seitenwechsel != t->wechsel0) {
            signal = true;
            neu = e->seite;
        } else if (e->z.seite_geschrieben != t->geschrieben0) {
            signal = true;
            neu = ne_wort(e, NE_VP_SEITE);
        }
        bool seite_ok;
        if (signal) {
            if (neu != x->folge && (x->folge2 == 0 || neu != x->folge2))
                ABBRUCH("die Maschine wechselt nach Taste %u auf Seite %u statt auf Seite %u", (unsigned)x->taste,
                        (unsigned)neu, (unsigned)x->folge);
            seite_ok = true;
        } else {
            seite_ok = x->folge == x->seite && x->folge2 == 0;   // Seite bleibt: kein Wechsel nötig
        }
        bool wert_ok = true;
        uint16_t w = 0;
        if (x->vp) {
            w = ne_wort(e, x->vp);
            wert_ok = false;
            if (x->kipp) {   // Schalter: der neue Wert muss gleich dem Ziel sein, nicht nur anders
                if (w == (uint16_t)t->ziel) wert_ok = true;
                else if (w != t->wert0)
                    ABBRUCH("Wert springt falsch: VP %04X von %u auf %u nach Taste %u (Ziel %d)", (unsigned)x->vp,
                            (unsigned)t->wert0, (unsigned)w, (unsigned)x->taste, (int)t->ziel);
            } else if (w != t->wert0) {
                if (w != (uint16_t)(t->wert0 + x->delta))
                    ABBRUCH("Wert springt falsch: VP %04X von %u auf %u nach Taste %u (erwartet %u)", (unsigned)x->vp,
                            (unsigned)t->wert0, (unsigned)w, (unsigned)x->taste,
                            (unsigned)(uint16_t)(t->wert0 + x->delta));
                wert_ok = true;
            }
        }
        if (seite_ok && wert_ok) {
            if (signal) t->seite = neu;
            t->i++;
            t->phase = NT_P_BEREIT;
            return true;
        }
        if (ms - t->seit_ms > NT_FRIST_MS) {
            if (!seite_ok)
                ABBRUCH("die Maschine wechselt nach Taste %u nicht auf Seite %u", (unsigned)x->taste, (unsigned)x->folge);
            ABBRUCH("Wert ändert sich nicht nach Taste %u (VP %04X bleibt %u)", (unsigned)x->taste, (unsigned)x->vp,
                    (unsigned)w);
        }
        return false;
    }
    default:
        ABBRUCH("interner Fehler (Phase %u)", (unsigned)t->phase);
    }
}

bool nt_abbrechen(nt_t *t, ne_t *e, uint16_t id, int64_t ms, const char *grund)
{
    if (!t->laeuft || t->id != id) return false;
    text(t->grund, sizeof t->grund, "%s", grund && grund[0] ? grund : "vom Kern abgebrochen");
    beenden(t, e, ms, false);
    t->ergebnis_da = false;   // der Kern weiß es schon
    return true;
}

bool nt_ergebnis(nt_t *t, uint16_t *id, bool *ok, char *grund, size_t max)
{
    if (!t->ergebnis_da) return false;
    t->ergebnis_da = false;
    if (id) *id = t->ergebnis_id;
    if (ok) *ok = t->ergebnis_ok;
    text(grund, max, "%s", t->ergebnis_ok ? "" : t->grund);
    return true;
}
