// Rahmen für display_test.mjs: füttert n_shots.c (den Code des Moduls) mit den Daten eines Zustands der Demo und gibt die
// Worte aus, je Zeile „VP Wert“. Die Daten erzeugt der Test als faelle.h.
#include "n_shots.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t id, bestes;
    const char *name;
    int kaffee, vorbr, vorbr_ms, pause_ms, von, bis, dosis, ausbeute, ende;
} rz_t;
typedef struct { uint32_t nr; int tag, monat, stunde, minute, dauer, kaffee, sterne, dg, dosis, hinweis; } sh_t;
typedef struct {
    int sprache, fahrenheit, taste, ziel_von, ziel_bis, verlauf, blatt, rezept, shot, meldung, anw, manuell;
    uint32_t aktiv, standard;
    uint16_t feld[5];
    const rz_t *rz;
    int n_rz;
    const sh_t *sh;
    int n_sh;
    int bezug;                          // Seite 3: 0 noch nicht, 1 läuft, 2 vorbei
    nsh_waage_t waage;
    nsh_stellen_t stellen;
    int frage;                          // auf „Löschen“ steht „Wirklich?“
    int gesenkt;                        // am Ende: Der Test der Demo füllt der Reihe nach
    int offen;                          // Seite 59 „Dosis“ steht: In den Worten von „Shot“ stehen ihre
    nsh_dosis_t dosis;
    int start;                          // „Start“ auf der Hauptseite
} fall_t;

#include "faelle.h"

static const fall_t *F;

static const rz_t *finde_rz(uint32_t id)
{
    for (int i = 0; i < F->n_rz; i++)
        if (F->rz[i].id == id) return &F->rz[i];
    return NULL;
}

static int liste(void *ctx, bool verlauf, int ab, nsh_zeile_t out[NSH_ZEILEN])
{
    (void)ctx;
    const int vor = verlauf || finde_rz(F->aktiv) ? 0 : 1;              // oben „Ohne Rezept“, wie nrz_shots_liste
    const int n = verlauf ? (F->n_sh < 10 ? F->n_sh : 10) : F->n_rz + vor;    // Verlauf: die zehn neuesten
    for (int i = 0; i < NSH_ZEILEN && ab + i < n; i++) {
        nsh_zeile_t *z = &out[i];
        if (verlauf) {
            const sh_t *x = &F->sh[ab + i];
            z->id = x->nr, z->uhr = true, z->tag = (uint8_t)x->tag, z->monat = (uint8_t)x->monat, z->stunde = (uint8_t)x->stunde;
            z->minute = (uint8_t)x->minute, z->dauer_s = (uint16_t)x->dauer, z->sterne = (uint8_t)x->sterne, z->dg = (uint16_t)x->dg;
        } else if (ab + i < vor) {
            z->id = NSH_OHNE_REZEPT, z->aktiv = true;
        } else {
            const rz_t *r = &F->rz[ab + i - vor];
            z->id = r->id, z->aktiv = r->id == F->aktiv, z->standard = r->id == F->standard;
            snprintf(z->name, sizeof z->name, "%s", r->name);
        }
    }
    return n;
}

