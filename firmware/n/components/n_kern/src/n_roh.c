// Rohabbild der Leitung (kodec.Rohabbild): je Adresse letztes Wort, Empfangs- und Änderungszeit.
#include <string.h>

#include "n_intern.h"

nr_eintrag_t *nr_finden(n_roh_t *r, uint16_t adr)
{
    uint16_t i = (uint16_t)((adr * 40503u) >> 7) % NR_PLAETZE;
    for (int k = 0; k < NR_PLAETZE; k++) {
        nr_eintrag_t *e = &r->e[(i + k) % NR_PLAETZE];
        if (!e->belegt) return NULL;
        if (e->adr == adr) return e;
    }
    return NULL;
}

static nr_eintrag_t *nr_anlegen(n_roh_t *r, uint16_t adr)
{
    uint16_t i = (uint16_t)((adr * 40503u) >> 7) % NR_PLAETZE;
    if (r->n >= NR_PLAETZE - 8) {
        r->voll++;
        return NULL;
    }
    for (int k = 0; k < NR_PLAETZE; k++) {
        nr_eintrag_t *e = &r->e[(i + k) % NR_PLAETZE];
        if (!e->belegt) {
            memset(e, 0, sizeof *e);
            e->belegt = true;
            e->adr = adr;
            e->empfangen = e->geaendert = N_KEINE;
            r->n++;
            return e;
        }
        if (e->adr == adr) return e;
    }
    return NULL;
}

bool nr_wort(n_roh_t *r, uint16_t adr, uint16_t *w)
{
    nr_eintrag_t *e = nr_finden(r, adr);
    if (!e) return false;
    *w = e->wort;
    return true;
}

static nr_prot_t *prot_neu(n_roh_t *r)
{
    if (!r->prot) return NULL;
    uint16_t pos = (uint16_t)((r->prot_kopf + r->prot_n) % NR_PROTOKOLL);
    if (r->prot_n < NR_PROTOKOLL) r->prot_n++;
    else r->prot_kopf = (uint16_t)((r->prot_kopf + 1) % NR_PROTOKOLL);
    nr_prot_t *p = &r->prot[pos];
    memset(p, 0, sizeof *p);
    return p;
}

void nr_schreiben(n_roh_t *r, uint16_t adr, uint16_t wort, int64_t ms, bool protokollieren)
{
    nr_eintrag_t *e = nr_finden(r, adr);
    bool neu = e == NULL;
    if (neu) e = nr_anlegen(r, adr);
    if (!e) return;
    if (neu || e->wort != wort) {
        uint16_t alt = e->wort;
        e->wort = wort;
        e->geaendert = ms;
        e->aenderungen++;
        if (protokollieren && !neu) {
            nr_prot_t *p = prot_neu(r);
            if (p) {
                p->ms = ms;
                p->adr = adr;
                p->alt = alt;
                p->neu = wort;
            }
        }
    }
    e->empfangen = ms;
}

void nr_marke(n_roh_t *r, int64_t ms, const char *text)
{
    nr_prot_t *p = prot_neu(r);
    if (!p) return;
    p->ms = ms;
    p->marke = true;
    n_kopieren(p->text, sizeof p->text, text);
}
