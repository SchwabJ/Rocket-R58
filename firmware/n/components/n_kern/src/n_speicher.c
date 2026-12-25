// Daten über Neustarts: Bezüge, Aufheizungen, Tageswerte und Verlauf (Minuten), wie
// werkzeuge/simulator/daten_speicher.py (dort eine Datei). Der Sekundenverlauf (1 h) beginnt nach jedem Start leer.
//
// Ablage: ein roher Flash-Bereich ohne Partition, den die Plattform stellt (pf.speicher_*); die Partitionstabelle
// bleibt, deshalb geht das per OTA. Je Art ein Ring aus Sektoren zu 4096 Byte, an den nur angehängt wird. Ein
// Sektor wird erst gelöscht, wenn der Ring ihn wieder braucht.
//   Sektorkopf (16 Byte): Kennung "NSP1", Art, frei, Anfang des ersten Satzes im Sektor (0xFFFF = keiner),
//                          Folgenummer, CRC32 der ersten 12 Byte
//   Satz: Kennung 0x4E44, Typ, Version, Länge, CRC32 (über Typ, Version, Länge, Inhalt), Inhalt, auf 4 Byte aufgefüllt
// Sätze dürfen über Sektorgrenzen gehen. Beim Laden zählt die Folgenummer. Was nicht passt (CRC, fremde Art,
// halb geschriebener Satz nach Stromausfall, alte Version), wird übersprungen; weiter geht es ab dem nächsten Sektor.
// Nichts davon bringt N zum Absturz, schlimmstenfalls beginnt eine Art leer.
//
// Wann geschrieben wird (Flash schonen):
//   Bezug:      beim Ende, bei Umdeutung (Reinigung) und wenn die Erholung gemessen ist; dazu die Tageswerte
//   Aufheizung: beim Ende; dazu die Tageswerte
//   Tageswerte: alle 5 min, wenn sie sich geändert haben, und beim Tageswechsel
//   Verlauf:    alle 10 min die abgeschlossenen Minuten (Minuten ganz ohne Werte nicht)
//   alles Offene vor einem geplanten Neustart, vor einem Update und vor einem Uhrsprung (n_kern_daten_sichern)
// Geladen wird einmal, sobald die Uhr gestellt ist (NSP_UHR_AB_MS). Bis dahin wird nichts geschrieben.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_intern.h"

#define KOPF 16u
#define NUTZ (NSP_SEKTOR - KOPF)
#define SEKTOR_KENNUNG 0x3150534Eu   // "NSP1"
#define SATZ_KENNUNG 0x4E44u
#define SATZ_KOPF 12u
#define SATZ_MAX 8192u
#define KEIN_ANFANG 0xFFFFu

enum { TYP_BEZUG = 1, TYP_AUFHEIZUNG = 2, TYP_TAGE = 3, TYP_VERLAUF = 4, TYP_STROM = 5 };
// Format ändern heißt alten Satz lesen können: Nach einem Update liegen die Sätze der alten Firmware im Flash, und was
// die neue nicht liest, ist für den Benutzer weg. Neue Felder dann leer lassen (NaN bzw. unbekannt), nicht verwerfen.
// speicher_test.c baut die alten Sätze nach (alte_tage, versionen, alter_verlauf).
// Bezug 2 und Verlauf 2: mit unter_soll bzw. den Reihen kessel.*.am_soll. Bezug 1 wird übernommen
// (unter_soll false, erholung_s None: ob die Temperatur sichtbar war, ist nicht bekannt), Verlauf 1 verworfen.
enum { VER_BEZUG = 2, VER_AUFHEIZUNG = 1, VER_TAGE = 1, VER_STROM = 1, VER_VERLAUF = 2 };
#define VERLAUF_BLOCK 15            // Minuten je Verlaufssatz
// Verlaufssätze nennen ihre Reihen als Nummer in der Wertliste des Vertrags. Werte, die nach dem ersten Stand dazukamen,
// in der Reihenfolge ihres Einbaus: damit sind die Listen älterer Firmware bekannt und ihre Nummern umrechenbar.
// Neuer Wert in protokoll.yaml: hier anhängen (speicher_test.c, alter_verlauf, schlägt sonst fehl)
static const char *const WERTE_SPAETER[] = {"maschine.leck", "maschine.gefahr", "bereitschaft.noch_min"};
_Static_assert(sizeof WERTE_SPAETER / sizeof WERTE_SPAETER[0] == NSP_ALTE_LISTEN, "NSP_ALTE_LISTEN");

static const char *const ART_NAME[NSP_ARTEN] = {"bezuege", "aufheizungen", "tage", "verlauf", "rezepte", "logbuch"};

// ------------------------------------------------------------------ CRC32 (IEEE, wie zlib.crc32)
uint32_t nsp_crc32(uint32_t crc, const void *d, size_t n)
{
    const uint8_t *p = (const uint8_t *)d;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// ------------------------------------------------------------------ Bytes schreiben und lesen (Little Endian)
typedef struct {
    uint8_t *p;
    uint32_t n, max;
} wpuf_t;

static void w_roh(wpuf_t *w, const void *d, uint32_t n)
{
    if (w->n + n <= w->max) memcpy(w->p + w->n, d, n);
    w->n += n;
}
static void w_u8(wpuf_t *w, uint8_t v) { w_roh(w, &v, 1); }
static void w_u16(wpuf_t *w, uint16_t v)
{
    uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)};
    w_roh(w, b, 2);
}
static void w_u32(wpuf_t *w, uint32_t v)
{
    uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    w_roh(w, b, 4);
}
static void w_u64(wpuf_t *w, uint64_t v)
{
    w_u32(w, (uint32_t)v);
    w_u32(w, (uint32_t)(v >> 32));
}
static void w_i64(wpuf_t *w, int64_t v) { w_u64(w, (uint64_t)v); }
static void w_f64(wpuf_t *w, double v)
{
    uint64_t u;
    memcpy(&u, &v, 8);
    w_u64(w, u);
}
static void w_f32(wpuf_t *w, float v)
{
    uint32_t u;
    memcpy(&u, &v, 4);
    w_u32(w, u);
}

typedef struct {
    const uint8_t *p;
    uint32_t n, pos;
    bool ok;
} rpuf_t;

