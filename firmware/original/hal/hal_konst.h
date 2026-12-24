// Zahlen der HAL für C und Assembler (pins.py schreibt daraus hal_konst.inc). Seiten: RM = MC9S08PA60RM Rev. 3, DS = Datenblatt Rev. 4.
#pragma once

// ---- Speicher (RM S. 62): RAM 0x0040..0x103F, der Stapel wächst nach unten
#define HAL_RAM_ANFANG 0x0040
#define HAL_STAPEL_UNTEN 0x0E30   // darunter liegt der Stapelwächter
#define HAL_STAPEL_OBEN 0x102F    // 512 Byte Stapel
#define HAL_WAECHTER 0x0E20       // 16 Byte Muster; überschrieben = Stapelüberlauf
#define HAL_WAECHTER_LEN 16
#define HAL_STAPELMUSTER 0xA5     // füllt auch den Stapel: per BDM lässt sich ablesen, wie tief er je war
#define HAL_MERKER 0x1030         // übersteht jeden Reset außer Netz-Aus, liegt über dem Stapel
#define HAL_M_GRUND 0x1030        // Grund des sicheren Zustands
#define HAL_M_GRUND_N 0x1031      // derselbe Wert invertiert
#define HAL_M_ZAHL 0x1032         // Störungen, bis das Programm 60 s am Stück lief. Ab 10 bleibt der Lader stehen
#define HAL_M_LETZTER 0x1033      // Grund des letzten sicheren Zustands seit Netz-Ein, 0 = keiner, oder das Programm hing danach
#define HAL_M_SRS 0x1034          // SRS des letzten Starts
#define HAL_M_SUMME 0x1035        // Störungen seit Netz-Ein, bleibt bei 255 stehen
                                  // 0x1036..0x103F gehören dem Lader
#define HAL_M_LIEF 0x103F         // LADER_M_STUMM. 1 = das Programm lief seit Netz-Ein: Der Lader löscht es dann, das Programm setzt es

#define HAL_RUHIG_S 60            // so lange ohne Störung, dann beginnt HAL_M_ZAHL wieder bei 0

// ---- Gründe für den sicheren Zustand
#define HAL_G_NEUSTART 1          // Befehl NEUSTART, kein Fehler
#define HAL_G_EINTRITT 2          // Startadresse erreicht, ohne dass es einen Reset gab
#define HAL_G_VEKTOR 3            // Interrupt ohne bekannten Merker, SWI
#define HAL_G_TAKT 4              // FLL rastet nicht ein, Taktverlust oder Register verstellt
#define HAL_G_ABGLEICH 5          // Trimmwert fehlt
#define HAL_G_PRUEFSUMME 6        // Programmspeicher verändert (F24)
#define HAL_G_CRC 7               // CRC-Baustein rechnet falsch
#define HAL_G_STAPEL 8
#define HAL_G_ZEIT 9              // Zeitgeber steht, läuft falsch oder ist verstellt
#define HAL_G_ABLAUF 10           // Schritte der Hauptschleife in falscher Reihenfolge
#define HAL_G_AUSGANG 11          // unzulässige Ausgänge vom Kern
#define HAL_G_NVM 12              // Flashschutz oder NVM-Takt nicht gesetzt
#define HAL_G_ENDE 13             // Hauptprogramm verlassen
#define HAL_G_EINSPRUNG 14        // ein benutzter Vektor führt nicht zu uns
#define HAL_G_LADER 15            // Befehl BOOTLOADER: Der Lader soll nach dem Reset stehen bleiben, kein Fehler
#define HAL_G_UEBERGABE 16        // Watchdog oder SOPT1 stehen beim Start nicht so, wie der Lader sie einstellen muss

