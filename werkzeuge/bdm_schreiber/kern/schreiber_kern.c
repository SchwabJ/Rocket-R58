// Die Bitebene, SYNC, Verbindungsbeweis und Lesebefehle kommen unverändert aus dem Leser. Er wird als Quelltext
// eingebunden, damit beide Werkzeuge dieselben Zeiten haben und der Leser selbst nur lesen kann.
#include "../../bdm_leser/kern/bdm_kern.c"

#include "schreiber_kern.h"

// Einziger zusätzlicher BDC-Befehl: C1/AAAA/WD/d/SS [RM S. 611]
#define BYTE_SCHREIBEN 0xC1u

#define R_FCCOBIX 0x3022u
#define R_FPROT 0x3028u
#define R_EEPROT 0x3029u
#define R_FCCOBHI 0x302Au
#define R_FCCOBLO 0x302Bu
#define R_ICS_S 0x303Cu
#define R_UUID 0x30F8u

#define CCIF 0x80u           // Befehl fertig; eine geschriebene 1 startet [RM S. 82, 111]
#define FEHLERMARKEN 0x30u   // ACCERR, FPVIOL [RM S. 111–112]
#define FDIVLD 0x80u         // [RM S. 108]
#define LESEMARKEN 0x03u     // DFDIF, SFDIF: bleiben stehen, bis man eine 1 hineinschreibt [RM S. 112–113]
#define DFDIF 0x02u          // beim Lesen zwei falsche Bits auf einmal, nicht mehr korrigierbar
#define FPROT_FREI 0xA4u     // FPOPEN, FPHDIS, FPLDIS = 1: kein Schutz [RM Tab. 4-12 S. 86]
#define EEPROT_FREI 0x80u    // DPOPEN = 1: kein Schutz [RM S. 115]

// Die einzigen Flash-Befehle dieses Programms [RM Tab. 4-9 S. 83–84]
#define NVM_FLASH_PROGRAMMIEREN 0x06u
#define NVM_FLASH_SEKTOR 0x0Au
#define NVM_EEPROM_PROGRAMMIEREN 0x11u
#define NVM_EEPROM_SEKTOR 0x12u

#define VERSUCHE_LADEN 4
#define VERSUCHE_SEKTOR 3

// ------------------------------------------------------------------ Takt

// FCLKDIV teilt den Bustakt auf rund 1 MHz [RM S. 81]. Im Hintergrundmodus ist der BDC-Takt der Bustakt (CLKSW = 1,
// Teil des geprüften Status 0xC8), die SYNC-Messung liefert ihn also direkt. Erlaubt sind 0,8–1,05 MHz [DS Tab. 13].
// Kleinster Teiler, der auch bei 2 % Abweichung unter 1,05 MHz bleibt. Das ist der Wert aus RM Tab. 4-7 oder einer mehr:
// Die Tabelle lässt an den Bandgrenzen bis 1,15 MHz zu, mehr als das Datenblatt.
uint8_t sb_fdiv(uint32_t sync)
{
    const uint32_t khz = (uint32_t)((uint64_t)(BDM_TAKT_HZ / 1000u) * 128u / sync);
    uint32_t n = 0;
    while (khz * 102u > 105000u * (n + 1u)) n++;
    return (uint8_t)n;
}

// Dauer eines Flash-Befehls nach DS Tab. 14: Takte des Flash-Controllers und Bustakte, in µs aufgerundet
static uint32_t dauer_us(const sb_t *s, uint32_t nvm, uint32_t bus)
{
    const uint64_t takte = (uint64_t)nvm * (s->fdiv + 1u) + bus;
    return (uint32_t)(takte * s->b.sync / (128u * (uint64_t)(BDM_TAKT_HZ / 1000000u))) + 1u;
}

// ------------------------------------------------------------------ Register schreiben

// Der Löscher (../../bdm_loescher) trägt hier einzelne Werte für seine Prüfung vor dem Löschen ein. Der Schreiber hat keine.
#ifndef SB_ZUSATZ
#define SB_ZUSATZ(adresse, wert) false
#endif

static bool schreiben_erlaubt(uint16_t adresse, uint8_t wert)
{
    switch (adresse) {
    case R_FCLKDIV: return wert <= 12u;  // 12 MHz, mehr lässt schon die SYNC-Prüfung nicht zu
    case R_FCCOBIX: return wert <= 5u;
    case R_FCCOBHI:
    case R_FCCOBLO: return true;
    case R_FSTAT: return wert == CCIF || wert == FEHLERMARKEN;
    case R_FERSTAT: return wert == LESEMARKEN;
    case R_FPROT:
    case R_EEPROT: return wert == 0xFFu;
    default: return SB_ZUSATZ(adresse, wert);
    }
}

