# Pins der Hauptplatine

Belegung des Chips MC9S08PA32A (LQFP-44) auf der Platine, wie die eigene Software sie benutzt. `make` vergleicht diese Tabelle mit `firmware/original/hal/pins.def`.

| Zeichen | Bedeutung |
|---|---|
| **G** | gemessen, die Software darf den Pin benutzen |
| F | nur verfolgt, bleibt unbenutzt (Ausnahme: die Uhr) |
| ? | frei oder unbekannt, bleibt unbenutzt |

**Lage:** Pin 1 am Punkt. Blick auf die Bestückungsseite, CN3 oben: Pin 1 oben links, 1–11 links abwärts, 12–22 unten nach rechts, 23–33 rechts aufwärts, 34–44 oben nach links.

## Alle 44 Pins

`*` Starkstrompin, `°` echter Open Drain. Funktionen nach dem Datenblatt von NXP.

| Pin | Port | Alternative Funktionen | Funktion auf der Platine | Status |
|---|---|---|---|---|
| 1 | PTD1* | KBI1P1, FTM2CH3, MOSI1 | ULN-Eingang 2 → Ausgang 15 → Relais 3 → Z3 Pol 3 **EV.C** (Füllventil Kessel) | **G** |
| 2 | PTD0* | KBI1P0, FTM2CH2, SPSCK1 | ULN-Eingang 1 → Ausgang 16 → G2RL → Z3 Pol 4 **PUMP** | **G** |
| 3 | PTE7 | TCLK2 | unbenutzt | ? |
| 4 | PTH2 | BUSOUT | unbenutzt | ? |
| 5 | VDD | – | 5 V | **G** |
| 6 | VDDA/VREFH | – | 5 V | **G** |
| 7 | VSSA/VREFL | – | GND (CF4 zwischen 6 und 7) | F |
| 8 | VSS | – | GND | **G** |
| 9 | PTB7 | SCL, EXTAL | über R5/C10 von CN3 Pol 3 (unbelegte Klemme), Reserve-Eingang | F |
| 10 | PTB6 | SDA, XTAL | über R4 (3,3 kΩ) an CN3 Pol 4 **Microswitch Coffee** (Hebel), Chipseite ist R4 oben. Hebel oben = low, unten hält ihn der Pull-up des Chips | **G** |
| 11 | VSS | – | GND | ? |
| 12 | PTB5* | FTM2CH5, SS0 | Kathode TLP3063 (Status-LED an Klemme LAMP), R20 = 470 Ω von 5 V zur Anode: **low = an** | **G** |
| 13 | PTB4* | FTM2CH4, MISO0 | Speisung der Sonden: über R6 und D1 (parallel) und C5 an CN3 Pol 2 **LIV**, dazu an R9 und D3 der zweiten Stufe | **G** |
| 14 | PTC3 | FTM2CH3, ADP11 | unbenutzt | ? |
| 15 | PTC2 | FTM2CH2, ADP10 | unbenutzt | ? |
| 16 | PTD7 | KBI1P7, TXD2 | TX Mini-Display, CN9 Pin 2 über R12 | **G** |
| 17 | PTD6 | KBI1P6, RXD2 | RX Mini-Display, CN9 Pin 3 über R13 | **G** |
| 18 | PTD5 | KBI1P5 | ULN-Eingang 6 → Ausgang 11 → CN7 **SSR STEAM** | **G** |
| 19 | PTC1 | FTM2CH1, ADP9 | CN10 Pin 3 | F |
| 20 | PTC0 | FTM2CH0, ADP8 | CN10 Pin 2 | F |
| 21 | PTB3 | KBI0P7, MOSI0, ADP7 | unbenutzt | ? |
| 22 | PTB2 | KBI0P6, SPSCK0, ADP6 | unbenutzt | ? |
| 23 | PTB1 | KBI0P5, TXD0, ADP5 | TX Display, CN5 Pin 2 über R14 (47 Ω) | **G** |
| 24 | PTB0 | KBI0P4, RXD0, ADP4 | RX Display, CN5 Pin 3 über R15 (47 Ω) | **G** |
| 25 | PTA7 | FTM2FAULT2, ADP3 | CN3 Pol 1 **TAN** (Tanksonde, bei Festwasser Lecksensor) über C8, D4 und R10 (330 kΩ); R11 (2,2 MΩ) gegen Masse | **G** |
| 26 | PTA6 | FTM2FAULT1, ADP2 | CN3 Pol 2 **LIV** (Kesselsonde) über C5, D2 und R7 (330 kΩ); R8 (2,2 MΩ) gegen Masse, C6 | **G** |
| 27 | VSS | – | GND (CF3 zwischen 27 und 28) | F |
| 28 | VDD | – | 5 V (CF3) | F |
| 29 | PTD4 | KBI1P4 | ULN-Eingang 5 → Ausgang 12 → CN8 **SSR COFFEE** | **G** |
| 30 | PTD3 | KBI1P3, SS1 | ULN-Eingang 4 → Ausgang 13 → Relais 2 → Z3 Pol 2 **EV.R** (Netzwasser) | **G** |
| 31 | PTD2 | KBI1P2, MISO1 | ULN-Eingang 3 → Ausgang 14 → Relais 1 → Z3 Pol 1 **EV.TAN** | **G** |
| 32 | PTA3° | KBI0P3, TXD0, SCL | Uhr SCL (Pin 6), Pull-up R18 = 10 kΩ | F |
| 33 | PTA2° | KBI0P2, RXD0, SDA | Uhr SDA (Pin 5), Pull-up R19 = 10 kΩ | F |
| 34 | PTA1 | KBI0P1, FTM0CH1, ACMP1, ADP1 | CN2 **NTC COFFEE** (R3/C3) | **G** |
| 35 | PTA0 | KBI0P0, FTM0CH0, ACMP0, ADP0 | CN1 **NTC STEAM** (R2/C2) | **G** |
| 36 | PTC7 | TxD1 | TX Reserve, CN4 Pin 2 über R16, nachträglich aufgelötet, geplant 47 Ω | **G** |
| 37 | PTC6 | RxD1 | RX Reserve, CN4 Pin 3 über R17, nachträglich aufgelötet, geplant 47 Ω | **G** |
| 38 | PTE2 | MISO0 | unbenutzt | ? |
| 39 | PTE1* | MOSI0 | unbenutzt | ? |
| 40 | PTE0* | SPSCK0, TCLK1 | ULN-Eingang 7 → Ausgang 10, unbenutzt | F |
| 41 | PTC5 | FTM1CH1 | unbenutzt | ? |
| 42 | PTC4 | FTM1CH0, RTCO | unbenutzt | ? |
| 43 | PTA5 | IRQ, TCLK0, RESET | CNP Pin 2; R1 (3,3 kΩ) nach 5 V, C1 nach GND | **G** (R1/C1: F) |
| 44 | PTA4 | ACMPO, BKGD, MS | CNP Pin 4 | **G** |