static const uint8_t *r_roh(rpuf_t *r, uint32_t n)
{
    if (!r->ok || r->pos + n > r->n) {
        r->ok = false;
        return NULL;
    }
    const uint8_t *q = r->p + r->pos;
    r->pos += n;
    return q;
}
static uint8_t r_u8(rpuf_t *r)
{
    const uint8_t *q = r_roh(r, 1);
    return q ? q[0] : 0;
}
static uint16_t r_u16(rpuf_t *r)
{
    const uint8_t *q = r_roh(r, 2);
    return q ? (uint16_t)(q[0] | q[1] << 8) : 0;
}
static uint32_t r_u32(rpuf_t *r)
{
    const uint8_t *q = r_roh(r, 4);
    return q ? (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24 : 0;
}
static uint64_t r_u64(rpuf_t *r)
{
    uint64_t lo = r_u32(r);
    return lo | (uint64_t)r_u32(r) << 32;
}
static int64_t r_i64(rpuf_t *r) { return (int64_t)r_u64(r); }
static double r_f64(rpuf_t *r)
{
    uint64_t u = r_u64(r);
    double v;
    memcpy(&v, &u, 8);
    return v;
}
static float r_f32(rpuf_t *r)
{
    uint32_t u = r_u32(r);
    float v;
    memcpy(&v, &u, 4);
    return v;
}

// ------------------------------------------------------------------ Ringe im Flash
static uint32_t sektor_adr(const nsp_bereich_t *b, uint16_t s) { return b->start + (uint32_t)s * NSP_SEKTOR; }

static bool fl_lesen(n_kern_t *k, uint32_t adr, void *d, uint32_t n)
{
    return k->pf.speicher_lesen(k->pf.ctx, adr, d, n);
}


static bool sektor_oeffnen(n_kern_t *k, int art, uint32_t anfang)
{
    nsp_bereich_t *b = &k->sp.b[art];
    uint16_t s = (uint16_t)((b->sektor + 1u) % b->n);
    uint32_t adr = sektor_adr(b, s);
    b->offen = false;
    b->sektor = s;     // auch bei einem Fehler weiterrücken: der nächste Versuch nimmt den nächsten Sektor
    b->folge++;
    if (!k->pf.speicher_loeschen(k->pf.ctx, adr)) {
        b->fehler++;
        return false;
    }
    b->loeschungen++;
    uint8_t kopf[KOPF];
    wpuf_t w = {kopf, 0, sizeof kopf};
    w_u32(&w, SEKTOR_KENNUNG);
    w_u8(&w, (uint8_t)art);
    w_u8(&w, 0xFF);
    w_u16(&w, (uint16_t)anfang);
    w_u32(&w, b->folge);
    w_u32(&w, nsp_crc32(0, kopf, 12));
    if (!k->pf.speicher_schreiben(k->pf.ctx, adr, kopf, KOPF)) {
        b->fehler++;
        return false;
    }
    b->pos = 0;
    b->offen = true;
    return true;
}

bool nsp_satz_schreiben(n_kern_t *k, int art, uint8_t typ, uint8_t version, const uint8_t *p, uint32_t len)
{
    nsp_t *s = &k->sp;
    if (!s->aktiv || art < 0 || art >= NSP_REZEPTE) return false;   // Rezepte, Logbuch: eigene Bänke (n_rezepte.c)
    nsp_bereich_t *b = &s->b[art];
    uint32_t pad = (4u - (SATZ_KOPF + len) % 4u) % 4u, gesamt = SATZ_KOPF + len + pad;
    if (len > SATZ_MAX || gesamt > NUTZ * (uint32_t)(b->n - 1u)) {
        b->fehler++;
        return false;
    }
    uint8_t kopf[SATZ_KOPF];
    wpuf_t w = {kopf, 0, sizeof kopf};
    w_u16(&w, SATZ_KENNUNG);
    w_u8(&w, typ);
    w_u8(&w, version);
    w_u32(&w, len);
    w_u32(&w, nsp_crc32(nsp_crc32(0, kopf + 2, 6), p, len));
    static const uint8_t null4[4] = {0};
    const uint8_t *teil[3] = {kopf, p, null4};
    const uint32_t teil_n[3] = {SATZ_KOPF, len, pad};
    uint32_t rest = gesamt;
    for (int t = 0; t < 3; t++) {
        const uint8_t *d = teil[t];
        uint32_t n = teil_n[t];
        while (n) {
            if (!b->offen || b->pos >= NUTZ) {
                // Anfang des nächsten Satzes im neuen Sektor: hier, nach dem Rest dieses Satzes oder keiner
                uint32_t anfang = rest == gesamt ? 0 : rest < NUTZ ? rest : KEIN_ANFANG;
                if (!sektor_oeffnen(k, art, anfang)) return false;
            }
            uint32_t m = n < NUTZ - b->pos ? n : NUTZ - b->pos;
            if (!k->pf.speicher_schreiben(k->pf.ctx, sektor_adr(b, b->sektor) + KOPF + b->pos, d, m)) {
                b->fehler++;
                b->offen = false;   // halber Satz: der nächste beginnt im nächsten Sektor
                return false;
            }
            b->pos += m;
            d += m;
            n -= m;
            rest -= m;
        }
    }
    b->saetze++;
    b->bytes += gesamt;
    b->letzt_ms = k->ms;
    return true;
}

typedef struct {
    n_kern_t *k;
    const nsp_bereich_t *b;
    const uint16_t *ord;            // Sektoren nach Folgenummer
    const uint32_t *folge;
    int n_ord, i;
    uint32_t off;
} leser_t;

static bool naechster_folgt(const leser_t *l)
{
    return l->i + 1 < l->n_ord && l->folge[l->ord[l->i + 1]] == l->folge[l->ord[l->i]] + 1u;
}

static bool l_lesen(leser_t *l, void *ziel, uint32_t n)
{
    uint8_t *z = (uint8_t *)ziel;
    while (n) {
        if (l->off >= NUTZ) {
            if (!naechster_folgt(l)) return false;
            l->i++;
            l->off = 0;
        }
        uint32_t m = n < NUTZ - l->off ? n : NUTZ - l->off;
        if (!fl_lesen(l->k, sektor_adr(l->b, l->ord[l->i]) + KOPF + l->off, z, m)) return false;
        z += m;
        n -= m;
        l->off += m;
    }
    return true;
}

static bool leer_ab(n_kern_t *k, const nsp_bereich_t *b, uint16_t s, uint32_t pos)
{
    uint8_t puf[256];
    while (pos < NUTZ) {
        uint32_t m = NUTZ - pos < sizeof puf ? NUTZ - pos : (uint32_t)sizeof puf;
        if (!fl_lesen(k, sektor_adr(b, s) + KOPF + pos, puf, m)) return false;
        for (uint32_t i = 0; i < m; i++)
            if (puf[i] != 0xFF) return false;
        pos += m;
    }
    return true;
}

int nsp_bereich_laden(n_kern_t *k, int art, nsp_satz_fn f, void *ctx)
{
    nsp_bereich_t *b = &k->sp.b[art];
    uint16_t *ord = (uint16_t *)malloc(b->n * sizeof(uint16_t));
    uint16_t *anfang = (uint16_t *)malloc(b->n * sizeof(uint16_t));
    uint32_t *folge = (uint32_t *)malloc(b->n * sizeof(uint32_t));
    b->offen = false;
    b->sektor = (uint16_t)(b->n - 1u);
    b->folge = 0;
    if (!ord || !anfang || !folge) {
        free(ord);
        free(anfang);
        free(folge);
        b->fehler++;
        return 0;
    }
    int n_ord = 0;
    for (uint16_t i = 0; i < b->n; i++) {
        uint8_t kopf[KOPF];
        folge[i] = 0;
        if (!fl_lesen(k, sektor_adr(b, i), kopf, KOPF)) continue;
        rpuf_t r = {kopf, KOPF, 0, true};
        uint32_t ken = r_u32(&r);
        uint8_t a = r_u8(&r);
        (void)r_u8(&r);
        uint16_t an = r_u16(&r);
        uint32_t fo = r_u32(&r), crc = r_u32(&r);
        if (ken != SEKTOR_KENNUNG || a != art || fo == 0 || crc != nsp_crc32(0, kopf, 12)) continue;
        folge[i] = fo;
        anfang[i] = an;
        int j = n_ord++;
        while (j > 0 && folge[ord[j - 1]] > fo) {
            ord[j] = ord[j - 1];
            j--;
        }
        ord[j] = i;
    }
    leser_t l = {k, b, ord, folge, n_ord, 0, 0};
    int gueltig = 0;
    bool ende = false;
    uint32_t ende_pos = 0;
    int o = 0;
    while (o < n_ord) {
        if (anfang[ord[o]] >= NUTZ) {   // kein Satz beginnt hier (oder Kopf von einem fremden Stand)
            o++;
            continue;
        }
        l.i = o;
        l.off = anfang[ord[o]];
        for (;;) {
            if (l.off >= NUTZ) {
                if (!naechster_folgt(&l)) {
                    o = l.i + 1;
                    break;
                }
                l.i++;
                l.off = 0;
            }
            int start_i = l.i;
            uint32_t start_off = l.off;
            uint8_t kopf[SATZ_KOPF];
            if (!l_lesen(&l, kopf, SATZ_KOPF)) {
                o = start_i + 1;
                break;
            }
            rpuf_t r = {kopf, SATZ_KOPF, 0, true};
            uint16_t ken = r_u16(&r);
            uint8_t typ = r_u8(&r), ver = r_u8(&r);
            uint32_t len = r_u32(&r), crc = r_u32(&r);
            bool frei = true;
            for (unsigned x = 0; x < SATZ_KOPF; x++) frei = frei && kopf[x] == 0xFF;
            if (frei) {   // unbeschrieben: Ende der Sätze in diesem Sektor
                if (start_i == n_ord - 1 && l.i == start_i) {
                    ende = true;
                    ende_pos = start_off;
                }
                o = start_i + 1;
                break;
            }
            if (ken != SATZ_KENNUNG || len > SATZ_MAX) {
                b->verworfen++;
                o = start_i + 1;
                break;
            }
            uint8_t *p = (uint8_t *)malloc(len ? len : 1u);
            if (!p) {
                b->fehler++;
                o = n_ord;
                break;
            }
            if (!l_lesen(&l, p, len) || nsp_crc32(nsp_crc32(0, kopf + 2, 6), p, len) != crc) {
                free(p);
                b->verworfen++;
                o = start_i + 1;
                break;
            }
            f(k, typ, ver, p, len, ctx);
            free(p);
            gueltig++;
            uint32_t pad = (4u - (SATZ_KOPF + len) % 4u) % 4u;
            uint8_t fuell[4];
            if (pad && !l_lesen(&l, fuell, pad)) {
                o = l.i + 1;
                break;
            }
        }
    }
    if (n_ord) {
        // Weiter im neuesten Sektor, wenn er hinter dem letzten Satz unbeschrieben ist, sonst im nächsten
        uint16_t s = ord[n_ord - 1];
        b->sektor = s;
        b->folge = folge[s];
        if (ende && leer_ab(k, b, s, ende_pos)) {
            b->offen = true;
            b->pos = ende_pos;
        }
    }
    b->geladen += (uint32_t)gueltig;
    free(ord);
    free(anfang);
    free(folge);
    return gueltig;
}

// ------------------------------------------------------------------ Sätze der Arten
static int64_t pmod(int64_t a, int64_t m)
{
    int64_t r = a % m;
    return r < 0 ? r + m : r;
}

#define BEZUG_MAX (4u + 8u + 8u + 1u + 1u + 4u + 24u + 1u + 2u + 2u * NL_KURVE)
#define AUFHEIZUNG_MAX (8u + 1u + 8u + 4u + 4u + 1u + 8u + 8u + 8u + 2u + 4u * NL_AUFHEIZ_PROBEN)
#define TAG_GROESSE (11u + 5u * 4u + 4u * 8u + 1u)
#define TAGE_MAX (4u + 4u + 1u + TAG_GROESSE * NL_TAGE)
// Satz „Strom“ im Bereich der Tage, eigener Typ: eine ältere Firmware (Rückfall nach OTA) überspringt ihn und behält die Tage
#define STROM_TAG (11u + 2u * 4u)
#define STROM_MAX (8u + 1u + STROM_TAG * NL_TAGE)

static uint32_t bezug_satz(const nl_bezug_t *b, uint8_t *p)
{
    wpuf_t w = {p, 0, BEZUG_MAX};
    uint16_t n = b->n_kurve > NL_KURVE ? (uint16_t)NL_KURVE : b->n_kurve;
    w_u32(&w, (uint32_t)b->nr);
    w_i64(&w, b->start_ms);
    w_f64(&w, b->dauer_s);
    w_u8(&w, b->klasse);
    w_u8(&w, b->bewertung);
    w_u32(&w, (uint32_t)b->erholung_s);
    w_f64(&w, b->kaffee_start);
    w_f64(&w, b->kaffee_min);
    w_f64(&w, b->dampf_start);
    w_u8(&w, b->unter_soll);
    w_u16(&w, n);
    for (uint16_t i = 0; i < n; i++) w_u16(&w, (uint16_t)b->kurve[i]);
    return w.n;
}

static bool bezug_lesen(const uint8_t *p, uint32_t len, uint8_t ver, nl_bezug_t *b)
{
    rpuf_t r = {p, len, 0, true};
    memset(b, 0, sizeof *b);
    b->nr = (int32_t)r_u32(&r);
    b->start_ms = r_i64(&r);
    b->dauer_s = r_f64(&r);
    b->klasse = r_u8(&r);
    b->bewertung = r_u8(&r);
    b->erholung_s = (int32_t)r_u32(&r);
    b->kaffee_start = r_f64(&r);
    b->kaffee_min = r_f64(&r);
    b->dampf_start = r_f64(&r);
    if (ver >= 2) {
        b->unter_soll = r_u8(&r) != 0;
    } else {
        b->unter_soll = false;
        b->erholung_s = -1;
    }
    uint16_t n = r_u16(&r);
    if (n > NL_KURVE) return false;
    b->n_kurve = n;
    for (uint16_t i = 0; i < n; i++) b->kurve[i] = (int16_t)r_u16(&r);
    return r.ok && r.pos == len && b->nr > 0 && b->klasse <= NLK_REINIGUNG && b->bewertung <= NLB_WARNUNG;
}

static uint32_t aufheizung_satz(const nl_aufheizung_t *a, uint8_t *p)
{
    wpuf_t w = {p, 0, AUFHEIZUNG_MAX};
    uint16_t n = a->n > NL_AUFHEIZ_PROBEN ? (uint16_t)NL_AUFHEIZ_PROBEN : a->n;
    w_i64(&w, a->start_ms);
    w_u8(&w, a->kalt);
    w_f64(&w, a->start_temp);
    w_u32(&w, (uint32_t)a->bis_z_s);
    w_u32(&w, (uint32_t)a->bis_bereit_s);
    w_u8(&w, a->abgebrochen);
    w_i64(&w, a->naechste_ms);
    w_f64(&w, a->energie_wh);
    w_f64(&w, a->energie_bis_z_wh);
    w_u16(&w, n);
    for (uint16_t i = 0; i < n; i++) w_u16(&w, (uint16_t)a->kaffee[i]);
    for (uint16_t i = 0; i < n; i++) w_u16(&w, (uint16_t)a->dampf[i]);
    return w.n;
}

static bool aufheizung_lesen(const uint8_t *p, uint32_t len, nl_aufheizung_t *a)
{
    rpuf_t r = {p, len, 0, true};
    memset(a, 0, sizeof *a);
    a->start_ms = r_i64(&r);
    a->kalt = r_u8(&r) != 0;
    a->start_temp = r_f64(&r);
    a->bis_z_s = (int32_t)r_u32(&r);
    a->bis_bereit_s = (int32_t)r_u32(&r);
    a->abgebrochen = r_u8(&r) != 0;
    a->naechste_ms = r_i64(&r);
    a->energie_wh = r_f64(&r);
    a->energie_bis_z_wh = r_f64(&r);
    uint16_t n = r_u16(&r);
    if (n > NL_AUFHEIZ_PROBEN) return false;
    a->n = n;
    for (uint16_t i = 0; i < n; i++) a->kaffee[i] = (int16_t)r_u16(&r);
    for (uint16_t i = 0; i < n; i++) a->dampf[i] = (int16_t)r_u16(&r);
    return r.ok && r.pos == len;
}

static uint32_t tage_satz(const nl_t *l, uint8_t *p)
{
    wpuf_t w = {p, 0, TAGE_MAX};
    w_u32(&w, (uint32_t)l->nr);
    w_u32(&w, (uint32_t)l->gesamt);
    w_u8(&w, l->n_tage);
    for (int i = 0; i < l->n_tage; i++) {
        const nl_tag_t *t = &l->tage[i];
        w_roh(&w, t->datum, 11);
        w_u32(&w, (uint32_t)t->bezuege);
        w_u32(&w, (uint32_t)t->spuelen);
        w_u32(&w, (uint32_t)t->reinigung);
        w_u32(&w, (uint32_t)t->wasser);
        w_u32(&w, (uint32_t)t->aufheizungen);
        w_f64(&w, t->laufzeit_s);
        w_f64(&w, t->bereit_s);
        w_f64(&w, t->aufwaerm_summe_s);
        w_f64(&w, t->energie_wh);
        w_u8(&w, t->energie_bekannt);
    }
    return w.n;
}

typedef struct {
    bool da;
    int32_t nr, gesamt;
    uint8_t n;
    nl_tag_t t[NL_TAGE];
} tage_stand_t;

// Zähler und je Tag die Anteile (NAN = nicht erfasst)
static uint32_t strom_satz(const nl_t *l, uint8_t *p)
{
    wpuf_t w = {p, 0, STROM_MAX};
    w_f64(&w, l->energie_gesamt_wh);
    w_u8(&w, l->n_tage);
    for (int i = 0; i < l->n_tage; i++) {
        const nl_tag_t *t = &l->tage[i];
        w_roh(&w, t->datum, 11);
        w_f32(&w, t->auf_wh);
        w_f32(&w, t->bezug_wh);
    }
    return w.n;
}

static bool tage_lesen(const uint8_t *p, uint32_t len, tage_stand_t *s)
{
    rpuf_t r = {p, len, 0, true};
    s->nr = (int32_t)r_u32(&r);
    s->gesamt = (int32_t)r_u32(&r);
    s->n = r_u8(&r);
    if (!r.ok || s->n > NL_TAGE || s->nr < 0 || s->gesamt < 0) return false;
    for (int i = 0; i < s->n; i++) {
        nl_tag_t *t = &s->t[i];
        memset(t, 0, sizeof *t);
        const uint8_t *d = r_roh(&r, 11);
        if (d) memcpy(t->datum, d, 11);
        t->datum[10] = 0;
        t->bezuege = (int32_t)r_u32(&r);
        t->spuelen = (int32_t)r_u32(&r);
        t->reinigung = (int32_t)r_u32(&r);
        t->wasser = (int32_t)r_u32(&r);
        t->aufheizungen = (int32_t)r_u32(&r);
        t->laufzeit_s = r_f64(&r);
        t->bereit_s = r_f64(&r);
        t->aufwaerm_summe_s = r_f64(&r);
        t->energie_wh = r_f64(&r);
        t->energie_bekannt = r_u8(&r) != 0;
        t->auf_wh = t->bezug_wh = NAN;   // Aufteilung steht im Satz „Strom“
    }
    return r.ok && r.pos == len;
}

// ------------------------------------------------------------------ Laden
typedef struct {
    nl_bezug_t *tmp;
    int n;
    int32_t max_nr;
} bezuege_ctx_t;

static void satz_bezug(n_kern_t *k, uint8_t typ, uint8_t ver, const uint8_t *p, uint32_t len, void *c)
{
    bezuege_ctx_t *x = (bezuege_ctx_t *)c;
    nl_t *l = &k->l;
    if (typ != TYP_BEZUG || ver < 1 || ver > VER_BEZUG || !bezug_lesen(p, len, ver, x->tmp)) {
        k->sp.b[NSP_BEZUEGE].verworfen++;
        return;
    }
    // jüngster Satz je Nummer gilt; voll: der mit der kleinsten Nummer weicht (wenn der neue größer ist)
    int platz = -1, kleinster = -1;
    for (int i = 0; i < x->n; i++) {
        if (l->bezuege[i].nr == x->tmp->nr) platz = i;
        if (kleinster < 0 || l->bezuege[i].nr < l->bezuege[kleinster].nr) kleinster = i;
    }
    if (platz < 0) {
        if (x->n < NL_BEZUEGE) platz = x->n++;
        else if (x->tmp->nr > l->bezuege[kleinster].nr) platz = kleinster;
        else return;
    }
    l->bezuege[platz] = *x->tmp;
    if (x->tmp->nr > x->max_nr) x->max_nr = x->tmp->nr;
}

static void satz_aufheizung(n_kern_t *k, uint8_t typ, uint8_t ver, const uint8_t *p, uint32_t len, void *c)
{
    nl_aufheizung_t *tmp = (nl_aufheizung_t *)c;
    nl_t *l = &k->l;
    if (typ != TYP_AUFHEIZUNG || ver != VER_AUFHEIZUNG || !aufheizung_lesen(p, len, tmp)) {
        k->sp.b[NSP_AUFHEIZUNGEN].verworfen++;
        return;
    }
    uint16_t pos = (uint16_t)((l->a_kopf + l->a_n) % NL_AUFHEIZUNGEN);
    if (l->a_n < NL_AUFHEIZUNGEN) l->a_n++;
    else l->a_kopf = (uint16_t)((l->a_kopf + 1) % NL_AUFHEIZUNGEN);
    l->aufheizungen[pos] = *tmp;
}

typedef struct {
    tage_stand_t s[2];              // [0] zum Lesen, [1] der letzte gültige (ein kaputter Satz verdirbt keinen gültigen)
    uint8_t strom[STROM_MAX];
    uint32_t strom_n;               // 0 = kein Satz
} tage_ctx_t;

static void satz_tage(n_kern_t *k, uint8_t typ, uint8_t ver, const uint8_t *p, uint32_t len, void *c)
{
    tage_ctx_t *x = (tage_ctx_t *)c;
    if (typ == TYP_STROM && ver == VER_STROM && len >= 9 && len <= STROM_MAX && len == 9u + STROM_TAG * p[8]) {
        memcpy(x->strom, p, len);
        x->strom_n = len;
        return;
    }
    if (typ != TYP_TAGE || ver != VER_TAGE || !tage_lesen(p, len, &x->s[0])) {
        k->sp.b[NSP_TAGE].verworfen++;
        return;
    }
    x->s[1] = x->s[0];
    x->s[1].da = true;
}

static void strom_uebernehmen(nl_t *l, const uint8_t *p, uint32_t len)
{
    rpuf_t r = {p, len, 0, true};
    l->energie_gesamt_wh = r_f64(&r);
    const int n = r_u8(&r);
    for (int i = 0; i < n; i++) {
        const uint8_t *d = r_roh(&r, 11);
        const float auf = r_f32(&r), bezug = r_f32(&r);
        for (int j = 0; d && j < l->n_tage; j++)
            if (!strncmp(l->tage[j].datum, (const char *)d, 10)) l->tage[j].auf_wh = auf, l->tage[j].bezug_wh = bezug;
    }
}

typedef struct {
    int64_t *geschrieben;           // je Platz im Minutenring: welche Minute dort zuletzt geladen wurde
    int64_t max;
} verlauf_ctx_t;

// War der Wert in der Liste mit dem Stand „stand“ (0 = erste Liste, NSP_ALTE_LISTEN = heute) noch nicht da?
static bool wert_spaeter(const char *id, int stand)
{
    for (int i = stand; i < NSP_ALTE_LISTEN; i++)
        if (!strcmp(id, WERTE_SPAETER[i])) return true;
    return false;
}

static void satz_verlauf(n_kern_t *k, uint8_t typ, uint8_t ver, const uint8_t *p, uint32_t len, void *c)
{
    verlauf_ctx_t *x = (verlauf_ctx_t *)c;
    nvl_t *v = &k->verlauf;
    rpuf_t r = {p, len, 0, true};
    int stand = -1;                 // zu welcher Wertliste der Satz gehört
    if (typ == TYP_VERLAUF && ver == VER_VERLAUF) {
        const uint32_t kennung = r_u32(&r);
        if (kennung == k->sp.vertrag_kennung) stand = NSP_ALTE_LISTEN;
        for (int i = 0; i < NSP_ALTE_LISTEN && stand < 0; i++)
            if (kennung == k->sp.alte_kennung[i]) stand = i;
    }
    if (stand < 0) {                // fremde oder sehr alte Liste: nur der Verlauf von damals fehlt, keine Meldung
        k->sp.b[NSP_VERLAUF].verworfen++;
        k->sp.verlauf_veraltet++;
        return;
    }
    int16_t nummer[RP_W_ANZAHL];    // Nummer in der Liste des Satzes → Nummer heute
    int liste_n = 0;
    for (int i = 0; i < RP_W_ANZAHL; i++)
        if (!wert_spaeter(k->v.werte[i].id, stand)) nummer[liste_n++] = (int16_t)i;
    uint16_t n = r_u16(&r);
    if (n > RP_W_ANZAHL) {
        k->sp.b[NSP_VERLAUF].verworfen++;
        return;
    }
    int16_t spalte[RP_W_ANZAHL];    // je Reihe von N: Spalte im Satz, -1 = keine
    for (int i = 0; i < v->n; i++) spalte[i] = -1;
    for (uint16_t j = 0; j < n; j++) {
        uint16_t w = r_u16(&r);
        for (int i = 0; i < v->n; i++)
            if (w < liste_n && v->r[i].wert == (uint16_t)nummer[w]) spalte[i] = (int16_t)j;
    }
    int64_t m0 = r_i64(&r);
    uint16_t cnt = r_u16(&r);
    if (!r.ok || cnt == 0 || cnt > NVL_MIN || r.pos + (uint32_t)cnt * n * 4u != len) {
        k->sp.b[NSP_VERLAUF].verworfen++;
        return;
    }
    const uint32_t basis = r.pos;
    for (int i = 0; i < v->n; i++) {   // Puffer nur für Reihen mit Werten
        if (spalte[i] < 0 || v->r[i].m) continue;
        for (uint16_t t = 0; t < cnt; t++) {
            rpuf_t q = {p, len, basis + ((uint32_t)t * n + (uint32_t)spalte[i]) * 4u, true};
            if (!isnan(r_f32(&q))) {
                nvl_minutenpuffer(&v->r[i]);
                break;
            }
        }
    }
    for (uint16_t t = 0; t < cnt; t++) {
        int64_t m = m0 + t, pos = pmod(m, NVL_MIN);
        // Minuten aus der Zukunft (die Uhr wurde zurückgestellt, n_uhr.c) verdrängen nicht, was wirklich war
        if (m > k->ms / 60000) continue;
        for (int i = 0; i < v->n; i++) {
            if (!v->r[i].m) continue;
            float f = NAN;
            if (spalte[i] >= 0) {
                rpuf_t q = {p, len, basis + ((uint32_t)t * n + (uint32_t)spalte[i]) * 4u, true};
                f = r_f32(&q);
            }
            v->r[i].m[pos] = f;
        }
        x->geschrieben[pos] = m;
        if (x->max == N_KEINE || m > x->max) x->max = m;
    }
}

static uint32_t vertrag_kennung(const n_vertrag_t *vt, int stand)
{
    uint32_t h = 0;
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        if (wert_spaeter(vt->werte[i].id, stand)) continue;
        h = nsp_crc32(h, vt->werte[i].id, strlen(vt->werte[i].id));
        uint8_t t = (uint8_t)vt->werte[i].typ;
        h = nsp_crc32(h, &t, 1);
    }
    return h;
}

