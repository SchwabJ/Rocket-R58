#include "bdm_kern.h"

#include <string.h>

#include "bdm_port.h"

// Die einzigen Befehle dieses Programms (§3): READ_STATUS und READ_BYTE_WS
#define STATUS_LESEN 0xE4u
#define BYTE_LESEN 0xE1u

#define STATUS_SOLL 0xC8u  // ENBDM, BDMACT, CLKSW (§3)

#define R_SRS 0x3000u
#define R_SDIDH 0x3002u
#define R_SDIDL 0x3003u
#define R_FCLKDIV 0x3020u
#define R_FSEC 0x3021u
#define R_FSTAT 0x3026u
#define R_FERSTAT 0x3027u
#define NV_FSEC 0xFF7Fu
#define FSEC_MASKE 0xC3u  // KEYEN und SEC, die übrigen Bits sind reserviert (§5.3)

#define US(n) ((uint32_t)(n) * (BDM_TAKT_HZ / 1000000u))
#define SYNC_MIN (BDM_TAKT_HZ / 12000000u * 128u)  // 12 MHz
#define SYNC_MAX (BDM_TAKT_HZ / 4000000u * 128u)   // 4 MHz
#define HIGH_NACH_SYNC (BDM_TAKT_HZ / 4000000u)    // 250 ns, der Chip treibt frühestens nach 16 Takten (0,8 µs bei 20 MHz)
#define ANSTIEG_MAX US(100)                        // 50 kΩ × 1 nF bis 75 % wären 70 µs
#define VERSUCHE 4

// Lesen ohne Nebenwirkung: reine Status- und Einstellregister. Weggelassen: Watchdog (Schlüsselfolgen am Zähler),
// Seriell-, Zähler-, ADC- und Debug-Register (Lesen löscht dort Marken) und der Befehlspuffer des Flash-Controllers.
const uint16_t bdm_register[] = {
    0x3004, 0x3005, 0x3006, 0x3007,          // SOPT1–4
    0x3028, 0x3029, 0x302C,                  // FPROT, EEPROT, FOPT
    0x3038, 0x3039, 0x303A, 0x303B, 0x303C,  // ICS_C1–C4, ICS_S
    0x3040, 0x3041,                          // SPMSC1, SPMSC2
    0x30F8, 0x30F9, 0x30FA, 0x30FB, 0x30FC, 0x30FD, 0x30FE, 0x30FF,  // UUID
};
const uint8_t bdm_register_anzahl = sizeof bdm_register / sizeof bdm_register[0];
_Static_assert(sizeof bdm_register / sizeof bdm_register[0] <= BDM_REGISTER_MAX, "BDM_REGISTER_MAX zu klein");

bool bdm_adresse_erlaubt(uint16_t a)
{
    if (a >= BDM_FLASH_ANFANG) return true;
    if (a >= BDM_EEPROM_ANFANG && a < BDM_EEPROM_ANFANG + BDM_EEPROM_LAENGE) return true;
    if (a == R_SRS || a == R_SDIDH || a == R_SDIDL) return true;
    if (a == R_FCLKDIV || a == R_FSEC || a == R_FSTAT || a == R_FERSTAT) return true;
    for (uint8_t i = 0; i < bdm_register_anzahl; i++)
        if (a == bdm_register[i]) return true;
    return false;
}

// ------------------------------------------------------------------ Bitebene

// n BDC-Takte in CPU-Takten, sync = CPU-Takte für 128 BDC-Takte
static uint32_t bdc(uint32_t sync, uint32_t n)
{
    return (sync * n + 64u) / 128u;
}

static void zeiten_rechnen(bdm_t *b, uint32_t sync)
{
    bdm_zeiten_t *z = &b->z;
    b->sync = sync;
    z->low1 = bdc(sync, 4);
    z->low0 = bdc(sync, 13);
    z->high = bdc(sync, 4);                   // länger als nötig, aber zu Ende, bevor pruef1 die 1 zurückliest
    z->low_l = bdc(sync, 3);
    z->pruef1 = bdc(sync, 8) + b->laufzeit;   // 2 Takte bevor der Chip abtastet
    z->pruef0 = bdc(sync, 11) + b->laufzeit;  // letzter möglicher Abtastpunkt des Chips
    z->abtast = bdc(sync, 10) + b->laufzeit;
    z->bit = bdc(sync, 32);
    z->d = bdc(sync, 16);
    z->luecke = bdc(sync, 640);               // über 512: der Chip verwirft jeden Rest (§2.6)
    z->spaet1 = bdc(sync, 6);
    z->spaet_l = bdc(sync, 6);                // vor dem High-Impuls des Chips bei 7
    z->spaet_a = bdc(sync, 12) + b->laufzeit; // vor dem Loslassen des Chips bei 13
    z->abstand_max = bdc(sync, 128);          // weit unter 512
    z->unsicher = bdc(sync, 3) / 2u;          // die Fenster haben je mindestens 2 Takte Luft
}

