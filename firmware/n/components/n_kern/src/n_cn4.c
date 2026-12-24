// Leitung an CN4: Betrieb und Update teilen sich einen UART. Siehe include/n_cn4.h.
#include "n_cn4.h"

#include <string.h>

static bool raus(void *ctx, const uint8_t *d, size_t n)
{
    nc4_t *c = ctx;
    return nsw_senden(c->tor, NSW_EIGEN, d, n, c->ms);
}

static bool raus_blind(void *ctx, const uint8_t *d, size_t n)
{
    nc4_t *c = ctx;
    return nla_laeuft(&c->lader) && nsw_wecken(c->tor, d, n);
}

static void baud(void *ctx, uint32_t baudrate)
{
    nc4_t *c = ctx;
    if (c->baud) c->baud(c->ctx, baudrate);
}

static bool einstieg(void *ctx)
{
    nc4_t *c = ctx;
    c->einstieg = n_regel_befehl(c->regel, RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE, 0);
    return c->einstieg != 0;
}

void nc4_init(nc4_t *c, nsw_t *tor, n_regel_t *regel, void (*b)(void *ctx, uint32_t baudrate), void *ctx)
{
    memset(c, 0, sizeof *c);
    c->tor = tor;
    c->regel = regel;
    c->baud = b;
    c->ctx = ctx;
    const nla_rueckrufe_t r = {.ctx = c, .raus = raus, .raus_blind = raus_blind, .baud = baud, .einstieg = einstieg,
                               .s3_version = regel->s3_version};
    nla_init(&c->lader, &r);
}

static void uebergabe(nc4_t *c)
{
    const bool aktiv = nla_aktiv(&c->lader);
    if (aktiv == c->beim_lader) return;
    c->beim_lader = aktiv;
    if (aktiv) {
        c->einstieg = 0;   // n_lader ist schon drin: Was aus dem Auftrag wurde, zählt nicht mehr
        n_regel_ruhe(c->regel, true);
    } else {
        n_regel_neu_beginnen(c->regel);
    }
}

void nc4_rein(nc4_t *c, const uint8_t *d, size_t n, int64_t ms)
{
    c->ms = ms;
    for (size_t i = 0; i < n; i++) nsw_byte(c->tor, d[i], ms);
    nla_empfang(&c->lader, d, n);
    uebergabe(c);
    n_regel_rein(c->regel, d, n, ms);   // hört in der Ruhe selbst nicht hin
}

void nc4_takt(nc4_t *c, int64_t ms)
{
    c->ms = ms;
    nla_takt(&c->lader, ms);
    uebergabe(c);
    if (c->beim_lader)
        c->regel->ruhe_lage = nla_laeuft(&c->lader) ? NRG_L_UPDATE : nla_modus(&c->lader) == NLA_M_LADER ? NRG_L_LADER : NRG_L_STILL;
    n_regel_schritt(c->regel, ms);   // auch während des Updates, sonst bliebe seine Uhr stehen
    if (!c->einstieg) return;
    const nrg_job_t *j = n_regel_job(c->regel, c->einstieg);
    if (j && j->stand != NRG_J_FERTIG) return;
    c->einstieg = 0;
    nla_einstieg_ergebnis(&c->lader, j ? j->ergebnis : NRG_E_ZEIT);
}
