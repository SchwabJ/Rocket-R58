// Bitebene, SYNC, Verbindungsbeweis und Lesebefehle kommen unverändert aus dem Leser, wie beim Schreiber als Quelltext.
#include "../../bdm_leser/kern/bdm_kern.c"

#include "abgleich_kern.h"

// Einziger zusätzlicher BDC-Befehl: C1/AAAA/WD/d/SS [RM S. 611]
#define BYTE_SCHREIBEN 0xC1u

#define R_FPROT 0x3028u
#define R_EEPROT 0x3029u
#define R_ICS_C1 0x3038u
#define R_ICS_C2 0x3039u
#define R_ICS_C3 0x303Au
#define R_ICS_C4 0x303Bu
#define R_ICS_S 0x303Cu
#define R_UUID 0x30F8u

#define ICS_C1_SOLL 0x04u  // FLL am internen Takt [RM S. 216]
#define ICS_C2_SOLL 0x20u  // Teiler 2 [RM S. 217]: Bustakt = DCO / 2. Bleibt immer so
#define ICS_S_MASKE 0x5Cu  // LOCK, IREFST, CLKST. LOLS bleibt nach dem Verstellen stehen und sagt hier nichts [RM S. 219]
#define ICS_S_SOLL 0x50u

#define SCHRITT_MAX 8u         // je Schritt höchstens so viele Stufen: Der Chiptakt ändert sich nur um wenige Prozent
#define EINSCHWINGEN_US 5000u  // die FLL braucht bis 2 ms [DS Tab. 12]
#define LOCK_VERSUCHE 20
#define SYNC_SCHNELLSTE (BDM_TAKT_HZ / 10000000u * 128u)  // 10 MHz Bustakt = 20 MHz DCO

// ------------------------------------------------------------------ Schreiben