void nsp_init(n_kern_t *k)
{
    nsp_t *s = &k->sp;
    memset(s, 0, sizeof *s);
    // Rezepte und Logbuch (n_rezepte.c) hinten: die Bereiche davor bleiben an ihrer Adresse
    static const uint16_t SEKTOREN[NSP_ARTEN] = {NSP_S_BEZUEGE, NSP_S_AUFHEIZUNGEN, NSP_S_TAGE,
                                                 NSP_S_VERLAUF, NSP_S_REZEPTE,      NSP_S_LOGBUCH};
    uint32_t versatz = 0;
    for (int a = 0; a < NSP_ARTEN; a++) {
        s->b[a].start = versatz;
        s->b[a].n = SEKTOREN[a];
        s->b[a].sektor = (uint16_t)(SEKTOREN[a] - 1u);
        s->b[a].letzt_ms = N_KEINE;
        versatz += SEKTOREN[a] * NSP_SEKTOR;
    }
    s->verlauf_bis = s->tage_ms = s->verlauf_ms = s->minute = N_KEINE;
    s->vertrag_kennung = vertrag_kennung(&k->v, NSP_ALTE_LISTEN);
    for (int i = 0; i < NSP_ALTE_LISTEN; i++) s->alte_kennung[i] = vertrag_kennung(&k->v, i);
    s->aktiv = k->pf.speicher_groesse >= versatz && k->pf.speicher_lesen && k->pf.speicher_schreiben &&
               k->pf.speicher_loeschen;
    if (k->pf.speicher_groesse && !s->aktiv) {
        char text[120];
        snprintf(text, sizeof text, "Speicher für Daten zu klein (%lu von %lu Byte), Daten nur bis zum Neustart",
                 (unsigned long)k->pf.speicher_groesse, (unsigned long)versatz);
        nk_journal(k, "system", text);
    }
}

