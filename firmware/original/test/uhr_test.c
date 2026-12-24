// Host-Test für kern/or_uhr.c allein: Der Kernteil spricht über or_uhr_auftrag und or_uhr_fertig() mit einem Modell des M41T56 auf
// Byteebene. Den Bus selbst (Pegel, Takt, klemmende Leitungen) prüft t_uhr in test/hal/pruefen.py in der echten Hauptschleife.
#include <stdio.h>
#include <string.h>

#include "or_intern.h"

// Was sonst or_anzeige.c stellt
uint8_t or_uhr[6], or_uhr_ok;
const uint8_t or_uhr_max[6] = {31, 12, 99, 23, 59, 59};
static uint8_t monatstage(uint8_t m, uint8_t j)
{
    if (m == 2) return (j & 3) ? 28 : 29;
    return (m == 4 || m == 6 || m == 9 || m == 11) ? 30 : 31;
}

static int fehler, zahl;
#define PRUEF(b) (zahl++, (b) ? 0 : (fehler++, printf("  ROT %s:%d %s\n", __func__, __LINE__, #b)))

// ------------------------------------------------------------------ M41T56 (Datenblatt Doc ID 6104 Rev. 9, Tab. 3)
static uint8_t reg[64], da, quarz;
static int bytes, schreibt, strom_weg_nach;          // strom_weg_nach: so viele Datenbytes nimmt die Uhr noch an, -1 = alle
static int ms;                                       // im laufenden Sekundenraster der Uhr

static uint8_t bcd(int n) { return (uint8_t)(n / 10 * 16 + n % 10); }
static int zahl_aus(uint8_t b) { return (b >> 4) * 10 + (b & 15); }
static void uhr_ist(int j, int mo, int t, int h, int mi, int s)
{
    reg[0] = bcd(s), reg[1] = bcd(mi), reg[2] = bcd(h), reg[4] = bcd(t), reg[5] = bcd(mo), reg[6] = bcd(j);
}
static void baustein_sekunde(void)
{
    static const uint8_t r[6] = {0, 1, 2, 4, 5, 6}, m[6] = {0x7F, 0x7F, 0x3F, 0x3F, 0x1F, 0xFF};
    if ((reg[0] & 0x80) || !quarz) return;
    int grenze[6] = {59, 59, 23, monatstage((uint8_t)zahl_aus(reg[5] & 0x1F), (uint8_t)zahl_aus(reg[6])), 12, 99};
    for (int i = 0; i < 6; i++) {
        int w = zahl_aus(reg[r[i]] & m[i]) + 1;
        if (w <= grenze[i]) {
            reg[r[i]] = (uint8_t)((reg[r[i]] & ~m[i]) | bcd(w));
            return;
        }
        reg[r[i]] = (uint8_t)((reg[r[i]] & ~m[i]) | (i == 3 || i == 4));
    }
}

static void hal_takt(void)                           // wie hal_uhr_takt(): höchstens ein Byte
{
    uint8_t a = or_uhr_auftrag, ok = da;
    if (!a) return;
    PRUEF(a == OR_U_LESEN || a == OR_U_SCHREIBEN);
    PRUEF(or_uhr_reg != 3 && or_uhr_reg < 7);        // Wochentag, Kalibrierung und NVRAM gehören uns nicht
    bytes++;
    if (ok && ++or_uhr_schritt < (a == OR_U_LESEN ? 4 : 3)) return;
    if (ok && a == OR_U_LESEN) or_uhr_byte = reg[or_uhr_reg];
    else if (ok) {
        if (strom_weg_nach == 0) da = ok = 0;
        else {
            if (strom_weg_nach > 0) strom_weg_nach--;
            reg[or_uhr_reg] = or_uhr_byte;
            schreibt++;
        }
    }
    or_uhr_fertig(ok);
}

