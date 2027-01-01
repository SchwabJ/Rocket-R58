// Rezepte und Shot-Logbuch, wie
// werkzeuge/simulator/rezepte.py. Felder und API: docs/schnittstellen.md.
//
// Ablage: je Art (Rezepte, Logbuch) ein Bereich hinter den Bereichen von n_speicher.c, geteilt in zwei gleich große
// Bänke. Die aktive Bank trägt im Kopf eine Generation; Sätze werden nur angehängt (ein Rezept als ganzer Satz je
// Änderung, Löschen als Löschsatz, beim Laden gilt der letzte Satz je Schlüssel). Passt ein Satz nicht mehr, werden
// die lebenden Sätze in die andere Bank kopiert und deren Kopf zuletzt geschrieben: Fällt der Strom dabei aus, gilt
// die alte Bank weiter. Ein Satz mit falscher Prüfsumme wird übersprungen; ist ein Satzkopf zerstört, endet das Lesen
// dort und das nächste Schreiben kopiert um.
//
// RAM: die Zahlen der Rezepte (für Bewertung und Gramm) und der Ort ihrer Sätze; Texte und Logbuch bleiben im Flash
// und werden bei Bedarf gelesen. Ohne Flash (Prüfstand ohne „F“) liegen beide Bänke im RAM.
//
// Grenzen: belegte Bytes (lebende Sätze) höchstens Bank minus Kopf; dazu für neue NRZ_REZEPTE_MAX und NRZ_EINTRAEGE_MAX.
// Ist das Logbuch voll, fällt der älteste Eintrag ohne Bewertung, dann der älteste bewertete; ein Eintrag, der
// „bestes“ eines Rezepts ist, fällt nie. Speichern wird dafür nie abgelehnt.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "n_intern.h"
#include "n_waage.h"

#define BANK_KOPF 16u
#define BANK_KENNUNG 0x315A524Eu   // "NRZ1"
#define SATZ_KENNUNG 0x5A52u
#define SATZ_KOPF 12u
#define VER 1u
enum { T_META = 1, T_REZEPT = 2, T_REZEPT_WEG = 3, T_EINTRAG = 4, T_EINTRAG_WEG = 5, T_WIEGUNG = 6, T_KURVE = 7 };
enum { A_REZEPTE = 0, A_LOGBUCH = 1 };

#define R_TEXTE 7
#define ZIEL_LO 10                  // Zielzeit in s, wie die Regeln shot.ziel_von_s und shot.ziel_bis_s (test_rezepte.py vergleicht)
#define ZIEL_HI 60
enum { RT_KURZ, RT_BOHNE, RT_ROESTER, RT_DATUM, RT_GETRAENK, RT_MAHLGRAD, RT_NOTIZ };
static const char *const R_TEXT[R_TEXTE] = {"kurzname", "bohne", "roester", "roestdatum", "getraenk", "mahlgrad", "notiz"};
static const uint16_t R_ZEICHEN[R_TEXTE] = {16, 40, 40, 10, 24, 16, 120};
#define R_FEST 18u                  // id, bestes, dosis, ausbeute, von, bis, kaffee, dampf
#define E_FEST 31u                  // nr, rezept, start, dauer, soll, dosis, ausbeute, bewertung, merker
#define TEXT_BYTES(z) (4u * (z) + 1u)
#define R_VORBR 5u                  // Schwanz hinter den Texten, nur wenn das Rezept Vorbrühen festlegt: Art, an, Pause
#define R_ENDE 2u                   // dahinter, nur wenn das Rezept das Ende des Bezugs festlegt: Art, Zeit
#define R_SIEB 1u                   // dahinter, nur wenn es einen Siebträger nennt: seine Nummer (nbr_sieb_t)
#define NUTZ_MAX (R_FEST + 2u * R_TEXTE + 4u * (16u + 40u + 40u + 10u + 24u + 16u + 120u) + R_VORBR + R_ENDE + R_SIEB)
#define W_NUTZ 31u                  // Wiegung: nr, Gewichte, Ziel, Dosis, Kennzeichen, Zeiten, Fluss
#define K_NUTZ (7u + 2u * NRZ_KURVE)   // Kurve: nr, Abstand, Anzahl, Punkte
#define META_GROESSE (SATZ_KOPF + 12u)   // nächste id, aktiv, Standard (ältere Sätze ohne Standard: 8 Byte)
enum { VB_OHNE = 0, VB_AUS = 1, VB_AN = 2 };
#define WEG_GROESSE (SATZ_KOPF + 4u)
#define E_MIN_GROESSE (SATZ_KOPF + ((E_FEST + 4u + 3u) & ~3u))
#define KEIN_SOLL 0xFFu
#define DOSIS_MAX 65535u            // 6553,5 g (Speicherformat: 0,1 g in 16 Bit)

typedef struct {                    // Rezept ganz (nur vorübergehend)
    nrz_rezept_t z;
    char t[R_TEXTE][TEXT_BYTES(120)];
    uint8_t vorbr;                  // VB_*; VB_OHNE: beim Anwenden bleibt das Vorbrühen, wie es ist
    uint16_t vorbr_ms, vorbr_pause_ms;   // nur bei VB_AN
} rz_voll_t;

typedef struct {                    // Logbuch-Eintrag ganz (nur vorübergehend)
    uint32_t nr, rezept;            // rezept 0 = keins
    int64_t start_ms;               // roh (Uhr des Kerns)
    bool uhr;                       // false = Uhr nicht gestellt, Uhrzeit unbekannt (JSON null)
    double dauer_s;
    uint8_t soll;                   // KEIN_SOLL = unbekannt
    uint16_t dosis, ausbeute;       // 0,1 g, 0 = nicht gesetzt
    uint8_t bewertung;              // 0 = keine
    char mahlgrad[TEXT_BYTES(16)], notiz[TEXT_BYTES(120)];
} rz_eintrag_t;

typedef struct {                    // Logbuch-Index (vorübergehend, beim Lesen gebaut; 32 Byte)
    int64_t start_ms;               // roh, auch bei ungestellter Uhr (für den Tag der Gramm-Summe)
    uint32_t nr, rezept;
    uint16_t off, groesse, dosis;
    uint8_t bewertet, weg;
    uint16_t w_off, k_off;          // Wiegung und Kurve dazu, 0 = keine
    uint8_t w_n, k_n;               // Größe ihrer Sätze in 4 Byte
    uint8_t vorzeitig;              // nrz_vorzeitig laut Wiegung
} lb_idx_t;
_Static_assert(NSP_S_LOGBUCH / 2 * NSP_SEKTOR <= 65536, "Logbuch-Bank höchstens 64 KB (Versatz 16 Bit)");

// ------------------------------------------------------------------ Bytes (Little Endian)
typedef struct {
    uint8_t *p;
    uint32_t n;
} wb_t;
static void wb_roh(wb_t *w, const void *d, uint32_t n)
{
    memcpy(w->p + w->n, d, n);
    w->n += n;
}
static void wb_u8(wb_t *w, uint8_t v) { w->p[w->n++] = v; }
static void wb_u16(wb_t *w, uint16_t v)
{
    wb_u8(w, (uint8_t)v);
    wb_u8(w, (uint8_t)(v >> 8));
}
static void wb_u32(wb_t *w, uint32_t v)
{
    wb_u16(w, (uint16_t)v);
    wb_u16(w, (uint16_t)(v >> 16));
}
static void wb_u64(wb_t *w, uint64_t v)
{
    wb_u32(w, (uint32_t)v);
    wb_u32(w, (uint32_t)(v >> 32));
}
static void wb_text(wb_t *w, const char *s)
{
    uint16_t n = (uint16_t)strlen(s);
    wb_u16(w, n);
    wb_roh(w, s, n);
}