static int bezuege_laden(n_kern_t *k)
{
    nl_t *l = &k->l;
    if (l->b_n) return 0;           // nur in einen leeren Ring (vor dem Laden wird nichts gezählt)
    if (!l->bezuege) l->bezuege = (nl_bezug_t *)calloc(NL_BEZUEGE, sizeof(nl_bezug_t));
    bezuege_ctx_t x = {(nl_bezug_t *)malloc(sizeof(nl_bezug_t)), 0, 0};
    if (!l->bezuege || !x.tmp) {
        free(x.tmp);
        k->sp.b[NSP_BEZUEGE].fehler++;
        return 0;
    }
    nsp_bereich_laden(k, NSP_BEZUEGE, satz_bezug, &x);
    for (int i = 1; i < x.n; i++) {  // nach Nummer ordnen (meist schon geordnet)
        for (int j = i; j > 0 && l->bezuege[j - 1].nr > l->bezuege[j].nr; j--) {
            *x.tmp = l->bezuege[j];
            l->bezuege[j] = l->bezuege[j - 1];
            l->bezuege[j - 1] = *x.tmp;
        }
    }
    free(x.tmp);
    l->b_kopf = 0;
    l->b_n = (uint16_t)x.n;
    l->bew_neu = true;   // nach den aktuellen Regeln bewerten
    if (x.max_nr > l->nr) l->nr = x.max_nr;
    return x.n;
}

