// Der Lauf am Chip über CNP, siehe n_cnp.h. Reihenfolge und alle Prüfungen am Chip macht der Kern des Löschers
// (werkzeuge/bdm_loescher/kern/loescher_kern.c): Er schreibt die Phrase, die den Chip offen hält, unmittelbar nach dem Löschen und
// den Resetvektor erst nach dem Vergleich von allem anderen. Hier steht nur, was wann drankommt und wann Schluss ist.
#include <stdio.h>
#include <string.h>

#include "ansehen_kern.h"
#include "bdm_port.h"
#include "loescher_kern.h"
#include "n_cnp.h"

#define DURCHGAENGE 5
#define NEU_EINSTEIGEN "USB abziehen, 10 s warten, Piepser wiederholen, Brücke stecken, USB einstecken, Chip ansehen."

static lo_t s_l;   // samt Bitebene im internen RAM (.bss)

_Static_assert(NC_FLASH == BDM_FLASH_LAENGE && NC_EEPROM == BDM_EEPROM_LAENGE && sizeof(lo_bild_t) == NC_FLASH + NC_EEPROM, "Abbild");

static void hex(char ziel[NC_CHIP], const uint8_t u[8])
{
    for (int i = 0; i < 8; i++) snprintf(ziel + 2 * i, 3, "%02X", u[i]);
}

static const char *leitung(bdm_ergebnis_t e)
{
    switch (e) {
    case BDM_LEITUNG_LOW: return "Die Leitung bleibt auf low: Brücke steckt noch, oder der Chip hat keine Spannung.";
    case BDM_LEITUNG_HIGH: return "Die Leitung lässt sich nicht auf low ziehen. Drähte prüfen.";
    case BDM_KEINE_ANTWORT: return "Der Chip antwortet nicht. Drähte prüfen.";
    case BDM_STATUSFEHLER: return "Der Chip steht nicht im Hintergrundmodus.";
    default: return "Die Verbindung zum Chip ist gestört. Drähte prüfen.";
    }
}

static void melden(n_cnp_t *c, void (*wie)(n_cnp_t *, const char *), const char *text)
{
    c->pf.sperren(c->pf.ctx);
    wie(c, text);
    c->pf.freigeben(c->pf.ctx);
}

static void fertig(n_cnp_t *c, const char *text) { nc_fertig(c, NULL, text); }

// ------------------------------------------------------------------ Ansehen
static nc_software_t software(const an_befund_t *z)
{
    if (z->a.lage == LO_RESETFEHLER) return NC_SW_UNLESBAR;
    if (z->a.lage == LO_GESPERRT) return !z->a.warm && z->a.fsec == 0xFC ? NC_SW_ROCKET : NC_SW_UNLESBAR;  // FC = gesperrt ab Werk
    const uint32_t v = (uint32_t)z->vektor[0] << 8 | z->vektor[1];
    if (v == 0xFFFF) return NC_SW_LEER;
    return v >= LO_LADER && v < LO_LADER_ENDE && memcmp(z->anfang, "R58H", 4) == 0 ? NC_SW_EIGENE : NC_SW_FREMD;
}

static void ansehen(n_cnp_t *c)
{
    static an_befund_t z;
    static const char *const text[] = {
        [NC_SW_UNBEKANNT] = "",
        [NC_SW_ROCKET] = "Chip gefunden und gesperrt. Rockets Software ist darauf und nicht lesbar.",
        [NC_SW_EIGENE] = "Chip gefunden. Unsere Software ist darauf.",
        [NC_SW_LEER] = "Chip gefunden. Er trägt kein vollständiges Programm.",
        [NC_SW_UNLESBAR] = "Chip gefunden. Ein Löschen wurde abgebrochen.",
        [NC_SW_FREMD] = "Chip gefunden. Darauf ist fremde, lesbare Software. Erst auslesen und sichern.",
    };
    nc_schritt(c, NC_S_EINSTIEG, 10);
    if (!an_ansehen(&z)) {
        if (z.f.ergebnis == BDM_LEITUNG_LOW) melden(c, nc_bruecke, leitung(BDM_LEITUNG_LOW));
        else melden(c, nc_gescheitert, z.f.ergebnis == BDM_OK ? "Der Chip läuft oder ist nicht der erwartete. " NEU_EINSTEIGEN : leitung(z.f.ergebnis));
        return;
    }
    nc_ansicht_t a = {.gesperrt = z.a.lage == LO_GESPERRT || z.a.lage == LO_RESETFEHLER, .fsec = z.a.fsec, .fprot = z.a.fprot,
                      .eeprot = z.a.eeprot, .software = software(&z)};
    a.sdid = (uint16_t)((z.f.sdidh[0] << 8 | z.f.sdidl[0]) & 0x0FFF);  // die oberen vier Bits sind die Maskenrevision [RM SIM_SDIDH]
    memcpy(a.uuid, z.a.uuid, sizeof a.uuid);
    hex(a.chip, a.uuid);
    // Fiel der Strom beim Löschen oder in der letzten Phrase weg, sieht der Rest wie Rockets oder fremde Software aus. Angefangen haben
    // ihn wir selbst: Er darf neu bespielt werden. Auch unsere Software zählt nicht als fertig, solange der Vergleich nie bestanden wurde:
    // Kopf und Resetvektor können stimmen und der Rest nicht
    const bool unfertig = strcmp(c->angefangen, a.chip) == 0;
    if (unfertig && a.software != NC_SW_LEER) a.software = NC_SW_UNLESBAR;
    c->pf.sperren(c->pf.ctx);
    nc_fertig(c, &a, unfertig ? "Chip gefunden. Das letzte Aufspielen wurde nicht fertig." : text[a.software]);
    c->pf.freigeben(c->pf.ctx);
}

