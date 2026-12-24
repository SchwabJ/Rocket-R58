// Nur für vorprobe(): RESET-Pin, Spannungswarnung quittieren, Warnstufe wählen. SPMSC2 nie mit Bit 6 (LVDV): Damit setzte der
// Chip bei 3,3 V sofort zurück [RM S. 60]
#define SB_ZUSATZ(adresse, wert) \
    (((adresse) == 0x3004u && (wert) == 0x08u) || ((adresse) == 0x3040u && (wert) == 0x5Cu) || \
     ((adresse) == 0x3041u && ((wert) & 0xCFu) == 0))
#include "../../bdm_schreiber/kern/schreiber_kern.c"

#include "lage_kern.c"

#include "loescher_kern.h"

// Die einzigen Flash-Befehle dieses Programms [RM Tab. 4-9 S. 83–84]. „Alles löschen“ prüft selbst, ob alles leer ist, und
// hebt dann die Sperre auf [RM S. 99]. Der verwandte Befehl nur zum Entsperren ginge am schon offenen Chip nicht mehr, also
// nicht nach einem Neustart des ESP mittendrin.
#define LO_ALLES_LOESCHEN 0x08u
#define LO_FLASH_PROGRAMMIEREN 0x06u
#define LO_EEPROM_PROGRAMMIEREN 0x11u

#define FPVIOL 0x10u  // Schutz verletzt [RM S. 112]
#define VERSUCHE_LOESCHEN 5
#define VERSUCHE_PHRASE 4
#define FRIST_LOESCHEN 600000u  // µs, das Löschen dauert rund 110 ms [DS Tab. 14]

void lo_start_fest(lo_t *l, bool startpegel, const lo_bild_t *bild)
{
    memset(l, 0, sizeof *l);
    l->bild = bild;
    sb_start(&l->s, startpegel);
}

void lo_start(lo_t *l, bool startpegel, lo_puffer_t *puffer)
{
    memset(puffer, 0, sizeof *puffer);
    lo_start_fest(l, startpegel, &puffer->bild);
    l->puffer = puffer;
}

// ------------------------------------------------------------------ Verbinden

void lo_verbinden(lo_t *l, bdm_befund_t *f)
{
    sb_t *s = &l->s;
    lo_ansicht_t a;
    if (s->zustand != SB_Z_HALTEN) halten(s, SB_Z_FEHLER);  // auch nach einer Ablehnung oder mitten im Schreiben neu anfangen
    const uint32_t wiederholt = s->b.wiederholt;
    bdm_start(&s->b, false);
    s->b.wiederholt = wiederholt;
    lage_ansehen(&s->b, f, &a);
    l->lage = a.lage;
    if (a.lage == LO_UNBEKANNT) {
        halten(s, SB_Z_FEHLER);
        return;
    }
    // Weitermachen nur ohne Reset und am selben Chip, sonst beginnt alles beim Löschen
    if (!a.warm || a.lage != LO_OFFEN || memcmp(a.uuid, s->uuid, sizeof a.uuid) != 0) l->geloescht = false;
    s->bdm = BDM_OK;
    s->warm = a.warm;
    memcpy(s->uuid, a.uuid, sizeof a.uuid);
    l->fsec = a.fsec;
    l->fprot = a.fprot;
    l->eeprot = a.eeprot;
    s->zustand = a.lage == LO_OFFEN || a.lage == LO_OFFEN_BIS_AUS ? SB_Z_OFFEN : SB_Z_GESPERRT;
    s->b.zustand = s->zustand == SB_Z_OFFEN ? BDM_Z_OFFEN : BDM_Z_GESPERRT;
}

// ------------------------------------------------------------------ Abbild

