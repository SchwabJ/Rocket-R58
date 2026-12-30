#include "n_brauen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEER_MIN_CG 5000              // leichter ist kein Siebträger
#define LEER_MAX_CG 200000
#define GLEICH_CG 450                 // Wasser und Kaffeereste am leeren Siebträger. Ab 5 g ist es ein anderer
#define DEUTLICH_CG 300               // um so viel muss ein gefüllter besser passen als der nächste
#define KAFFEE_CG 200                 // darunter ist noch nichts gemahlen
#define ANDERS_CG 15                  // weniger ist Zappeln der letzten Stelle
#define NEGATIV_CG 2000               // so viel unter Null: Beim Nullen stand etwas darauf
#define UNVERAENDERT_CG 100
#define AN_MS 3000                    // so oft wird eingeschaltet, solange sie „aus“ meldet

// ------------------------------------------------------------------ Siebträger
int nbr_sieb(const nbr_siebe_t *l, uint8_t id)
{
    for (int i = 0; id && i < l->n; i++)
        if (l->s[i].id == id) return i;
    return -1;
}

bool nbr_name_ok(const char *name)
{
    int n = 0;
    for (const char *p = name; p && *p && n <= 16; p++) {
        if ((uint8_t)*p < 0x20 || *p == 0x7F) return false;
        n += ((uint8_t)*p & 0xC0) != 0x80;
    }
    return n >= 1 && n <= 16;
}

static bool gueltig(const char *name, int32_t cg) { return name && memchr(name, 0, NBR_NAME) && nbr_name_ok(name) && cg >= LEER_MIN_CG && cg <= LEER_MAX_CG; }

uint8_t nbr_sieb_setzen(nbr_siebe_t *l, uint8_t id, const char *name, int32_t leer_cg)
{
    if (!gueltig(name, leer_cg)) return 0;
    int i = nbr_sieb(l, id);
    if (id ? i < 0 : l->n >= NBR_SIEBE) return 0;
    if (!id) {
        for (int k = 0; k < l->n; k++)
            if (l->s[k].id > id) id = l->s[k].id;
        if (++id == 0)                // 255 vergeben: die erste freie
            for (id = 1; nbr_sieb(l, id) >= 0;) id++;
        i = l->n++;
    }
    nbr_sieb_t neu = {.id = id, .leer_cg = leer_cg};
    strcpy(neu.name, name);
    l->s[i] = neu;
    return id;
}

bool nbr_sieb_loeschen(nbr_siebe_t *l, uint8_t id)
{
    const int i = nbr_sieb(l, id);
    if (i < 0) return false;
    l->n--;
    memmove(&l->s[i], &l->s[i + 1], sizeof l->s[0] * (size_t)(l->n - i));
    memset(&l->s[l->n], 0, sizeof l->s[0]);
    return true;
}

// Der des Rezepts, sonst einer, der fast so viel wiegt, sonst ein neuer: „Siebträger“, „Siebträger 2“ …
bool nbr_leer_merken(nbr_siebe_t *l, uint8_t wunsch, int32_t cg, const char *name)
{
    int i = nbr_sieb(l, wunsch);
    for (int k = 0; i < 0 && k < l->n; k++)
        if (abs(cg - l->s[k].leer_cg) <= GLEICH_CG) i = k;
    char t[NBR_NAME];
    if (i >= 0) return nbr_sieb_setzen(l, l->s[i].id, strcpy(t, l->s[i].name), cg) != 0;
    if (l->n) snprintf(t, sizeof t, "%s %d", name, l->n + 1);
    else snprintf(t, sizeof t, "%s", name);
    return nbr_sieb_setzen(l, 0, t, cg) != 0;
}

bool nbr_siebe_ok(const nbr_siebe_t *l)
{
    if (l->n > NBR_SIEBE) return false;
    for (int i = 0; i < l->n; i++)
        if (!l->s[i].id || nbr_sieb(l, l->s[i].id) != i || !gueltig(l->s[i].name, l->s[i].leer_cg)) return false;
    return true;
}

// Wie dosis_passt in n_waage_kern.c: 30 % neben der eingestellten Menge, ohne Menge 5 bis 40 g
bool nbr_passt(int32_t netto_cg, uint16_t soll_dg)
{
    return soll_dg ? labs((long)netto_cg - 10L * soll_dg) <= 3L * soll_dg : netto_cg >= 500 && netto_cg <= 4000;
}

