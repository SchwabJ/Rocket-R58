// Geführtes Rückspülen ohne Vorbrühen: Solange die Anleitung läuft (l.reinigung_an), ist es an der Hauptplatine aus, damit die Pumpe
// ab dem Hebel durchläuft. Danach kommt der Wunsch zurück, bei jedem Ausgang.
// Rezepte, Logbuch und App merken nichts davon (n_regel.h, vorbr): Sie lesen und ändern immer den Wunsch.
//
// Nie dauerhaft aus: Zuerst steht der Wunsch als Merker in den Einstellungen („vorbruehen_zurueck“), dann wird ausgeschaltet. Der Merker
// geht erst, wenn die Platine den Wunsch nach dem Ende bestätigt hat. Nach einem Stromausfall stellt der erste Takt ihn zurück.
#include "n_intern.h"
#include "n_regel.h"

#define BEREIT_MS 3000                 // so lange wartet „Start“ auf das Ausschalten, danach läuft die Anleitung ohne

static bool merken(n_kern_t *k, int8_t wert)
{
    k->sv.merker = wert;
    return nk_einstellungen_speichern(k);
}

// Vor dem ersten gelesenen Wert, sonst sähe man kurz den Stand der Platine
void nsv_anbinden(n_kern_t *k)
{
    if (!k->rg || k->sv.merker < 0 || k->rg->vorbr.an) return;
    n_regel_vorbr_beginnen(k->rg, k->sv.merker, -1);
    k->sv.sicher = -1;
    k->sv.job = 0;
    k->sv.ab_ms = 0;
}

void nsv_reinigung(n_kern_t *k, bool an)
{
    k->l.reinigung_an = an;
    k->l.spuel_bereit = false;
    k->sv.ohne = false;
    k->sv.start_ms = k->rg ? k->rg->jetzt_ms : 0;
}

// Die Anleitung beginnt: Kann die Platine es, und steht der Wunsch fest?
static void beginnen(n_kern_t *k, n_regel_t *r)
{
    const nrg_einst_t *e = n_regel_einst(r, RR_E_VORBRUEHEN_AN);
    if (!e || n_regel_vorbr_offen(r)) return;      // noch nicht gelesen, oder eine Änderung ist unterwegs
    if (e->min == e->max) {                        // Hauptplatine ohne Vorbrühen
        k->sv.ohne = true;
        return;
    }
    if (e->wert && !merken(k, 1)) {                // ohne Merker nie ausschalten
        k->sv.merker = -1;
        k->sv.ohne = true;
        return;
    }
    k->sv.sicher = (int8_t)e->wert;
    k->sv.job = 0;
    k->sv.ab_ms = 0;
    n_regel_vorbr_beginnen(r, e->wert, e->wert);
}

static void abgleichen(n_kern_t *k, n_regel_t *r, bool an)
{
    // Wunsch geändert. War und ist es aus, braucht es keinen Merker
    if (k->sv.merker != r->vorbr.wunsch && (k->sv.merker >= 0 || r->vorbr.wunsch)) merken(k, (int8_t)r->vorbr.wunsch);
    const nrg_einst_t *e = n_regel_einst(r, RR_E_VORBRUEHEN_AN);
    const int8_t soll = an ? 0 : (int8_t)r->vorbr.wunsch;
    if (k->sv.job) {
        const nrg_job_t *j = n_regel_job(r, k->sv.job);
        if (j && j->stand != NRG_J_FERTIG) return;
        // n_regel ordnet Antworten nur dem Schlüssel zu, darum zählt auch der Wert
        if (j && j->ergebnis == RR_OK && j->wert == k->sv.job_wert) k->sv.sicher = k->sv.job_wert;
        else k->sv.ab_ms = r->jetzt_ms + NRG_NOCHMAL_MS;
        k->sv.job = 0;
    } else if (k->sv.sicher >= 0 && r->vorbr.ist >= 0 && r->vorbr.ist != k->sv.sicher) {
        k->sv.sicher = -1;                         // die Platine sagt etwas anderes
    }
    if (k->sv.sicher != soll && !(e && e->min == e->max)) {
        if (r->jetzt_ms < k->sv.ab_ms || !n_regel_verbunden(r) || r->ohne_senden) return;
        if ((k->sv.job = n_regel_vorbr_stellen(r, soll)) == 0) return;
        k->sv.job_wert = soll;
        k->sv.sicher = -1;                         // ab hier unbekannt, auch wenn keine Antwort kommt
    } else if (!an) {
        n_regel_vorbr_ende(r);
        if (k->sv.merker >= 0) merken(k, -1);
    }
}

void nsv_schritt(n_kern_t *k)
{
    n_regel_t *r = k->rg;
    const bool an = k->l.reinigung_an;
    if (r) {
        nsv_anbinden(k);
        if (an && !r->vorbr.an && !k->sv.ohne) beginnen(k, r);
        if (r->vorbr.an) abgleichen(k, r, an);
    }
    k->l.spuel_bereit = !r || k->sv.ohne || (r->vorbr.an && k->sv.sicher == 0) || r->jetzt_ms - k->sv.start_ms >= BEREIT_MS;
}
