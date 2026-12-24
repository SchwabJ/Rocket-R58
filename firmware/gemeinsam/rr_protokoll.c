// Protokoll Netzrechner <-> Regelrechner, siehe rr_protokoll.h und protokoll/regel_protokoll.md
#include "rr_protokoll.h"

#include <string.h>

// ------------------------------------------------------------------ CRC
uint16_t rr_crc16(const uint8_t *d, size_t n)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        crc ^= (uint16_t)d[i] << 8;
        for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

uint32_t rr_crc32(uint32_t crc, const uint8_t *d, size_t n)
{
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

// ------------------------------------------------------------------ COBS
size_t rr_cobs_kodieren(const uint8_t *ein, size_t n, uint8_t *aus)
{
    size_t lese = 0, schreib = 1, code_pos = 0;
    uint8_t code = 1;
    while (lese < n) {
        if (ein[lese] == 0) {
            aus[code_pos] = code;
            code = 1;
            code_pos = schreib++;
            lese++;
        } else {
            aus[schreib++] = ein[lese++];
            code++;
            if (code == 0xFF) {
                aus[code_pos] = code;
                code = 1;
                code_pos = schreib++;
            }
        }
    }
    aus[code_pos] = code;
    return schreib;
}

size_t rr_cobs_dekodieren(const uint8_t *ein, size_t n, uint8_t *aus)
{
    size_t lese = 0, schreib = 0;
    while (lese < n) {
        uint8_t code = ein[lese];
        if (code == 0 || lese + code > n) return 0;   // Block ragt über das Ende
        lese++;
        for (uint8_t i = 1; i < code; i++) {
            if (ein[lese] == 0) return 0;
            aus[schreib++] = ein[lese++];
        }
        if (code != 0xFF && lese < n) aus[schreib++] = 0;
    }
    return schreib;
}

// ------------------------------------------------------------------ Rahmen
size_t rr_rahmen_bauen(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n, uint8_t *aus)
{
    if (n > RR_NUTZ_MAX) return 0;
    uint8_t inhalt[RR_INHALT_MAX];
    inhalt[0] = RR_VERSION;
    inhalt[1] = typ;
    inhalt[2] = folge;
    if (n) memcpy(inhalt + 3, nutz, n);
    uint16_t crc = rr_crc16(inhalt, 3 + n);
    inhalt[3 + n] = (uint8_t)crc;
    inhalt[4 + n] = (uint8_t)(crc >> 8);
    size_t k = rr_cobs_kodieren(inhalt, 5 + n, aus);
    aus[k++] = 0;
    return k;
}

void rr_empfang_init(rr_empfang_t *e) { memset(e, 0, sizeof(*e)); }

bool rr_empfang_byte(rr_empfang_t *e, uint8_t b)
{
    if (b != 0) {
        if (e->n < sizeof(e->puffer)) e->puffer[e->n++] = b;
        else e->ueberlauf = true;
        return false;
    }
    // Trennzeichen: Rahmen auswerten
    size_t n = e->n;
    bool ueber = e->ueberlauf;
    e->n = 0;
    e->ueberlauf = false;
    if (n == 0) return false;   // Leerlauf, doppelte Trennzeichen
    if (ueber) {
        e->laengen_fehler++;
        return false;
    }
    uint8_t inhalt[RR_LEITUNG_MAX];
    size_t m = rr_cobs_dekodieren(e->puffer, n, inhalt);
    if (m < 5 || m > RR_INHALT_MAX) {
        e->laengen_fehler++;
        return false;
    }
    uint16_t crc = (uint16_t)(inhalt[m - 2] | (inhalt[m - 1] << 8));
    if (rr_crc16(inhalt, m - 2) != crc) {
        e->crc_fehler++;
        return false;
    }
    if (inhalt[0] != RR_VERSION) {
        e->versions_fehler++;
        return false;
    }
    e->version = inhalt[0];
    e->typ = inhalt[1];
    e->folge = inhalt[2];
    e->nutz_n = m - 5;
    memcpy(e->nutz, inhalt + 3, e->nutz_n);
    e->gut++;
    return true;
}

// ------------------------------------------------------------------ Packhilfen
typedef struct {
    uint8_t *p;
    size_t n;
} schreiber_t;
typedef struct {
    const uint8_t *p;
    size_t n, pos;
    bool ok;
} leser_t;

static void w8(schreiber_t *s, uint8_t v) { s->p[s->n++] = v; }
static void w16(schreiber_t *s, uint16_t v) { w8(s, (uint8_t)v); w8(s, (uint8_t)(v >> 8)); }
static void w32(schreiber_t *s, uint32_t v) { w16(s, (uint16_t)v); w16(s, (uint16_t)(v >> 16)); }
static uint8_t r8(leser_t *l)
{
    if (l->pos >= l->n) { l->ok = false; return 0; }
    return l->p[l->pos++];
}
static uint16_t r16(leser_t *l) { uint16_t a = r8(l); return (uint16_t)(a | ((uint16_t)r8(l) << 8)); }
static uint32_t r32(leser_t *l) { uint32_t a = r16(l); return a | ((uint32_t)r16(l) << 16); }
static leser_t leser(const uint8_t *p, size_t n) { leser_t l = {p, n, 0, true}; return l; }
static bool fertig(const leser_t *l) { return l->ok && l->pos == l->n; }

size_t rr_pack_hallo(uint16_t v, uint8_t *nutz) { schreiber_t s = {nutz, 0}; w16(&s, v); return s.n; }
bool rr_unpack_hallo(const uint8_t *nutz, size_t n, uint16_t *v)
{
    leser_t l = leser(nutz, n);
    *v = r16(&l);
    return fertig(&l);
}

size_t rr_pack_befehl(uint8_t b, int32_t arg, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w8(&s, b);
    w32(&s, (uint32_t)arg);
    return s.n;
}
bool rr_unpack_befehl(const uint8_t *nutz, size_t n, uint8_t *b, int32_t *arg)
{
    leser_t l = leser(nutz, n);
    *b = r8(&l);
    *arg = (int32_t)r32(&l);
    return fertig(&l);
}

size_t rr_pack_einst_lesen(uint16_t k, uint8_t *nutz) { schreiber_t s = {nutz, 0}; w16(&s, k); return s.n; }
bool rr_unpack_einst_lesen(const uint8_t *nutz, size_t n, uint16_t *k)
{
    leser_t l = leser(nutz, n);
    *k = r16(&l);
    return fertig(&l);
}

size_t rr_pack_einst_schreiben(uint16_t k, int32_t wert, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w16(&s, k);
    w32(&s, (uint32_t)wert);
    return s.n;
}
bool rr_unpack_einst_schreiben(const uint8_t *nutz, size_t n, uint16_t *k, int32_t *wert)
{
    leser_t l = leser(nutz, n);
    *k = r16(&l);
    *wert = (int32_t)r32(&l);
    return fertig(&l);
}

size_t rr_pack_hallo_antwort(const rr_hallo_antwort_t *h, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w16(&s, h->fw_version);
    w32(&s, h->bild_crc);
    w8(&s, h->reset_ursache);
    w16(&s, h->einst_version);
    w8(&s, h->protokoll);
    if (h->geraet != RR_G_NICHT_GENANNT) w8(&s, h->geraet);
    return s.n;
}
bool rr_unpack_hallo_antwort(const uint8_t *nutz, size_t n, rr_hallo_antwort_t *h)
{
    leser_t l = leser(nutz, n);
    h->fw_version = r16(&l);
    h->bild_crc = r32(&l);
    h->reset_ursache = r8(&l);
    h->einst_version = r16(&l);
    h->protokoll = r8(&l);
    h->geraet = n > 10 ? r8(&l) : (uint8_t)RR_G_NICHT_GENANNT;   // ältere Form ohne Kennung
    return fertig(&l);
}
const char *rr_geraet_text(int geraet)
{
    switch (geraet) {
    case RR_G_NICHT_GENANNT: return "nicht_genannt";
    case RR_G_ERSATZPLATINE: return "ersatzplatine";
    case RR_G_ORIGINALPLATINE: return "originalplatine";
    default: return "unbekannt";
    }
}

size_t rr_pack_status(const rr_status_t *st, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w32(&s, st->laufzeit_ms);
    w8(&s, st->zustand);
    w8(&s, st->schritt);
    w8(&s, st->flags);
    w32(&s, st->fehler_aktiv);
    w32(&s, st->fehler_verriegelt);
    w16(&s, (uint16_t)st->t_kaffee);
    w16(&s, (uint16_t)st->t_dampf);
    w16(&s, (uint16_t)st->t_ntc3);
    w16(&s, (uint16_t)st->t_platine);
    w16(&s, (uint16_t)st->soll_kaffee);
    w16(&s, (uint16_t)st->soll_dampf);
    w8(&s, st->stell_kaffee);
    w8(&s, st->stell_dampf);
    w8(&s, st->ausgaenge);
    w8(&s, st->eingaenge);
    w8(&s, st->netz);
    w8(&s, st->sonde_kessel);
    w8(&s, st->sonde_tank);
    w8(&s, st->leck);
    for (int i = 0; i < 3; i++) w16(&s, (uint16_t)st->druck[i]);
    w16(&s, st->strom_maschine_ma);
    w16(&s, st->bezug_ds);
    w16(&s, st->bezug_ml10);
    w32(&s, (uint32_t)st->waage_cg);
    w16(&s, st->v5_mv);
    w16(&s, st->frei_mv);
    w16(&s, st->pumpe_s);
    w8(&s, st->pumpe_pwm);   // seit 18.12.2026 (STATUS 58 Byte)
    return s.n;
}
bool rr_unpack_status(const uint8_t *nutz, size_t n, rr_status_t *st)
{
    leser_t l = leser(nutz, n);
    st->laufzeit_ms = r32(&l);
    st->zustand = r8(&l);
    st->schritt = r8(&l);
    st->flags = r8(&l);
    st->fehler_aktiv = r32(&l);
    st->fehler_verriegelt = r32(&l);
    st->t_kaffee = (int16_t)r16(&l);
    st->t_dampf = (int16_t)r16(&l);
    st->t_ntc3 = (int16_t)r16(&l);
    st->t_platine = (int16_t)r16(&l);
    st->soll_kaffee = (int16_t)r16(&l);
    st->soll_dampf = (int16_t)r16(&l);
    st->stell_kaffee = r8(&l);
    st->stell_dampf = r8(&l);
    st->ausgaenge = r8(&l);
    st->eingaenge = r8(&l);
    st->netz = r8(&l);
    st->sonde_kessel = r8(&l);
    st->sonde_tank = r8(&l);
    st->leck = r8(&l);
    for (int i = 0; i < 3; i++) st->druck[i] = (int16_t)r16(&l);
    st->strom_maschine_ma = r16(&l);
    st->bezug_ds = r16(&l);
    st->bezug_ml10 = r16(&l);
    st->waage_cg = (int32_t)r32(&l);
    st->v5_mv = r16(&l);
    st->frei_mv = r16(&l);
    st->pumpe_s = r16(&l);
    st->pumpe_pwm = r8(&l);
    return fertig(&l);
}

size_t rr_pack_ereignis(const rr_ereignis_t *e, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w8(&s, e->art);
    w32(&s, e->laufzeit_ms);
    w32(&s, (uint32_t)e->a);
    w32(&s, (uint32_t)e->b);
    w32(&s, (uint32_t)e->c);
    return s.n;
}
bool rr_unpack_ereignis(const uint8_t *nutz, size_t n, rr_ereignis_t *e)
{
    leser_t l = leser(nutz, n);
    e->art = r8(&l);
    e->laufzeit_ms = r32(&l);
    e->a = (int32_t)r32(&l);
    e->b = (int32_t)r32(&l);
    e->c = (int32_t)r32(&l);
    return fertig(&l);
}

size_t rr_pack_antwort(const rr_antwort_t *a, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w8(&s, a->auf_typ);
    w8(&s, a->auf_folge);
    w8(&s, a->ergebnis);
    return s.n;
}
bool rr_unpack_antwort(const uint8_t *nutz, size_t n, rr_antwort_t *a)
{
    leser_t l = leser(nutz, n);
    a->auf_typ = r8(&l);
    a->auf_folge = r8(&l);
    a->ergebnis = r8(&l);
    return fertig(&l);
}

size_t rr_pack_anz_schreiben(uint16_t vp, const uint16_t *wort, uint8_t n, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    if (!rr_anz_vp_erlaubt(vp, n)) return 0;
    w16(&s, vp);
    for (uint8_t i = 0; i < n; i++) w16(&s, wort[i]);
    return s.n;
}
bool rr_unpack_anz_schreiben(const uint8_t *nutz, size_t len, uint16_t *vp, uint16_t *wort, uint8_t *n)
{
    leser_t l = leser(nutz, len);
    if (len < 4 || len > 2 + 2 * RR_ANZ_WORTE || len % 2) return false;
    *vp = r16(&l);
    *n = (uint8_t)((len - 2) / 2);
    for (uint8_t i = 0; i < *n; i++) wort[i] = r16(&l);
    return fertig(&l) && rr_anz_vp_erlaubt(*vp, *n);
}

size_t rr_pack_anzeige(const rr_anzeige_t *a, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w8(&s, a->art);
    w8(&s, a->seite);
    w16(&s, a->taste);
    return s.n;
}
bool rr_unpack_anzeige(const uint8_t *nutz, size_t n, rr_anzeige_t *a)
{
    leser_t l = leser(nutz, n);
    a->art = r8(&l);
    a->seite = r8(&l);
    a->taste = r16(&l);
    return fertig(&l);
}

size_t rr_pack_diag(const rr_diag_t *d, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w8(&s, d->srs);
    w8(&s, d->grund);
    w8(&s, d->abschaltungen);
    w8(&s, d->eeprom);
    w16(&s, d->fehler_esp);
    w16(&s, d->fehler_anzeige);
    w16(&s, d->anzeige_weg);
    w16(&s, d->takt_max_us);
    w16(&s, d->stapel_frei);
    w8(&s, d->icstrm);
    w8(&s, d->ftrim);
    w8(&s, d->lader);
    w8(&s, d->fsec);
    w8(&s, d->fprot);
    for (int i = 0; i < 8; i++) w8(&s, d->uuid[i]);
    return s.n;
}
bool rr_unpack_diag(const uint8_t *nutz, size_t n, rr_diag_t *d)
{
    leser_t l = leser(nutz, n);
    d->srs = r8(&l);
    d->grund = r8(&l);
    d->abschaltungen = r8(&l);
    d->eeprom = r8(&l);
    d->fehler_esp = r16(&l);
    d->fehler_anzeige = r16(&l);
    d->anzeige_weg = r16(&l);
    d->takt_max_us = r16(&l);
    d->stapel_frei = r16(&l);
    d->icstrm = r8(&l);
    d->ftrim = r8(&l);
    d->lader = r8(&l);
    d->fsec = r8(&l);
    d->fprot = r8(&l);
    for (int i = 0; i < 8; i++) d->uuid[i] = r8(&l);
    return fertig(&l);
}

size_t rr_pack_lader_antwort(const rr_lader_antwort_t *a, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w8(&s, a->op);
    w8(&s, a->ergebnis);
    w8(&s, a->zustand);
    w8(&s, a->version);
    w8(&s, a->srs);
    w16(&s, a->anfang);
    w16(&s, a->ende);
    w16(&s, a->naechste);
    w16(&s, a->prog_version);
    w32(&s, a->prog_crc);
    for (int i = 0; i < 8; i++) w8(&s, a->uuid[i]);
    return s.n;
}
bool rr_unpack_lader_antwort(const uint8_t *nutz, size_t n, rr_lader_antwort_t *a, size_t *daten_ab)
{
    leser_t l = leser(nutz, n < RR_LADER_FEST ? n : RR_LADER_FEST);
    a->op = r8(&l);
    a->ergebnis = r8(&l);
    a->zustand = r8(&l);
    a->version = r8(&l);
    a->srs = r8(&l);
    a->anfang = r16(&l);
    a->ende = r16(&l);
    a->naechste = r16(&l);
    a->prog_version = r16(&l);
    a->prog_crc = r32(&l);
    for (int i = 0; i < 8; i++) a->uuid[i] = r8(&l);
    if (daten_ab) *daten_ab = RR_LADER_FEST;
    return fertig(&l) && (n == RR_LADER_FEST || a->op == RR_L_LESEN);
}

size_t rr_pack_einst_wert(const rr_einst_wert_t *w, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    w16(&s, w->schluessel);
    w32(&s, (uint32_t)w->wert);
    w32(&s, (uint32_t)w->min);
    w32(&s, (uint32_t)w->max);
    w8(&s, w->ergebnis);
    return s.n;
}
bool rr_unpack_einst_wert(const uint8_t *nutz, size_t n, rr_einst_wert_t *w)
{
    leser_t l = leser(nutz, n);
    w->schluessel = r16(&l);
    w->wert = (int32_t)r32(&l);
    w->min = (int32_t)r32(&l);
    w->max = (int32_t)r32(&l);
    w->ergebnis = r8(&l);
    return fertig(&l);
}

size_t rr_pack_roh(const rr_roh_t *r, uint8_t *nutz)
{
    schreiber_t s = {nutz, 0};
    for (int i = 0; i < 3; i++) w32(&s, r->r_ntc[i]);
    w32(&s, r->r_platine);
    w16(&s, r->sonde_hub[0]);
    w16(&s, r->sonde_hub[1]);
    w16(&s, r->leck_promille);
    for (int i = 0; i < 3; i++) w16(&s, r->druck_mv[i]);
    w16(&s, r->vdda_mv);
    w16(&s, r->strom_ma);
    w16(&s, r->strom_mitte_mv);
    w32(&s, r->fluss_impulse);
    w32(&s, (uint32_t)r->waage_roh);
    w8(&s, r->hebel_roh);
    w16(&s, r->leck_roh);
    for (int i = 0; i < 2; i++) { w16(&s, (uint16_t)r->pid_p[i]); w16(&s, (uint16_t)r->pid_i[i]); w16(&s, (uint16_t)r->pid_d[i]); w16(&s, (uint16_t)r->pid_vor[i]); }
    w8(&s, r->at_kessel);
    w8(&s, r->at_zyklus);
    w16(&s, r->at_amplitude);
    w16(&s, r->at_periode);
    w16(&s, r->at_rest_s);
    w8(&s, r->es_phase);
    return s.n;
}
bool rr_unpack_roh(const uint8_t *nutz, size_t n, rr_roh_t *r)
{
    leser_t l = leser(nutz, n);
    for (int i = 0; i < 3; i++) r->r_ntc[i] = r32(&l);
    r->r_platine = r32(&l);
    r->sonde_hub[0] = r16(&l);
    r->sonde_hub[1] = r16(&l);
    r->leck_promille = r16(&l);
    for (int i = 0; i < 3; i++) r->druck_mv[i] = r16(&l);
    r->vdda_mv = r16(&l);
    r->strom_ma = r16(&l);
    r->strom_mitte_mv = r16(&l);
    r->fluss_impulse = r32(&l);
    r->waage_roh = (int32_t)r32(&l);
    r->hebel_roh = r8(&l);
    r->leck_roh = r16(&l);
    for (int i = 0; i < 2; i++) { r->pid_p[i] = (int16_t)r16(&l); r->pid_i[i] = (int16_t)r16(&l); r->pid_d[i] = (int16_t)r16(&l); r->pid_vor[i] = (int16_t)r16(&l); }
    r->at_kessel = r8(&l);
    r->at_zyklus = r8(&l);
    r->at_amplitude = r16(&l);
    r->at_periode = r16(&l);
    r->at_rest_s = r16(&l);
    r->es_phase = r8(&l);
    return fertig(&l);
}

// ------------------------------------------------------------------ Einstellungsliste
static const rr_einst_info_t einst_info[RR_E_ANZAHL] = {
#define RR_X(k, n, mi, ma, w, e, s) {n, mi, ma, w, e, s},
    RR_EINST_LISTE(RR_X)
#undef RR_X
};

const rr_einst_info_t *rr_einst_info(uint16_t k) { return k < RR_E_ANZAHL ? &einst_info[k] : NULL; }

int rr_einst_suchen(const char *name)
{
    for (int i = 0; i < RR_E_ANZAHL; i++)
        if (strcmp(einst_info[i].name, name) == 0) return i;
    return -1;
}

// ------------------------------------------------------------------ Texte
// Fehlertitel in Alltagssprache ohne Fachwörter. Die technische Ursache steht im Handbuch unter der F-Nummer, die Handlung am DWIN in protokoll/dwin.yaml.
const char *rr_fehler_text(int nr)
{
    switch (nr) {
    case RR_F_NTC_KAFFEE: return "Temperaturfühler Kaffee defekt";
    case RR_F_NTC_DAMPF: return "Temperaturfühler Dampf defekt";
    case RR_F_NTC_3: return "Temperaturfühler 3 defekt";
    case RR_F_UEBERTEMP_KAFFEE: return "Kaffeekessel zu heiß";
    case RR_F_UEBERTEMP_DAMPF: return "Dampfkessel zu heiß";
    case RR_F_KEIN_ANSTIEG_KAFFEE: return "Kaffeekessel wird nicht warm";
    case RR_F_KEIN_ANSTIEG_DAMPF: return "Dampfkessel wird nicht warm";
    case RR_F_TROCKEN_KAFFEE: return "Kaffeekessel heizt zu schnell";
    case RR_F_TROCKEN_DAMPF: return "Dampfkessel heizt zu schnell";
    case RR_F_SSR_KLEBT_KAFFEE: return "Kaffeeheizung schaltet nicht ab";
    case RR_F_SSR_KLEBT_DAMPF: return "Dampfheizung schaltet nicht ab";
    case RR_F_FUELLZEIT: return "Kessel füllt nicht";
    case RR_F_SONDE: return "Wasserstand im Kessel unklar";
    case RR_F_LECK: return "Wasser unter der Maschine";
    case RR_F_FREIGABE: return "Sicherheitsabschaltung gestört";
    case RR_F_PLATINE_HEISS: return "Steuerung zu heiß";
    case RR_F_STROM_UNPLAUSIBEL: return "Strommessung stimmt nicht";
    case RR_F_EFUSE: return "Sicherung für Sensoren oder Licht ausgelöst";
    case RR_F_WASSERMANGEL: return "Zu wenig Wasser im Tank";
    case RR_F_NEUSTART: return "Steuerung hat neu gestartet";
    case RR_F_KEINE_KENNLINIE: return "Einrichtung nicht abgeschlossen";
    case RR_F_EINSTELLUNGEN: return "Einstellungen zurückgesetzt";
    case RR_F_STROM_MASCHINE: return "Maschine braucht zu viel Strom";
    case RR_F_SELBSTTEST: return "Selbsttest fehlgeschlagen";
    case RR_F_PUMPE_PAUSE: return "Pumpe macht eine Pause";
    case RR_F_HR_ZIEHT_NICHT: return "Maschine schaltet nicht ein (Sicherung F3)";
    case RR_F_HR_KLEBT: return "Relais klebt, Strom bleibt an";
    default: return "Unbekannter Fehler";
    }
}

const char *rr_zustand_text(int z)
{
    static const char *const t[] = {"Start", "Selbsttest", "Einrichtung", "Standby", "Füllen", "Aufheizen",
                                    "Bereit", "Bezug", "Spülen", "Entkalken", "Eco", "Service", "Fehler"};
    return (z >= 0 && z < (int)(sizeof(t) / sizeof(t[0]))) ? t[z] : "Unbekannt";
}

const char *rr_schritt_text(int s)
{
    static const char *const t[] = {"–", "Anschlüsse prüfen", "Fühler kalt erkennen", "Siedepunkt messen",
                                    "Gegenprobe Manometer", "Dampfkessel füllen", "Kaffeekessel entlüften",
                                    "Heizströme messen", "Erstes Aufheizen", "Regler abstimmen", "Fertig"};
    return (s >= 0 && s < (int)(sizeof(t) / sizeof(t[0]))) ? t[s] : "Unbekannt";
}
