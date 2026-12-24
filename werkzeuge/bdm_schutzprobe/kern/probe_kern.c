// Bitebene, SYNC, Verbindungsbeweis und Lesebefehle kommen unverändert aus dem Leser, als Quelltext wie beim Abgleich.
#include "../../bdm_leser/kern/bdm_kern.c"

#include "probe_kern.h"

// Einziger zusätzlicher BDC-Befehl: C1/AAAA/WD/d/SS [RM S. 611]
#define BYTE_SCHREIBEN 0xC1u

#define R_SOPT1 0x3004u
#define R_FPROT 0x3028u
#define R_EEPROT 0x3029u
#define R_ICS_C1 0x3038u
#define R_SPMSC1 0x3040u
#define R_SPMSC2 0x3041u
#define R_UUID 0x30F8u

#define FPROT_ZU 0x7Fu   // ganzer Flash geschützt [RM Tab. 4-12 S. 86]
#define EEPROT_ZU 0x07u  // ganzes EEPROM geschützt [RM S. 115]
#define ALLES_AUF 0xFFu
#define EEPROT_AUF 0x87u  // so liest sich FF in EEPROT, Bit 6–3 sind immer 0 [RM S. 115]
#define FSTAT_RUHE 0x80u

// ------------------------------------------------------------------ Schreiben

static bool schreiben_erlaubt(uint16_t adresse, uint8_t wert)
{
    switch (adresse) {
    case R_FPROT: return wert == FPROT_ZU || wert == ALLES_AUF;
    case R_EEPROT: return wert == EEPROT_ZU || wert == ALLES_AUF;
    default: return false;
    }
}

// Einzige Stelle, die einen Schreibbefehl sendet, aufgebaut wie befehl() im Leser: eine Sperre je Befehl, Ruhe davor,
// jede Flanke und jeder Pegel geprüft.
static BDM_SCHNELL bdm_ergebnis_t schreibbefehl(bdm_t *b, uint16_t adresse, uint8_t wert, uint8_t *status)
{
    if (!schreiben_erlaubt(adresse, wert)) return BDM_VERBOTEN;
    bdm_warte_bis(bdm_takt() + b->z.luecke);
    const uint32_t sperre = bdm_sperren();
    b->flanke = bdm_takt();
    b->abstand = 0;
    bdm_ergebnis_t e = byte_senden(b, BYTE_SCHREIBEN);
    if (e == BDM_OK) e = byte_senden(b, (uint8_t)(adresse >> 8));
    if (e == BDM_OK) e = byte_senden(b, (uint8_t)adresse);
    if (e == BDM_OK) e = byte_senden(b, wert);
    b->abstand += b->z.d;
    if (e == BDM_OK) e = byte_lesen(b, status);
    bdm_freigeben(sperre);
    return e;
}

static sp_ergebnis_t leitung(sp_t *p, bdm_ergebnis_t e)
{
    if (e == BDM_OK) return SP_OK;
    p->bdm = e;
    return SP_LEITUNG;
}

// Derselbe Wert darf mehrmals ankommen, also wird nach einem Fehler wiederholt.
static sp_ergebnis_t register_schreiben(sp_t *p, uint16_t adresse, uint8_t wert)
{
    bdm_ergebnis_t e = BDM_OK;
    for (int i = 0; i < VERSUCHE; i++) {
        uint8_t status = 0;
        e = schreibbefehl(&p->b, adresse, wert, &status);
        if (e == BDM_OK && status != STATUS_SOLL) e = BDM_STATUSFEHLER;
        if (e != BDM_ZEITFEHLER && e != BDM_PEGELFEHLER) break;
        p->b.wiederholt++;
    }
    return leitung(p, e);
}

// Dreimal gleich, sonst gilt der Wert nicht
static sp_ergebnis_t dreimal(sp_t *p, uint16_t adresse, uint8_t *wert)
{
    uint8_t w[BDM_ZUSTAND_ANZAHL], n;
    const sp_ergebnis_t e = leitung(p, mehrfach(&p->b, adresse, w, BDM_ZUSTAND_ANZAHL, &n));
    *wert = w[0];
    return e == SP_OK && !alle_gleich(w, BDM_ZUSTAND_ANZAHL) ? leitung(p, BDM_STATUSFEHLER) : e;
}