// ---- Aufteilung mit Lader
#define HAL_KOPF 0x8000           // Kopf des Programms, siehe HAL_K_*
#define HAL_K_KENNUNG 0           // 4 Byte „R58H“, vom Lader zuletzt geschrieben: Steht sie da, war das Programm vollständig und geprüft
#define HAL_K_CRC 4               // u32 CRC-32 (IEEE, wie zlib) über HAL_KOPF + 8 .. HAL_KOPF + Länge - 1
#define HAL_K_LAENGE 8            // u16 ab HAL_KOPF, durch 4 teilbar
#define HAL_K_VERSION 10          // u16 wie fw_version im HALLO
#define HAL_K_START 12            // u16 Adresse von hal_start
#define HAL_K_AUFBAU 14           // u16 Aufbau des Kopfes, 1
#define HAL_K_SPRUNG 16           // 8 x JMP: FFD8, FFD0, FFCE, FFCC, FFCA, FFC8, FFC6, übrige Vektoren
#define HAL_K_CODE 40             // ab hier Code
#define HAL_LADER 0xF800          // Lader samt Vektoren und Flash-Einstellungen, 2 KB (kleinster Schutzbereich, RM Tab. 4-14 S. 88)
#define HAL_LADER_FPROT 0xC7      // Schutz im Lader: nur 0xF800..0xFFFF (Fall 5). Das Programm schützt mit HAL_FPROT den ganzen Flash
#define HAL_LADER_TAFEL 0xFFAC    // ICSTRM, FTRIM, Version des Laders, 0xFF

// ---- Watchdog, vom Lader eingestellt, vom Programm geprüft (RM S. 589-602): LPO 1 kHz, unabhängig vom Bustakt. 40 Takte = 32..60 ms (LPO 0,67..1,25 kHz, DS Tab. 7)
#define HAL_WDOG_FRIST 0x0028
#define HAL_WDOG_CS2 0x01         // CLK = LPO, kein Vorteiler, kein Fenster
#define HAL_WDOG_CS1 0x83         // EN, läuft auch in WAIT und STOP weiter, UPDATE = 0 (bis zum Reset gesperrt), DBG = 0

#define HAL_SOPT1 0x0C            // BKGDPE und RSTPE, STOP verboten (RM S. 145 f.), nur einmal schreibbar
#define HAL_SPMSC1 0x1D           // LVD mit Reset, Bandgap für den ADC an (RM S. 58 f.)
#define HAL_SPMSC2 0x00           // LVDV = 0 (RM S. 60): Reset unter 2,56..2,7 V (DS Tab. 4). Der Chip arbeitet ab 2,7 V. Das 5-V-Netzteil liefert nur
                                  // 0,5 A für alles: Mit 4,2..4,4 V startete die Steuerung bei jedem kurzen Einbruch neu
#define HAL_LADER_SPMSC2 0x40     // Lader: LVDV = 1, Reset unter 4,2..4,4 V, er schreibt den Flash. Liegt fest im Chip, nicht ändern

// ---- Takt (RM S. 205-221): interner Takt 36,000 kHz x 512 = 18,432 MHz
#define HAL_ICS_C1 0x04           // FEI: FLL am internen Takt
#define HAL_ICS_C2 0x00           // Teiler 1, erst nach dem Einrasten
#define HAL_ICS_C2_RESET 0x20     // Wert nach jedem Reset (RM S. 217)
#define HAL_ICS_S_MASKE 0xDC      // LOLS, LOCK, IREFST, CLKST
#define HAL_ICS_S_SOLL 0x50       // eingerastet, nie verloren, interner Takt, FLL-Ausgang

// ---- SCI0 = Display (CN5), SCI1 = ESP (CN4) (RM S. 415-425), beide 18,432 MHz / (16 x 10) = 115200
// SCI0 liegt mit SOPT1[SCI0PS] = 0 an PTB1/PTB0 (RM S. 145). SCI1 hat nur PTC7/PTC6 (RM Tab. 2-1 S. 51), dafür gibt es keinen Schalter.
#define HAL_SCG_C3 0x7E           // Takt der Bausteine, Wert nach dem Reset: SCI1 (Bit 5) und SCI0 (Bit 4) laufen (RM S. 224 f.)
#define HAL_SCI_SBR 10
#define HAL_MINI_SBR 120          // Shot-Timer an CN9: 18,432 MHz / 16 / 120 = 9600 Baud
#define HAL_MINI_C2 0x08          // nur TE: kein Empfänger, kein Interrupt
#define HAL_SCI_C2_EIN 0x2C       // RIE, TE, RE
#define HAL_SCI_C2_SENDEN 0xAC    // dazu TIE
#define HAL_SCI_C3 0x0F           // ORIE, NEIE, FEIE, PEIE: Fehler blockieren sonst den Empfänger
#define HAL_SCI_S2_MASKE 0x1E     // RXINV, RWUID, BRK13, LBKDE müssen 0 sein (RM S. 422), die übrigen Bits sind Merker
#define HAL_NEUSTART_MS 10        // so lange dürfen beide Sendepuffer beim Befehl NEUSTART noch auslaufen, siehe hal_neustart()

