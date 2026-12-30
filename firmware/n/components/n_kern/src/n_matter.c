// Matter-Teil von N, C-Übertragung von werkzeuge/simulator/matter.py und den Matter-Teilen von kern.py:
// Kopplungscodes (manueller Code, QR-Nutzlast), Regel „Endpunkt aktiv/wartet“, Antwort für
// GET /api/v1/matter und Befehle eines Controllers. Die Anbindung an esp-matter liegt in main/.
//
// Unterschiede zum Simulator (Absicht, nicht Versehen):
//  - Der Passcode wird nie einzeln ausgegeben. QR-Nutzlast und manueller Code stehen immer in der
//    Antwort, gekoppelt oder nicht („Immer!“, keine BOOT-Taste, nichts ausblenden).
//    Das Kopplungsfenster öffnet POST /api/v1/matter {"aktion":"kopplung_starten"} aus der Oberfläche.
//  - "simulator": false, "demo": false (eigene Kopplungsdaten je Gerät im NVS).
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "n_intern.h"

#define MAX_CONTROLLER 5   // CONFIG_ESP_MATTER_MAX_FABRICS / CHIP_CONFIG_MAX_FABRICS (sdkconfig.defaults)

// ------------------------------------------------------------------ Kodierung (Core-Spez. 5.1)
static const char BASE38[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-.";

static const uint8_t VH_D[10][10] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, {1, 2, 3, 4, 0, 6, 7, 8, 9, 5}, {2, 3, 4, 0, 1, 7, 8, 9, 5, 6},
    {3, 4, 0, 1, 2, 8, 9, 5, 6, 7}, {4, 0, 1, 2, 3, 9, 5, 6, 7, 8}, {5, 9, 8, 7, 6, 0, 4, 3, 2, 1},
    {6, 5, 9, 8, 7, 1, 0, 4, 3, 2}, {7, 6, 5, 9, 8, 2, 1, 0, 4, 3}, {8, 7, 6, 5, 9, 3, 2, 1, 0, 4},
    {9, 8, 7, 6, 5, 4, 3, 2, 1, 0},
};
static const uint8_t VH_P[8][10] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, {1, 5, 7, 6, 2, 8, 3, 0, 9, 4}, {5, 8, 0, 3, 7, 9, 6, 1, 4, 2},
    {8, 9, 1, 6, 0, 4, 3, 5, 2, 7}, {9, 4, 5, 3, 1, 2, 6, 8, 7, 0}, {4, 2, 8, 6, 5, 7, 3, 9, 0, 1},
    {2, 7, 9, 3, 8, 0, 6, 4, 1, 5}, {7, 0, 4, 6, 9, 1, 3, 2, 5, 8},
};
static const uint8_t VH_INV[10] = {0, 4, 3, 2, 1, 5, 6, 7, 8, 9};

char nm_verhoeff_pruefziffer(const char *ziffern)
{
    int c = 0;
    size_t n = strlen(ziffern);
    for (size_t i = 0; i < n; i++) {
        int z = ziffern[n - 1 - i] - '0';
        if (z < 0 || z > 9) return '?';
        c = VH_D[c][VH_P[(i + 1) % 8][z]];
    }
    return (char)('0' + VH_INV[c]);
}

bool nm_passcode_gueltig(uint32_t p)
{
    static const uint32_t verboten[] = {0,        11111111, 22222222, 33333333, 44444444, 55555555,
                                        66666666, 77777777, 88888888, 99999999, 12345678, 87654321};
    if (p < 1 || p > 99999998) return false;
    for (size_t i = 0; i < sizeof verboten / sizeof verboten[0]; i++)
        if (p == verboten[i]) return false;
    return true;
}

