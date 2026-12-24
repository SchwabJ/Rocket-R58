#include "schreiber_dienst.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const LEITUNG[] = {
    "OK", "VERBOTEN", "LEITUNG_LOW", "LEITUNG_HIGH", "UNRUHIG", "KEINE_ANTWORT",
    "SYNC_SCHWANKT", "TAKT_BEREICH", "ZEITFEHLER", "PEGELFEHLER", "STATUSFEHLER", "ZUSTAND",
};
static const char *const ERGEBNIS[] = {
    "OK", "VERBOTEN", "ZUSTAND", "LEITUNG", "KENNUNG", "TAKT", "SCHUTZ", "RUECKLESEN",
    "ZWEIFEL", "FLASHFEHLER", "HAENGT", "VERGLEICH", "FSEC",
};
static const char *const URTEIL[] = {"KEIN_URTEIL", "LAEUFT", "OFFEN", "GESPERRT", "RESETFEHLER", "UNKLAR"};
static const char *const ZUSTAND[] = {"HALTEN", "OFFEN", "FREI", "GESPERRT", "FERTIG", "FEHLER"};

uint16_t sb_crc(const void *daten, size_t laenge)
{
    const unsigned char *p = daten;
    uint32_t c = 0xFFFFu;
    for (size_t i = 0; i < laenge; i++) {
        c ^= (uint32_t)p[i] << 8;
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

static puffer_t puffer(char *text, size_t groesse)
{
    return (puffer_t){.text = text, .n = 0, .max = groesse - 6};  // 6 Zeichen für „*CRC“ und das Ende
}

static const char *fertig(puffer_t *p)
{
    if (p->n >= p->max) abort();  // Antwort passt nicht: Programmfehler, der Host-Test füllt die längste
    snprintf(p->text + p->n, 6, "*%04X", (unsigned)sb_crc(p->text, p->n));
    return p->text;
}

static const char *ablehnen(sb_dienst_t *d, unsigned long nr, const char *grund)
{
    puffer_t p = puffer(d->ablehnung, sizeof d->ablehnung);
    dazu(&p, "=%lu %s %s", nr, d->kennung, grund);
    return fertig(&p);
}

static int hexziffer(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// Ganze Bytes bis zum Zeilenende. false bei allem anderen
static bool bytes_lesen(const char *text, uint8_t *ziel, uint32_t max, uint32_t *n)
{
    for (*n = 0; *text; text += 2, (*n)++) {
        const int h = hexziffer(text[0]), l = h < 0 ? -1 : hexziffer(text[1]);
        if (l < 0 || *n >= max) return false;
        ziel[*n] = (uint8_t)(h << 4 | l);
    }
    return *n > 0;
}

// „<hex> “, gibt den Rest dahinter zurück oder NULL
static const char *zahl(const char *text, unsigned long *wert)
{
    char *ende;
    if (hexziffer(*text) < 0) return NULL;
    *wert = strtoul(text, &ende, 16);
    return *ende == ' ' ? ende + 1 : NULL;
}

static void verbinden(sb_dienst_t *d, puffer_t *p)
{
    bdm_befund_t f;
    sb_verbinden(&d->kern, &f);
    dazu(p, "%s urteil=%s warm=%d anstieg=%lu laufzeit=%lu sync=", LEITUNG[f.ergebnis], URTEIL[f.urteil], d->kern.warm,
         (unsigned long)f.anstieg, (unsigned long)d->kern.b.laufzeit);
    for (int i = 0; i < f.n_sync; i++) dazu(p, "%s%lu", i ? "," : "", (unsigned long)f.sync[i]);
    hex(p, "bdcscr", f.status, f.n_status);
    hex(p, "sdidh", f.sdidh, f.n_sdidh);
    hex(p, "sdidl", f.sdidl, f.n_sdidl);
    hex(p, "srs", f.srs, f.n_srs);
    hex(p, "fclkdiv", f.fclkdiv, f.n_fclkdiv);
    hex(p, "fstat", f.fstat, f.n_fstat);
    hex(p, "fsec", f.fsec, f.n_fsec);
    hex(p, "nvfsec", f.nvfsec, f.n_nvfsec);
    if (f.urteil == BDM_OFFEN) hex(p, "uuid", d->kern.uuid, sizeof d->kern.uuid);
}

static bdm_ergebnis_t block(sb_dienst_t *d, const char *werte, uint8_t *daten, uint32_t *laenge)
{
    if ((werte[0] != 'F' && werte[0] != 'E') || werte[1] != ' ') return BDM_VERBOTEN;
    unsigned long versatz;
    const char *rest = zahl(werte + 2, &versatz);
    if (!rest) return BDM_VERBOTEN;
    char *ende;
    const unsigned long n = strtoul(rest, &ende, 10);
    const bool flash = werte[0] == 'F';
    if (*ende != '\0' || n > BDM_BLOCK_MAX || versatz >= (flash ? BDM_FLASH_LAENGE : BDM_EEPROM_LAENGE)) return BDM_VERBOTEN;
    *laenge = (uint32_t)n;
    return sb_lesen(&d->kern, (uint16_t)((flash ? BDM_FLASH_ANFANG : BDM_EEPROM_ANFANG) + versatz), (uint32_t)n, daten);
}

static sb_ergebnis_t daten(sb_dienst_t *d, const char *werte)
{
    unsigned long versatz;
    const char *rest = zahl(werte, &versatz);
    uint8_t w[SB_DATEN_MAX];
    uint32_t n;
    if (!rest || !bytes_lesen(rest, w, sizeof w, &n) || versatz >= SB_SEKTOR || versatz + n > SB_SEKTOR) return SB_VERBOTEN;
    if (versatz == 0) memset(d->gefuellt, 0, sizeof d->gefuellt);
    for (uint32_t i = 0; i < n; i++) {
        d->kern.soll[versatz + i] = w[i];
        d->gefuellt[(versatz + i) / 8] |= (uint8_t)(1u << (versatz + i) % 8);
    }
    return SB_OK;
}

static sb_ergebnis_t sektor(sb_dienst_t *d, const char *werte)
{
    unsigned long adresse, summe, zuletzt = SB_KEINE_PHRASE;
    const char *rest = zahl(werte, &adresse);
    if (rest) rest = zahl(rest, &summe);
    if (!rest || adresse > 0xFFFFu) return SB_VERBOTEN;
    if (strcmp(rest, "-") != 0) {
        char *ende;
        zuletzt = strtoul(rest, &ende, 16);
        if (hexziffer(*rest) < 0 || *ende != '\0' || zuletzt >= SB_SEKTOR) return SB_VERBOTEN;
    }
    // Der Puffer muss ganz und unverfälscht da sein, bevor irgendetwas gelöscht wird
    for (size_t i = 0; i < sizeof d->gefuellt; i++)
        if (d->gefuellt[i] != 0xFF) return SB_VERBOTEN;
    if (sb_crc(d->kern.soll, SB_SEKTOR) != summe) return SB_VERBOTEN;
    const sb_ergebnis_t e = sb_sektor(&d->kern, (uint16_t)adresse, (uint16_t)zuletzt);
    memset(d->gefuellt, 0, sizeof d->gefuellt);
    return e;
}

static void schreibstand(puffer_t *p, const sb_t *k, sb_ergebnis_t e)
{
    dazu(p, "%s bdm=%s status=%02X fstat=%02X versuche=%lu wiederholt=%lu", ERGEBNIS[e], LEITUNG[k->bdm], k->b.letzter_status,
         k->fstat, (unsigned long)k->versuche, (unsigned long)k->b.wiederholt);
}

static const char *ausfuehren(sb_dienst_t *d, unsigned long nr, const char *befehl)
{
    puffer_t p = puffer(d->antwort, sizeof d->antwort);
    sb_t *k = &d->kern;
    k->bdm = BDM_OK;
    dazu(&p, "=%lu %s ", nr, d->kennung);
    if (strcmp(befehl, "HALLO") == 0) {
        dazu(&p, "OK version=S2 zustand=%s startpegel=%d %s", ZUSTAND[k->zustand], k->startpegel ? 1 : 0, d->geraet);
    } else if (strcmp(befehl, "LEITUNG") == 0) {
        bdm_leitung_t l = {0, 0, 0};
        const bdm_ergebnis_t e = sb_leitungstest(k, &l);
        dazu(&p, "%s pulldown=%d pullup=%d getrieben=%d", LEITUNG[e], l.pulldown, l.pullup, l.getrieben);
    } else if (strcmp(befehl, "VERBINDEN") == 0) {
        verbinden(d, &p);
    } else if (strncmp(befehl, "BLOCK ", 6) == 0) {
        uint8_t w[BDM_BLOCK_MAX] = {0};
        uint32_t n = 0;
        const bdm_ergebnis_t e = block(d, befehl + 6, w, &n);
        dazu(&p, "%s sync=%lu status=%02X wiederholt=%lu", LEITUNG[e], (unsigned long)k->b.sync, k->b.letzter_status,
             (unsigned long)k->b.wiederholt);
        if (e == BDM_OK) hex(&p, "daten", w, n);
    } else if (strcmp(befehl, "REGISTER") == 0) {
        uint8_t w[BDM_REGISTER_MAX * BDM_REGISTER_LESEN] = {0};
        const bdm_ergebnis_t e = sb_register(k, w);
        dazu(&p, "%s status=%02X", LEITUNG[e], k->b.letzter_status);
        for (uint32_t i = 0; e == BDM_OK && i < bdm_register_anzahl; i++) {
            char name[8];
            snprintf(name, sizeof name, "r%04X", bdm_register[i]);
            hex(&p, name, &w[i * BDM_REGISTER_LESEN], BDM_REGISTER_LESEN);
        }
    } else if (strncmp(befehl, "FREIGABE ", 9) == 0) {
        uint8_t uuid[8];
        uint32_t n = 0;
        const bool ok = bytes_lesen(befehl + 9, uuid, sizeof uuid, &n) && n == sizeof uuid;
        schreibstand(&p, k, ok ? sb_freigeben(k, uuid) : SB_VERBOTEN);
        dazu(&p, " sync=%lu fdiv=%02X fprot=%02X eeprot=%02X ics_s=%02X", (unsigned long)k->b.sync, k->fdiv, k->fprot,
             k->eeprot, k->ics_s);
    } else if (strncmp(befehl, "DATEN ", 6) == 0) {
        dazu(&p, "%s", ERGEBNIS[daten(d, befehl + 6)]);
    } else if (strncmp(befehl, "SEKTOR ", 7) == 0) {
        schreibstand(&p, k, sektor(d, befehl + 7));
        dazu(&p, " geloescht=%lu programmiert=%lu", (unsigned long)k->geloescht, (unsigned long)k->programmiert);
    } else if (strncmp(befehl, "EEPROM ", 7) == 0) {
        unsigned long versatz = 0;
        uint8_t w[SB_DATEN_MAX];
        uint32_t n = 0;
        const char *rest = zahl(befehl + 7, &versatz);
        const bool ok = rest && bytes_lesen(rest, w, sizeof w, &n) && versatz < BDM_EEPROM_LAENGE;
        schreibstand(&p, k, ok ? sb_eeprom(k, (uint32_t)versatz, w, n) : SB_VERBOTEN);
    } else if (strcmp(befehl, "ABSCHLUSS") == 0) {
        uint8_t w[4] = {0};
        const sb_ergebnis_t e = sb_abschluss(k, &w[0], &w[1], &w[2], &w[3]);
        dazu(&p, "%s bdm=%s fstat=%02X ferstat=%02X nvfsec=%02X bdcscr=%02X wiederholt=%lu", ERGEBNIS[e], LEITUNG[k->bdm],
             w[0], w[1], w[2], w[3], (unsigned long)k->b.wiederholt);
    } else {
        dazu(&p, "UNBEKANNT");
    }
    return fertig(&p);
}

void sb_dienst_start(sb_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel)
{
    memset(d, 0, sizeof *d);
    snprintf(d->kennung, sizeof d->kennung, "%08lX", (unsigned long)kennung);
    d->geraet = geraet;
    sb_start(&d->kern, startpegel);
}

const char *sb_dienst_zeile(sb_dienst_t *d, const char *zeile)
{
    const size_t n = strlen(zeile);
    if (n == 0 || zeile[0] != ':') return NULL;
    const char *stern = strrchr(zeile, '*');
    char *ende = NULL;
    if (!stern || n >= SB_ANFRAGE_MAX || strlen(stern) != 5 ||
        strtoul(stern + 1, &ende, 16) != sb_crc(zeile, (size_t)(stern - zeile)) || *ende != '\0')
        return ablehnen(d, 0, "PRUEFSUMME");
    if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;

    char text[SB_ANFRAGE_MAX];
    const size_t laenge = (size_t)(stern - zeile);
    memcpy(text, zeile, laenge);
    text[laenge] = '\0';
    const unsigned long nr = strtoul(text + 1, &ende, 10);
    if (*ende != ' ' || strlen(ende + 1) < 10 || ende[9] != ' ') return ablehnen(d, nr, "UNBEKANNT");
    char *kennung = ende + 1, *befehl = ende + 10;
    kennung[8] = '\0';
    if (strcmp(befehl, "HALLO") != 0 && strcmp(kennung, d->kennung) != 0) return ablehnen(d, nr, "NEUSTART");
    memcpy(d->letzte_anfrage, zeile, n + 1);
    return ausfuehren(d, nr, befehl);
}