typedef struct {
    const uint8_t *p;
    uint32_t n, pos;
    bool ok;
} rb_t;
static const uint8_t *rb_roh(rb_t *r, uint32_t n)
{
    if (!r->ok || r->pos + n > r->n) {
        r->ok = false;
        return NULL;
    }
    const uint8_t *q = r->p + r->pos;
    r->pos += n;
    return q;
}
static uint8_t rb_u8(rb_t *r)
{
    const uint8_t *q = rb_roh(r, 1);
    return q ? q[0] : 0;
}
static uint16_t rb_u16(rb_t *r)
{
    const uint8_t *q = rb_roh(r, 2);
    return q ? (uint16_t)(q[0] | q[1] << 8) : 0;
}
static uint32_t rb_u32(rb_t *r)
{
    const uint8_t *q = rb_roh(r, 4);
    return q ? (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24 : 0;
}
static uint64_t rb_u64(rb_t *r)
{
    uint64_t lo = rb_u32(r);
    return lo | (uint64_t)rb_u32(r) << 32;
}
static void rb_text(rb_t *r, char *aus, uint32_t max)
{
    uint16_t n = rb_u16(r);
    const uint8_t *q = rb_roh(r, n);
    if (!q || n >= max) {
        r->ok = false;
        aus[0] = 0;
        return;
    }
    memcpy(aus, q, n);
    aus[n] = 0;
}

static uint32_t aufgefuellt(uint32_t n) { return (n + 3u) & ~3u; }
static uint32_t satz_groesse(uint32_t nutz) { return SATZ_KOPF + aufgefuellt(nutz); }

// Ganzer Satz (Kopf, Nutzlast, Füllung) in p, Rückgabe Länge
static uint32_t satz_fassen(uint8_t typ, const uint8_t *nutz, uint32_t len, uint8_t *p)
{
    wb_t w = {p, 0};
    wb_u16(&w, SATZ_KENNUNG);
    wb_u8(&w, typ);
    wb_u8(&w, VER);
    wb_u32(&w, len);
    wb_u32(&w, nsp_crc32(nsp_crc32(0, p + 2, 6), nutz, len));
    wb_roh(&w, nutz, len);
    while (w.n % 4u) wb_u8(&w, 0);
    return w.n;
}

// ------------------------------------------------------------------ Bänke
static nsp_bereich_t *bereich(n_kern_t *k, int a) { return &k->sp.b[NSP_REZEPTE + a]; }
static uint32_t bank_bytes(n_kern_t *k, int a) { return (uint32_t)(bereich(k, a)->n / 2u) * NSP_SEKTOR; }
static uint32_t nutzbar(n_kern_t *k, int a) { return bank_bytes(k, a) - BANK_KOPF; }

static bool io_lesen(n_kern_t *k, int a, int bank, uint32_t off, void *d, uint32_t n)
{
    nrz_ablage_t *x = &k->rz.a[a];
    if (off + n > bank_bytes(k, a)) return false;
    if (x->emu) {
        memcpy(d, x->emu + (uint32_t)bank * bank_bytes(k, a) + off, n);
        return true;
    }
    return k->pf.speicher_lesen(k->pf.ctx, bereich(k, a)->start + (uint32_t)bank * bank_bytes(k, a) + off, d, n);
}

static bool io_schreiben(n_kern_t *k, int a, int bank, uint32_t off, const void *d, uint32_t n)
{
    nrz_ablage_t *x = &k->rz.a[a];
    nsp_bereich_t *b = bereich(k, a);
    bool ok = off + n <= bank_bytes(k, a);
    if (ok && x->emu) memcpy(x->emu + (uint32_t)bank * bank_bytes(k, a) + off, d, n);
    else if (ok) ok = k->pf.speicher_schreiben(k->pf.ctx, b->start + (uint32_t)bank * bank_bytes(k, a) + off, d, n);
    if (!ok) b->fehler++;
    b->bytes += n;
    b->letzt_ms = k->ms;
    return ok;
}

static bool bank_loeschen(n_kern_t *k, int a, int bank)
{
    nrz_ablage_t *x = &k->rz.a[a];
    nsp_bereich_t *b = bereich(k, a);
    for (uint32_t s = 0; s < b->n / 2u; s++) {
        uint32_t off = (uint32_t)bank * bank_bytes(k, a) + s * NSP_SEKTOR;
        if (x->emu) memset(x->emu + off, 0xFF, NSP_SEKTOR);
        else if (!k->pf.speicher_loeschen(k->pf.ctx, b->start + off)) {
            b->fehler++;
            return false;
        }
        b->loeschungen++;
    }
    return true;
}

static bool bank_kopf(n_kern_t *k, int a, int bank, uint32_t *gen)
{
    uint8_t p[BANK_KOPF];
    if (!io_lesen(k, a, bank, 0, p, BANK_KOPF)) return false;
    rb_t r = {p, BANK_KOPF, 0, true};
    uint32_t ken = rb_u32(&r);
    uint8_t art = rb_u8(&r), ver = rb_u8(&r);
    (void)rb_u16(&r);
    *gen = rb_u32(&r);
    return ken == BANK_KENNUNG && art == a && ver == VER && *gen != 0 && rb_u32(&r) == nsp_crc32(0, p, 12);
}

typedef void (*satz_fn)(n_kern_t *k, uint8_t typ, const uint8_t *p, uint32_t len, uint32_t off, uint16_t groesse,
                        void *ctx);

// Alle Sätze der aktiven Bank der Reihe nach; Rückgabe: Ende der Sätze (Schreibstelle)
static uint32_t bank_lesen(n_kern_t *k, int a, satz_fn f, void *ctx, bool zaehlen)
{
    nrz_ablage_t *x = &k->rz.a[a];
    nsp_bereich_t *b = bereich(k, a);
    if (!x->bank_ok) return BANK_KOPF;
    uint8_t *p = (uint8_t *)malloc(NUTZ_MAX);
    if (!p) {
        b->fehler++;
        return BANK_KOPF;
    }
    uint32_t pos = BANK_KOPF, bb = bank_bytes(k, a);
    while (pos + SATZ_KOPF <= bb) {
        uint8_t kopf[SATZ_KOPF];
        if (!io_lesen(k, a, x->bank, pos, kopf, SATZ_KOPF)) break;
        bool frei = true;
        for (unsigned i = 0; i < SATZ_KOPF; i++) frei = frei && kopf[i] == 0xFF;
        if (frei) break;
        rb_t r = {kopf, SATZ_KOPF, 0, true};
        uint16_t ken = rb_u16(&r);
        uint8_t typ = rb_u8(&r), ver = rb_u8(&r);
        uint32_t len = rb_u32(&r), crc = rb_u32(&r);
        if (ken != SATZ_KENNUNG || len > NUTZ_MAX || pos + satz_groesse(len) > bb ||
            !io_lesen(k, a, x->bank, pos + SATZ_KOPF, p, len)) {
            x->umkopieren = true;   // Satzkopf zerstört: weiter hinten ist nichts sicher zu finden
            if (zaehlen) b->verworfen++;
            break;
        }
        if (ver == VER && nsp_crc32(nsp_crc32(0, kopf + 2, 6), p, len) == crc) {
            if (zaehlen) b->geladen++;
            f(k, typ, p, len, pos, (uint16_t)satz_groesse(len), ctx);
        } else if (zaehlen) {
            b->verworfen++;
        }
        pos += satz_groesse(len);
    }
    free(p);
    return pos;
}

// Sätze anhängen; false: passt nicht (oder Bank fehlt), dann kopiert der Aufrufer um
static bool anhaengen(n_kern_t *k, int a, const uint8_t *p, uint32_t n)
{
    nrz_ablage_t *x = &k->rz.a[a];
    if (!x->bank_ok || x->umkopieren || x->pos + n > bank_bytes(k, a)) return false;
    if (!io_schreiben(k, a, x->bank, x->pos, p, n)) {
        x->umkopieren = true;
        return false;
    }
    x->pos += n;
    bereich(k, a)->saetze++;
    return true;
}

typedef struct {
    uint32_t off;
    uint16_t groesse;
    uint32_t neu_off;
} quelle_t;

// In die andere Bank: vorn (Meta), die lebenden Sätze aus der aktiven Bank, hinten (neuer Satz); Kopf zuletzt
static bool umkopieren(n_kern_t *k, int a, const uint8_t *vorn, uint32_t vorn_n, quelle_t *q, int nq,
                       const uint8_t *hinten, uint32_t hinten_n, uint32_t *hinten_off)
{
    nrz_ablage_t *x = &k->rz.a[a];
    int alt = x->bank, ziel = x->bank_ok ? 1 - x->bank : 0;
    uint32_t bb = bank_bytes(k, a), pos = BANK_KOPF;
    uint8_t *p = (uint8_t *)malloc(NUTZ_MAX + SATZ_KOPF + 4u);
    bool ok = p && bank_loeschen(k, a, ziel);
    if (ok && vorn_n) {
        ok = pos + vorn_n <= bb && io_schreiben(k, a, ziel, pos, vorn, vorn_n);
        pos += vorn_n;
    }
    for (int i = 0; ok && i < nq; i++) {
        ok = pos + q[i].groesse <= bb && q[i].groesse <= NUTZ_MAX + SATZ_KOPF + 4u &&
             io_lesen(k, a, alt, q[i].off, p, q[i].groesse) && io_schreiben(k, a, ziel, pos, p, q[i].groesse);
        q[i].neu_off = pos;
        pos += q[i].groesse;
    }
    if (ok && hinten_n) {
        ok = pos + hinten_n <= bb && io_schreiben(k, a, ziel, pos, hinten, hinten_n);
        if (hinten_off) *hinten_off = pos;
        pos += hinten_n;
    }
    if (ok) {
        uint8_t kopf[BANK_KOPF];
        wb_t w = {kopf, 0};
        wb_u32(&w, BANK_KENNUNG);
        wb_u8(&w, (uint8_t)a);
        wb_u8(&w, VER);
        wb_u16(&w, 0xFFFF);
        wb_u32(&w, x->gen + 1u);
        wb_u32(&w, nsp_crc32(0, kopf, 12));
        ok = io_schreiben(k, a, ziel, 0, kopf, BANK_KOPF);
    }
    free(p);
    if (!ok) return false;
    x->bank = (uint8_t)ziel;
    x->gen++;
    x->pos = pos;
    x->bank_ok = true;
    x->umkopieren = false;
    bereich(k, a)->saetze++;
    return true;
}

// ------------------------------------------------------------------ Sätze der Rezepte
static uint32_t rezept_nutz(const rz_voll_t *r, uint8_t *p)
{
    wb_t w = {p, 0};
    wb_u32(&w, r->z.id);
    wb_u32(&w, r->z.bestes);
    wb_u16(&w, r->z.dosis);
    wb_u16(&w, r->z.ausbeute);
    wb_u16(&w, r->z.von);
    wb_u16(&w, r->z.bis);
    wb_u8(&w, r->z.kaffee);
    wb_u8(&w, r->z.dampf);
    for (int i = 0; i < R_TEXTE; i++) wb_text(&w, r->t[i]);
    const bool ende = r->z.ende_art || r->z.ende_s || r->z.sieb;
    if (r->vorbr != VB_OHNE || ende) {   // ohne beides bleibt der Satz Byte für Byte wie früher
        wb_u8(&w, r->vorbr);
        wb_u16(&w, r->vorbr_ms);
        wb_u16(&w, r->vorbr_pause_ms);
    }
    if (ende) {
        wb_u8(&w, r->z.ende_art);
        wb_u8(&w, r->z.ende_s);
    }
    if (r->z.sieb) wb_u8(&w, r->z.sieb);
    return w.n;
}

static bool rezept_aus(const uint8_t *p, uint32_t len, rz_voll_t *r)
{
    rb_t q = {p, len, 0, true};
    memset(r, 0, sizeof *r);
    r->z.id = rb_u32(&q);
    r->z.bestes = rb_u32(&q);
    r->z.dosis = rb_u16(&q);
    r->z.ausbeute = rb_u16(&q);
    r->z.von = rb_u16(&q);
    r->z.bis = rb_u16(&q);
    r->z.kaffee = rb_u8(&q);
    r->z.dampf = rb_u8(&q);
    for (int i = 0; i < R_TEXTE; i++) rb_text(&q, r->t[i], TEXT_BYTES(R_ZEICHEN[i]));
    if (q.ok && q.pos < len) {
        r->vorbr = rb_u8(&q);
        r->vorbr_ms = rb_u16(&q);
        r->vorbr_pause_ms = rb_u16(&q);
        const bool ende = q.ok && q.pos < len;
        if (ende) {
            r->z.ende_art = rb_u8(&q);
            r->z.ende_s = rb_u8(&q);
            if (q.ok && q.pos < len) r->z.sieb = rb_u8(&q);
            if (r->z.ende_art > NWG_ART_ANZAHL) return false;
        }
        if (r->vorbr != VB_AUS && r->vorbr != VB_AN && !(ende && r->vorbr == VB_OHNE)) return false;
    }
    return q.ok && q.pos == len && r->z.id > 0;
}

static uint32_t meta_satz(const nrz_t *z, uint8_t *p)
{
    uint8_t n[12];
    wb_t w = {n, 0};
    wb_u32(&w, z->naechste_id);
    wb_u32(&w, z->aktiv);
    wb_u32(&w, z->standard);
    return satz_fassen(T_META, n, 12, p);
}

static uint32_t weg_satz(uint8_t typ, uint32_t schluessel, uint8_t *p)
{
    uint8_t n[4];
    wb_t w = {n, 0};
    wb_u32(&w, schluessel);
    return satz_fassen(typ, n, 4, p);
}

static int rezept_platz(const nrz_t *z, uint32_t id)
{
    for (int i = 0; i < z->n_r; i++)
        if (z->r[i].id == id) return i;
    return -1;
}

static void rezept_weg(nrz_t *z, int i)
{
    memmove(&z->r[i], &z->r[i + 1], sizeof(nrz_rezept_t) * (size_t)(z->n_r - i - 1));
    z->n_r--;
}

static void satz_rezepte(n_kern_t *k, uint8_t typ, const uint8_t *p, uint32_t len, uint32_t off, uint16_t groesse,
                         void *ctx)
{
    nrz_t *z = &k->rz;
    rz_voll_t *r = (rz_voll_t *)ctx;
    rb_t q = {p, len, 0, true};
    if (typ == T_META) {
        uint32_t nid = rb_u32(&q), akt = rb_u32(&q);
        if (q.ok) {
            if (nid > z->naechste_id) z->naechste_id = nid;
            z->aktiv = akt;
            z->standard = len >= 12 ? rb_u32(&q) : 0;
        }
    } else if (typ == T_REZEPT && rezept_aus(p, len, r)) {
        int i = rezept_platz(z, r->z.id);
        if (i < 0 && z->n_r < NRZ_REZEPTE_PLAETZE) i = z->n_r++;
        if (i < 0) return;
        z->r[i] = r->z;
        z->r[i].off = off;
        z->r[i].groesse = groesse;
        if (r->z.id >= z->naechste_id) z->naechste_id = r->z.id + 1u;
    } else if (typ == T_REZEPT_WEG) {
        uint32_t id = rb_u32(&q);
        int i = q.ok ? rezept_platz(z, id) : -1;
        if (i >= 0) rezept_weg(z, i);
        if (q.ok && id >= z->naechste_id) z->naechste_id = id + 1u;
    }
}

static void rezepte_sortieren(nrz_t *z)
{
    for (int i = 1; i < z->n_r; i++)
        for (int j = i; j > 0 && z->r[j - 1].id > z->r[j].id; j--) {
            nrz_rezept_t t = z->r[j];
            z->r[j] = z->r[j - 1];
            z->r[j - 1] = t;
        }
}

static void r_bytes_rechnen(nrz_t *z)
{
    z->r_bytes = META_GROESSE;
    for (int i = 0; i < z->n_r; i++) z->r_bytes += z->r[i].groesse;
}

static bool rezept_lesen(n_kern_t *k, const nrz_rezept_t *x, rz_voll_t *r)
{
    uint8_t *p = (uint8_t *)malloc(x->groesse);
    bool ok = p && io_lesen(k, A_REZEPTE, k->rz.a[A_REZEPTE].bank, x->off, p, x->groesse);
    if (ok) {
        rb_t q = {p, x->groesse, 0, true};
        (void)rb_u16(&q);
        (void)rb_u16(&q);
        uint32_t len = rb_u32(&q);
        ok = q.ok && SATZ_KOPF + len <= x->groesse && rezept_aus(p + SATZ_KOPF, len, r);
    }
    free(p);
    if (ok) r->z = *x;
    return ok;
}

// Rezepte festschreiben: Meta (wenn meta) und danach der Satz von r (oder der Löschsatz von weg_id)
static bool rezepte_schreiben(n_kern_t *k, bool meta, const rz_voll_t *r, uint32_t weg_id)
{
    nrz_t *z = &k->rz;
    uint8_t *p = (uint8_t *)malloc(META_GROESSE + NUTZ_MAX + SATZ_KOPF + 4u);
    uint8_t *nutz = (uint8_t *)malloc(NUTZ_MAX);
    quelle_t *q = (quelle_t *)malloc(sizeof(quelle_t) * (NRZ_REZEPTE_PLAETZE + 1u));
    bool ok = p && nutz && q;
    if (ok) {
        uint32_t n = meta ? meta_satz(z, p) : 0, satz_off = n, satz_n = 0;
        if (r) satz_n = satz_fassen(T_REZEPT, nutz, rezept_nutz(r, nutz), p + n);
        else if (weg_id) satz_n = weg_satz(T_REZEPT_WEG, weg_id, p + n);   // weg_id 0: nur Meta
        uint32_t id = r ? r->z.id : weg_id;
        uint32_t ende = z->a[A_REZEPTE].pos;
        if (anhaengen(k, A_REZEPTE, p, n + satz_n)) {
            satz_off += ende;
        } else {
            // Umkopieren: Meta, alle anderen Rezepte, dann das geänderte (gelöscht: keins)
            uint8_t m[META_GROESSE];
            uint32_t mn = meta_satz(z, m);
            int nq = 0;
            for (int i = 0; i < z->n_r; i++)
                if (z->r[i].id != id) q[nq++] = (quelle_t){z->r[i].off, z->r[i].groesse, 0};
            ok = umkopieren(k, A_REZEPTE, m, mn, q, nq, r ? p + n : NULL, r ? satz_n : 0, &satz_off);
            int j = 0;
            for (int i = 0; ok && i < z->n_r; i++)
                if (z->r[i].id != id) z->r[i].off = q[j++].neu_off;
        }
        if (ok && r) {
            int i = rezept_platz(z, id);
            if (i < 0) {
                i = z->n_r++;
                z->r[i] = r->z;
            } else {
                z->r[i] = r->z;
            }
            z->r[i].off = satz_off;
            z->r[i].groesse = (uint16_t)satz_n;
            rezepte_sortieren(z);
        }
        if (ok && !r) {
            int i = rezept_platz(z, weg_id);
            if (i >= 0) rezept_weg(z, i);
        }
        r_bytes_rechnen(z);
    }
    free(p);
    free(nutz);
    free(q);
    k->l.bew_neu = true;
    return ok;
}

// ------------------------------------------------------------------ Sätze des Logbuchs
static uint32_t eintrag_nutz(const rz_eintrag_t *e, uint8_t *p)
{
    wb_t w = {p, 0};
    wb_u32(&w, e->nr);
    wb_u32(&w, e->rezept);
    wb_u64(&w, (uint64_t)e->start_ms);
    double d = e->dauer_s;
    uint64_t u;
    memcpy(&u, &d, 8);
    wb_u64(&w, u);
    wb_u8(&w, e->soll);
    wb_u16(&w, e->dosis);
    wb_u16(&w, e->ausbeute);
    wb_u8(&w, e->bewertung);
    wb_u8(&w, e->uhr ? 1 : 0);
    wb_text(&w, e->mahlgrad);
    wb_text(&w, e->notiz);
    return w.n;
}

static bool eintrag_aus(const uint8_t *p, uint32_t len, rz_eintrag_t *e)
{
    rb_t q = {p, len, 0, true};
    memset(e, 0, sizeof *e);
    e->nr = rb_u32(&q);
    e->rezept = rb_u32(&q);
    int64_t st = (int64_t)rb_u64(&q);
    uint64_t u = rb_u64(&q);
    memcpy(&e->dauer_s, &u, 8);
    e->soll = rb_u8(&q);
    e->dosis = rb_u16(&q);
    e->ausbeute = rb_u16(&q);
    e->bewertung = rb_u8(&q);
    uint8_t merker = rb_u8(&q);
    e->start_ms = st;
    e->uhr = merker & 1u;
    rb_text(&q, e->mahlgrad, sizeof e->mahlgrad);
    rb_text(&q, e->notiz, sizeof e->notiz);
    return q.ok && q.pos == len && e->nr > 0 && e->bewertung <= 5;
}

typedef struct {
    lb_idx_t *x;
    int n, max;
    rz_eintrag_t *tmp;
    bool voll;                      // kein Speicher für den Index
} lb_ctx_t;

static void satz_logbuch(n_kern_t *k, uint8_t typ, const uint8_t *p, uint32_t len, uint32_t off, uint16_t groesse,
                         void *ctx)
{
    (void)k;
    lb_ctx_t *c = (lb_ctx_t *)ctx;
    uint32_t nr;
    if (typ == T_EINTRAG) {
        if (!eintrag_aus(p, len, c->tmp)) return;
        nr = c->tmp->nr;
    } else if (typ == T_EINTRAG_WEG || typ == T_WIEGUNG || typ == T_KURVE) {
        rb_t q = {p, len, 0, true};
        nr = rb_u32(&q);
        if (!q.ok) return;
    } else {
        return;
    }
    int i = 0;
    while (i < c->n && c->x[i].nr != nr) i++;
    if (typ == T_EINTRAG_WEG) {
        if (i < c->n) {
            c->x[i].weg = 1;
            c->x[i].w_off = c->x[i].k_off = c->x[i].w_n = c->x[i].k_n = c->x[i].vorzeitig = 0;
        }
        return;
    }
    if (typ != T_EINTRAG) {         // gehört zu einem Eintrag davor. Ohne ihn zählt er nicht und fällt beim Umkopieren weg
        if (i == c->n || c->x[i].weg || groesse / 4u > 255) return;
        if (typ == T_WIEGUNG) {
            c->x[i].w_off = (uint16_t)off;
            c->x[i].w_n = (uint8_t)(groesse / 4u);
            rb_t q = {p, len, 0, true};   // wie wiegung_aus, nur das Nötige
            (void)rb_u32(&q);
            const int32_t end = (int32_t)rb_u32(&q);
            (void)rb_u32(&q);
            const int32_t ziel_dg = rb_u16(&q);
            (void)rb_u16(&q);
            (void)rb_u8(&q);
            const uint8_t stopp = rb_u8(&q);
            c->x[i].vorzeitig = q.ok && nrz_vorzeitig(stopp, end, ziel_dg * 10);
        } else {
            c->x[i].k_off = (uint16_t)off;
            c->x[i].k_n = (uint8_t)(groesse / 4u);
        }
        return;
    }
    if (i == c->n) {
        if (c->n == c->max) {       // kann nicht sein (je Eintrag mindestens E_MIN_GROESSE Byte)
            c->voll = true;
            return;
        }
        memset(&c->x[c->n++], 0, sizeof c->x[0]);
    }
    lb_idx_t *e = &c->x[i];
    e->nr = nr;
    e->off = (uint16_t)off;
    e->groesse = groesse;
    e->rezept = c->tmp->rezept;
    e->start_ms = c->tmp->start_ms;
    e->dosis = c->tmp->dosis;
    e->bewertet = c->tmp->bewertung != 0;
    e->weg = 0;
}

static void satz_zaehlen(n_kern_t *k, uint8_t typ, const uint8_t *p, uint32_t len, uint32_t off, uint16_t groesse,
                         void *ctx)
{
    (void)k;
    (void)p;
    (void)len;
    (void)off;
    (void)groesse;
    if (typ == T_EINTRAG) (*(int *)ctx)++;
}

// Lebende Einträge, nach Nummer aufsteigend; *n = Anzahl, *ok = gelesen. Ein Speicherblock, so groß wie die Bank
// Eintragssätze hat (erst zählen, dann lesen), damit beim Lesen nie zwei Blöcke zugleich belegt sind und ein leeres
// Logbuch nicht die vollen 8 KB des C3 (341 × 24 Byte) braucht.
static lb_idx_t *lb_index(n_kern_t *k, int *n, bool zaehlen, bool *ok)
{
    int max = 0;
    (void)bank_lesen(k, A_LOGBUCH, satz_zaehlen, &max, false);
    if (max < 1) max = 1;
    lb_ctx_t c = {(lb_idx_t *)malloc(sizeof(lb_idx_t) * (size_t)max), 0, max,
                  (rz_eintrag_t *)malloc(sizeof(rz_eintrag_t)), false};
    *n = 0;
    *ok = c.x && c.tmp;
    if (!*ok) {
        free(c.x);
        free(c.tmp);
        bereich(k, A_LOGBUCH)->fehler++;
        return NULL;
    }
    uint32_t ende = bank_lesen(k, A_LOGBUCH, satz_logbuch, &c, zaehlen);
    if (zaehlen) k->rz.a[A_LOGBUCH].pos = ende;
    free(c.tmp);
    int m = 0;
    for (int i = 0; i < c.n; i++)
        if (!c.x[i].weg) c.x[m++] = c.x[i];
    for (int i = 1; i < m; i++)
        for (int j = i; j > 0 && c.x[j - 1].nr > c.x[j].nr; j--) {
            lb_idx_t t = c.x[j];
            c.x[j] = c.x[j - 1];
            c.x[j - 1] = t;
        }
    *n = m;
    *ok = !c.voll;
    return c.x;
}

static bool eintrag_lesen(n_kern_t *k, const lb_idx_t *x, rz_eintrag_t *e)
{
    uint8_t *p = (uint8_t *)malloc(x->groesse);
    bool ok = p && io_lesen(k, A_LOGBUCH, k->rz.a[A_LOGBUCH].bank, x->off, p, x->groesse);
    if (ok) {
        rb_t q = {p, x->groesse, 0, true};
        (void)rb_u32(&q);
        uint32_t len = rb_u32(&q);
        ok = SATZ_KOPF + len <= x->groesse && eintrag_aus(p + SATZ_KOPF, len, e);
    }
    free(p);
    return ok;
}

static bool ist_bestes(const nrz_t *z, uint32_t nr)
{
    for (int i = 0; i < z->n_r; i++)
        if (z->r[i].bestes == nr) return true;
    return false;
}

// ------------------------------------------------------------------ Wiegung und Kurve
static uint32_t wiegung_nutz(const nrz_wiegung_t *g, uint8_t *p)
{
    wb_t w = {p, 0};
    wb_u32(&w, g->nr);
    wb_u32(&w, (uint32_t)g->end_cg);
    wb_u32(&w, (uint32_t)g->stopp_cg);
    wb_u16(&w, g->ziel_dg);
    wb_u16(&w, g->dosis_dg);
    wb_u8(&w, g->art);
    wb_u8(&w, g->stopp);
    wb_u8(&w, g->hinweis);
    wb_u8(&w, g->grund);
    wb_u8(&w, (uint8_t)(g->gelernt | g->ungenau << 1 | (g->neustart >= 0) << 2 | (g->neustart > 0) << 3 | g->dosis_eingestellt << 4));
    wb_u16(&w, (uint16_t)g->rest_s);
    wb_u16(&w, g->shot_ds);
    wb_u16(&w, g->tropf_ds);
    wb_u16(&w, g->hebel_ds);
    wb_u16(&w, g->fluss_cgs);
    return w.n;
}

static bool wiegung_aus(const uint8_t *p, uint32_t len, nrz_wiegung_t *g)
{
    rb_t q = {p, len, 0, true};
    memset(g, 0, sizeof *g);
    g->nr = rb_u32(&q);
    g->end_cg = (int32_t)rb_u32(&q);
    g->stopp_cg = (int32_t)rb_u32(&q);
    g->ziel_dg = rb_u16(&q);
    g->dosis_dg = rb_u16(&q);
    g->art = rb_u8(&q);
    g->stopp = rb_u8(&q);
    g->hinweis = rb_u8(&q);
    g->grund = rb_u8(&q);
    const uint8_t m = rb_u8(&q);
    g->gelernt = m & 1u;
    g->ungenau = m & 2u;
    g->neustart = (int8_t)(m & 4u ? (m & 8u) != 0 : -1);
    g->dosis_eingestellt = m & 16u;   // ältere Einträge nennen es nicht und gelten als gewogen
    g->rest_s = (int16_t)rb_u16(&q);
    g->shot_ds = rb_u16(&q);
    g->tropf_ds = rb_u16(&q);
    g->hebel_ds = rb_u16(&q);
    g->fluss_cgs = rb_u16(&q);
    return q.ok;
}

static uint32_t kurve_nutz(const nrz_wiegung_t *g, uint8_t *p)
{
    wb_t w = {p, 0};
    wb_u32(&w, g->nr);
    wb_u16(&w, g->kurve_ms);
    wb_u8(&w, g->kurve_n);
    for (int i = 0; i < g->kurve_n && i < NRZ_KURVE; i++) wb_u16(&w, (uint16_t)g->kurve[i]);
    return w.n;
}

static bool kurve_aus(const uint8_t *p, uint32_t len, nrz_wiegung_t *g)
{
    rb_t q = {p, len, 0, true};
    g->nr = rb_u32(&q);
    g->kurve_ms = rb_u16(&q);
    g->kurve_n = rb_u8(&q);
    if (g->kurve_n > NRZ_KURVE) return false;
    for (int i = 0; i < g->kurve_n; i++) g->kurve[i] = (int16_t)rb_u16(&q);
    return q.ok && g->kurve_ms > 0;
}

// Satz einer Wiegung oder Kurve lesen, wie eintrag_lesen
static bool wiegung_lesen(n_kern_t *k, uint32_t off, uint32_t groesse, bool (*aus)(const uint8_t *, uint32_t, nrz_wiegung_t *), nrz_wiegung_t *g)
{
    uint8_t *p = off ? (uint8_t *)malloc(groesse) : NULL;
    bool ok = p && io_lesen(k, A_LOGBUCH, k->rz.a[A_LOGBUCH].bank, off, p, groesse);
    if (ok) {
        rb_t q = {p + 4, 4, 0, true};
        const uint32_t len = rb_u32(&q);
        ok = SATZ_KOPF + len <= groesse && aus(p + SATZ_KOPF, len, g);
    }
    free(p);
    return ok;
}

static uint32_t lb_bytes(const lb_idx_t *x) { return x->groesse + 4u * x->w_n + 4u * x->k_n; }

// Kurven sind der größte Teil und am ehesten entbehrlich: die älteste fällt weg, die eines „bestes“ zuletzt. 0 = keine mehr da
static uint32_t kurve_verdraengen(const nrz_t *z, lb_idx_t *x, int n, uint32_t nr)
{
    for (int runde = 0; runde < 2; runde++)
        for (int i = 0; i < n; i++) {
            if (x[i].weg || !x[i].k_n || x[i].nr == nr || (!runde && ist_bestes(z, x[i].nr))) continue;
            const uint32_t b = 4u * x[i].k_n;
            x[i].k_off = x[i].k_n = 0;
            return b;
        }
    return 0;
}

// Logbuch ändern. e = neuer Stand des Eintrags nr; w = Wiegung und Kurve zum vorhandenen Eintrag nr; beide NULL: Eintrag nr
// fällt weg. Verdrängt bei Bedarf, zuerst Kurven, dann ganze Einträge.
static bool logbuch_aendern(n_kern_t *k, uint32_t nr, const rz_eintrag_t *e, const nrz_wiegung_t *w)
{
    nrz_t *z = &k->rz;
    int n = 0;
    bool gelesen;
    lb_idx_t *x = lb_index(k, &n, false, &gelesen);
    uint8_t *nutz = (uint8_t *)malloc(NUTZ_MAX);
    uint8_t *satz = (uint8_t *)malloc(NUTZ_MAX + W_NUTZ + K_NUTZ + 3u * (SATZ_KOPF + 4u));
    bool ok = nutz && satz && gelesen;
    uint32_t satz_n = 0;
    int selbst = -1;
    for (int i = 0; ok && i < n; i++)
        if (x[i].nr == nr) selbst = i;
    if (w && selbst < 0) ok = false;
    if (ok && e) satz_n = satz_fassen(T_EINTRAG, nutz, eintrag_nutz(e, nutz), satz);
    if (ok && w) {
        satz_n = satz_fassen(T_WIEGUNG, nutz, wiegung_nutz(w, nutz), satz);
        if (w->kurve_n) satz_n += satz_fassen(T_KURVE, nutz, kurve_nutz(w, nutz), satz + satz_n);
    }
    // Neuer Bestand: ohne die ersetzten Sätze, mit den neuen; dann verdrängen, bis Anzahl und Bytes passen
    int anzahl = 0;
    uint32_t bytes = satz_n;
    if (ok && selbst >= 0) {
        lb_idx_t *y = &x[selbst];
        if (w) y->w_off = y->k_off = y->w_n = y->k_n = 0;
        else if (e) y->off = y->groesse = 0;   // Wiegung und Kurve bleiben
        else y->weg = 1;
    }
    for (int i = 0; ok && i < n; i++)
        if (!x[i].weg) {
            anzahl++;
            bytes += lb_bytes(&x[i]);
        }
    if (e && selbst < 0) anzahl++;
    uint32_t frei;
    while (ok && bytes > nutzbar(k, A_LOGBUCH) && (frei = kurve_verdraengen(z, x, n, nr)) != 0) bytes -= frei;
    int n_weg = 0;
    while (ok && (anzahl > NRZ_EINTRAEGE_MAX || bytes > nutzbar(k, A_LOGBUCH))) {
        int opfer = -1;
        for (int runde = 0; runde < 2 && opfer < 0; runde++)
            for (int i = 0; i < n && opfer < 0; i++)
                if (!x[i].weg && i != selbst && x[i].bewertet == runde && !ist_bestes(z, x[i].nr)) opfer = i;
        if (opfer < 0) break;
        x[opfer].weg = 2;           // 2 = verdrängt
        anzahl--;
        bytes -= lb_bytes(&x[opfer]);
        n_weg++;
    }
    if (ok) {
        // Anhängen: Löschsätze der verdrängten, dann die neuen Sätze (oder der Löschsatz)
        const bool loeschen = !e && !w;
        uint32_t len = (uint32_t)n_weg * WEG_GROESSE + (loeschen ? WEG_GROESSE : satz_n);
        uint8_t *alle = (uint8_t *)malloc(len);
        bool angehaengt = false;
        if (alle) {
            uint32_t o = 0;
            for (int i = 0; i < n; i++)
                if (x[i].weg == 2) o += weg_satz(T_EINTRAG_WEG, x[i].nr, alle + o);
            if (loeschen) {
                o += weg_satz(T_EINTRAG_WEG, nr, alle + o);
            } else {
                memcpy(alle + o, satz, satz_n);
                o += satz_n;
            }
            angehaengt = anhaengen(k, A_LOGBUCH, alle, o);
            free(alle);
        }
        if (!angehaengt) {
            // Mit Kurven ist die Bank immer voll: gleich etwas Luft schaffen, sonst wird bei jedem Bezug umkopiert
            while (bytes > nutzbar(k, A_LOGBUCH) / 4u * 3u && (frei = kurve_verdraengen(z, x, n, nr)) != 0) bytes -= frei;
            // Reihenfolge je Bezug: Eintrag, Wiegung, Kurve. Ein geänderter Eintrag kommt zuletzt, seine beiden hinter ihm
            quelle_t *q = (quelle_t *)malloc(sizeof(quelle_t) * (size_t)(n ? 3 * n : 1));
            int nq = 0;
            for (int i = 0; q && ok && i < n; i++) {
                if (x[i].weg) continue;
                const uint32_t g_w = 4u * x[i].w_n, g_k = 4u * x[i].k_n;
                if (e && i == selbst) {
                    const int bank = z->a[A_LOGBUCH].bank;
                    ok = (!g_w || io_lesen(k, A_LOGBUCH, bank, x[i].w_off, satz + satz_n, g_w)) &&
                         (!g_k || io_lesen(k, A_LOGBUCH, bank, x[i].k_off, satz + satz_n + g_w, g_k));
                    satz_n += g_w + g_k;
                    continue;
                }
                q[nq++] = (quelle_t){x[i].off, x[i].groesse, 0};
                if (g_w) q[nq++] = (quelle_t){x[i].w_off, (uint16_t)g_w, 0};
                if (g_k) q[nq++] = (quelle_t){x[i].k_off, (uint16_t)g_k, 0};
            }
            ok = ok && q && umkopieren(k, A_LOGBUCH, NULL, 0, q, nq, loeschen ? NULL : satz, loeschen ? 0 : satz_n, NULL);
            free(q);
        }
    }
    if (ok) {
        z->n_e = (uint16_t)anzahl;
        z->e_bytes = bytes;
    }
    free(x);
    free(nutz);
    free(satz);
    k->l.bew_neu = true;
    return ok;
}

static bool logbuch_schreiben(n_kern_t *k, uint32_t nr, const rz_eintrag_t *e) { return logbuch_aendern(k, nr, e, NULL); }

// ------------------------------------------------------------------ Laden
void nrz_frei(n_kern_t *k)
{
    nrz_t *z = &k->rz;
    free(z->r);
    free(z->a[0].emu);
    free(z->a[1].emu);
    memset(z, 0, sizeof *z);
}

void nrz_laden(n_kern_t *k)
{
    nrz_t *z = &k->rz;
    if (z->geladen) return;
    z->geladen = true;
    z->naechste_id = 1;
    z->r = (nrz_rezept_t *)calloc(NRZ_REZEPTE_PLAETZE, sizeof(nrz_rezept_t));
    bool flash = k->pf.speicher_groesse > 0;
    for (int a = 0; a < 2; a++) {
        nrz_ablage_t *x = &z->a[a];
        if (!flash) {
            // Prüfstand ohne Flash: beide Bänke im RAM, leer
            x->emu = (uint8_t *)malloc(2u * bank_bytes(k, a));
            if (x->emu) memset(x->emu, 0xFF, 2u * bank_bytes(k, a));
        }
    }
    if (!z->r || (flash && !k->sp.aktiv) || (!flash && (!z->a[0].emu || !z->a[1].emu))) {
        z->aus = true;
        return;
    }
    for (int a = 0; a < 2; a++) {
        nrz_ablage_t *x = &z->a[a];
        uint32_t g0 = 0, g1 = 0;
        bool ok0 = bank_kopf(k, a, 0, &g0), ok1 = bank_kopf(k, a, 1, &g1);
        x->bank_ok = ok0 || ok1;
        x->bank = (uint8_t)(ok1 && (!ok0 || g1 > g0) ? 1 : 0);
        x->gen = !x->bank_ok ? 0 : x->bank ? g1 : g0;   // ohne gültige Bank: Generation 1 beim ersten Schreiben
        x->pos = BANK_KOPF;
    }
    rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
    if (r) z->a[A_REZEPTE].pos = bank_lesen(k, A_REZEPTE, satz_rezepte, r, true);
    free(r);
    if (z->aktiv && rezept_platz(z, z->aktiv) < 0) z->aktiv = 0;
    if (z->standard && rezept_platz(z, z->standard) < 0) z->standard = 0;
    rezepte_sortieren(z);
    r_bytes_rechnen(z);
    int n = 0;
    bool gelesen;
    lb_idx_t *x = lb_index(k, &n, true, &gelesen);
    z->n_e = (uint16_t)n;
    z->e_bytes = 0;
    for (int i = 0; i < n; i++) z->e_bytes += lb_bytes(&x[i]);
    free(x);
    k->l.bew_neu = true;
}

static bool bereit(n_kern_t *k)
{
    nrz_laden(k);
    return !k->rz.aus;
}

const nrz_rezept_t *nrz_rezept(const n_kern_t *k, uint32_t id)
{
    const nrz_t *z = &k->rz;
    if (!id || !z->r) return NULL;
    int i = rezept_platz(z, id);
    return i < 0 ? NULL : &z->r[i];
}

const nrz_rezept_t *nrz_aktiv(n_kern_t *k)
{
    if (!bereit(k)) return NULL;
    return nrz_rezept(k, k->rz.aktiv);
}

// ------------------------------------------------------------------ JSON
static void dosis_json(n_json_t *j, const char *name, uint16_t v)
{
    if (v) nj_kz(j, name, v / 10.0);
    else nj_kn(j, name);
}
static void zahl_oder_null(n_json_t *j, const char *name, uint32_t v)
{
    if (v) nj_ki(j, name, v);
    else nj_kn(j, name);
}
static void text_oder_null(n_json_t *j, const char *name, const char *s) { nj_ks(j, name, *s ? s : NULL); }

static void rezept_json(const rz_voll_t *r, n_json_t *j)
{
    nj_obj(j);
    nj_ki(j, "id", r->z.id);
    for (int i = RT_KURZ; i <= RT_GETRAENK; i++) text_oder_null(j, R_TEXT[i], r->t[i]);
    dosis_json(j, "dosis_g", r->z.dosis);
    dosis_json(j, "ausbeute_g", r->z.ausbeute);
    zahl_oder_null(j, "ziel_von_s", r->z.von);
    zahl_oder_null(j, "ziel_bis_s", r->z.bis);
    zahl_oder_null(j, "kaffee_soll", r->z.kaffee);
    zahl_oder_null(j, "dampf_soll", r->z.dampf);
    if (r->vorbr == VB_OHNE) nj_kn(j, "vorbruehen_an");
    else nj_kb(j, "vorbruehen_an", r->vorbr == VB_AN);
    zahl_oder_null(j, "vorbruehen_ms", r->vorbr_ms);
    zahl_oder_null(j, "vorbruehen_pause_ms", r->vorbr_pause_ms);
    nj_ks(j, "ende_art", nwk_art_text(r->z.ende_art - 1));
    zahl_oder_null(j, "ende_s", r->z.ende_s);
    zahl_oder_null(j, "siebtraeger", r->z.sieb);
    text_oder_null(j, "mahlgrad", r->t[RT_MAHLGRAD]);
    text_oder_null(j, "notiz", r->t[RT_NOTIZ]);
    zahl_oder_null(j, "bestes_nr", r->z.bestes);
    nj_obj_ende(j);
}

static void eintrag_vorbr_json(const n_kern_t *k, uint32_t nr, n_json_t *j);
// Was die Waage zu diesem Bezug weiß. Fehlt ganz, wenn es nichts gibt
static void eintrag_waage_json(n_kern_t *k, const rz_eintrag_t *e, const lb_idx_t *x, n_json_t *j)
{
    nrz_wiegung_t *g = x && x->w_off ? (nrz_wiegung_t *)malloc(sizeof *g) : NULL;
    if (g && wiegung_lesen(k, x->w_off, 4u * x->w_n, wiegung_aus, g)) {
        const bool gewogen = g->end_cg != INT32_MIN;
        const uint16_t dosis = e->dosis ? e->dosis : g->dosis_dg;   // von Hand Eingetragenes geht vor
        nj_key(j, "waage");
        nj_obj(j);
        nj_key(j, "gewicht_g");
        if (gewogen) nj_rund(j, g->end_cg / 100.0, 2);
        else nj_null(j);
        dosis_json(j, "ziel_g", g->ziel_dg);
        dosis_json(j, "dosis_g", dosis);
        nj_kb(j, "dosis_gewogen", !e->dosis && g->dosis_dg && !g->dosis_eingestellt);
        nj_key(j, "verhaeltnis");
        if (gewogen && dosis) nj_rund(j, g->end_cg / 10.0 / dosis, 2);
        else nj_null(j);
        nj_ks(j, "ende_art", nwk_art_text(g->art));
        nj_ks(j, "beendet", nwk_stopp_text(g->stopp));   // null = von Hand
        nj_ks(j, "hinweis", nwk_hinweis_text(g->hinweis));
        nj_ks(j, "gewicht_zaehlt_nicht", nwk_grund_text(g->grund));
        nj_key(j, "stopp_g");
        if (g->stopp && gewogen) nj_rund(j, g->stopp_cg / 100.0, 2);
        else nj_null(j);
        nj_key(j, "fluss_gs");
        if (g->fluss_cgs) nj_rund(j, g->fluss_cgs / 100.0, 2);
        else nj_null(j);
        nj_kz(j, "bezug_s", g->shot_ds / 10.0);
        dosis_json(j, "tropfen_s", g->tropf_ds);
        dosis_json(j, "hebel_s", g->hebel_ds);   // vom Stopp bis Hebel unten: so lange drückt der Kaffee noch nach
        nj_kb(j, "gelernt", g->gelernt);
        nj_kb(j, "ungenau", g->ungenau);
        if (g->neustart < 0) nj_kn(j, "waage_neu");
        else nj_kb(j, "waage_neu", g->neustart);
        if (g->rest_s < 0) nj_kn(j, "waage_rest_s");
        else nj_ki(j, "waage_rest_s", g->rest_s);
        nj_kb(j, "kurve", x->k_off != 0);
        nj_obj_ende(j);
    }
    free(g);
}

static void eintrag_json(n_kern_t *k, const rz_eintrag_t *e, const lb_idx_t *x, n_json_t *j)
{
    nj_obj(j);
    nj_ki(j, "nr", e->nr);
    zahl_oder_null(j, "rezept_id", e->rezept);
    nj_key(j, "start_ms");
    if (!e->uhr) nj_null(j);
    else nj_int(j, e->start_ms);
    nj_kz(j, "dauer_s", e->dauer_s);
    nj_key(j, "kaffee_soll");
    if (e->soll == KEIN_SOLL) nj_null(j);
    else nj_int(j, e->soll);
    dosis_json(j, "dosis_g", e->dosis);
    dosis_json(j, "ausbeute_g", e->ausbeute);
    text_oder_null(j, "mahlgrad", e->mahlgrad);
    text_oder_null(j, "notiz", e->notiz);
    zahl_oder_null(j, "bewertung", e->bewertung);
    eintrag_vorbr_json(k, e->nr, j);
    eintrag_waage_json(k, e, x, j);
    nj_obj_ende(j);
}

static uint32_t eintraege_max_zahl(n_kern_t *k)
{
    uint32_t b = nutzbar(k, A_LOGBUCH) / E_MIN_GROESSE;
    return b < NRZ_EINTRAEGE_MAX ? b : NRZ_EINTRAEGE_MAX;
}

static void anwenden_json(const nrz_t *z, bool fertig_zeigen, n_json_t *j);

static void rezepte_liste_json(n_kern_t *k, n_json_t *j)
{
    nrz_t *z = &k->rz;
    rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
    nj_obj(j);
    nj_key(j, "rezepte");
    nj_arr(j);
    for (int i = 0; r && i < z->n_r; i++)
        if (rezept_lesen(k, &z->r[i], r)) rezept_json(r, j);
    nj_arr_ende(j);
    zahl_oder_null(j, "aktiv", z->aktiv);
    zahl_oder_null(j, "standard", z->standard);
    anwenden_json(z, false, j);
    nj_ki(j, "rezepte_max", NRZ_REZEPTE_MAX);
    nj_ki(j, "eintraege_max", eintraege_max_zahl(k));
    nj_ki(j, "eintraege_belegt", z->n_e);
    nj_key(j, "speicher");
    nj_obj(j);
    nj_ki(j, "rezepte_bytes", z->r_bytes);
    nj_ki(j, "rezepte_bytes_max", nutzbar(k, A_REZEPTE));
    nj_ki(j, "logbuch_bytes", z->e_bytes);
    nj_ki(j, "logbuch_bytes_max", nutzbar(k, A_LOGBUCH));
    nj_obj_ende(j);
    nj_obj_ende(j);
    free(r);
}

// ------------------------------------------------------------------ Prüfen
static int fehler(n_json_t *aus, int status, const char *text, const char *code)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status;
}