// Fallende Flanke. Kommt sie zu spät, wird sie nicht mehr gesendet: Nach 512 Takten Pause nähme der Chip das nächste
// Bit als Anfang eines neuen Befehls (§2.6). Die Zeit wird direkt davor und danach genommen: Stünde die CPU dazwischen,
// wäre der Zeitpunkt der Flanke unbekannt und jede weitere Zeit im Bit falsch.
static BDM_SCHNELL_INLINE bdm_ergebnis_t flanke(bdm_t *b)
{
    bdm_warte_bis(b->flanke + b->abstand);
    if (!bdm_pegel()) return BDM_PEGELFEHLER;
    const uint32_t t = bdm_takt();
    if (t - b->flanke > b->z.abstand_max) return BDM_ZEITFEHLER;
    bdm_low();
    b->flanke_nach = bdm_takt();
    b->flanke = t;
    b->abstand = b->z.bit;
    return BDM_OK;
}

static BDM_SCHNELL_INLINE bool flanke_unsicher(const bdm_t *b)
{
    return b->flanke_nach - b->flanke > b->z.unsicher;
}

static BDM_SCHNELL bdm_ergebnis_t bit_senden(bdm_t *b, uint32_t eins)
{
    const bdm_ergebnis_t e = flanke(b);
    if (e != BDM_OK) return e;
    // Eine 1 rechnet ab dem frühesten Zeitpunkt der Flanke (nie zu lange low), eine 0 ab dem spätesten (nie zu kurz)
    const uint32_t t0 = eins ? b->flanke : b->flanke_nach;
    const uint32_t low = eins ? b->z.low1 : b->z.low0;
    if (!eins) {
        bdm_warte_bis(t0 + b->z.pruef0);
        if (bdm_pegel()) {
            bdm_los();
            return BDM_PEGELFEHLER;
        }
    }
    bdm_warte_bis(t0 + low);
    bdm_high();
    const uint32_t geschaltet = bdm_takt() - t0;
    // ab dem wirklichen Umschalten: Einen zu kurzen Impuls sähe der Chip nicht, und das nächste Bit ginge verloren
    bdm_warte_bis(t0 + geschaltet + b->z.high);
    bdm_los();
    if (flanke_unsicher(b)) return BDM_ZEITFEHLER;
    if (eins) {
        if (geschaltet > b->z.spaet1) return BDM_ZEITFEHLER;
        bdm_warte_bis(t0 + b->z.pruef1);
        if (!bdm_pegel()) return BDM_PEGELFEHLER;
    }
    return BDM_OK;
}

static BDM_SCHNELL bdm_ergebnis_t bit_lesen(bdm_t *b, uint8_t *byte)
{
    const bdm_ergebnis_t e = flanke(b);
    if (e != BDM_OK) return e;
    const uint32_t t0 = b->flanke;
    bdm_warte_bis(t0 + b->z.low_l);
    bdm_los();
    const uint32_t los = bdm_takt() - t0;
    bdm_warte_bis(t0 + b->z.abtast);
    const uint32_t v = bdm_pegel();
    const uint32_t gelesen = bdm_takt() - t0;
    if (flanke_unsicher(b) || los > b->z.spaet_l || gelesen > b->z.spaet_a) return BDM_ZEITFEHLER;
    *byte = (uint8_t)((uint32_t)*byte << 1 | v);
    return BDM_OK;
}

static BDM_SCHNELL bdm_ergebnis_t byte_senden(bdm_t *b, uint8_t wert)
{
    for (uint32_t i = 0; i < 8; i++) {
        const bdm_ergebnis_t e = bit_senden(b, (uint32_t)wert >> (7 - i) & 1u);
        if (e != BDM_OK) return e;
    }
    return BDM_OK;
}