// Ein gefüllter kann so viel wiegen wie ein anderer leer. Dann gilt, was genauer passt, bei Gleichstand das Rezept, sonst leer
nbr_deutung_t nbr_deuten(const nbr_siebe_t *l, uint8_t wunsch, int32_t cg, uint16_t soll_dg)
{
    const int w = nbr_sieb(l, wunsch), soll = soll_dg ? 10 * soll_dg : 1800;
    int leer = -1, voll = -1, daneben = 0, fehlt = 0, zweiter = INT32_MAX;     // so weit neben leer, neben gefüllt, neben dem nächsten
    for (int i = 0; i < l->n; i++) {
        const int32_t mehr = cg - l->s[i].leer_cg;
        if (abs(mehr) <= GLEICH_CG && (leer < 0 || abs(mehr) < daneben)) leer = i, daneben = abs(mehr);
        if (!nbr_passt(mehr, soll_dg)) continue;
        const int f = abs(mehr - soll);
        if (voll < 0 || i == w || (voll != w && f < fehlt)) {
            if (voll >= 0) zweiter = fehlt;
            voll = i, fehlt = f;
        } else if (f < zweiter) zweiter = f;
    }
    if (leer >= 0 && (voll < 0 || daneben < fehlt || (daneben == fehlt && voll != w))) return (nbr_deutung_t){NBR_D_LEER, (int8_t)leer};
    if (voll >= 0) return (nbr_deutung_t){voll == w || zweiter - fehlt >= DEUTLICH_CG ? NBR_D_VOLL : NBR_D_OFFEN, (int8_t)voll};
    return (nbr_deutung_t){NBR_D_UNBEKANNT, -1};
}

int32_t nbr_leer(const nbr_siebe_t *l, uint8_t wunsch, int32_t cg, uint16_t soll_dg)
{
    int i = nbr_deuten(l, wunsch, cg, soll_dg).i;
    if (i < 0) i = nbr_sieb(l, wunsch);
    if (i < 0) i = 0;
    return l->n ? l->s[i].leer_cg : 0;
}

// ------------------------------------------------------------------ Ablauf
static void stand(nbr_t *b, uint8_t s, int64_t ms)
{
    if (b->stand != s) b->schritt_ms = ms;
    b->stand = s;
    b->zu = 0;
}

void nbr_start(nbr_t *b, int64_t ms)
{
    *b = (nbr_t){.sieb = -1, .vielleicht = -1, .da_ms = ms, .an_ms = ms - AN_MS};
    stand(b, NBR_WAAGE, ms);
}

int nbr_ende(nbr_t *b)
{
    if (!b->stand) return 0;
    b->stand = NBR_AUS;
    return NBR_T_AUS;
}

// Beim Wiegen bleibt es, wie es war: Gefüllt aufgestellt braucht keine Mühle, nach dem Mahlen kann noch etwas fehlen.
// Auch nach dem Abnehmen läuft sie noch nach, so lange nachlauf_ms es eingestellt ist. Hebel, „Weiter“ und Abbrechen beenden es sofort
bool nbr_mahlt(const nbr_t *b, bool bisher, int64_t ms, int32_t nachlauf_ms)
{
    if (b->stand == NBR_HEBEL) return bisher && !b->fest && ms - b->schritt_ms < nachlauf_ms;
    if (b->stand == NBR_WIEGEN) return bisher || b->zu < 0;
    return b->stand == NBR_MAHLEN || b->stand == NBR_FEHLT;
}

bool nbr_frei(const nbr_t *b)
{
    if (b->stand == NBR_WIEGEN) return b->zu && !b->gewogen;     // solange noch etwas dazukommt, soll nichts flackern
    return b->stand && b->stand != NBR_HEBEL;
}

void nbr_weiter(nbr_t *b, int64_t ms)
{
    if (!nbr_frei(b)) return;
    b->gewogen = false;
    b->fest = true;
    stand(b, NBR_HEBEL, ms);
}

int nbr_hand(nbr_t *b, uint16_t soll_dg, int schritt, int64_t ms)
{
    if (!nbr_frei(b)) return 0;
    const int32_t cg = (b->hand ? b->dosis_cg : soll_dg ? 10 * soll_dg : 1800) + 10 * schritt;
    b->schritt_ms = ms;
    if (!nbr_passt(cg, soll_dg)) return 0;
    b->hand = true;
    b->dosis_cg = cg;
    return NBR_T_DOSIS;
}

// Die Dosis gilt sofort, die große Zahl bleibt aber, bis er abgenommen ist: So lässt sich noch etwas dazugeben oder herausnehmen
static int uebernehmen(nbr_t *b, int64_t ms)
{
    // Unbekannt, und leer gewogen kam genau der Kaffee dazu: Dann war er leer. Beim nächsten Mal wird er auch gefüllt erkannt
    const int tun = b->sieb < 0 && !b->gewogen ? NBR_T_DOSIS | NBR_T_MERKEN : NBR_T_DOSIS;
    stand(b, NBR_WIEGEN, ms);
    b->schritt_ms = ms;
    b->gewogen = true;
    b->hand = false;
    b->dosis_cg = b->netto_cg;
    return tun;
}

