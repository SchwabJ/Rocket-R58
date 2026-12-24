// Nachgebautes DWIN für die Host-Tests (dwin_test.c, gesamt_test.c): zerlegt jede Ausgabe von N streng, quittiert, beantwortet
// Lesen und meldet Tasten. T5L ohne CRC, T5 mit CRC und ohne eigene Meldungen (dwin_satz.h). Genau eines je Programm (V).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "dwin_satz.h"

typedef struct {
    uint16_t vp[0x10000];
    int seite, wechsel;
    bool auto_upload, stumm, taub;     // taub: was der ESP sendet, geht verloren
    bool seite_null;      // 0x0014 meldet immer 0, egal welche Seite steht
    int unzulaessig;
    uint8_t an[8192];
    size_t an_n;
} vd_t;
static vd_t V;

// T5: jeder Rahmen mit CRC16/Modbus (hier selbst gerechnet), nichts von sich aus, Helligkeit in Stufen 0–63
#ifdef DW_T5
#define VD_CRC 2
#define VD_UPLOAD false
#define STUFE(prozent) ((prozent) == 100 ? 63 : (prozent) == 40 ? 25 : 1000)
#define HELL_WORT(prozent) (STUFE(prozent) << 8)
#else
#define VD_CRC 0
#define VD_UPLOAD true
#define STUFE(prozent) (prozent)
#define HELL_WORT(prozent) ((prozent) << 8 | (prozent))
#endif
static uint16_t vd_crc(const uint8_t *b, size_t n)
{
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= *b++;
        for (int i = 0; i < 8; i++) c = (uint16_t)(c & 1 ? c >> 1 ^ 0xA001 : c >> 1);
    }
    return c;
}

static void vd_roh(const uint8_t *b, size_t n)
{
    if (V.stumm || V.an_n + n > sizeof V.an) return;
    memcpy(V.an + V.an_n, b, n);
    V.an_n += n;
}

// Antwort ohne CRC gebaut, Länge und CRC kommen hier dazu
static void vd_antwort(const uint8_t *b, size_t n)
{
    uint8_t a[310];
    memcpy(a, b, n);
    a[2] = (uint8_t)(n - 3 + VD_CRC);
    uint16_t c = vd_crc(b + 3, n - 3);
    a[n] = (uint8_t)(c & 0xFF);
    a[n + 1] = (uint8_t)(c >> 8);
    vd_roh(a, n + VD_CRC);
}

static void vd_rahmen(const uint8_t *f)
{
    int len = f[2] - VD_CRC;
    uint8_t cmd = f[3];
    if (len < 3 || (VD_CRC && vd_crc(f + 3, (size_t)len) != (f[3 + len] | f[4 + len] << 8))) {
        V.unzulaessig++;
        return;
    }
    uint16_t adr = (uint16_t)(f[4] << 8 | f[5]);
    if (cmd == 0x82 && len >= 5 && (len - 3) % 2 == 0) {
        int w = (len - 3) / 2;
        if (adr == DW_VP_SEITE_WECHSELN) {
            if (w != 2 || f[6] != 0x5A || f[7] != 0x01 || f[8] != 0) {
                V.unzulaessig++;
                return;
            }
            V.seite = f[9];
            V.wechsel++;
        } else {
            for (int i = 0; i < w; i++) V.vp[(uint16_t)(adr + i)] = (uint16_t)(f[6 + 2 * i] << 8 | f[7 + 2 * i]);
        }
        static const uint8_t ok[] = {0x5A, 0xA5, 0x03, 0x82, 0x4F, 0x4B};
        vd_antwort(ok, sizeof ok);
    } else if (cmd == 0x83 && len == 4) {
        uint8_t w = f[6], a[300] = {0x5A, 0xA5, (uint8_t)(4 + 2 * w), 0x83, f[4], f[5], w};
        for (int i = 0; i < w; i++) {
            uint16_t x = (uint16_t)(adr + i) == DW_VP_SEITE_AKTUELL ? (uint16_t)(V.seite_null ? 0 : V.seite) : V.vp[(uint16_t)(adr + i)];
            a[7 + 2 * i] = (uint8_t)(x >> 8);
            a[8 + 2 * i] = (uint8_t)(x & 0xFF);
        }
        vd_antwort(a, (size_t)(7 + 2 * w));
    } else {
        V.unzulaessig++;
    }
}

// N schickt in jedem Schritt nur ganze Rahmen
static void vd_rein(const uint8_t *b, size_t n)
{
    if (V.taub) return;
    size_t i = 0;
    while (i < n) {
        if (n - i < 4 || b[i] != 0x5A || b[i + 1] != 0xA5 || i + 3 + b[i + 2] > n) {
            V.unzulaessig++;
            return;
        }
        vd_rahmen(b + i);
        i += 3u + b[i + 2];
    }
}

static void vd_upload(uint16_t code)
{
    const uint8_t u[9] = {0x5A, 0xA5, 0x06, 0x83, DW_VP_TASTE >> 8, DW_VP_TASTE & 0xFF, 0x01, (uint8_t)(code >> 8),
                          (uint8_t)(code & 0xFF)};
    vd_antwort(u, sizeof u);
}

static void vd_druck(uint16_t code)
{
    V.vp[DW_VP_TASTE] = code;
    if (V.auto_upload) vd_upload(code);
}

static uint16_t vp(uint16_t adr)
{
    return V.vp[adr];
}