## Verbindungen

Alle Punkte sind Durchgang bei gezogenem Netzstecker. Die Nummern stehen in `pins.def` in der Spalte „Messung“.

| Nr. | Von | Nach | Zweck |
|---|---|---|---|
| 1 | CNP 1 | CN4 Pin 1 (5 V) | Versorgung |
| 2 | CNP 3 | CN4 Pin 4 (GND) | |
| 3 | CNP 4 | Chip 44 | |
| 4 | CNP 1 | CNP 3: kein Durchgang | |
| 5 | CNP 2 | Chip 43 | |
| 6 | ULN 1 | Chip 2 | Pumpe |
| 7 | ULN 2 | Chip 1 | Füllventil EV.C |
| 8 | ULN 3 | Chip 31 | EV.TAN |
| 9 | ULN 4 | Chip 30 | EV.R |
| 10 | ULN 5 | Chip 29 | SSR Kaffee |
| 11 | ULN 6 | Chip 18 | SSR Dampf |
| 12 | ULN 7 | Chip 40 | unbenutzt |
| 13 | ULN 16, 14, 13 | Spulen G2RL, Relais 1, Relais 2 | Ausgänge |
| 14 | ULN 12, 11 | CN8, CN7 | Ausgänge SSR |
| 15 | ULN 10 | – | unbenutzt |
| 16 | TLP3063 Pin 2 | Chip 12 | Status-LED |
| 17 | CN1 (nicht-GND-Pin) | Chip 35 | NTC Dampf |
| 18 | CN2 (nicht-GND-Pin) | Chip 34 | NTC Kaffee |
| 19 | CN3 Pol 4 | über R4 nach Chip 10 | Hebel |
| 20 | CN3 Pol 1 (TAN) | Chip 25 | Tanksonde, bei Festwasser Lecksensor (ab 1.21) |
| 21 | CN3 Pol 2 (LIV) | Chip 26 | Kesselsonde über C5, D2, R7 |
| 22 | Chip 13 | R6, D1, R9, D3 | Sondenspeisung |
| 23 | CN3 Pol 3 | über R5 nach Chip 9 | Reserve |
| 24 | CN3 Pol 5 (REF) | CNP 3 | REF = GND |
| 25 | Uhr Pin 6 / Pin 5 | Chip 32 / 33 | I²C, Uhr M41T56 |
| 26 | CN10 Pin 2 / Pin 3 | Chip 20 / 19 | Reserve |
| 27 | Chip 7, 11, 27 | CNP 3 | GND |
| 28 | Chip 28 | CNP 1 | 5 V |
| 29 | Chip 3, 4, 14, 15, 21, 22, 38, 39, 41, 42 | keiner | frei |

## Werte der Schaltung

| Nr. | Was | Wert |
|---|---|---|
| H1 | Takt des Chips | je Chip verschieden, [Taktabgleich](h1-taktabgleich.md) |
| H2 | Hebel (CN3 Pol 4) | oben = Kontakt nach Masse, der Pin liest low |
| H3 | Kesselsonde | Speisung über R6 = 387 kΩ und D1, Auswertung in `hal/hal_sonde.c` |
| H4 | Temperaturfühler | NTC, Kennlinie in `kern/or_ntc_tabelle.h` |

## Regeln für die Software

- **Alle Lasten am Treiber ULN sind high-aktiv.** Nach dem Reset sind die Pins hochohmig, alles ist aus.
- **Pin 12 ist umgekehrt: low schaltet die Status-LED ein.** Vor der Freigabe als Ausgang erst 1 ins Datenregister schreiben.
- Es gibt keinen Quarz, der Chip läuft mit seinem inneren Takt.
- Die Fühler liegen gegen Masse mit Pull-up nach 5 V. Die Referenz des Wandlers ist dieselbe Schiene, Schwankungen heben sich auf.