static int fehler_felder(n_json_t *aus, const char *text, const n_json_t *felder)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", "ungueltig");
    nj_key(aus, "felder");
    nj_roh(aus, felder->fehler ? "{}" : felder->p);
    nj_obj_ende(aus);
    return 400;
}

// Zeichen in s, UINT32_MAX bei ungültigem UTF-8. Lose Folgebytes, zu lange Formen und Surrogate zählen nicht still als „kein Zeichen“:
// Sonst passte ein Text nach Zeichen, aber nicht nach Bytes in NUTZ_MAX (höchstens 4 je Zeichen)
static uint32_t zeichen(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    uint32_t n = 0;
    while (*p) {
        const unsigned char c = *p++;
        int folge = 0;
        unsigned lo = 0x80, hi = 0xBF;   // Grenzen des ersten Folgebytes
        if (c >= 0x80) {
            if (c < 0xC2 || c > 0xF4) return UINT32_MAX;
            folge = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
            if (c == 0xE0) lo = 0xA0;
            else if (c == 0xED) hi = 0x9F;
            else if (c == 0xF0) lo = 0x90;
            else if (c == 0xF4) hi = 0x8F;
        }
        for (; folge; folge--, p++, lo = 0x80, hi = 0xBF)
            if (*p < lo || *p > hi) return UINT32_MAX;
        n++;
    }
    return n;
}