// ------------------------------------------------------------------ Aufspielen
typedef enum { GUT, NOCHMAL, SCHLUSS } gang_t;

static const char *ergebnis(const lo_t *l, sb_ergebnis_t e)
{
    if (l->vorprobe == LO_VP_SPANNUNG) return "Der Chip meldet zu wenig Spannung. Drähte und USB-Anschluss prüfen.";
    if (l->vorprobe == LO_VP_REGISTER) return "Der Chip nimmt die Einstellungen für Spannungswarnung oder RESET-Pin nicht an.";
    switch (e) {
    case SB_LEITUNG: return leitung(l->s.bdm);
    case SB_SCHUTZ: return "Flash oder EEPROM sind geschützt, und der Schutz lässt sich nicht aufheben.";
    case SB_VERGLEICH: return "Zurückgelesen steht etwas anderes im Chip.";
    case SB_KENNUNG: return "Die Chipnummer passt nicht.";
    default: return "Ein Befehl am Chip ist gescheitert.";
    }
}

// Alles noch einmal lesen und mit dem Abbild vergleichen, jetzt samt Resetvektor
static bool zurueckgelesen(n_cnp_t *c, lo_t *l, bool *schwach)
{
    uint8_t w[BDM_BLOCK_MAX], z[4];
    for (uint32_t v = 0; v < sizeof(lo_bild_t); v += sizeof w) {
        const bool flash = v < NC_FLASH;
        if (sb_lesen(&l->s, (uint16_t)(flash ? BDM_FLASH_ANFANG + v : BDM_EEPROM_ANFANG + (v - NC_FLASH)), sizeof w, w) != BDM_OK) return false;
        if (memcmp(w, c->abbild.bild + v, sizeof w) != 0) return false;
        if (v % 1024 == 0) {
            nc_schritt(c, NC_S_PRUEFEN, 80 + v * 19 / sizeof(lo_bild_t));
            c->pf.atmen(c->pf.ctx);
        }
    }
    if (sb_abschluss(&l->s, &z[0], &z[1], &z[2], &z[3]) != SB_OK) return false;
    *schwach = z[1] & 1;                     // SFDIF: Der Chip hat beim Lesen ein einzelnes Bit ausgeglichen [RM S. 112]
    return z[0] == 0x80 && !(z[1] & 2) && z[2] == 0xFE && z[3] == 0xC8;
}

