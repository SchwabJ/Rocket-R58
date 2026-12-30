// Mühlensteuerung: was sie aus dem Kern liest. Beschreibung in n_muehle.h.
#include <string.h>

#include "n_api_flash.h"
#include "n_intern.h"
#include "n_muehle.h"

void nmu_kern_regeln(const n_kern_t *k, nmu_regeln_t *r)
{
    const double min = nk_regel_zahl(k, "bereitschaft.n_min", 10);
    r->einschalten = nmu_einschalten_aus_text(nk_regel_text(k, "muehle.einschalten", "aufgeheizt"));
    r->durchwaermen_min = (uint8_t)(min < 0 ? 0 : min > NMU_DURCHWAERMEN_MAX ? NMU_DURCHWAERMEN_MAX : min);
    r->aus_mit_standby = strcmp(nk_regel_text(k, "muehle.aus_mit_standby", "an"), "aus") != 0;
}

void nmu_kern_lage(const n_kern_t *k, nmu_lage_t *l, nmu_regeln_t *r)
{
    l->betrieb = nmu_betrieb(k->l.zustand);
    l->phase = nmu_phase(k->l.phase);
    l->eco = k->l.zustand && strcmp(k->l.zustand, "eco") == 0;
    l->mahlen = k->mahlen;
    l->bezug = k->l.zustand && strcmp(k->l.zustand, "bezug") == 0;
    // l.zustand heißt auch während „gruppe“ „aufheizen“. Ob noch geheizt wird (Dampfkessel kalt), weiß nur die Hauptplatine
    // unserer Software: Alles außer BEREIT zählt, auch ein Bezug. Ohne ihren Status (Originalsoftware) gilt die Bereitschaft
    l->heizt = k->rg && strcmp(nrk_verbindung(k), "ok") == 0 && k->rg->status.zustand != RR_Z_BEREIT;
    nmu_kern_regeln(k, r);
    // Der sichere Modus schaltet wie alle Automationen auch die der Mühle ab
    if (n_kern_bootschutz_aktiv(k)) {
        r->einschalten = NMU_EIN_HAND;
        r->aus_mit_standby = false;
    }
}

bool nmu_kern_ruhig(const n_kern_t *k)
{
    const char *z = k->l.zustand;
    return nmu_betrieb(z) != NMU_B_UNBEKANNT && strcmp(z, "bezug") != 0 && !n_kern_belegt(k);
}