static bool ganz(const cJSON *x, double *v)
{
    if (!cJSON_IsNumber(x)) return false;
    *v = x->valuedouble;
    return isfinite(*v) && *v == floor(*v);
}

// Fehlertext für einen Wert, NULL = in Ordnung (Ergebnis in *aus)
static const char *dosis_pruefen(const cJSON *x, uint16_t *aus)
{
    if (cJSON_IsNull(x)) {
        *aus = 0;
        return NULL;
    }
    if (!cJSON_IsNumber(x) || !isfinite(x->valuedouble)) return "Zahl erwartet";
    double v = x->valuedouble;
    if (!(v > 0) || v > DOSIS_MAX / 10.0) return "größer als 0 und höchstens 6553,5";
    double z = floor(v * 10.0 + 0.5);
    if (fabs(v * 10.0 - z) > 1e-6) return "in Schritten von 0,1";
    *aus = (uint16_t)z;
    return NULL;
}

static const char *ganz_pruefen(const cJSON *x, int lo, int hi, const char *bereich_text, uint32_t *aus)
{
    double v;
    if (cJSON_IsNull(x)) {
        *aus = 0;
        return NULL;
    }
    if (!ganz(x, &v)) return "ganze Zahl erwartet";
    if (v < lo || v > hi) return bereich_text;
    *aus = (uint32_t)v;
    return NULL;
}

// Grenzen wie die Absicht im Vertrag. Ob die Maschine den Wert gerade annimmt, zählt erst beim Stellen
static const char *soll_pruefen(const cJSON *x, int art, uint32_t *aus)
{
    static char t[32];
    const rp_absicht_def_t *a = &rp_absichten[art];
    snprintf(t, sizeof t, "%d bis %d %s", (int)a->min, (int)a->max, a->einheit);
    return ganz_pruefen(x, (int)a->min, (int)a->max, t, aus);
}

static const char *text_pruefen(const cJSON *x, uint16_t max_zeichen, char *aus, size_t aus_max)
{
    static char t[32];
    if (cJSON_IsNull(x)) {
        aus[0] = 0;
        return NULL;
    }
    if (!cJSON_IsString(x)) return "Text erwartet";
    const uint32_t n = zeichen(x->valuestring);
    if (n == UINT32_MAX) return "Text erwartet";
    if (n > max_zeichen || strlen(x->valuestring) >= aus_max) {
        snprintf(t, sizeof t, "höchstens %u Zeichen", (unsigned)max_zeichen);
        return t;
    }
    n_kopieren(aus, aus_max, x->valuestring);
    return NULL;
}

static bool datum_ok(const char *s)
{
    if (strlen(s) != 10 || s[4] != '-' || s[7] != '-') return false;
    for (int i = 0; i < 10; i++)
        if (i != 4 && i != 7 && (s[i] < '0' || s[i] > '9')) return false;
    int j = atoi(s), m = atoi(s + 5), t = atoi(s + 8);
    return nz_datum_gueltig(j, m, t);
}

static bool feld_hat(const n_json_t *f, const char *name)
{
    char such[40];
    snprintf(such, sizeof such, "\"%s\":", name);
    return f->p && strstr(f->p, such) != NULL;
}

// Vorbrüh-Zeit wie die Einstellung der Hauptplatine: Die App stellt Zehntel, das große Display halbe Sekunden
static const char *vorbr_pruefen(const cJSON *x, int schluessel, uint16_t *aus)
{
    static char t[64];
    const rr_einst_info_t *i = rr_einst_info((uint16_t)schluessel);
    snprintf(t, sizeof t, "%g bis %g s", i->min / 1000.0, i->max / 1000.0);
    for (char *c = t; *c; c++)
        if (*c == '.') *c = ',';
    uint32_t v = 0;
    const char *f = ganz_pruefen(x, (int)i->min, (int)i->max, t, &v);
    if (!f) *aus = (uint16_t)v;
    return f;
}

