// Nachbildung dessen, was die Maschine ab Werk auf der Displayleitung sendet, für die Host-Tests (tasten_test.c, gesamt_test.c).
// Verhalten der Maschine:
//   - Takt 5×/s: Schreiben VP 1010–101E, dann Lesen VP 1000 ×3. Die Seite liest sie aus Wort 1 der Antwort.
//   - Auf eine Taste: im nächsten Takt Quittung (VP 1000–1002 = 0, neue Seite, 0), als eigener Rahmen danach der
//     Seitenwechsel (VP 0084 = 5A01 <Seite>), einen Takt später der neue Wert (VP 1103/1104 ±1, 1101, 1105).
//   - Menü, Heizkessel und Dampf-Soll fallen nach 60 s ohne Taste auf Seite 2 zurück.
//   - Taste 1 auf Seite 4 öffnet Seite 5, bei ausgeschaltetem Dampfkessel Seite 6 (angenommen, nicht belegt: genau
//     dieser Fall wird deshalb im Kern vorher abgelehnt bzw. nur mit Taste 8 weitergeführt).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "n_dgus.h"
#include "n_emul.h"
#include "n_kern.h"

typedef struct {
    // Weg der Rahmen: NULL = gleich in Emulation und Kern, sonst über die Leitung des Tests. Rückgabe Länge der Antwort in ant
    uint16_t (*leitung)(const uint8_t *f, uint16_t n, uint8_t *ant);
    ne_t *e;
    n_kern_t *k;            // Teil B: der Kern sieht beide Richtungen
    int64_t takt_ms;        // nächster Takt
    int64_t letzte_taste_ms;
    uint16_t seite;         // Seite laut Maschine (zuletzt gesetzt oder aus der Antwort gelesen)
    uint16_t soll_k, soll_d, dampf_an, eco, einheit;
    int stufe;              // 0 nichts offen, 1 Quittung fällig, 2 Wert fällig
    uint16_t neu_seite, wert_vp, wert;
    bool keine_quittung, wert_bleibt, still;
    uint16_t falsche_seite; // ≠ 0: Seite nach jeder seitenwechselnden Taste
    uint16_t ist_k, ist_d;  // Anzeige in °C, 0 = immer am Soll
    uint16_t heizt;         // VP 1016
    uint16_t timer_s;       // Shot-Timer VP 101E, bleibt nach dem Bezug stehen
    uint16_t tasten[64][2];
    int n_tasten;
} maschine_t;

static uint16_t rahmen(uint8_t *f, uint8_t cmd, uint16_t vp, const uint16_t *w, int n, bool lesen)
{
    uint16_t i = 3;
    f[0] = 0x5A;
    f[1] = 0xA5;
    f[i++] = cmd;
    f[i++] = (uint8_t)(vp >> 8);
    f[i++] = (uint8_t)(vp & 0xFF);
    if (lesen) {
        f[i++] = (uint8_t)n;
    } else {
        for (int k = 0; k < n; k++) {
            f[i++] = (uint8_t)(w[k] >> 8);
            f[i++] = (uint8_t)(w[k] & 0xFF);
        }
    }
    const uint16_t c = dgus_crc16_modbus(f + 3, (size_t)(i - 3));
    f[i++] = (uint8_t)(c & 0xFF);
    f[i++] = (uint8_t)(c >> 8);
    f[2] = (uint8_t)(i - 3);
    return i;
}

// Ein Rahmen der Maschine an die Emulation (und den Kern). Gibt die Antwort zurück.
static uint16_t senden(maschine_t *m, uint8_t cmd, uint16_t vp, const uint16_t *w, int n, int64_t ms, uint8_t *ant)
{
    uint8_t f[300];
    const uint16_t fn = rahmen(f, cmd, vp, w, n, cmd == 0x83);
    if (m->leitung) return m->leitung(f, fn, ant);
    if (m->k) n_kern_rahmen(m->k, N_RICHTUNG_M_D, f, fn, ms);
    const uint16_t an = ne_rahmen(m->e, f, fn, ms, ant, 300);
    if (an && m->k) n_kern_rahmen(m->k, N_RICHTUNG_D_M, ant, an, ms);
    return an;
}

static void schreiben(maschine_t *m, uint16_t vp, const uint16_t *w, int n, int64_t ms)
{
    uint8_t ant[300];
    senden(m, 0x82, vp, w, n, ms, ant);
}

static void seite_setzen(maschine_t *m, uint16_t s, int64_t ms)
{
    const uint16_t q[3] = {0, s, 0};
    schreiben(m, 0x1000, q, 3, ms);
    const uint16_t p[2] = {0x5A01, s};
    schreiben(m, 0x0084, p, 2, ms);
    m->seite = s;
}

static void handshake(maschine_t *m, int64_t ms)
{
    const uint16_t ein[10] = {2, m->eco, 0, m->soll_k, m->soll_d, m->dampf_an, 1, 2, 6, (uint16_t)(m->dampf_an ? 7 : 0)};
    schreiben(m, 0x1100, ein, 10, ms);
    const uint16_t hell[2] = {0x3F00, 0};
    schreiben(m, 0x0082, hell, 2, ms);
    seite_setzen(m, 2, ms);
    m->takt_ms = ms + 200;
    m->letzte_taste_ms = ms;
}