bool nm_manueller_code(uint16_t diskriminator, uint32_t passcode, char aus[12])
{
    aus[0] = 0;
    if (diskriminator > 0xFFF || !nm_passcode_gueltig(passcode)) return false;
    unsigned kurz = (diskriminator >> 8) & 0xF;
    unsigned s1 = kurz >> 2;
    unsigned s2 = ((kurz & 0x3) << 14) | (passcode & 0x3FFF);
    unsigned s3 = (unsigned)(passcode >> 14);
    char t[32];
    int n = snprintf(t, sizeof t, "%u%05u%04u", s1, s2, s3);
    if (n != 10) return false;
    memcpy(aus, t, 10);
    aus[10] = nm_verhoeff_pruefziffer(t);
    aus[11] = 0;
    return true;
}

void nm_manueller_code_lesbar(const char *code, char *aus, size_t max)
{
    size_t n = strlen(code);
    if (n == 11 && max >= 14) {
        snprintf(aus, max, "%.4s-%.3s-%.4s", code, code + 4, code + 7);
    } else if (n == 21 && max >= 26) {
        snprintf(aus, max, "%.4s-%.3s-%.4s-%.5s-%.5s", code, code + 4, code + 7, code + 11, code + 16);
    } else {
        n_kopieren(aus, max, code);
    }
}

static void bits_setzen(uint8_t *b, int *pos, uint32_t x, int n)
{
    for (int i = 0; i < n; i++, (*pos)++)
        if ((x >> i) & 1u) b[*pos / 8] |= (uint8_t)(1u << (*pos % 8));
}

bool nm_qr_nutzlast(uint16_t vendor_id, uint16_t product_id, uint16_t diskriminator, uint32_t passcode,
                    uint8_t entdeckung, char *aus, size_t max)
{
    if (max) aus[0] = 0;
    if (diskriminator > 0xFFF || !nm_passcode_gueltig(passcode) || max < 23) return false;
    // 88 Bit ab dem niederwertigsten: Version 3 · VID 16 · PID 16 · Ablauf 2 · Entdeckung 8 ·
    // Discriminator 12 · Passcode 27 · Auffüllung 4
    uint8_t b[11];
    memset(b, 0, sizeof b);
    int pos = 0;
    bits_setzen(b, &pos, 0, 3);
    bits_setzen(b, &pos, vendor_id, 16);
    bits_setzen(b, &pos, product_id, 16);
    bits_setzen(b, &pos, 0, 2);
    bits_setzen(b, &pos, entdeckung, 8);
    bits_setzen(b, &pos, diskriminator, 12);
    bits_setzen(b, &pos, passcode, 27);
    bits_setzen(b, &pos, 0, 4);
    char *o = aus;
    memcpy(o, "MT:", 3);
    o += 3;
    for (int i = 0; i < 11; i += 3) {
        int n = 11 - i < 3 ? 11 - i : 3;
        uint32_t v = 0;
        for (int k = n - 1; k >= 0; k--) v = (v << 8) | b[i + k];
        int zeichen = n == 1 ? 2 : n == 2 ? 4 : 5;
        for (int c = 0; c < zeichen; c++) {
            *o++ = BASE38[v % 38];
            v /= 38;
        }
    }
    *o = 0;
    return true;
}

// ------------------------------------------------------------------ Endpunkte
static const nv_endpunkt_t *endpunkt(const n_kern_t *k, int id)
{
    for (int i = 0; i < k->v.n_endpunkte; i++)
        if (k->v.endpunkte[i].id == id) return &k->v.endpunkte[i];
    return NULL;
}

static void wert_grund(const n_kern_t *k, int wid, char *grund, size_t max)
{
    const nv_wert_t *w = &k->v.werte[wid];
    const char *label = w->label ? w->label : w->id;
    rp_status_t st = w->status;
    if (st == RP_ST_GEPLANT) {
        snprintf(grund, max, "%s: %s", label, w->hinweis && w->hinweis[0] ? w->hinweis : "kommt später");
    } else if (st == RP_ST_OFFEN) {
        snprintf(grund, max, "%s: noch unbekannt", label);
    } else if (st == RP_ST_HYPOTHESE) {
        snprintf(grund, max, "%s: noch nicht belegt", label);
    } else {
        snprintf(grund, max, "%s: Status %s", label, nv_status_text(st));
    }
}