static BDM_SCHNELL bdm_ergebnis_t byte_lesen(bdm_t *b, uint8_t *wert)
{
    *wert = 0;
    for (uint32_t i = 0; i < 8; i++) {
        const bdm_ergebnis_t e = bit_lesen(b, wert);
        if (e != BDM_OK) return e;
    }
    return BDM_OK;
}

// ------------------------------------------------------------------ Befehle

// Einzige Stelle, die einen Befehl sendet. Der ganze Befehl läuft in einer Sperre: Eine Unterbrechung mittendrin könnte
// die 512 Takte überschreiten, dann läse der Chip das nächste Adressbyte als Befehlscode.
static BDM_SCHNELL bdm_ergebnis_t befehl(bdm_t *b, uint8_t code, uint16_t adresse, uint8_t *status, uint8_t *wert)
{
    if (code != STATUS_LESEN && code != BYTE_LESEN) return BDM_VERBOTEN;
    if (code == BYTE_LESEN && !bdm_adresse_erlaubt(adresse)) return BDM_VERBOTEN;

    bdm_warte_bis(bdm_takt() + b->z.luecke);
    const uint32_t sperre = bdm_sperren();
    b->flanke = bdm_takt();
    b->abstand = 0;
    bdm_ergebnis_t e = byte_senden(b, code);
    if (code == BYTE_LESEN) {
        if (e == BDM_OK) e = byte_senden(b, (uint8_t)(adresse >> 8));
        if (e == BDM_OK) e = byte_senden(b, (uint8_t)adresse);
        b->abstand += b->z.d;
    }
    if (e == BDM_OK) e = byte_lesen(b, status);
    if (e == BDM_OK && code == BYTE_LESEN) e = byte_lesen(b, wert);
    bdm_freigeben(sperre);
    return e;
}

// Zeit- und Pegelfehler erkennt der ESP selbst und bricht den Befehl ab, bevor der Chip ihn ausführt. Nur sie werden
// wiederholt. Ein falscher Status beendet das Lesen sofort (§6.2).
static bdm_ergebnis_t befehl_wiederholt(bdm_t *b, uint8_t code, uint16_t adresse, uint8_t *status, uint8_t *wert)
{
    bdm_ergebnis_t e = BDM_OK;
    for (int i = 0; i < VERSUCHE; i++) {
        e = befehl(b, code, adresse, status, wert);
        if (e != BDM_ZEITFEHLER && e != BDM_PEGELFEHLER) break;
        b->wiederholt++;
    }
    return e;
}

static bdm_ergebnis_t status_lesen(bdm_t *b, uint8_t *status)
{
    uint8_t leer;
    const bdm_ergebnis_t e = befehl_wiederholt(b, STATUS_LESEN, 0, status, &leer);
    if (e == BDM_OK) b->letzter_status = *status;
    return e;
}

static bdm_ergebnis_t byte_holen(bdm_t *b, uint16_t adresse, uint8_t *wert)
{
    uint8_t status = 0;
    const bdm_ergebnis_t e = befehl_wiederholt(b, BYTE_LESEN, adresse, &status, wert);
    if (e != BDM_OK) return e;
    b->letzter_status = status;
    return status == STATUS_SOLL ? BDM_OK : BDM_STATUSFEHLER;
}

// SYNC (§2.4): 1 ms low, kurzer High-Impuls, Antwort des Chips messen (128 BDC-Takte low). Misst nebenbei die Laufzeit
// vom eigenen Schalten bis zum gelesenen Pegel.
static BDM_SCHNELL bdm_ergebnis_t sync_messen(bdm_t *b, uint32_t *dauer)
{
    bdm_pause_us(150);  // über 512 Takte Ruhe, auch bei 4 MHz
    if (!bdm_pegel()) return BDM_LEITUNG_LOW;
    uint32_t sperre = bdm_sperren();
    uint32_t t = bdm_takt();
    bdm_low();
    while (bdm_pegel() && bdm_takt() - t < US(2)) { }
    const uint32_t laufzeit = bdm_takt() - t;
    bdm_freigeben(sperre);
    if (laufzeit >= US(1)) {
        bdm_los();
        return BDM_LEITUNG_HIGH;
    }
    bdm_pause_us(1000);

    sperre = bdm_sperren();
    t = bdm_takt();
    bdm_high();
    bdm_warte_bis(t + HIGH_NACH_SYNC);
    bdm_los();
    // Pegelwechsel abwarten: erst high (der eigene Impuls kommt um die Laufzeit später an), dann low und high vom Chip
    uint32_t wann[3] = {0, 0, 0};
    uint32_t n = 0;
    while (n < 3 && bdm_takt() - t < US(300)) {
        if (bdm_pegel() == (n == 1 ? 0u : 1u)) wann[n++] = bdm_takt();
    }
    bdm_freigeben(sperre);
    if (n < 3) return n == 1 ? BDM_KEINE_ANTWORT : BDM_LEITUNG_LOW;
    *dauer = wann[2] - wann[1];
    b->laufzeit = laufzeit;
    return BDM_OK;
}