static uint16_t summe_dazu(uint16_t summe, const uint8_t *w, uint32_t n)  // CRC-16 wie im Zeilenprotokoll
{
    uint32_t c = summe;
    for (uint32_t i = 0; i < n; i++) {
        c ^= (uint32_t)w[i] << 8;
        for (int k = 0; k < 8; k++) c = (c & 0x8000u) ? (c << 1 ^ 0x1021u) : c << 1;
        c &= 0xFFFFu;
    }
    return (uint16_t)c;
}

bool lo_daten(lo_t *l, uint32_t versatz, const uint8_t *w, uint32_t n)
{
    if (!l->puffer || n == 0 || n > BDM_BLOCK_MAX || versatz + n > sizeof(lo_bild_t)) return false;
    lo_bild_t *bild = &l->puffer->bild;
    l->abbild_gut = l->geloescht = false;  // ein neues Abbild heißt: neu löschen
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t v = versatz + i;
        if (v < BDM_FLASH_LAENGE) bild->flash[v] = w[i];
        else bild->eeprom[v - BDM_FLASH_LAENGE] = w[i];
        l->puffer->da[v / 8u] |= (uint8_t)(1u << v % 8u);
    }
    return true;
}

static const uint8_t *im_abbild(const lo_t *l, uint16_t adresse) { return &l->bild->flash[adresse - BDM_FLASH_ANFANG]; }

static uint32_t gross(const uint8_t *w, uint32_t n)  // höchstwertiges Byte zuerst, wie der S08
{
    uint32_t c = 0;
    for (uint32_t i = 0; i < n; i++) c = c << 8 | w[i];
    return c;
}