// Regel aktiv/wartet (Kopf von protokoll.yaml): geplant, Status des Werts, bei ein_aus die
// Absichten grundsätzlich (§7 Quelle und Weg, Quelle matter). Keine Stufen-Sperre.
bool nm_lage(n_kern_t *k, const nv_endpunkt_t *e, char *grund, size_t max)
{
    if (max) grund[0] = 0;
    if (e->geplant) {
        if (e->text && e->text[0]) snprintf(grund, max, "geplant: %s", e->text);
        else n_kopieren(grund, max, "geplant");
        return false;
    }
    if (!nv_verwertbar_status(k->v.werte[e->wert].status)) {
        wert_grund(k, e->wert, grund, max);
        return false;
    }
    if (e->mtyp == NME_EIN_AUS) {
        for (int r = 0; r < 2; r++) {
            int art = r ? e->aus_absicht : e->ein_absicht;
            char g[240];
            if (art >= 0 && !na_grundsaetzlich(k, art, "matter", g, sizeof g)) {
                snprintf(grund, max, "%s: %s", k->v.absichten[art].label, g);
                return false;
            }
        }
    }
    return true;
}

bool n_kern_matter_anlegen(const n_kern_t *k, int endpunkt_id)
{
    const nv_endpunkt_t *e = endpunkt(k, endpunkt_id);
    // Der Wassermelder gehört zum Lecksensor der Ersatzplatine. Die Originalplatine hat ihn nur auf Wunsch (ab 1.21, bei Festwasser), dort
    // stünde er sonst bei fast allen dauerhaft auf „trocken“
    if (e && e->mtyp == NME_WASSERMELDER && !nrk_ersatz(k)) return false;
    // Der Energiesensor misst den Gesamtstrom (U14) der Ersatzplatine: auf der Originalplatine gibt es keine Quelle
    if (e && e->mtyp == NME_ENERGIESENSOR && !nrk_ersatz(k)) return false;
    return e && !e->geplant;
}

void n_kern_matter_name(const n_kern_t *k, int endpunkt_id, char aus[N_MATTER_NAME_ZEICHEN + 1])
{
    const nv_endpunkt_t *e = endpunkt(k, endpunkt_id);
    n_kopieren(aus, N_MATTER_NAME_ZEICHEN + 1, endpunkt_id == N_MATTER_MUEHLE ? "Mühle" : e ? e->name : NULL);
}

bool n_kern_matter_name_schreiben(const char *gespeichert, int steuerungen)
{
    return steuerungen == 0 || !gespeichert || !gespeichert[0];
}

n_uid_t n_kern_matter_geraet(const n_uid_speicher_t *sp, const uint8_t chip[6], uint8_t geraet[8])
{
    const int lage = sp ? sp->lesen(sp->ctx, geraet) : N_UID_UNLESBAR;
    if (lage == N_UID_DA) return N_UID_GELADEN;
    uint64_t h = 0xCBF29CE484222325u;                        // FNV-1a, mit Zusatz, damit die Seriennummer nicht dasteht
    for (const char *z = "R58-UniqueID"; *z; z++) h = (h ^ (uint8_t)*z) * 0x100000001B3u;
    for (int i = 0; i < 6; i++) h = (h ^ chip[i]) * 0x100000001B3u;
    for (int i = 0; i < 8; i++) geraet[i] = (uint8_t)(h >> (56 - 8 * i));
    if (lage != N_UID_FEHLT) return N_UID_OHNE_SPEICHER;
    return sp->speichern(sp->ctx, geraet) ? N_UID_NEU : N_UID_NICHT_GESPEICHERT;
}