// ------------------------------------------------------------------ Ablauf

void bdm_halten(void)
{
    bdm_low();
}

void bdm_start(bdm_t *b, bool startpegel)
{
    memset(b, 0, sizeof *b);
    b->startpegel = startpegel;
    b->zustand = BDM_Z_HALTEN;
    bdm_halten();
}

bdm_ergebnis_t bdm_leitungstest(bdm_t *b, bdm_leitung_t *l)
{
    if (b->zustand != BDM_Z_HALTEN) return BDM_ZUSTAND;
    bdm_los();
    bdm_pull(-1);
    bdm_pause_us(1000);
    l->pulldown = (uint8_t)bdm_pegel();
    bdm_pull(1);
    bdm_pause_us(1000);
    l->pullup = (uint8_t)bdm_pegel();
    bdm_pull(0);
    bdm_halten();
    bdm_pause_us(10);
    l->getrieben = (uint8_t)bdm_pegel();
    return BDM_OK;
}

static bool alle_gleich(const uint8_t *w, uint32_t n)
{
    for (uint32_t i = 1; i < n; i++)
        if (w[i] != w[0]) return false;
    return true;
}

static bdm_ergebnis_t mehrfach(bdm_t *b, uint16_t adresse, uint8_t *ziel, uint32_t n, uint8_t *gelesen)
{
    for (uint32_t i = 0; i < n; i++) {
        const bdm_ergebnis_t e = byte_holen(b, adresse, &ziel[i]);
        if (e != BDM_OK) return e;
        *gelesen = (uint8_t)(i + 1);
    }
    return BDM_OK;
}

// Erstes Loslassen ohne High-Impuls: Steigt die Leitung von selbst, hat der Chip Spannung (sein Pull-up zieht) und die
// Brücke ist weg. Erst danach darf der ESP high treiben.
static bdm_ergebnis_t loslassen(bdm_befund_t *f)
{
    bdm_pause_us(100000);
    const uint32_t sperre = bdm_sperren();
    const uint32_t t = bdm_takt();
    bdm_los();
    while (!bdm_pegel() && bdm_takt() - t < ANSTIEG_MAX) { }
    f->anstieg = bdm_takt() - t;
    bdm_freigeben(sperre);
    if (f->anstieg >= ANSTIEG_MAX) return BDM_LEITUNG_LOW;
    bdm_pause_us(5000);  // SYNC-Antwort auf das lange Low abwarten, FLL einschwingen lassen (§4.2)
    for (int i = 0; i < 100; i++) {
        if (!bdm_pegel()) return BDM_UNRUHIG;
        bdm_pause_us(1);
    }
    return BDM_OK;
}

static bdm_ergebnis_t takt_bestimmen(bdm_t *b, bdm_befund_t *f)
{
    uint32_t min = UINT32_MAX, max = 0, summe = 0, laufzeit = UINT32_MAX;
    for (int i = 0; i < BDM_SYNC_ANZAHL; i++) {
        const bdm_ergebnis_t e = sync_messen(b, &f->sync[i]);
        if (e != BDM_OK) return e;
        f->n_sync++;
        summe += f->sync[i];
        if (f->sync[i] < min) min = f->sync[i];
        if (f->sync[i] > max) max = f->sync[i];
        if (b->laufzeit < laufzeit) laufzeit = b->laufzeit;
    }
    if (max - min > min / 50u) return BDM_SYNC_SCHWANKT;
    if (min < SYNC_MIN || max > SYNC_MAX) return BDM_TAKT_BEREICH;
    b->laufzeit = laufzeit;
    b->sync_anfang = summe / BDM_SYNC_ANZAHL;
    zeiten_rechnen(b, b->sync_anfang);
    // Die Prüf- und Abtastpunkte sind um die Laufzeit verschoben. Über 3 BDC-Takten stimmt etwas mit der Leitung nicht.
    return b->laufzeit <= bdc(b->sync, 3) ? BDM_OK : BDM_PEGELFEHLER;
}

