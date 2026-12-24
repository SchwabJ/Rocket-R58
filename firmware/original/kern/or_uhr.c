// Abgleich mit dem Uhrenbaustein M41T56 (Knopfzelle), damit die Uhr am Display auch nach Netz-Ein ohne ESP stimmt. Fundstellen [U]:
// Datenblatt ST M41T56, Doc ID 6104 Rev. 9. Hier steht, was wann gelesen und geschrieben wird, die Übertragung macht hal_uhr.c.
// Der Baustein hat kein Batteriebit und merkt sich keinen Ausfall, nach leerer Zelle ist sein Inhalt beliebig [U S. 13, 15]. Geglaubt
// wird ihm deshalb erst, wenn zwei Lesungen im Abstand von 1 s in allem übereinstimmen außer der Sekunde: Dann läuft der Quarz, und
// kein Übertrag und keine Störung ist dazwischengekommen.
// Unberührt bleiben Wochentag (Register 3, Rockets Zählweise ist unbekannt), Kalibrierung (7) und NVRAM (8 bis 63).
#include "or_intern.h"

#define STOPPBIT 0x80u            // Register 0, Bit 7: der Quarz steht [U S. 13]
#define AUS 0u                    // Inhalt unglaubwürdig: Ruhe bis zum nächsten Stellen, denn Müll zählt sich mit der Zeit gültig
#define RUHE 1u                   // stimmt, alle 256 s wird nachgelesen: Der Takt des Chips läuft ohne ESP weg
#define SEK 5u                    // Platz der Sekunde in or_uhr. Sie kommt zuerst, dann 0 bis 4, beim Stellen am Ende noch einmal

uint8_t or_uhr_auftrag, or_uhr_schritt, or_uhr_reg, or_uhr_byte;
static uint8_t ziel;              // AUS, RUHE, OR_U_LESEN oder OR_U_SCHREIBEN
static OR_NULL uint8_t feld;
static uint8_t zuerst;            // STOPPBIT beim ersten Feld, danach 0
static uint8_t gleich;            // so viele Felder sind wie in der vorigen Lesung, dazu STOPPBIT, wenn die Sekunde steht
static uint8_t pause;
static uint8_t neu[6];            // letzte Lesung, Reihenfolge wie or_uhr

static const uint8_t reg[6] = {4, 5, 6, 2, 1, 0};                       // Tag, Monat, Jahr, Stunde, Minute, Sekunde [U Tab. 3]
static const uint8_t maske[6] = {0x3F, 0x1F, 0xFF, 0x3F, 0x7F, 0xFF};   // ohne die Bits X, CEB und CB

void or_uhr_init(void)
{
    neu[0] = or_uhr_auftrag = 0;  // kein Tag: Die erste Lesung passt nie
    ziel = OR_U_LESEN;
}

void or_uhr_stellen(void)
{
    or_uhr_auftrag = 0;           // auch mitten in einer Übertragung: Das nächste START beendet sie
    ziel = OR_U_SCHREIBEN;
}

static void beginne(void)
{
    or_uhr_reg = reg[feld];
    or_uhr_byte = or_uhr[feld];
    // Fällt der Strom vor dem letzten Schritt aus, steht die Uhr sichtbar, statt halb gestellt zu laufen
    or_uhr_byte = (uint8_t)(or_uhr_byte + (uint8_t)(or_uhr_byte / 10u) * 6u) | zuerst;
    or_uhr_schritt = 0;
    or_uhr_auftrag = ziel;
}

// Ein Durchgang dauert rund 0,25 s. So ändert sich or_uhr beim Stellen nicht unterwegs
void or_uhr_sekunde(void)
{
    if (ziel == RUHE && !++pause) or_uhr_init();
    gleich = 0;
    feld = SEK;
    zuerst = STOPPBIT;
    if (ziel > RUHE) beginne();   // auch nach einem Fehler auf dem Bus: ein Versuch je Sekunde
}

void or_uhr_fertig(uint8_t ok)
{
    uint8_t b = or_uhr_auftrag;
    or_uhr_auftrag = 0;
    if (!ok) return;
    if (b == OR_U_LESEN) {
        or_uhr_byte &= maske[feld];
        if ((or_uhr_byte & 0x0Fu) > 9) goto muell;
        or_uhr_byte -= (uint8_t)(or_uhr_byte >> 4) * 6u;
        if (or_uhr_byte > or_uhr_max[feld]) goto muell;      // mit Stoppbit ist die Sekunde zu groß
        if (or_uhr_byte == neu[feld]) gleich += zuerst | 1u;
        neu[feld] = or_uhr_byte;
        if (feld == 4) {
            // Vor dem 01.01.2026 gab es diese Software nicht
            if (!neu[0] || !neu[1] || neu[2] < 26) goto muell;
            if (gleich != 5) return;
            do {
                or_uhr_byte = neu[feld];             // in zwei Schritten braucht SDCC dafür keine Zero Page
                or_uhr[feld] = or_uhr_byte;
            } while (feld--);
            or_uhr[SEK] = neu[SEK];
            or_uhr_ok = 1;
            goto stimmt;
        }
    }
    feld++;
    if (zuerst) feld = zuerst = 0;
    if (feld <= SEK) {
        beginne();
        return;
    }
stimmt:
    pause = 0;
    ziel = RUHE;
    return;
muell:
    ziel = AUS;
}