void n_kern_matter_uid(const uint8_t geraet[8], int endpunkt_id, char aus[N_MATTER_NAME_ZEICHEN + 1])
{
    int n = snprintf(aus, N_MATTER_NAME_ZEICHEN + 1, "R58-");
    for (int i = 0; i < 8; i++) n += snprintf(aus + n, (size_t)(N_MATTER_NAME_ZEICHEN + 1 - n), "%02x", geraet[i]);
    snprintf(aus + n, (size_t)(N_MATTER_NAME_ZEICHEN + 1 - n), "-%u", (unsigned)(uint16_t)endpunkt_id);
}

// Name einer Steuerung für die Oberflächen: ihr Label, sonst die Firma nach der Herstellernummer (CSA Distributed Compliance
// Ledger, on.dcl.csa-iot.org/dcl/vendorinfo/vendors), sonst ihre Nummer. Apple Home setzt kein Label und koppelt zusätzlich
// den iCloud-Schlüsselbund.
static const char *steuerung_name(const n_controller_t *c, char *puffer, size_t max)
{
    static const struct {
        int32_t nummer;
        const char *name;
    } firmen[] = {
        {0x1349, "Apple Home"},     {0x1384, "iCloud-Schlüsselbund"}, {0x6006, "Google Home"},
        {0x1217, "Amazon Alexa"},   {0x110A, "Samsung SmartThings"},  {0x134B, "Home Assistant"},
    };
    if (c->label[0]) return c->label;
    for (size_t i = 0; i < sizeof firmen / sizeof firmen[0]; i++)
        if (firmen[i].nummer == c->vendor_id) return firmen[i].name;
    snprintf(puffer, max, "Controller %u", (unsigned)c->fabric_index);
    return puffer;
}

// Wert, wie ihn der Endpunkt meldet: Temperatur in 0,01 °C, Energiesensor Leistung in mW, sonst wert == gleich (Standard true)
static bool matter_wert(const n_kern_t *k, const nv_endpunkt_t *e, int32_t *zahl, bool *b)
{
    if (!nv_verwertbar_status(k->v.werte[e->wert].status)) return false;
    if (e->mtyp == NME_ENERGIESENSOR) {
        // Leistung = Gesamtstrom × 230 V Nennspannung (abgeleitet), bei offenem Hauptrelais 0, siehe n_diag.c
        int64_t mw, mwh;
        if (!ndg_energie(k, &mw, &mwh) || mw == INT64_MIN) return false;
        *zahl = (int32_t)mw;   // uint16 mA × 230 V ≤ 15,1 Mio. mW, passt in int32
        return true;
    }
    const n_wert_t *x = &k->wert[e->wert];
    if (x->art == NW_NULL) return false;
    if (e->mtyp == NME_TEMPERATUR) {
        double f = x->art == NW_ZAHL ? x->z : x->art == NW_BOOL ? (x->b ? 1.0 : 0.0) : NAN;
        if (isnan(f)) return false;
        *zahl = (int32_t)rint(f * 100.0);  // Python round(): halbe Werte zur geraden Zahl
        return true;
    }
    n_wert_t g = e->hat_gleich ? nl_wert(&e->gleich) : nw_bool(true);
    *b = nw_gleich(x, &g);
    return true;
}

bool n_kern_matter_wert(n_kern_t *k, int endpunkt_id, int32_t *zahl, bool *b)
{
    const nv_endpunkt_t *e = endpunkt(k, endpunkt_id);
    return e && matter_wert(k, e, zahl, b);
}

bool n_kern_matter_ruhe(const n_kern_t *k, int endpunkt_id)
{
    const nv_endpunkt_t *e = endpunkt(k, endpunkt_id);
    return e && e->mtyp == NME_KONTAKT && e->hat_gleich && e->gleich.art == NW_BOOL && !e->gleich.b;
}