// Einzige Stelle, die einen Schreibbefehl sendet, aufgebaut wie befehl() im Leser: eine Sperre je Befehl, Ruhe davor,
// jede Flanke und jeder Pegel geprüft. zweifel = der Chip kann den Wert schon übernommen haben, auch wenn ein Fehler kommt.
static BDM_SCHNELL bdm_ergebnis_t schreibbefehl(bdm_t *b, uint16_t adresse, uint8_t wert, uint8_t *status, bool *zweifel)
{
    *zweifel = false;
    if (!schreiben_erlaubt(adresse, wert)) return BDM_VERBOTEN;
    bdm_warte_bis(bdm_takt() + b->z.luecke);
    const uint32_t sperre = bdm_sperren();
    b->flanke = bdm_takt();
    b->abstand = 0;
    bdm_ergebnis_t e = byte_senden(b, BYTE_SCHREIBEN);
    if (e == BDM_OK) e = byte_senden(b, (uint8_t)(adresse >> 8));
    if (e == BDM_OK) e = byte_senden(b, (uint8_t)adresse);
    if (e == BDM_OK) {
        *zweifel = true;
        e = byte_senden(b, wert);
    }
    b->abstand += b->z.d;
    if (e == BDM_OK) e = byte_lesen(b, status);
    bdm_freigeben(sperre);
    return e;
}

static sb_ergebnis_t leitung(sb_t *s, bdm_ergebnis_t e)
{
    if (e == BDM_OK) return SB_OK;
    s->bdm = e;
    return e == BDM_VERBOTEN ? SB_VERBOTEN : SB_LEITUNG;
}

// Für alle Register außer dem Start: Derselbe Wert darf mehrmals ankommen, also wird nach einem Fehler wiederholt.
static sb_ergebnis_t register_schreiben(sb_t *s, uint16_t adresse, uint8_t wert)
{
    bdm_ergebnis_t e = BDM_OK;
    for (int i = 0; i < VERSUCHE; i++) {
        uint8_t status = 0;
        bool zweifel;
        e = schreibbefehl(&s->b, adresse, wert, &status, &zweifel);
        if (e == BDM_OK) {
            s->b.letzter_status = status;
            return status == STATUS_SOLL ? SB_OK : leitung(s, BDM_STATUSFEHLER);
        }
        if (e != BDM_ZEITFEHLER && e != BDM_PEGELFEHLER) break;
        s->b.wiederholt++;
    }
    return leitung(s, e);
}

static sb_ergebnis_t lesen(sb_t *s, uint16_t adresse, uint8_t *wert)
{
    return leitung(s, byte_holen(&s->b, adresse, wert));
}

// Der geladene Befehl steht in FCCOBIX und FCCOB und ist lesbar [RM S. 116]. Die Adressliste des Lesers kennt diese drei
// Register nicht, deshalb hier ein eigener Lesebefehl nur für sie, gleich aufgebaut.
static BDM_SCHNELL bdm_ergebnis_t pufferbefehl(bdm_t *b, uint16_t adresse, uint8_t *status, uint8_t *wert)
{
    if (adresse != R_FCCOBIX && adresse != R_FCCOBHI && adresse != R_FCCOBLO) return BDM_VERBOTEN;
    bdm_warte_bis(bdm_takt() + b->z.luecke);
    const uint32_t sperre = bdm_sperren();
    b->flanke = bdm_takt();
    b->abstand = 0;
    bdm_ergebnis_t e = byte_senden(b, BYTE_LESEN);
    if (e == BDM_OK) e = byte_senden(b, (uint8_t)(adresse >> 8));
    if (e == BDM_OK) e = byte_senden(b, (uint8_t)adresse);
    b->abstand += b->z.d;
    if (e == BDM_OK) e = byte_lesen(b, status);
    if (e == BDM_OK) e = byte_lesen(b, wert);
    bdm_freigeben(sperre);
    return e;
}

static sb_ergebnis_t puffer_lesen(sb_t *s, uint16_t adresse, uint8_t *wert)
{
    bdm_ergebnis_t e = BDM_OK;
    for (int i = 0; i < VERSUCHE; i++) {
        uint8_t status = 0;
        e = pufferbefehl(&s->b, adresse, &status, wert);
        if (e == BDM_OK) {
            s->b.letzter_status = status;
            return status == STATUS_SOLL ? SB_OK : leitung(s, BDM_STATUSFEHLER);
        }
        if (e != BDM_ZEITFEHLER && e != BDM_PEGELFEHLER) break;
        s->b.wiederholt++;
    }
    return leitung(s, e);
}