static uint32_t crc32(const uint8_t *w, uint32_t n)  // IEEE, wie zlib und der Lader
{
    uint32_t c = UINT32_MAX;
    for (uint32_t i = 0; i < n; i++) {
        c ^= w[i];
        for (int k = 0; k < 8; k++) c = c & 1u ? c >> 1 ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}

// Was hier durchgeht, steht nachher im Chip. Ein Abbild, das ihn wieder sperrt oder schützt, das nicht in den Lader startet,
// dessen Programm der Lader ablehnen würde oder dem die Füllmarke fehlt, wird nie geschrieben: Ohne Lader ließe sich das
// Programm nie mehr über CN4 erneuern, und mit leerem EEPROM erlaubte die eigene Software die lange Erstfüllung.
const char *lo_abbild(lo_t *l, uint16_t summe)
{
    const uint8_t *flash = l->bild->flash, *eeprom = l->bild->eeprom;
    l->abbild_gut = false;
    if (l->puffer)
        for (uint32_t i = 0; i < sizeof l->puffer->da; i++)
            if (l->puffer->da[i] != 0xFFu) return "UNVOLLSTAENDIG";
    if (summe_dazu(summe_dazu(0xFFFFu, flash, BDM_FLASH_LAENGE), eeprom, BDM_EEPROM_LAENGE) != summe) return "SUMME";
    const uint8_t *p = im_abbild(l, LO_SICHERHEIT);
    if (!nur_ff(p, 7) || p[7] != 0xFEu) return "SICHERHEIT";
    const uint32_t start = gross(im_abbild(l, 0xFFFEu), 2);
    if (start < LO_LADER || start >= LO_LADER_ENDE || *im_abbild(l, (uint16_t)start) == 0xFFu) return "EINSTIEG";
    const uint32_t laenge = LO_LADER - BDM_FLASH_ANFANG;
    if (memcmp(flash, "R58H", 4) != 0 || gross(&flash[LO_KOPF_LAENGE], 2) != laenge || gross(&flash[LO_KOPF_AUFBAU], 2) != 1u ||
        gross(&flash[LO_KOPF_CRC], 4) != crc32(&flash[LO_KOPF_LAENGE], laenge - LO_KOPF_LAENGE))
        return "PROGRAMM";
    if (!nur_ff(eeprom, LO_RING)) return "EEPROM";
    for (uint32_t i = 0; i < LO_RING_PLAETZE; i++) {
        const uint8_t folge = (uint8_t)(LO_FOLGE + i);
        if (eeprom[LO_RING + 2u * i] != folge || eeprom[LO_RING + 2u * i + 1u] != (uint8_t)((uint8_t)~folge ^ LO_VOLL)) return "FUELLMARKE";
    }
    l->abbild_gut = true;
    return NULL;
}

// ------------------------------------------------------------------ Flash-Befehle

// Alle Felder zurücklesen, auch die Daten: Ein falsches Byte ließe sich nur mit neuem Löschen beheben
static sb_ergebnis_t befehl_laden(sb_t *s, const uint8_t wort[6][2], uint8_t letztes)
{
    sb_ergebnis_t e = SB_OK;
    uint8_t w = 0;
    for (uint8_t i = 0; i <= letztes && e == SB_OK; i++) {
        e = register_schreiben(s, R_FCCOBIX, i);
        if (e == SB_OK) e = register_schreiben(s, R_FCCOBHI, wort[i][0]);
        if (e == SB_OK) e = register_schreiben(s, R_FCCOBLO, wort[i][1]);
    }
    for (uint8_t k = 0; k <= letztes && e == SB_OK; k++) {
        const uint8_t i = (uint8_t)(letztes - k);  // rückwärts: Am Ende steht der Befehl selbst als letztes geprüft
        e = register_schreiben(s, R_FCCOBIX, i);
        if (e == SB_OK) e = puffer_lesen(s, R_FCCOBHI, &w);
        if (e == SB_OK && w != wort[i][0]) return SB_RUECKLESEN;
        if (e == SB_OK) e = puffer_lesen(s, R_FCCOBLO, &w);
        if (e == SB_OK && w != wort[i][1]) return SB_RUECKLESEN;
    }
    if (e == SB_OK) e = register_schreiben(s, R_FCCOBIX, letztes);
    if (e == SB_OK) e = puffer_lesen(s, R_FCCOBIX, &w);
    if (e == SB_OK && w != letztes) return SB_RUECKLESEN;
    if (e == SB_OK) e = lesen(s, R_FCLKDIV, &w);
    if (e == SB_OK && w != (FDIVLD | s->fdiv)) return SB_TAKT;
    return e;
}

// Einzige Stelle, die in diesem Programm Flash-Befehle lädt und startet.
static sb_ergebnis_t flash_befehl(lo_t *l, uint8_t code, uint16_t adresse, const uint8_t *w)
{
    sb_t *s = &l->s;
    uint8_t wort[6][2] = {{code, 0}, {(uint8_t)(adresse >> 8), (uint8_t)adresse}};
    uint8_t letztes;
    uint32_t us;
    switch (code) {  // Felder: RM Tab. 4-28, 4-32, 4-47. Dauer: DS Tab. 14
    case LO_ALLES_LOESCHEN:
        if (!l->abbild_gut) return SB_VERBOTEN;
        letztes = 0;
        us = dauer_us(s, 100066, 17743);
        break;
    case LO_FLASH_PROGRAMMIEREN:
        if (adresse < BDM_FLASH_ANFANG || adresse % SB_PHRASE != 0) return SB_VERBOTEN;
        for (int i = 0; i < 8; i++) wort[2 + i / 2][i % 2] = w[i];
        letztes = 5;
        us = dauer_us(s, 122, 2128);
        break;
    case LO_EEPROM_PROGRAMMIEREN:
        if (adresse < BDM_EEPROM_ANFANG || adresse >= BDM_EEPROM_ANFANG + BDM_EEPROM_LAENGE || adresse % 2u) return SB_VERBOTEN;
        // Je Byte ein Wort. Das RM nennt nicht eindeutig die Hälfte, also in beide, wie firmware/original/hal/hal_eeprom.c
        for (int i = 0; i < 2; i++) wort[2 + i][0] = wort[2 + i][1] = w[i];
        letztes = 3;
        us = dauer_us(s, 94, 2120);
        break;
    default: return SB_VERBOTEN;
    }
    sb_ergebnis_t e = fertig_abwarten(s, FRIST_LOESCHEN);
    for (int i = 0; i < VERSUCHE_LADEN && e == SB_OK; i++) {
        if (s->fstat & FEHLERMARKEN) e = register_schreiben(s, R_FSTAT, FEHLERMARKEN);
        if (e == SB_OK) e = befehl_laden(s, (const uint8_t (*)[2])wort, letztes);
        if (e != SB_RUECKLESEN) break;
        if (i < VERSUCHE_LADEN - 1) e = SB_OK;
    }
    if (e != SB_OK) return e;
    if (code == LO_ALLES_LOESCHEN) l->loeschungen++;  // vor dem Start: Danach gilt der Inhalt als verloren, auch im Zweifel
    const sb_ergebnis_t start = starten(s);
    if (start != SB_OK && start != SB_ZWEIFEL) return start;
    e = lesen(s, R_FSTAT, &s->fstat);
    if (e != SB_OK) return e;
    const bool laeuft = (s->fstat & CCIF) == 0;
    if (laeuft) {
        bdm_pause_us(us);
        e = fertig_abwarten(s, 3u * us + 2000u);
        if (e != SB_OK) return e;
    }
    if (s->fstat & FEHLERMARKEN) {  // abgewiesen, nicht ausgeführt [RM S. 93, 99]
        if (code == LO_ALLES_LOESCHEN) l->loeschungen--;
        return (s->fstat & FEHLERMARKEN) == FPVIOL ? SB_SCHUTZ : SB_FLASHFEHLER;
    }
    if (s->fstat != CCIF) return SB_FLASHFEHLER;  // MGSTAT: Die Prüfung im Chip ist gescheitert
    return start == SB_OK && laeuft ? SB_OK : SB_ZWEIFEL;  // sonst entscheidet der Speicher
}

// ------------------------------------------------------------------ Schreiben

// Eine Phrase Flash oder zwei Byte EEPROM. Was schon richtig und sauber dasteht, bleibt: Innerhalb einer Sitzung läuft jeder
// gestartete Befehl zu Ende, halb geschriebene Zellen gibt es nur nach einem Stromausfall, und danach wird neu gelöscht.
// Nie auf etwas anderes als gelöschte Zellen programmieren [RM S. 97].
static sb_ergebnis_t setzen(lo_t *l, uint8_t code, uint16_t adresse, const uint8_t *w)
{
    sb_t *s = &l->s;
    const uint32_t n = code == LO_FLASH_PROGRAMMIEREN ? SB_PHRASE : 2u;
    sb_ergebnis_t e = SB_ZWEIFEL;
    l->fehler_bei = adresse;
    for (int i = 0; i < VERSUCHE_PHRASE; i++) {
        uint8_t ist[SB_PHRASE];
        if (e == SB_LEITUNG) e = bereit(s);
        if (e == SB_LEITUNG) continue;
        const sb_ergebnis_t g = gut_lesen(s, adresse, w, ist, n);
        if (g == SB_OK) return SB_OK;
        if (g == SB_LEITUNG) {
            e = g;
            continue;
        }
        if (g != SB_VERGLEICH || !nur_ff(ist, n) || nur_ff(w, n)) return g;
        e = flash_befehl(l, code, adresse, w);
        if (e != SB_OK && e != SB_ZWEIFEL && e != SB_LEITUNG) return e;
    }
    uint8_t ist[SB_PHRASE];
    return e == SB_LEITUNG ? e : gut_lesen(s, adresse, w, ist, n);
}

static sb_ergebnis_t block_vergleichen(lo_t *l, uint16_t adresse, const uint8_t *soll, uint32_t n)
{
    uint8_t ist[SB_PHRASE];
    sb_ergebnis_t e = SB_LEITUNG;
    l->fehler_bei = adresse;
    for (int i = 0; i < VERSUCHE_PHRASE && e == SB_LEITUNG; i++) {
        e = i ? bereit(&l->s) : SB_OK;
        if (e == SB_OK) e = gut_lesen(&l->s, adresse, soll, ist, n);
    }
    return e;
}

static bool darf(const lo_t *l) { return l->geloescht && l->abbild_gut && l->s.zustand == SB_Z_FREI; }

// ------------------------------------------------------------------ Vorprobe

#define R_SOPT1 0x3004u
#define R_SPMSC1 0x3040u
#define R_SPMSC2 0x3041u
#define SOPT1_OHNE_RESET 0x08u    // BKGDPE = 1, RSTPE = 0: Ein Abrutschen auf CNP 2 setzt den Chip nicht mehr zurück [RM S. 145 f.]
#define SPMSC1_QUITTIEREN 0x5Cu   // LVWACK, dazu LVDRE, LVDSE, LVDE wie nach dem Einschalten [RM S. 58–59]
#define LVWF 0x80u
#define STUFE_NOETIG 2u           // schlägt an zwischen 2,72 und 2,88 V [DS Tab. 4]

static sb_ergebnis_t setzen_und_lesen(sb_t *s, uint16_t adresse, uint8_t wert)
{
    uint8_t w = 0;
    sb_ergebnis_t e = register_schreiben(s, adresse, wert);
    if (e == SB_OK) e = lesen(s, adresse, &w);
    return e == SB_OK && w != wert ? SB_RUECKLESEN : e;
}

static sb_ergebnis_t spannung_ueber(sb_t *s, uint8_t stufe, bool *ja)
{
    uint8_t w = 0;
    sb_ergebnis_t e = setzen_und_lesen(s, R_SPMSC2, (uint8_t)((stufe - 1u) << 4));  // LVWV
    bdm_pause_us(1000);  // Vergleicher einschwingen lassen
    if (e == SB_OK) e = register_schreiben(s, R_SPMSC1, SPMSC1_QUITTIEREN);
    bdm_pause_us(1000);
    if (e == SB_OK) e = lesen(s, R_SPMSC1, &w);
    if (e == SB_OK && (w & 0x7Fu) != (SPMSC1_QUITTIEREN & 0x3Fu)) e = SB_RUECKLESEN;
    *ja = e == SB_OK && (w & LVWF) == 0;
    return e;
}

static sb_ergebnis_t vorprobe(lo_t *l)
{
    sb_t *s = &l->s;
    bool ja = false;
    l->vorprobe = LO_VP_OFFEN;
    l->stufe = 0;
    sb_ergebnis_t e = setzen_und_lesen(s, R_SOPT1, SOPT1_OHNE_RESET);
    for (uint8_t n = 4; n >= 1 && l->stufe == 0 && e == SB_OK; n--) {
        e = spannung_ueber(s, n, &ja);
        if (ja) l->stufe = n;
    }
    // Auf Stufe 2 stehen lassen: So meldet der Chip nach dem Löschen, ob die Spannung zwischendurch einbrach
    if (e == SB_OK && l->stufe > STUFE_NOETIG) {
        e = spannung_ueber(s, STUFE_NOETIG, &ja);
        if (e == SB_OK && !ja) l->stufe = STUFE_NOETIG - 1u;
    }
    if (e == SB_OK && l->stufe < STUFE_NOETIG) {
        l->vorprobe = LO_VP_SPANNUNG;
        return SB_ZUSTAND;
    }
    if (e == SB_RUECKLESEN) l->vorprobe = LO_VP_REGISTER;
    if (e == SB_OK) l->vorprobe = LO_VP_GUT;
    return e;
}

// Steckt noch der Chip dran, der gemeint ist?
static sb_ergebnis_t chip_pruefen(sb_t *s, const uint8_t uuid[8])
{
    if (memcmp(s->uuid, uuid, sizeof s->uuid) != 0) return SB_KENNUNG;
    uint8_t w[8];
    sb_ergebnis_t e = SB_KENNUNG;
    for (int i = 0; i < VERSUCHE_PHRASE && e != SB_OK; i++) {
        e = leitung(s, nachstellen(&s->b));
        if (e == SB_OK) e = bereich_lesen(s, R_UUID, w, sizeof w);
        if (e == SB_OK && memcmp(w, uuid, sizeof w) != 0) e = SB_KENNUNG;
    }
    return e == SB_OK ? SB_OK : ende(s, e);
}

sb_ergebnis_t lo_loeschen(lo_t *l, const uint8_t uuid[8])
{
    sb_t *s = &l->s;
    if (l->lage == LO_UNBEKANNT || (s->zustand != SB_Z_GESPERRT && s->zustand != SB_Z_OFFEN && s->zustand != SB_Z_FREI)) return SB_ZUSTAND;
    if (!l->abbild_gut) return SB_VERBOTEN;
    sb_ergebnis_t e = chip_pruefen(s, uuid);
    if (e != SB_OK) return e;
    // Nur am frisch eingeschalteten Chip. Ist er warm, war die Vorprobe schon gut (sie kommt vor dem ersten FCLKDIV), und im
    // Fenster zwischen Löschen und Sicherheitsphrase werden diese Register nie angefasst.
    if (!s->warm && l->loeschungen == 0) e = vorprobe(l);
    if (e != SB_OK) return ende(s, e);
    static const uint8_t leer[SB_PHRASE] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    l->geloescht = false;
    memset(l->verglichen, 0, sizeof l->verglichen);
    const uint32_t bisher = l->loeschungen;
    const bool offen_bis_aus = s->warm && l->lage == LO_OFFEN_BIS_AUS;  // der ESP startete zwischen Löschen und Phrase neu
    // Ab dem ersten Start zählt nur noch, die Sicherheitsphrase in den Chip zu bekommen, solange er Strom hat. Bis dahin wird
    // hier nicht aufgegeben, auch nicht nach einem gestörten Befehl: Noch einmal löschen schadet nicht, solange er Strom hat.
    for (s->versuche = 1; s->versuche <= VERSUCHE_LOESCHEN; s->versuche++) {
        l->fehler_bei = 0;
        e = fertig_abwarten(s, FRIST_LOESCHEN);
        if (e == SB_OK) e = bereit(s);
        // Jedes Löschen öffnet das gefährliche Fenster neu. Sind nach einem gelaufenen Befehl beide besonderen Phrasen leer, fehlt
        // nur noch die Sicherheitsphrase. Ob auch der Rest leer ist, prüft setzen() vor jeder Phrase und am Ende der Vergleich.
        sb_ergebnis_t schon = SB_VERGLEICH;
        if (e == SB_OK && (offen_bis_aus || l->loeschungen > bisher)) {
            schon = block_vergleichen(l, LO_SICHERHEIT, leer, SB_PHRASE);
            if (schon == SB_OK) schon = block_vergleichen(l, LO_EINSTIEG, leer, SB_PHRASE);
        }
        if (e == SB_OK && schon != SB_OK) e = flash_befehl(l, LO_ALLES_LOESCHEN, 0, NULL);
        if (e == SB_SCHUTZ && l->loeschungen == bisher) break;
        // Ein offener Chip trägt die Sicherheitsphrase schon, sie allein beweist kein Löschen. Leer müssen beide besonderen
        // Phrasen sein: Ein verlorener Start fiele sonst nicht auf, und der alte Resetvektor stünde neben halbem neuem Programm.
        if (e == SB_OK || e == SB_ZWEIFEL) e = block_vergleichen(l, LO_SICHERHEIT, leer, SB_PHRASE);
        if (e == SB_OK) e = block_vergleichen(l, LO_EINSTIEG, leer, SB_PHRASE);
        if (e == SB_OK) e = setzen(l, LO_FLASH_PROGRAMMIEREN, LO_SICHERHEIT, im_abbild(l, LO_SICHERHEIT));
        if (e == SB_OK) {
            // Gesperrt läse FF7F als 00, der Vergleich eben ist also zugleich der Beweis, dass der Chip offen ist
            l->lage = LO_OFFEN;
            l->geloescht = true;
            s->zustand = SB_Z_FREI;
            s->b.zustand = BDM_Z_OFFEN;
            uint8_t w = 0;
            if (lesen(s, R_SPMSC1, &w) == SB_OK) l->einbruch = (w & LVWF) != 0;
            return SB_OK;
        }
    }
    if (s->versuche > VERSUCHE_LOESCHEN) s->versuche = VERSUCHE_LOESCHEN;
    return ende(s, e);
}

sb_ergebnis_t lo_flash(lo_t *l, uint16_t adresse)
{
    if (!darf(l)) return SB_ZUSTAND;
    if (adresse < BDM_FLASH_ANFANG || adresse % SB_SEKTOR != 0) return SB_VERBOTEN;
    memset(l->verglichen, 0, sizeof l->verglichen);
    sb_ergebnis_t e = bereit(&l->s);
    for (uint32_t a = adresse; a < (uint32_t)adresse + SB_SEKTOR && e == SB_OK; a += SB_PHRASE)
        if (a != LO_SICHERHEIT && a != LO_EINSTIEG) e = setzen(l, LO_FLASH_PROGRAMMIEREN, (uint16_t)a, im_abbild(l, (uint16_t)a));
    return ende(&l->s, e);
}

sb_ergebnis_t lo_eeprom(lo_t *l)
{
    if (!darf(l)) return SB_ZUSTAND;
    memset(l->verglichen, 0, sizeof l->verglichen);
    sb_ergebnis_t e = bereit(&l->s);
    for (uint32_t i = 0; i < BDM_EEPROM_LAENGE && e == SB_OK; i += 2)
        e = setzen(l, LO_EEPROM_PROGRAMMIEREN, (uint16_t)(BDM_EEPROM_ANFANG + i), &l->bild->eeprom[i]);
    return ende(&l->s, e);
}

// Ein Teil: ein Sektor des Flash (0–63) oder das EEPROM (64). In Teilen, damit der ESP32-C3 mit seinem einen Kern nicht
// sekundenlang nichts anderes tut.
sb_ergebnis_t lo_vergleichen(lo_t *l, uint32_t teil)
{
    if (!darf(l)) return SB_ZUSTAND;
    if (teil >= LO_TEILE) return SB_VERBOTEN;
    const bool flash = teil < LO_TEILE - 1u;
    const uint32_t anfang = flash ? BDM_FLASH_ANFANG + teil * SB_SEKTOR : BDM_EEPROM_ANFANG;
    const uint8_t *soll = flash ? &l->bild->flash[teil * SB_SEKTOR] : l->bild->eeprom;
    sb_ergebnis_t e = bereit(&l->s);
    for (uint32_t i = 0; i < (flash ? SB_SEKTOR : BDM_EEPROM_LAENGE) && e == SB_OK; i += SB_PHRASE)
        if (anfang + i != LO_EINSTIEG) e = block_vergleichen(l, (uint16_t)(anfang + i), &soll[i], SB_PHRASE);
    if (e == SB_OK) l->verglichen[teil] = true;
    return ende(&l->s, e);
}

sb_ergebnis_t lo_einstieg(lo_t *l)
{
    if (!darf(l)) return SB_ZUSTAND;
    for (uint32_t i = 0; i < LO_TEILE; i++)
        if (!l->verglichen[i]) return SB_ZUSTAND;
    sb_ergebnis_t e = bereit(&l->s);
    if (e == SB_OK) e = setzen(l, LO_FLASH_PROGRAMMIEREN, LO_EINSTIEG, im_abbild(l, LO_EINSTIEG));
    return ende(&l->s, e);
}
