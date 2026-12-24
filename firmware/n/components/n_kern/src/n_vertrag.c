#include "n_vertrag.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

// ------------------------------------------------------------------ Werte
n_wert_t nw_bool(bool b)
{
    n_wert_t w = nw_null();
    w.art = NW_BOOL;
    w.b = b;
    return w;
}

n_wert_t nw_zahl(double z)
{
    n_wert_t w = nw_null();
    w.art = NW_ZAHL;
    w.z = z;
    return w;
}

n_wert_t nw_text(const char *t)
{
    n_wert_t w = nw_null();
    if (!t) return w;
    w.art = NW_TEXT;
    snprintf(w.t, sizeof w.t, "%s", t);
    return w;
}

bool nw_ist_null(const n_wert_t *w)
{
    return w->art == NW_NULL;
}

// Python ==: True == 1 und False == 0, Zahlen numerisch, Texte gleich
bool nw_gleich(const n_wert_t *a, const n_wert_t *b)
{
    if (a->art == NW_NULL || b->art == NW_NULL) return a->art == b->art;
    double x, y;
    bool xa = a->art == NW_BOOL || a->art == NW_ZAHL, ya = b->art == NW_BOOL || b->art == NW_ZAHL;
    if (xa && ya) {
        x = a->art == NW_BOOL ? (a->b ? 1 : 0) : a->z;
        y = b->art == NW_BOOL ? (b->b ? 1 : 0) : b->z;
        return x == y;
    }
    if (a->art == NW_TEXT && b->art == NW_TEXT) return strcmp(a->t, b->t) == 0;
    return false;
}

n_wert_t nl_wert(const n_lit_t *l)
{
    switch (l->art) {
    case NW_BOOL: return nw_bool(l->b);
    case NW_ZAHL: return nw_zahl(l->z);
    case NW_TEXT: return nw_text(l->t);
    default: return nw_null();
    }
}

// ------------------------------------------------------------------ Textspeicher
typedef struct arena_block {
    struct arena_block *naechster;
    size_t n, kap;
    char daten[];
} arena_block_t;

static const char *arena_text(n_vertrag_t *v, const char *s)
{
    if (!s) return NULL;
    size_t len = strlen(s) + 1;
    arena_block_t *b = (arena_block_t *)v->arena;
    if (!b || b->n + len > b->kap) {
        size_t kap = len > 8192 ? len : 8192;
        arena_block_t *neu = (arena_block_t *)malloc(sizeof(arena_block_t) + kap);
        if (!neu) return "";
        neu->naechster = b;
        neu->n = 0;
        neu->kap = kap;
        v->arena = neu;
        b = neu;
    }
    char *z = b->daten + b->n;
    memcpy(z, s, len);
    b->n += len;
    return z;
}

void n_vertrag_frei(n_vertrag_t *v)
{
    arena_block_t *b = (arena_block_t *)v->arena;
    while (b) {
        arena_block_t *n = b->naechster;
        free(b);
        b = n;
    }
    v->arena = NULL;
}

// ------------------------------------------------------------------ Lesehilfen
static const char *txt(n_vertrag_t *v, const cJSON *o, const char *k)
{
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(x) ? arena_text(v, x->valuestring) : NULL;
}

static bool zahl(const cJSON *o, const char *k, double *z)
{
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(o, k);
    if (!cJSON_IsNumber(x)) return false;
    *z = x->valuedouble;
    return true;
}

static bool wahr(const cJSON *o, const char *k)
{
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, k));
}

static n_lit_t lit(n_vertrag_t *v, const cJSON *x)
{
    n_lit_t l;
    memset(&l, 0, sizeof l);
    if (cJSON_IsBool(x)) {
        l.art = NW_BOOL;
        l.b = cJSON_IsTrue(x);
    } else if (cJSON_IsNumber(x)) {
        l.art = NW_ZAHL;
        l.z = x->valuedouble;
    } else if (cJSON_IsString(x)) {
        l.art = NW_TEXT;
        l.t = arena_text(v, x->valuestring);
    }
    return l;
}