// ------------------------------------------------------------------ Flash-Befehle

static sb_ergebnis_t fertig_abwarten(sb_t *s, uint32_t frist_us)
{
    const uint32_t anfang = bdm_takt();
    for (;;) {
        const sb_ergebnis_t e = lesen(s, R_FSTAT, &s->fstat);  // sonst nichts: Flash liefert jetzt Unsinn [RM S. 93]
        if (e != SB_OK) return e;
        if (s->fstat & CCIF) return SB_OK;
        if (bdm_takt() - anfang > US(frist_us)) return SB_HAENGT;
    }
}

static sb_ergebnis_t laden_und_pruefen(sb_t *s, const uint8_t wort[6][2], uint8_t letzter)
{
    sb_ergebnis_t e = SB_OK;
    for (uint8_t i = 0; i <= letzter && e == SB_OK; i++) {
        e = register_schreiben(s, R_FCCOBIX, i);
        if (e == SB_OK) e = register_schreiben(s, R_FCCOBHI, wort[i][0]);
        if (e == SB_OK) e = register_schreiben(s, R_FCCOBLO, wort[i][1]);
    }
    // Vor dem Start zurücklesen, was der Controller wirklich ausführen würde. Ein einziges falsches Bit machte aus
    // „Sektor löschen“ (0x0A) sonst „alles löschen“ oder träfe einen fremden Sektor. Falsche Daten fängt der Vergleich danach.
    uint8_t w = 0;
    for (uint8_t i = 0; i < 2 && e == SB_OK; i++) {
        e = register_schreiben(s, R_FCCOBIX, i);
        if (e == SB_OK) e = puffer_lesen(s, R_FCCOBHI, &w);
        if (e == SB_OK && w != wort[i][0]) return SB_RUECKLESEN;
        if (e == SB_OK) e = puffer_lesen(s, R_FCCOBLO, &w);
        if (e == SB_OK && w != wort[i][1]) return SB_RUECKLESEN;
    }
    if (e == SB_OK) e = register_schreiben(s, R_FCCOBIX, letzter);
    if (e == SB_OK) e = puffer_lesen(s, R_FCCOBIX, &w);
    if (e == SB_OK && w != letzter) return SB_RUECKLESEN;
    if (e == SB_OK) e = lesen(s, R_FCLKDIV, &w);
    if (e == SB_OK && w != (FDIVLD | s->fdiv)) return SB_TAKT;
    // Nie löschen, was danach nicht mehr zu beschreiben wäre
    if (e == SB_OK && wort[0][0] == NVM_FLASH_SEKTOR) {
        e = lesen(s, R_FPROT, &w);
        if (e == SB_OK && (w & FPROT_FREI) != FPROT_FREI) return SB_SCHUTZ;
    }
    return e;
}

// Startet den geladenen Befehl. Ein Fehler vor dem Wert ist harmlos und wird wiederholt. Ab dem Wert ist offen, ob der Chip
// schon arbeitet: Dann wird nie ein zweites Mal gestartet, denn dieselbe Phrase doppelt zu programmieren ist verboten [RM S. 97].
static sb_ergebnis_t starten(sb_t *s)
{
    bdm_ergebnis_t e = BDM_OK;
    for (int i = 0; i < VERSUCHE; i++) {
        uint8_t status = 0;
        bool zweifel;
        e = schreibbefehl(&s->b, R_FSTAT, CCIF, &status, &zweifel);
        if (e == BDM_OK && status == STATUS_SOLL) return SB_OK;
        if (e == BDM_OK) e = BDM_STATUSFEHLER;
        if (zweifel) {
            s->bdm = e;
            return SB_ZWEIFEL;
        }
        if (e != BDM_ZEITFEHLER && e != BDM_PEGELFEHLER) break;
        s->b.wiederholt++;
    }
    return leitung(s, e);
}