static int aufgelegt(nbr_t *b, const nbr_ein_t *e, int32_t cg)
{
    const nbr_deutung_t d = nbr_deuten(e->siebe, e->wunsch, cg, e->soll_dg);
    b->sieb = d.art == NBR_D_OFFEN ? -1 : d.i;
    if (d.art == NBR_D_VOLL) {
        b->leer_cg = e->siebe->s[d.i].leer_cg;
        b->netto_cg = cg - b->leer_cg;
        return uebernehmen(b, e->ms);
    }
    b->vielleicht = d.art == NBR_D_OFFEN ? d.i : -1;
    b->leer_cg = cg;                  // frisch gewogen: Wasserreste zählen so nicht als Kaffee
    b->ab = false;
    stand(b, NBR_MAHLEN, e->ms);
    return NBR_T_MUEHLE;
}

int nbr_takt(nbr_t *b, const nbr_ein_t *e)
{
    if (!b->stand) return 0;
    if (e->hebel || !e->bereit || e->ms - b->schritt_ms >= NBR_ENDE_MS) return nbr_ende(b);
    if (b->fest) return 0;
    int tun = 0;
    const bool aus = e->w.lage == NWZ_S_AUS;
    if (aus) b->null_cg = 0;          // beim Einschalten nullt sie sich
    const bool fertig = b->stand == NBR_HEBEL || (b->stand == NBR_WIEGEN && b->gewogen);     // dann bleibt sie aus, wenn sie sich abschaltet
    if (!fertig && e->ms - b->an_ms >= AN_MS && (aus || (b->stand == NBR_WAAGE && b->an_ms < b->schritt_ms))) {
        b->an_ms = e->ms;
        tun |= NBR_T_AN;
    }
    if (!e->w.wert) {
        if (b->stand == NBR_WIEGEN) stand(b, fertig ? NBR_HEBEL : NBR_MAHLEN, e->ms);
        if (b->stand != NBR_HEBEL && (e->w.lage == NWZ_S_KEINE || e->ms - b->da_ms >= NBR_FEHLT_MS)) stand(b, NBR_FEHLT, e->ms);
        return tun;
    }
    b->da_ms = e->ms;
    if (e->w.ruhig && e->w.brutto_cg - b->null_cg < -NEGATIV_CG) b->null_cg = e->w.brutto_cg;
    const int32_t cg = e->w.brutto_cg - b->null_cg;
    const bool steht = b->leer_cg && cg >= b->leer_cg / 2;
    b->netto_cg = steht ? cg - b->leer_cg : 0;
    if (b->stand == NBR_FEHLT) stand(b, b->leer_cg ? NBR_MAHLEN : NBR_LEER, e->ms);
    if (b->stand == NBR_WAAGE && (e->w.ruhig || cg >= LEER_MIN_CG)) stand(b, NBR_LEER, e->ms);
    if (b->stand == NBR_LEER) return e->w.ruhig && cg >= LEER_MIN_CG && cg <= LEER_MAX_CG ? tun | aufgelegt(b, e, cg) : tun;
    if (!steht) b->ab = true;
    if (b->stand == NBR_MAHLEN && steht && b->netto_cg >= KAFFEE_CG) stand(b, NBR_WIEGEN, e->ms);
    if (b->stand == NBR_MAHLEN && steht && e->w.ruhig && b->ab && b->vielleicht >= 0 && b->vielleicht < e->siebe->n && abs(b->netto_cg) <= UNVERAENDERT_CG) {
        // Zurück ohne ein Gramm mehr: Er war schon gefüllt
        b->sieb = b->vielleicht;
        b->leer_cg = e->siebe->s[b->sieb].leer_cg;
        b->netto_cg = cg - b->leer_cg;
        return tun | uebernehmen(b, e->ms);
    }
    if (b->stand == NBR_HEBEL && steht && (b->gewogen || b->netto_cg >= KAFFEE_CG)) stand(b, NBR_WIEGEN, e->ms);   // wieder aufgelegt
    if (b->stand == NBR_WIEGEN) {
        if (!steht) {
            stand(b, b->gewogen ? NBR_HEBEL : NBR_MAHLEN, e->ms);
        } else if (e->w.ruhig && b->netto_cg < KAFFEE_CG) {
            b->gewogen = false;           // ausgeleert
            stand(b, NBR_MAHLEN, e->ms);
        } else if (e->w.ruhig && nbr_passt(b->netto_cg, e->soll_dg)) {
            b->zu = 0;
            if (!b->gewogen || abs(b->netto_cg - b->dosis_cg) > ANDERS_CG) tun |= uebernehmen(b, e->ms);
        } else {
            b->zu = !e->w.ruhig ? 0 : b->netto_cg < (e->soll_dg ? 10 * e->soll_dg : 1800) ? -1 : 1;
        }
    }
    return tun;
}
