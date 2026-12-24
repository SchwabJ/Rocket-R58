// Flash-Schutz und EEPROM über den FTMRH-Baustein. Ein Wort je Auftrag: Sektor löschen, programmieren, zurücklesen,
// verteilt auf mehrere 10-ms-Takte. Das Programm läuft dabei aus dem Flash weiter, das ist erlaubt (RM S. 76, Tab. 4-19 S. 93). Kopien, CRC und Füllmarke verwaltet der Kern (or_einst.c).
#include "or_hal.h"

#define CCIF 0x80u
#define FEHLER 0x33u                                 // ACCERR, FPVIOL, MGSTAT
#define EEPROM 0x3100u
#define BEFEHL_PROGRAMMIEREN 0x11
#define BEFEHL_LOESCHEN 0x12

static uint8_t schritt, takte, adr, wort[2];

static uint8_t bereit(void)                          // 1 = Baustein frei. Dauert ein Befehl länger, bleibt es bei 0.
{
    uint16_t n = 1000;
    while (!(HAL_X(NVM_FSTAT) & CCIF))
        if (!--n) return 0;
    return 1;
}

void hal_nvm_start(void)
{
#ifndef GEGENPROBE_NVM
    if (!bereit()) hal_sicher(HAL_G_NVM);
#endif
    HAL_X(NVM_FCLKDIV) = HAL_FCLKDIV;                // gilt für 18,432 MHz, also erst nach hal_takt_start()
    HAL_X(NVM_FPROT) = HAL_FPROT;
#ifndef GEGENPROBE_NVM
    if (HAL_X(NVM_FCLKDIV) != (HAL_FCLKDIV | 0x80u) || (HAL_X(NVM_FPROT) & HAL_FPROT_MASKE) != HAL_FPROT_SOLL)
        hal_sicher(HAL_G_NVM);
#endif
    schritt = 0;
}

uint8_t or_eeprom_lesen(uint8_t a)
{
    if (!bereit()) return 0xFF;                      // wie gelöscht: Die CRC des Kerns stimmt dann nicht
    return HAL_X(EEPROM + a);
}

static void feld(uint8_t nr, uint8_t hi, uint8_t lo)
{
    HAL_X(NVM_FCCOBIX) = nr;
    HAL_X(NVM_FCCOBHI) = hi;
    HAL_X(NVM_FCCOBLO) = lo;
}

static void befehl(uint8_t b)
{
    HAL_X(NVM_FSTAT) = 0x30;                         // alte Fehler löschen, sonst startet nichts (RM S. 111)
    feld(0, b, 0);                                   // Adresse 23..16 = 0
    feld(1, (uint8_t)(EEPROM >> 8), adr);
    if (b == BEFEHL_PROGRAMMIEREN) {
        // Das RM (S. 105) sagt nicht, ob das Byte im oberen oder unteren Teil steht: beide Teile bekommen es
        feld(2, wort[0], wort[0]);
        feld(3, wort[1], wort[1]);
    }
    HAL_X(NVM_FSTAT) = CCIF;                         // starten
}

static uint8_t steht(uint8_t a, uint8_t b) { return HAL_X(EEPROM + adr) == a && HAL_X(EEPROM + 1u + adr) == b; }

static void fertig(uint8_t ok)
{
    schritt = 0;
    or_eeprom_fertig(ok);
}

void hal_eeprom_takt(void)
{
    if (!schritt) {
        if (!(HAL_X(NVM_FSTAT) & CCIF) || !or_eeprom_auftrag()) return;
        adr = or_ee_adr;
        wort[0] = or_ee_daten[0];
        wort[1] = or_ee_daten[1];
        takte = 0;
        if (steht(wort[0], wort[1])) {               // schont die Zellen
            fertig(1);
            return;
        }
        befehl(BEFEHL_LOESCHEN);
        schritt = 1;
        return;
    }
    if (!(HAL_X(NVM_FSTAT) & CCIF)) {
        if (++takte > 20) fertig(0);                 // Löschen dauert rund 5 ms, Programmieren 0,2 ms (DS Tab. 14)
        return;
    }
#ifndef GEGENPROBE_EEPROM_FEHLER
    if (HAL_X(NVM_FSTAT) & FEHLER) {
        fertig(0);
        return;
    }
#endif
    if (schritt == 1) {
        if (!steht(0xFF, 0xFF)) {
            fertig(0);
            return;
        }
        if (wort[0] == 0xFF && wort[1] == 0xFF) {
            fertig(1);
            return;
        }
        befehl(BEFEHL_PROGRAMMIEREN);
        schritt = 2;
        return;
    }
#ifndef GEGENPROBE_EEPROM_RUECKLESEN
    fertig(steht(wort[0], wort[1]));
#else
    fertig(1);
#endif
}
