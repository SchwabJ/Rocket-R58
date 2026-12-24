#include "bdm_dienst.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const ERGEBNIS[] = {
    "OK", "VERBOTEN", "LEITUNG_LOW", "LEITUNG_HIGH", "UNRUHIG", "KEINE_ANTWORT",
    "SYNC_SCHWANKT", "TAKT_BEREICH", "ZEITFEHLER", "PEGELFEHLER", "STATUSFEHLER", "ZUSTAND",
};
static const char *const URTEIL[] = {"KEIN_URTEIL", "LAEUFT", "OFFEN", "GESPERRT", "RESETFEHLER", "UNKLAR"};
static const char *const ZUSTAND[] = {"HALTEN", "OFFEN", "GESPERRT", "FERTIG", "FEHLER"};

uint16_t bdm_crc(const char *text, size_t laenge)
{
    uint32_t c = 0xFFFFu;
    for (size_t i = 0; i < laenge; i++) {
        c ^= (uint32_t)(unsigned char)text[i] << 8;
        for (int k = 0; k < 8; k++) c = (c & 0x8000u) ? (c << 1 ^ 0x1021u) : c << 1;
        c &= 0xFFFFu;
    }
    return (uint16_t)c;
}

typedef struct {
    char *text;
    size_t n, max;
} puffer_t;

static void __attribute__((format(printf, 2, 3))) dazu(puffer_t *p, const char *format, ...)
{
    if (p->n >= p->max) return;
    va_list a;
    va_start(a, format);
    const int k = vsnprintf(p->text + p->n, p->max - p->n, format, a);
    va_end(a);
    p->n = k < 0 || (size_t)k >= p->max - p->n ? p->max : p->n + (size_t)k;
}

static void hex(puffer_t *p, const char *name, const uint8_t *w, size_t n)
{
    dazu(p, " %s=", name);
    for (size_t i = 0; i < n; i++) dazu(p, "%02X", w[i]);
}

static void kopf(puffer_t *p, const bdm_dienst_t *d, unsigned long nr, const char *ergebnis)
{
    dazu(p, "=%lu %s %s", nr, d->kennung, ergebnis);
}

static puffer_t puffer(char *text, size_t groesse)
{
    return (puffer_t){.text = text, .n = 0, .max = groesse - 6};  // 6 Zeichen für „*CRC“ und das Ende
}

static const char *fertig(puffer_t *p)
{
    if (p->n >= p->max) abort();  // Antwort passt nicht: Programmfehler, der Host-Test füllt die längste
    const uint16_t c = bdm_crc(p->text, p->n);
    snprintf(p->text + p->n, 6, "*%04X", (unsigned)c);
    return p->text;
}

static const char *ablehnen(bdm_dienst_t *d, unsigned long nr, const char *grund)
{
    puffer_t p = puffer(d->ablehnung, sizeof d->ablehnung);
    kopf(&p, d, nr, grund);
    return fertig(&p);
}

static void verbinden(bdm_dienst_t *d, puffer_t *p, unsigned long nr)
{
    bdm_befund_t f;
    bdm_verbinden(&d->kern, &f);
    kopf(p, d, nr, ERGEBNIS[f.ergebnis]);
    dazu(p, " urteil=%s anstieg=%lu laufzeit=%lu sync=", URTEIL[f.urteil], (unsigned long)f.anstieg,
         (unsigned long)d->kern.laufzeit);
    for (int i = 0; i < f.n_sync; i++) dazu(p, "%s%lu", i ? "," : "", (unsigned long)f.sync[i]);
    hex(p, "bdcscr", f.status, f.n_status);
    hex(p, "sdidh", f.sdidh, f.n_sdidh);
    hex(p, "sdidl", f.sdidl, f.n_sdidl);
    hex(p, "srs", f.srs, f.n_srs);
    hex(p, "fclkdiv", f.fclkdiv, f.n_fclkdiv);
    hex(p, "fstat", f.fstat, f.n_fstat);
    hex(p, "fsec", f.fsec, f.n_fsec);
    hex(p, "nvfsec", f.nvfsec, f.n_nvfsec);
}

static bdm_ergebnis_t block(bdm_dienst_t *d, const char *werte, uint8_t *daten, uint32_t *laenge)
{
    char bereich, *ende;
    if (werte[0] == '\0' || werte[1] != ' ') return BDM_VERBOTEN;
    bereich = werte[0];
    const unsigned long versatz = strtoul(werte + 2, &ende, 16);
    if (*ende != ' ') return BDM_VERBOTEN;
    const unsigned long n = strtoul(ende + 1, &ende, 10);
    const unsigned long groesse = bereich == 'F' ? BDM_FLASH_LAENGE : bereich == 'E' ? BDM_EEPROM_LAENGE : 0;
    if (*ende != '\0' || n > BDM_BLOCK_MAX || versatz >= groesse) return BDM_VERBOTEN;  // das Ende prüft bdm_block
    *laenge = (uint32_t)n;
    const uint32_t anfang = bereich == 'F' ? BDM_FLASH_ANFANG : BDM_EEPROM_ANFANG;
    return bdm_block(&d->kern, (uint16_t)(anfang + versatz), (uint32_t)n, daten);
}

