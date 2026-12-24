// Zustand des Chips für RR_DIAG und HALLO_ANTWORT (or_hd). Resetursache und Zähler füllt hal_ursache(), den Taktabgleich hal_takt.c, die
// Fehler der Leitungen hal_uart_takt().
#include "or_hal.h"

#define KOPF(typ, n) (*(const __code typ *)(HAL_KOPF + (n)))   // Big Endian wie der Chip

static uint16_t stapel;                              // nächstes Byte, das geprüft wird

void hal_diag_start(void)
{
    uint8_t i;
    or_hd.fsec = HAL_X(NVM_FSEC);
    or_hd.fprot = HAL_X(NVM_FPROT);                  // hal_wacht_takt() hält ihn fest
    or_hd.lader = HAL_F(HAL_LADER_TAFEL + 2);
    or_hd.prog_version = KOPF(uint16_t, HAL_K_VERSION);
    or_hd.prog_crc = KOPF(uint32_t, HAL_K_CRC);
    for (i = 0; i < 8; i++) or_hd.uuid[i] = HAL_X(SYS_UUID1 + i);   // RM S. 141, 150-153: höchstes Byte zuerst
    stapel = HAL_STAPEL_UNTEN;
}

void hal_diag_takt(void)
{
    uint8_t n, z;
    uint16_t us;
    // Stapel: von unten das erste Byte ohne Muster. 16 Byte je Takt, nach höchstens 0,33 s liegt ein neuer Wert vor
    for (n = 16; n; n--) {
        if (HAL_X(stapel) != HAL_STAPELMUSTER) {
            or_hd.stapel_frei = stapel - HAL_STAPEL_UNTEN;
            stapel = HAL_STAPEL_UNTEN;
            break;
        }
        stapel++;
    }
    // Dauer dieses Takts: hal_schlag gleicht dem unteren Byte von hal_ms, der Takt begann kurz nach dem Wechsel auf jetzt_ms.
    // Ein Schritt des Zeitgebers dauert 128 / 18,432 MHz = 6,94 us, mit 7 gerechnet ist es höchstens 8 us zu viel
    do {
        n = hal_schlag;
        z = HAL_D(MTIM0_CNT);
    } while (n != hal_schlag);
    us = (uint8_t)(n - (uint8_t)or_ein.jetzt_ms) * 1000u + (uint16_t)(uint8_t)7 * z;
    if (us > or_hd.takt_max_us) or_hd.takt_max_us = us;   // der Kern setzt ihn nach jeder Abfrage auf 0
}