static uint8_t liste(n_vertrag_t *v, const cJSON *arr, const char **aus, uint8_t max)
{
    uint8_t n = 0;
    const cJSON *x;
    cJSON_ArrayForEach(x, arr)
    {
        if (n < max && cJSON_IsString(x)) aus[n++] = arena_text(v, x->valuestring);
    }
    return n;
}

static nv_umrechnung_t umrechnung(const char *s)
{
    if (!s || strcmp(s, "direkt") == 0) return NU_DIREKT;
    if (strcmp(s, "minus1000") == 0) return NU_MINUS1000;
    if (strcmp(s, "minus100") == 0) return NU_MINUS100;
    if (strcmp(s, "jahr2000") == 0) return NU_JAHR2000;
    if (strcmp(s, "ignorieren") == 0) return NU_IGNORIEREN;
    return NU_UNBEKANNT;
}

static rp_typ_t typ_aus(const char *s)
{
    if (!s) return RP_T_TEXT;
    if (strcmp(s, "float") == 0) return RP_T_FLOAT;
    if (strcmp(s, "int") == 0) return RP_T_INT;
    if (strcmp(s, "bool") == 0) return RP_T_BOOL;
    if (strcmp(s, "enum") == 0) return RP_T_ENUM;
    if (strcmp(s, "datetime") == 0) return RP_T_DATETIME;
    if (strcmp(s, "objekt") == 0) return RP_T_OBJEKT;
    return RP_T_TEXT;
}

__attribute__((format(printf, 3, 4))) static bool fehler_setzen(char *f, size_t m, const char *fmt, ...)
{
    if (f && m) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(f, m, fmt, ap);
        va_end(ap);
    }
    return false;
}

// ------------------------------------------------------------------ Laden
static bool werte_laden(n_vertrag_t *v, const cJSON *arr, char *f, size_t fm)
{
    int n = cJSON_GetArraySize(arr);
    if (n != RP_W_ANZAHL)
        return fehler_setzen(f, fm, "Protokoll hat %d Werte, protokoll.h %d (Generator neu laufen lassen)", n, RP_W_ANZAHL);
    int i = 0;
    const cJSON *o;
    cJSON_ArrayForEach(o, arr)
    {
        nv_wert_t *w = &v->werte[i];
        memset(w, 0, sizeof *w);
        w->id = txt(v, o, "id");
        if (!w->id || strcmp(w->id, rp_werte[i].id) != 0)
            return fehler_setzen(f, fm, "Wert %d ist „%s“, protokoll.h erwartet „%s“", i, w->id ? w->id : "?", rp_werte[i].id);
        w->label = txt(v, o, "label");
        w->einheit = txt(v, o, "einheit");
        w->hinweis = txt(v, o, "hinweis");
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(o, "typ");
        w->typ = typ_aus(cJSON_IsString(t) ? t->valuestring : NULL);
        const cJSON *st = cJSON_GetObjectItemCaseSensitive(o, "status");
        w->status = rp_status_aus_text(cJSON_IsString(st) ? st->valuestring : "offen");
        w->herkunft = txt(v, o, "herkunft");
        const cJSON *q = cJSON_GetObjectItemCaseSensitive(o, "quelle");
        w->quellart = NQ_KEINE;
        if (cJSON_IsObject(q)) {
            double z;
            if (cJSON_GetObjectItemCaseSensitive(q, "abgeleitet")) {
                w->quellart = NQ_ABGELEITET;
            } else if (zahl(q, "vp", &z)) {
                w->quellart = NQ_VP;
                w->vp = (uint16_t)z;
                w->vpart = NVP_WERT;
                if (zahl(q, "bit", &z)) {
                    w->vpart = NVP_BIT;
                    w->param = (int32_t)z;
                } else if (zahl(q, "gleich", &z)) {
                    w->vpart = NVP_GLEICH;
                    w->param = (int32_t)z;
                } else if (zahl(q, "ungleich", &z)) {
                    w->vpart = NVP_UNGLEICH;
                    w->param = (int32_t)z;
                } else if (cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(q, "abbildung"))) {
                    w->vpart = NVP_ABBILDUNG;
                    const cJSON *e;
                    cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(q, "abbildung"))
                    {
                        if (w->n_abbildung >= NV_MAX_ABBILDUNG) break;
                        w->abbildung[w->n_abbildung].roh = (uint16_t)atoi(e->string);
                        w->abbildung[w->n_abbildung].wert = lit(v, e);
                        w->n_abbildung++;
                    }
                }
            } else if (cJSON_IsString(cJSON_GetObjectItemCaseSensitive(q, "shelly"))) {
                w->quellart = NQ_SHELLY;
                w->extern_feld = txt(v, q, "shelly");
            } else if (cJSON_IsString(cJSON_GetObjectItemCaseSensitive(q, "box"))) {
                w->quellart = NQ_BOX;
                w->extern_feld = txt(v, q, "box");
            }
        }
        const cJSON *k;
        cJSON_ArrayForEach(k, cJSON_GetObjectItemCaseSensitive(o, "kandidaten"))
        {
            if (cJSON_IsNumber(k) && w->n_kandidaten < NV_MAX_KANDIDATEN)
                w->kandidaten[w->n_kandidaten++] = (uint16_t)k->valuedouble;
        }
        i++;
    }
    return true;
}