bool n_kern_matter_energie(n_kern_t *k, int endpunkt_id, int64_t *energie_mwh)
{
    const nv_endpunkt_t *e = endpunkt(k, endpunkt_id);
    int64_t mw;
    return e && e->mtyp == NME_ENERGIESENSOR && !e->geplant && nv_verwertbar_status(k->v.werte[e->wert].status) &&
           ndg_energie(k, &mw, energie_mwh);
}

// ------------------------------------------------------------------ Antworten
void nm_kurz_json(n_kern_t *k, n_json_t *j)
{
    nj_obj(j);
    nj_kb(j, "gekoppelt", k->n_controller > 0);
    nj_ki(j, "controller", k->n_controller);
    nj_obj_ende(j);
}

static void lit_json(n_json_t *j, const n_lit_t *l)
{
    switch (l->art) {
    case NW_BOOL: nj_bool(j, l->b); break;
    case NW_ZAHL: nj_zahl(j, l->z); break;
    case NW_TEXT: nj_str(j, l->t); break;
    default: nj_null(j);
    }
}

static void kopplung_json(n_kern_t *k, n_json_t *j)
{
    // Ohne Bluetooth findet ein Controller das Gerät nur im WLAN
    const uint8_t entdeckung = n_kern_bluetooth_aus(k) ? 4 : k->v.entdeckung_bits;
    nj_obj(j);
    char manuell[12] = "", lesbar[32] = "", qr[32] = "";
    bool frei = k->kopplungsdaten &&
                nm_manueller_code(k->diskriminator, k->passcode, manuell) &&
                nm_qr_nutzlast(k->v.vendor_id, k->v.product_id, k->diskriminator, k->passcode, entdeckung,
                               qr, sizeof qr);
    if (frei) {
        nm_manueller_code_lesbar(manuell, lesbar, sizeof lesbar);
        nj_ks(j, "manuell", manuell);
        nj_ks(j, "manuell_lesbar", lesbar);
        nj_ks(j, "qr", qr);
    } else {
        // Gesperrt: kein Code, kein QR. Die Seite zeigt den Hinweis an der Stelle des Codes.
        nj_kn(j, "manuell");
        nj_ks(j, "manuell_lesbar", k->kopplungsdaten ? "BOOT-Taste am ESP drücken" : "Kopplungsdaten fehlen");
        nj_ks(j, "qr", "");
    }
    if (k->kopplungsdaten) nj_ki(j, "diskriminator", k->diskriminator);
    else nj_kn(j, "diskriminator");
    nj_key(j, "entdeckung");
    nj_arr(j);
    if (entdeckung == 4) nj_str(j, "netzwerk");
    for (int i = 0; entdeckung != 4 && i < k->v.n_entdeckung; i++) nj_str(j, k->v.entdeckung[i]);
    nj_arr_ende(j);
    nj_kb(j, "demo", false);
    nj_kb(j, "gesperrt", !frei);
    nj_obj_ende(j);
}

