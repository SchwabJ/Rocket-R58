// Rahmen, Zahlen und Puffer sind die des Schreibers. Seine Befehle (SEKTOR, FREIGABE …) nimmt dieses Programm nicht an.
#include "../../bdm_schreiber/kern/schreiber_dienst.c"

#include "loescher_dienst.h"

static const char *const LAGE[] = {"UNBEKANNT", "GESPERRT", "RESETFEHLER", "OFFEN", "OFFEN_BIS_AUS"};

static const char *const VORPROBE[] = {"OFFEN", "GUT", "REGISTER", "SPANNUNG"};

static const char *lo_zustand(const lo_t *l)
{
    return l->geloescht ? "GELOESCHT" : ZUSTAND[l->s.zustand];
}

static void lo_befund(lo_t *l, puffer_t *p)
{
    bdm_befund_t f;
    lo_verbinden(l, &f);
    dazu(p, "%s lage=%s warm=%d geloescht=%d anstieg=%lu laufzeit=%lu sync=", LEITUNG[f.ergebnis], LAGE[l->lage], l->s.warm, l->geloescht,
         (unsigned long)f.anstieg, (unsigned long)l->s.b.laufzeit);
    for (int i = 0; i < f.n_sync; i++) dazu(p, "%s%lu", i ? "," : "", (unsigned long)f.sync[i]);
    hex(p, "bdcscr", f.status, f.n_status);
    hex(p, "sdidh", f.sdidh, f.n_sdidh);
    hex(p, "sdidl", f.sdidl, f.n_sdidl);
    hex(p, "srs", f.srs, f.n_srs);
    hex(p, "fclkdiv", f.fclkdiv, f.n_fclkdiv);
    hex(p, "fstat", f.fstat, f.n_fstat);
    hex(p, "fsec", f.fsec, f.n_fsec);
    hex(p, "nvfsec", f.nvfsec, f.n_nvfsec);
    if (l->lage == LO_UNBEKANNT) return;
    hex(p, "fprot", &l->fprot, 1);
    hex(p, "eeprot", &l->eeprot, 1);
    hex(p, "uuid", l->s.uuid, sizeof l->s.uuid);
}

static void lo_stand(puffer_t *p, const lo_t *l, sb_ergebnis_t e)
{
    schreibstand(p, &l->s, e);
    dazu(p, " bei=%04X loeschungen=%lu geloescht=%d fprot=%02X eeprot=%02X fdiv=%02X vorprobe=%s stufe=%u einbruch=%d", l->fehler_bei, (unsigned long)l->loeschungen,
         l->geloescht, l->s.fprot, l->s.eeprot, l->s.fdiv, VORPROBE[l->vorprobe], l->stufe, l->einbruch);
}

static bool lo_hex4(const char *text, unsigned long *wert)
{
    uint8_t w[2];
    uint32_t n;
    if (!bytes_lesen(text, w, sizeof w, &n) || n != 2) return false;
    *wert = (unsigned long)w[0] << 8 | w[1];
    return true;
}

static sb_ergebnis_t lo_loeschbefehl(lo_dienst_t *d, const char *werte)
{
    char text[17];
    uint8_t uuid[8];
    uint32_t n;
    unsigned long summe;
    if (strlen(werte) != 21 || werte[16] != ' ') return SB_VERBOTEN;
    memcpy(text, werte, 16);
    text[16] = '\0';
    if (!bytes_lesen(text, uuid, sizeof uuid, &n) || n != sizeof uuid || !lo_hex4(werte + 17, &summe)) return SB_VERBOTEN;
    if (lo_abbild(&d->kern, (uint16_t)summe)) return SB_VERBOTEN;  // unmittelbar vor dem Löschen noch einmal
    return lo_loeschen(&d->kern, uuid);
}

