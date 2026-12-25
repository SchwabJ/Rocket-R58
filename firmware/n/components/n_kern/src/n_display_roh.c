// Großes Display über den ESP bespielen. Beschreibung in n_display_roh.h.
#include "n_display_roh.h"

#include <stdlib.h>
#include <string.h>

#include "n_intern.h"
#include "n_regel.h"

struct ndp {
    n_kern_t *k;
    n_regel_t *r;
    uint8_t *rein;
    size_t rein_max, rein_n;
    int fenster, verloren;
    ndp_lage_t lage;
    struct { bool offen; uint8_t folge; int64_t ms; } weg[NDP_FENSTER];
    bool an;                       // Journal: Beginn ist eingetragen
    bool eigen;                    // n_sprache.c hat den Modus
    bool ende_offen;               // die Quittung auf das Ende fehlt noch
    uint8_t ende_folge;
    int64_t zuletzt_ms;
    void (*wecken)(void *ctx);
    void *wecken_ctx;
    void (*mithoeren)(void *ctx, const uint8_t *b, size_t n);
    void *mithoeren_ctx;
};

const char *ndp_text(ndp_lage_t l)
{
    switch (l) {
    case NDP_KEINE_VERBINDUNG: return "Die Hauptplatine antwortet nicht";
    case NDP_ZU_ALT: return "Die Hauptplatine braucht Version 1.8 oder neuer";
    case NDP_NICHT_STANDBY: return "Erst die Maschine in Standby schalten";
    case NDP_FEHLER_AKTIV: return "Ein Fehler verlangt den Netzstecker, erst den beheben";
    case NDP_SPRACHE: return "Das große Display bekommt gerade die neue Sprache. Bitte kurz warten";
    default: return "";
    }
}

static ndp_lage_t pruefen(const ndp_t *d)
{
    const n_regel_t *r = d->r;
    if (n_regel_geraet(r) != RR_G_ORIGINALPLATINE || !n_regel_verbunden(r) || !r->hallo_da || !r->status_da || r->ohne_senden)
        return NDP_KEINE_VERBINDUNG;
    if (r->hallo.fw_version < RR_ANZ_ROH_AB) return NDP_ZU_ALT;
    return r->status.zustand == RR_Z_STANDBY || r->status.zustand == RR_Z_FEHLER ? NDP_OK : NDP_NICHT_STANDBY;
}

static void ende(ndp_t *d, const char *text)
{
    if (!d->an) return;
    d->an = false;
    if (!d->eigen) nk_journal(d->k, "platine", text);
}

bool ndp_laeuft(const ndp_t *d) { return d && d->an && d->r->jetzt_ms - d->zuletzt_ms < RR_ANZ_ROH_S * 1000; }

static void empfang(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)
{
    ndp_t *d = ctx;
    rr_antwort_t a;
    (void)ms;
    if (typ == RR_ANZ_ROH_ANTWORT) {
        if (!d->rein) return;
        const size_t platz = d->rein_max - d->rein_n;
        if (n > platz) n = platz;
        memcpy(&d->rein[d->rein_n], nutz, n);
        d->rein_n += n;
    } else if (typ == RR_ANTWORT && rr_unpack_antwort(nutz, n, &a) && a.auf_typ == RR_ANZ_ROH) {
        if (d->ende_offen && a.auf_folge == d->ende_folge) d->ende_offen = false;
        for (int i = 0; i < NDP_FENSTER; i++) {
            if (!d->weg[i].offen || d->weg[i].folge != a.auf_folge) continue;
            d->weg[i].offen = false;
            if (a.ergebnis == RR_OK) break;
            d->verloren++;
            if (a.ergebnis == RR_FALSCHER_ZUSTAND) d->lage = NDP_NICHT_STANDBY;
            if (a.ergebnis == RR_FEHLER_AKTIV) d->lage = NDP_FEHLER_AKTIV;
            if (d->lage != NDP_OK) ende(d, "Großes Display: Update von der Hauptplatine beendet");
        }
    } else return;
    if (d->wecken) d->wecken(d->wecken_ctx);
}

ndp_t *ndp_neu(n_kern_t *k, n_regel_t *r)
{
    ndp_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->k = k;
    d->r = r;
    if (n_regel_zusatz(r, empfang, d)) {
        k->display_roh = d;
        return d;
    }
    free(d);
    return NULL;
}

