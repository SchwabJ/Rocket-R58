// Update des Regelrechners über den USART-Bootloader (AN3155). Siehe include/n_stm_flash.h.
#include "n_stm_flash.h"

#include <stdio.h>
#include <string.h>

#define ACK 0x79
#define NACK 0x1F
#define T_ANTWORT_MS 1000
#define T_LOESCHEN_MS 3000
#define T_SYNC_MS 300
#define SYNC_VERSUCHE 4
#define LOESCH_NACHLAUF_MS 40       // Bootloader V11.3: nach dem Löschen bis 40 ms warten (PERIPHERIE.md §C)
#define BEFEHL_PAUSE_MS 100         // nach BEFEHL BOOTLOADER: Software-Reset und Sprung in den Systemspeicher
#define RESET_MS 20                 // Dauer des NRST-Pulses
#define START_MS 150                // Bootloader nach dem Reset starten lassen

static void meldung(nsf_t *f, const nsf_hal_t *h, int prozent, const char *text)
{
    snprintf(f->text, sizeof f->text, "%s", text);
    if (h->fortschritt) h->fortschritt(h->ctx, prozent, f->text);
}

const char *nsf_ergebnis_text(nsf_ergebnis_t e)
{
    switch (e) {
    case NSF_OK: return "STM32 aktualisiert";
    case NSF_KEIN_ABBILD: return "kein STM32-Abbild eingebettet";
    case NSF_ABBILD_GROSS: return "Abbild größer als der Flash des STM32 (128 KB)";
    case NSF_GESPERRT: return "gerade erst neu gestartet: 2 s Pause, dann erneut versuchen";
    case NSF_KEIN_SYNC: return "Bootloader antwortet nicht";
    case NSF_NACK: return "Bootloader lehnt einen Befehl ab";
    case NSF_ZEIT: return "Bootloader antwortet nicht mehr (Zeitüberschreitung)";
    case NSF_PROTOKOLL: return "unerwartete Antwort des Bootloaders";
    case NSF_ID_FALSCH: return "falscher Chip (Produkt-ID nicht 0x460)";
    case NSF_BL_ID_FALSCH: return "falsche Bootloader-Version (erwartet 0xB4)";
    case NSF_BEFEHL_FEHLT: return "Bootloader kann einen nötigen Befehl nicht";
    case NSF_PRUEFFEHLER: return "Prüfung nach dem Schreiben fehlgeschlagen";
    default: return "?";
    }
}

void nsf_init(nsf_t *f)
{
    memset(f, 0, sizeof *f);
    f->sperre_bis = INT64_MIN;
}

// ------------------------------------------------------------------ Bausteine
static nsf_ergebnis_t ack(const nsf_hal_t *h, uint32_t timeout_ms)
{
    uint8_t b;
    if (h->lesen(h->ctx, &b, 1, timeout_ms) != 1) return NSF_ZEIT;
    if (b == ACK) return NSF_OK;
    if (b == NACK) return NSF_NACK;
    return NSF_PROTOKOLL;
}

static void senden(const nsf_hal_t *h, const uint8_t *d, size_t n)
{
    h->senden(h->ctx, d, n);
}

// Befehl + Komplement senden, ACK abwarten
static nsf_ergebnis_t befehl(const nsf_hal_t *h, uint8_t cmd)
{
    const uint8_t b[2] = {cmd, (uint8_t)~cmd};
    h->leeren(h->ctx);
    senden(h, b, 2);
    return ack(h, T_ANTWORT_MS);
}

static nsf_ergebnis_t adresse(const nsf_hal_t *h, uint32_t a)
{
    uint8_t b[5] = {(uint8_t)(a >> 24), (uint8_t)(a >> 16), (uint8_t)(a >> 8), (uint8_t)a, 0};
    b[4] = (uint8_t)(b[0] ^ b[1] ^ b[2] ^ b[3]);
    senden(h, b, 5);
    return ack(h, T_ANTWORT_MS);
}

// Read Memory: n Byte (1…256) ab a
static nsf_ergebnis_t lesen_speicher(const nsf_hal_t *h, uint32_t a, uint8_t *aus, size_t n)
{
    nsf_ergebnis_t e = befehl(h, 0x11);
    if (e != NSF_OK) return e;
    if ((e = adresse(h, a)) != NSF_OK) return e;
    const uint8_t b[2] = {(uint8_t)(n - 1), (uint8_t)~(n - 1)};
    senden(h, b, 2);
    if ((e = ack(h, T_ANTWORT_MS)) != NSF_OK) return e;
    return h->lesen(h->ctx, aus, n, T_ANTWORT_MS) == n ? NSF_OK : NSF_ZEIT;
}