static int aufheizungen_laden(n_kern_t *k)
{
    nl_t *l = &k->l;
    if (l->a_n) return 0;
    if (!l->aufheizungen) l->aufheizungen = (nl_aufheizung_t *)calloc(NL_AUFHEIZUNGEN, sizeof(nl_aufheizung_t));
    nl_aufheizung_t *tmp = (nl_aufheizung_t *)malloc(sizeof(nl_aufheizung_t));
    if (!l->aufheizungen || !tmp) {
        free(tmp);
        k->sp.b[NSP_AUFHEIZUNGEN].fehler++;
        return 0;
    }
    l->a_kopf = 0;
    nsp_bereich_laden(k, NSP_AUFHEIZUNGEN, satz_aufheizung, tmp);
    free(tmp);
    return l->a_n;
}

static int tage_laden(n_kern_t *k)
{
    nl_t *l = &k->l;
    if (l->n_tage) return 0;
    // Jeder Satz ist ein ganzer Stand; der letzte gültige gilt
    tage_ctx_t *x = (tage_ctx_t *)calloc(1, sizeof(tage_ctx_t));
    if (!x) {
        k->sp.b[NSP_TAGE].fehler++;
        return 0;
    }
    nsp_bereich_laden(k, NSP_TAGE, satz_tage, x);
    int n = 0;
    const tage_stand_t *g = &x->s[1];
    if (g->da) {
        memcpy(l->tage, g->t, sizeof(nl_tag_t) * g->n);
        l->n_tage = g->n;
        if (g->nr > l->nr) l->nr = g->nr;
        l->gesamt = g->gesamt;
        n = g->n;
    }
    if (x->strom_n) strom_uebernehmen(l, x->strom, x->strom_n);
    free(x);
    return n;
}

