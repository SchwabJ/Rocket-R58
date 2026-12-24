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
// Grenzen: belegte Bytes (lebende Sätze) höchstens Bank minus Kopf; dazu NRZ_REZEPTE_MAX und NRZ_EINTRAEGE_MAX.
// Ist das Logbuch voll, fällt der älteste Eintrag ohne Bewertung, dann der älteste bewertete; ein Eintrag, der
// „bestes“ eines Rezepts ist, fällt nie. Speichern wird dafür nie abgelehnt.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"

#define BANK_KOPF 16u
#define BANK_KENNUNG 0x315A524Eu   // "NRZ1"
#define SATZ_KENNUNG 0x5A52u
#define SATZ_KOPF 12u
#define VER 1u
enum { T_META = 1, T_REZEPT = 2, T_REZEPT_WEG = 3, T_EINTRAG = 4, T_EINTRAG_WEG = 5 };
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
#define NUTZ_MAX (R_FEST + 2u * R_TEXTE + 4u * (16u + 40u + 40u + 10u + 24u + 16u + 120u))
#define META_GROESSE (SATZ_KOPF + 8u)
#define WEG_GROESSE (SATZ_KOPF + 4u)
#define E_MIN_GROESSE (SATZ_KOPF + ((E_FEST + 4u + 3u) & ~3u))
#define KEIN_SOLL 0xFFu
#define DOSIS_MAX 65535u            // 6553,5 g (Speicherformat: 0,1 g in 16 Bit)