// §5.3 Stufe 1
static bdm_ergebnis_t verbindung_beweisen(bdm_t *b, bdm_befund_t *f)
{
    bdm_ergebnis_t e;
    for (uint32_t i = 0; i < BDM_KENNUNG_ANZAHL; i++) {
        if ((e = status_lesen(b, &f->status[i])) != BDM_OK) return e;
        f->n_status++;
    }
    if (!alle_gleich(f->status, BDM_KENNUNG_ANZAHL)) return BDM_STATUSFEHLER;
    if (f->status[0] == 0) f->urteil = BDM_LAEUFT;
    if (f->status[0] != STATUS_SOLL) return BDM_STATUSFEHLER;
    if ((e = mehrfach(b, R_SDIDH, f->sdidh, BDM_KENNUNG_ANZAHL, &f->n_sdidh)) != BDM_OK) return e;
    if ((e = mehrfach(b, R_SDIDL, f->sdidl, BDM_KENNUNG_ANZAHL, &f->n_sdidl)) != BDM_OK) return e;
    if ((e = mehrfach(b, R_SRS, f->srs, BDM_KENNUNG_ANZAHL, &f->n_srs)) != BDM_OK) return e;
    return BDM_OK;
}

static bool kennung_passt(const bdm_befund_t *f)
{
    return alle_gleich(f->sdidh, BDM_KENNUNG_ANZAHL) && alle_gleich(f->sdidl, BDM_KENNUNG_ANZAHL) &&
           alle_gleich(f->srs, BDM_KENNUNG_ANZAHL) && (f->sdidh[0] & 0x0Fu) == 0 && f->sdidl[0] == 0x40u &&
           (f->srs[0] & 0x80u) != 0 && (f->srs[0] & 0x01u) == 0;
}

// §5.3 Stufe 2, die Reihenfolge ist Vorgabe
static bdm_ergebnis_t sperre_auswerten(bdm_t *b, bdm_befund_t *f)
{
    bdm_ergebnis_t e;
    f->urteil = BDM_UNKLAR;
    if ((e = mehrfach(b, R_FCLKDIV, f->fclkdiv, BDM_ZUSTAND_ANZAHL, &f->n_fclkdiv)) != BDM_OK) return e;
    if ((e = mehrfach(b, R_FSTAT, f->fstat, BDM_ZUSTAND_ANZAHL, &f->n_fstat)) != BDM_OK) return e;
    if (!alle_gleich(f->fclkdiv, BDM_ZUSTAND_ANZAHL) || !alle_gleich(f->fstat, BDM_ZUSTAND_ANZAHL)) return BDM_OK;
    if ((f->fstat[0] & 0x03u) == 0x03u) {
        f->urteil = BDM_RESETFEHLER;
        return BDM_OK;
    }
    if (f->fclkdiv[0] != 0 || f->fstat[0] != 0x80u) return BDM_OK;
    if ((e = mehrfach(b, R_FSEC, f->fsec, BDM_ZUSTAND_ANZAHL, &f->n_fsec)) != BDM_OK) return e;
    if (!alle_gleich(f->fsec, BDM_ZUSTAND_ANZAHL)) return BDM_OK;
    if ((f->fsec[0] & 0x03u) != 0x02u) {
        f->urteil = BDM_GESPERRT;
        return BDM_OK;
    }
    if ((e = mehrfach(b, NV_FSEC, f->nvfsec, BDM_ZUSTAND_ANZAHL, &f->n_nvfsec)) != BDM_OK) return e;
    if (alle_gleich(f->nvfsec, BDM_ZUSTAND_ANZAHL) && ((f->nvfsec[0] ^ f->fsec[0]) & FSEC_MASKE) == 0)
        f->urteil = BDM_OFFEN;
    return BDM_OK;
}

