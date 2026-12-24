#include "pa16.h"
#include "schreiber_kern.c"   // samt bdm_kern.c: Bitebene, Register schreiben, Flash-Befehl starten

#define ALLES_LOESCHEN 0x08u    // Flash und EEPROM, hebt die Sperre bis zum nächsten Reset auf (RM S. 83, 91)
#define PROGRAMMIEREN 0x06u
#define SICHERHEIT 0xFF78u      // darin 0xFF7F = 0xFE: Chip bleibt offen
#define FPROT_OFFEN 0xA0u       // FPOPEN, FPHDIS (RM S. 106)

static sb_t s;

static bool schluss(pa16_t *p, const char *stelle, uint16_t adresse, sb_ergebnis_t e)
{
    p->stelle = stelle;
    p->adresse = adresse;
    p->ergebnis = (int)e;
    p->fstat = s.fstat;
    if (e == SB_LEITUNG) p->bdm.ergebnis = s.bdm;
    return e == SB_OK;
}

void pa16_start(void) { bdm_start(&s.b, false); }

static bdm_ergebnis_t beweisen(bdm_befund_t *f)
{
    bdm_ergebnis_t e = loslassen(f);
    if (e == BDM_OK) e = takt_bestimmen(&s.b, f);
    if (e == BDM_OK) e = verbindung_beweisen(&s.b, f);
    return e;
}

bool pa16_verbinden(pa16_t *p)
{
    memset(p, 0, sizeof *p);
    memset(&s, 0, sizeof s);
    pa16_start();                // entweder steht der Chip schon im Hintergrundmodus (mit Brücke eingesteckt), oder er läuft und ist offen
    bdm_befund_t *f = &p->bdm;
    f->ergebnis = beweisen(f);
    if (f->urteil == BDM_LAEUFT) {   // offener Chip im Betrieb: ohne Brücke mit einem Reset über BDFR anhalten
        pa16_reset(true);
        memset(p, 0, sizeof *p);
        f->ergebnis = beweisen(f);
    }
    if (f->ergebnis != BDM_OK) {
        s.bdm = f->ergebnis;
        return schluss(p, "Verbinden", 0, SB_LEITUNG);
    }
    p->khz = (uint32_t)((uint64_t)(BDM_TAKT_HZ / 1000u) * 128u / s.b.sync);
    p->sdid = (uint16_t)((f->sdidh[0] & 0x0Fu) << 8 | f->sdidl[0]);
    p->srs = f->srs[0];
    if (!alle_gleich(f->sdidh, BDM_KENNUNG_ANZAHL) || !alle_gleich(f->sdidl, BDM_KENNUNG_ANZAHL) || p->sdid != 0x042u)
        return schluss(p, "Kennung", 0x3002, SB_KENNUNG);
    sb_ergebnis_t e = lesen(&s, R_FSEC, &p->fsec);
    if (e == SB_OK) e = lesen(&s, R_FPROT, &p->fprot);
    return schluss(p, "Register", R_FSEC, e);
}

static sb_ergebnis_t vorbereiten(void)
{
    uint8_t w = 0;
    sb_ergebnis_t e = leitung(&s, nachstellen(&s.b));
    if (e == SB_OK) e = fertig_abwarten(&s, 600000);
    s.fdiv = sb_fdiv(s.b.sync);
    if (e == SB_OK) e = lesen(&s, R_FCLKDIV, &w);
    if (e == SB_OK && w != (FDIVLD | s.fdiv)) {
        e = register_schreiben(&s, R_FCLKDIV, s.fdiv);
        if (e == SB_OK) e = lesen(&s, R_FCLKDIV, &w);
        if (e == SB_OK && w != (FDIVLD | s.fdiv)) e = SB_TAKT;
    }
    if (e == SB_OK) e = schutz_aufheben(&s, R_FPROT, FPROT_OFFEN, &s.fprot);
    if (e == SB_OK) e = schutz_aufheben(&s, R_EEPROT, EEPROT_FREI, &s.eeprot);
    return e;
}

static sb_ergebnis_t laden(const uint8_t wort[6][2], uint8_t letztes)
{
    sb_ergebnis_t e = SB_OK;
    uint8_t w = 0;
    for (uint8_t i = 0; i <= letztes && e == SB_OK; i++) {
        e = register_schreiben(&s, R_FCCOBIX, i);
        if (e == SB_OK) e = register_schreiben(&s, R_FCCOBHI, wort[i][0]);
        if (e == SB_OK) e = register_schreiben(&s, R_FCCOBLO, wort[i][1]);
        if (e == SB_OK) e = puffer_lesen(&s, R_FCCOBHI, &w);
        if (e == SB_OK && w != wort[i][0]) e = SB_RUECKLESEN;
        if (e == SB_OK) e = puffer_lesen(&s, R_FCCOBLO, &w);
        if (e == SB_OK && w != wort[i][1]) e = SB_RUECKLESEN;
    }
    if (e == SB_OK) e = puffer_lesen(&s, R_FCCOBIX, &w);
    return e == SB_OK && w != letztes ? SB_RUECKLESEN : e;
}

