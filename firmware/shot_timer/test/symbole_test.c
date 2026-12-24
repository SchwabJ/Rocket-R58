// Regel für die Symbole, dazu an den Kurven, die am 23.12.2026 an der Maschine gemessen wurden
#include <stdio.h>
#include "st_protokoll.h"
#include "st_symbole.h"
#include "../../n/test/lernen_messung.h"

static int zahl, fehler;
#define P(b) do { zahl++; if (!(b)) { fehler++; printf("  FEHLER Zeile %d: %s\n", __LINE__, #b); } } while (0)
#define KA ST_L_KAFFEE
#define DA ST_L_DAMPF
#define PU ST_L_PUMPE
#define FU ST_L_FUELLT

static st_symbole_t s;
static uint32_t uhr;
static st_maschine_t bereit(void) { return (st_maschine_t){9600, 12300, 9600, 12300, 20, 7, false, false, false, false, false}; }
static void neu(void) { s = (st_symbole_t){0}; uhr = 0xFFFFF000u; }

// sek lang alle 100 ms, der Dampfkessel ändert sich dabei um k_s (0,01 K je s). Rückgabe: Bits am Ende, *je: alle, die vorkamen
static uint8_t lauf(st_maschine_t *m, double sek, double k_s, uint8_t *je)
{
    const double t0 = m->t_dampf;
    uint8_t l = 0;
    for (int i = 1; i <= (int)(sek * 10); i++) {
        m->t_dampf = (int16_t)(t0 + k_s * i / 10);
        l = st_symbole(&s, m, uhr += 100);
        if (je) *je |= l;
    }
    return l;
}

static void kurve(const lernmess_t *d, int n, int soll, bool dampf)
{
    st_maschine_t m = bereit();
    bool zog = false;
    neu();
    m.soll_dampf = (int16_t)(dampf ? soll : 12300);
    for (int i = 0; i < n; i++) {
        if (dampf) { m.t_dampf = d[i].t; m.stell_dampf = d[i].u; } else { m.t_kaffee = d[i].t; m.stell_kaffee = d[i].u; }
        (void)st_symbole(&s, &m, uhr += 500);
        zog |= s.zieht;
    }
    P(!zog);                               // Abkühlen, Aufheizen und Halten sind kein Dampfbezug
}

int main(void)
{
    uint8_t je;
    st_maschine_t m = bereit();
    // Bereit: Beide halten warm, kein Logo
    neu(); je = 0; lauf(&m, 60, 0, &je); P(je == 0);
    // Aufheizen: beide, nur Kaffee, nur Dampf
    neu(); m = bereit(); m.heizt_auf = true; m.t_kaffee = 5000; m.t_dampf = 6000; m.stell_kaffee = m.stell_dampf = 50; P(lauf(&m, 5, 0, 0) == (KA | DA));
    m.t_dampf = 12290; m.stell_dampf = 7; P(lauf(&m, 5, 0, 0) == KA);
    m.t_kaffee = 9595; m.t_dampf = 11000; m.stell_kaffee = 20; m.stell_dampf = 80; P(lauf(&m, 1, 0, 0) == DA);
    m.t_dampf = 12280; m.stell_dampf = 15; P(lauf(&m, 5, 0, 0) == KA);   // letzte Zehntel: wer mehr heizt
    // Grenze flackert nicht
    neu(); m = bereit(); m.t_kaffee = 9499; P(lauf(&m, 1, 0, 0) == KA);
    m.t_kaffee = 9520; P(lauf(&m, 1, 0, 0) == KA); m.t_kaffee = 9575; P(lauf(&m, 1, 0, 0) == 0); m.t_kaffee = 9520; P(lauf(&m, 1, 0, 0) == 0);
    // Eben bereit geworden: die letzten Zehntel sind kein Nachheizen mehr, ein neuer Einbruch über 1 K schon
    neu(); m = bereit(); m.t_dampf = 11000; m.stell_dampf = 50; P(lauf(&m, 5, 0, 0) == DA);
    m.t_dampf = 12210; P(lauf(&m, 5, 0, 0) == DA);
    m.durchgewaermt = true; P(lauf(&m, 5, 0, 0) == 0);
    m.t_dampf = 12190; P(lauf(&m, 1, 0, 0) == DA);
    m.t_dampf = 12210; P(lauf(&m, 1, 0, 0) == DA);
    // Nur Espresso: Der Dampfkessel bekommt im Bezug keine Heizung und kühlt so schnell ab wie gemessen
    neu(); m = bereit(); lauf(&m, 5, 0, 0);
    m.bezug = m.pumpe = true; m.stell_kaffee = 100; m.stell_dampf = 0; je = 0; lauf(&m, 60, -4.3, &je); P(je == (PU | KA));
    // Espresso, nach 10 s kommt Dampf dazu, dann ist der Hahn wieder zu
    neu(); m = bereit(); lauf(&m, 5, 0, 0);
    m.bezug = m.pumpe = true; P(lauf(&m, 10, 0, 0) == (PU | KA));
    P(lauf(&m, 4, -30, 0) == (PU | KA | DA));
    je = 0xFF; for (int i = 0; i < 100; i++) je &= lauf(&m, 0.1, 0, 0); P(je == (PU | KA | DA));   // Heizung hält dagegen
    P(lauf(&m, 5, 5, 0) == (PU | KA));
    // Nur Dampf, ohne Bezug
    neu(); m = bereit(); lauf(&m, 5, 0, 0); m.stell_dampf = 100; P(lauf(&m, 5, -30, 0) == DA);
    // Füllen kühlt auch, das ist kein Dampfbezug
    neu(); m = bereit(); m.soll_dampf = 12300; lauf(&m, 5, 0, 0); m.bezug = m.fuellt = true; P(lauf(&m, 4, -30, 0) == (FU | KA));
    m.fuellt = false; je = 0; lauf(&m, 20, -15, &je); P(je == KA);
    // Fühler fehlt, Lücke im STATUS
    neu(); m = bereit(); lauf(&m, 5, 0, 0); m.t_dampf = INT16_MIN; P(st_symbole(&s, &m, uhr += 100) == 0);
    neu(); m = bereit(); lauf(&m, 5, 0, 0); uhr += 60000; m.t_dampf = 12210; P(st_symbole(&s, &m, uhr += 100) == 0 && !s.zieht);
#define K(d, soll, dampf) kurve(d, (int)(sizeof d / sizeof d[0]), soll, dampf)
    K(MESS_DAMPF_1, 12300, true); K(MESS_DAMPF_2, 12300, true); K(MESS_KAFFEE_1, 0, false); K(MESS_KAFFEE_2, 0, false);
    printf("Symbole: %d Prüfungen, %d Fehler\n", zahl, fehler);
    return fehler != 0;
}