static const char *lo_ausfuehren(lo_dienst_t *d, unsigned long nr, const char *befehl)
{
    puffer_t p = puffer(d->antwort, sizeof d->antwort);
    lo_t *l = &d->kern;
    sb_t *k = &l->s;
    unsigned long zahlwert = 0;
    k->bdm = BDM_OK;
    dazu(&p, "=%lu %s ", nr, d->kennung);
    if (strcmp(befehl, "HALLO") == 0) {
        dazu(&p, "OK version=L2 zustand=%s startpegel=%d %s", lo_zustand(l), k->startpegel ? 1 : 0, d->geraet);
    } else if (strcmp(befehl, "LEITUNG") == 0) {
        bdm_leitung_t t = {0, 0, 0};
        const bdm_ergebnis_t e = sb_leitungstest(k, &t);
        dazu(&p, "%s pulldown=%d pullup=%d getrieben=%d", LEITUNG[e], t.pulldown, t.pullup, t.getrieben);
    } else if (strcmp(befehl, "VERBINDEN") == 0) {
        lo_befund(l, &p);
    } else if (strncmp(befehl, "DATEN ", 6) == 0) {
        uint8_t w[SB_DATEN_MAX];
        uint32_t n = 0;
        const char *rest = zahl(befehl + 6, &zahlwert);
        const bool ok = rest && bytes_lesen(rest, w, sizeof w, &n) && zahlwert <= 0xFFFFu && lo_daten(l, (uint32_t)zahlwert, w, n);
        dazu(&p, "%s", ERGEBNIS[ok ? SB_OK : SB_VERBOTEN]);
    } else if (strncmp(befehl, "ABBILD ", 7) == 0) {
        const char *grund = lo_hex4(befehl + 7, &zahlwert) ? lo_abbild(l, (uint16_t)zahlwert) : "SUMME";
        dazu(&p, "%s grund=%s", ERGEBNIS[grund ? SB_VERBOTEN : SB_OK], grund ? grund : "-");
    } else if (strncmp(befehl, "LOESCHEN ", 9) == 0) {
        lo_stand(&p, l, lo_loeschbefehl(d, befehl + 9));
    } else if (strncmp(befehl, "FLASH ", 6) == 0) {
        lo_stand(&p, l, lo_hex4(befehl + 6, &zahlwert) ? lo_flash(l, (uint16_t)zahlwert) : SB_VERBOTEN);
    } else if (strcmp(befehl, "EEPROM") == 0) {
        lo_stand(&p, l, lo_eeprom(l));
    } else if (strncmp(befehl, "VERGLEICH ", 10) == 0) {
        char *ende;
        zahlwert = strtoul(befehl + 10, &ende, 10);
        lo_stand(&p, l, befehl[10] >= '0' && befehl[10] <= '9' && *ende == '\0' && zahlwert < LO_TEILE ? lo_vergleichen(l, (uint32_t)zahlwert) : SB_VERBOTEN);
    } else if (strcmp(befehl, "EINSTIEG") == 0) {
        lo_stand(&p, l, lo_einstieg(l));
    } else if (strncmp(befehl, "BLOCK ", 6) == 0) {
        uint8_t w[BDM_BLOCK_MAX] = {0};
        uint32_t n = 0;
        const char *rest = strlen(befehl) > 8 && befehl[7] == ' ' ? zahl(befehl + 8, &zahlwert) : NULL;
        char *ende = NULL;
        const unsigned long laenge = rest ? strtoul(rest, &ende, 10) : 0;
        const bool flash = befehl[6] == 'F';
        bdm_ergebnis_t e = BDM_VERBOTEN;
        if (rest && *ende == '\0' && laenge <= BDM_BLOCK_MAX && (flash || befehl[6] == 'E') &&
            zahlwert < (flash ? BDM_FLASH_LAENGE : BDM_EEPROM_LAENGE)) {
            n = (uint32_t)laenge;
            e = sb_lesen(k, (uint16_t)((flash ? BDM_FLASH_ANFANG : BDM_EEPROM_ANFANG) + zahlwert), n, w);
        }
        dazu(&p, "%s sync=%lu status=%02X wiederholt=%lu", LEITUNG[e], (unsigned long)k->b.sync, k->b.letzter_status,
             (unsigned long)k->b.wiederholt);
        if (e == BDM_OK) hex(&p, "daten", w, n);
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

static const char *lo_ablehnen(lo_dienst_t *d, unsigned long nr, const char *grund)
{
    puffer_t p = puffer(d->ablehnung, sizeof d->ablehnung);
    dazu(&p, "=%lu %s %s", nr, d->kennung, grund);
    return fertig(&p);
}

void lo_dienst_start(lo_dienst_t *d, uint32_t kennung, const char *geraet, bool startpegel)
{
    memset(d, 0, sizeof *d);
    snprintf(d->kennung, sizeof d->kennung, "%08lX", (unsigned long)kennung);
    d->geraet = geraet;
    lo_start(&d->kern, startpegel, &d->puffer);
}

const char *lo_dienst_zeile(lo_dienst_t *d, const char *zeile)
{
    const size_t n = strlen(zeile);
    if (n == 0 || zeile[0] != ':') return NULL;
    const char *stern = strrchr(zeile, '*');
    char *ende = NULL;
    if (!stern || n >= SB_ANFRAGE_MAX || strlen(stern) != 5 ||
        strtoul(stern + 1, &ende, 16) != sb_crc(zeile, (size_t)(stern - zeile)) || *ende != '\0')
        return lo_ablehnen(d, 0, "PRUEFSUMME");
    if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;  // Nie zweimal ausführen, was schon beantwortet ist

    char text[SB_ANFRAGE_MAX];
    const size_t laenge = (size_t)(stern - zeile);
    memcpy(text, zeile, laenge);
    text[laenge] = '\0';
    const unsigned long nr = strtoul(text + 1, &ende, 10);
    if (*ende != ' ' || strlen(ende + 1) < 10 || ende[9] != ' ') return lo_ablehnen(d, nr, "UNBEKANNT");
    char *kennung = ende + 1, *befehl = ende + 10;
    kennung[8] = '\0';
    if (strcmp(befehl, "HALLO") != 0 && strcmp(kennung, d->kennung) != 0) return lo_ablehnen(d, nr, "NEUSTART");
    memcpy(d->letzte_anfrage, zeile, n + 1);
    return lo_ausfuehren(d, nr, befehl);
}