static bool absichten_laden(n_vertrag_t *v, const cJSON *arr, char *f, size_t fm)
{
    int n = cJSON_GetArraySize(arr);
    if (n != RP_A_ANZAHL)
        return fehler_setzen(f, fm, "Protokoll hat %d Absichten, protokoll.h %d", n, RP_A_ANZAHL);
    int i = 0;
    const cJSON *o;
    cJSON_ArrayForEach(o, arr)
    {
        nv_absicht_t *a = &v->absichten[i];
        memset(a, 0, sizeof *a);
        a->art = txt(v, o, "art");
        if (!a->art || strcmp(a->art, rp_absichten[i].art) != 0)
            return fehler_setzen(f, fm, "Absicht %d ist „%s“, protokoll.h erwartet „%s“", i, a->art ? a->art : "?",
                                 rp_absichten[i].art);
        a->label = txt(v, o, "label");
        a->wert_typ = txt(v, o, "wert");
        a->einheit = txt(v, o, "einheit");
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(o, "bereich");
        if (cJSON_GetArraySize(b) == 2) {
            a->hat_bereich = true;
            a->lo = a->tasten_lo = cJSON_GetArrayItem(b, 0)->valuedouble;
            a->hi = a->tasten_hi = cJSON_GetArrayItem(b, 1)->valuedouble;
            const cJSON *tb = cJSON_GetObjectItemCaseSensitive(o, "tasten_bereich");
            if (cJSON_GetArraySize(tb) == 2) {
                a->tasten_lo = cJSON_GetArrayItem(tb, 0)->valuedouble;
                a->tasten_hi = cJSON_GetArrayItem(tb, 1)->valuedouble;
            }
        }
        a->n_werte = liste(v, cJSON_GetObjectItemCaseSensitive(o, "werte"), a->werte, NV_MAX_LISTE);
        a->stufe = txt(v, o, "stufe");
        a->n_quellen = liste(v, cJSON_GetObjectItemCaseSensitive(o, "quellen"), a->quellen, NV_MAX_QUELLEN);
        a->status = txt(v, o, "status");
        a->luecke = txt(v, o, "luecke");
        a->intern = wahr(o, "intern");
        a->weg_vollstaendig = wahr(o, "weg_vollstaendig");
        const cJSON *z;
        cJSON_ArrayForEach(z, cJSON_GetObjectItemCaseSensitive(o, "ziel"))
        {
            if (a->n_ziel >= NV_MAX_ZIEL) break;
            rp_wert_t wi = rp_wert_suchen(z->string);
            if (wi >= RP_W_ANZAHL) return fehler_setzen(f, fm, "Ziel „%s“ der Absicht %s unbekannt", z->string, a->art);
            a->ziel_wert[a->n_ziel] = (int)wi;
            a->ziel_ist_wert[a->n_ziel] = cJSON_IsString(z) && strcmp(z->valuestring, "wert") == 0;
            a->ziel_soll[a->n_ziel] = lit(v, z);
            a->n_ziel++;
        }
        a->kippen = wahr(o, "kippen");
        a->schritt = 1;
        {
            double sw;
            if (zahl(o, "schritt", &sw) && sw > 0) a->schritt = sw;
        }
        a->weg_letzte_taste = -1;
        a->weg_letzte_seite = -1;
        const cJSON *weg = cJSON_GetObjectItemCaseSensitive(o, "weg");
        if (cJSON_IsArray(weg) && cJSON_GetArraySize(weg) > 0) {
            a->weg_schritte = (uint8_t)cJSON_GetArraySize(weg);
            for (int w = 0; w < NV_MAX_WEG; w++) a->weg_taste[w] = a->weg_seite[w] = a->weg_minus[w] = -1;
            for (int w = 0; w < NV_MAX_WEG && w < cJSON_GetArraySize(weg); w++) {
                const cJSON *sch = cJSON_GetArrayItem(weg, w);
                double x;
                if (zahl(sch, "taste", &x)) a->weg_taste[w] = (int16_t)x;
                if (zahl(sch, "auf_seite", &x)) a->weg_seite[w] = (int16_t)x;
                if (zahl(sch, "minus_taste", &x)) a->weg_minus[w] = (int16_t)x;
                const cJSON *wd = cJSON_GetObjectItemCaseSensitive(sch, "wiederholen");
                if (cJSON_IsString(wd) && strcmp(wd->valuestring, "differenz") == 0) {
                    a->weg_wdh[w] = true;
                    a->wiederholt = true;
                }
            }
            if (a->weg_schritte > NV_MAX_WEG) a->weg_schritte = NV_MAX_WEG;
            const cJSON *l = cJSON_GetArrayItem(weg, cJSON_GetArraySize(weg) - 1);
            double t;
            if (zahl(l, "taste", &t)) a->weg_letzte_taste = (int)t;
            if (zahl(l, "auf_seite", &t)) a->weg_letzte_seite = (int)t;
        }
        i++;
    }
    return true;
}

