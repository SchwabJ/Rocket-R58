#include "st_hal.h"
#include "st_reg.h"

// Bustakt 16 MHz: Werksabgleich 31,25 kHz mal 512 [Datenblatt Rev. 4 S. 22, RM S. 196], Teiler 1
#define SBR 104u                   // 16 MHz / (16 * 104) = 9615 Baud, 0,16 % daneben [RM S. 388]
#define I2C_TEILER 0x1Du           // 16 MHz / 160 = 100 kHz [RM S. 455 f.]
#define MTIM_256 0x08u             // 16 MHz / 256 = 62,5 kHz
#define MTIM_ENDE 249u             // 250 Schritte = 4 ms
#define JE_ZEHNTEL 25u
#define RING 32u                   // 33 ms bei 9600 Baud, die Hauptschleife braucht höchstens so lange, wie st_atem() überbrückt

static uint8_t ring[RING], ring_s, ring_l;
static uint8_t takte, zehntel;

void st_atem(void)
{
    const uint8_t s = SCI1_S1;
    if (s & 0x2Fu) {
        const uint8_t d = SCI1_D;  // S1 lesen, dann D lesen: löscht alle Marken [RM S. 391 f.]
        const uint8_t n = (ring_s + 1u) & (RING - 1u);
        if ((s & 0x27u) == 0x20u && n != ring_l) {  // kein Rahmen-, Rausch- oder Paritätsfehler
            ring[ring_s] = d;
            ring_s = n;
        }
    }
    if (MTIM0_SC & 0x80u) {
        MTIM0_SC = 0;              // TOF gelesen, jetzt löschen; der Zähler läuft weiter
        if (++takte == JE_ZEHNTEL) {
            takte = 0;
            if (zehntel < 255u) zehntel++;
        }
    }
}

bool st_zeichen(uint8_t *b)
{
    if (ring_l == ring_s) return false;
    *b = ring[ring_l];
    ring_l = (ring_l + 1u) & (RING - 1u);
    return true;
}

bool st_zehntel(void)
{
    if (!zehntel) return false;
    zehntel--;
    return true;
}

void st_leerlauf(void)
{
    const uint8_t t = takte;
    do st_atem(); while (ring_l == ring_s && takte == t);
}

// ------------------------------------------------------------------ I²C, Pins 23 (SCL) und 24 (SDA)
static bool warte(void)
{
    // Ein Byte dauert 90 us, ein Durchlauf über 3 us: aufgegeben wird nach etwa 1 ms
    for (uint8_t n = 250; n; n--) {
        const uint8_t s = IIC_S;
        if (s & 0x02u) {
            IIC_S = 0x12u;         // IICIF und ARBL löschen: jeweils 1 schreiben
            return !(s & 0x11u);   // Bus verloren oder keine Bestätigung
        }
        st_atem();
    }
    return false;
}

bool st_i2c_anfang(uint8_t adresse)
{
    uint8_t n = 100;
    while (IIC_S & 0x20u) {        // STOP von vorhin noch unterwegs
        if (!--n) return false;
        st_atem();
    }
    IIC_S = 0x12u;
    IIC_C1 = 0xB0u;                // START
    IIC_D = (uint8_t)(adresse << 1);
    return warte();
}

bool st_i2c_byte(uint8_t b)
{
    IIC_D = b;
    return warte();
}

void st_i2c_ende(void) { IIC_C1 = 0x80u; }  // STOP

static void halber_takt(void)
{
    for (uint8_t n = 8; n; n--) st_atem();
}

// Hält das OLED SDA fest, weil ein Reset mitten in ein Byte fiel: 9 Takte von Hand, dann STOP. Pins sind Open Drain, high kommt von außen
void st_i2c_befreien(void)
{
    IIC_C1 = 0;
    PORT_PTAD = 0;
    for (uint8_t n = 9; n; n--) {
        PORT_PTAOE = 0x08u;
        halber_takt();
        PORT_PTAOE = 0;
        halber_takt();
    }
    PORT_PTAOE = 0x08u;
    halber_takt();
    PORT_PTAOE = 0x0Cu;
    halber_takt();
    PORT_PTAOE = 0x04u;
    halber_takt();
    PORT_PTAOE = 0;
    halber_takt();
    IIC_S = 0x12u;
    IIC_C1 = 0x80u;
}

// ------------------------------------------------------------------ Start. Takt, Watchdog, Unterspannung und Pinwahl stellte schon der Lader (lader/), das RAM löschte st_start.s
void st_hal_start(void)
{
    PORT_PTCIE = 0x40u;            // Pull-up an RxD1 (PTC6, Pin 28): Ist der Stecker ab, bleibt die Leitung ruhig
    PORT_PTCPE = 0x40u;
    SCI1_BDH = 0;
    SCI1_BDL = SBR;
    SCI1_C1 = 0;
    SCI1_S2 = 0;
    SCI1_C3 = 0;
    SCI1_C2 = 0x04u;               // nur Empfang: Pin 27 bleibt ein Eingang

    IIC_A1 = 0;
    IIC_F = I2C_TEILER;
    IIC_C1 = 0x80u;

    MTIM0_CLK = MTIM_256;
    MTIM0_MOD = MTIM_ENDE;
    MTIM0_SC = 0x20u;              // von 0 an, läuft
}
