// Erkennung der Software auf der Originalplatine und das Tor für alles, was zur Maschine geht. Siehe include/n_platine.h.
#include "n_platine.h"

#include <string.h>

#include "n_dgus.h"

void nsw_init(nsw_t *p, bool freigabe, nsw_raus_fn raus, void *ctx)
{
    memset(p, 0, sizeof *p);
    p->freigabe = freigabe;
    p->raus = raus;
    p->ctx = ctx;
    p->versorgt = true;
    for (int i = 0; i < NSW_SPRACHEN; i++) p->gehoert_ms[i] = -1;
    rr_empfang_init(&p->rr);
}

static void von_vorn(nsw_t *p)
{
    p->sprache = NSW_UNBEKANNT;
    p->kandidat = NSW_UNBEKANNT;
    p->folge = 0;
    for (int i = 0; i < NSW_SPRACHEN; i++) p->gehoert_ms[i] = -1;
    rr_empfang_init(&p->rr);
}

static bool erlaubt(const nsw_t *p, nsw_sprache_t s)
{
    return p->wahl == NSW_W_AUTO || (p->wahl == NSW_W_ORIGINAL && s == NSW_ORIGINAL) || (p->wahl == NSW_W_EIGEN && s == NSW_EIGEN);
}

void nsw_wahl(nsw_t *p, nsw_wahl_t wahl)
{
    if (p->wahl == wahl) return;
    p->wahl = (uint8_t)wahl;
    if (p->sprache == NSW_UNBEKANNT || !erlaubt(p, (nsw_sprache_t)p->sprache)) von_vorn(p);
}

void nsw_versorgung(nsw_t *p, bool versorgt)
{
    if (p->versorgt == versorgt) return;
    p->versorgt = versorgt;
    von_vorn(p);
}

// Ein gültiger Rahmen der Sprache s. Jeder gültige Rahmen der geltenden Sprache setzt die Zählung der anderen zurück.
static void gehoert(nsw_t *p, nsw_sprache_t s, int64_t ms)
{
    p->gueltig[s]++;
    if (!erlaubt(p, s)) return;
    p->gehoert_ms[s] = ms;
    if (s == p->sprache) {
        p->kandidat = NSW_UNBEKANNT;
        p->folge = 0;
        return;
    }
    if (p->kandidat != s || ms - p->kandidat_ms > NSW_LUECKE_MS) p->folge = 0;
    p->kandidat = (uint8_t)s;
    p->kandidat_ms = ms;
    if (p->folge < 255) p->folge++;
    const bool neu = p->sprache == NSW_UNBEKANNT;
    if (p->folge < (neu ? NSW_ERKENNEN : NSW_WECHSEL)) return;
    if (!neu && ms - p->gehoert_ms[p->sprache] < NSW_WECHSEL_STILL_MS) return;
    p->sprache = (uint8_t)s;
    p->kandidat = NSW_UNBEKANNT;
    p->folge = 0;
    p->erkannt++;
}

bool nsw_dgus(nsw_t *p, const uint8_t *f, uint16_t n, int64_t ms)
{
    const dgus_rahmen_t r = dgus_zerlegen(f, n, true, 2);
    if (!r.gueltig || r.crc != DGUS_CRC_OK || r.da < r.dn) return false;
    // Nur was die Maschine sendet: Schreiben (Adresse und mindestens ein Wort) oder Leseauftrag (Adresse, Anzahl). „OK“ und
    // Leseantworten sind Rahmen des Displays, also höchstens ein Echo.
    const bool schreiben = r.cmd == 0x82 && r.dn >= 4 && (r.dn % 2) == 0;
    const bool lesen = r.cmd == 0x83 && r.dn == 3;
    if (!schreiben && !lesen) return false;
    gehoert(p, NSW_ORIGINAL, ms);
    return true;
}