static bool rezept(void *ctx, uint32_t id, nsh_rezept_t *o)
{
    (void)ctx;
    const rz_t *r = finde_rz(id ? id : F->aktiv);
    if (!r && id) return false;
    if (!r) {                           // ohne Rezept: was die Maschine gerade tut, wie cb_sh_rezept
        const uint16_t *w = F->stellen.w;
        *o = (nsh_rezept_t){.aktiv = true, .kaffee = (uint8_t)w[NSH_W_KAFFEE], .vorbr = w[NSH_W_VORBR] ? 2 : 1, .vorbr_ms = w[NSH_W_VORBR],
                            .pause_ms = w[NSH_W_PAUSE], .von = (uint8_t)w[NSH_W_VON], .bis = (uint8_t)w[NSH_W_BIS], .dosis = w[NSH_W_DOSIS],
                            .ausbeute = w[NSH_W_AUSBEUTE], .ende_art = F->stellen.ende_art};
        return true;
    }
    o->id = r->id, o->ende_art = (uint8_t)r->ende;
    snprintf(o->name, sizeof o->name, "%s", r->name);
    o->kaffee = (uint8_t)r->kaffee, o->vorbr = (uint8_t)r->vorbr, o->vorbr_ms = (uint16_t)r->vorbr_ms, o->pause_ms = (uint16_t)r->pause_ms;
    o->von = (uint8_t)r->von, o->bis = (uint8_t)r->bis, o->dosis = (uint16_t)r->dosis, o->ausbeute = (uint16_t)r->ausbeute;
    o->aktiv = r->id == F->aktiv, o->standard = r->id == F->standard;
    return true;
}

static bool shot(void *ctx, uint32_t nr, nsh_shot_t *o)
{
    (void)ctx;
    for (int i = 0; i < F->n_sh; i++) {
        const sh_t *x = &F->sh[i];
        if (x->nr != nr) continue;
        o->uhr = true, o->tag = (uint8_t)x->tag, o->monat = (uint8_t)x->monat, o->stunde = (uint8_t)x->stunde, o->minute = (uint8_t)x->minute;
        o->dauer_s = (uint16_t)x->dauer, o->kaffee = (uint8_t)x->kaffee, o->sterne = (uint8_t)x->sterne;
        o->dg = (uint16_t)x->dg, o->dosis_dg = (uint16_t)x->dosis, o->hinweis = (uint8_t)x->hinweis;
        for (int k = 0; k < F->n_rz; k++)
            if (F->rz[k].bestes == nr) snprintf(o->gespeichert, sizeof o->gespeichert, "%s", F->rz[k].name);
        return true;
    }
    return false;
}

static void aus(int fall, int vp, const uint16_t *w, int n)
{
    for (int i = 0; i < n; i++) printf("%d %d %u\n", fall, vp + i, (unsigned)w[i]);
}