// Extended Erase einer Seite (genau eine Seite je Befehl)
static nsf_ergebnis_t loeschen_seite(const nsf_hal_t *h, uint16_t seite)
{
    nsf_ergebnis_t e = befehl(h, 0x44);
    if (e != NSF_OK) return e;
    uint8_t b[5] = {0x00, 0x00, (uint8_t)(seite >> 8), (uint8_t)seite, 0};   // N = 0: eine Seite
    b[4] = (uint8_t)(b[0] ^ b[1] ^ b[2] ^ b[3]);
    senden(h, b, 5);
    e = ack(h, T_LOESCHEN_MS);
    if (e == NSF_OK) h->warten(h->ctx, LOESCH_NACHLAUF_MS);
    return e;
}

static nsf_ergebnis_t schreiben_block(const nsf_hal_t *h, uint32_t a, const uint8_t *d, size_t n)
{
    nsf_ergebnis_t e = befehl(h, 0x31);
    if (e != NSF_OK) return e;
    if ((e = adresse(h, a)) != NSF_OK) return e;
    uint8_t p[1 + NSF_BLOCK + 1];
    p[0] = (uint8_t)(n - 1);
    memcpy(p + 1, d, n);
    uint8_t x = p[0];
    for (size_t i = 0; i < n; i++) x ^= d[i];
    p[1 + n] = x;
    senden(h, p, n + 2);
    return ack(h, T_ANTWORT_MS);
}

// ------------------------------------------------------------------ Ende: BOOT0 low, Reset, zurück auf 8N1
static void ende(nsf_t *f, const nsf_hal_t *h, bool mit_reset)
{
    h->boot0(h->ctx, false);
    if (mit_reset) {
        h->nrst(h->ctx, true);
        h->warten(h->ctx, RESET_MS);
        h->nrst(h->ctx, false);
    }
    h->uart_modus(h->ctx, false);
    h->leeren(h->ctx);
    if (mit_reset) {
        // Die Anwendung schreibt beim ersten Start die Option-Bytes: 2 s kein NRST, kein neuer Versuch
        f->sperre_bis = h->zeit_ms(h->ctx) + NSF_NACHLAUF_MS;
    }
}

static nsf_ergebnis_t sync(const nsf_hal_t *h)
{
    for (int i = 0; i < SYNC_VERSUCHE; i++) {
        uint8_t b = 0x7F;
        h->leeren(h->ctx);
        senden(h, &b, 1);
        uint8_t a;
        if (h->lesen(h->ctx, &a, 1, T_SYNC_MS) == 1) {
            // ACK = synchronisiert. NACK auf 0x7F heißt „schon synchronisiert“ (AN3155 §1): auch gut.
            if (a == ACK || a == NACK) return NSF_OK;
            return NSF_PROTOKOLL;
        }
    }
    return NSF_KEIN_SYNC;
}

