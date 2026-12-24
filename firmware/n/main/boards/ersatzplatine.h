// Ersatzplatine R58 (Netzrechner ESP32-S3-WROOM-1U-N16R8: 16 MB Flash, 8 MB Octal-PSRAM mit ECC), Quelle:
// hardware/ersatzplatine/pins.md (Tabelle „Belegung Netzrechner“). Mit sdkconfig.defaults.ersatz bauen:
//   idf.py -B build_ersatz -D SDKCONFIG=sdkconfig.ersatz -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.ersatz" set-target esp32s3 build
// Konsole und Flashen über USB-C (USB-Serial-JTAG, GPIO19/20).
//
// Auf dieser Platine gibt es keine Leitung zu einer Maschine: Der Regelrechner (STM32G071) liefert alle Werte über
// die Regel-UART (main/regel.c, Protokoll protokoll/regel_protokoll.md), und N sendet nichts an eine Maschinenleitung.
// Ändert sich ein Pin, steht das in pins.md: hier nachziehen.
#pragma once

#define N_BOARD_NAME "Ersatzplatine R58 (ESP32-S3-WROOM-1U-N16R8)"
#define N_BOARD_BETRIEB N_BETRIEB_ERSATZ

// Regel-UART zum STM32 (PA3 RX / PA2 TX), 115200 8N1, 1 kΩ in Reihe, 10 kΩ Pull-up am Empfänger. Laut pins.md UART0 des S3
// über die GPIO-Matrix (GPIO43/44 bleiben frei für die Ausgabe des ROM-Laders beim Start).
#define N_PIN_REGEL_TX 47
#define N_PIN_REGEL_RX 48
#define N_UART_REGEL 0
// Update des STM32 (AN3155): BOOT0 = GPIO21 über 2,2 kΩ an PA14 (high = Systemspeicher-Bootloader);
// NRST = GPIO38 über N-FET (high = FET an = STM32 im Reset).
#define N_PIN_STM_BOOT0 21
#define N_PIN_STM_NRST 38

// Keine Maschinenleitung: Pins -1 (leitung.c wird in dieser Betriebsart nicht für die Maschine gestartet)
#define N_PIN_MASCHINE_TX -1
#define N_PIN_MASCHINE_RX -1
#define N_PIN_VERSORGUNG -1
// DWIN (UART1 laut pins.md, im Code als UART_NUM_2 in dwin.c): GPIO17 TX, GPIO18 RX, beide über Pegelwandler invertierend
#define N_PIN_DISPLAY_TX 17
#define N_PIN_DISPLAY_RX 18
#define N_UART_TX_INVERTIERT 1
#define N_UART_RX_INVERTIERT 1
// Mini-Display CN9 (UART2 laut pins.md, im Code UART_NUM_1; UART_NUM_2 hat das DWIN): Mitschnitt, Baudrate und Protokoll
// als Regeln mini.* (Kern n_geraete.c, Hardware main/geraete_hw.c). Das Protokoll ist unbekannt, N sendet nichts.
#define N_PIN_MINI_TX 15
#define N_PIN_MINI_RX 16
// Beleuchtung und Summer (main/geraete_hw.c, Logik im Kern n_geraete.c, Regeln licht.* und summer.*): Unterboden X20
// GPIO45 (WS2812, RMT), Summer BZ1 GPIO46 (LEDC, 2700 Hz). Beide sind Strapping-Pins mit Pull-down (low beim Reset).
// Aus im Standby und bei Netzschalter aus (n_kern_ruhe_dunkel), Stromgrenze nach der Temperatur am Netzteil (§27.7).
#define N_PIN_BODEN 45
#define N_PIN_SUMMER 46
// Zustands-LED vorn: WS2812 über 74AHCT1G125
#define N_PIN_LED 41
#define N_LED_ART N_LED_WS2812
// BOOT-Taster (GPIO0): Kopplungscodes zeigen, lang = Boot-Schutz zurücksetzen
#define N_PIN_TASTE 0

// Daten über Neustarts hinter der letzten Partition (partitions_16mb.csv: fctry endet bei 0x826000)
#define N_DATEN_ADRESSE 0x826000
#define N_DATEN_GROESSE 0xDA000