static bool verlauf_laden(n_kern_t *k)
{
    nvl_t *v = &k->verlauf;
    verlauf_ctx_t x = {(int64_t *)malloc(sizeof(int64_t) * NVL_MIN), N_KEINE};
    if (!x.geschrieben) {
        k->sp.b[NSP_VERLAUF].fehler++;
        return false;
    }
    for (int i = 0; i < NVL_MIN; i++) x.geschrieben[i] = N_KEINE;
    nsp_bereich_laden(k, NSP_VERLAUF, satz_verlauf, &x);
    if (x.max != N_KEINE) {
        // Plätze, die keine Minute aus dem Fenster bis zur jüngsten geladenen tragen, sind leer
        for (int p = 0; p < NVL_MIN; p++) {
            if (x.geschrieben[p] != N_KEINE && x.geschrieben[p] > x.max - NVL_MIN) continue;
            for (int i = 0; i < v->n; i++)
                if (v->r[i].m) v->r[i].m[p] = NAN;
        }
        // Lücke bis jetzt: die nächste Minute läuft ab der jüngsten geladenen + 1; nvl_eintragen füllt bis zur
        // ersten neuen Minute mit None (wie nach einer Pause), verbunden wird nichts
        if (v->m_akt == N_KEINE) {
            v->m_akt = x.max + 1;
        } else if (v->m_akt > x.max + 1) {
            int64_t bis = v->m_akt - (x.max + 1) < NVL_MIN ? v->m_akt : x.max + 1 + NVL_MIN;
            for (int64_t m = x.max + 1; m < bis; m++)
                for (int i = 0; i < v->n; i++)
                    if (v->r[i].m) v->r[i].m[pmod(m, NVL_MIN)] = NAN;
        }
        k->sp.verlauf_bis = x.max + 1;
    }
    free(x.geschrieben);
    return x.max != N_KEINE;
}

