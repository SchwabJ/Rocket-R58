// Trägerplatine Z1 für das Waveshare ESP32-S3-Zero N8R8-M, Quelle: hardware/traegerplatine_zero/pins.md (Stand 10.12.2026).
// ESP32-S3-PICO-1-N8R8: 8 MB Flash, 8 MB Octal-PSRAM → mit sdkconfig.defaults.oktal und sdkconfig.defaults.traeger bauen.
// Konsole und Flashen über die USB-C-Buchse des Zero (USB-Serial-JTAG, GPIO19/20).
// Ändert sich ein Pin, steht das in pins.md unter „Änderungen“: hier nachziehen.
#pragma once

#define N_BOARD_NAME "Trägerplatine Z1 (ESP32-S3-Zero N8R8-M)"
#define N_BOARD_BETRIEB N_BETRIEB_BRUECKE
// Auf der Originalplatine läuft die Originalsoftware oder unsere eigene (firmware/original): N erkennt es (n_platine.h)
#define N_PLATINE_WAEHLBAR 1
// J1 hat zwei mögliche Plätze: am TFT-Stecker CN5 (Display an J2) oder an CN4 (Display direkt an CN5, J2 leer,
// board.h N_AN_CN4). Die Beschaltung ist dieselbe, die Reihenfolge der Adern nicht: Kabelplan in pins.md.

// GPIO 7 und 10 bleiben frei: GPIO 10 ist überall BKGD.
// UART1 zur Maschine: GPIO2 → Gate Q1 AO3400A (N-MOSFET, Open Drain, INVERTIEREND, 5,1 kΩ Pull-down am Gate,
// 2,2 kΩ nach 5 V der Maschine am Drain) → 470 Ω → J1 Pin 4 „RX“ (RX0 der Maschine, weiß; an CN4 RX1);
// J1 Pin 3 „TX“ (grün) → 1 kΩ → Gate Q2 2N7002 (100 kΩ Pull-down) → Drain an GPIO1 mit 10 kΩ nach 3,3 V (INVERTIEREND).
#define N_PIN_MASCHINE_TX 2
#define N_PIN_MASCHINE_RX 1
// UART2 zum DWIN: GPIO12 → Q3 AO3400A → J2 Pin 2 „RX“; J2 Pin 1 „TX“ → Q4 2N7002 → GPIO11 (beide invertierend).
#define N_PIN_DISPLAY_TX 12
#define N_PIN_DISPLAY_RX 11
// TX wird im UART invertiert (uart_set_line_inverse, TXD_INV): GPIO low = FET aus = Leitung in Ruhe (5 V).
// So bleibt die Leitung auch beim 60-µs-Low aller GPIOs nach dem Einschalten in Ruhe (ESP32-S3-Datenblatt, Tab. 2-2).
#define N_UART_TX_INVERTIERT 1
// RX ebenfalls invertiert (RXD_INV): Leitung in Ruhe (5 V) = FET an = GPIO low.
#define N_UART_RX_INVERTIERT 1
// 1 = die Maschine liefert 5 V (Teiler 100 kΩ/200 kΩ aus V5_MASCH, 3,33 V bei 5,0 V), 0 = Maschine aus bzw. nur USB.
// Anders als Rev. A zeigt der Pin die 5 V vor dem Strombegrenzer U2, also auch dann 1, wenn U2 ausgelöst hat.
#define N_PIN_VERSORGUNG 13
// Beim ersten Aufspielen über CNP liegt der Zero ohne Trägerplatine am Tisch, der Pin ist dann offen. Darum vor jedem Lesen
// entladen (leitung.c): Über den Teiler steigt er mit rund 1 µs wieder, offen bleibt er unten. Am Teiler sitzt kein Kondensator.
#define N_VERSORGUNG_ENTLADEN 1
// RGB-LED WS2812 auf dem Zero
#define N_PIN_LED 21
#define N_LED_ART N_LED_WS2812
// Taste: BOOT-Taster auf dem Zero (GPIO0)
#define N_PIN_TASTE 0
// Sensoranschluss J3 (Pin 3 „SIG“) → 22 kΩ → GPIO4 = ADC1 Kanal 3. Welcher Sensor dran ist, wählen Lötbrücken auf der
// Platine (JP1 Druck 0,5–4,5 V über Teiler 22k/33k → 0,30–2,70 V, JP2 NTC mit 10 kΩ nach 3,3 V, JP3+JP4 DS18B20 mit
// 4,7 kΩ) und passend dazu Kconfig „Sensor an J3“. Nur Pin und Einstellung, noch keine Auswertung.
#define N_PIN_SENSOR 4
// Kanalnummer im ADC1: in der IDF ADC_UNIT_1 mit ADC_CHANNEL_3 (Achtung: ADC_UNIT_1 hat in der IDF den Wert 0,
// deshalb hier keine Einheitennummer als Zahl)
#define N_SENSOR_ADC1_KANAL 3
// Lecksensor J4 (Pin 2 „SIG“, Pin 1 GND; zwei blanke Kontakte am Boden der Maschine, Wasser leitet SIG–GND):
// J4 SIG → 10 kΩ (R40) → GPIO5 = ADC1 Kanal 4; 100 kΩ (R41) vom Erregerpin GPIO8 an GPIO5.
// Messen: GPIO8 kurz high (Ausgang), ADC an GPIO5 lesen, GPIO8 wieder low. Sonst bleibt GPIO8 low, damit an den
// Kontakten keine Gleichspannung liegt (Elektrolyse). GPIO5 ist immer nur Eingang.
// Spannung an GPIO5 = 3,3 V · (Rw + 10 kΩ) / (Rw + 110 kΩ): trocken 3,3 V (ADC bei 12 dB voll), Wasser 300 kΩ → 2,47 V,
// 100 kΩ → 1,73 V, 10 kΩ → 0,55 V. Schwelle N_LECK_SCHWELLE_MV: darunter nass (≈ Rw < 550 kΩ). Noch keine Auswertung.
#define N_PIN_LECK 5
#define N_LECK_ADC1_KANAL 4
#define N_PIN_LECK_ERREGER 8
#define N_LECK_SCHWELLE_MV 2800
