// Leitung zwischen Originalplatine und Kern für die Host-Tests (platine_test.c, gesamt_test.c): dieselben Funktionen in derselben
// Reihenfolge wie main/leitung.c auf der Trägerplatine (Zerleger, nsw_*, Emulation, n_regel, Quellenwechsel). leitung.c selbst
// läuft nur auf dem ESP und ist hier nachgebildet, an CN4 bis auf den UART mit dem echten n_cn4.c. Genau eine Leitung je Programm.
#pragma once
#include <stdio.h>
#include <string.h>

#include "n_cn4.h"
#include "n_dgus.h"
#include "n_emul.h"
#include "n_kern.h"
#include "n_platine.h"
#include "n_regel.h"
#include "n_tasten.h"

static n_kern_t *K;
static n_regel_t R;
static nsw_t P;
static nc4_t C4;
static uint32_t g_baud;              // zuletzt eingestellt, 0 = nie umgestellt
static ne_t *E;
static nt_t T;
static dgus_parser_t Z;
static nsw_sprache_t g_quelle;
static nsw_wahl_t g_wahl;
static bool g_cn4;                   // Trägerplatine an CN4 (N_AN_CN4 in main/board.h): nur eigene Software, keine Emulation (E = NULL)
static bool g_versorgt;
static int64_t g_mono, g_wand;
static uint8_t g_raus[1 << 20];      // was wirklich auf der Leitung zur Maschine steht
static size_t g_raus_n;
static bool g_original_hoerbar;
static char g_grund[NT_GRUND_MAX];

static void b_raus(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    if (g_raus_n + n <= sizeof g_raus) memcpy(g_raus + g_raus_n, d, n);
    g_raus_n += n;
}

static void b_regel_senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    nsw_senden(&P, NSW_EIGEN, d, n, g_mono);
}

static void b_baud(void *ctx, uint32_t baudrate)
{
    (void)ctx;
    g_baud = baudrate;
}

static bool weg_ausfuehren(void *ctx, const n_sendeauftrag_t *a)
{
    (void)ctx;
    if (!g_original_hoerbar) {
        snprintf(g_grund, sizeof g_grund, "Originalsoftware der Platine nicht zu hören");
        return false;
    }
    return nt_start(&T, E, a, g_mono + (a->frist_ms - a->ms), g_mono, g_grund, sizeof g_grund);
}
static const char *weg_grund(void *ctx)
{
    (void)ctx;
    return g_grund;
}
static void weg_abbrechen(void *ctx, uint16_t id)
{
    (void)ctx;
    nt_abbrechen(&T, E, id, g_mono, "Absicht beendet");
}
static n_sendeweg_t weg_original(void)
{
    n_sendeweg_t w = {0};
    if (!P.freigabe || g_cn4) return w;
    w.ausfuehren = weg_ausfuehren;
    w.grund = weg_grund;
    w.abbrechen = weg_abbrechen;
    return w;
}

// wie ausgabe() in leitung.c
static void b_ausgabe(void *ctx, dgus_art_t art, const uint8_t *d, uint16_t n)
{
    (void)ctx;
    if (art == DGUS_ART_RAHMEN) nsw_dgus(&P, d, n, g_mono);
    if (g_quelle == NSW_EIGEN) return;
    if (art == DGUS_ART_ROH) n_kern_roh_bytes(K, N_RICHTUNG_M_D, n);
    else if (art == DGUS_ART_RAHMEN) n_kern_rahmen(K, N_RICHTUNG_M_D, d, n, g_wand);
    else n_kern_bruch(K, N_RICHTUNG_M_D);
    if (art != DGUS_ART_RAHMEN || !E) return;
    uint8_t a[DGUS_MAX];
    const uint16_t an = ne_rahmen(E, d, n, g_mono, a, sizeof a);
    if (an && nsw_senden(&P, NSW_ORIGINAL, a, an, g_mono)) n_kern_rahmen(K, N_RICHTUNG_D_M, a, an, g_wand);
}

// wie leitung_platine_wahl() in leitung.c
static void b_platine_wahl(void) { g_wahl = g_cn4 ? NSW_W_EIGEN : (nsw_wahl_t)n_kern_platine_wahl(K); }

// wie quelle_pruefen() in leitung.c
static void b_quelle_pruefen(void)
{
    nsw_wahl(&P, g_wahl);
    nsw_versorgung(&P, g_versorgt);
    g_original_hoerbar = nsw_hoert(&P, NSW_ORIGINAL, g_mono);
    const nsw_sprache_t neu = nsw_quelle(&P, g_quelle);
    if (neu == g_quelle) return;
    const bool eigen = neu == NSW_EIGEN;
    if (eigen) n_regel_neu_beginnen(&R);
    n_sendeweg_t weg = {0};
    if (!eigen) weg = weg_original();
    else if (P.freigabe) weg = n_kern_regel_sendeweg(&R);
    n_kern_quelle_setzen(K, eigen ? &R : NULL, &weg);
    if (g_quelle == NSW_EIGEN && E) ne_neu_beginnen(E);
    g_quelle = neu;
}

static void zur_n(const uint8_t *d, size_t n)   // Bytes der Gegenstelle auf der Leitung
{
    if (!g_versorgt) return;
    if (g_cn4) {
        nc4_rein(&C4, d, n, g_mono);
    } else {
        for (size_t i = 0; i < n; i++) nsw_byte(&P, d[i], g_mono);
        if (g_quelle == NSW_EIGEN) n_regel_rein(&R, d, n, g_mono);
    }
    for (size_t i = 0; i < n; i++) dgus_parser_rein(&Z, d[i], (uint32_t)(g_mono * 1000));
}

// Alles neu wie nach dem Start von N, der Kern kommt danach (pf.sendeweg = weg_original())
static void b_neu(bool freigabe)
{
    if (E) ne_frei(E);
    g_quelle = NSW_UNBEKANNT;
    g_versorgt = true;
    g_raus_n = 0;
    nsw_init(&P, freigabe, b_raus, NULL);
    n_regel_init(&R, b_regel_senden, NULL, 0x0100, 10);
    R.geraet_vorgabe = RR_G_ORIGINALPLATINE;
    R.ohne_senden = !freigabe;
    nc4_init(&C4, &P, &R, b_baud, NULL);
    g_baud = 0;
    E = g_cn4 ? NULL : ne_neu();
    nt_init(&T);
    dgus_parser_init(&Z, b_ausgabe, NULL);
}

// Alle 10 ms (g_mono und g_wand gehen vorher weiter): Pause im Zerleger, Quelle, Aufträge, Tastenfolgen, alle 200 ms der Kern
static void b_schritt(void)
{
    dgus_parser_ruhe(&Z, (uint32_t)(g_mono * 1000) + 5000, 3000);
    b_quelle_pruefen();
    if (g_cn4) nc4_takt(&C4, g_mono);
    else if (g_quelle == NSW_EIGEN) n_regel_schritt(&R, g_mono);
    if (E) {
        ne_schritt(E, g_mono);
        nt_schritt(&T, E, g_mono);
        uint16_t id;
        bool ok;
        char g[NT_GRUND_MAX];
        if (nt_ergebnis(&T, &id, &ok, g, sizeof g) && !ok) n_kern_absicht_scheitern(K, id, g);
    }
    if (g_mono % 200 == 0) {
        n_kern_schritt(K, g_wand);
        b_platine_wahl();
    }
}
