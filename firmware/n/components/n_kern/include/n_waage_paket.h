// Funkpaket Waage <-> Maschine, Fassung 1 (siehe FUNKPAKET.md). Little-endian, feste Länge. Für beide Seiten derselbe Code.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
enum { NWP_GEWICHT = 1, NWP_BEFEHL = 2, NWP_ANTWORT = 3, NWP_SUCHE = 4, NWP_FUND = 5 };
enum { NWP_L_GEWICHT = 24, NWP_L_BEFEHL = 20, NWP_L_ANTWORT = 20, NWP_L_SUCHE = 36, NWP_L_FUND = 20, NWP_L_NAME = 24 };
enum { NWP_TARE = 1, NWP_AN = 2, NWP_AUS = 3 };
enum { NWP_G_KEINER, NWP_G_LESEFEHLER, NWP_G_UEBERLAST, NWP_G_AUS, NWP_G_BESCHAEFTIGT, NWP_G_UNBEKANNT, NWP_G_START, NWP_G_ALT };
typedef struct { uint32_t start, nr, ms; int32_t cg; uint8_t ok, grund; } nwp_gewicht_t;
typedef struct { uint32_t waage, maschine, nr; uint8_t cmd; } nwp_befehl_t;
typedef struct { uint32_t waage, maschine, nr; uint8_t cmd, angenommen, grund; } nwp_antwort_t;
static inline void nwp_w32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static inline uint32_t nwp_r32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void nwp_kopf(uint8_t *p, int art, int len) { memset(p, 0, (size_t)len); p[0] = 'W'; p[1] = 'G'; p[2] = 1; p[3] = (uint8_t)art; }
static inline bool nwp_passt(const uint8_t *p, int n, int art, int len) { return p && n == len && p[0] == 'W' && p[1] == 'G' && p[2] == 1 && p[3] == art; }
static inline int nwp_gewicht_bauen(uint8_t p[NWP_L_GEWICHT], const nwp_gewicht_t *g)
{
    nwp_kopf(p, NWP_GEWICHT, NWP_L_GEWICHT);
    nwp_w32(p + 4, g->start); nwp_w32(p + 8, g->nr); nwp_w32(p + 12, g->ms); nwp_w32(p + 16, g->ok ? (uint32_t)g->cg : 0); p[20] = g->ok ? 1 : 0; p[21] = g->grund;
    return NWP_L_GEWICHT;
}
static inline bool nwp_gewicht_lesen(const uint8_t *p, int n, nwp_gewicht_t *g)
{
    if (!nwp_passt(p, n, NWP_GEWICHT, NWP_L_GEWICHT) || p[20] > 1 || p[21] > NWP_G_AUS || !nwp_r32(p + 4)) return false;
    g->start = nwp_r32(p + 4); g->nr = nwp_r32(p + 8); g->ms = nwp_r32(p + 12); g->cg = (int32_t)nwp_r32(p + 16); g->ok = p[20]; g->grund = p[21];
    return g->cg > -1000000 && g->cg < 1000000;
}
static inline int nwp_befehl_bauen(uint8_t p[NWP_L_BEFEHL], const nwp_befehl_t *b)
{
    nwp_kopf(p, NWP_BEFEHL, NWP_L_BEFEHL);
    nwp_w32(p + 4, b->waage); nwp_w32(p + 8, b->maschine); nwp_w32(p + 12, b->nr); p[16] = b->cmd;
    return NWP_L_BEFEHL;
}
static inline bool nwp_befehl_lesen(const uint8_t *p, int n, nwp_befehl_t *b)
{
    if (!nwp_passt(p, n, NWP_BEFEHL, NWP_L_BEFEHL) || !nwp_r32(p + 8)) return false;
    b->waage = nwp_r32(p + 4); b->maschine = nwp_r32(p + 8); b->nr = nwp_r32(p + 12); b->cmd = p[16];
    return true;
}
static inline int nwp_antwort_bauen(uint8_t p[NWP_L_ANTWORT], const nwp_antwort_t *a)
{
    nwp_kopf(p, NWP_ANTWORT, NWP_L_ANTWORT);
    nwp_w32(p + 4, a->waage); nwp_w32(p + 8, a->maschine); nwp_w32(p + 12, a->nr); p[16] = a->cmd; p[17] = a->angenommen; p[18] = a->grund;
    return NWP_L_ANTWORT;
}
static inline bool nwp_antwort_lesen(const uint8_t *p, int n, nwp_antwort_t *a)
{
    if (!nwp_passt(p, n, NWP_ANTWORT, NWP_L_ANTWORT) || p[17] > 1) return false;
    a->waage = nwp_r32(p + 4); a->maschine = nwp_r32(p + 8); a->nr = nwp_r32(p + 12); a->cmd = p[16]; a->angenommen = p[17]; a->grund = p[18];
    return true;
}
// Nur ESP-NOW: Die Waage sucht die Maschine (an alle), die Maschine nennt ihren Kanal
typedef struct { uint32_t waage, nr; char name[NWP_L_NAME + 1]; } nwp_suche_t;      // name immer mit 0 beendet
typedef struct { uint32_t waage, nr, maschine; uint8_t kanal, gekoppelt; } nwp_fund_t;
static inline int nwp_suche_bauen(uint8_t p[NWP_L_SUCHE], const nwp_suche_t *s)
{
    nwp_kopf(p, NWP_SUCHE, NWP_L_SUCHE);
    nwp_w32(p + 4, s->waage); nwp_w32(p + 8, s->nr);
    size_t n = 0;
    while (n < NWP_L_NAME && s->name[n]) n++;
    if (n == NWP_L_NAME && ((uint8_t)s->name[n] & 0xC0) == 0x80) while (n && ((uint8_t)s->name[n] & 0xC0) == 0x80) n--;   // kein halbes UTF-8-Zeichen
    memcpy(p + 12, s->name, n);
    return NWP_L_SUCHE;
}
static inline bool nwp_suche_lesen(const uint8_t *p, int n, nwp_suche_t *s)
{
    if (!nwp_passt(p, n, NWP_SUCHE, NWP_L_SUCHE) || !nwp_r32(p + 4)) return false;
    s->waage = nwp_r32(p + 4); s->nr = nwp_r32(p + 8); memcpy(s->name, p + 12, NWP_L_NAME); s->name[NWP_L_NAME] = 0;
    return true;
}
static inline int nwp_fund_bauen(uint8_t p[NWP_L_FUND], const nwp_fund_t *f)
{
    nwp_kopf(p, NWP_FUND, NWP_L_FUND);
    nwp_w32(p + 4, f->waage); nwp_w32(p + 8, f->nr); nwp_w32(p + 12, f->maschine); p[16] = f->kanal; p[17] = f->gekoppelt;
    return NWP_L_FUND;
}
static inline bool nwp_fund_lesen(const uint8_t *p, int n, nwp_fund_t *f)
{
    if (!nwp_passt(p, n, NWP_FUND, NWP_L_FUND) || !nwp_r32(p + 4) || !nwp_r32(p + 12) || p[16] < 1 || p[16] > 13 || p[17] > 1) return false;
    f->waage = nwp_r32(p + 4); f->nr = nwp_r32(p + 8); f->maschine = nwp_r32(p + 12); f->kanal = p[16]; f->gekoppelt = p[17];
    return true;
}
