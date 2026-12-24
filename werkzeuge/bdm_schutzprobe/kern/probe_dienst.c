// Rahmen, Zahlen und Puffer sind die des Lesers. Seine Befehle BLOCK, REGISTER und ABSCHLUSS nimmt dieses Programm nicht an.
#include "../../bdm_leser/kern/bdm_dienst.c"

#include "probe_dienst.h"

static const char *const SP_ERGEBNIS[] = {"OK", "ZUSTAND", "CHIP", "LEITUNG", "VORPRUEFUNG", "ZEUGE", "NACHBAR"};
static const char *const SP_ZUSTAND_NAME[] = {"HALTEN", "BEREIT", "FERTIG", "FEHLER"};

static void sp_befund(sp_t *s, puffer_t *p)
{
    bdm_befund_t f;
    const sp_ergebnis_t e = sp_verbinden(s, &f);
    dazu(p, "%s bdm=%s urteil=%s anstieg=%lu laufzeit=%lu sync=", SP_ERGEBNIS[e], ERGEBNIS[s->bdm], URTEIL[f.urteil],
         (unsigned long)f.anstieg, (unsigned long)s->b.laufzeit);
    for (int i = 0; i < f.n_sync; i++) dazu(p, "%s%lu", i ? "," : "", (unsigned long)f.sync[i]);
    hex(p, "bdcscr", f.status, f.n_status);
    hex(p, "sdidh", f.sdidh, f.n_sdidh);
    hex(p, "sdidl", f.sdidl, f.n_sdidl);
    hex(p, "srs", f.srs, f.n_srs);
    hex(p, "fclkdiv", f.fclkdiv, f.n_fclkdiv);
    hex(p, "fstat", f.fstat, f.n_fstat);
    hex(p, "fsec", f.fsec, f.n_fsec);
    if (e != SP_OK && !(e == SP_VORPRUEFUNG && f.urteil == BDM_GESPERRT)) return;
    hex(p, "fprot", &s->fprot, 1);
    hex(p, "eeprot", &s->eeprot, 1);
    hex(p, "ics", s->ics, sizeof s->ics);
    hex(p, "spmsc1", &s->spmsc1, 1);
    hex(p, "spmsc2", &s->spmsc2, 1);
    hex(p, "sopt1", &s->sopt1, 1);
    hex(p, "uuid", s->uuid, sizeof s->uuid);
}

// Genau 16 Hexziffern
static bool chipnummer(const char *text, uint8_t uuid[8])
{
    if (strlen(text) != 16 || strspn(text, "0123456789ABCDEF") != 16) return false;
    for (int i = 0; i < 8; i++) {
        const char paar[3] = {text[2 * i], text[2 * i + 1], '\0'};
        uuid[i] = (uint8_t)strtoul(paar, NULL, 16);
    }
    return true;
}

static const char *sp_ausfuehren(sp_dienst_t *d, unsigned long nr, const char *befehl)
{
    puffer_t p = puffer(d->antwort, sizeof d->antwort);
    sp_t *s = &d->kern;
    s->bdm = BDM_OK;
    dazu(&p, "=%lu %s ", nr, d->kennung);
    if (strcmp(befehl, "HALLO") == 0) {
        dazu(&p, "OK version=S1 zustand=%s startpegel=%d %s", SP_ZUSTAND_NAME[s->zustand], s->b.startpegel ? 1 : 0, d->geraet);
    } else if (strcmp(befehl, "LEITUNG") == 0) {
        bdm_leitung_t l = {0, 0, 0};
        const bdm_ergebnis_t e = sp_leitungstest(s, &l);
        dazu(&p, "%s pulldown=%d pullup=%d getrieben=%d", ERGEBNIS[e], l.pulldown, l.pullup, l.getrieben);
    } else if (strcmp(befehl, "VERBINDEN") == 0) {
        sp_befund(s, &p);
    } else if (strncmp(befehl, "PROBE ", 6) == 0) {
        uint8_t uuid[8];
        const sp_ergebnis_t e = chipnummer(befehl + 6, uuid) ? sp_probe(s, uuid) : SP_CHIP;
        dazu(&p, "%s bdm=%s wiederholt=%lu", SP_ERGEBNIS[e], ERGEBNIS[s->bdm], (unsigned long)s->b.wiederholt);
        if (e == SP_OK) {
            hex(&p, "fprot_zu", &s->fprot_zu, 1);
            hex(&p, "fprot_auf", &s->fprot_auf, 1);
            hex(&p, "eeprot_zu", &s->eeprot_zu, 1);
            hex(&p, "eeprot_auf", &s->eeprot_auf, 1);
        }
    } else if (strcmp(befehl, "ENDE") == 0) {
        dazu(&p, "%s bdm=OK", SP_ERGEBNIS[sp_ende(s)]);
    } else {
        dazu(&p, "UNBEKANNT");
    }
    return fertig(&p);
}

static const char *sp_ablehnen(sp_dienst_t *d, unsigned long nr, const char *grund)
{
    puffer_t p = puffer(d->ablehnung, sizeof d->ablehnung);
    dazu(&p, "=%lu %s %s", nr, d->kennung, grund);
    return fertig(&p);
}

void sp_dienst_start(sp_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel)
{
    memset(d, 0, sizeof *d);
    snprintf(d->kennung, sizeof d->kennung, "%08lX", (unsigned long)kennung);
    d->geraet = geraet;
    sp_start(&d->kern, startpegel);
}

const char *sp_dienst_zeile(sp_dienst_t *d, const char *zeile)
{
    const size_t n = strlen(zeile);
    if (n == 0 || zeile[0] != ':') return NULL;
    const char *stern = strrchr(zeile, '*');
    char *ende = NULL;
    if (!stern || n >= BDM_ANFRAGE_MAX || strlen(stern) != 5 ||
        strtoul(stern + 1, &ende, 16) != bdm_crc(zeile, (size_t)(stern - zeile)) || *ende != '\0')
        return sp_ablehnen(d, 0, "PRUEFSUMME");
    if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;

    char text[BDM_ANFRAGE_MAX];
    const size_t laenge = (size_t)(stern - zeile);
    memcpy(text, zeile, laenge);
    text[laenge] = '\0';
    const unsigned long nr = strtoul(text + 1, &ende, 10);
    if (*ende != ' ' || strlen(ende + 1) < 10 || ende[9] != ' ') return sp_ablehnen(d, nr, "UNBEKANNT");
    char *kennung = ende + 1, *befehl = ende + 10;
    kennung[8] = '\0';
    if (strcmp(befehl, "HALLO") != 0 && strcmp(kennung, d->kennung) != 0) return sp_ablehnen(d, nr, "NEUSTART");
    memcpy(d->letzte_anfrage, zeile, n + 1);
    return sp_ausfuehren(d, nr, befehl);
}
