// Zwei Leitungen, je 115200 8N1, Empfang und Senden im Interrupt über je 256 Byte Ringpuffer:
// SCI0 = Display an CN5 (hal_anz_*, or_anz_empfang/or_anz_senden), SCI1 = ESP an CN4 (hal_*, or_empfang/or_senden).
// Keine hängt von der anderen ab: eigene Puffer, eigene Prüfung der Register, eigener Neustart des Bausteins, keine Warteschleife.
// Die Registeradressen stehen absichtlich ausgeschrieben im Code (Makros statt Zeiger): Der Disassembler im Test ordnet so jeden Zugriff zu.
#include "or_hal.h"

volatile uint8_t hal_rx[256], hal_tx[256], hal_anz_rx[256], hal_anz_tx[256];
volatile uint8_t hal_rx_s, hal_rx_l, hal_tx_s, hal_tx_l, hal_uart_fehler;
volatile uint8_t hal_anz_rx_s, hal_anz_rx_l, hal_anz_tx_s, hal_anz_tx_l, hal_anz_fehler;
uint8_t hal_uart_gestoert;
static uint8_t esp_alt, anz_alt;                     // Stand der Fehlerzähler beim letzten Takt

// Mit gesperrten Interrupts: Verschwindet TIE genau dann, wenn TDRE den Interrupt schon ausgelöst hat, fände der Verteiler keine Quelle
#define SCI_START(s) \
    __critical { \
        HAL_X(s##_C2) = 0; \
        HAL_X(s##_S2) = 0; \
        HAL_X(s##_BDH) = 0;                          /* erst BDH, dann BDL (RM S. 415) */ \
        HAL_X(s##_BDL) = HAL_SCI_SBR; \
        HAL_X(s##_C1) = 0; \
        HAL_X(s##_C3) = HAL_SCI_C3; \
        HAL_X(s##_C2) = HAL_SCI_C2_EIN; \
    }

// TIE wechselt im Betrieb, alles andere in C2 steht fest: RWU ließe den Empfänger schlafen, TCIE und ILIE lösten unbekannte Interrupts aus
#define SCI_FALSCH(s) \
    (HAL_X(s##_BDL) != HAL_SCI_SBR || HAL_X(s##_BDH) || HAL_X(s##_C1) || HAL_X(s##_C3) != HAL_SCI_C3 || \
     (HAL_X(s##_S2) & HAL_SCI_S2_MASKE) || (HAL_X(s##_C2) & 0x7Fu) != HAL_SCI_C2_EIN)

void hal_anz_start(void) { SCI_START(SCI0) }
void hal_esp_start(void) { SCI_START(SCI1) }

void hal_uart_start(void)
{
    HAL_X(SCG_C3) = HAL_SCG_C3;
#ifndef GEGENPROBE_RX_PULLUP
    // Pull-ups vor dem Empfänger, sonst empfinge er bei abgezogenem Stecker schon hier Störungen. Danach hält hal_ausgang() sie fest
    HAL_X(PORT_PTBIE) = HAL_PTB_EIN;
    HAL_X(PORT_PTCIE) = HAL_PTC_EIN;
    HAL_X(PORT_PTBPE) = HAL_PTB_PULL;
    HAL_X(PORT_PTCPE) = HAL_PTC_PULL;
#endif
    hal_anz_start();
    hal_esp_start();
}

// Der Verteiler zählt mit 8 Bit, in 10 ms kommen höchstens 115 Zeichen. Der Kern zählt seine Prüfsummenfehler in dieselbe Summe.
static uint16_t dazu(uint16_t summe, uint8_t n)
{
    if (n) hal_uart_gestoert = 1;
    summe += n;
    return summe < n ? 0xFFFFu : summe;              // bleibt stehen, statt wieder bei 0 zu beginnen
}

// Ein Byte vom ESP für den Shot-Timer (SCI2, PTD7, CN9 Pin 2). TE von 0 auf 1 schickt erst ein Leerzeichen voraus (RM S. 426), so lange wartet
// das Byte. Ginge der Sender jetzt schon aus, fiele es weg: hal_warte_takt() schaltet ihn ab, sobald es unterwegs ist.
// Verstellte Register treffen nur die Anzeige.
void or_mini_senden(uint8_t b)
{
    HAL_X(SCI2_BDL) = HAL_MINI_SBR;
    HAL_X(SCI2_C2) = HAL_MINI_C2;
    (void)HAL_X(SCI2_S1);                            // TDRE lesen, dann D schreiben (RM S. 420)
    HAL_X(SCI2_D) = b;
#ifdef GEGENPROBE_MINI_FRUEH
    HAL_X(SCI2_C2) = 0;
#endif
}

void hal_uart_takt(void)
{
    uint8_t n = hal_anz_fehler;
    or_hd.fehler_anzeige = dazu(or_hd.fehler_anzeige, n - anz_alt);
    anz_alt = n;
    n = hal_uart_fehler;
    or_hd.fehler_esp = dazu(or_hd.fehler_esp, n - esp_alt);
    esp_alt = n;
#ifndef GEGENPROBE_SCI_REGISTER
    if (HAL_X(SCG_C3) != HAL_SCG_C3) hal_uart_start();   // ohne Takt vergisst der Baustein seine Einstellung (RM S. 224)
    if (SCI_FALSCH(SCI0)) hal_anz_start();
    if (SCI_FALSCH(SCI1)) hal_esp_start();
#endif
    // Je Leitung kommen in 10 ms höchstens 115 Byte. Die Grenze hält den Takt kurz, falls der Ring voll ist.
    for (n = 0; n < 160 && hal_anz_rx_l != hal_anz_rx_s; n++) {
        or_anz_empfang(hal_anz_rx[hal_anz_rx_l]);
        hal_anz_rx_l++;
    }
    for (n = 0; n < 160 && hal_rx_l != hal_rx_s; n++) {
        or_empfang(hal_rx[hal_rx_l]);
        hal_rx_l++;
    }
    // Ist der Ring voll, bleibt der Rest im Kern bis zum nächsten Takt. Ein Sender, der hängt, hält so niemanden auf.
    while ((uint8_t)(hal_anz_tx_s + 1) != hal_anz_tx_l) {
        int16_t z = or_anz_senden();
        if (z < 0) break;
        hal_anz_tx[hal_anz_tx_s] = (uint8_t)z;
        hal_anz_tx_s++;
    }
    while ((uint8_t)(hal_tx_s + 1) != hal_tx_l) {
        int16_t z = or_senden();
        if (z < 0) break;
        hal_tx[hal_tx_s] = (uint8_t)z;
        hal_tx_s++;
    }
    // Jeden Takt, nicht nur nach neuen Bytes: Nach einem Neustart des Bausteins oben läuft der Rest sonst nicht weiter
    if (hal_anz_tx_s != hal_anz_tx_l) HAL_X(SCI0_C2) = HAL_SCI_C2_SENDEN;
    if (hal_tx_s != hal_tx_l) HAL_X(SCI1_C2) = HAL_SCI_C2_SENDEN;
}

uint8_t hal_uart_leer(void)
{
    if (hal_tx_l != hal_tx_s || !(HAL_X(SCI1_S1) & 0x40u)) return 0;             // TC: auch das letzte Byte ist hinaus (RM S. 420)
#ifndef GEGENPROBE_UART_LEER
    if (hal_anz_tx_l != hal_anz_tx_s || !(HAL_X(SCI0_S1) & 0x40u)) return 0;
#endif
    return 1;
}