// ------------------------------------------------------------------ Kern im 10-ms-Takt
static int kern_ms;
static void kern_sekunde(void)                       // wie sekunde() in or_anzeige.c
{
    if (or_uhr_ok && ++or_uhr[5] > 59) {
        or_uhr[5] = 0;
        if (++or_uhr[4] > 59) {
            or_uhr[4] = 0;
            if (++or_uhr[3] > 23) {
                or_uhr[3] = 0;
                or_uhr[0]++;
            }
        }
    }
    or_uhr_sekunde();
}
static void takt(void)
{
    if ((kern_ms += 10) >= 1000) {
        kern_ms = 0;
        kern_sekunde();
    }
    hal_takt();
    if ((ms += 10) >= 1000) {
        ms = 0;
        baustein_sekunde();
    }
}
static void sekunden(double s)
{
    for (int n = (int)(s * 100); n > 0; n--) takt();
}
static void netz_ein(int versatz)
{
    static const uint8_t leer[6] = {1, 1, 26, 0, 0, 0};
    memcpy(or_uhr, leer, 6);
    or_uhr_ok = 0;
    da = 1;
    strom_weg_nach = -1;
    bytes = schreibt = 0;
    kern_ms = 0;
    ms = versatz;
    or_uhr_init();
}
static int gleich(void)                              // Anzeige gegen Baustein, höchstens 1 s auseinander
{
    long a = or_uhr[2] * 372L + or_uhr[1] * 31L + or_uhr[0], b = zahl_aus(reg[6]) * 372L + zahl_aus(reg[5] & 0x1F) * 31L + zahl_aus(reg[4] & 0x3F);
    a = a * 86400 + or_uhr[3] * 3600L + or_uhr[4] * 60 + or_uhr[5];
    b = b * 86400 + zahl_aus(reg[2] & 0x3F) * 3600L + zahl_aus(reg[1] & 0x7F) * 60 + zahl_aus(reg[0] & 0x7F);
    return a - b <= 1 && b - a <= 1;
}
static void neu(void)
{
    memset(reg, 0, sizeof reg);
    reg[3] = 5, reg[7] = 0x8B, reg[8] = 0x5A;
    quarz = 1;
}