void bdm_verbinden(bdm_t *b, bdm_befund_t *f)
{
    memset(f, 0, sizeof *f);
    // Startpegel high: BKGD war beim Start nicht gehalten, der Chip kann normal gestartet sein
    if (b->zustand != BDM_Z_HALTEN || b->startpegel) {
        f->ergebnis = BDM_ZUSTAND;
        return;
    }
    f->ergebnis = loslassen(f);
    if (f->ergebnis == BDM_LEITUNG_LOW) {  // die Leitung war nie high, ein neuer Anlauf ist ohne Risiko
        bdm_halten();
        return;
    }
    if (f->ergebnis == BDM_OK) f->ergebnis = takt_bestimmen(b, f);
    if (f->ergebnis == BDM_OK) f->ergebnis = verbindung_beweisen(b, f);
    if (f->ergebnis == BDM_OK && kennung_passt(f)) f->ergebnis = sperre_auswerten(b, f);
    if (f->ergebnis == BDM_OK && f->urteil == BDM_OFFEN) {
        b->zustand = BDM_Z_OFFEN;
        return;
    }
    b->zustand = f->urteil == BDM_GESPERRT ? BDM_Z_GESPERRT : BDM_Z_FEHLER;
    bdm_halten();
}

static bdm_ergebnis_t scheitern(bdm_t *b, bdm_ergebnis_t e)
{
    b->zustand = BDM_Z_FEHLER;
    bdm_halten();
    return e;
}

static bdm_ergebnis_t nachstellen(bdm_t *b)
{
    uint32_t sync;
    const uint32_t laufzeit = b->laufzeit;
    const bdm_ergebnis_t e = sync_messen(b, &sync);
    b->laufzeit = laufzeit;
    if (e != BDM_OK) return e;
    const uint32_t weg = sync > b->sync_anfang ? sync - b->sync_anfang : b->sync_anfang - sync;
    if (weg > b->sync_anfang / 20u) return BDM_SYNC_SCHWANKT;
    zeiten_rechnen(b, sync);
    return BDM_OK;
}

bdm_ergebnis_t bdm_block(bdm_t *b, uint16_t adresse, uint32_t laenge, uint8_t *ziel)
{
    if (b->zustand != BDM_Z_OFFEN) return BDM_ZUSTAND;
    if (laenge == 0 || laenge > BDM_BLOCK_MAX) return BDM_VERBOTEN;
    const uint32_t ende = (uint32_t)adresse + laenge;
    const bool flash = adresse >= BDM_FLASH_ANFANG && ende <= BDM_FLASH_ANFANG + BDM_FLASH_LAENGE;
    const bool eeprom = adresse >= BDM_EEPROM_ANFANG && ende <= BDM_EEPROM_ANFANG + BDM_EEPROM_LAENGE;
    if (!flash && !eeprom) return BDM_VERBOTEN;
    bdm_ergebnis_t e = nachstellen(b);
    for (uint32_t i = 0; i < laenge && e == BDM_OK; i++) e = byte_holen(b, (uint16_t)(adresse + i), &ziel[i]);
    return e == BDM_OK ? e : scheitern(b, e);
}

bdm_ergebnis_t bdm_register_lesen(bdm_t *b, uint8_t *ziel)
{
    if (b->zustand != BDM_Z_OFFEN) return BDM_ZUSTAND;
    bdm_ergebnis_t e = nachstellen(b);
    for (uint32_t i = 0; i < bdm_register_anzahl && e == BDM_OK; i++) {
        uint8_t n;
        e = mehrfach(b, bdm_register[i], &ziel[i * BDM_REGISTER_LESEN], BDM_REGISTER_LESEN, &n);
    }
    return e == BDM_OK ? e : scheitern(b, e);
}

bdm_ergebnis_t bdm_abschluss(bdm_t *b, uint8_t fclkdiv[3], uint8_t fstat[3], uint8_t ferstat[3], uint8_t status[3])
{
    if (b->zustand != BDM_Z_OFFEN) return BDM_ZUSTAND;
    uint8_t n;
    bdm_ergebnis_t e = nachstellen(b);
    if (e == BDM_OK) e = mehrfach(b, R_FCLKDIV, fclkdiv, 3, &n);
    if (e == BDM_OK) e = mehrfach(b, R_FSTAT, fstat, 3, &n);
    if (e == BDM_OK) e = mehrfach(b, R_FERSTAT, ferstat, 3, &n);
    for (int i = 0; i < 3 && e == BDM_OK; i++) e = status_lesen(b, &status[i]);
    if (e != BDM_OK) return scheitern(b, e);
    b->zustand = BDM_Z_FERTIG;
    bdm_halten();
    return BDM_OK;
}