// ------------------------------------------------------------------ Probe

// Ein Bit daneben in der Adresse trifft FCLKDIV, ICS_C1/C2 oder den Befehlspuffer. Alles flüchtig, aber dann ist Schluss.
static sp_ergebnis_t nachbarn(sp_t *p)
{
    uint8_t w = 0;
    sp_ergebnis_t e = dreimal(p, R_FCLKDIV, &w);
    if (e == SP_OK && w != 0) e = SP_NACHBAR;
    if (e == SP_OK) e = dreimal(p, R_FSTAT, &w);
    if (e == SP_OK && w != FSTAT_RUHE) e = SP_NACHBAR;
    for (uint8_t i = 0; i < sizeof p->ics && e == SP_OK; i++) {
        e = dreimal(p, (uint16_t)(R_ICS_C1 + i), &w);
        if (e == SP_OK && w != p->ics[i]) e = SP_NACHBAR;
    }
    return e;
}

// Schreiben, bis das Register soll zeigt, höchstens VERSUCHE-mal: Ein verfälschter Wert darf nicht wie „bleibt zu“ aussehen.
// Was am Ende drinsteht, kommt nach *ist. Das andere Register ist der Zeuge: Ein Reset lädt beide neu und sähe sonst aus
// wie gelungenes Lockern. Der Status allein verrät ihn nicht immer, nach einem Einschaltreset mit BKGD low ist er wieder C8.
static sp_ergebnis_t stellen(sp_t *p, uint16_t adresse, uint8_t wert, uint8_t soll, uint8_t zeuge, uint8_t *ist)
{
    for (int i = 0; i < VERSUCHE; i++) {
        uint8_t anderes = 0;
        sp_ergebnis_t e = register_schreiben(p, adresse, wert);
        if (e == SP_OK) e = nachbarn(p);
        if (e == SP_OK) e = dreimal(p, adresse, ist);
        if (e == SP_OK) e = dreimal(p, adresse == R_FPROT ? R_EEPROT : R_FPROT, &anderes);
        if (e == SP_OK && anderes != zeuge) e = SP_ZEUGE;
        if (e != SP_OK || *ist == soll) return e;
    }
    return SP_OK;
}

static sp_ergebnis_t ablauf(sp_t *p)
{
    uint8_t w = 0;
    sp_ergebnis_t e = stellen(p, R_FPROT, FPROT_ZU, FPROT_ZU, p->eeprot, &p->fprot_zu);
    if (e == SP_OK) e = stellen(p, R_EEPROT, EEPROT_ZU, EEPROT_ZU, p->fprot_zu, &p->eeprot_zu);
    if (e == SP_OK) e = stellen(p, R_FPROT, ALLES_AUF, ALLES_AUF, p->eeprot_zu, &p->fprot_auf);
    // FPROT noch einmal zu: Beim Lockern von EEPROT muss es wieder Zeuge sein
    if (e == SP_OK) e = stellen(p, R_FPROT, FPROT_ZU, p->fprot_zu, p->eeprot_zu, &w);
    if (e == SP_OK && w != p->fprot_zu) e = SP_ZEUGE;
    if (e == SP_OK) e = stellen(p, R_EEPROT, ALLES_AUF, EEPROT_AUF, p->fprot_zu, &p->eeprot_auf);
    if (e == SP_OK) e = stellen(p, R_FPROT, ALLES_AUF, p->fprot_auf, p->eeprot_auf, &w);
    if (e == SP_OK && w != p->fprot_auf) e = SP_ZEUGE;
    return e;
}

// ------------------------------------------------------------------ Ablauf

// BKGD wieder low halten. Erst eine Bitlänge warten: Am Ende eines gelesenen Bits treibt der Chip kurz high [RM S. 608].
static void halten(sp_t *p, sp_zustand_t zustand)
{
    p->zustand = zustand;
    bdm_warte_bis(bdm_takt() + p->b.z.bit);
    bdm_halten();
}

