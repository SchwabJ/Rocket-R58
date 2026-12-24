// Wird nach ../../bdm_leser/kern/bdm_kern.c als Quelltext eingebunden und benutzt nur dessen zwei Lesebefehle (E4, E1).
// Alle Register hier sind auch am gesperrten Chip lesbar.
#include "lage_kern.h"

#define R_FPROT 0x3028u
#define R_EEPROT 0x3029u
#define R_UUID 0x30F8u

#define LAGE_CCIF 0x80u          // Befehl fertig [RM S. 111]
#define LAGE_FDIVLD 0x80u        // FCLKDIV gesetzt [RM S. 108]
#define LAGE_FRIST_US 600000u    // ein Löschbefehl dauert rund 110 ms [DS Tab. 14]

static bdm_ergebnis_t lage_dreimal(bdm_t *b, uint16_t adresse, uint8_t *wert)
{
    uint8_t w[BDM_ZUSTAND_ANZAHL], n;
    const bdm_ergebnis_t e = mehrfach(b, adresse, w, BDM_ZUSTAND_ANZAHL, &n);
    *wert = w[0];
    return e == BDM_OK && !alle_gleich(w, BDM_ZUSTAND_ANZAHL) ? BDM_ZUSTAND : e;
}

// Ein Flash-Befehl von vor dem Neustart des ESP darf zu Ende laufen
static bdm_ergebnis_t lage_ruhe(bdm_t *b)
{
    const uint32_t anfang = bdm_takt();
    for (;;) {
        uint8_t fstat;
        const bdm_ergebnis_t e = byte_holen(b, R_FSTAT, &fstat);
        if (e != BDM_OK || (fstat & LAGE_CCIF)) return e;
        if (bdm_takt() - anfang > US(LAGE_FRIST_US)) return BDM_ZUSTAND;
    }
}

static bool lage_offen(uint8_t fsec) { return (fsec & 0x03u) == 0x02u; }  // [RM S. 109]

static bdm_ergebnis_t lage_lesen(bdm_t *b, bdm_befund_t *f, lo_ansicht_t *a)
{
    f->urteil = BDM_UNKLAR;
    bdm_ergebnis_t e = lage_ruhe(b);
    if (e == BDM_OK) e = mehrfach(b, R_FCLKDIV, f->fclkdiv, BDM_ZUSTAND_ANZAHL, &f->n_fclkdiv);
    if (e == BDM_OK) e = mehrfach(b, R_FSTAT, f->fstat, BDM_ZUSTAND_ANZAHL, &f->n_fstat);
    if (e == BDM_OK) e = mehrfach(b, R_FSEC, f->fsec, BDM_ZUSTAND_ANZAHL, &f->n_fsec);
    if (e == BDM_OK) e = mehrfach(b, NV_FSEC, f->nvfsec, BDM_ZUSTAND_ANZAHL, &f->n_nvfsec);
    if (e == BDM_OK) e = lage_dreimal(b, R_FPROT, &a->fprot);
    if (e == BDM_OK) e = lage_dreimal(b, R_EEPROT, &a->eeprot);
    for (uint16_t i = 0; i < sizeof a->uuid && e == BDM_OK; i++) e = lage_dreimal(b, (uint16_t)(R_UUID + i), &a->uuid[i]);
    if (e != BDM_OK) return e;
    if (!alle_gleich(f->fclkdiv, BDM_ZUSTAND_ANZAHL) || !alle_gleich(f->fstat, BDM_ZUSTAND_ANZAHL) ||
        !alle_gleich(f->fsec, BDM_ZUSTAND_ANZAHL))
        return BDM_OK;
    a->warm = (f->fclkdiv[0] & LAGE_FDIVLD) != 0;
    a->fsec = f->fsec[0];
    // Nach dem Einschalten zeigt FSEC die Sperre [RM S. 89]. Nach dem Löschen sagt das RM nur, dass die Sperre fällt, nicht,
    // dass FSEC es zeigt. Dann entscheidet der Flash: Gesperrt liefert er 00, gelöscht FF.
    const uint8_t nv = f->nvfsec[0];
    const bool nv_gleich = alle_gleich(f->nvfsec, BDM_ZUSTAND_ANZAHL);
    if (lage_offen(a->fsec) || (a->warm && (nv != 0 || !nv_gleich))) a->lage = nv_gleich && lage_offen(nv) ? LO_OFFEN : LO_OFFEN_BIS_AUS;
    else a->lage = !a->warm && (f->fstat[0] & 0x03u) != 0 ? LO_RESETFEHLER : LO_GESPERRT;
    f->urteil = a->lage == LO_OFFEN || a->lage == LO_OFFEN_BIS_AUS ? BDM_OFFEN : a->lage == LO_RESETFEHLER ? BDM_RESETFEHLER : BDM_GESPERRT;
    return BDM_OK;
}

// Verbinden und ansehen, auch warm. b ist frisch gestartet (BKGD low), danach ist die Leitung frei.
static void lage_ansehen(bdm_t *b, bdm_befund_t *f, lo_ansicht_t *a)
{
    memset(f, 0, sizeof *f);
    memset(a, 0, sizeof *a);
    f->ergebnis = loslassen(f);
    if (f->ergebnis == BDM_OK) f->ergebnis = takt_bestimmen(b, f);
    if (f->ergebnis == BDM_OK) f->ergebnis = verbindung_beweisen(b, f);
    if (f->ergebnis != BDM_OK || !kennung_passt(f)) return;
    f->ergebnis = lage_lesen(b, f, a);
    if (f->ergebnis == BDM_OK) return;
    f->urteil = BDM_UNKLAR;
    a->lage = LO_UNBEKANNT;
}