void nsp_laden(n_kern_t *k)
{
    nsp_t *s = &k->sp;
    if (!s->aktiv || s->geladen || k->ms < NSP_UHR_AB_MS) return;
    s->geladen = true;
    int nb = bezuege_laden(k);
    int na = aufheizungen_laden(k);
    int nt = tage_laden(k);
    bool vl = verlauf_laden(k);
    k->l.geaendert = 0;
    k->l.bew_neu = true;                // Bewertung und Gramm nach dem Geladenen
    uint8_t *p = (uint8_t *)malloc(TAGE_MAX);
    s->tage_crc = p ? nsp_crc32(0, p, tage_satz(&k->l, p)) : 0;
    if (p) s->strom_crc = nsp_crc32(0, p, strom_satz(&k->l, p));
    free(p);
    s->energie_gesichert_wh = k->l.energie_gesamt_wh;
    nl_tage_nachrechnen(&k->l, k->ms);  // nach tage_crc: das Ergebnis gilt als ungesichert und wird geschrieben
    s->tage_ms = s->verlauf_ms = k->ms;
    s->minute = k->ms / 60000;
    nz_datum(k->ms, s->datum, sizeof s->datum);
    char text[160];
    if (nb || na || nt || vl) {
        snprintf(text, sizeof text, "Gespeicherte Daten geladen (Bezüge %d, Aufheizungen %d, Tage %d, Verlauf %s)", nb,
                 na, nt, vl ? "ja" : "nein");
        nk_journal(k, "system", text);
    }
    uint32_t verworfen = 0;
    for (int a = 0; a < NSP_REZEPTE; a++) verworfen += s->b[a].verworfen;   // Rezepte und Logbuch: n_rezepte.c
    verworfen -= s->verlauf_veraltet;   // Verlauf einer anderen Wertliste: nichts zu tun, steht nur in der Diagnose
    if (verworfen) {
        snprintf(text, sizeof text, "Gespeicherte Daten: %lu Sätze unlesbar oder veraltet, übersprungen",
                 (unsigned long)verworfen);
        nk_journal(k, "system", text);
    }
}

// ------------------------------------------------------------------ Sichern
static void bezuege_sichern(n_kern_t *k)
{
    // der jüngste (Ende, Erholung) und alle, die die Reinigungserkennung umgedeutet haben kann (≤ 180 s)
    nl_t *l = &k->l;
    uint8_t *p = (uint8_t *)malloc(BEZUG_MAX);
    if (!p) return;
    int n = 0;
    while (n < l->b_n && (n == 0 || k->ms - nl_bezug_nr(l, n)->start_ms <= 180000)) n++;
    for (int i = n - 1; i >= 0; i--) {
        const nl_bezug_t *b = nl_bezug_nr(l, i);
        nsp_satz_schreiben(k, NSP_BEZUEGE, TYP_BEZUG, VER_BEZUG, p, bezug_satz(b, p));
    }
    free(p);
}

static void aufheizung_sichern(n_kern_t *k)
{
    nl_t *l = &k->l;
    if (!l->a_n || !l->aufheizungen) return;
    uint8_t *p = (uint8_t *)malloc(AUFHEIZUNG_MAX);
    if (!p) return;
    const nl_aufheizung_t *a = &l->aufheizungen[(l->a_kopf + l->a_n - 1) % NL_AUFHEIZUNGEN];
    nsp_satz_schreiben(k, NSP_AUFHEIZUNGEN, TYP_AUFHEIZUNG, VER_AUFHEIZUNG, p, aufheizung_satz(a, p));
    free(p);
}

static void tage_sichern(n_kern_t *k)
{
    uint8_t *p = (uint8_t *)malloc(TAGE_MAX);
    if (!p) return;
    uint32_t n = tage_satz(&k->l, p), crc = nsp_crc32(0, p, n);
    if (crc != k->sp.tage_crc && nsp_satz_schreiben(k, NSP_TAGE, TYP_TAGE, VER_TAGE, p, n)) k->sp.tage_crc = crc;
    _Static_assert(STROM_MAX <= TAGE_MAX, "Puffer für den Satz Strom");
    n = strom_satz(&k->l, p);
    crc = nsp_crc32(0, p, n);
    if (crc != k->sp.strom_crc && nsp_satz_schreiben(k, NSP_TAGE, TYP_STROM, VER_STROM, p, n)) k->sp.strom_crc = crc;
    if (crc == k->sp.strom_crc) k->sp.energie_gesichert_wh = k->l.energie_gesamt_wh;
    free(p);
}