static sb_ergebnis_t befehl16(uint8_t code, uint16_t adresse, const uint8_t *w)
{
    uint8_t wort[6][2] = {{code, 0}, {(uint8_t)(adresse >> 8), (uint8_t)adresse}};
    if (w) for (int i = 0; i < 8; i++) wort[2 + i / 2][i % 2] = w[i];
    sb_ergebnis_t e = fertig_abwarten(&s, 600000);
    if (e == SB_OK && (s.fstat & FEHLERMARKEN)) e = register_schreiben(&s, R_FSTAT, FEHLERMARKEN);
    if (e == SB_OK) e = laden((const uint8_t (*)[2])wort, w ? 5 : 0);
    if (e == SB_OK) e = starten(&s);
    if (e != SB_OK) return e;
    bdm_pause_us(w ? 400 : 150000);
    e = fertig_abwarten(&s, w ? 20000 : 600000);
    return e == SB_OK && s.fstat != CCIF ? SB_FLASHFEHLER : e;
}

// Eine Phrase in leeren Flash. Nach einer Störung entscheidet der Speicher, ob sie schon steht
static sb_ergebnis_t phrase(uint16_t adresse, const uint8_t *w)
{
    sb_ergebnis_t e = SB_OK;
    for (int i = 0; i < 4; i++) {
        uint8_t ist[8];
        if (i) e = vorbereiten();
        if (e == SB_OK) e = bereich_lesen(&s, adresse, ist, 8);
        if (e != SB_OK) continue;
        if (memcmp(ist, w, 8) == 0) return SB_OK;
        if (!nur_ff(ist, 8)) return SB_VERGLEICH;
        e = befehl16(PROGRAMMIEREN, adresse, w);
        if (e == SB_FLASHFEHLER) return e;
    }
    uint8_t ist[8];
    if (vorbereiten() == SB_OK && bereich_lesen(&s, adresse, ist, 8) == SB_OK && memcmp(ist, w, 8) == 0) return SB_OK;
    return e == SB_OK ? SB_VERGLEICH : e;
}

bool pa16_vergleichen(pa16_t *p, const uint8_t *bild)
{
    for (uint32_t i = 0; i < PA16_LAENGE; i += 8) {
        uint8_t ist[8];
        sb_ergebnis_t e = SB_LEITUNG;
        if (i % 512u == 0) (void)leitung(&s, nachstellen(&s.b));
        for (int k = 0; k < 4 && e == SB_LEITUNG; k++) {
            if (k) (void)leitung(&s, nachstellen(&s.b));
            e = bereich_lesen(&s, (uint16_t)(PA16_FLASH + i), ist, 8);
        }
        if (e == SB_OK && memcmp(ist, &bild[i], 8) != 0) e = SB_VERGLEICH;
        if (e != SB_OK) return schluss(p, "Vergleichen", (uint16_t)(PA16_FLASH + i), e);
    }
    return true;
}

bool pa16_schreiben(pa16_t *p, const uint8_t *bild, void (*meldung)(const char *, unsigned))
{
    const uint8_t *sicher = &bild[SICHERHEIT - PA16_FLASH];
    if (sicher[7] != 0xFEu) return schluss(p, "Abbild", SICHERHEIT, SB_VERBOTEN);
    meldung("löscht", 0);
    sb_ergebnis_t e = SB_OK;
    for (int i = 0; i < 3; i++) {
        e = vorbereiten();
        if (e == SB_OK) e = befehl16(ALLES_LOESCHEN, 0, NULL);
        if (e == SB_OK) break;
    }
    if (e != SB_OK) return schluss(p, "Löschen", 0, e);
    // Zuerst die Sicherheitsphrase: Fällt jetzt der Strom aus, bleibt der Chip trotzdem offen
    if ((e = phrase(SICHERHEIT, sicher)) != SB_OK) return schluss(p, "Schreiben", SICHERHEIT, e);
    for (uint32_t i = 0; i < PA16_LAENGE; i += 8) {
        const uint16_t adresse = (uint16_t)(PA16_FLASH + i);
        if (i % 512u == 0) {
            meldung("schreibt", (unsigned)(i * 100u / PA16_LAENGE));
            e = vorbereiten();
        }
        if (e == SB_OK && adresse != SICHERHEIT && !nur_ff(&bild[i], 8)) e = phrase(adresse, &bild[i]);
        if (e != SB_OK) return schluss(p, "Schreiben", adresse, e);
    }
    meldung("vergleicht", 100);
    return pa16_vergleichen(p, bild);
}

// Reset über BDFR (RM S. 135). Wie beim Einschalten entscheidet BKGD: low = Hintergrundmodus, high = das Programm startet (RM 2.2.4)
void pa16_reset(bool hintergrund)
{
    (void)nachstellen(&s.b);
    bdm_warte_bis(bdm_takt() + s.b.z.luecke);
    const uint32_t sperre = bdm_sperren();
    s.b.flanke = bdm_takt();
    s.b.abstand = 0;
    bdm_ergebnis_t e = byte_senden(&s.b, 0xC0u);   // WRITE_BYTE ohne Status, der Chip antwortet danach nicht mehr
    if (e == BDM_OK) e = byte_senden(&s.b, 0x30u);
    if (e == BDM_OK) e = byte_senden(&s.b, 0x01u);
    if (e == BDM_OK) e = byte_senden(&s.b, 0x01u);
    if (hintergrund) bdm_low();
    else bdm_los();
    bdm_freigeben(sperre);
}