static void regeln_laden(n_vertrag_t *v, const cJSON *arr)
{
    const cJSON *o;
    cJSON_ArrayForEach(o, arr)
    {
        if (v->n_regeln >= NV_MAX_REGELN) break;
        nv_regel_t *r = &v->regeln[v->n_regeln++];
        memset(r, 0, sizeof *r);
        r->id = txt(v, o, "id");
        r->label = txt(v, o, "label");
        r->einheit = txt(v, o, "einheit");
        r->nur_lesen = wahr(o, "nur_lesen");
        const cJSON *s = cJSON_GetObjectItemCaseSensitive(o, "standard");
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(o, "bereich");
        if (cJSON_GetArraySize(b) == 2) {
            r->hat_bereich = true;
            r->lo = cJSON_GetArrayItem(b, 0)->valuedouble;
            r->hi = cJSON_GetArrayItem(b, 1)->valuedouble;
        }
        if (cJSON_IsNumber(s)) {
            r->art = NR_ZAHL;
            r->standard_z = s->valuedouble;
            // Python: isinstance(standard, int). cJSON kennt den Unterschied nicht, der Text schon.
            r->ganzzahl = s->valuedouble == floor(s->valuedouble);
        } else if (cJSON_IsNull(s) && r->hat_bereich) {
            // nicht gesetzt (protokoll_gen.py erlaubt das nur mit ganzzahligem Bereich), wie regel_ganzzahl() in Python
            r->art = NR_ZAHL;
            r->ohne_standard = true;
            r->standard_z = NAN;
            r->ganzzahl = r->lo == floor(r->lo) && r->hi == floor(r->hi);
        } else {
            r->art = NR_TEXT;
            r->standard_t = cJSON_IsString(s) ? arena_text(v, s->valuestring) : "";
            const char *t = r->standard_t;
            r->zeitformat = strlen(t) == 5 && t[2] == ':' && t[0] >= '0' && t[0] <= '2' && t[1] >= '0' && t[1] <= '9' &&
                            t[3] >= '0' && t[3] <= '5' && t[4] >= '0' && t[4] <= '9';
        }
        r->n_werte = liste(v, cJSON_GetObjectItemCaseSensitive(o, "werte"), r->werte, NV_MAX_LISTE);
        const cJSON *nk = cJSON_GetObjectItemCaseSensitive(o, "nachkomma");
        if (r->art == NR_ZAHL && cJSON_IsNumber(nk) && nk->valuedouble > 0) {
            r->nachkomma = (uint8_t)nk->valuedouble;
            r->ganzzahl = false;
        }
    }
}

