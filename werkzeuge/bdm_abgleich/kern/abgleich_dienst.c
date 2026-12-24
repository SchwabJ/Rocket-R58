// Rahmen, Zahlen und Puffer sind die des Lesers. Seine Befehle BLOCK, REGISTER und ABSCHLUSS nimmt dieses Programm nicht an.
#include "../../bdm_leser/kern/bdm_dienst.c"

#include "abgleich_dienst.h"

static const char *const AB_ERGEBNIS[] = {"OK", "VERBOTEN", "ZUSTAND", "LEITUNG", "STARTWERT", "RUECKLESEN", "KEIN_LOCK", "ZU_SCHNELL"};
static const char *const AB_ZUSTAND_NAME[] = {"HALTEN", "BEREIT", "FERTIG", "FEHLER"};

static void ab_befund(ab_t *a, puffer_t *p)
{
    bdm_befund_t f;
    const ab_ergebnis_t e = ab_verbinden(a, &f);
    dazu(p, "%s bdm=%s urteil=%s anstieg=%lu laufzeit=%lu sync=", AB_ERGEBNIS[e], ERGEBNIS[a->bdm], URTEIL[f.urteil],
         (unsigned long)f.anstieg, (unsigned long)a->b.laufzeit);
    for (int i = 0; i < f.n_sync; i++) dazu(p, "%s%lu", i ? "," : "", (unsigned long)f.sync[i]);
    hex(p, "bdcscr", f.status, f.n_status);
    hex(p, "sdidh", f.sdidh, f.n_sdidh);
    hex(p, "sdidl", f.sdidl, f.n_sdidl);
    hex(p, "srs", f.srs, f.n_srs);
    hex(p, "fclkdiv", f.fclkdiv, f.n_fclkdiv);
    hex(p, "fstat", f.fstat, f.n_fstat);
    hex(p, "fsec", f.fsec, f.n_fsec);
    hex(p, "ics", a->ics, sizeof a->ics);
    if (e != AB_OK) return;
    hex(p, "fprot", &a->fprot, 1);
    hex(p, "eeprot", &a->eeprot, 1);
    hex(p, "uuid", a->uuid, sizeof a->uuid);
    dazu(p, " trimm=%u", a->trimm);
}

// Genau „<dezimal> <dezimal>“
static bool zwei_zahlen(const char *text, uint32_t w[2])
{
    for (int i = 0; i < 2; i++) {
        char *ende;
        if (*text < '0' || *text > '9' || strlen(text) > 7) return false;
        w[i] = (uint32_t)strtoul(text, &ende, 10);
        if (*ende != (i ? '\0' : ' ')) return false;
        text = ende + 1;
    }
    return true;
}

static void ab_stand(puffer_t *p, const ab_t *a, ab_ergebnis_t e)
{
    dazu(p, "%s bdm=%s trimm=%u wiederholt=%lu", AB_ERGEBNIS[e], ERGEBNIS[a->bdm], a->trimm, (unsigned long)a->b.wiederholt);
}

static const char *ab_ausfuehren(ab_dienst_t *d, unsigned long nr, const char *befehl)
{
    puffer_t p = puffer(d->antwort, sizeof d->antwort);
    ab_t *a = &d->kern;
    a->bdm = BDM_OK;
    dazu(&p, "=%lu %s ", nr, d->kennung);
    if (strcmp(befehl, "HALLO") == 0) {
        dazu(&p, "OK version=T1 zustand=%s startpegel=%d %s", AB_ZUSTAND_NAME[a->zustand], a->b.startpegel ? 1 : 0, d->geraet);
    } else if (strcmp(befehl, "LEITUNG") == 0) {
        bdm_leitung_t l = {0, 0, 0};
        const bdm_ergebnis_t e = ab_leitungstest(a, &l);
        dazu(&p, "%s pulldown=%d pullup=%d getrieben=%d", ERGEBNIS[e], l.pulldown, l.pullup, l.getrieben);
    } else if (strcmp(befehl, "VERBINDEN") == 0) {
        ab_befund(a, &p);
    } else if (strncmp(befehl, "PUNKT ", 6) == 0) {
        uint32_t w[2] = {0, 0};
        ab_messung_t m = {0, 0, 0, 0};
        const ab_ergebnis_t e = zwei_zahlen(befehl + 6, w) ? ab_punkt(a, w[0], w[1], &m) : AB_VERBOTEN;
        ab_stand(&p, a, e);
        if (e == AB_OK)
            dazu(&p, " n=%lu summe=%lu min=%lu max=%lu", (unsigned long)m.n, (unsigned long)m.summe, (unsigned long)m.min, (unsigned long)m.max);
    } else if (strcmp(befehl, "ENDE") == 0) {
        const ab_ergebnis_t e = ab_ende(a);
        ab_stand(&p, a, e);
    } else {
        dazu(&p, "UNBEKANNT");
    }
    return fertig(&p);
}

static const char *ab_ablehnen(ab_dienst_t *d, unsigned long nr, const char *grund)
{
    puffer_t p = puffer(d->ablehnung, sizeof d->ablehnung);
    dazu(&p, "=%lu %s %s", nr, d->kennung, grund);
    return fertig(&p);
}

void ab_dienst_start(ab_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel)
{
    memset(d, 0, sizeof *d);
    snprintf(d->kennung, sizeof d->kennung, "%08lX", (unsigned long)kennung);
    d->geraet = geraet;
    ab_start(&d->kern, startpegel);
}

const char *ab_dienst_zeile(ab_dienst_t *d, const char *zeile)
{
    const size_t n = strlen(zeile);
    if (n == 0 || zeile[0] != ':') return NULL;
    const char *stern = strrchr(zeile, '*');
    char *ende = NULL;
    if (!stern || n >= BDM_ANFRAGE_MAX || strlen(stern) != 5 ||
        strtoul(stern + 1, &ende, 16) != bdm_crc(zeile, (size_t)(stern - zeile)) || *ende != '\0')
        return ab_ablehnen(d, 0, "PRUEFSUMME");
    if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;

    char text[BDM_ANFRAGE_MAX];
    const size_t laenge = (size_t)(stern - zeile);
    memcpy(text, zeile, laenge);
    text[laenge] = '\0';
    const unsigned long nr = strtoul(text + 1, &ende, 10);
    if (*ende != ' ' || strlen(ende + 1) < 10 || ende[9] != ' ') return ab_ablehnen(d, nr, "UNBEKANNT");
    char *kennung = ende + 1, *befehl = ende + 10;
    kennung[8] = '\0';
    if (strcmp(befehl, "HALLO") != 0 && strcmp(kennung, d->kennung) != 0) return ab_ablehnen(d, nr, "NEUSTART");
    memcpy(d->letzte_anfrage, zeile, n + 1);
    return ab_ausfuehren(d, nr, befehl);
}