static void endpunkt_json(n_kern_t *k, const nv_endpunkt_t *e, n_json_t *j)
{
    const nv_wert_t *w = &k->v.werte[e->wert];
    const nv_mtypinfo_t *t = nv_mtyp(&k->v, e->typ);
    char grund[280];
    bool aktiv = nm_lage(k, e, grund, sizeof grund);
    bool verwertbar = nv_verwertbar_status(w->status);
    nj_obj(j);
    nj_ki(j, "id", e->id);
    nj_ks(j, "name", e->name);
    nj_ks(j, "typ", e->typ);
    nj_ks(j, "stufe", e->stufe);
    nj_kb(j, "geplant", e->geplant);
    nj_ks(j, "geraetetyp", t ? t->geraetetyp_hex : NULL);
    nj_ks(j, "geraetetyp_name", t ? t->geraetetyp_name : NULL);
    nj_ks(j, "cluster", t ? t->cluster_hex : NULL);
    nj_ks(j, "cluster_name", t ? t->cluster_name : NULL);
    nj_ks(j, "attribut", t ? t->attribut : NULL);
    nj_ks(j, "wert_id", w->id);
    nj_ks(j, "wert_status", nv_status_text(w->status));
    nj_key(j, "wert");
    if (verwertbar) nk_wert_json(k, j, &k->wert[e->wert], e->wert);
    else nj_null(j);
    nj_ks(j, "einheit", w->einheit);
    nj_key(j, "matter_wert");
    int32_t z = 0;
    bool b = false;
    if (!matter_wert(k, e, &z, &b)) nj_null(j);
    else if (e->mtyp == NME_TEMPERATUR || e->mtyp == NME_ENERGIESENSOR) nj_int(j, z);
    else nj_bool(j, b);
    nj_ks(j, "zustand", aktiv ? "aktiv" : "wartet");
    nj_ks(j, "grund", aktiv ? NULL : grund);
    nj_ks(j, "text", e->text);
    if (e->mtyp != NME_TEMPERATUR && e->mtyp != NME_ENERGIESENSOR) {
        nj_key(j, "gleich");
        if (e->hat_gleich) lit_json(j, &e->gleich);
        else nj_null(j);
    }
    if (e->mtyp == NME_EIN_AUS && !e->geplant) {
        const char *zustand = nk_zustand_text(k);
        nj_key(j, "befehle");
        nj_obj(j);
        for (int r = 0; r < 2; r++) {
            int art = r ? e->aus_absicht : e->ein_absicht;
            bool hat = r ? e->aus_hat_wert : e->ein_hat_wert;
            const n_lit_t *lw = r ? &e->aus_wert : &e->ein_wert;
            char g[200];
            bool ok = art >= 0 && na_verfuegbarkeit(k, art, "matter", zustand, g, sizeof g);
            nj_key(j, r ? "aus" : "ein");
            nj_obj(j);
            nj_ks(j, "absicht", art >= 0 ? k->v.absichten[art].art : NULL);
            nj_key(j, "wert");
            if (hat) lit_json(j, lw);
            else nj_null(j);
            nj_kb(j, "verfuegbar", ok);
            nj_ks(j, "grund", ok ? NULL : g);
            nj_obj_ende(j);
        }
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
}

void n_kern_matter_muehle(n_kern_t *k, uint8_t stand)
{
    // 4 = nichts Neues: Der letzte Stand bleibt, solange einer da ist
    if (stand != 4 || !k->matter_muehle) k->matter_muehle = stand;
}

static void muehle_json(n_kern_t *k, n_json_t *j)
{
    const nv_mtypinfo_t *t = nv_mtyp(&k->v, "ein_aus");
    const uint8_t s = k->matter_muehle;
    char name[N_MATTER_NAME_ZEICHEN + 1];
    n_kern_matter_name(k, N_MATTER_MUEHLE, name);
    nj_obj(j);
    nj_ki(j, "id", N_MATTER_MUEHLE);
    nj_ks(j, "name", name);
    nj_ks(j, "typ", "ein_aus");
    nj_kn(j, "stufe");
    nj_kb(j, "geplant", false);
    nj_ks(j, "geraetetyp", t ? t->geraetetyp_hex : NULL);
    nj_ks(j, "geraetetyp_name", t ? t->geraetetyp_name : NULL);
    nj_ks(j, "cluster", t ? t->cluster_hex : NULL);
    nj_ks(j, "cluster_name", t ? t->cluster_name : NULL);
    nj_ks(j, "attribut", t ? t->attribut : NULL);
    nj_ks(j, "wert_id", "muehle");
    nj_ks(j, "wert_status", nv_status_text(RP_ST_BELEGT));
    for (int i = 0; i < 2; i++) {
        nj_key(j, i ? "matter_wert" : "wert");
        if (s == 1 || s == 2) nj_bool(j, s == 2);
        else nj_null(j);
    }
    nj_kn(j, "einheit");
    nj_ks(j, "zustand", s == 3 ? "wartet" : "aktiv");
    nj_ks(j, "grund", s == 3 ? "antwortet nicht" : NULL);
    nj_kn(j, "text");
    nj_kb(j, "gleich", true);
    nj_obj_ende(j);
}

void nm_info_json(n_kern_t *k, n_json_t *j)
{
    nj_obj(j);
    nj_ks(j, "stand", k->v.matter_stand);
    nj_kb(j, "simulator", false);
    nj_kb(j, "gekoppelt", k->n_controller > 0);
    nj_kb(j, "kopplungsbereit", k->n_controller == 0);
    nj_ki(j, "controller_anzahl", k->n_controller);
    nj_ki(j, "max_controller", MAX_CONTROLLER);
    nj_key(j, "geraet");
    nj_roh(j, k->v.matter_geraet_json ? k->v.matter_geraet_json : "null");
    nj_key(j, "kopplung");
    kopplung_json(k, j);
    nj_key(j, "controller");
    nj_arr(j);
    for (int i = 0; i < k->n_controller; i++) {
        const n_controller_t *c = &k->controller[i];
        nj_obj(j);
        nj_ki(j, "fabric_index", c->fabric_index);
        nj_ks(j, "label", c->label);
        char nummer[24];
        nj_ks(j, "name", steuerung_name(c, nummer, sizeof nummer));
        if (c->vendor_id >= 0) nj_ki(j, "vendor_id", c->vendor_id);
        else nj_kn(j, "vendor_id");
        nj_kms(j, "seit_ms", c->seit_ms == N_KEINE ? -1 : c->seit_ms);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
    nj_key(j, "endpunkte");
    nj_arr(j);
    for (int i = 0; i < k->v.n_endpunkte; i++) endpunkt_json(k, &k->v.endpunkte[i], j);
    if (k->matter_muehle) muehle_json(k, j);
    nj_arr_ende(j);
    nj_obj_ende(j);
}

// ------------------------------------------------------------------ Befehle (kern.py matter_befehl)
uint32_t n_kern_matter_gescheitert(const n_kern_t *k) { return k->matter_gescheitert; }

int n_kern_matter_befehl(n_kern_t *k, int endpunkt_id, bool an, char *grund, size_t grund_max)
{
    if (grund_max) grund[0] = 0;
    if (!k->v.matter) {
        n_kopieren(grund, grund_max, "Matter ist nicht eingerichtet");
        return 404;
    }
    const nv_endpunkt_t *e = endpunkt(k, endpunkt_id);
    if (!e) {
        snprintf(grund, grund_max, "Matter-Endpunkt %d gibt es nicht", endpunkt_id);
        return 404;
    }
    if (e->mtyp != NME_EIN_AUS) {
        snprintf(grund, grund_max, "Endpunkt %d (%s) ist kein Ein/Aus-Endpunkt", e->id, e->name ? e->name : "?");
        return 400;
    }
    char g[280];
    if (!nm_lage(k, e, g, sizeof g)) {
        snprintf(grund, grund_max, "Endpunkt %s wartet: %s", e->name ? e->name : "?", g);
        return 409;
    }
    int art = an ? e->ein_absicht : e->aus_absicht;
    bool hat = an ? e->ein_hat_wert : e->aus_hat_wert;
    n_wert_t wert = hat ? nl_wert(an ? &e->ein_wert : &e->aus_wert) : nw_null();
    const na_eintrag_t *eintrag = NULL;
    const char *code = NULL;
    int status = nk_absicht(k, k->v.absichten[art].art, &wert, "matter", grund, grund_max, &code, &eintrag);
    if (status == 202 && eintrag) snprintf(grund, grund_max, "Absicht %u angenommen", (unsigned)eintrag->id);
    return status;
}