// Von der Verbindung bis zum Resetvektor. *g sagt, woran es lag
static gang_t durchgang(n_cnp_t *c, lo_t *l, const char **g, bool *schwach)
{
    bdm_befund_t f;
    char chip[NC_CHIP];
    const bool erster = l->loeschungen == 0;
    nc_schritt(c, NC_S_EINSTIEG, 2);
    lo_verbinden(l, &f);
    if (l->lage == LO_UNBEKANNT) {
        *g = f.ergebnis == BDM_OK ? "Der Chip läuft oder ist nicht der erwartete." : leitung(f.ergebnis);
        // Reset bei anliegender Spannung: Der Chip kommt erst nach dem nächsten Einschalten wieder in den Hintergrundmodus
        return erster || f.ergebnis == BDM_OK || f.ergebnis == BDM_STATUSFEHLER ? SCHLUSS : NOCHMAL;
    }
    const char *a = lo_abbild(l, c->abbild.summe);
    if (a) {
        *g = "Das Abbild in dieser Firmware ist nicht in Ordnung.";
        return SCHLUSS;
    }
    hex(chip, l->s.uuid);
    if (erster) {
        *g = nc_darf(c, chip);
        if (*g) return SCHLUSS;
        if (!c->pf.merken(c->pf.ctx, chip)) {   // sonst hielte der ESP einen halb beschriebenen Chip nach einem Neustart für fertig
            *g = "Der Speicher im ESP nimmt nichts an. ESP neu starten.";
            return SCHLUSS;
        }
    }
    nc_schritt(c, NC_S_LOESCHEN, 4);
    sb_ergebnis_t e = lo_loeschen(l, c->auftrag);   // liest die Chipnummer selbst noch einmal
    if (e != SB_OK) {
        *g = ergebnis(l, e);
        // Nach einem abgebrochenen Löschen hilft nur Aus- und Einschalten. Ist der Chip noch warm, meldet er nur „gesperrt“
        if (e == SB_SCHUTZ && (l->lage == LO_RESETFEHLER || l->loeschungen || c->angefangen[0])) {
            *g = "Der Chip kam ganz geschützt hoch. Nicht aufgeben: stromlos machen und neu einsteigen, mindestens zehnmal.";
            return SCHLUSS;
        }
        return l->loeschungen == 0 ? SCHLUSS : NOCHMAL;
    }
    for (uint32_t i = 0; i < 64 && e == SB_OK; i++) {
        nc_schritt(c, NC_S_SCHREIBEN, 6 + i * 54 / 64);
        e = lo_flash(l, (uint16_t)(BDM_FLASH_ANFANG + i * SB_SEKTOR));
        c->pf.atmen(c->pf.ctx);
    }
    if (e == SB_OK) e = lo_eeprom(l);
    for (uint32_t i = 0; i < LO_TEILE && e == SB_OK; i++) {
        nc_schritt(c, NC_S_PRUEFEN, 62 + i * 18 / LO_TEILE);
        e = lo_vergleichen(l, i);
        c->pf.atmen(c->pf.ctx);
    }
    if (e == SB_OK) e = lo_einstieg(l);
    if (e == SB_OK && !zurueckgelesen(c, l, schwach)) e = SB_VERGLEICH;
    if (e != SB_OK) *g = ergebnis(l, e);
    return e == SB_OK ? GUT : NOCHMAL;
}

static void aufspielen(n_cnp_t *c)
{
    const char *g = "";
    bool schwach = false;
    char text[sizeof c->text];
    lo_t *l = &s_l;
    const bool vorher = c->angefangen[0] != 0;   // schon ein früherer Lauf blieb unfertig
    memset(l, 0, sizeof *l);
    lo_start_fest(l, false, (const lo_bild_t *)(const void *)c->abbild.bild);
    gang_t e = NOCHMAL;
    for (int n = 0; n < DURCHGAENGE && e == NOCHMAL; n++) e = durchgang(c, l, &g, &schwach);
    if (l->s.b.z.luecke) bdm_warte_bis(bdm_takt() + l->s.b.z.luecke);  // erst, wenn der Chip nicht mehr treibt [RM S. 608]
    bdm_halten();   // BKGD bleibt low: Der Chip läuft hier nicht an
    const bool neu = e == SCHLUSS;
    if (e == GUT) {
        c->pf.merken(c->pf.ctx, NULL);
        c->angefangen[0] = 0;
        snprintf(text, sizeof text, "Version %s ist im Chip, Byte für Byte geprüft.%s%s", c->abbild.version,
                 l->einbruch ? " Die Spannung brach beim Löschen kurz ein." : "",
                 schwach ? " Ein einzelnes Bit musste der Chip dabei ausgleichen: noch einmal aufspielen." : "");
        melden(c, fertig, text);
        return;
    }
    if (l->loeschungen == 0) {
        if (!vorher) c->pf.merken(c->pf.ctx, NULL);
        snprintf(text, sizeof text, "%s %s%s", vorher ? "Der Chip trägt noch kein vollständiges Programm, nie so ans Netz." : "Nichts verändert.", g,
                 vorher && l->vorprobe >= LO_VP_REGISTER ? " " NEU_EINSTEIGEN : "");
    } else {
        hex(c->angefangen, c->auftrag);
        snprintf(text, sizeof text, "Der Chip trägt kein vollständiges Programm, nie so ans Netz. %s%s", g, neu ? " " NEU_EINSTEIGEN : " Alles stecken lassen, Chip ansehen und noch einmal aufspielen.");
    }
    melden(c, nc_gescheitert, text);
}

void nc_lauf(n_cnp_t *c)
{
    if (!nc_aktiv(c)) return;
    if (c->pf.versorgt(c->pf.ctx)) melden(c, nc_gescheitert, "Maschine liefert Strom.");
    else if (c->art == NC_ANSEHEN) ansehen(c);
    else aufspielen(c);
}