static void vps_laden(n_vertrag_t *v, const cJSON *arr)
{
    const cJSON *o;
    cJSON_ArrayForEach(o, arr)
    {
        if (v->n_vps >= NV_MAX_VPS) break;
        nv_vp_t *p = &v->vps[v->n_vps++];
        memset(p, 0, sizeof *p);
        double z = 0;
        zahl(o, "adr", &z);
        p->adr = (uint16_t)z;
        z = 1;
        zahl(o, "wort", &z);
        p->wort = (uint8_t)z;
        p->name = txt(v, o, "name");
        p->um_text = txt(v, o, "umrechnung");
        p->um = umrechnung(p->um_text);
        p->status = txt(v, o, "status");
        p->text = txt(v, o, "text");
        p->richtung = txt(v, o, "richtung");
        p->adr_hex = txt(v, o, "adr_hex");
    }
}

static nv_mtyp_t mtyp_aus(const char *s)
{
    if (!s) return NME_ANDERS;
    if (strcmp(s, "temperatursensor") == 0) return NME_TEMPERATUR;
    if (strcmp(s, "kontaktsensor") == 0) return NME_KONTAKT;
    if (strcmp(s, "ein_aus") == 0) return NME_EIN_AUS;
    if (strcmp(s, "wassermelder") == 0) return NME_WASSERMELDER;
    if (strcmp(s, "energiesensor") == 0) return NME_ENERGIESENSOR;
    return NME_ANDERS;
}