nsf_ergebnis_t nsf_flashen(nsf_t *f, const nsf_hal_t *h, nsf_start_t start, const uint8_t *abbild, size_t n)
{
    f->pid = 0;
    f->bl_id = 0;
    if (!abbild || n == 0) {
        meldung(f, h, -1, nsf_ergebnis_text(NSF_KEIN_ABBILD));
        return NSF_KEIN_ABBILD;
    }
    if (n > NSF_FLASH_MAX) {
        meldung(f, h, -1, nsf_ergebnis_text(NSF_ABBILD_GROSS));
        return NSF_ABBILD_GROSS;
    }
    if (h->zeit_ms(h->ctx) < f->sperre_bis) {
        meldung(f, h, -1, nsf_ergebnis_text(NSF_GESPERRT));
        return NSF_GESPERRT;
    }

    nsf_ergebnis_t e;
    bool reset_am_ende = true;
    h->uart_modus(h->ctx, true);
    meldung(f, h, 0, "Bootloader starten");
    switch (start) {
    case NSF_START_RESET:
        h->boot0(h->ctx, true);
        h->warten(h->ctx, 5);
        h->nrst(h->ctx, true);
        h->warten(h->ctx, RESET_MS);
        h->nrst(h->ctx, false);
        h->warten(h->ctx, START_MS);
        break;
    case NSF_START_OHNE_RESET:
        h->boot0(h->ctx, true);
        reset_am_ende = false;   // nur solange der Sync ausbleibt: ein NRST würde den leeren Chip „leer starten“ lassen (V11.3)
        break;
    case NSF_START_BEFEHL:
        h->boot0(h->ctx, false);
        h->warten(h->ctx, BEFEHL_PAUSE_MS);
        break;
    }

    if ((e = sync(h)) != NSF_OK) {
        const char *t = nsf_ergebnis_text(e);
        if (e == NSF_KEIN_SYNC)
            t = start == NSF_START_RESET ? "Bootloader antwortet nicht: nach SWD-Zugriff erst Netz aus/ein"
                : start == NSF_START_OHNE_RESET ? "Bootloader antwortet nicht: Netz aus/ein und erneut versuchen"
                                                : "Bootloader antwortet nicht nach BEFEHL BOOTLOADER";
        meldung(f, h, -1, t);
        ende(f, h, reset_am_ende);
        return e;
    }

    uint8_t puf[NSF_BLOCK + 8];
    // Get: nötige Befehle vorhanden?
    meldung(f, h, 2, "Bootloader abfragen");
    if ((e = befehl(h, 0x00)) != NSF_OK) goto fehler;
    if (h->lesen(h->ctx, puf, 1, T_ANTWORT_MS) != 1) { e = NSF_ZEIT; goto fehler; }
    {
        const size_t zahl = (size_t)puf[0] + 1;   // Version + Befehle
        if (zahl > sizeof puf || h->lesen(h->ctx, puf, zahl, T_ANTWORT_MS) != zahl) { e = NSF_ZEIT; goto fehler; }
        bool hat11 = false, hat31 = false, hat44 = false;
        for (size_t i = 1; i < zahl; i++) {
            hat11 |= puf[i] == 0x11;
            hat31 |= puf[i] == 0x31;
            hat44 |= puf[i] == 0x44;
        }
        if ((e = ack(h, T_ANTWORT_MS)) != NSF_OK) goto fehler;
        if (!hat11 || !hat31 || !hat44) { e = NSF_BEFEHL_FEHLT; goto fehler; }
    }
    // Get ID: PID 0x0460
    if ((e = befehl(h, 0x02)) != NSF_OK) goto fehler;
    if (h->lesen(h->ctx, puf, 3, T_ANTWORT_MS) != 3) { e = NSF_ZEIT; goto fehler; }
    if (puf[0] != 1) { e = NSF_PROTOKOLL; goto fehler; }
    f->pid = (uint16_t)(puf[1] << 8 | puf[2]);
    if ((e = ack(h, T_ANTWORT_MS)) != NSF_OK) goto fehler;
    if (f->pid != NSF_PID_G071) { e = NSF_ID_FALSCH; goto fehler; }
    // Bootloader-ID
    if ((e = lesen_speicher(h, NSF_BL_ID_ADRESSE, puf, 1)) != NSF_OK) goto fehler;
    f->bl_id = puf[0];
    if (f->bl_id != NSF_BL_ID_V114) { e = NSF_BL_ID_FALSCH; goto fehler; }

    {
        const size_t seiten = (n + NSF_SEITE - 1) / NSF_SEITE;
        const size_t gesamt = (n + 3) & ~(size_t)3;   // auf 4 Byte aufgefüllt (0xFF)
        // Löschen, eine Seite je Befehl
        for (size_t s = 0; s < seiten; s++) {
            char t[40];
            snprintf(t, sizeof t, "Löschen %u/%u", (unsigned)(s + 1), (unsigned)seiten);
            meldung(f, h, (int)(5 + 15 * s / seiten), t);
            if ((e = loeschen_seite(h, (uint16_t)s)) != NSF_OK) goto fehler;
        }
        // Schreiben
        for (size_t o = 0; o < gesamt; o += NSF_BLOCK) {
            size_t l = gesamt - o < NSF_BLOCK ? gesamt - o : NSF_BLOCK;
            uint8_t blk[NSF_BLOCK];
            for (size_t i = 0; i < l; i++) blk[i] = o + i < n ? abbild[o + i] : 0xFF;
            char t[40];
            snprintf(t, sizeof t, "Schreiben %u/%u KB", (unsigned)(o / 1024), (unsigned)((gesamt + 1023) / 1024));
            meldung(f, h, (int)(20 + 50 * o / gesamt), t);
            if ((e = schreiben_block(h, NSF_FLASH_BASIS + (uint32_t)o, blk, l)) != NSF_OK) goto fehler;
        }
        // Prüfen
        for (size_t o = 0; o < gesamt; o += NSF_BLOCK) {
            size_t l = gesamt - o < NSF_BLOCK ? gesamt - o : NSF_BLOCK;
            uint8_t rd[NSF_BLOCK];
            char t[40];
            snprintf(t, sizeof t, "Prüfen %u/%u KB", (unsigned)(o / 1024), (unsigned)((gesamt + 1023) / 1024));
            meldung(f, h, (int)(70 + 28 * o / gesamt), t);
            if ((e = lesen_speicher(h, NSF_FLASH_BASIS + (uint32_t)o, rd, l)) != NSF_OK) goto fehler;
            for (size_t i = 0; i < l; i++) {
                const uint8_t soll = o + i < n ? abbild[o + i] : 0xFF;
                if (rd[i] != soll) {
                    e = NSF_PRUEFFEHLER;
                    goto fehler;
                }
            }
        }
    }
    meldung(f, h, 99, "Neu starten (BOOT0 aus, Reset)");
    ende(f, h, true);
    meldung(f, h, 100, nsf_ergebnis_text(NSF_OK));
    return NSF_OK;

fehler:
    // Nach gelungenem Sync gilt immer: BOOT0 tief und Reset. Nur ein ausbleibender Sync beim leeren Chip bleibt ohne NRST.
    meldung(f, h, -1, nsf_ergebnis_text(e));
    ende(f, h, true);
    return e;
}

