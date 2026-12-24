// Waveshare ESP32-S3-Zero, Variante N8R8 (Octal-PSRAM), als Mithörer an der
// TFT-Leitung des Original-Displays (Stufe 1a). Octal-PSRAM: mit sdkconfig.defaults.oktal bauen.
// Beide Eingänge brauchen je einen Spannungsteiler (5 V → 3,3 V, z. B. 10 kΩ/20 kΩ).
#pragma once

#define N_BOARD_NAME "Waveshare ESP32-S3-Zero"
#define N_BOARD_BETRIEB N_BETRIEB_MITHOEREN
#define N_PIN_MASCHINE_RX 1    // Maschine → Display (TFT Pin 2, grün)
#define N_PIN_MASCHINE_TX -1
#define N_PIN_DISPLAY_RX 2     // Display → Maschine (TFT Pin 3, weiß)
#define N_PIN_DISPLAY_TX -1
#define N_PIN_VERSORGUNG -1
#define N_PIN_LED 21           // WS2812
#define N_LED_ART N_LED_WS2812
#define N_PIN_TASTE 0          // BOOT