static bool schreiben_erlaubt(uint16_t adresse, uint8_t wert)
{
    switch (adresse) {
    case R_ICS_C3: return true;
    case R_ICS_C4: return wert <= 1u;  // nur das Feinbit, LOLIE und CME bleiben aus [RM S. 218–219]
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

static ab_ergebnis_t leitung(ab_t *a, bdm_ergebnis_t e)
{
    if (e == BDM_OK) return AB_OK;
    a->bdm = e;
    return AB_LEITUNG;
}

// Derselbe Wert darf mehrmals ankommen, also wird nach einem Fehler wiederholt.
static ab_ergebnis_t register_schreiben(ab_t *a, uint16_t adresse, uint8_t wert)
{
    bdm_ergebnis_t e = BDM_OK;
    for (int i = 0; i < VERSUCHE; i++) {
        uint8_t status = 0;
        e = schreibbefehl(&a->b, adresse, wert, &status);
        if (e == BDM_OK && status != STATUS_SOLL) e = BDM_STATUSFEHLER;
        if (e != BDM_ZEITFEHLER && e != BDM_PEGELFEHLER) break;
        a->b.wiederholt++;
    }
    return leitung(a, e);
}

static ab_ergebnis_t lesen(ab_t *a, uint16_t adresse, uint8_t *wert) { return leitung(a, byte_holen(&a->b, adresse, wert)); }

static ab_ergebnis_t dreimal(ab_t *a, uint16_t adresse, uint8_t *wert)
{
    uint8_t w[BDM_ZUSTAND_ANZAHL], n;
    const ab_ergebnis_t e = leitung(a, mehrfach(&a->b, adresse, w, BDM_ZUSTAND_ANZAHL, &n));
    *wert = w[0];
    return e == AB_OK && !alle_gleich(w, BDM_ZUSTAND_ANZAHL) ? AB_RUECKLESEN : e;
}

// ------------------------------------------------------------------ Messen

// n SYNC-Antworten. Die Messschleife rastert mit rund 8 CPU-Takten, das sind 0,3 %. Genauer wird erst die Summe: Der Chip
// antwortet auf seinem eigenen Takt, jede Antwort trifft das Raster also an einer anderen Stelle. Die wechselnde Pause davor
// verhindert, dass beide Takte zufällig im Gleichschritt laufen. Ein Ausreißer über 2 % verwirft die ganze Reihe.
static ab_ergebnis_t messen(ab_t *a, uint32_t n, ab_messung_t *m)
{
    const uint32_t laufzeit = a->b.laufzeit;
    bdm_ergebnis_t e = BDM_OK;
    for (int versuch = 0; versuch < VERSUCHE; versuch++) {
        *m = (ab_messung_t){.min = UINT32_MAX};
        for (e = BDM_OK; m->n < n && e == BDM_OK; m->n++) {
            uint32_t sync = 0;
            bdm_warte_bis(bdm_takt() + m->n * 7u % 32u);
            e = sync_messen(&a->b, &sync);
            m->summe += sync;
            if (sync < m->min) m->min = sync;
            if (sync > m->max) m->max = sync;
        }
        if (e == BDM_OK && m->max - m->min > m->min / 50u) e = BDM_SYNC_SCHWANKT;
        if (e == BDM_OK) break;
        a->b.wiederholt++;
    }
    a->b.laufzeit = laufzeit;
    return leitung(a, e);
}

// ------------------------------------------------------------------ Verstellen

static ab_ergebnis_t takt_nachstellen(ab_t *a, uint32_t *sync)
{
    ab_messung_t m;
    const ab_ergebnis_t e = messen(a, 4, &m);
    if (e != AB_OK) return e;
    *sync = m.summe / m.n;
    if (*sync < SYNC_MIN || *sync > SYNC_MAX) return leitung(a, BDM_TAKT_BEREICH);
    a->b.sync_anfang = *sync;
    zeiten_rechnen(&a->b, *sync);
    return AB_OK;
}

// Ein Schritt. Gilt erst, wenn beide Register und die übrige Takteinstellung zurückgelesen stimmen und die FLL eingerastet ist.
static ab_ergebnis_t schritt(ab_t *a, uint16_t trimm)
{
    const uint8_t c3 = (uint8_t)(trimm >> 1), c4 = trimm & 1u;
    uint32_t sync = 0;
    ab_ergebnis_t e = AB_RUECKLESEN;
    for (int i = 0; i < VERSUCHE && e == AB_RUECKLESEN; i++) {
        uint8_t w[4] = {0, 0, 0, 0};
        e = register_schreiben(a, R_ICS_C3, c3);
        if (e == AB_OK) e = register_schreiben(a, R_ICS_C4, c4);
        bdm_pause_us(EINSCHWINGEN_US);
        if (e == AB_OK) e = takt_nachstellen(a, &sync);
        for (uint8_t k = 0; k < 4 && e == AB_OK; k++) e = lesen(a, (uint16_t)(R_ICS_C1 + k), &w[k]);
        if (e != AB_OK) return e;
        if (w[0] != ICS_C1_SOLL || w[1] != ICS_C2_SOLL) return AB_STARTWERT;
        if (w[2] != c3 || w[3] != c4) e = AB_RUECKLESEN;
    }
    if (e != AB_OK) return e;
    a->trimm = trimm;
    uint8_t s = 0;
    for (int i = 0; i < LOCK_VERSUCHE; i++) {
        e = lesen(a, R_ICS_S, &s);
        if (e != AB_OK) return e;
        if ((s & ICS_S_MASKE) == ICS_S_SOLL) return sync < SYNC_SCHNELLSTE ? AB_ZU_SCHNELL : AB_OK;
        bdm_pause_us(1000);
    }
    return AB_KEIN_LOCK;
}

static ab_ergebnis_t stellen(ab_t *a, uint16_t ziel)
{
    while (a->trimm != ziel) {
        const uint16_t vorher = a->trimm;
        const uint16_t weg = ziel > vorher ? (uint16_t)(ziel - vorher) : (uint16_t)(vorher - ziel);
        const uint16_t k = weg < SCHRITT_MAX ? weg : SCHRITT_MAX;
        const ab_ergebnis_t e = schritt(a, (uint16_t)(ziel > vorher ? vorher + k : vorher - k));
        if (e == AB_ZU_SCHNELL) {
            const ab_ergebnis_t zurueck = schritt(a, vorher);
            return zurueck == AB_OK ? AB_ZU_SCHNELL : zurueck;
        }
        if (e != AB_OK) return e;
    }
    return AB_OK;
}

// ------------------------------------------------------------------ Ablauf

// BKGD wieder low halten. Erst eine Bitlänge warten: Am Ende eines gelesenen Bits treibt der Chip kurz high [RM S. 608].
static void halten(ab_t *a, ab_zustand_t zustand)
{
    a->zustand = zustand;
    bdm_warte_bis(bdm_takt() + a->b.z.bit);
    bdm_halten();
}

static ab_ergebnis_t schluss(ab_t *a, ab_ergebnis_t e)
{
    if (e == AB_OK || e == AB_ZU_SCHNELL) return e;
    halten(a, AB_Z_FEHLER);
    return e;
}

void ab_start(ab_t *a, bool startpegel)
{
    memset(a, 0, sizeof *a);
    bdm_start(&a->b, startpegel);
}

bdm_ergebnis_t ab_leitungstest(ab_t *a, bdm_leitung_t *l)
{
    return a->zustand == AB_Z_HALTEN ? bdm_leitungstest(&a->b, l) : BDM_ZUSTAND;
}

static ab_ergebnis_t register_ansehen(ab_t *a)
{
    ab_ergebnis_t e = dreimal(a, R_FPROT, &a->fprot);
    if (e == AB_OK) e = dreimal(a, R_EEPROT, &a->eeprot);
    for (uint8_t i = 0; i < sizeof a->uuid && e == AB_OK; i++) e = dreimal(a, (uint16_t)(R_UUID + i), &a->uuid[i]);
    for (uint8_t i = 0; i < sizeof a->ics && e == AB_OK; i++) e = dreimal(a, (uint16_t)(R_ICS_C1 + i), &a->ics[i]);
    if (e != AB_OK) return e;
    if (a->ics[0] != ICS_C1_SOLL || a->ics[1] != ICS_C2_SOLL || a->ics[3] > 1u || (a->ics[4] & ICS_S_MASKE) != ICS_S_SOLL) return AB_STARTWERT;
    a->trimm = a->anfang = (uint16_t)(a->ics[2] << 1 | a->ics[3]);
    return AB_OK;
}

ab_ergebnis_t ab_verbinden(ab_t *a, bdm_befund_t *f)
{
    memset(f, 0, sizeof *f);
    // Startpegel high: BKGD war beim Start nicht gehalten, der Chip kann normal gestartet sein
    if (a->zustand != AB_Z_HALTEN || a->b.startpegel) return AB_ZUSTAND;
    f->ergebnis = loslassen(f);
    if (f->ergebnis == BDM_LEITUNG_LOW) {  // die Leitung war nie high, ein neuer Anlauf ist ohne Risiko
        bdm_halten();
        return leitung(a, f->ergebnis);
    }
    if (f->ergebnis == BDM_OK) f->ergebnis = takt_bestimmen(&a->b, f);
    if (f->ergebnis == BDM_OK) f->ergebnis = verbindung_beweisen(&a->b, f);
    if (f->ergebnis == BDM_OK && kennung_passt(f)) f->ergebnis = sperre_auswerten(&a->b, f);
    if (f->ergebnis != BDM_OK) return schluss(a, leitung(a, f->ergebnis));
    if (f->urteil != BDM_GESPERRT && f->urteil != BDM_OFFEN) return schluss(a, AB_ZUSTAND);
    const ab_ergebnis_t e = register_ansehen(a);
    if (e == AB_OK) a->zustand = AB_Z_BEREIT;
    return schluss(a, e);
}

ab_ergebnis_t ab_punkt(ab_t *a, uint32_t trimm, uint32_t n, ab_messung_t *m)
{
    *m = (ab_messung_t){0};
    if (a->zustand != AB_Z_BEREIT) return AB_ZUSTAND;
    if (trimm > AB_TRIMM_MAX || n == 0 || n > AB_MESSUNGEN_MAX) return AB_VERBOTEN;
    ab_ergebnis_t e = stellen(a, (uint16_t)trimm);
    if (e == AB_OK) e = messen(a, n, m);
    return schluss(a, e);
}

ab_ergebnis_t ab_ende(ab_t *a)
{
    if (a->zustand != AB_Z_BEREIT) return AB_ZUSTAND;
    uint8_t teiler = 0, fstat = 0;
    ab_ergebnis_t e = stellen(a, a->anfang);
    if (e == AB_OK) e = lesen(a, R_FCLKDIV, &teiler);
    if (e == AB_OK) e = lesen(a, R_FSTAT, &fstat);
    if (e == AB_OK && (teiler != 0 || fstat != 0x80u)) e = AB_RUECKLESEN;
    if (e != AB_OK) return schluss(a, e);
    halten(a, AB_Z_FERTIG);
    return AB_OK;
}