// Rezept-Felder aus b in r übernehmen; Fehler je Feld in felder (Objekt). Rückgabe Anzahl Fehler.
static int rezept_pruefen(const cJSON *b, rz_voll_t *r, n_json_t *felder)
{
    int n = 0;
    nj_obj(felder);
    const cJSON *x;
    cJSON_ArrayForEach(x, b)
    {
        const char *f = NULL, *name = x->string;
        uint32_t v = 0;
        int t = -1;
        for (int i = 0; i < R_TEXTE; i++)
            if (strcmp(name, R_TEXT[i]) == 0) t = i;
        if (t >= 0) {
            f = text_pruefen(x, R_ZEICHEN[t], r->t[t], sizeof r->t[t]);
            if (!f && t == RT_DATUM && r->t[t][0] && !datum_ok(r->t[t])) f = "Datum JJJJ-MM-TT erwartet";
        } else if (strcmp(name, "dosis_g") == 0) {
            f = dosis_pruefen(x, &r->z.dosis);
        } else if (strcmp(name, "ausbeute_g") == 0) {
            f = dosis_pruefen(x, &r->z.ausbeute);
        } else if (strcmp(name, "ziel_von_s") == 0) {
            f = ganz_pruefen(x, ZIEL_LO, ZIEL_HI, "10 bis 60 s", &v);
            if (!f) r->z.von = (uint16_t)v;
        } else if (strcmp(name, "ziel_bis_s") == 0) {
            f = ganz_pruefen(x, ZIEL_LO, ZIEL_HI, "10 bis 60 s", &v);
            if (!f) r->z.bis = (uint16_t)v;
        } else if (strcmp(name, "kaffee_soll") == 0) {
            f = soll_pruefen(x, RP_A_SOLL_KAFFEE, &v);
            if (!f) r->z.kaffee = (uint8_t)v;
        } else if (strcmp(name, "dampf_soll") == 0) {
            f = soll_pruefen(x, RP_A_SOLL_DAMPF, &v);
            if (!f) r->z.dampf = (uint8_t)v;
        } else if (strcmp(name, "vorbruehen_an") == 0) {
            if (cJSON_IsNull(x)) r->vorbr = VB_OHNE;
            else if (cJSON_IsBool(x)) r->vorbr = cJSON_IsTrue(x) ? VB_AN : VB_AUS;
            else f = "true, false oder null erwartet";
        } else if (strcmp(name, "vorbruehen_ms") == 0) {
            f = vorbr_pruefen(x, RR_E_VORBRUEHEN_MS, &r->vorbr_ms);
        } else if (strcmp(name, "vorbruehen_pause_ms") == 0) {
            f = vorbr_pruefen(x, RR_E_VORBRUEHEN_PAUSE, &r->vorbr_pause_ms);
        } else if (strcmp(name, "ende_art") == 0) {
            const int art = cJSON_IsString(x) ? nwk_art(x->valuestring) : -1;
            if (cJSON_IsNull(x)) r->z.ende_art = 0;
            else if (art >= 0) r->z.ende_art = (uint8_t)(art + 1);
            else f = "aus, gewicht, zeit, zuerst, verhaeltnis oder null erwartet";
        } else if (strcmp(name, "ende_s") == 0) {
            f = ganz_pruefen(x, 3, 180, "3 bis 180 s", &v);
            if (!f) r->z.ende_s = (uint8_t)v;
        } else if (strcmp(name, "siebtraeger") == 0) {
            f = ganz_pruefen(x, 1, 255, "1 bis 255", &v);
            if (!f) r->z.sieb = (uint8_t)v;
        } else if (strcmp(name, "id") == 0 || strcmp(name, "bestes_nr") == 0) {
            f = "nicht änderbar";
        } else {
            f = "unbekanntes Feld";
        }
        if (f) {
            nj_ks(felder, name, f);
            n++;
        }
    }
    if (!feld_hat(felder, "kurzname") && !r->t[RT_KURZ][0]) {
        nj_ks(felder, "kurzname", "Pflichtfeld");
        n++;
    }
    // Vorbrühen „an“ braucht beide Zeiten; sonst gibt es keine (beim Ausschalten fallen die gemerkten weg)
    static const char *const ZEIT[2] = {"vorbruehen_ms", "vorbruehen_pause_ms"};
    uint16_t *zeit[2] = {&r->vorbr_ms, &r->vorbr_pause_ms};
    for (int i = 0; i < 2 && !feld_hat(felder, "vorbruehen_an"); i++) {
        const cJSON *y = cJSON_GetObjectItemCaseSensitive(b, ZEIT[i]);
        if (feld_hat(felder, ZEIT[i])) continue;
        if (r->vorbr == VB_AN && !*zeit[i]) {
            nj_ks(felder, ZEIT[i], "Pflichtfeld bei Vorbrühen");
            n++;
        } else if (r->vorbr != VB_AN) {
            if (y && !cJSON_IsNull(y)) {
                nj_ks(felder, ZEIT[i], "nur bei eingeschaltetem Vorbrühen");
                n++;
            }
            *zeit[i] = 0;
        }
    }
    if (!feld_hat(felder, "ziel_von_s") && !feld_hat(felder, "ziel_bis_s")) {
        if ((r->z.von == 0) != (r->z.bis == 0)) {
            nj_ks(felder, r->z.bis == 0 ? "ziel_bis_s" : "ziel_von_s", "von und bis gemeinsam angeben");
            n++;
        } else if (r->z.von && r->z.von >= r->z.bis) {
            nj_ks(felder, "ziel_von_s", "„von“ muss kleiner sein als „bis“");
            n++;
        }
    }
    nj_obj_ende(felder);
    return n;
}

// Passt r nach Bytes in die Ablage? 0 ja, 409 voll, 503 kein Speicher zum Rechnen
static int platz_da(n_kern_t *k, const rz_voll_t *r)
{
    const nrz_t *z = &k->rz;
    uint8_t *p = (uint8_t *)malloc(NUTZ_MAX);
    if (!p) return 503;
    const uint32_t g = satz_groesse(rezept_nutz(r, p));
    free(p);
    const int i = rezept_platz(z, r->z.id);
    return z->r_bytes - (i >= 0 ? z->r[i].groesse : 0u) + g > nutzbar(k, A_REZEPTE) ? 409 : 0;
}

static int voll_pruefen(n_kern_t *k, const rz_voll_t *r, bool neu, n_json_t *aus)
{
    nrz_t *z = &k->rz;
    if (neu && z->n_r >= NRZ_REZEPTE_MAX) {
        char t[48];
        snprintf(t, sizeof t, "Höchstens %d Rezepte", NRZ_REZEPTE_MAX);
        return fehler(aus, 409, t, "voll");
    }
    const int st = platz_da(k, r);
    if (st == 503) return fehler(aus, 503, "Kein Speicher", "speicher");
    return st ? fehler(aus, 409, "Speicher für Rezepte voll", "voll") : 0;
}

static bool zahl_pfad(const char *s, uint32_t *v)
{
    if (!*s || *s == '0') return false;
    uint64_t x = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return false;
        x = x * 10u + (uint64_t)(*s - '0');
        if (x > 2147483647u) return false;
    }
    *v = (uint32_t)x;
    return true;
}

// ------------------------------------------------------------------ Anwenden
// „Aktiv setzen“ wirkt wie ein Speicherplatz: Kaffee- und Dampf-Soll (Absichten wie die Taste in der App), Vorbrühen
// (Einstellungen der Hauptplatine, erst die Zeiten, dann der Schalter) und Zielfenster (Regeln shot.*, damit App und
// beide Displays dasselbe zeigen). Läuft ein Bezug, geschieht es danach. Jeder Teil endet mit „ok“ oder mit Grund.
#define ANW_FRIST_MS 20000          // so lange auf die Antwort der Hauptplatine
#define ANW_WARTEN_MS 60000         // Standardrezept nach dem Einschalten: so lange, bis die Hauptplatine gelesen ist
static const char *const ANW_TEIL[NRZ_T_ANZAHL] = {"kaffee_soll", "dampf_soll", "vorbruehen", "zielfenster"};
static const char *const ANW_NAME[NRZ_T_ANZAHL] = {"Kaffee-Soll", "Dampf-Soll", "Vorbrühen", "Shot-Ziel"};