// Ein Flash-Befehl [RM Abb. 4-3 S. 80]: frei? Fehlermarken löschen, laden, prüfen, starten, abwarten, Ergebnis.
static sb_ergebnis_t nvm(sb_t *s, uint8_t code, uint16_t adresse, const uint8_t (*daten)[2], uint8_t worte)
{
    uint32_t us;
    switch (code) {  // DS Tab. 14
    case NVM_FLASH_PROGRAMMIEREN: us = dauer_us(s, 122, 2128); break;
    case NVM_FLASH_SEKTOR: us = dauer_us(s, 20015, 868); break;
    case NVM_EEPROM_PROGRAMMIEREN: us = dauer_us(s, 94, 2120); break;
    case NVM_EEPROM_SEKTOR: us = dauer_us(s, 5015, 756); break;
    default: return SB_VERBOTEN;
    }
    // FE00–FFFF bleibt, wie Rocket ihn geschrieben hat: Gelöscht wäre der Chip nach einem Stromausfall gesperrt [RM S. 89].
    // Einzige Stelle, die Flash-Befehle lädt. Was wirklich geladen ist, liest laden_und_pruefen() vor dem Start zurück.
    const bool eeprom = code == NVM_EEPROM_PROGRAMMIEREN || code == NVM_EEPROM_SEKTOR;
    const uint32_t ab = eeprom ? BDM_EEPROM_ANFANG : BDM_FLASH_ANFANG;
    const uint32_t bis = eeprom ? BDM_EEPROM_ANFANG + BDM_EEPROM_LAENGE : SB_LETZTER;
    if (adresse < ab || adresse >= bis) return SB_VERBOTEN;
    uint8_t wort[6][2] = {{code, 0}, {(uint8_t)(adresse >> 8), (uint8_t)adresse}};
    if (worte > 4) return SB_VERBOTEN;
    for (uint8_t i = 0; i < worte; i++) {
        wort[2 + i][0] = daten[i][0];
        wort[2 + i][1] = daten[i][1];
    }
    sb_ergebnis_t e = fertig_abwarten(s, 100000);
    for (int i = 0; i < VERSUCHE_LADEN && e == SB_OK; i++) {
        if (s->fstat & FEHLERMARKEN) e = register_schreiben(s, R_FSTAT, FEHLERMARKEN);
        if (e == SB_OK) e = laden_und_pruefen(s, (const uint8_t (*)[2])wort, (uint8_t)(1u + worte));
        if (e != SB_RUECKLESEN) break;
        if (i < VERSUCHE_LADEN - 1) e = SB_OK;
    }
    if (e != SB_OK) return e;
    const sb_ergebnis_t start = starten(s);
    if (start != SB_OK && start != SB_ZWEIFEL) return start;  // nicht gestartet
    if (code == NVM_FLASH_SEKTOR || code == NVM_EEPROM_SEKTOR) s->geloescht++;
    if (code == NVM_FLASH_PROGRAMMIEREN || code == NVM_EEPROM_PROGRAMMIEREN) s->programmiert++;
    // Der Controller muss jetzt arbeiten. Tut er es nicht, kam der Start nicht an, und ohne diese Prüfung ginge das Schreiben
    // auf nicht gelöschten Zellen weiter. Eine Phrase kann nach einer Wiederholung schon fertig sein: Dann entscheidet der Speicher.
    e = lesen(s, R_FSTAT, &s->fstat);
    if (e != SB_OK) return e;
    const bool laeuft = (s->fstat & CCIF) == 0;
    if (laeuft) {
        bdm_pause_us(us);
        e = fertig_abwarten(s, 3u * us + 2000u);
        if (e != SB_OK) return e;
    }
    if (s->fstat != CCIF) return SB_FLASHFEHLER;  // ACCERR, FPVIOL, MGSTAT müssen 0 sein [RM S. 98, 101]
    return start == SB_OK && laeuft ? SB_OK : SB_ZWEIFEL;
}

static bool nur_ff(const uint8_t *w, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        if (w[i] != 0xFFu) return false;
    return true;
}

static sb_ergebnis_t bereich_lesen(sb_t *s, uint16_t adresse, uint8_t *ziel, uint32_t n)
{
    sb_ergebnis_t e = SB_OK;
    for (uint32_t i = 0; i < n && e == SB_OK; i++) e = lesen(s, (uint16_t)(adresse + i), &ziel[i]);
    return e;
}

