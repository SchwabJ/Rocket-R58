// Brückenplatine Rev. A, Quelle: hardware/brueckenplatine/pins.md (Stand 09.12.2026, Layout zweite Fassung).
// Modul ESP32-S3-WROOM-1-N8R2: 8 MB Quad-Flash, 2 MB Quad-PSRAM (sdkconfig.defaults).
// Konsole und Flashen über USB-C (USB-Serial-JTAG, GPIO19/20). UART0 ist nicht herausgeführt.
// Ändert sich ein Pin, steht das in pins.md unter „Änderungen“: hier nachziehen.
#pragma once

#define N_BOARD_NAME "Brückenplatine Rev. A"
#define N_BOARD_BETRIEB N_BETRIEB_BRUECKE

// UART1 zur Maschine: GPIO21 → U6 74LVC1G07 (Open Drain, 5,1 kΩ nach 5 V der Maschine) → Pad J1 „RX“ (RX0 der Maschine, weiß);
// Pad J1 „TX“ (TX0 der Maschine, grün) → U7 74LVC1G17 → GPIO47. Ruhe = high, nicht invertiert.
#define N_PIN_MASCHINE_TX 21
#define N_PIN_MASCHINE_RX 47
// UART2 zum DWIN: GPIO48 → U8 74LVC1G07 (Open Drain) → Pad J2 „RX“; Pad J2 „TX“ → U9 74LVC1G17 → GPIO38.
#define N_PIN_DISPLAY_TX 48
#define N_PIN_DISPLAY_RX 38
// 1 = Strom von der Maschine, 0 = nicht aus der Maschine versorgt (Maschine aus oder U2 ausgelöst, pins.md Punkt 3).
// TPS2116 ST (Open Drain) mit externem 10 kΩ nach 3,3 V.
#define N_PIN_VERSORGUNG 8
// Einfarbige LED D1 über 1 kΩ, aktiv high (~1 mA).
#define N_PIN_LED 5
#define N_LED_ART N_LED_EINFACH
// Taste: BOOT (GPIO0, extern 10 kΩ nach 3,3 V). Auf der Platine nur Lötbrücke JP1 nach GND:
// im Betrieb kurz mit der Pinzette brücken (nicht beim Einschalten, sonst Download-Modus).
#define N_PIN_TASTE 0