// Zähler für MQTT: mit Flash nur der gesicherte Stand, damit er nach einem Neustart nie kleiner ist als schon gemeldet
// (Home Assistant hielte das für einen neuen Zähler). NAN = noch nicht geladen
double n_kern_energie_gesichert_wh(const n_kern_t *k)
{
    if (!k->sp.aktiv) return k->l.energie_gesamt_wh;
    return k->sp.geladen ? k->sp.energie_gesichert_wh : NAN;
}

static void verlauf_sichern(n_kern_t *k)
{
    nsp_t *s = &k->sp;
    nvl_t *v = &k->verlauf;
    if (v->m_akt == N_KEINE) return;
    int64_t bis = v->m_akt, von = s->verlauf_bis;   // abgeschlossene Minuten [von, bis)
    if (von == N_KEINE || von < bis - (NVL_MIN - 1)) von = bis - (NVL_MIN - 1);
    int spalte[RP_W_ANZAHL], n = 0;
    for (int i = 0; i < v->n; i++)
        if (v->r[i].m) spalte[n++] = i;
    if (von >= bis || n == 0) {
        s->verlauf_bis = bis;
        return;
    }
    uint32_t max = 4u + 2u + 2u * (uint32_t)n + 8u + 2u + VERLAUF_BLOCK * (uint32_t)n * 4u;
    uint8_t *p = (uint8_t *)malloc(max);
    if (!p) return;
    for (int64_t m0 = von; m0 < bis; m0 += VERLAUF_BLOCK) {
        uint16_t cnt = (uint16_t)(bis - m0 < VERLAUF_BLOCK ? bis - m0 : VERLAUF_BLOCK);
        bool werte = false;
        wpuf_t w = {p, 0, max};
        w_u32(&w, s->vertrag_kennung);
        w_u16(&w, (uint16_t)n);
        for (int j = 0; j < n; j++) w_u16(&w, (uint16_t)v->r[spalte[j]].wert);
        w_i64(&w, m0);
        w_u16(&w, cnt);
        for (uint16_t t = 0; t < cnt; t++) {
            int64_t pos = pmod(m0 + t, NVL_MIN);
            for (int j = 0; j < n; j++) {
                float f = v->r[spalte[j]].m[pos];
                werte = werte || !isnan(f);
                w_f32(&w, f);
            }
        }
        if (werte) nsp_satz_schreiben(k, NSP_VERLAUF, TYP_VERLAUF, VER_VERLAUF, p, w.n);
    }
    free(p);
    s->verlauf_bis = bis;
}

static void ereignisse_sichern(n_kern_t *k)
{
    nl_t *l = &k->l;
    if (l->geaendert & NL_GEAENDERT_BEZUEGE) bezuege_sichern(k);
    if (l->geaendert & NL_GEAENDERT_AUFHEIZUNGEN) aufheizung_sichern(k);
}

void nsp_schritt(n_kern_t *k)
{
    nsp_t *s = &k->sp;
    if (!s->aktiv) return;
    if (!s->geladen) {
        nsp_laden(k);
        if (!s->geladen) {
            k->l.geaendert = 0;     // vor dem Laden (Uhr nicht gestellt) wird nichts gesichert
            return;
        }
    }
    bool tage = k->l.geaendert != 0;
    ereignisse_sichern(k);
    k->l.geaendert = 0;
    // Im Standby wächst nur die Grundlast: beim Wechsel dorthin sichern, danach stündlich (Flash-Verschleiß)
    const char *z = k->l.zustand;
    const bool ruht = z && (!strcmp(z, "standby") || !strcmp(z, "aus"));
    if (ruht && !s->ruht) tage = true;
    s->ruht = ruht;
    int64_t minute = k->ms / 60000;
    if (minute != s->minute) {      // Tageswechsel
        s->minute = minute;
        char d[16];
        nz_datum(k->ms, d, sizeof d);
        if (strcmp(d, s->datum) != 0) {
            tage = true;
            n_kopieren(s->datum, sizeof s->datum, d);
        }
    }
    if (tage || k->ms - s->tage_ms >= (ruht ? NSP_TAGE_RUHE_MS : NSP_TAGE_MS)) {
        tage_sichern(k);
        s->tage_ms = k->ms;
    }
    if (k->ms - s->verlauf_ms >= NSP_VERLAUF_MS) {
        verlauf_sichern(k);
        s->verlauf_ms = k->ms;
    }
}

void nsp_sichern(n_kern_t *k)
{
    nsp_t *s = &k->sp;
    if (!s->aktiv || !s->geladen) return;
    ereignisse_sichern(k);
    k->l.geaendert = 0;
    tage_sichern(k);
    verlauf_sichern(k);
    s->tage_ms = s->verlauf_ms = k->ms;
}

void nsp_json(const n_kern_t *k, n_json_t *j)
{
    const nsp_t *s = &k->sp;
    nj_obj(j);
    nj_kb(j, "aktiv", s->aktiv);
    nj_kb(j, "geladen", s->geladen);
    uint32_t bytes = 0;
    for (int a = 0; a < NSP_ARTEN; a++) bytes += s->b[a].n * NSP_SEKTOR;
    nj_ki(j, "bytes", bytes);
    nj_key(j, "verlauf_gesichert_bis_ms");
    if (s->verlauf_bis == N_KEINE) nj_null(j);
    else nj_int(j, s->verlauf_bis * 60000);
    nj_key(j, "bereiche");
    nj_obj(j);
    for (int a = 0; a < NSP_ARTEN; a++) {
        const nsp_bereich_t *b = &s->b[a];
        nj_key(j, ART_NAME[a]);
        nj_obj(j);
        nj_ki(j, "sektoren", b->n);
        nj_ki(j, "geladen", b->geladen);
        nj_ki(j, "verworfen", b->verworfen);
        nj_ki(j, "saetze", b->saetze);
        nj_ki(j, "bytes", b->bytes);
        nj_ki(j, "loeschungen", b->loeschungen);
        nj_ki(j, "fehler", b->fehler);
        nj_key(j, "letzte_ms");
        if (b->letzt_ms == N_KEINE) nj_null(j);
        else nj_int(j, b->letzt_ms);
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
    nj_obj_ende(j);
}
