// Board-Auswahl (menuconfig → „Rocket R58 – N“ → Board). Genau eine Datei aus boards/ gilt.
// Jede Board-Datei legt fest: Betriebsart, Pins der beiden UARTs, LED, Taste und Versorgungsmeldung.
// -1 heißt „nicht vorhanden“.
#pragma once
#include "sdkconfig.h"

#define N_BETRIEB_MITHOEREN 1   // Stufe 1a am Original-Display: beide Richtungen nur RX
#define N_BETRIEB_BRUECKE 2     // Brückenplatine: Maschine RX/TX (Display-Emulation), DWIN RX/TX
#define N_BETRIEB_ERSATZ 3      // Ersatzplatine: Werte vom STM32 über die Regel-UART (regel.c), DWIN, keine Maschinenleitung

#define N_LED_KEINE 0
#define N_LED_WS2812 1   // eine RGB-LED (WS2812)
#define N_LED_EINFACH 2  // eine einfarbige LED, aktiv high (außer N_LED_AKTIV_LOW)

#if CONFIG_N_BOARD_BRUECKE
#include "boards/brueckenplatine.h"
#elif CONFIG_N_BOARD_ERSATZ
#include "boards/ersatzplatine.h"
#elif CONFIG_N_BOARD_TRAEGER_ZERO
#include "boards/traeger_zero.h"
#elif CONFIG_N_BOARD_TRAEGER_XIAO
#include "boards/traeger_xiao.h"
#elif CONFIG_N_BOARD_WAVESHARE_ZERO
#include "boards/waveshare_zero.h"
#elif CONFIG_N_BOARD_ATOMS3R
#include "boards/atoms3r.h"
#else
#include "boards/eigen.h"
#endif

// Einfarbige LED: 1 = low schaltet sie ein
#ifndef N_LED_AKTIV_LOW
#define N_LED_AKTIV_LOW 0
#endif

// Daten über Neustarts: Flash-Bereich hinter der letzten Partition (daten_flash.c). Vorgabe für 8 MB (partitions.csv).
#ifndef N_DATEN_ADRESSE
#define N_DATEN_ADRESSE 0x726000
#endif
#ifndef N_DATEN_GROESSE
#define N_DATEN_GROESSE 0xDA000
#endif

// Leitungen invertiert (Trägerplatine Z1: N-MOSFET als invertierende Stufe hinter TX und vor RX).
// Boards ohne Angabe senden und empfangen normal.
#ifndef N_UART_TX_INVERTIERT
#define N_UART_TX_INVERTIERT 0
#endif
#ifndef N_UART_RX_INVERTIERT
#define N_UART_RX_INVERTIERT 0
#endif

// An der Leitung zur Maschine kann die Originalsoftware ODER unsere eigene Software sprechen (n_platine.h). Nur die
// Trägerplatine: Brückenplatine, Ersatzplatine und die Mithör-Boards bleiben bei ihrer festen Quelle.
#ifndef N_PLATINE_WAEHLBAR
#define N_PLATINE_WAEHLBAR 0
#endif
#if N_PLATINE_WAEHLBAR && N_BOARD_BETRIEB != N_BETRIEB_BRUECKE
#error "N_PLATINE_WAEHLBAR gibt es nur in der Betriebsart Brücke"
#endif
#define N_S3_VERSION 0x0100   // im HALLO an den Regelrechner (Version der S3-Firmware, nur zur Anzeige dort)

// Sensoranschluss (nur Trägerplatine Z1): Pin und ADC-Kanal aus der Board-Datei, Sensorart aus Kconfig.
// -1 = kein Sensoranschluss. Ausgewertet wird noch nichts.
#ifndef N_PIN_SENSOR
#define N_PIN_SENSOR -1
#endif
#ifndef N_SENSOR_ADC1_KANAL
#define N_SENSOR_ADC1_KANAL -1   // Kanal im ADC1 (ADC_UNIT_1), -1 = kein ADC-Eingang
#endif
// Lecksensor (nur Trägerplatine Z1, J4): ADC-Pin, ADC1-Kanal und Erregerpin aus der Board-Datei, -1 = keiner.
#ifndef N_PIN_LECK
#define N_PIN_LECK -1
#endif
#ifndef N_LECK_ADC1_KANAL
#define N_LECK_ADC1_KANAL -1
#endif
#ifndef N_PIN_LECK_ERREGER
#define N_PIN_LECK_ERREGER -1
#endif
#ifndef N_LECK_SCHWELLE_MV
#define N_LECK_SCHWELLE_MV 2800   // darunter nass
#endif
#if N_PIN_LECK >= 0 && (N_PIN_LECK == N_PIN_SENSOR || N_PIN_LECK == N_PIN_LECK_ERREGER || N_PIN_LECK_ERREGER == N_PIN_SENSOR)
#error "Lecksensor: ADC-Pin, Erregerpin und Sensor-Pin muessen verschieden sein"
#endif
#define N_SENSOR_KEINER 0
#define N_SENSOR_DRUCK 1   // 0,5–4,5 V ratiometrisch an 5 V, Teiler 22k/33k (JP1)
#define N_SENSOR_NTC 2     // NTC gegen GND, 10 kΩ nach 3,3 V (JP2)
#define N_SENSOR_1WIRE 3   // DS18B20, 4,7 kΩ nach 3,3 V, 22 kΩ überbrückt (JP3 + JP4)
#if CONFIG_N_SENSOR_DRUCK
#define N_SENSOR_ART N_SENSOR_DRUCK
#elif CONFIG_N_SENSOR_NTC
#define N_SENSOR_ART N_SENSOR_NTC
#elif CONFIG_N_SENSOR_1WIRE
#define N_SENSOR_ART N_SENSOR_1WIRE
#else
#define N_SENSOR_ART N_SENSOR_KEINER
#endif

// Senden an die Maschine nur mit Sendefreigabe (Kconfig, Standard aus). Als Konstante statt #if,
// damit der Sendeweg in jedem Build mitübersetzt und auf Warnungen geprüft wird, aber tot bleibt.
#ifdef CONFIG_N_SENDEFREIGABE_MASCHINE
#define N_SENDEN_MASCHINE 1
#else
#define N_SENDEN_MASCHINE 0
#endif

// Brücke mit Original-Display: Bytes unverändert durchreichen statt eigenem DWIN (Kconfig „Display an der Brücke“)
#ifdef CONFIG_N_BRUECKE_DISPLAY_ORIGINAL
#define N_DISPLAY_ORIGINAL 1
#else
#define N_DISPLAY_ORIGINAL 0
#endif

// Trägerplatine an CN4 der Originalplatine (SCI1), Display direkt an CN5: kein Display am ESP, und an CN4 spricht nur
// unsere eigene Software (firmware/original). Kconfig „Display an der Brücke“ → „Keins“.
#ifdef CONFIG_N_BRUECKE_DISPLAY_KEINS
#define N_AN_CN4 1
#else
#define N_AN_CN4 0
#endif
#if N_AN_CN4 && !N_PLATINE_WAEHLBAR
#error "Betrieb an CN4 braucht die Erkennung der eigenen Software (N_PLATINE_WAEHLBAR)"
#endif