// Eine Phrase (8 Byte), sie muss gelöscht sein. Kein Aufruf für 0xFF…: Das ist der gelöschte Zustand.
static sb_ergebnis_t phrase_programmieren(sb_t *s, uint16_t adresse, const uint8_t *w)
{
    const uint8_t daten[4][2] = {{w[0], w[1]}, {w[2], w[3]}, {w[4], w[5]}, {w[6], w[7]}};
    for (int i = 0; i < 2; i++) {
        const sb_ergebnis_t e = nvm(s, NVM_FLASH_PROGRAMMIEREN, adresse, daten, 4);
        if (e != SB_ZWEIFEL) return e;
        // Der Speicher entscheidet, ob der Befehl gelaufen ist
        uint8_t ist[SB_PHRASE];
        const sb_ergebnis_t l = bereich_lesen(s, adresse, ist, SB_PHRASE);
        if (l != SB_OK) return l;
        if (memcmp(ist, w, SB_PHRASE) == 0) return SB_OK;
        if (!nur_ff(ist, SB_PHRASE)) return SB_ZWEIFEL;
    }
    return SB_ZWEIFEL;
}

// Alle belegten Phrasen von s->soll in den gelöschten Sektor, Phrase „zuletzt“ am Schluss.
static sb_ergebnis_t phrasen(sb_t *s, uint16_t adresse, uint16_t zuletzt)
{
    sb_ergebnis_t e = SB_OK;
    for (int runde = 0; runde < 2; runde++)
        for (uint16_t p = 0; p < SB_SEKTOR && e == SB_OK; p = (uint16_t)(p + SB_PHRASE)) {
            if ((p == zuletzt) != (runde == 1) || nur_ff(&s->soll[p], SB_PHRASE)) continue;
            e = phrase_programmieren(s, (uint16_t)(adresse + p), &s->soll[p]);
        }
    return e;
}

// Lesen und den Chip selbst urteilen lassen: Abgebrochene Zellen können zufällig richtig lesen, melden dabei aber
// Doppelbitfehler. Die alten Marken müssen vorher weg, sonst zählte ein längst behobener Fehler bis zum Schluss mit.
static sb_ergebnis_t gut_lesen(sb_t *s, uint16_t adresse, const uint8_t *soll, uint8_t *ist, uint32_t n)
{
    uint8_t marken = 0;
    sb_ergebnis_t e = register_schreiben(s, R_FERSTAT, LESEMARKEN);
    if (e == SB_OK) e = bereich_lesen(s, adresse, ist, n);
    if (e == SB_OK) e = lesen(s, R_FERSTAT, &marken);
    if (e != SB_OK) return e;
    return (marken & DFDIF) == 0 && memcmp(ist, soll, n) == 0 ? SB_OK : SB_VERGLEICH;
}

static sb_ergebnis_t vergleichen(sb_t *s, uint16_t adresse) { return gut_lesen(s, adresse, s->soll, s->ist, SB_SEKTOR); }

// Schutzregister lassen sich im Betrieb nur verschärfen [RM S. 113, 115], beim Entsperren über BDM soll man sie aber frei
// setzen [RM S. 91]. Also versuchen und zurücklesen. Bleibt der Schutz, wird nichts gelöscht.
static sb_ergebnis_t schutz_aufheben(sb_t *s, uint16_t adresse, uint8_t frei, uint8_t *wert)
{
    sb_ergebnis_t e = lesen(s, adresse, wert);
    if (e != SB_OK || (*wert & frei) == frei) return e;
    uint8_t neu = 0;
    e = register_schreiben(s, adresse, 0xFFu);
    if (e == SB_OK) e = lesen(s, adresse, &neu);
    return e == SB_OK && (neu & frei) != frei ? SB_SCHUTZ : e;
}

// Vor jedem Sektor: Takt neu messen, FCLKDIV danach stellen, Schutz prüfen.
static sb_ergebnis_t bereit(sb_t *s)
{
    sb_ergebnis_t e = leitung(s, nachstellen(&s->b));
    if (e == SB_OK) e = fertig_abwarten(s, 100000);  // FCLKDIV nie während eines Befehls schreiben [RM S. 107]
    uint8_t w = 0;
    if (e == SB_OK) e = lesen(s, R_FCLKDIV, &w);
    if (e != SB_OK) return e;
    s->fdiv = sb_fdiv(s->b.sync);
    if (w != (FDIVLD | s->fdiv)) {
        e = register_schreiben(s, R_FCLKDIV, s->fdiv);
        if (e == SB_OK) e = lesen(s, R_FCLKDIV, &w);
        if (e == SB_OK && w != (FDIVLD | s->fdiv)) e = SB_TAKT;
    }
    if (e == SB_OK) e = schutz_aufheben(s, R_FPROT, FPROT_FREI, &s->fprot);
    if (e == SB_OK) e = schutz_aufheben(s, R_EEPROT, EEPROT_FREI, &s->eeprot);
    return e;
}

static bool sec_offen(uint8_t fsec) { return (fsec & 0x03u) == 0x02u; }