static bool matter_laden(n_vertrag_t *v, const cJSON *m, char *f, size_t fm)
{
    if (!cJSON_IsObject(m)) return true;
    v->matter = true;
    v->matter_stand = txt(v, m, "stand");
    const cJSON *g = cJSON_GetObjectItemCaseSensitive(m, "geraet");
    char *gtext = cJSON_PrintUnformatted(g);
    v->matter_geraet_json = arena_text(v, gtext ? gtext : "null");
    cJSON_free(gtext);
    v->matter_name = txt(v, g, "name");
    v->matter_hersteller = txt(v, g, "hersteller");
    double z;
    if (zahl(g, "vendor_id", &z)) v->vendor_id = (uint16_t)z;
    if (zahl(g, "product_id", &z)) v->product_id = (uint16_t)z;
    v->n_entdeckung = liste(v, cJSON_GetObjectItemCaseSensitive(g, "entdeckung"), v->entdeckung, 4);
    if (zahl(g, "entdeckung_bits", &z)) {
        v->entdeckung_bits = (uint8_t)z;
    } else {
        v->entdeckung_bits = 0;
        for (int i = 0; i < v->n_entdeckung; i++) {
            if (strcmp(v->entdeckung[i], "softap") == 0) v->entdeckung_bits |= 1;
            if (strcmp(v->entdeckung[i], "ble") == 0) v->entdeckung_bits |= 2;
            if (strcmp(v->entdeckung[i], "netzwerk") == 0) v->entdeckung_bits |= 4;
        }
        if (v->n_entdeckung == 0) v->entdeckung_bits = 2;
    }
    const cJSON *t;
    cJSON_ArrayForEach(t, cJSON_GetObjectItemCaseSensitive(m, "typen"))
    {
        if (v->n_mtypen >= NV_MAX_MTYPEN) break;
        nv_mtypinfo_t *mi = &v->mtypen[v->n_mtypen++];
        mi->name = arena_text(v, t->string);
        mi->geraetetyp_hex = txt(v, t, "geraetetyp_hex");
        mi->geraetetyp_name = txt(v, t, "geraetetyp_name");
        mi->cluster_hex = txt(v, t, "cluster_hex");
        mi->cluster_name = txt(v, t, "cluster_name");
        mi->attribut = txt(v, t, "attribut");
        if (zahl(t, "geraetetyp", &z)) mi->geraetetyp = (uint32_t)z;
        if (zahl(t, "cluster", &z)) mi->cluster = (uint32_t)z;
    }
    const cJSON *e;
    cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(m, "endpunkte"))
    {
        if (v->n_endpunkte >= NV_MAX_ENDPUNKTE) break;
        nv_endpunkt_t *p = &v->endpunkte[v->n_endpunkte++];
        memset(p, 0, sizeof *p);
        p->id = zahl(e, "id", &z) ? (int)z : 0;
        p->name = txt(v, e, "name");
        p->typ = txt(v, e, "typ");
        p->mtyp = mtyp_aus(p->typ);
        const char *wid = txt(v, e, "wert");
        rp_wert_t wi = wid ? rp_wert_suchen(wid) : RP_W_ANZAHL;
        if (wi >= RP_W_ANZAHL) return fehler_setzen(f, fm, "Matter-Endpunkt %d: Wert „%s“ unbekannt", p->id, wid ? wid : "?");
        p->wert = (int)wi;
        p->stufe = txt(v, e, "stufe");
        p->geplant = wahr(e, "geplant");
        p->text = txt(v, e, "text");
        const cJSON *gl = cJSON_GetObjectItemCaseSensitive(e, "gleich");
        p->hat_gleich = gl != NULL && !cJSON_IsNull(gl);
        if (p->hat_gleich) p->gleich = lit(v, gl);
        p->ein_absicht = p->aus_absicht = -1;
        for (int r = 0; r < 2; r++) {
            const cJSON *x = cJSON_GetObjectItemCaseSensitive(e, r ? "aus" : "ein");
            if (!cJSON_IsObject(x)) continue;
            const cJSON *art = cJSON_GetObjectItemCaseSensitive(x, "absicht");
            rp_absicht_t ai = cJSON_IsString(art) ? rp_absicht_suchen(art->valuestring) : RP_A_ANZAHL;
            if (ai >= RP_A_ANZAHL) return fehler_setzen(f, fm, "Matter-Endpunkt %d: Absicht unbekannt", p->id);
            const cJSON *w = cJSON_GetObjectItemCaseSensitive(x, "wert");
            bool hat = w != NULL && !cJSON_IsNull(w);
            if (r) {
                p->aus_absicht = (int)ai;
                p->aus_hat_wert = hat;
                if (hat) p->aus_wert = lit(v, w);
            } else {
                p->ein_absicht = (int)ai;
                p->ein_hat_wert = hat;
                if (hat) p->ein_wert = lit(v, w);
            }
        }
        for (int k = 0; k < v->n_endpunkte - 1; k++) {
            if (v->endpunkte[k].id == p->id) return fehler_setzen(f, fm, "Matter-Endpunkt %d doppelt", p->id);
        }
        if (p->id < 1 || p->id > 65534) return fehler_setzen(f, fm, "Matter-Endpunkt %d außerhalb 1…65534", p->id);
    }
    return true;
}

