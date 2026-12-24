// Trägerplatine Z1 (leer bestückt) mit Seeed XIAO ESP32-S3 auf der RÜCKSEITE, USB-C oben, Bauteile sichtbar.
// Quelle: hardware/traegerplatine_zero/LIESMICH.md, „Seeed XIAO ESP32-S3 statt des Zero“ (Stand 23.12.2026). An Hardware noch nicht aufgebaut und nicht geprüft.
// Auf der Vorderseite lägen 5 V am falschen Stift. Netze und Beschaltung der Z1 sind dieselben wie beim Zero (traeger_zero.h).
// 8 MB Flash, 8 MB Octal-PSRAM, U.FL-Antennenbuchse. Bauen:
//   idf.py -B build_xiao -D SDKCONFIG=sdkconfig.xiao -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.oktal;sdkconfig.defaults.traeger_xiao" set-target esp32s3 build
// Konsole und Flashen über die USB-C-Buchse des XIAO (USB-Serial-JTAG, GPIO19/20).
// Kein CNP (cnp.c bleibt leer), kein Lecksensor, kein ADC am Sensoranschluss.
#pragma once

#define N_BOARD_NAME "Trägerplatine Z1 (Seeed XIAO ESP32-S3)"
#define N_BOARD_BETRIEB N_BETRIEB_BRUECKE
#define N_PLATINE_WAEHLBAR 1

// UART1 zur Maschine: D9 = GPIO8 (Netz TX_M), D10 = GPIO9 (Netz RX_M)
#define N_PIN_MASCHINE_TX 8
#define N_PIN_MASCHINE_RX 9
// UART2 zum DWIN: D3 = GPIO4 (Netz TX_D), D4 = GPIO5 (Netz RX_D)
#define N_PIN_DISPLAY_TX 4
#define N_PIN_DISPLAY_RX 5
// Die N-MOSFET-Stufen der Z1 invertieren beide Richtungen, wie beim Zero
#define N_UART_TX_INVERTIERT 1
#define N_UART_RX_INVERTIERT 1
// „Maschine hat 5 V“: D2 = GPIO3, Teiler 100 kΩ / 200 kΩ aus V5_MASCH (Netz PWR_MASCH).
// GPIO3 ist ein Strapping-Pin (Quelle der JTAG-Signale, ESP32-S3-Datenblatt v2.2, Abschnitt 3.4, Tabelle 3-5): Beim Reset wird
// der Pegel des Teilers eingelesen (Maschine an = 1, aus = 0). Ab Werk ist das wirkungslos, weil EFUSE_STRAP_JTAG_SEL = 0 ist:
// JTAG bleibt am USB-Serial-JTAG. NIE diese eFuse brennen, sonst wählte die Maschine beim Start den JTAG-Weg (aus = JTAG
// an den Pads MTDI/MTCK/MTMS/MTDO statt an USB).
#define N_PIN_VERSORGUNG 3
// Ohne Trägerplatine ist der Pin offen, darum vor jedem Lesen entladen (leitung.c), wie beim Zero
#define N_VERSORGUNG_ENTLADEN 1
// Eine einfarbige LED auf dem XIAO, low = an
#define N_PIN_LED 21
#define N_LED_ART N_LED_EINFACH
#define N_LED_AKTIV_LOW 1
// Taste: BOOT-Taster auf dem XIAO (GPIO0)
#define N_PIN_TASTE 0
// Sensoranschluss J3: D7 = GPIO44 (Netz SENSOR). GPIO44 hat keinen ADC, deshalb kein N_SENSOR_ADC1_KANAL; in Kconfig gibt es
// hier nur „Kein Sensor“ und DS18B20 (JP3 + JP4). Noch keine Auswertung.
#define N_PIN_SENSOR 44
// Lecksensor J4: LECK und LECK_ERR haben am XIAO keine Verbindung, es gelten die Vorgaben -1 aus board.h