// ------------------------------------------------------------------ Fälle
static void u_laeuft(void)
{
    neu();
    uhr_ist(26, 12, 22, 23, 45, 10);
    netz_ein(300);
    PRUEF(!or_uhr_ok);
    sekunden(3);
    PRUEF(or_uhr_ok && gleich());
    PRUEF(schreibt == 0);                            // Lesen verändert die Uhr nie
}
static void u_rockets_bits(void)                     // CEB, CB und die X-Bits aus Tab. 3 gesetzt
{
    neu();
    uhr_ist(26, 12, 22, 17, 45, 10);
    reg[1] |= 0x80, reg[2] |= 0xC0, reg[4] |= 0xC0, reg[5] |= 0xE0;
    netz_ein(300);
    sekunden(3);
    PRUEF(or_uhr_ok && gleich());
    PRUEF(or_uhr[3] == 17 && or_uhr[0] == 22 && or_uhr[1] == 12);
}
static void u_uebertrag(void)                        // Jahreswechsel zu jedem Zeitpunkt des Lesens
{
    for (int v = 0; v < 1000; v += 10)
        for (int s = 56; s < 60; s++) {
            neu();
            uhr_ist(26, 12, 31, 23, 59, s);
            netz_ein(v);
            for (int i = 0; i < 600 && !or_uhr_ok; i++) takt();
            PRUEF(or_uhr_ok && gleich());
        }
}
static void u_steht(void)
{
    neu();
    uhr_ist(26, 12, 22, 23, 45, 10);
    reg[0] |= 0x80;                                  // Stopp-Bit
    netz_ein(0);
    sekunden(20);
    PRUEF(!or_uhr_ok && schreibt == 0);
    neu();
    uhr_ist(26, 12, 22, 23, 45, 10);
    quarz = 0;                                       // ohne Stopp-Bit, aber der Quarz schwingt nicht
    netz_ein(0);
    sekunden(600);
    PRUEF(!or_uhr_ok && schreibt == 0);
}
static void u_muell(void)
{
    static const uint8_t m[][2] = {{0, 0x5A}, {0, 0x60}, {1, 0x60}, {1, 0x0A}, {2, 0x24}, {2, 0x1F}, {4, 0x00}, {4, 0x32},
                                   {5, 0x00}, {5, 0x13}, {6, 0x25}, {6, 0xA0}, {6, 0xFF}};
    for (unsigned i = 0; i < sizeof m / sizeof *m; i++) {
        neu();
        uhr_ist(26, 12, 22, 23, 45, 10);
        reg[m[i][0]] = m[i][1];
        netz_ein(-500);                              // gelesen wird, bevor die Uhr das erste Mal weiterzählt
        sekunden(4);
        PRUEF(!or_uhr_ok);
        PRUEF(or_uhr[0] == 1 && or_uhr[1] == 1 && or_uhr[2] == 26);   // die Einstellseite beginnt weiter beim 01.01.26
        uhr_ist(26, 12, 22, 23, 45, 10);             // Müll zählt sich mit der Zeit gültig: Nach dem ersten Müll wird nicht mehr gelesen
        sekunden(1000);
        PRUEF(!or_uhr_ok);
    }
    for (int w = 0; w < 256; w += 255) {
        neu();
        memset(reg, w, sizeof reg);                  // leere Batterie: Inhalt nach dem Einschalten beliebig (Kap. 3.3)
        netz_ein(-500);
        sekunden(5);
        PRUEF(!or_uhr_ok);
    }
}
static void u_fehlt(void)
{
    neu();
    uhr_ist(26, 12, 22, 23, 45, 10);
    netz_ein(0);
    da = 0;
    sekunden(10);
    PRUEF(!or_uhr_ok && bytes <= 10);                // ein Versuch je Sekunde
    da = 1;                                          // antwortet doch noch
    sekunden(3);
    PRUEF(or_uhr_ok && gleich());
    netz_ein(0);
    da = 0;
    or_uhr_ok = 1;                                   // gestellt ohne Uhrenbaustein: geht weiter
    or_uhr_stellen();
    sekunden(30);
    PRUEF(or_uhr_ok && or_uhr[5] == 30);
}
static void stelle(void)
{
    static const uint8_t z[6] = {5, 3, 27, 8, 59, 58};
    memcpy(or_uhr, z, 6);
    or_uhr_ok = 1;
    or_uhr_stellen();
}
static void u_stellen(void)
{
    for (int v = 0; v < 1000; v += 50) {             // auch mitten in der Sekunde und über den Stundenwechsel
        neu();
        memset(reg, 0xFF, 7);
        netz_ein(v);
        sekunden(5.0 + v / 1000.0);
        stelle();
        sekunden(3);
        PRUEF(gleich() && !(reg[0] & 0x80));
        PRUEF(reg[3] == 0xFF && reg[7] == 0x8B && reg[8] == 0x5A);
        PRUEF(schreibt == 7);
    }
}
static void u_stellen_beim_lesen(void)               // die Zeit vom ESP gewinnt gegen eine halb gelesene
{
    for (int v = 1000; v < 3000; v += 10) {
        neu();
        uhr_ist(26, 12, 22, 23, 45, 10);
        netz_ein(300);
        sekunden(v / 1000.0);
        stelle();
        sekunden(4);
        PRUEF(or_uhr[2] == 27 && or_uhr[3] == 9 && gleich());
    }
}
static void u_stromausfall(void)                     // nach jedem einzelnen Schreibschritt
{
    for (int n = 0; n < 8; n++) {
        neu();
        uhr_ist(26, 12, 22, 23, 45, 10);
        netz_ein(0);
        sekunden(3);
        PRUEF(or_uhr_ok);
        stelle();
        strom_weg_nach = n;
        for (int i = 0; i < 200 && da; i++) takt();
        netz_ein(0);
        sekunden(4);
        PRUEF(or_uhr_ok == (n == 0 || n == 7));      // ganz alt oder ganz neu, dazwischen keine Uhrzeit
        if (n == 0) PRUEF(or_uhr[2] == 26 && gleich());
        if (n == 7) PRUEF(or_uhr[2] == 27 && gleich());
    }
}
static void u_nachstellen(void)                      // der Takt des Chips läuft weg, die Uhr holt die Anzeige zurück
{
    neu();
    uhr_ist(26, 12, 22, 12, 0, 0);
    netz_ein(300);
    sekunden(3);
    PRUEF(or_uhr_ok);
    or_uhr[4] = 7;
    sekunden(262);
    PRUEF(gleich());
    or_uhr[4] = 30;
    quarz = 0;                                       // bleibt sie stehen, zählt der Kern allein weiter
    sekunden(600);
    PRUEF(or_uhr_ok && or_uhr[4] == 40);
}

int main(void)
{
    u_laeuft();
    u_rockets_bits();
    u_uebertrag();
    u_steht();
    u_muell();
    u_fehlt();
    u_stellen();
    u_stellen_beim_lesen();
    u_stromausfall();
    u_nachstellen();
    printf("Uhr: %d Prüfungen, %d rot\n", zahl, fehler);
    return fehler != 0;
}