// Ein Abbruch kostet nie mehr als diesen Sektor.
static sb_ergebnis_t sektor_schreiben(sb_t *s, uint16_t adresse, uint16_t zuletzt)
{
    sb_ergebnis_t e = SB_OK;
    for (s->versuche = 1; s->versuche <= VERSUCHE_SEKTOR; s->versuche++) {
        e = bereit(s);
        if (e == SB_OK) e = nvm(s, NVM_FLASH_SEKTOR, adresse, NULL, 0);
        if (e == SB_OK) e = phrasen(s, adresse, zuletzt);
        if (e == SB_OK) e = vergleichen(s, adresse);
        if (e == SB_OK) return e;
    }
    s->versuche--;
    return e;
}

// Der Inhalt stimmt nicht, nur neues Löschen hilft
static bool inhalt_schlecht(sb_ergebnis_t e)
{
    return e == SB_FLASHFEHLER || e == SB_VERGLEICH || e == SB_ZWEIFEL;
}

// Hätte ein Fehler doch den letzten Sektor getroffen, muss es sofort auffallen. Gerade dann stimmt der gemeinte Sektor nicht,
// deshalb auch nach einem Fehler nachsehen. Nach einem gestörten oder hängenden Befehl geht es erst beim nächsten Verbinden.
static sb_ergebnis_t fsec_nachsehen(sb_t *s, sb_ergebnis_t e)
{
    if (e != SB_OK && !inhalt_schlecht(e)) return e;
    uint8_t nv = 0;
    sb_ergebnis_t l = fertig_abwarten(s, 100000);
    if (l == SB_OK) l = lesen(s, NV_FSEC, &nv);
    if (l != SB_OK) return e == SB_OK ? l : e;
    return sec_offen(nv) ? e : SB_FSEC;
}

// ------------------------------------------------------------------ Ablauf

// BKGD wieder low halten. Erst warten, bis der Chip auch einen abgebrochenen Befehl verworfen hat: Bis dahin treibt er am Ende
// eines gelesenen Bits kurz high [RM S. 608].
static void halten(sb_t *s, sb_zustand_t zustand)
{
    s->zustand = zustand;
    s->b.zustand = zustand == SB_Z_GESPERRT ? BDM_Z_GESPERRT : zustand == SB_Z_FERTIG ? BDM_Z_FERTIG : BDM_Z_FEHLER;
    bdm_warte_bis(bdm_takt() + s->b.z.luecke);
    bdm_halten();
}

static sb_ergebnis_t ende(sb_t *s, sb_ergebnis_t e)
{
    if (e != SB_OK && e != SB_VERBOTEN) halten(s, SB_Z_FEHLER);  // der Prozessor steht weiter, der Chip bleibt ansprechbar
    return e;
}

void sb_start(sb_t *s, bool startpegel)
{
    memset(s, 0, sizeof *s);
    s->startpegel = startpegel;
    bdm_start(&s->b, false);
}

bdm_ergebnis_t sb_leitungstest(sb_t *s, bdm_leitung_t *l)
{
    return s->zustand == SB_Z_HALTEN ? bdm_leitungstest(&s->b, l) : BDM_ZUSTAND;
}

// §5.3 Stufe 2 wie im Leser, dazu der warme Fall: FCLKDIV steht noch, also gab es seit der letzten Freigabe keinen Reset.
static sb_ergebnis_t sperre_lesen(sb_t *s, bdm_befund_t *f)
{
    bdm_t *b = &s->b;
    f->urteil = BDM_UNKLAR;
    sb_ergebnis_t e = fertig_abwarten(s, 100000);  // ein Befehl von vor dem Neustart des ESP darf zu Ende laufen
    if (e == SB_OK) e = leitung(s, mehrfach(b, R_FCLKDIV, f->fclkdiv, BDM_ZUSTAND_ANZAHL, &f->n_fclkdiv));
    if (e == SB_OK) e = leitung(s, mehrfach(b, R_FSTAT, f->fstat, BDM_ZUSTAND_ANZAHL, &f->n_fstat));
    if (e != SB_OK) return e;
    if (!alle_gleich(f->fclkdiv, BDM_ZUSTAND_ANZAHL) || !alle_gleich(f->fstat, BDM_ZUSTAND_ANZAHL)) return SB_OK;
    s->warm = (f->fclkdiv[0] & FDIVLD) != 0;
    if (!s->warm && (f->fstat[0] & 0x03u) == 0x03u) {
        f->urteil = BDM_RESETFEHLER;
        return SB_OK;
    }
    if (!s->warm && (f->fclkdiv[0] != 0 || f->fstat[0] != CCIF)) return SB_OK;
    e = leitung(s, mehrfach(b, R_FSEC, f->fsec, BDM_ZUSTAND_ANZAHL, &f->n_fsec));
    if (e != SB_OK) return e;
    if (!alle_gleich(f->fsec, BDM_ZUSTAND_ANZAHL)) return SB_OK;
    if (!sec_offen(f->fsec[0])) {
        f->urteil = BDM_GESPERRT;
        return SB_OK;
    }
    e = leitung(s, mehrfach(b, NV_FSEC, f->nvfsec, BDM_ZUSTAND_ANZAHL, &f->n_nvfsec));
    if (e != SB_OK) return e;
    if (!alle_gleich(f->nvfsec, BDM_ZUSTAND_ANZAHL)) return SB_OK;
    if (!s->warm && ((f->nvfsec[0] ^ f->fsec[0]) & FSEC_MASKE) != 0) return SB_OK;
    if (!sec_offen(f->nvfsec[0])) return SB_OK;  // offen nur noch bis zum nächsten Einschalten: unklar
    e = bereich_lesen(s, R_UUID, s->uuid, sizeof s->uuid);
    if (e == SB_OK) f->urteil = BDM_OFFEN;
    return e;
}