// ---- MTIM0 (RM S. 396-398): 18,432 MHz / 128 / 144 = 1000 Hz
#define HAL_MTIM_CLK 0x07
#define HAL_MTIM_MOD 143
#define HAL_MTIM_SC 0x40          // TOIE, läuft

// ---- ADC (RM S. 541-549, DS Tab. 15): 12 Bit, Bus / 2 / 4 = 2,304 MHz, lange Abtastung (Quelle bis 5 kOhm nur unter 4 MHz)
#define HAL_ADC_SC3 0x59
#define HAL_ADC_KEINER 0xFFFF

// ---- FTM2, Kanal 4 an Pin 13: Speisung der Sonden (RM S. 304-355). FTMEN = 0: Zähltakt = Bus / 2 = 9,216 MHz (RM S. 306)
#define HAL_FTM_SC 0x08           // CLKS = 01, Vorteiler 1, kein Interrupt
#define HAL_FTM_C4SC 0x28         // flankenbündige PWM, high am Anfang der Periode (RM S. 309, 342)
#define HAL_FTM_MOD 1842          // 1843 Schritte = 200 us
#define HAL_FTM_HALB 922          // 100 us high
#define HAL_FTM_VOLL 1843         // über MOD: dauernd high (RM S. 343). 0 = dauernd low

// ---- NVM (RM S. 79-112): 18,432 MHz / 19 = 0,970 MHz (erlaubt 0,8..1,05 MHz, DS Tab. 13). Der Teiler wird nur einmal gesetzt, muss also
// für jeden Takt passen, den eine richtige oder falsche Taktkorrektur ergibt: 17,1..19,9 MHz (hal_takt.c) sind 0,90..1,05 MHz. Mit dem
// Tabellenwert für 18,432 MHz (Teiler 18, RM Tab. 4-7) wären es bis 1,11 MHz
#define HAL_FCLKDIV 0x52          // FDIV = 0x12, bis zum Reset gesperrt
#define HAL_FPROT 0x7F            // zur Laufzeit ganzer Flash geschützt; nach dem Reset gilt wieder NV_FPROT
#define HAL_FPROT_MASKE 0xA4      // FPOPEN, FPHDIS, FPLDIS. FPHS und FPLS bleiben stehen, wenn NV_FPROT des Originals einen Teil schützt (RM S. 114)
#define HAL_FPROT_SOLL 0x24

// ---- Programmspeicher. Ab HAL_CODE_ENDE liegt der Lader. Ihn schreibt nur das Aufspielen am Tisch, kein Update rührt ihn an.
#define HAL_FLASH_ANFANG 0x8000
#define HAL_CODE_ENDE 0xF800      // = HAL_LADER
#define HAL_RESERVE 256           // so viele Byte darunter bleiben frei, sonst bricht abbild.py den Bau ab
#define HAL_FUELL 0x8E            // STOP: ein Byte, bei STOPE = 0 ein sofortiger Reset (RM S. 142), braucht anders als SWI keinen Vektor
#define HAL_JMP 0xCC              // JMP mit 16-Bit-Adresse: steht in der Sprungtabelle

// ---- Tafel hal_tafel (hal_start.s), abbild.py füllt sie
#define HAL_T_ICSTRM 0
#define HAL_T_FTRIM 1
#define HAL_T_AUSGLEICH 2
#define HAL_T_BLOCK 4
#define HAL_BLOECKE 1             // geprüft wird ein zusammenhängender Bereich, von HAL_K_LAENGE bis zum Ende des Codes

// ---- Prüfsumme (CRC-Baustein, RM S. 579-588): CRC-16/CCITT über das eigene Programm, Grenzen in der Tafel.
// abbild.py wählt zwei Ausgleichsbyte so, dass immer dieser Wert herauskommt
#define HAL_CRC_SOLL 0xA55A
#define HAL_CRC_STUECK 128        // je 10-ms-Takt