static ndp_lage_t portion(ndp_t *d, uint8_t *rein, size_t n, int fenster)
{
    d->lage = pruefen(d);
    if (d->lage != NDP_OK) return d->lage;
    d->rein = rein;
    d->rein_max = n;
    d->rein_n = 0;
    d->verloren = 0;
    d->fenster = fenster < 1 ? 1 : fenster > NDP_FENSTER ? NDP_FENSTER : fenster;
    memset(d->weg, 0, sizeof d->weg);
    return NDP_OK;
}

ndp_lage_t ndp_portion(ndp_t *d, uint8_t *rein, size_t n, int fenster) { return d->eigen ? NDP_SPRACHE : portion(d, rein, n, fenster); }
ndp_lage_t ndp_portion_eigen(ndp_t *d, uint8_t *rein, size_t n, int fenster)
{
    return d->eigen ? portion(d, rein, n, fenster) : NDP_SPRACHE;
}

bool ndp_eigen(ndp_t *d, bool an)
{
    if (an && !d->eigen && (d->rein || ndp_laeuft(d))) return false;
    if (an != d->eigen) d->an = false;
    d->eigen = an;
    return true;
}

bool ndp_ist_eigen(const ndp_t *d) { return d->eigen; }

void ndp_mithoeren(ndp_t *d, void (*f)(void *ctx, const uint8_t *b, size_t n), void *ctx)
{
    d->mithoeren = f;
    d->mithoeren_ctx = ctx;
}

void ndp_portion_ende(ndp_t *d)
{
    d->rein = NULL;
    d->rein_max = 0;
}

static int offen(ndp_t *d)         // was zu lange aussteht, zählt als verloren
{
    int n = 0;
    for (int i = 0; i < NDP_FENSTER; i++) {
        if (!d->weg[i].offen) continue;
        if (d->r->jetzt_ms - d->weg[i].ms >= NDP_QUITTUNG_MS) {
            d->weg[i].offen = false;
            d->verloren++;
        } else n++;
    }
    return n;
}

bool ndp_senden(ndp_t *d, const uint8_t *b, size_t n)
{
    if (d->lage != NDP_OK || !n || n > RR_ANZ_ROH_MAX || offen(d) >= d->fenster || !n_regel_roh(d->r, RR_ANZ_ROH, b, n)) return false;
    int i = 0;
    while (d->weg[i].offen) i++;
    d->weg[i].offen = true;
    d->weg[i].folge = d->r->folge;
    // Gezählt wird ab dem letzten Byte, nicht ab dem Einreihen in den Sendepuffer
    d->weg[i].ms = d->r->leitung_frei_us / 1000;
    d->zuletzt_ms = d->r->jetzt_ms;
    if (!d->eigen && d->mithoeren) d->mithoeren(d->mithoeren_ctx, b, n);
    if (!d->an) {
        d->an = true;
        if (!d->eigen) nk_journal(d->k, "platine", "Großes Display: Update begonnen");
    }
    return true;
}

bool ndp_fertig(ndp_t *d)
{
    if (d->lage == NDP_OK && !n_regel_verbunden(d->r)) d->lage = NDP_KEINE_VERBINDUNG;
    return d->lage != NDP_OK || !offen(d);
}

ndp_lage_t ndp_lage(const ndp_t *d) { return d->lage; }
size_t ndp_gekommen(const ndp_t *d) { return d->rein_n; }
int ndp_verloren(const ndp_t *d) { return d->verloren; }

static bool beenden(ndp_t *d)
{
    if (!n_regel_roh(d->r, RR_ANZ_ROH, NULL, 0)) return false;
    d->ende_offen = true;
    d->ende_folge = d->r->folge;
    ende(d, "Großes Display: Update beendet");
    return true;
}
bool ndp_beenden(ndp_t *d) { return !d->eigen && beenden(d); }
bool ndp_beenden_eigen(ndp_t *d) { return d->eigen && beenden(d); }
bool ndp_beendet(ndp_t *d) { return !d->ende_offen; }

void ndp_wecken(ndp_t *d, void (*f)(void *ctx), void *ctx)
{
    d->wecken = f;
    d->wecken_ctx = ctx;
}

void ndp_frei(ndp_t *d)
{
    if (d && d->k->display_roh == d) d->k->display_roh = NULL;
    free(d);
}