void sb_verbinden(sb_t *s, bdm_befund_t *f)
{
    memset(f, 0, sizeof *f);
    if (s->zustand != SB_Z_HALTEN && s->zustand != SB_Z_FEHLER) {
        f->ergebnis = BDM_ZUSTAND;
        return;
    }
    // Ob BKGD beim Start des ESP high war, entscheidet hier nichts: Läuft der Chip normal, zeigt es der Status (0x00).
    const uint32_t wiederholt = s->b.wiederholt;
    bdm_start(&s->b, false);
    s->b.wiederholt = wiederholt;
    f->ergebnis = loslassen(f);
    if (f->ergebnis == BDM_OK) f->ergebnis = takt_bestimmen(&s->b, f);
    if (f->ergebnis == BDM_OK) f->ergebnis = verbindung_beweisen(&s->b, f);
    if (f->ergebnis == BDM_OK && kennung_passt(f) && sperre_lesen(s, f) != SB_OK) {
        f->ergebnis = s->bdm != BDM_OK ? s->bdm : BDM_ZUSTAND;
        f->urteil = BDM_UNKLAR;
    }
    if (f->ergebnis == BDM_OK && f->urteil == BDM_OFFEN) {
        s->zustand = SB_Z_OFFEN;
        s->b.zustand = BDM_Z_OFFEN;
        return;
    }
    halten(s, f->urteil == BDM_GESPERRT ? SB_Z_GESPERRT : SB_Z_FEHLER);
}

static bool verbunden(const sb_t *s) { return s->zustand == SB_Z_OFFEN || s->zustand == SB_Z_FREI; }

static bool bereich_erlaubt(uint32_t a, uint32_t n)
{
    return (a >= BDM_FLASH_ANFANG && a + n <= BDM_FLASH_ANFANG + BDM_FLASH_LAENGE) ||
           (a >= BDM_EEPROM_ANFANG && a + n <= BDM_EEPROM_ANFANG + BDM_EEPROM_LAENGE);
}

bdm_ergebnis_t sb_lesen(sb_t *s, uint16_t adresse, uint32_t laenge, uint8_t *ziel)
{
    if (!verbunden(s)) return BDM_ZUSTAND;
    if (laenge == 0 || laenge > BDM_BLOCK_MAX || !bereich_erlaubt(adresse, laenge)) return BDM_VERBOTEN;
    bdm_ergebnis_t e = nachstellen(&s->b);
    for (uint32_t i = 0; i < laenge && e == BDM_OK; i++) e = byte_holen(&s->b, (uint16_t)(adresse + i), &ziel[i]);
    if (e != BDM_OK) ende(s, leitung(s, e));
    return e;
}

bdm_ergebnis_t sb_register(sb_t *s, uint8_t *ziel)
{
    if (!verbunden(s)) return BDM_ZUSTAND;
    bdm_ergebnis_t e = nachstellen(&s->b);
    uint8_t n;
    for (uint32_t i = 0; i < bdm_register_anzahl && e == BDM_OK; i++)
        e = mehrfach(&s->b, bdm_register[i], &ziel[i * BDM_REGISTER_LESEN], BDM_REGISTER_LESEN, &n);
    if (e != BDM_OK) ende(s, leitung(s, e));
    return e;
}