bool n_vertrag_laden(n_vertrag_t *v, const char *json, size_t len, char *f, size_t fm)
{
    memset(v, 0, sizeof *v);
    v->json = json;
    v->json_len = len;
    cJSON *d = cJSON_ParseWithLength(json, len);
    if (!d) return fehler_setzen(f, fm, "Protokoll ist kein gültiges JSON");
    bool ok = false;
    double z;
    v->version = zahl(d, "version", &z) ? (int)z : 0;
    v->stand = txt(v, d, "stand");
    v->art = txt(v, d, "art");
    if (!v->art) v->art = arena_text(v, "echt");
    v->link_version = zahl(d, "link_version", &z) ? (int)z : 1;
    v->n_status_stufen = liste(v, cJSON_GetObjectItemCaseSensitive(d, "status_stufen"), v->status_stufen, NV_MAX_STATUS);
    if (!v->stand) {
        fehler_setzen(f, fm, "Protokoll ohne Stand");
        goto ende;
    }
    if (strcmp(v->stand, RP_VERTRAG_STAND) != 0 && strcmp(v->art, "echt") == 0) {
        fehler_setzen(f, fm, "Protokoll hat Stand %s, protokoll.h %s", v->stand, RP_VERTRAG_STAND);
        goto ende;
    }
    if (v->link_version != RP_LINK_VERSION) {
        fehler_setzen(f, fm, "Protokoll hat Link %d, protokoll.h %d", v->link_version, RP_LINK_VERSION);
        goto ende;
    }
    const cJSON *o;
    cJSON_ArrayForEach(o, cJSON_GetObjectItemCaseSensitive(d, "stufen"))
    {
        if (v->n_stufen >= NV_MAX_STUFEN) break;
        v->stufen[v->n_stufen] = txt(v, o, "id");
        v->stufe_label[v->n_stufen] = txt(v, o, "label");
        v->n_stufen++;
    }
    vps_laden(v, cJSON_GetObjectItemCaseSensitive(d, "vps"));
    if (!werte_laden(v, cJSON_GetObjectItemCaseSensitive(d, "werte"), f, fm)) goto ende;
    if (!absichten_laden(v, cJSON_GetObjectItemCaseSensitive(d, "absichten"), f, fm)) goto ende;
    regeln_laden(v, cJSON_GetObjectItemCaseSensitive(d, "regeln"));
    {
        const cJSON *sw, *liste_sw = cJSON_GetObjectItemCaseSensitive(d, "seitenwechsel_lokal");
        cJSON_ArrayForEach(sw, liste_sw)
        {
            double von, nach;
            if (v->n_seitenwechsel < NV_MAX_SEITENWECHSEL && zahl(sw, "von", &von) && zahl(sw, "nach", &nach)) {
                v->seitenwechsel[v->n_seitenwechsel].von = (int16_t)von;
                v->seitenwechsel[v->n_seitenwechsel].nach = (int16_t)nach;
                v->n_seitenwechsel++;
            }
        }
    }
    cJSON_ArrayForEach(o, cJSON_GetObjectItemCaseSensitive(d, "fehler"))
    {
        if (v->n_fehler >= NV_MAX_FEHLER) break;
        nv_fehler_t *fe = &v->fehler[v->n_fehler++];
        fe->nummer = zahl(o, "nummer", &z) ? (int)z : 0;
        fe->titel = txt(v, o, "titel");
        fe->text = txt(v, o, "text");
        fe->tun = txt(v, o, "tun");
    }
    if (!matter_laden(v, cJSON_GetObjectItemCaseSensitive(d, "matter"), f, fm)) goto ende;
    cJSON_ArrayForEach(o, cJSON_GetObjectItemCaseSensitive(d, "wartung"))
    {
        if (v->n_wartung >= NV_MAX_WARTUNG) break;
        nv_wartung_t *w = &v->wartung[v->n_wartung++];
        w->art = txt(v, o, "art");
        w->label = txt(v, o, "label");
        w->regel = txt(v, o, "regel");
        w->text = txt(v, o, "text");
        const char *g = txt(v, o, "grundlage");
        w->bezuege = g && !strcmp(g, "bezuege");
        const char *s = txt(v, o, "seit"), *fa = txt(v, o, "faellig");
        w->seit = s ? (int)rp_wert_suchen(s) : RP_W_ANZAHL;
        w->faellig = fa ? (int)rp_wert_suchen(fa) : RP_W_ANZAHL;
        if (!w->art || !w->label || !w->regel || w->seit >= RP_W_ANZAHL || w->faellig >= RP_W_ANZAHL) {
            fehler_setzen(f, fm, "Wartung %d: art, label, regel, seit oder faellig fehlt bzw. unbekannt", v->n_wartung);
            goto ende;
        }
    }
    // Umrechnung je Wert aus der VP-Tabelle (wie Vertrag.umrechnung_an)
    for (int i = 0; i < RP_W_ANZAHL; i++) {
        nv_wert_t *w = &v->werte[i];
        if (w->quellart != NQ_VP) continue;
        const nv_vp_t *p = nv_vp_an(v, w->vp, NULL);
        w->um = p ? p->um : NU_DIREKT;
    }
    ok = true;
ende:
    cJSON_Delete(d);
    if (!ok) n_vertrag_frei(v);
    return ok;
}