static sp_ergebnis_t schluss(sp_t *p, sp_ergebnis_t e)
{
    if (e != SP_OK) halten(p, SP_Z_FEHLER);
    return e;
}

void sp_start(sp_t *p, bool startpegel)
{
    memset(p, 0, sizeof *p);
    bdm_start(&p->b, startpegel);
}

bdm_ergebnis_t sp_leitungstest(sp_t *p, bdm_leitung_t *l)
{
    return p->zustand == SP_Z_HALTEN ? bdm_leitungstest(&p->b, l) : BDM_ZUSTAND;
}

static sp_ergebnis_t register_ansehen(sp_t *p)
{
    sp_ergebnis_t e = dreimal(p, R_FPROT, &p->fprot);
    if (e == SP_OK) e = dreimal(p, R_EEPROT, &p->eeprot);
    for (uint8_t i = 0; i < sizeof p->uuid && e == SP_OK; i++) e = dreimal(p, (uint16_t)(R_UUID + i), &p->uuid[i]);
    for (uint8_t i = 0; i < sizeof p->ics && e == SP_OK; i++) e = dreimal(p, (uint16_t)(R_ICS_C1 + i), &p->ics[i]);
    if (e == SP_OK) e = dreimal(p, R_SPMSC1, &p->spmsc1);
    if (e == SP_OK) e = dreimal(p, R_SPMSC2, &p->spmsc2);
    if (e == SP_OK) e = dreimal(p, R_SOPT1, &p->sopt1);
    return e;
}

sp_ergebnis_t sp_verbinden(sp_t *p, bdm_befund_t *f)
{
    memset(f, 0, sizeof *f);
    // Startpegel high: BKGD war beim Start nicht gehalten, der Chip kann normal gestartet sein
    if (p->zustand != SP_Z_HALTEN || p->b.startpegel) return SP_ZUSTAND;
    f->ergebnis = loslassen(f);
    if (f->ergebnis == BDM_LEITUNG_LOW) {  // die Leitung war nie high, ein neuer Anlauf ist ohne Risiko
        bdm_halten();
        return leitung(p, f->ergebnis);
    }
    if (f->ergebnis == BDM_OK) f->ergebnis = takt_bestimmen(&p->b, f);
    if (f->ergebnis == BDM_OK) f->ergebnis = verbindung_beweisen(&p->b, f);
    if (f->ergebnis == BDM_OK && kennung_passt(f)) f->ergebnis = sperre_auswerten(&p->b, f);
    if (f->ergebnis != BDM_OK) return schluss(p, leitung(p, f->ergebnis));
    // Nur gesperrt: Dann sind RAM, Flash und EEPROM gegen Schreiben über BDM gesperrt [RM S. 272]. Das Urteil verlangt schon
    // FCLKDIV 00, ohne FCLKDIV führt der Chip keinen Lösch- oder Schreibbefehl aus [RM S. 82], und FSTAT 80
    if (f->urteil != BDM_GESPERRT) return schluss(p, SP_VORPRUEFUNG);
    sp_ergebnis_t e = register_ansehen(p);
    if (e == SP_OK && (p->fprot != ALLES_AUF || p->eeprot != EEPROT_AUF)) e = SP_VORPRUEFUNG;
    if (e == SP_OK) p->zustand = SP_Z_BEREIT;
    return schluss(p, e);
}

sp_ergebnis_t sp_probe(sp_t *p, const uint8_t uuid[8])
{
    if (p->zustand != SP_Z_BEREIT) return SP_ZUSTAND;
    if (memcmp(uuid, p->uuid, sizeof p->uuid) != 0) return SP_CHIP;
    const sp_ergebnis_t e = ablauf(p);
    if (e == SP_OK) halten(p, SP_Z_FERTIG);
    return schluss(p, e);
}

sp_ergebnis_t sp_ende(sp_t *p)
{
    if (p->zustand != SP_Z_BEREIT) return SP_ZUSTAND;
    halten(p, SP_Z_FERTIG);
    return SP_OK;
}