bool nsf_abbild_kennung(const uint8_t *d, size_t n, uint32_t *crc)
{
    if (!d || n < 8) return false;
    const uint32_t k = (uint32_t)d[n - 4] | (uint32_t)d[n - 3] << 8 | (uint32_t)d[n - 2] << 16 | (uint32_t)d[n - 1] << 24;
    if (rr_crc32(0, d, n - 4) != k) return false;
    *crc = k;
    return true;
}

// ------------------------------------------------------------------ Automatik
nsf_auto_t nsf_auto_pruefen(bool abbild_da, uint32_t abbild_crc, bool hallo_da, const rr_hallo_antwort_t *hallo, bool status_da,
                            const rr_status_t *status, int versuche)
{
    if (!abbild_da) return NSF_AUTO_KEIN_ABBILD;
    if (versuche >= NSF_AUTO_VERSUCHE) return NSF_AUTO_VERSUCHE_VERBRAUCHT;
    if (!hallo_da || !status_da) return NSF_AUTO_KEIN_STATUS;
    if (hallo->bild_crc == abbild_crc) return NSF_AUTO_GLEICH;
    if (status->zustand != RR_Z_STANDBY) return NSF_AUTO_NICHT_STANDBY;
    const int16_t grenze = NSF_AUTO_KALT_C * 100;
    if (status->t_kaffee == RR_T_UNGUELTIG || status->t_dampf == RR_T_UNGUELTIG || status->t_kaffee >= grenze ||
        status->t_dampf >= grenze)
        return NSF_AUTO_NICHT_KALT;
    return NSF_AUTO_JA;
}

const char *nsf_auto_text(nsf_auto_t a)
{
    switch (a) {
    case NSF_AUTO_JA: return "Update nötig und erlaubt";
    case NSF_AUTO_KEIN_ABBILD: return "kein STM32-Abbild eingebettet";
    case NSF_AUTO_GLEICH: return "Abbild gleich";
    case NSF_AUTO_KEIN_STATUS: return "Regelrechner noch nicht gemeldet";
    case NSF_AUTO_NICHT_STANDBY: return "Abbild weicht ab, aber nicht im Standby";
    case NSF_AUTO_NICHT_KALT: return "Abbild weicht ab, aber ein Kessel ist nicht unter 60 °C";
    case NSF_AUTO_VERSUCHE_VERBRAUCHT: return "automatischer Versuch schon gemacht";
    default: return "?";
    }
}