int main(void)
{
    static const nsh_anbindung_t A = {.liste = liste, .rezept = rezept, .shot = shot};
    for (int i = 0; i < (int)(sizeof FAELLE / sizeof *FAELLE); i++) {
        F = &FAELLE[i];
        nsh_lage_t l = {.da = true, .echt = true, .voll = F->n_rz >= 20, .sprache = (uint8_t)F->sprache, .fahrenheit = F->fahrenheit, .taste = F->taste, .gesenkt = F->gesenkt,
                        .ziel_von = (uint8_t)F->ziel_von, .ziel_bis = (uint8_t)F->ziel_bis, .anw_id = (uint32_t)F->rezept,
                        .anw = (uint8_t)F->anw, .stellen = F->stellen, .dosis = F->dosis, .brauen = {.start = F->start}};
        static nsh_t s;
        memset(&s, 0, sizeof s);
        s.verlauf = F->verlauf, s.blatt = (uint8_t)F->blatt, s.rezept = (uint32_t)F->rezept, s.shot = (uint32_t)F->shot;
        s.meldung = (uint8_t)F->meldung;
        s.frage_ms = F->frage ? 900 : 0;
        const struct nsh_umgebung u = {&A, &l, 1000, F->frage ? NSH_S_REZEPT : NSH_S_LISTE};
        nsh_takt(&s, &u);
        uint16_t w[64];
        for (int b = 0; b < NSH_B_SCHALTER; b++) {
            const int k = b < NSH_B_REZEPT ? b : b < NSH_B_SHOT ? b - NSH_B_REZEPT : b - NSH_B_SHOT;
            const int vp = b < NSH_B_REZEPT ? NSH_VP_LISTE : b < NSH_B_SHOT ? NSH_VP_REZEPT : NSH_VP_SHOT;
            nsh_werte(&s, &l, (nsh_block_t)b, w);
            aus(i, NSH_G_VP(vp, k), w, k ? 30 : 32);
        }
        memset(w, 0, sizeof w);      // wie n_anzeige.c: die Blöcke kommen leer an
        nsh_werte(&s, &l, NSH_B_SCHALTER, w), aus(i, NSH_VP_SCHALTER, w, 2);
        nsh_werte(&s, &l, NSH_B_STERNE, w), aus(i, NSH_VP_STERNE, w, 5);
        nsh_werte(&s, &l, NSH_B_ZIEL, w), aus(i, NSH_VP_ZIEL, w, NSH_WORTE_ZIEL);
        memset(w, 0, sizeof w);
        nsh_werte(&s, &l, NSH_B_LEISTE, w), aus(i, NSH_VP_LEISTE, w, NSH_WORTE_LEISTE);
        memset(w, 0, sizeof w);
        nsh_werte(&s, &l, NSH_B_KNOEPFE, w), aus(i, NSH_VP_KNOEPFE, w, NSH_WORTE_KNOEPFE);
        memset(w, 0, sizeof w);
        nsh_werte(&s, &l, NSH_B_NEU, w), aus(i, NSH_VP_NEU, w, NSH_WORTE_NEU);
        // Der Bezug mit Waage in einem eigenen Lauf: erst läuft er, dann ist er vorbei
        static nsh_t z;
        memset(&z, 0, sizeof z);
        l.waage = F->waage;
        const struct nsh_umgebung v = {&A, &l, 1000, F->bezug ? NSH_S_BEZUG : 2};
        l.waage.bezug = F->bezug > 0;
        nsh_takt(&z, &v);
        if (F->bezug == 2) l.waage.bezug = false, nsh_takt(&z, &v);
        memset(w, 0, sizeof w);
        nsh_werte(&z, &l, NSH_B_WAAGE, w), aus(i, NSH_VP_WAAGE, w, NSH_WORTE_WAAGE);
        for (int k = 0; k < NSH_BL_WAAGE; k++) nsh_werte(&z, &l, (nsh_block_t)(NSH_B_WAAGE_TEXT + k), w), aus(i, NSH_G_VP(NSH_VP_WAAGE_TEXT, k), w, k ? 30 : 32);
        nsh_werte(&z, &l, NSH_B_ENDE, w), aus(i, NSH_VP_ENDE, w, NSH_WORTE_ENDE);
        nsh_werte(&z, &l, NSH_B_ENDE_WORT, w), aus(i, NSH_VP_ENDE_WORT, w, NSH_WORTE_ENDE_WORT);
        if (F->offen) {
            static nsh_t d;
            memset(&d, 0, sizeof d);
            l.dosis = F->dosis;
            const struct nsh_umgebung o = {&A, &l, 1000, NSH_S_DOSIS};
            nsh_takt(&d, &o);
            for (int k = 0; k < NSH_BL_SHOT; k++) nsh_werte(&d, &l, (nsh_block_t)(NSH_B_SHOT + k), w), aus(i, NSH_G_VP(NSH_VP_SHOT, k), w, k ? 30 : 32);
            memset(w, 0, sizeof w);
            nsh_werte(&d, &l, NSH_B_DOSIS_KNOPF, w), aus(i, NSH_VP_DOSIS_KNOPF, w, NSH_WORTE_DOSIS_KNOPF);
        }
        for (int k = 0; k < NSH_BL_WERTE; k++) nsh_werte(&s, &l, (nsh_block_t)(NSH_B_WERTE + k), w), aus(i, NSH_G_VP(NSH_VP_WERTE, k), w, k ? 30 : 32);
        memset(w, 0, sizeof w);
        nsh_uhr(w, F->manuell, true, F->feld), aus(i, 0x3D20, w, 38);
    }
    return 0;
}