// Wirkung einer Taste (unbekannte Tasten: nur quittiert, Seite bleibt)
static void wirkung(maschine_t *m, uint16_t taste, uint16_t seite)
{
    m->neu_seite = seite;
    m->wert_vp = 0;
    if (taste == 11 && seite == 1) m->neu_seite = 2;
    else if (taste == 10 && seite == 23) m->neu_seite = 1;
    else if (taste == 1 && seite == 4) m->neu_seite = m->dampf_an ? 5 : 6;
    else if (taste == 9 && seite == 4) { m->eco ^= 1; m->wert_vp = 0x1101; m->wert = m->eco; }
    else if ((taste == 3 || taste == 4) && seite == 5) {
        m->soll_k = (uint16_t)(m->soll_k + (taste == 3 ? 1 : -1));
        m->wert_vp = 0x1103;
        m->wert = m->soll_k;
    } else if (taste == 8 && (seite == 5 || seite == 6)) {
        m->dampf_an = seite == 5 ? 0 : 1;
        m->neu_seite = seite == 5 ? 6 : 5;
        m->wert_vp = 0x1105;
        m->wert = m->dampf_an;
    } else if (taste == 47 && (seite == 5 || seite == 7)) m->neu_seite = 4;
    else if (taste == 2 && seite == 5) m->neu_seite = 7;
    else if ((taste == 5 || taste == 6) && seite == 7) {
        m->soll_d = (uint16_t)(m->soll_d + (taste == 5 ? 1 : -1));
        m->wert_vp = 0x1104;
        m->wert = m->soll_d;
    }
    if (m->falsche_seite && m->neu_seite != seite) m->neu_seite = m->falsche_seite;
}

static void maschine_takt(maschine_t *m, int64_t ms)
{
    if (m->still || ms < m->takt_ms) return;
    m->takt_ms += 200;
    if (m->stufe == 1) {   // Quittung, danach als eigener Rahmen der Seitenwechsel
        const uint16_t q[3] = {0, m->neu_seite, 0};
        schreiben(m, 0x1000, q, 3, ms);
        if (m->neu_seite != m->seite) {
            const uint16_t p[2] = {0x5A01, m->neu_seite};
            schreiben(m, 0x0084, p, 2, ms);
            if (m->neu_seite == 1 || m->seite == 1) {
                const uint16_t hell[2] = {(uint16_t)(m->neu_seite == 1 ? 0x0A00 : 0x3F00), 0};
                schreiben(m, 0x0082, hell, 2, ms);
            }
        }
        m->seite = m->neu_seite;
        m->stufe = m->wert_vp ? 2 : 0;
    } else if (m->stufe == 2) {   // einen Takt später der neue Wert
        if (!m->wert_bleibt) schreiben(m, m->wert_vp, &m->wert, 1, ms);
        m->stufe = 0;
    }
    // Rückfall nach 60 s ohne Taste (Menü, Heizkessel, Dampf-Soll)
    if ((m->seite == 4 || m->seite == 5 || m->seite == 6 || m->seite == 7) && ms - m->letzte_taste_ms > 60000)
        seite_setzen(m, 2, ms);
    // Grundtakt: VP 1010–101E, dann Abfrage VP 1000 ×3
    uint16_t w[15] = {0};
    w[0] = m->einheit;
    w[1] = (uint16_t)((m->einheit ? 0 : 1000) + (m->ist_k ? m->ist_k : m->soll_k));
    w[2] = (uint16_t)((m->einheit ? 0 : 1000) + (m->ist_d ? m->ist_d : m->soll_d));
    w[6] = m->heizt;
    w[7] = 1;
    w[8] = 2;
    w[9] = 100;
    w[10] = 112;
    w[11] = 119;
    w[12] = 112;
    w[13] = 26;
    w[14] = (uint16_t)(1000 + m->timer_s);
    schreiben(m, 0x1010, w, 15, ms);
    uint8_t ant[300];
    const uint16_t an = senden(m, 0x83, 0x1000, NULL, 3, ms, ant);
    if (an < 13) return;
    const uint16_t taste = (uint16_t)((ant[7] << 8) | ant[8]), seite = (uint16_t)((ant[9] << 8) | ant[10]);
    if (seite && seite != m->seite) {   // Seiten, die das Display selbst wechselt, erfährt die Maschine nur hier
        m->seite = seite;
        m->letzte_taste_ms = ms;        // die 60 s laufen ab dem Seitenwechsel
    }
    if (taste && m->stufe == 0 && !m->keine_quittung) {
        if (m->n_tasten < 64) {
            m->tasten[m->n_tasten][0] = taste;
            m->tasten[m->n_tasten][1] = seite;
            m->n_tasten++;
        }
        m->letzte_taste_ms = ms;
        wirkung(m, taste, seite);
        m->stufe = 1;
    }
}