// Rahmen der eigenen Software: Typ aus der Richtung Regelrechner → S3 und Nutzdaten in der Länge, die n_regel.c versteht
static bool rr_vom_regelrechner(const rr_empfang_t *e)
{
    switch (e->typ) {
    case RR_HALLO_ANTWORT: {
        rr_hallo_antwort_t x;
        return rr_unpack_hallo_antwort(e->nutz, e->nutz_n, &x);
    }
    case RR_STATUS: {
        rr_status_t x;
        return rr_unpack_status(e->nutz, e->nutz_n, &x);
    }
    case RR_EREIGNIS: {
        rr_ereignis_t x;
        return rr_unpack_ereignis(e->nutz, e->nutz_n, &x);
    }
    case RR_ANTWORT: {
        rr_antwort_t x;
        return rr_unpack_antwort(e->nutz, e->nutz_n, &x);
    }
    case RR_EINST: {
        rr_einst_wert_t x;
        return rr_unpack_einst_wert(e->nutz, e->nutz_n, &x);
    }
    case RR_ROH: {
        rr_roh_t x;
        return rr_unpack_roh(e->nutz, e->nutz_n, &x);
    }
    case RR_ANZEIGE: {
        rr_anzeige_t x;
        return rr_unpack_anzeige(e->nutz, e->nutz_n, &x);
    }
    case RR_DIAG: {
        rr_diag_t x;
        return rr_unpack_diag(e->nutz, e->nutz_n, &x);
    }
    case RR_LADER_ANTWORT: {   // auch der Lader im Chip gehört dazu, sonst käme kein Update durch das Tor
        rr_lader_antwort_t x;
        size_t daten;
        return rr_unpack_lader_antwort(e->nutz, e->nutz_n, &x, &daten);
    }
    default: return false;
    }
}

bool nsw_byte(nsw_t *p, uint8_t b, int64_t ms)
{
    if (!rr_empfang_byte(&p->rr, b) || !rr_vom_regelrechner(&p->rr)) return false;
    gehoert(p, NSW_EIGEN, ms);
    return true;
}

nsw_sprache_t nsw_quelle(const nsw_t *p, nsw_sprache_t bisher)
{
    if (p->wahl == NSW_W_ORIGINAL) return NSW_ORIGINAL;
    if (p->wahl == NSW_W_EIGEN) return NSW_EIGEN;
    return p->sprache != NSW_UNBEKANNT ? (nsw_sprache_t)p->sprache : bisher;
}

bool nsw_hoert(const nsw_t *p, nsw_sprache_t s, int64_t ms)
{
    if (s == NSW_UNBEKANNT || s != p->sprache || !p->versorgt) return false;
    return p->gehoert_ms[s] >= 0 && ms - p->gehoert_ms[s] <= NSW_GEHOERT_MS;
}

static void hinaus(nsw_t *p, const uint8_t *d, size_t n)
{
    p->raus(p->ctx, d, n);
    p->gesendet++;
    p->gesendet_bytes += (uint32_t)n;
}

bool nsw_senden(nsw_t *p, nsw_sprache_t s, const uint8_t *d, size_t n, int64_t ms)
{
    if (!d || n == 0) return false;
    if (!nsw_hoert(p, s, ms)) {
        p->zurueckgehalten++;
        return false;
    }
    if (!p->freigabe || !p->raus || p->ruht) {
        p->unterdrueckt++;
        return false;
    }
    hinaus(p, d, n);
    return true;
}

// Nichts als vollständige Rahmen RR_LADER mit RR_L_INFO?
static bool nur_info(const uint8_t *d, size_t n)
{
    rr_empfang_t e;
    rr_empfang_init(&e);
    for (size_t i = 0; i < n; i++)
        if (rr_empfang_byte(&e, d[i]) && (e.typ != RR_LADER || e.nutz_n != 1 || e.nutz[0] != RR_L_INFO)) return false;
    return e.gut > 0 && e.n == 0 && e.crc_fehler + e.laengen_fehler + e.versions_fehler == 0;
}

bool nsw_wecken(nsw_t *p, const uint8_t *d, size_t n)
{
    if (!d || !p->freigabe || !p->raus || p->ruht || !p->versorgt || p->wahl != NSW_W_EIGEN || !nur_info(d, n)) {
        p->zurueckgehalten++;
        return false;
    }
    hinaus(p, d, n);
    return true;
}

const char *nsw_sprache_text(int s)
{
    return s == NSW_ORIGINAL ? "original" : s == NSW_EIGEN ? "eigen" : "unbekannt";
}

const char *nsw_wahl_text(int w)
{
    return w == NSW_W_ORIGINAL ? "original" : w == NSW_W_EIGEN ? "eigen" : "auto";
}

nsw_wahl_t nsw_wahl_aus_text(const char *t)
{
    if (t && strcmp(t, "original") == 0) return NSW_W_ORIGINAL;
    if (t && strcmp(t, "eigen") == 0) return NSW_W_EIGEN;
    return NSW_W_AUTO;
}