// fertig_zeigen: auch ein gelungenes Anwenden melden (Antwort auf „aktiv setzen“). Die Liste zeigt nur Offenes und Fehler
static void anwenden_json(const nrz_t *z, bool fertig_zeigen, n_json_t *j)
{
    const nrz_anw_t *a = &z->anw;
    bool gut = a->stand == NRZ_A_FERTIG;
    for (int i = 0; i < NRZ_T_ANZAHL; i++) gut = gut && a->lage[i] != NRZ_L_FEHLER;
    nj_key(j, "anwenden");
    if (!a->id || (gut && !fertig_zeigen)) {
        nj_null(j);
        return;
    }
    const char *stand = a->stand == NRZ_A_WARTET ? "wartet" : "laeuft";
    if (a->stand == NRZ_A_FERTIG) {
        stand = "ok";
        for (int i = 0; i < NRZ_T_ANZAHL; i++)
            if (a->lage[i] == NRZ_L_FEHLER) stand = "fehler";
    }
    nj_obj(j);
    nj_ki(j, "id", a->id);
    nj_ks(j, "stand", stand);
    nj_key(j, "teile");
    nj_arr(j);
    for (int i = 0; i < NRZ_T_ANZAHL; i++) {
        if (a->lage[i] == NRZ_L_KEIN) continue;
        nj_obj(j);
        nj_ks(j, "teil", ANW_TEIL[i]);
        nj_ks(j, "stand", a->lage[i] == NRZ_L_OK ? "ok" : a->lage[i] == NRZ_L_FEHLER ? "fehler" : "offen");
        nj_ks(j, "grund", a->grund[i][0] ? a->grund[i] : NULL);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_obj_ende(j);
}

static void anw_ok(nrz_anw_t *a, int teil) { a->lage[teil] = NRZ_L_OK; }
static void anw_fehler(nrz_anw_t *a, int teil, const char *grund)
{
    a->lage[teil] = NRZ_L_FEHLER;
    n_kopieren(a->grund[teil], sizeof a->grund[teil], grund);
}

static bool anw_bezug(const n_kern_t *k)
{
    const n_wert_t *l = &k->wert[RP_W_BEZUG_LAEUFT];
    return k->l.bezug_aktiv || (l->art == NW_BOOL && l->b) || (k->rg && n_regel_vorbrueht(k->rg));
}

static bool anw_platine_da(const n_kern_t *k) { return !k->rg || (n_regel_verbunden(k->rg) && n_regel_bereit(k->rg)); }

static void anw_soll(n_kern_t *k, int teil, int soll)
{
    nrz_anw_t *a = &k->rz.anw;
    if (a->lage[teil] == NRZ_L_KEIN) return;
    if (!anw_platine_da(k)) {
        anw_fehler(a, teil, "Hauptplatine nicht erreichbar");
        return;
    }
    const n_wert_t w = nw_zahl(soll);
    char grund[200];
    const char *code;
    const na_eintrag_t *e = NULL;
    if (nk_absicht(k, teil == NRZ_T_KAFFEE ? "soll_kaffee" : "soll_dampf", &w, a->quelle, grund, sizeof grund, &code, &e) == 202) {
        a->absicht[teil] = e->id;
        return;
    }
    const n_wert_t *ist = &k->wert[teil == NRZ_T_KAFFEE ? RP_W_KESSEL_KAFFEE_SOLL : RP_W_KESSEL_DAMPF_SOLL];
    if (ist->art == NW_ZAHL && fabs(ist->z - soll) < 0.01) anw_ok(a, teil);
    else anw_fehler(a, teil, grund);
}

static void anw_ziel(n_kern_t *k, const nrz_rezept_t *x)
{
    nrz_anw_t *a = &k->rz.anw;
    if (a->lage[NRZ_T_ZIEL] == NRZ_L_KEIN) return;
    double bis = nk_regel_zahl(k, NL_ZIEL_ID[1], NAN), warn = nk_regel_zahl(k, NL_ZIEL_ID[2], NAN);
    char json[160];
    int n = snprintf(json, sizeof json, "{\"%s\":%u,\"%s\":%u", NL_ZIEL_ID[0], (unsigned)x->von, NL_ZIEL_ID[1], (unsigned)x->bis);
    if (!isnan(warn) && warn <= x->bis) {   // „zu lang ab“ rückt mit, im bisherigen Abstand zum Ende des Fensters
        int idx;
        const nv_regel_t *r = nv_regel(&k->v, NL_ZIEL_ID[2], &idx);
        double neu = x->bis + (!isnan(bis) && warn > bis ? warn - bis : 5);
        if (r && r->hat_bereich && neu > r->hi) neu = r->hi;
        if (neu > x->bis) n += snprintf(json + n, sizeof json - (size_t)n, ",\"%s\":%d", NL_ZIEL_ID[2], (int)neu);
        else n += snprintf(json + n, sizeof json - (size_t)n, ",\"%s\":null", NL_ZIEL_ID[2]);
    }
    snprintf(json + n, sizeof json - (size_t)n, "}");
    nl_letzter_festhalten(k);
    k->rz.ziel_hand = false;   // das Rezept selbst ist kein Handgriff
    k->rz.anw_schreibt = true;
    n_json_t j;
    nj_init(&j, 512);
    int st = n_kern_api(k, "PUT", "/api/v1/regeln", NULL, json, strlen(json), "lokal", &j);
    nj_frei(&j);
    k->rz.anw_schreibt = false;
    if (st == 200) anw_ok(a, NRZ_T_ZIEL);
    else anw_fehler(a, NRZ_T_ZIEL, "Shot-Ziel abgelehnt");
}

// Noch ein Auftrag für diese Einstellung unterwegs? Dann ist der gelesene Wert gleich überholt
static bool anw_unterwegs(const n_kern_t *k, int schluessel)
{
    for (int i = 0; i < NRG_JOBS; i++) {
        const nrg_job_t *j = &k->rg->job[i];
        if (j->id && j->art == NRG_A_EINST_SCHREIBEN && j->schluessel == schluessel &&
            (j->stand == NRG_J_WARTET || j->stand == NRG_J_GESENDET)) return true;
    }
    return false;
}

// Eine Einstellung schreiben, wenn sie abweicht. false: ging nicht hinaus
static bool anw_einst(n_kern_t *k, int schluessel, int32_t wert, uint32_t *job)
{
    const nrg_einst_t *e = n_regel_einst(k->rg, (uint16_t)schluessel);
    *job = 0;
    if (e && e->wert == wert && !anw_unterwegs(k, schluessel)) return true;
    *job = n_regel_einst_schreiben(k->rg, (uint16_t)schluessel, wert, 0);
    return *job != 0;
}

static void anw_vorbruehen_an(n_kern_t *k, const rz_voll_t *r)
{
    nrz_anw_t *a = &k->rz.anw;
    a->schritt = 1;
    a->frist_ms = k->ms + ANW_FRIST_MS;
    if (!anw_einst(k, RR_E_VORBRUEHEN_AN, r->vorbr == VB_AN, &a->job[0])) anw_fehler(a, NRZ_T_VORBRUEHEN, "Ging nicht an die Hauptplatine");
    else if (!a->job[0]) anw_ok(a, NRZ_T_VORBRUEHEN);
    a->job[1] = 0;
}

static void anw_vorbruehen(n_kern_t *k, const rz_voll_t *r)
{
    nrz_anw_t *a = &k->rz.anw;
    if (a->lage[NRZ_T_VORBRUEHEN] == NRZ_L_KEIN) return;
    const nrg_einst_t *e = k->rg ? n_regel_einst(k->rg, RR_E_VORBRUEHEN_AN) : NULL;
    if (k->rg && !anw_platine_da(k)) anw_fehler(a, NRZ_T_VORBRUEHEN, "Hauptplatine nicht erreichbar");
    else if (!e || e->min == e->max) anw_fehler(a, NRZ_T_VORBRUEHEN, "Diese Hauptplatine kann nicht vorbrühen");
    else if (k->sperre && strcmp(a->quelle, "lokal") != 0) anw_fehler(a, NRZ_T_VORBRUEHEN, "Maschine ist gesperrt");
    else if (r->vorbr != VB_AN) anw_vorbruehen_an(k, r);
    else {
        a->schritt = 0;
        if (!anw_einst(k, RR_E_VORBRUEHEN_MS, r->vorbr_ms, &a->job[0]) ||
            !anw_einst(k, RR_E_VORBRUEHEN_PAUSE, r->vorbr_pause_ms, &a->job[1]))
            anw_fehler(a, NRZ_T_VORBRUEHEN, "Ging nicht an die Hauptplatine");
    }
}

// Ergebnis eines Auftrags: 0 offen, 1 angenommen, -1 abgelehnt
static int anw_job(const n_kern_t *k, uint32_t id)
{
    const nrg_job_t *j = id ? n_regel_job(k->rg, id) : NULL;
    if (!j) return 1;               // nichts zu schreiben (oder längst beantwortet und verdrängt)
    if (j->stand != NRG_J_FERTIG) return 0;
    return j->ergebnis == RR_OK ? 1 : -1;
}

static void anw_ausfuehren(n_kern_t *k)
{
    nrz_anw_t *a = &k->rz.anw;
    const nrz_rezept_t *x = nrz_rezept(k, a->id);
    rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
    if (!x || !r || !rezept_lesen(k, x, r)) {
        free(r);
        for (int i = 0; i < NRZ_T_ANZAHL; i++)
            if (a->lage[i] == NRZ_L_OFFEN) anw_fehler(a, i, "Rezept nicht lesbar");
        a->stand = NRZ_A_LAEUFT;
        return;
    }
    a->stand = NRZ_A_LAEUFT;
    a->frist_ms = k->ms + ANW_FRIST_MS;
    anw_ziel(k, x);
    anw_soll(k, NRZ_T_KAFFEE, x->kaffee);
    anw_soll(k, NRZ_T_DAMPF, x->dampf);
    anw_vorbruehen(k, r);
    free(r);
}

// Alle Teile geklärt: melden, was nicht angekommen ist (Journal), nie halb still
static void anw_abschluss(n_kern_t *k)
{
    nrz_anw_t *a = &k->rz.anw;
    for (int i = 0; i < NRZ_T_ANZAHL; i++)
        if (a->lage[i] == NRZ_L_OFFEN) return;
    a->stand = NRZ_A_FERTIG;
    a->fertig_ms = k->ms;
    const nrz_rezept_t *x = nrz_rezept(k, a->id);
    rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
    const bool da = x && r && rezept_lesen(k, x, r);
    char text[320];
    size_t n = (size_t)snprintf(text, sizeof text, "Rezept „%s“", da ? r->t[RT_KURZ] : "?");
    bool fehler_da = false;
    for (int i = 0; i < NRZ_T_ANZAHL && n < sizeof text; i++) {
        if (a->lage[i] != NRZ_L_FEHLER) continue;
        n += (size_t)snprintf(text + n, sizeof text - n, "%s %s (%s)", fehler_da ? "," : ": nicht übernommen:", ANW_NAME[i], a->grund[i]);
        fehler_da = true;
    }
    if (!fehler_da && n < sizeof text) snprintf(text + n, sizeof text - n, " angewendet");
    nk_journal(k, "system", text);
    free(r);
}

int nrz_anwenden(n_kern_t *k, uint32_t id, const char *quelle)
{
    if (!bereit(k)) return 503;
    const nrz_rezept_t *x = nrz_rezept(k, id);
    if (!x) return 404;
    rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
    if (!r || !rezept_lesen(k, x, r)) {
        free(r);
        return 500;
    }
    const uint32_t alt = k->rz.aktiv;
    k->rz.aktiv = id;
    if (!rezepte_schreiben(k, true, NULL, 0)) {
        k->rz.aktiv = alt;
        free(r);
        return 500;
    }
    nrz_anw_t *a = &k->rz.anw;
    memset(a, 0, sizeof *a);
    if (k->rz.ziel_hand) {   // neu angewendet: der Handgriff ist vorbei
        k->rz.ziel_hand = false;
        nk_einstellungen_speichern(k);
    }
    n_kopieren(a->quelle, sizeof a->quelle, quelle);
    const bool hat[NRZ_T_ANZAHL] = {x->kaffee != 0, x->dampf != 0, r->vorbr != VB_OHNE, x->von != 0};
    free(r);
    for (int i = 0; i < NRZ_T_ANZAHL; i++) {
        if (!hat[i]) continue;
        a->lage[i] = NRZ_L_OFFEN;
        a->id = id;
    }
    if (!a->id) return 200;
    if (anw_bezug(k)) {
        a->stand = NRZ_A_WARTET;
        return 200;
    }
    anw_ausfuehren(k);
    anw_abschluss(k);
    return 200;
}

static void anw_schritt(n_kern_t *k)
{
    nrz_anw_t *a = &k->rz.anw;
    if (!a->id || a->stand == NRZ_A_FERTIG) return;
    if (a->stand == NRZ_A_WARTET) {
        if (anw_bezug(k) || (a->abwarten && !anw_platine_da(k) && k->ms < a->frist_ms)) return;
        anw_ausfuehren(k);
        anw_abschluss(k);
        return;
    }
    // Shot gleich nach „Verwenden“: Vorbrühwerte warten auf sein Ende (n_regel.c), so lange läuft die Frist nicht
    if (anw_bezug(k) && anw_platine_da(k)) a->frist_ms = k->ms + ANW_FRIST_MS;
    const bool zu_spaet = k->ms > a->frist_ms;
    for (int i = NRZ_T_KAFFEE; i <= NRZ_T_DAMPF; i++) {
        if (a->lage[i] != NRZ_L_OFFEN) continue;
        const na_eintrag_t *e = na_finden(k, a->absicht[i]);
        if (e && e->zustand == NA_ERLEDIGT) anw_ok(a, i);
        else if (!e || e->zustand == NA_GESCHEITERT) anw_fehler(a, i, e && e->grund[0] ? e->grund : "Keine Bestätigung");
    }
    if (a->lage[NRZ_T_VORBRUEHEN] == NRZ_L_OFFEN) {
        const int e0 = anw_job(k, a->job[0]), e1 = anw_job(k, a->job[1]);
        if (e0 < 0 || e1 < 0) anw_fehler(a, NRZ_T_VORBRUEHEN, "Die Hauptplatine hat abgelehnt oder nicht geantwortet");
        else if (e0 && e1 && a->schritt) anw_ok(a, NRZ_T_VORBRUEHEN);
        else if (e0 && e1 && !anw_bezug(k)) {   // Zeiten sind da: jetzt der Schalter, nie während eines Bezugs
            const nrz_rezept_t *x = nrz_rezept(k, a->id);
            rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
            if (x && r && rezept_lesen(k, x, r)) anw_vorbruehen_an(k, r);
            else anw_fehler(a, NRZ_T_VORBRUEHEN, "Rezept nicht lesbar");
            free(r);
        } else if (zu_spaet) anw_fehler(a, NRZ_T_VORBRUEHEN, "Die Hauptplatine antwortet nicht");
    }
    anw_abschluss(k);
}

// Nur der ESP hat neu gestartet (Update, Absturz), die Hauptplatine läuft schon länger: kein Einschalten
#define NRZ_NETZ_EIN_MS 300000u
static bool schon_lange_an(const n_kern_t *k)
{
    return k->rg && k->rg->status_da && k->rg->status.laufzeit_ms > NRZ_NETZ_EIN_MS;
}

// Standardrezept: beim Einschalten (aus Standby oder nach Netz-Ein) wieder aktiv, wenn ein anderes gewählt war
void nrz_schritt(n_kern_t *k)
{
    nrz_t *z = &k->rz;
    if (!z->geladen || z->aus) return;
    const n_wert_t *s = &k->wert[RP_W_MASCHINE_STANDBY];
    if (s->art == NW_BOOL && strcmp(k->verbindung, "ok") == 0) {
        const bool an = !s->b, eben = an && !z->war_an && (z->gesehen || !schon_lange_an(k));
        z->war_an = an;
        z->gesehen = true;
        if (eben && z->standard && z->standard != z->aktiv && !k->bs_aktiv && nrz_rezept(k, z->standard)) {
            const uint32_t alt = z->aktiv;
            z->aktiv = z->standard;
            if (!rezepte_schreiben(k, true, NULL, 0)) {
                z->aktiv = alt;
                return;
            }
            const nrz_rezept_t *x = nrz_rezept(k, z->standard);
            rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
            if (r && rezept_lesen(k, x, r)) {
                nrz_anw_t *a = &z->anw;
                const bool hat[NRZ_T_ANZAHL] = {x->kaffee != 0, x->dampf != 0, r->vorbr != VB_OHNE, x->von != 0};
                memset(a, 0, sizeof *a);
                n_kopieren(a->quelle, sizeof a->quelle, "lokal");
                a->stand = NRZ_A_WARTET;
                a->abwarten = true;
                a->frist_ms = k->ms + ANW_WARTEN_MS;
                for (int i = 0; i < NRZ_T_ANZAHL; i++) {
                    if (!hat[i]) continue;
                    a->lage[i] = NRZ_L_OFFEN;
                    a->id = z->standard;
                }
            }
            free(r);
        }
    }
    anw_schritt(k);
}

// ------------------------------------------------------------------ API
static int post_rezept(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    if (!cJSON_IsObject(b)) return fehler(aus, 400, "Körper muss ein JSON-Objekt sein", "ungueltig");
    rz_voll_t *r = (rz_voll_t *)calloc(1, sizeof(rz_voll_t));
    if (!r) return fehler(aus, 503, "Kein Speicher", "speicher");
    n_json_t felder;
    nj_init(&felder, 128);
    int st;
    r->z.id = k->rz.naechste_id;
    if (rezept_pruefen(b, r, &felder)) {
        st = fehler_felder(aus, "Rezept ungültig", &felder);
    } else if ((st = voll_pruefen(k, r, true, aus)) == 0) {
        k->rz.naechste_id++;
        if (!rezepte_schreiben(k, true, r, 0)) {
            st = fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
        } else {
            rezept_lesen(k, nrz_rezept(k, r->z.id), r);
            rezept_json(r, aus);
            st = 201;
        }
    }
    nj_frei(&felder);
    free(r);
    return st;
}

static int put_rezept(n_kern_t *k, uint32_t id, const cJSON *b, n_json_t *aus)
{
    const nrz_rezept_t *x = nrz_rezept(k, id);
    if (!x) return fehler(aus, 404, "Rezept nicht gefunden", "nicht_gefunden");
    if (!cJSON_IsObject(b)) return fehler(aus, 400, "Körper muss ein JSON-Objekt sein", "ungueltig");
    rz_voll_t *r = (rz_voll_t *)calloc(1, sizeof(rz_voll_t));
    if (!r || !rezept_lesen(k, x, r)) {
        free(r);
        return fehler(aus, 500, "Rezept nicht lesbar", "speicher");
    }
    n_json_t felder;
    nj_init(&felder, 128);
    int st;
    if (rezept_pruefen(b, r, &felder)) {
        st = fehler_felder(aus, "Rezept ungültig", &felder);
    } else if ((st = voll_pruefen(k, r, false, aus)) == 0) {
        // Ein neues Shot-Ziel im aktiven Rezept gilt sofort und beendet einen Handgriff. Der letzte Shot behält sein Urteil
        const bool ziel = id == k->rz.aktiv && (cJSON_HasObjectItem(b, "ziel_von_s") || cJSON_HasObjectItem(b, "ziel_bis_s"));
        if (ziel) nl_letzter_festhalten(k);
        if (!rezepte_schreiben(k, false, r, 0)) {
            st = fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
        } else {
            if (ziel && k->rz.ziel_hand) {
                k->rz.ziel_hand = false;
                nk_einstellungen_speichern(k);
            }
            rezept_json(r, aus);
            st = 200;
        }
    }
    nj_frei(&felder);
    free(r);
    return st;
}

// Körper {"id": n | null} von PUT rezepte/aktiv und rezepte/standard. 0 = in Ordnung, sonst die Fehlerantwort
static int id_lesen(n_kern_t *k, const cJSON *b, const char *text, uint32_t *id, n_json_t *aus)
{
    if (!cJSON_IsObject(b)) return fehler(aus, 400, "Körper muss ein JSON-Objekt sein", "ungueltig");
    n_json_t felder;
    nj_init(&felder, 64);
    nj_obj(&felder);
    int n = 0;
    bool hat = false;
    const cJSON *x;
    *id = 0;
    cJSON_ArrayForEach(x, b)
    {
        const char *f = NULL;
        if (strcmp(x->string, "id") == 0) {
            hat = true;
            double v;
            if (cJSON_IsNull(x)) *id = 0;
            else if (!ganz(x, &v)) f = "ganze Zahl erwartet";
            else if (v < 1 || v > 4294967295.0 || !nrz_rezept(k, (uint32_t)v)) f = "Rezept gibt es nicht";
            else *id = (uint32_t)v;
        } else {
            f = "unbekanntes Feld";
        }
        if (f) {
            nj_ks(&felder, x->string, f);
            n++;
        }
    }
    if (!hat && !feld_hat(&felder, "id")) {
        nj_ks(&felder, "id", "Pflichtfeld");
        n++;
    }
    nj_obj_ende(&felder);
    int st = n ? fehler_felder(aus, text, &felder) : 0;
    nj_frei(&felder);
    return st;
}

static int put_aktiv(n_kern_t *k, const cJSON *b, const char *quelle, n_json_t *aus)
{
    uint32_t id;
    int st = id_lesen(k, b, "Aktives Rezept ungültig", &id, aus);
    if (st) return st;
    if (id) {
        st = nrz_anwenden(k, id, quelle);
        if (st != 200) return fehler(aus, st, "Speicher-Fehler beim Schreiben", "speicher");
    } else {
        const uint32_t alt = k->rz.aktiv;
        k->rz.aktiv = 0;
        if (!rezepte_schreiben(k, true, NULL, 0)) {
            k->rz.aktiv = alt;
            return fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
        }
        memset(&k->rz.anw, 0, sizeof k->rz.anw);
    }
    nj_leeren(aus);
    nj_obj(aus);
    zahl_oder_null(aus, "aktiv", id);
    if (k->rz.anw.id) anwenden_json(&k->rz, true, aus);   // ohne Stellwerte im Rezept: nur „aktiv“
    nj_obj_ende(aus);
    return 200;
}

static bool standard_schreiben(n_kern_t *k, uint32_t id)
{
    const uint32_t alt = k->rz.standard;
    k->rz.standard = id;
    if (rezepte_schreiben(k, true, NULL, 0)) return true;
    k->rz.standard = alt;
    return false;
}

static int put_standard(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    uint32_t id;
    int st = id_lesen(k, b, "Standardrezept ungültig", &id, aus);
    if (st) return st;
    if (!standard_schreiben(k, id)) return fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
    nj_obj(aus);
    zahl_oder_null(aus, "standard", id);
    nj_obj_ende(aus);
    return 200;
}

static int rezept_loeschen(n_kern_t *k, uint32_t id, n_json_t *aus)
{
    if (!nrz_rezept(k, id)) return fehler(aus, 404, "Rezept nicht gefunden", "nicht_gefunden");
    bool meta = k->rz.aktiv == id || k->rz.standard == id;
    if (k->rz.aktiv == id) k->rz.aktiv = 0;
    if (k->rz.standard == id) k->rz.standard = 0;
    if (k->rz.anw.id == id) memset(&k->rz.anw, 0, sizeof k->rz.anw);
    if (!rezepte_schreiben(k, meta, NULL, id)) return fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
    nj_obj(aus);
    nj_kb(aus, "ok", true);
    nj_obj_ende(aus);
    return 200;
}

static bool eintrag_suchen(n_kern_t *k, uint32_t nr, rz_eintrag_t *e, lb_idx_t *idx)
{
    int n = 0;
    bool gelesen;
    lb_idx_t *x = lb_index(k, &n, false, &gelesen), *t = NULL;
    for (int i = 0; i < n && !t; i++)
        if (x[i].nr == nr) t = &x[i];
    bool ok = t && eintrag_lesen(k, t, e);
    if (ok && idx) *idx = *t;
    free(x);
    return ok;
}

static bool eintrag_finden(n_kern_t *k, uint32_t nr, rz_eintrag_t *e) { return eintrag_suchen(k, nr, e, NULL); }

static int get_kurve(n_kern_t *k, uint32_t nr, n_json_t *aus)
{
    rz_eintrag_t *e = (rz_eintrag_t *)malloc(sizeof *e);
    nrz_wiegung_t *g = (nrz_wiegung_t *)malloc(sizeof *g);
    lb_idx_t x;
    int st = 200;
    if (!e || !g) st = fehler(aus, 503, "Kein Speicher", "speicher");
    else if (!eintrag_suchen(k, nr, e, &x)) st = fehler(aus, 404, "Eintrag nicht gefunden", "nicht_gefunden");
    else if (!wiegung_lesen(k, x.k_off, 4u * x.k_n, kurve_aus, g)) st = fehler(aus, 404, "Keine Gewichtskurve zu diesem Bezug", "keine_kurve");
    else {
        nj_obj(aus);
        nj_ki(aus, "nr", nr);
        nj_kz(aus, "abstand_s", g->kurve_ms / 1000.0);
        nj_key(aus, "gewicht_g");   // ab dem Hebel, null = kein Wert
        nj_arr(aus);
        for (int i = 0; i < g->kurve_n; i++)
            if (g->kurve[i] == INT16_MIN) nj_null(aus);
            else nj_rund(aus, g->kurve[i] / 10.0, 1);
        nj_arr_ende(aus);
        nj_obj_ende(aus);
    }
    free(e);
    free(g);
    return st;
}

static int put_eintrag(n_kern_t *k, uint32_t nr, const cJSON *b, n_json_t *aus)
{
    rz_eintrag_t *e = (rz_eintrag_t *)malloc(sizeof(rz_eintrag_t));
    if (!e) return fehler(aus, 503, "Kein Speicher", "speicher");
    if (!eintrag_finden(k, nr, e)) {
        free(e);
        return fehler(aus, 404, "Eintrag nicht gefunden", "nicht_gefunden");
    }
    if (!cJSON_IsObject(b)) {
        free(e);
        return fehler(aus, 400, "Körper muss ein JSON-Objekt sein", "ungueltig");
    }
    n_json_t felder;
    nj_init(&felder, 128);
    nj_obj(&felder);
    int n = 0;
    const cJSON *x;
    cJSON_ArrayForEach(x, b)
    {
        const char *f = NULL, *name = x->string;
        uint32_t v = 0;
        if (strcmp(name, "rezept_id") == 0) {
            double d;
            if (cJSON_IsNull(x)) e->rezept = 0;
            else if (!ganz(x, &d)) f = "ganze Zahl erwartet";
            else if (d < 1 || d > 4294967295.0 || !nrz_rezept(k, (uint32_t)d)) f = "Rezept gibt es nicht";
            else e->rezept = (uint32_t)d;
        } else if (strcmp(name, "dosis_g") == 0) {
            f = dosis_pruefen(x, &e->dosis);
        } else if (strcmp(name, "ausbeute_g") == 0) {
            f = dosis_pruefen(x, &e->ausbeute);
        } else if (strcmp(name, "mahlgrad") == 0) {
            f = text_pruefen(x, 16, e->mahlgrad, sizeof e->mahlgrad);
        } else if (strcmp(name, "notiz") == 0) {
            f = text_pruefen(x, 120, e->notiz, sizeof e->notiz);
        } else if (strcmp(name, "bewertung") == 0) {
            f = ganz_pruefen(x, 1, 5, "1 bis 5", &v);
            if (!f) e->bewertung = (uint8_t)v;
        } else if (strcmp(name, "nr") == 0 || strcmp(name, "start_ms") == 0 || strcmp(name, "dauer_s") == 0 ||
                   strcmp(name, "kaffee_soll") == 0) {
            f = "nicht änderbar";
        } else {
            f = "unbekanntes Feld";
        }
        if (f) {
            nj_ks(&felder, name, f);
            n++;
        }
    }
    nj_obj_ende(&felder);
    int st;
    if (n) st = fehler_felder(aus, "Eintrag ungültig", &felder);
    else if (!logbuch_schreiben(k, nr, e)) st = fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
    else {
        lb_idx_t idx;
        const bool da = eintrag_suchen(k, nr, e, &idx);
        eintrag_json(k, e, da ? &idx : NULL, aus);
        st = 200;
    }
    nj_frei(&felder);
    free(e);
    return st;
}

static int post_bestes(n_kern_t *k, uint32_t nr, n_json_t *aus)
{
    rz_eintrag_t *e = (rz_eintrag_t *)malloc(sizeof(rz_eintrag_t));
    rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
    int st;
    const nrz_rezept_t *x = NULL;
    if (!e || !r) st = fehler(aus, 503, "Kein Speicher", "speicher");
    else if (!eintrag_finden(k, nr, e)) st = fehler(aus, 404, "Eintrag nicht gefunden", "nicht_gefunden");
    else if (!(x = nrz_rezept(k, e->rezept))) st = fehler(aus, 409, "Eintrag gehört zu keinem Rezept", "kein_rezept");
    else if (!rezept_lesen(k, x, r)) st = fehler(aus, 500, "Rezept nicht lesbar", "speicher");
    else {
        // Nur gesetzte Felder des Eintrags; das Zielfenster bleibt (aus einer Dauer kein Fenster)
        r->z.bestes = nr;
        if (e->dosis) r->z.dosis = e->dosis;
        if (e->ausbeute) r->z.ausbeute = e->ausbeute;
        if (e->mahlgrad[0]) n_kopieren(r->t[RT_MAHLGRAD], sizeof r->t[RT_MAHLGRAD], e->mahlgrad);
        const rp_absicht_def_t *sk = &rp_absichten[RP_A_SOLL_KAFFEE];
        if (e->soll != KEIN_SOLL && e->soll >= sk->min && e->soll <= sk->max) r->z.kaffee = e->soll;
        if ((st = voll_pruefen(k, r, false, aus)) == 0) {
            if (!rezepte_schreiben(k, false, r, 0)) st = fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
            else {
                rezept_json(r, aus);
                st = 200;
            }
        }
    }
    free(e);
    free(r);
    return st;
}

// ------------------------------------------------------------------ „Als Rezept speichern“
nrz_vorbr_t nrz_vorbr_jetzt(const n_kern_t *k)
{
    nrz_vorbr_t v = {0};
    const nrg_einst_t *e = k->rg ? n_regel_einst(k->rg, RR_E_VORBRUEHEN_AN) : NULL;
    const nrg_einst_t *ms = k->rg ? n_regel_einst(k->rg, RR_E_VORBRUEHEN_MS) : NULL;
    const nrg_einst_t *p = k->rg ? n_regel_einst(k->rg, RR_E_VORBRUEHEN_PAUSE) : NULL;
    if (!e || !ms || !p || e->min == e->max) return v;
    v.da = true;
    v.an = e->wert != 0;
    v.ms = (uint16_t)ms->wert;
    v.pause_ms = (uint16_t)p->wert;
    return v;
}

void nrz_vorbr_merken(n_kern_t *k, uint32_t nr, nrz_vorbr_t v)
{
    v.nr = nr;
    k->rz.vorbr[k->rz.vorbr_kopf] = v;
    k->rz.vorbr_kopf = (uint8_t)((k->rz.vorbr_kopf + 1) % NRZ_VORBR_N);
}

// Beim Bezugsstart gemerkt; nach einem Neustart das, was gerade gilt
static nrz_vorbr_t vorbr_von(const n_kern_t *k, uint32_t nr)
{
    for (int i = 0; i < NRZ_VORBR_N; i++)
        if (k->rz.vorbr[i].nr == nr && k->rz.vorbr[i].da) return k->rz.vorbr[i];
    return nrz_vorbr_jetzt(k);
}

static void eintrag_vorbr_json(const n_kern_t *k, uint32_t nr, n_json_t *j)
{
    for (int i = 0; i < NRZ_VORBR_N; i++) {
        const nrz_vorbr_t *v = &k->rz.vorbr[i];
        if (v->nr != nr || !v->da) continue;
        nj_kb(j, "vorbruehen_an", v->an);
        nj_ki(j, "vorbruehen_ms", v->ms);
        nj_ki(j, "vorbruehen_pause_ms", v->pause_ms);
        return;
    }
}


int nrz_aus_eintrag(n_kern_t *k, uint32_t nr, uint32_t *id)
{
    *id = 0;
    if (!bereit(k)) return 503;
    nrz_t *z = &k->rz;
    for (int i = 0; i < z->n_r; i++)
        if (z->r[i].bestes == nr) {
            *id = z->r[i].id;
            return 200;
        }
    rz_eintrag_t *e = (rz_eintrag_t *)malloc(sizeof(rz_eintrag_t));
    rz_voll_t *r = (rz_voll_t *)calloc(1, sizeof(rz_voll_t));
    int st = 503;
    if (!e || !r) goto ende;
    st = 404;
    if (!eintrag_finden(k, nr, e)) goto ende;
    st = 409;
    if (z->n_r >= NRZ_REZEPTE_MAX) goto ende;
    const nrz_rezept_t *akt = nrz_aktiv(k);
    r->z.id = z->naechste_id;
    r->z.bestes = nr;
    if (e->uhr) {
        struct tm tm;
        nz_lokal(e->start_ms, &tm);
        snprintf(r->t[RT_KURZ], sizeof r->t[RT_KURZ], "Shot %02u.%02u %02u:%02u", (unsigned)tm.tm_mday % 100u,
                 (unsigned)(tm.tm_mon + 1) % 100u, (unsigned)tm.tm_hour % 100u, (unsigned)tm.tm_min % 100u);
    } else {
        snprintf(r->t[RT_KURZ], sizeof r->t[RT_KURZ], "Shot %u", (unsigned)nr);
    }
    const rp_absicht_def_t *sk = &rp_absichten[RP_A_SOLL_KAFFEE];
    if (e->soll != KEIN_SOLL && e->soll >= sk->min && e->soll <= sk->max) r->z.kaffee = e->soll;
    // Fenster des aktiven Rezepts, wenn die Dauer hineinpasst, sonst Dauer ± 2 s
    const long d = nl_sekunden(e->dauer_s);
    if (akt && akt->von && d >= akt->von && d <= akt->bis) {
        r->z.von = akt->von;
        r->z.bis = akt->bis;
    } else {
        long von = d - 2, bis = d + 2;
        von = von < ZIEL_LO ? ZIEL_LO : von > ZIEL_HI - 1 ? ZIEL_HI - 1 : von;
        bis = bis > ZIEL_HI ? ZIEL_HI : bis <= von ? von + 1 : bis;
        r->z.von = (uint16_t)von;
        r->z.bis = (uint16_t)bis;
    }
    r->z.sieb = akt ? akt->sieb : 0;
    r->z.dosis = e->dosis ? e->dosis : akt ? akt->dosis : 0;
    r->z.ausbeute = e->ausbeute ? e->ausbeute : akt ? akt->ausbeute : 0;
    n_kopieren(r->t[RT_MAHLGRAD], sizeof r->t[RT_MAHLGRAD], e->mahlgrad);
    const nrz_vorbr_t v = vorbr_von(k, nr);
    if (v.da) {
        r->vorbr = v.an && v.ms ? VB_AN : VB_AUS;
        if (r->vorbr == VB_AN) {
            r->vorbr_ms = v.ms;
            r->vorbr_pause_ms = v.pause_ms;
        }
    }
    if ((st = platz_da(k, r)) != 0) goto ende;
    z->naechste_id++;
    st = 500;
    if (!rezepte_schreiben(k, true, r, 0)) goto ende;
    *id = r->z.id;
    st = 201;
ende:
    free(e);
    free(r);
    return st;
}

static int post_aus_eintrag(n_kern_t *k, uint32_t nr, n_json_t *aus)
{
    uint32_t id;
    const int st = nrz_aus_eintrag(k, nr, &id);
    if (st == 404) return fehler(aus, 404, "Eintrag nicht gefunden", "nicht_gefunden");
    if (st == 409) {
        char t[48];
        snprintf(t, sizeof t, "Höchstens %d Rezepte", NRZ_REZEPTE_MAX);
        return fehler(aus, 409, k->rz.n_r >= NRZ_REZEPTE_MAX ? t : "Speicher für Rezepte voll", "voll");
    }
    if (st != 200 && st != 201) return fehler(aus, st, "Speicher-Fehler beim Schreiben", "speicher");
    rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
    if (!r || !rezept_lesen(k, nrz_rezept(k, id), r)) {
        free(r);
        return fehler(aus, 500, "Rezept nicht lesbar", "speicher");
    }
    rezept_json(r, aus);
    free(r);
    return st;
}

static int get_logbuch(n_kern_t *k, const char *query, n_json_t *aus)
{
    char t[24];
    uint32_t filter = 0;
    if (nk_q_holen(query, "rezept", t, sizeof t) && !zahl_pfad(t, &filter))
        return fehler(aus, 400, "rezept muss eine ganze Zahl ab 1 sein", "ungueltig");
    int anzahl = nk_q_zahl(query, "anzahl", 50, 1, NRZ_EINTRAEGE_MAX);
    int n = 0;
    bool gelesen;
    lb_idx_t *x = lb_index(k, &n, false, &gelesen);
    rz_eintrag_t *e = (rz_eintrag_t *)malloc(sizeof(rz_eintrag_t));
    if (!gelesen || !e) {
        free(x);
        free(e);
        return fehler(aus, 503, "Kein Speicher", "speicher");
    }
    nj_obj(aus);
    nj_key(aus, "eintraege");
    nj_arr(aus);
    for (int i = n - 1, m = 0; e && i >= 0 && m < anzahl; i--) {
        if (filter && x[i].rezept != filter) continue;
        if (!eintrag_lesen(k, &x[i], e)) continue;
        eintrag_json(k, e, &x[i], aus);
        m++;
    }
    nj_arr_ende(aus);
    nj_obj_ende(aus);
    free(e);
    free(x);
    return 200;
}

int nrz_api(n_kern_t *k, const char *pfad, bool get, bool post, bool put, const char *query, const cJSON *b,
            const char *quelle, n_json_t *aus)
{
    bool rz = strcmp(pfad, "rezepte") == 0 || strncmp(pfad, "rezepte/", 8) == 0;
    bool lb = strcmp(pfad, "logbuch") == 0 || strncmp(pfad, "logbuch/", 8) == 0;
    if (!rz && !lb) return -1;
    if (!bereit(k)) return fehler(aus, 503, "Speicher für Rezepte fehlt", "speicher");
    char teil[48] = "", rest[24] = "";
    uint32_t id = 0;
    const char *s = pfad + 7;       // nach "rezepte" bzw. "logbuch"
    if (*s == '/') {
        const char *t = strchr(s + 1, '/');
        size_t n = t ? (size_t)(t - s - 1) : strlen(s + 1);
        if (n >= sizeof teil || (t && strlen(t + 1) >= sizeof rest)) return fehler(aus, 404, "unbekannter Pfad", "pfad");
        memcpy(teil, s + 1, n);
        teil[n] = 0;
        if (t) n_kopieren(rest, sizeof rest, t + 1);
        if (t && !rest[0]) return fehler(aus, 404, "unbekannter Pfad", "pfad");
    }
    bool hat_id = teil[0] && zahl_pfad(teil, &id);
    if (rz) {
        if (!*s && get) {
            rezepte_liste_json(k, aus);
            return 200;
        }
        if (!*s && post) return post_rezept(k, b, aus);
        if (strcmp(teil, "aktiv") == 0 && !rest[0] && put) return put_aktiv(k, b, quelle, aus);
        if (strcmp(teil, "standard") == 0 && !rest[0] && put) return put_standard(k, b, aus);
        if (hat_id && !rest[0] && put) return put_rezept(k, id, b, aus);
        if (hat_id && strcmp(rest, "loeschen") == 0 && post) return rezept_loeschen(k, id, aus);
    } else {
        if (!*s && get) return get_logbuch(k, query, aus);
        if (hat_id && !rest[0] && put) return put_eintrag(k, id, b, aus);
        if (hat_id && strcmp(rest, "kurve") == 0 && get) return get_kurve(k, id, aus);
        if (hat_id && strcmp(rest, "bestes") == 0 && post) return post_bestes(k, id, aus);
        if (hat_id && strcmp(rest, "rezept") == 0 && post) return post_aus_eintrag(k, id, aus);
    }
    return fehler(aus, 404, "unbekannter Pfad", "pfad");
}

// ------------------------------------------------------------------ Bezüge
void nrz_bezug_fertig(n_kern_t *k, const nl_bezug_t *b, uint32_t rezept, double kaffee_soll)
{
    if (!bereit(k)) return;
    rz_eintrag_t *e = (rz_eintrag_t *)calloc(1, sizeof(rz_eintrag_t));
    if (!e) return;
    e->nr = (uint32_t)b->nr;
    e->rezept = rezept;
    e->start_ms = b->start_ms;
    e->uhr = b->start_ms >= NSP_UHR_AB_MS;   // Uhr nicht gestellt: Uhrzeit unbekannt
    e->dauer_s = b->dauer_s;
    double s = isnan(kaffee_soll) ? -1 : floor(kaffee_soll + 0.5);
    e->soll = s >= 0 && s < KEIN_SOLL ? (uint8_t)s : KEIN_SOLL;
    if (logbuch_schreiben(k, e->nr, e)) nwk_eintrag(k, e->nr);   // Gewicht und Kurve folgen, wenn es ausgetropft hat
    k->rz.neu_nr = e->nr;
    k->rz.neu_ms = k->ms;
    free(e);
    k->l.bew_neu = true;
}

bool nrz_wiegung(n_kern_t *k, const nrz_wiegung_t *w) { return bereit(k) && w->nr && logbuch_aendern(k, w->nr, NULL, w); }

void nrz_bezug_umgedeutet(n_kern_t *k, int32_t nr)
{
    if (!bereit(k) || nr <= 0) return;
    rz_eintrag_t *e = (rz_eintrag_t *)malloc(sizeof(rz_eintrag_t));
    if (e && eintrag_finden(k, (uint32_t)nr, e) && !e->dosis && !e->ausbeute && !e->mahlgrad[0] && !e->notiz[0] &&
        !e->bewertung && !ist_bestes(&k->rz, (uint32_t)nr))
        logbuch_schreiben(k, (uint32_t)nr, NULL);
    free(e);
}

// Bewertung der Bezüge im RAM (Zielfenster des Rezepts ihres Eintrags, sonst die Regel) und Kaffee heute in g:
// je Eintrag von heute seine Dosis, sonst die seines Rezepts, sonst die Regel; Bezüge von heute ohne Eintrag mit der
// Regel. Fehlt eine Dosis, ist die Summe nicht bekannt (NAN). Ohne Einträge von heute: Anzahl × Regel. heute: nz_datum.
void nrz_bewerten(n_kern_t *k, const char *heute)
{
    nl_t *l = &k->l;
    int n = 0;
    bool gelesen = false;
    lb_idx_t *x = bereit(k) ? lb_index(k, &n, false, &gelesen) : NULL;
    l->letzter_da = false;
    l->letzter_rezept = 0;
    for (int i = 0; i < l->b_n; i++) {
        nl_bezug_t *b = (nl_bezug_t *)nl_bezug_nr(l, i);
        int j = 0;
        while (j < n && x[j].nr != (uint32_t)b->nr) j++;
        const uint32_t rezept = j < n ? x[j].rezept : 0;
        if (!(b->klasse == NLK_BEZUG && l->letzter_fest && !l->letzter_da))   // der letzte Shot bleibt, wie er bewertet wurde
            b->bewertung = b->klasse == NLK_BEZUG ? nl_bewertung(k, rezept, b->dauer_s) : NLB_KEINE;
        b->bewertung = nl_bewertung_hand(b->bewertung, (j < n && x[j].vorzeitig) || (b->nr == l->nr && nwk_vorzeitig(k)));
        if (b->klasse == NLK_BEZUG && !l->letzter_da) {   // i = 0 ist der neueste
            l->letzter_da = true;
            l->letzter_rezept = rezept;
        }
    }
    double dosis = nk_regel_zahl(k, "shot.dosis_doppelt_g", NAN);
    const nl_tag_t *t = nl_tag_suchen(l, heute);
    int bezuege = t ? t->bezuege : 0, m = 0;
    double summe = 0;
    bool ok = true;
    for (int j = 0; j < n; j++) {
        char d[16];
        nz_datum(x[j].start_ms, d, sizeof d);
        if (strcmp(d, heute) != 0) continue;
        m++;
        const nrz_rezept_t *r = nrz_rezept(k, x[j].rezept);
        double g = x[j].dosis ? x[j].dosis / 10.0 : r && r->dosis ? r->dosis / 10.0 : dosis;
        if (isnan(g)) ok = false;
        else summe += g;
    }
    if (m == 0) {
        l->g_heute = isnan(dosis) ? NAN : bezuege * dosis;   // ohne Einträge von heute wie bisher: nur die Regel
    } else {
        if (bezuege > m) {
            if (isnan(dosis)) ok = false;
            else summe += (bezuege - m) * dosis;
        }
        l->g_heute = ok ? summe : NAN;
    }
    free(x);
}

// ------------------------------------------------------------------ „Shots“ am großen Display (n_shots.c)
static void zeit_in_zeile(int64_t ms, uint8_t *tag, uint8_t *monat, uint8_t *stunde, uint8_t *minute)
{
    struct tm tm;
    nz_lokal(ms, &tm);
    *tag = (uint8_t)tm.tm_mday;
    *monat = (uint8_t)(tm.tm_mon + 1);
    *stunde = (uint8_t)tm.tm_hour;
    *minute = (uint8_t)tm.tm_min;
}

uint32_t nrz_shots_stand(const n_kern_t *k)     // jede Änderung hängt etwas an den Speicher an
{
    const nrz_t *z = &k->rz;
    return (z->a[0].gen * 31u + z->a[0].pos) * 131u + (z->a[1].gen * 31u + z->a[1].pos) * 7u + z->aktiv * 97u + z->standard;
}

// Was die Waage zu einem Eintrag gemessen hat, in 0,1 g; 0 = nicht gewogen bzw. unbekannt
static void gewogen(n_kern_t *k, const lb_idx_t *x, uint16_t *dg, uint16_t *dosis, uint8_t *hinweis)
{
    nrz_wiegung_t *g = x->w_off ? (nrz_wiegung_t *)malloc(sizeof *g) : NULL;
    *dg = *dosis = 0, *hinweis = 0;
    if (g && wiegung_lesen(k, x->w_off, 4u * x->w_n, wiegung_aus, g) && g->end_cg > 0) {
        *dg = (uint16_t)(g->end_cg < 600000 ? (g->end_cg + 5) / 10 : 60000);
        *dosis = g->dosis_dg;
        *hinweis = g->hinweis;
    }
    free(g);
}

int nrz_shots_liste(n_kern_t *k, bool verlauf, int ab, nsh_zeile_t out[NSH_ZEILEN])
{
    if (!bereit(k) || ab < 0) return 0;
    nrz_t *z = &k->rz;
    if (!verlauf) {
        rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
        const int vor = nrz_aktiv(k) ? 0 : 1;       // oben „Ohne Rezept“, solange keins aktiv ist
        for (int i = 0; r && i < NSH_ZEILEN && ab + i < z->n_r + vor; i++) {
            if (ab + i < vor) {
                out[i].id = NSH_OHNE_REZEPT;
                out[i].aktiv = true;
                continue;
            }
            const nrz_rezept_t *x = &z->r[ab + i - vor];
            out[i].id = x->id;
            out[i].aktiv = x->id == z->aktiv;
            out[i].standard = x->id == z->standard;
            if (rezept_lesen(k, x, r)) n_kopieren(out[i].name, sizeof out[i].name, r->t[RT_KURZ]);
        }
        const bool ohne = !r && z->n_r;
        free(r);
        return ohne ? -1 : z->n_r + vor;         // −1: nicht gelesen ist nicht „leer“
    }
    int n = 0;
    bool gelesen;
    lb_idx_t *x = lb_index(k, &n, false, &gelesen);
    rz_eintrag_t *e = (rz_eintrag_t *)malloc(sizeof(rz_eintrag_t));
    if (!gelesen || !e) {
        free(e);
        free(x);
        return -1;
    }
    const int zeigen = n < NRZ_SHOTS_ANZEIGE ? n : NRZ_SHOTS_ANZEIGE;
    for (int i = 0; i < NSH_ZEILEN && ab + i < zeigen; i++) {
        const lb_idx_t *q = &x[n - 1 - ab - i];       // neuester zuerst
        out[i].id = q->nr;
        if (!eintrag_lesen(k, q, e)) continue;
        out[i].uhr = e->uhr;
        if (e->uhr) zeit_in_zeile(e->start_ms, &out[i].tag, &out[i].monat, &out[i].stunde, &out[i].minute);
        out[i].dauer_s = (uint16_t)nl_sekunden(e->dauer_s);
        out[i].sterne = e->bewertung;
        uint16_t dosis;
        uint8_t hinweis;
        gewogen(k, q, &out[i].dg, &dosis, &hinweis);
    }
    free(e);
    free(x);
    return zeigen;
}

bool nrz_shots_rezept(n_kern_t *k, uint32_t id, nsh_rezept_t *aus)
{
    if (!bereit(k)) return false;
    const nrz_rezept_t *x = nrz_rezept(k, id);
    rz_voll_t *r = x ? (rz_voll_t *)malloc(sizeof(rz_voll_t)) : NULL;
    const bool ok = r && rezept_lesen(k, x, r);
    if (ok) {
        n_kopieren(aus->name, sizeof aus->name, r->t[RT_KURZ]);
        aus->kaffee = x->kaffee;
        aus->vorbr = r->vorbr;                   // VB_OHNE, VB_AUS, VB_AN wie nsh_rezept_t
        aus->vorbr_ms = r->vorbr_ms;
        aus->pause_ms = r->vorbr_pause_ms;
        aus->von = (uint8_t)x->von;
        aus->bis = (uint8_t)x->bis;
        aus->dosis = x->dosis;
        aus->ausbeute = x->ausbeute;
        aus->id = id;
        aus->ende_art = nwk_ende_art(k, x);
        aus->aktiv = id == k->rz.aktiv;
        aus->standard = id == k->rz.standard;
    }
    free(r);
    return ok;
}

int nrz_freie_nummer(n_kern_t *k, const char *wort)
{
    if (!bereit(k)) return 0;
    rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
    if (!r) return 0;
    const size_t n = strlen(wort);
    uint64_t belegt = 0;                                // Bit N; bei höchstens 32 Rezepten ist immer eins bis 33 frei
    for (int i = 0; i < k->rz.n_r; i++) {
        uint32_t v;
        if (!rezept_lesen(k, &k->rz.r[i], r)) continue;
        const char *t = r->t[RT_KURZ];
        if (!strncmp(t, wort, n) && t[n] == ' ' && zahl_pfad(t + n + 1, &v) && v < 64) belegt |= 1ull << v;
    }
    free(r);
    int nr = 1;
    while (belegt >> nr & 1u) nr++;
    return nr;
}

bool nrz_shots_shot(n_kern_t *k, uint32_t nr, nsh_shot_t *aus)
{
    if (!bereit(k)) return false;
    rz_eintrag_t *e = (rz_eintrag_t *)malloc(sizeof(rz_eintrag_t));
    lb_idx_t x;
    const bool ok = e && eintrag_suchen(k, nr, e, &x);
    if (ok) {
        gewogen(k, &x, &aus->dg, &aus->dosis_dg, &aus->hinweis);
        if (e->dosis) aus->dosis_dg = e->dosis;       // von Hand Eingetragenes geht vor
        aus->uhr = e->uhr;
        if (e->uhr) zeit_in_zeile(e->start_ms, &aus->tag, &aus->monat, &aus->stunde, &aus->minute);
        aus->dauer_s = (uint16_t)nl_sekunden(e->dauer_s);
        aus->kaffee = e->soll == KEIN_SOLL ? 0 : e->soll;
        aus->sterne = e->bewertung;
        for (int i = 0; i < k->rz.n_r; i++) {
            if (k->rz.r[i].bestes != nr) continue;
            rz_voll_t *r = (rz_voll_t *)malloc(sizeof(rz_voll_t));
            if (r && rezept_lesen(k, &k->rz.r[i], r)) n_kopieren(aus->gespeichert, sizeof aus->gespeichert, r->t[RT_KURZ]);
            free(r);
            break;
        }
    }
    free(e);
    return ok;
}

// PUT logbuch/{nr} mit einem JSON-Text, wie ihn die App schickt
static bool setzen(n_kern_t *k, uint32_t nr, const char *json)
{
    if (!bereit(k)) return false;
    cJSON *b = cJSON_Parse(json);
    n_json_t aus;
    nj_init(&aus, 256);
    const int st = !b ? 500 : put_eintrag(k, nr, b, &aus);
    nj_frei(&aus);
    cJSON_Delete(b);
    return st == 200;
}

bool nrz_shots_standard(n_kern_t *k, uint32_t id)
{
    if (!bereit(k) || !nrz_rezept(k, id)) return false;
    return standard_schreiben(k, id);
}

bool nrz_shots_bewerten(n_kern_t *k, uint32_t nr, int sterne)
{
    char t[32];
    snprintf(t, sizeof t, "{\"bewertung\":%d}", sterne);
    return setzen(k, nr, t);
}