static const char *ausfuehren(bdm_dienst_t *d, unsigned long nr, const char *befehl)
{
    puffer_t p = puffer(d->antwort, sizeof d->antwort);
    bdm_t *k = &d->kern;
    if (strcmp(befehl, "HALLO") == 0) {
        kopf(&p, d, nr, "OK");
        dazu(&p, " version=1 zustand=%s startpegel=%d %s", ZUSTAND[k->zustand], k->startpegel ? 1 : 0, d->geraet);
    } else if (strcmp(befehl, "LEITUNG") == 0) {
        bdm_leitung_t l = {0, 0, 0};
        const bdm_ergebnis_t e = bdm_leitungstest(k, &l);
        kopf(&p, d, nr, ERGEBNIS[e]);
        dazu(&p, " pulldown=%d pullup=%d getrieben=%d", l.pulldown, l.pullup, l.getrieben);
    } else if (strcmp(befehl, "VERBINDEN") == 0) {
        verbinden(d, &p, nr);
    } else if (strncmp(befehl, "BLOCK ", 6) == 0) {
        uint8_t daten[BDM_BLOCK_MAX] = {0};
        uint32_t n = 0;
        const bdm_ergebnis_t e = block(d, befehl + 6, daten, &n);
        kopf(&p, d, nr, ERGEBNIS[e]);
        dazu(&p, " sync=%lu status=%02X wiederholt=%lu", (unsigned long)k->sync, k->letzter_status,
             (unsigned long)k->wiederholt);
        if (e == BDM_OK) hex(&p, "daten", daten, n);
    } else if (strcmp(befehl, "REGISTER") == 0) {
        uint8_t w[BDM_REGISTER_MAX * BDM_REGISTER_LESEN] = {0};
        const bdm_ergebnis_t e = bdm_register_lesen(k, w);
        kopf(&p, d, nr, ERGEBNIS[e]);
        dazu(&p, " status=%02X", k->letzter_status);
        for (uint32_t i = 0; e == BDM_OK && i < bdm_register_anzahl; i++) {
            char name[8];
            snprintf(name, sizeof name, "r%04X", bdm_register[i]);
            hex(&p, name, &w[i * BDM_REGISTER_LESEN], BDM_REGISTER_LESEN);
        }
    } else if (strcmp(befehl, "ABSCHLUSS") == 0) {
        uint8_t a[3] = {0}, b[3] = {0}, c[3] = {0}, s[3] = {0};
        const bdm_ergebnis_t e = bdm_abschluss(k, a, b, c, s);
        kopf(&p, d, nr, ERGEBNIS[e]);
        dazu(&p, " status=%02X wiederholt=%lu", k->letzter_status, (unsigned long)k->wiederholt);
        if (e == BDM_OK) {
            hex(&p, "fclkdiv", a, 3);
            hex(&p, "fstat", b, 3);
            hex(&p, "ferstat", c, 3);
            hex(&p, "bdcscr", s, 3);
        }
    } else {
        kopf(&p, d, nr, "UNBEKANNT");
    }
    return fertig(&p);
}

void bdm_dienst_start(bdm_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel)
{
    memset(d, 0, sizeof *d);
    snprintf(d->kennung, sizeof d->kennung, "%08lX", (unsigned long)kennung);
    d->geraet = geraet;
    bdm_start(&d->kern, startpegel);
}

const char *bdm_dienst_zeile(bdm_dienst_t *d, const char *zeile)
{
    const size_t n = strlen(zeile);
    if (n == 0 || zeile[0] != ':') return NULL;
    const char *stern = strrchr(zeile, '*');
    char *ende = NULL;
    if (!stern || n >= BDM_ANFRAGE_MAX || strlen(stern) != 5 ||
        strtoul(stern + 1, &ende, 16) != bdm_crc(zeile, (size_t)(stern - zeile)) || *ende != '\0')
        return ablehnen(d, 0, "PRUEFSUMME");
    if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;

    char text[BDM_ANFRAGE_MAX];
    const size_t laenge = (size_t)(stern - zeile);
    memcpy(text, zeile, laenge);
    text[laenge] = '\0';
    const unsigned long nr = strtoul(text + 1, &ende, 10);
    if (*ende != ' ' || strlen(ende + 1) < 10 || ende[9] != ' ') return ablehnen(d, nr, "UNBEKANNT");
    char *kennung = ende + 1, *befehl = ende + 10;
    kennung[8] = '\0';
    for (char *c = befehl + strlen(befehl); c > befehl && c[-1] == ' ';) *--c = '\0';
    if (strcmp(befehl, "HALLO") != 0 && strcmp(kennung, d->kennung) != 0) return ablehnen(d, nr, "NEUSTART");
    memcpy(d->letzte_anfrage, zeile, n + 1);
    return ausfuehren(d, nr, befehl);
}