typedef struct {                    // Rezept ganz (nur vorübergehend)
    nrz_rezept_t z;
    char t[R_TEXTE][TEXT_BYTES(120)];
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

typedef struct {                    // Logbuch-Index (vorübergehend, beim Lesen gebaut; 24 Byte)
    int64_t start_ms;               // roh, auch bei ungestellter Uhr (für den Tag der Gramm-Summe)
    uint32_t nr, rezept;
    uint16_t off, groesse, dosis;
    uint8_t bewertet, weg;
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
    return q.ok && q.pos == len && r->z.id > 0;
}

static uint32_t meta_satz(const nrz_t *z, uint8_t *p)
{
    uint8_t n[8];
    wb_t w = {n, 0};
    wb_u32(&w, z->naechste_id);
    wb_u32(&w, z->aktiv);
    return satz_fassen(T_META, n, 8, p);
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
        }
    } else if (typ == T_REZEPT && rezept_aus(p, len, r)) {
        int i = rezept_platz(z, r->z.id);
        if (i < 0 && z->n_r < NRZ_REZEPTE_MAX) i = z->n_r++;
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
    quelle_t *q = (quelle_t *)malloc(sizeof(quelle_t) * (NRZ_REZEPTE_MAX + 1u));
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
    } else if (typ == T_EINTRAG_WEG) {
        rb_t q = {p, len, 0, true};
        nr = rb_u32(&q);
        if (!q.ok) return;
    } else {
        return;
    }
    int i = 0;
    while (i < c->n && c->x[i].nr != nr) i++;
    if (typ == T_EINTRAG_WEG) {
        if (i < c->n) c->x[i].weg = 1;
        return;
    }
    if (i == c->n) {
        if (c->n == c->max) {       // kann nicht sein (je Eintrag mindestens E_MIN_GROESSE Byte)
            c->voll = true;
            return;
        }
        c->n++;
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

// Logbuch ändern: e = neuer Stand des Eintrags nr (NULL: Eintrag nr fällt weg). Verdrängt bei Bedarf.
static bool logbuch_schreiben(n_kern_t *k, uint32_t nr, const rz_eintrag_t *e)
{
    nrz_t *z = &k->rz;
    int n = 0;
    bool gelesen;
    lb_idx_t *x = lb_index(k, &n, false, &gelesen);
    uint8_t *nutz = (uint8_t *)malloc(NUTZ_MAX);
    uint8_t *satz = (uint8_t *)malloc(NUTZ_MAX + SATZ_KOPF + 4u);
    bool ok = nutz && satz && gelesen;
    uint32_t satz_n = 0;
    if (ok && e) satz_n = satz_fassen(T_EINTRAG, nutz, eintrag_nutz(e, nutz), satz);
    // Neuer Bestand: ohne nr, mit dem neuen Satz; dann verdrängen, bis Anzahl und Bytes passen
    int anzahl = 0;
    uint32_t bytes = 0;
    for (int i = 0; ok && i < n; i++) {
        x[i].weg = x[i].nr == nr;
        if (!x[i].weg) {
            anzahl++;
            bytes += x[i].groesse;
        }
    }
    if (e) {
        anzahl++;
        bytes += satz_n;
    }
    int n_weg = 0;
    while (ok && (anzahl > NRZ_EINTRAEGE_MAX || bytes > nutzbar(k, A_LOGBUCH))) {
        int opfer = -1;
        for (int runde = 0; runde < 2 && opfer < 0; runde++)
            for (int i = 0; i < n && opfer < 0; i++)
                if (!x[i].weg && x[i].bewertet == runde && !ist_bestes(z, x[i].nr)) opfer = i;
        if (opfer < 0) break;
        x[opfer].weg = 2;           // 2 = verdrängt
        anzahl--;
        bytes -= x[opfer].groesse;
        n_weg++;
    }
    if (ok) {
        // Anhängen: Löschsätze der verdrängten, dann der Eintrag (oder sein Löschsatz)
        uint32_t len = (uint32_t)n_weg * WEG_GROESSE + (e ? satz_n : WEG_GROESSE);
        uint8_t *alle = (uint8_t *)malloc(len);
        bool angehaengt = false;
        if (alle) {
            uint32_t o = 0;
            for (int i = 0; i < n; i++)
                if (x[i].weg == 2) o += weg_satz(T_EINTRAG_WEG, x[i].nr, alle + o);
            if (e) {
                memcpy(alle + o, satz, satz_n);
                o += satz_n;
            } else {
                o += weg_satz(T_EINTRAG_WEG, nr, alle + o);
            }
            angehaengt = anhaengen(k, A_LOGBUCH, alle, o);
            free(alle);
        }
        if (!angehaengt) {
            quelle_t *q = (quelle_t *)malloc(sizeof(quelle_t) * (size_t)(n ? n : 1));
            int nq = 0;
            for (int i = 0; q && i < n; i++)
                if (!x[i].weg) q[nq++] = (quelle_t){x[i].off, x[i].groesse, 0};
            ok = q && umkopieren(k, A_LOGBUCH, NULL, 0, q, nq, e ? satz : NULL, e ? satz_n : 0, NULL);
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
    z->r = (nrz_rezept_t *)calloc(NRZ_REZEPTE_MAX, sizeof(nrz_rezept_t));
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
    rezepte_sortieren(z);
    r_bytes_rechnen(z);
    int n = 0;
    bool gelesen;
    lb_idx_t *x = lb_index(k, &n, true, &gelesen);
    z->n_e = (uint16_t)n;
    z->e_bytes = 0;
    for (int i = 0; i < n; i++) z->e_bytes += x[i].groesse;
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
    text_oder_null(j, "mahlgrad", r->t[RT_MAHLGRAD]);
    text_oder_null(j, "notiz", r->t[RT_NOTIZ]);
    zahl_oder_null(j, "bestes_nr", r->z.bestes);
    nj_obj_ende(j);
}

static void eintrag_json(const rz_eintrag_t *e, n_json_t *j)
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
    nj_obj_ende(j);
}

static uint32_t eintraege_max_zahl(n_kern_t *k)
{
    uint32_t b = nutzbar(k, A_LOGBUCH) / E_MIN_GROESSE;
    return b < NRZ_EINTRAEGE_MAX ? b : NRZ_EINTRAEGE_MAX;
}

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

static uint32_t zeichen(const char *s)
{
    uint32_t n = 0;
    for (; *s; s++)
        if (((unsigned char)*s & 0xC0u) != 0x80u) n++;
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
    if (zeichen(x->valuestring) > max_zeichen || strlen(x->valuestring) >= aus_max) {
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

static int voll_pruefen(n_kern_t *k, const rz_voll_t *r, bool neu, n_json_t *aus)
{
    nrz_t *z = &k->rz;
    if (neu && z->n_r >= NRZ_REZEPTE_MAX) {
        char t[48];
        snprintf(t, sizeof t, "Höchstens %d Rezepte", NRZ_REZEPTE_MAX);
        return fehler(aus, 409, t, "voll");
    }
    uint8_t *p = (uint8_t *)malloc(NUTZ_MAX);
    if (!p) return fehler(aus, 503, "Kein Speicher", "speicher");
    uint32_t g = satz_groesse(rezept_nutz(r, p));
    free(p);
    int i = rezept_platz(z, r->z.id);
    uint32_t b = z->r_bytes - (i >= 0 ? z->r[i].groesse : 0u) + g;
    if (b > nutzbar(k, A_REZEPTE)) return fehler(aus, 409, "Speicher für Rezepte voll", "voll");
    return 0;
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
        if (!rezepte_schreiben(k, false, r, 0)) {
            st = fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
        } else {
            rezept_json(r, aus);
            st = 200;
        }
    }
    nj_frei(&felder);
    free(r);
    return st;
}

static int put_aktiv(n_kern_t *k, const cJSON *b, n_json_t *aus)
{
    if (!cJSON_IsObject(b)) return fehler(aus, 400, "Körper muss ein JSON-Objekt sein", "ungueltig");
    n_json_t felder;
    nj_init(&felder, 64);
    nj_obj(&felder);
    int n = 0;
    uint32_t id = 0;
    bool hat = false;
    const cJSON *x;
    cJSON_ArrayForEach(x, b)
    {
        const char *f = NULL;
        if (strcmp(x->string, "id") == 0) {
            hat = true;
            double v;
            if (cJSON_IsNull(x)) id = 0;
            else if (!ganz(x, &v)) f = "ganze Zahl erwartet";
            else if (v < 1 || v > 4294967295.0 || !nrz_rezept(k, (uint32_t)v)) f = "Rezept gibt es nicht";
            else id = (uint32_t)v;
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
    int st;
    if (n) {
        st = fehler_felder(aus, "Aktives Rezept ungültig", &felder);
    } else {
        k->rz.aktiv = id;
        if (!rezepte_schreiben(k, true, NULL, 0)) {
            st = fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
        } else {
            nj_obj(aus);
            zahl_oder_null(aus, "aktiv", id);
            nj_obj_ende(aus);
            st = 200;
        }
    }
    nj_frei(&felder);
    return st;
}

static int rezept_loeschen(n_kern_t *k, uint32_t id, n_json_t *aus)
{
    if (!nrz_rezept(k, id)) return fehler(aus, 404, "Rezept nicht gefunden", "nicht_gefunden");
    bool meta = k->rz.aktiv == id;
    if (meta) k->rz.aktiv = 0;
    if (!rezepte_schreiben(k, meta, NULL, id)) return fehler(aus, 500, "Speicher-Fehler beim Schreiben", "speicher");
    nj_obj(aus);
    nj_kb(aus, "ok", true);
    nj_obj_ende(aus);
    return 200;
}

static bool eintrag_finden(n_kern_t *k, uint32_t nr, rz_eintrag_t *e)
{
    int n = 0;
    bool gelesen;
    lb_idx_t *x = lb_index(k, &n, false, &gelesen), *t = NULL;
    for (int i = 0; i < n && !t; i++)
        if (x[i].nr == nr) t = &x[i];
    bool ok = t && eintrag_lesen(k, t, e);
    free(x);
    return ok;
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
        eintrag_json(e, aus);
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
        eintrag_json(e, aus);
        m++;
    }
    nj_arr_ende(aus);
    nj_obj_ende(aus);
    free(e);
    free(x);
    return 200;
}

int nrz_api(n_kern_t *k, const char *pfad, bool get, bool post, bool put, const char *query, const cJSON *b,
            n_json_t *aus)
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
        if (strcmp(teil, "aktiv") == 0 && !rest[0] && put) return put_aktiv(k, b, aus);
        if (hat_id && !rest[0] && put) return put_rezept(k, id, b, aus);
        if (hat_id && strcmp(rest, "loeschen") == 0 && post) return rezept_loeschen(k, id, aus);
    } else {
        if (!*s && get) return get_logbuch(k, query, aus);
        if (hat_id && !rest[0] && put) return put_eintrag(k, id, b, aus);
        if (hat_id && strcmp(rest, "bestes") == 0 && post) return post_bestes(k, id, aus);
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
    logbuch_schreiben(k, e->nr, e);
    free(e);
    k->l.bew_neu = true;
}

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
        uint32_t rezept = 0;
        for (int j = 0; j < n && !rezept; j++)
            if (x[j].nr == (uint32_t)b->nr) rezept = x[j].rezept;
        b->bewertung = b->klasse == NLK_BEZUG ? nl_bewertung(k, rezept, b->dauer_s) : NLB_KEINE;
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