sb_ergebnis_t sb_freigeben(sb_t *s, const uint8_t uuid[8])
{
    if (s->zustand != SB_Z_OFFEN) return SB_ZUSTAND;
    uint8_t w[8];
    sb_ergebnis_t e = leitung(s, nachstellen(&s->b));
    if (e == SB_OK) e = bereich_lesen(s, R_UUID, w, sizeof w);
    if (e == SB_OK && (memcmp(w, uuid, sizeof w) != 0 || memcmp(w, s->uuid, sizeof w) != 0)) e = SB_KENNUNG;
    if (e == SB_OK) e = lesen(s, R_ICS_S, &s->ics_s);
    if (e != SB_OK) return ende(s, e);
    e = bereit(s);
    if (e != SB_OK) return ende(s, e);
    s->zustand = SB_Z_FREI;
    return SB_OK;
}

sb_ergebnis_t sb_sektor(sb_t *s, uint16_t adresse, uint16_t zuletzt)
{
    if (s->zustand != SB_Z_FREI) return SB_ZUSTAND;
    if (adresse < BDM_FLASH_ANFANG || adresse >= SB_LETZTER || adresse % SB_SEKTOR != 0) return SB_VERBOTEN;
    if (zuletzt != SB_KEINE_PHRASE && (zuletzt >= SB_SEKTOR || zuletzt % SB_PHRASE != 0)) return SB_VERBOTEN;
    sb_ergebnis_t e = sektor_schreiben(s, adresse, zuletzt);
    return ende(s, fsec_nachsehen(s, e));
}

sb_ergebnis_t sb_eeprom(sb_t *s, uint32_t versatz, const uint8_t *daten, uint32_t laenge)
{
    if (s->zustand != SB_Z_FREI) return SB_ZUSTAND;
    if (versatz % 2u || laenge % 2u || laenge == 0 || versatz + laenge > BDM_EEPROM_LAENGE) return SB_VERBOTEN;
    sb_ergebnis_t e = bereit(s);
    for (uint32_t i = 0; i < laenge && e == SB_OK; i += 2) {  // Sektoren zu 2 Byte [RM S. 77]
        const uint16_t adresse = (uint16_t)(BDM_EEPROM_ANFANG + versatz + i);
        const uint8_t *w = &daten[i];
        uint8_t ist[2];
        // Auch schreiben, wenn es schon passt: Nach einem Abbruch kann eine Zelle richtig lesen und doch zu schwach sein
        // [RM S. 79]. Flash-Sektoren werden aus demselben Grund immer neu gelöscht.
        e = SB_VERGLEICH;
        for (s->versuche = 1; e == SB_VERGLEICH; s->versuche++) {
            if (s->versuche > VERSUCHE_SEKTOR) return ende(s, fsec_nachsehen(s, SB_VERGLEICH));
            sb_ergebnis_t n = nvm(s, NVM_EEPROM_SEKTOR, adresse, NULL, 0);
            const uint8_t wort[2][2] = {{0, w[0]}, {0, w[1]}};  // je Byte ein Wort, Wert unten [RM Tab. 4-47]
            if (n == SB_OK && !nur_ff(w, 2)) n = nvm(s, NVM_EEPROM_PROGRAMMIEREN, adresse, wort, 2);
            if (n != SB_OK && !inhalt_schlecht(n)) return ende(s, n);
            e = gut_lesen(s, adresse, w, ist, 2);
            if (n != SB_OK && e == SB_OK) e = SB_VERGLEICH;  // gemeldeter Fehler: noch einmal, auch wenn es passt
        }
    }
    return ende(s, fsec_nachsehen(s, e));
}

sb_ergebnis_t sb_abschluss(sb_t *s, uint8_t *fstat, uint8_t *ferstat, uint8_t *nvfsec, uint8_t *status)
{
    if (!verbunden(s)) return SB_ZUSTAND;
    sb_ergebnis_t e = leitung(s, nachstellen(&s->b));
    if (e == SB_OK) e = lesen(s, NV_FSEC, nvfsec);
    if (e == SB_OK && !sec_offen(*nvfsec)) e = SB_FSEC;
    if (e == SB_OK) e = lesen(s, R_FSTAT, fstat);
    if (e == SB_OK) e = lesen(s, R_FERSTAT, ferstat);
    if (e == SB_OK) e = leitung(s, status_lesen(&s->b, status));
    if (e != SB_OK) return ende(s, e);
    halten(s, SB_Z_FERTIG);
    return SB_OK;
}
