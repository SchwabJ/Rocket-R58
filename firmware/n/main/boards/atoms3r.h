// M5Stack AtomS3R (ESP32-S3-PICO-1-N8R8, Octal-PSRAM) als Mithörer an der TFT-Leitung (Stufe 1a).
// Mit sdkconfig.defaults.oktal bauen. Beide Eingänge brauchen je einen Spannungsteiler (5 V → 3,3 V).
#pragma once

#define N_BOARD_NAME "M5Stack AtomS3R"
#define N_BOARD_BETRIEB N_BETRIEB_MITHOEREN
#define N_PIN_MASCHINE_RX 5    // Grove G5: Maschine → Display (TFT Pin 2, grün)
#define N_PIN_MASCHINE_TX -1
#define N_PIN_DISPLAY_RX 6     // Grove G6: Display → Maschine (TFT Pin 3, weiß)
#define N_PIN_DISPLAY_TX -1
#define N_PIN_VERSORGUNG -1
#define N_PIN_LED -1           // die LED hängt am LP5562 (I2C), kein einfacher GPIO
#define N_LED_ART N_LED_KEINE
#define N_PIN_TASTE 41         // Bildschirmtaste