// ------------------------------------------------------------------ Nachschlagen
int nv_stufe_index(const n_vertrag_t *v, const char *stufe)
{
    if (!stufe) return -1;
    for (int i = 0; i < v->n_stufen; i++)
        if (v->stufen[i] && strcmp(v->stufen[i], stufe) == 0) return i;
    return -1;
}

const char *nv_stufe_label(const n_vertrag_t *v, const char *stufe)
{
    int i = nv_stufe_index(v, stufe);
    return i >= 0 && v->stufe_label[i] ? v->stufe_label[i] : "";
}

const nv_regel_t *nv_regel(const n_vertrag_t *v, const char *id, int *index)
{
    for (int i = 0; i < v->n_regeln; i++) {
        if (v->regeln[i].id && strcmp(v->regeln[i].id, id) == 0) {
            if (index) *index = i;
            return &v->regeln[i];
        }
    }
    return NULL;
}

const nv_fehler_t *nv_fehler(const n_vertrag_t *v, int nummer)
{
    for (int i = 0; i < v->n_fehler; i++)
        if (v->fehler[i].nummer == nummer) return &v->fehler[i];
    return NULL;
}

const nv_vp_t *nv_vp_an(const n_vertrag_t *v, uint16_t adr, int *wortindex)
{
    for (int i = 0; i < v->n_vps; i++) {
        const nv_vp_t *p = &v->vps[i];
        if (adr >= p->adr && adr < p->adr + p->wort) {
            if (wortindex) *wortindex = adr - p->adr;
            return p;
        }
    }
    return NULL;
}

bool nv_verwertbar_status(rp_status_t s)
{
    return s == RP_ST_WAHRSCHEINLICH || s == RP_ST_BELEGT;
}

bool nv_verwertbar(const n_vertrag_t *v, int wert)
{
    return wert >= 0 && wert < RP_W_ANZAHL && nv_verwertbar_status(v->werte[wert].status);
}

const char *nv_status_text(rp_status_t s)
{
    return s < RP_ST_ANZAHL ? rp_status_namen[s] : "offen";
}

int nv_absicht_index(const n_vertrag_t *v, const char *art)
{
    if (!art) return -1;
    for (int i = 0; i < RP_A_ANZAHL; i++)
        if (v->absichten[i].art && strcmp(v->absichten[i].art, art) == 0) return i;
    return -1;
}

bool nv_quelle_erlaubt(const nv_absicht_t *a, const char *quelle)
{
    for (int i = 0; i < a->n_quellen; i++)
        if (strcmp(a->quellen[i], quelle) == 0) return true;
    return false;
}

const nv_mtypinfo_t *nv_mtyp(const n_vertrag_t *v, const char *name)
{
    for (int i = 0; i < v->n_mtypen; i++)
        if (name && strcmp(v->mtypen[i].name, name) == 0) return &v->mtypen[i];
    return NULL;
}
