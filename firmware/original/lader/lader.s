; Lader der Originalplatine (MC9S08PA32A): neue Software über CN4. Belegt 0xF800..0xFFFF samt Vektoren und Flash-Einstellungen.
; Er wird genau einmal über CNP geschrieben. Ablauf, Zustände, Übergabe ans Programm und Prüfungen: LIESMICH.md.
; Seiten: RM = MC9S08PA60RM Rev. 3, DS = Datenblatt Rev. 4.
;
; Grundsätze: Lasten immer aus. Keine Interrupts. Alles im RAM ist verdächtig, deshalb liest starten() vor jedem Flash-Befehl aus den
; Registern zurück, was der Controller wirklich ausführen würde. Zum Programm geht es nur gleich nach einem Reset, aus dem Lader heraus
; immer über den nächsten Reset.
	.module lader
	.cs08
	.include "hal_reg.inc"
	.include "hal_konst.inc"
	.include "hal_pins.inc"
	.include "lader_reg.inc"
	.include "lader_gegenprobe.inc"
	.globl _lader_start

LADER_VERSION = 1

; ---- Takt: Der Teiler ICS_C2 bleibt auf dem Resetwert, also 36,000 kHz x 512 / 2 = 9,216 MHz Bustakt
LADER_SBR = 5                             ; 9,216 MHz / (16 x 5) = 115200
LADER_MOD = 71                            ; MTIM0: 9,216 MHz / 128 / 72 = 1000 Hz
; NVM-Takt 9,216 MHz / 10 = 0,922 MHz, FDIVLCK gesetzt. Der übliche Teiler 9 (1,024 MHz) überschritte bei einem Takt über +2,5 % die
; 1,05 MHz des Datenblatts (Tab. 13); mit 10 bleibt er bei allem, womit CN4 noch läuft (+-4,5 %), in 0,8..1,05 MHz
LADER_FCLKDIV = 0x49
LADER_FCLKDIV_IST = LADER_FCLKDIV | 0x80  ; FDIVLD liest sich nach dem Schreiben als 1 (RM S. 108)
LADER_EEPROT = 0x07                       ; ganzes EEPROM geschützt (RM S. 88 f., 115)
LADER_WARTEN = 22000                      ; Runden zu 36 Takten = 86 ms, viermal die 21,8 ms fürs Löschen eines Sektors (DS Tab. 14)
LADER_FENSTER = 5000                      ; ms nach dem Einschalten: Der ESP hängt an denselben 5 V und braucht rund 2 s, bis er senden kann
LADER_MELDEN = 500                        ; ms zwischen zwei Meldungen von selbst
LADER_ZAHL = 10                           ; so viele Störungen in Folge

; ---- Protokoll (firmware/gemeinsam/rr_protokoll.h, der Test vergleicht)
RR_VERSION = 1
RR_LADER = 0x10
RR_LADER_ANTWORT = 0x90
RR_LADER_BLOCK = 128
RR_OK = 0
RR_ABGELEHNT = 1
RR_UNBEKANNT = 2
RR_FALSCHER_ZUSTAND = 3
RR_GRENZE = 4
RR_FLASH = 8
RR_LZ_LEER = 0
RR_LZ_EMPFANG = 1
RR_LZ_GUELTIG = 2

; ---- eigene Merker neben denen der HAL
LADER_M_STUMM = 0x103F                    ; Störungen in Folge, bei denen das Programm nicht einmal bis hal_ursache() kam
LADER_UEBERGEBEN = 0x01                   ; steht ab der Übergabe in HAL_M_SRS, bis hal_ursache() dort SRS einträgt (Bit 0 ist da immer 0)

; ---- RAM
rx_n = 0x40                               ; Bytes im Empfangspuffer, 0xFF = gestört, bis zum nächsten Trennzeichen verwerfen
rx_da = 0x41                              ; 1 = Rahmen vollständig, 2 = auch geprüft
tx_i = 0x42                               ; nächstes Byte
tx_n = 0x43                               ; Zahl der Bytes
ms = 0x44                                 ; 2 Byte, zählt jede ms bis 0 herunter
zustand = 0x46
bleibt = 0x47                             ; warum: 0 gar nicht, 1 verlangt, 2 kein gültiges Programm, 3 zehn Störungen; gemeldet wird 1 weniger
naechste = 0x48                           ; 2 Byte
ende = 0x4A                               ; 2 Byte: hinter dem letzten Block
adr = 0x4C                                ; 2 Byte: Ziel im Flash
dat = 0x4E                                ; 2 Byte: Daten dazu im RAM
bis = 0x50                                ; 2 Byte
warten = 0x52                             ; 2 Byte
crc = 0x54                                ; 4 Byte, höchstes zuerst; CRC-16 in den ersten beiden
hilf = 0x58
zahl = 0x59
op = 0x5A
folge = 0x5B
ergebnis = 0x5C
daten_n = 0x5D                            ; Länge der Daten hinter den festen Feldern (LESEN)
kopf = 0x60                               ; 12 Byte: Kennung, CRC, Länge, Version, wie ab HAL_KOPF
auftrag = 0x6C                            ; 10 Byte aus BEGINN, rückwärts: Version, CRC, Länge, Anfang, alle höchstes Byte zuerst
ZP_ENDE = 0x76
rx = 0x0100                               ; Seite für sich: Zugriff mit 8-Bit-Index
RX_MAX = 168                              ; längster Rahmen: 3 + 160 + 2 und ein Byte COBS
tx = 0x0200                               ; [0] Trennzeichen davor, [1] erstes COBS-Byte, ab [2] Inhalt
TX_DATEN = 30
ram_code = 0x0300

	.macro	SETZE reg, wert
	lda	#wert
	sta	reg
	.endm

	.area CS_lader (CODE)

; ------------------------------------------------------------------ Start nach jedem Reset
; Die ersten 128 Bustakte gehören Watchdog, SOPT1 und den Pins: Danach nimmt der Watchdog keine Einstellung mehr an (RM S. 599).
_lader_start::
	sei
	ldhx	#HAL_STAPEL_OBEN+1
	txs
	; Nur nach einem echten Reset steht hier 0x20 (RM S. 217). Das Programm läuft mit 0: Ein Irrläufer kommt nicht weiter
	.if GEGENPROBE_L_EINTRITT
	.else
	lda	ICS_C2
	cmp	#HAL_ICS_C2_RESET
	bne	irrlauf
	.endif
	.if GEGENPROBE_L_WDOG
	lda	#60
9$:	dbnza	9$
	.endif
	ldhx	#HAL_WDOG_FRIST
	sthx	WDOG_TOVALH
	SETZE	WDOG_CS2, HAL_WDOG_CS2
	SETZE	WDOG_CS1, HAL_WDOG_CS1
	SETZE	SYS_SOPT1, HAL_SOPT1
	bsr	pins
	bra	takt

; Irrläufer aus dem Programm: wie hal_sicher(HAL_G_EINTRITT), also zählen, Merker setzen, Lasten aus und den Watchdog nicht mehr bedienen.
; Bei START dasselbe mit HAL_G_NEUSTART.
irrlauf:
	lda	HAL_M_ZAHL
	inca
	beq	1$                        ; bei 255 stehen bleiben
	sta	HAL_M_ZAHL
1$:	lda	#HAL_G_EINTRITT
	sta	HAL_M_LETZTER
neustart:
	sta	HAL_M_GRUND
	coma
	sta	HAL_M_GRUND_N
aus:	bsr	pins
	bra	aus

; Alle Ports auf den sicheren Pegel, danach die Richtung (RM S. 158: gültiger Pegel vor OE). Gleiche Werte werden nicht neu geladen,
; sonst reichten die 128 Takte nicht. Ändert nur A.
	.macro	PIN reg, wert
	.if	letzter - wert
	lda	#wert
	.endif
	sta	reg
	letzter = wert
	.endm
letzter = 0x100
pins:
	PIN	*PORT_PTBD, HAL_PTB_SICHER
	PIN	*PORT_PTAD, HAL_PTA_SICHER
	PIN	*PORT_PTCD, HAL_PTC_SICHER
	PIN	*PORT_PTDD, HAL_PTD_SICHER
	PIN	*PORT_PTED, HAL_PTE_SICHER
	PIN	*PORT_PTFD, HAL_PTF_SICHER
	PIN	*PORT_PTGD, HAL_PTG_SICHER
	PIN	*PORT_PTHD, HAL_PTH_SICHER
	PIN	PORT_PTAOE, HAL_PTA_AUS
	PIN	PORT_PTCOE, HAL_PTC_AUS
	PIN	PORT_PTEOE, HAL_PTE_AUS
	PIN	PORT_PTFOE, HAL_PTF_AUS
	PIN	PORT_PTGOE, HAL_PTG_AUS
	PIN	PORT_PTHOE, HAL_PTH_AUS
	PIN	PORT_PTBOE, HAL_PTB_AUS
	PIN	PORT_PTDOE, HAL_PTD_AUS
	rts

; Watchdog bedienen: 0xA602, dann 0xB480 binnen 16 Takten (RM S. 598 f.). Ändert A, H und X.
; Einzige Stelle neben der Routine im RAM. Ein Irrläufer mitten in den Lader hinein endet hier.
fuettern:
	.if GEGENPROBE_L_FUETTERN
	.else
	lda	ICS_C2
	cmp	#HAL_ICS_C2_RESET
	bne	irrlauf
	.endif
	ldhx	#0xA602
	sthx	WDOG_CNTH
	ldhx	#0xB480
	sthx	WDOG_CNTH
	rts

takt:	; Abgleich aus der Tafel. Die FLL rastet in höchstens 2 ms ein (DS Tab. 12), 24000 Takte sind bei 10 MHz 2,4 ms
	lda	HAL_LADER_TAFEL
	sta	ICS_C3
	lda	HAL_LADER_TAFEL+1
	sta	ICS_C4
	ldhx	#3000
1$:	aix	#-1
	cphx	#0
	bne	1$
	ldhx	#rx_n
2$:	clr	,x
	incx
	cpx	#ZP_ENDE
	bne	2$
	clra
	sta	tx                        ; Trennzeichen vor jedem Rahmen

; ------------------------------------------------------------------ Bleiben oder starten?
	lda	SYS_SRS
	cmp	#0x02                     ; LVD ohne POR: Die 5 V waren nur kurz weg. Merker und SRS bleiben für das Programm stehen
	beq	fenster
	tsta
	bpl	stoerung
	clra                              ; Netz-Ein: Das RAM ist Zufall
	sta	HAL_M_ZAHL
	sta	LADER_M_STUMM
fenster:                                  ; So lange darf sich der ESP melden
	jsr	leitung_an
fenster_wert:
	ldhx	#LADER_FENSTER
	sthx	*ms
3$:	jsr	runde
	tst	*rx_da
	beq	4$
	jsr	rahmen_pruefen
	bcs	4$
	bra	bleib
4$:	ldhx	*ms
	bne	3$
	bra	pruefen_lassen

stoerung:
	bit	#0x3C                     ; WDOG, ILOP, ILAD, LOC. Nach RESET zählt nichts
	beq	pruefen_lassen
	cmp	#0x20
	bne	1$
	.if GEGENPROBE_L_MERKER
	.else
	lda	HAL_M_GRUND_N
	coma
	cmp	HAL_M_GRUND
	bne	1$
	cmp	#HAL_G_LADER
	beq	bleib
	.endif
1$:	; Zehn Störungen in Folge: Die zählt das Programm (hal_ursache, hal_sicher) und setzt sie nach 60 s guten Laufs auf 0
	.if GEGENPROBE_L_ZAHL
	.else
	lda	HAL_M_ZAHL
	cmp	#LADER_ZAHL
	bhs	zehn
	.endif
	; Stirbt es, bevor es zählen kann, zählt der Lader
	lda	HAL_M_SRS
	cmp	#LADER_UEBERGEBEN
	beq	2$
	clra
	bra	3$
2$:	lda	LADER_M_STUMM
	.if GEGENPROBE_L_STUMM
	.else
	inca
	.endif
3$:	sta	LADER_M_STUMM
	cmp	#LADER_ZAHL
	blo	pruefen_lassen
zehn:	inc	*bleibt
	inc	*bleibt
bleib:	inc	*bleibt

pruefen_lassen:
	jsr	kopf_laden
	jsr	pruefen
	bcc	1$
	mov	#2,*bleibt
	bra	lader
1$:	mov	#RR_LZ_GUELTIG,*zustand
	tst	*bleibt
	bne	lader

; ------------------------------------------------------------------ Übergabe ans Programm: Zustand wie nach dem Reset, siehe LIESMICH.md
	SETZE	HAL_M_SRS, LADER_UEBERGEBEN
	lda	SCI1_S1                   ; stehende Merker löschen
	lda	SCI1_D
	clra
	sta	PORT_PTCPE
	sta	PORT_PTCIE
	ldhx	#SCI1_BDH
	sta	SCI1_C2-SCI1_BDH,x
	sta	,x
	lda	#4
	sta	SCI1_BDL-SCI1_BDH,x
	ldhx	#CRC_D0
	clra
	sta	CRC_CTRL-CRC_D0,x
	sta	CRC_P0-CRC_D0,x
	sta	CRC_P1-CRC_D0,x
	lda	#0x10
	sta	CRC_P2-CRC_D0,x
	lda	#0x21
	sta	CRC_P3-CRC_D0,x
	mov	#0x30,*MTIM0_SC           ; TSTP und TRST: steht, Zähler und TOF gelöscht (RM S. 396)
	clr	*MTIM0_CLK
	clr	*MTIM0_MOD
	jsr	fuettern                  ; Das Programm bedient ihn zum ersten Mal erst nach rund 25 ms
	ldhx	HAL_KOPF+HAL_K_START
	jmp	,x

; ------------------------------------------------------------------ Lader. Von hier geht es nur noch über einen Reset weiter
lader:	; Unterspannung: Reset unter 4,2..4,4 V (RM S. 58-60, DS Tab. 4), Flash mit eigenem Teiler, eigener Bereich und EEPROM geschützt
	.if GEGENPROBE_L_LVD
	.else
	SETZE	PMC_SPMSC1, HAL_SPMSC1
	SETZE	PMC_SPMSC2, HAL_LADER_SPMSC2
	.endif
	SETZE	NVM_FCLKDIV, LADER_FCLKDIV
	.if GEGENPROBE_L_FPROT
	.else
	SETZE	NVM_FPROT, HAL_LADER_FPROT
	.endif
	.if GEGENPROBE_L_EEPROT
	.else
	SETZE	NVM_EEPROT, LADER_EEPROT
	.endif
	jsr	leitung_an
	clr	*ms                       ; sofort melden
	clr	*ms+1
haupt:	bsr	runde
	lda	*tx_i
	cmp	*tx_n
	bne	haupt                     ; erst fertig senden, der Sendepuffer wird gebraucht
	lda	*rx_da
	beq	2$
	deca
	bne	1$                        ; aus dem Fenster nach dem Einschalten, schon geprüft
	jsr	rahmen_pruefen
	bcs	haupt
1$:	jsr	ausfuehren
	clr	*rx_da
	clr	*rx_n
	bra	haupt
2$:	ldhx	*ms
	bne	haupt
	ldhx	#LADER_MELDEN
	sthx	*ms
	clr	*op
	clr	*folge
	lda	*bleibt                   ; von selbst trägt ergebnis den Grund, warum er steht
	deca
	sta	*ergebnis
	clr	*daten_n
	jsr	antworten
	bra	haupt

; ------------------------------------------------------------------ Eine Runde: Watchdog, Zeit, ein Byte herein, ein Byte hinaus
; Dauert höchstens 250 Takte, ein Zeichen 800
runde:	jsr	fuettern
	brclr	#7,*MTIM0_SC,1$
	mov	#0,*MTIM0_SC              ; TOF ist gelesen, 0 schreiben löscht ihn (RM S. 396)
	.if GEGENPROBE_L_PINS
	.else
	jsr	pins
	.endif
	ldhx	*ms
	beq	1$
	aix	#-1
	sthx	*ms
1$:	lda	SCI1_S1
	bit	#0x2F                     ; RDRF, OR, NF, FE, PF
	beq	senden
	.if GEGENPROBE_L_STOERUNG
	.else
	bit	#0x0F
	bne	3$
	.endif
	lda	SCI1_D
	tst	*rx_da
	bne	senden                    ; der vorige Rahmen wartet noch
	ldx	*rx_n
	tsta
	beq	4$
	cpx	#RX_MAX
	bhs	5$                        ; zu lang oder schon gestört
	clrh
	sta	rx,x
	inc	*rx_n
	bra	senden
3$:	lda	SCI1_D                    ; gestörtes oder verlorenes Zeichen: Der ganze Rahmen ist hin
5$:	tst	*rx_da
	bne	senden
	mov	#0xFF,*rx_n
	bra	senden
4$:	incx                              ; Trennzeichen
	beq	6$                        ; war gestört
	decx
	beq	senden                    ; leer
	inc	*rx_da
	bra	senden
6$:	clr	*rx_n
senden:	ldx	*tx_i
	cpx	*tx_n
	beq	7$
	lda	SCI1_S1                   ; TDRE lesen, dann D schreiben (RM S. 420)
	bpl	7$
	clrh
	lda	tx,x
	sta	SCI1_D
	inc	*tx_i
7$:	rts

; ------------------------------------------------------------------ Leitung an CN4 (SCI1) und Zeitgeber
leitung_an:
	SETZE	PORT_PTCIE, HAL_PTC_EIN    ; Pull-up am Empfänger: Bei abgezogenem Stecker liegt Ruhe an
	SETZE	PORT_PTCPE, HAL_PTC_PULL
	ldhx	#SCI1_BDH
	clra
	sta	SCI1_C2-SCI1_BDH,x
	sta	SCI1_S2-SCI1_BDH,x
	sta	SCI1_C1-SCI1_BDH,x
	sta	SCI1_C3-SCI1_BDH,x
	sta	,x                        ; erst BDH, dann BDL (RM S. 415)
	lda	#LADER_SBR
	sta	SCI1_BDL-SCI1_BDH,x
	lda	#0x0C                     ; TE, RE
	sta	SCI1_C2-SCI1_BDH,x
	mov	#HAL_MTIM_CLK,*MTIM0_CLK
	mov	#LADER_MOD,*MTIM0_MOD
	mov	#0,*MTIM0_SC
	rts

; ------------------------------------------------------------------ CRC-16/CCITT-FALSE über H:X bis vor *bis (nur unteres Byte), nach *crc
; Ohne den Baustein: Der gehört der CRC-32, und die Leitung hängt so nicht an ihm. Danach X = *bis
crc16:	mov	#0xFF,*crc
	mov	#0xFF,*crc+1
1$:	lda	,x                        ; t = Byte ^ hi, t ^= t >> 4
	eor	*crc
	sta	*hilf
	nsa
	and	#0x0F
	eor	*hilf
	sta	*hilf
	nsa                               ; hi = lo ^ t << 4 ^ t >> 3
	and	#0xF0
	eor	*crc+1
	sta	*crc
	lda	*hilf
	lsra
	lsra
	lsra
	eor	*crc
	sta	*crc
	lda	*hilf                     ; lo = t << 5 ^ t
	nsa
	lsla
	and	#0xE0
	eor	*hilf
	sta	*crc+1
	.if GEGENPROBE_L_CRC_ALLEIN
	.else
	bsr	nebenbei                  ; ein langer Rahmen braucht mehrere Zeichenzeiten
	.endif
	incx
	cpx	*bis
	bne	1$
	rts

; Empfang, Zeit und Watchdog laufen mit. H:X bleibt
nebenbei:
	pshx
	pshh
	jsr	runde
	pulh
	pulx
	rts

; ------------------------------------------------------------------ Rahmen im Empfangspuffer: C = 0 gültig und für uns (dann rx_da = 2), sonst weg
; Danach: rx+1 Version, +2 Typ, +3 Folge, +4 Befehl, ab +5 Daten; *zahl = Länge der Nutzdaten samt Befehl
rahmen_pruefen:
	ldhx	#rx                       ; COBS an Ort und Stelle: Jedes Zählbyte wird die Null, für die es steht
1$:	lda	,x
	clr	,x
	stx	*hilf
	add	*hilf
	bcs	schlecht
	tax
	cpx	*rx_n
	blo	1$
	bne	schlecht                  ; ragt über das Ende
	txa
	sub	#6                        ; Zählbyte, Version, Typ, Folge, zweimal CRC
	blo	schlecht
	beq	schlecht                  ; ohne Befehl
	sta	*zahl
	decx
	decx
	stx	*bis
	ldhx	#rx+1
	bsr	crc16
	.if GEGENPROBE_L_CRC16
	.else
	lda	,x
	cmp	*crc+1
	bne	schlecht
	lda	1,x
	cmp	*crc
	bne	schlecht
	.endif
	lda	rx+1
	cmp	#RR_VERSION
	bne	schlecht
	lda	rx+2
	cmp	#RR_LADER
	bne	schlecht
	mov	#2,*rx_da
	clc
	rts
schlecht:
	clr	*rx_da
	clr	*rx_n
	sec
	rts

; ------------------------------------------------------------------ Antwort bauen und zum Senden geben
; Version und Prüfsumme nur, solange das Programm gültig ist
gueltig:
	psha
	lda	*zustand
	cmp	#RR_LZ_GUELTIG
	pula
	beq	byte
	clra
byte:	sta	,x
	incx
	rts

antworten:
	ldhx	#tx+2
	lda	#RR_VERSION
	bsr	byte
	lda	#RR_LADER_ANTWORT
	bsr	byte
	lda	*folge
	bsr	byte
	lda	*op
	bsr	byte
	lda	*ergebnis
	bsr	byte
	lda	*zustand
	bsr	byte
	lda	HAL_LADER_TAFEL+2
	bsr	byte
	lda	SYS_SRS
	bsr	byte
	lda	#<HAL_KOPF
	bsr	byte
	lda	#>HAL_KOPF
	bsr	byte
	lda	#<HAL_LADER
	bsr	byte
	lda	#>HAL_LADER
	bsr	byte
	lda	*zustand
	cmp	#RR_LZ_EMPFANG
	beq	1$
	clr	*naechste
	clr	*naechste+1
1$:	lda	*naechste+1
	bsr	byte
	lda	*naechste
	bsr	byte
	lda	*kopf+11
	bsr	gueltig
	lda	*kopf+10
	bsr	gueltig
	lda	*kopf+7
	bsr	gueltig
	lda	*kopf+6
	bsr	gueltig
	lda	*kopf+5
	bsr	gueltig
	lda	*kopf+4
	bsr	gueltig
2$:	lda	SYS_UUID1-tx-TX_DATEN+8,x ; H:X zeigt in den Sendepuffer, der Abstand dazu ist fest
	bsr	byte
	jsr	nebenbei
	cpx	#TX_DATEN
	bne	2$
	; Daten von LESEN
	tst	*daten_n
	beq	4$
3$:	sthx	*dat
	ldhx	*adr
	lda	,x
	aix	#1
	sthx	*adr
	ldhx	*dat
	bsr	byte
	dbnz	*daten_n,3$
4$:	stx	*bis
	ldhx	#tx+2
	jsr	crc16
	lda	*crc+1
	jsr	byte
	lda	*crc
	jsr	byte
	clr	,x                        ; Trennzeichen
	txa
	inca
	sta	*tx_n
	; COBS an Ort und Stelle, von hinten: Jede Null wird der Abstand zur nächsten
	lda	#0
	sta	tx+1
5$:	decx
	inca
	tst	,x
	bne	6$
	sta	,x
	clra
6$:	cpx	#1
	bne	5$
	clr	*tx_i
	rts

; ------------------------------------------------------------------ Befehl ausführen, dann antworten
ausfuehren:
	clr	*daten_n
	lda	rx+3
	sta	*folge
	lda	rx+4
	sta	*op
	; Tabelle: Länge der Nutzdaten, Ziel. Alles andere ist RR_UNBEKANNT
	deca
	cmp	#6
	bhs	unbekannt
	ldx	#3
	mul                               ; X:A
	tax
	clrh
	lda	befehle,x
	cmp	*zahl
	bne	unbekannt
	ldhx	befehle+1,x
	jsr	,x
	bra	fertig
unbekannt:
	lda	#RR_UNBEKANNT
fertig:	sta	*ergebnis
	jmp	antworten

befehle:
	.db	1
	.dw	b_info
	.db	11
	.dw	b_beginn
	.db	3+RR_LADER_BLOCK
	.dw	b_schreiben
	.db	1
	.dw	b_abschluss
	.db	1
	.dw	b_start
	.db	4
	.dw	b_lesen

b_info:	lda	#RR_OK
	rts

b_lesen:
	lda	rx+7
	beq	grenze
	cmp	#RR_LADER_BLOCK
	bhi	grenze
	lda	rx+6
	sta	*adr
	.if GEGENPROBE_L_LESEN
	.else
	bpl	grenze                    ; nur Flash: Lesen in den Registern hätte Folgen
	.endif
	lda	rx+5
	sta	*adr+1
	add	rx+7                      ; Ende höchstens 0x10000
	tax
	lda	*adr
	adc	#0
	bcc	1$
	tstx
	bne	grenze
1$:	lda	rx+7
	sta	*daten_n
	lda	#RR_OK
	rts
grenze:	lda	#RR_GRENZE
	rts

; ---- BEGINN: Daten rx+5: Anfang, Länge, CRC, Version, je niedriges Byte zuerst
b_beginn:
	lda	rx+5
	bne	grenze
	lda	rx+6
	cmp	#>HAL_KOPF
	bne	grenze
	lda	rx+8
	psha
	pulh
	ldx	rx+7
	.if GEGENPROBE_L_LAENGE
	.else
	jsr	laenge
	bcs	grenze
	.endif
	; Reihenfolge umdrehen und merken. Dieselbe Anfrage noch einmal, und seither nichts geschrieben: nur antworten
	clr	*hilf
	clrh
	clrx
3$:	lda	rx+5,x
	psha
	incx
	cpx	#10
	bne	3$
	clrx
4$:	pula
	cmp	auftrag,x
	beq	5$
	sta	auftrag,x
	inc	*hilf
5$:	incx
	cpx	#10
	bne	4$
	tst	*hilf
	bne	6$
	lda	*zustand
	cmp	#RR_LZ_EMPFANG
	bne	6$
	ldhx	*naechste
	cphx	#HAL_KOPF
	beq	8$
6$:	; Sektor 0 zuerst: Ab da ist das alte Programm ungültig
	mov	#RR_LZ_LEER,*zustand
	ldhx	#HAL_KOPF
	sthx	*naechste
	sthx	*adr
7$:	jsr	loeschen
	bcs	9$
	lda	*adr
	add	#2
	sta	*adr
	cmp	#>HAL_LADER
	blo	7$
	lda	*auftrag+7                ; ende = Anfang + Länge, auf ganze Blöcke aufgerundet
	add	#RR_LADER_BLOCK-1
	and	#0x100-RR_LADER_BLOCK
	sta	*ende+1
	lda	*auftrag+6
	adc	#>HAL_KOPF
	sta	*ende
	mov	#RR_LZ_EMPFANG,*zustand
8$:	jmp	gut
9$:	jmp	flash

; ---- SCHREIBEN: Adresse rx+5 (niedriges Byte zuerst), 128 Byte ab rx+7
; Phrasenweise (8 Byte, RM S. 97). Was schon gleich dasteht, wird übersprungen: Wiederholungen, FF, und die erste Phrase mit Kennung und
; CRC. Die wird nur in kopf gemerkt und erst nach der Prüfung geschrieben.
b_schreiben:
	lda	*zustand
	cmp	#RR_LZ_EMPFANG
	bne	falsch
	lda	rx+6
	sta	*adr
	lda	rx+5
	sta	*adr+1
	and	#RR_LADER_BLOCK-1
	bne	grenze2
	sta	*zahl                     ; 0 = Wiederholung
	ldhx	*adr
	cphx	#HAL_KOPF
	blo	grenze2
	cphx	*ende
	bhs	grenze2
	cphx	*naechste
	.if GEGENPROBE_L_NAECHSTE
	.else
	bhi	grenze2
	.endif
	bne	2$
	inc	*zahl                     ; der erwartete Block
	cphx	#HAL_KOPF
	bne	2$
	clrh
	ldx	#12
1$:	lda	rx+7-1,x
	sta	kopf-1,x
	dbnzx	1$
2$:	ldhx	#rx+7
	sthx	*dat
3$:	jsr	vergleichen
	beq	4$
	lda	*zahl
	beq	abgelehnt
	jsr	programmieren
	bcs	flash
4$:	ldhx	*dat
	aix	#8
	sthx	*dat
	ldhx	*adr
	aix	#8
	sthx	*adr
	lda	*dat+1
	cmp	#<(rx+7+RR_LADER_BLOCK)
	bne	3$
	lda	*zahl
	beq	gut
	sthx	*naechste
gut:	lda	#RR_OK
	rts
flash:	mov	#RR_LZ_LEER,*zustand
	lda	#RR_FLASH
	rts
falsch:	lda	#RR_FALSCHER_ZUSTAND
	rts
grenze2:
	lda	#RR_GRENZE
	rts
abgelehnt:
	lda	#RR_ABGELEHNT
	rts

; ---- ABSCHLUSS
b_abschluss:
	lda	*zustand
	cmp	#RR_LZ_GUELTIG
	beq	gut
	cmp	#RR_LZ_EMPFANG
	bne	falsch
	ldhx	*naechste
	cphx	*ende
	bne	falsch
	mov	#RR_LZ_LEER,*zustand      ; bis es bewiesen ist
	ldhx	*kopf+4
	cphx	*auftrag+2
	bne	abgelehnt
	ldhx	*kopf+6
	cphx	*auftrag+4
	bne	abgelehnt
	ldhx	*kopf+8
	cphx	*auftrag+6
	bne	abgelehnt
	ldhx	*kopf+10
	cphx	*auftrag
	bne	abgelehnt
	jsr	pruefen
	bcs	abgelehnt
	ldhx	#kopf
	sthx	*dat
	ldhx	#HAL_KOPF
	sthx	*adr
	jsr	programmieren
	bcs	flash
	bsr	kopf_laden                ; noch einmal ganz, jetzt so, wie es der nächste Start sieht
	bsr	pruefen
	bcs	flash
	mov	#RR_LZ_GUELTIG,*zustand
	bra	gut

; ---- START: Antwort hinaus, dann Neustart über den Watchdog mit dem Merker, den hal_ursache() als Befehl erkennt
b_start:
	lda	*zustand
	cmp	#RR_LZ_GUELTIG
	bne	falsch
	clr	*ergebnis
	jsr	antworten
	ldhx	#20                       ; 32 Byte brauchen 3 ms
	sthx	*ms
1$:	jsr	runde
	ldhx	*ms
	bne	1$
	.if GEGENPROBE_L_START_ZAHL
	.else
	clra                              ; sonst bliebe er nach zehn Störungen gleich wieder stehen
	sta	HAL_M_ZAHL
	sta	HAL_M_SRS                 ; Der Neustart ist keine stumme Störung
	sta	LADER_M_STUMM
	.endif
	lda	#HAL_G_NEUSTART
	jmp	neustart

; ------------------------------------------------------------------ Kopf aus dem Flash nach *kopf
kopf_laden:
	clrh
	ldx	#12
1$:	lda	HAL_KOPF-1,x
	sta	kopf-1,x
	dbnzx	1$
	rts

; ------------------------------------------------------------------ Ist das Programm vollständig? C = 0 ja. Kopf aus *kopf, der Rest aus dem Flash
pruefen:
	ldhx	*kopf
	cphx	#0x5235                   ; „R5“
	bne	nicht
	ldhx	*kopf+2
	cphx	#0x3848                   ; „8H“
	bne	nicht
	ldhx	HAL_KOPF+HAL_K_AUFBAU
	cphx	#1
	bne	nicht
	ldhx	*kopf+HAL_K_LAENGE
	bsr	laenge
	bcs	nicht
	stx	*bis+1
	lda	*kopf+HAL_K_LAENGE
	ora	#>HAL_KOPF
	sta	*bis
	ldhx	HAL_KOPF+HAL_K_START      ; Sprungziel im eigenen Code
	cphx	#HAL_KOPF+HAL_K_CODE
	blo	nicht
	cphx	*bis
	bhs	nicht
	.if GEGENPROBE_L_CRC32
	clc
	rts
	.endif
	; Der Baustein ist nur die Abkürzung (70 ms). Stimmt sein Ergebnis nicht, entscheidet die Rechnung von Hand (1,3 s): Ob die
	; Spiegelung im Chip so arbeitet, wie das Handbuch sie beschreibt, darf kein gültiges Programm aussperren.
	bsr	crc_baustein
	bsr	crc_stimmt
	beq	ja
	.if GEGENPROBE_L_CRC_HAND
	.else
	bsr	crc_hand
	bsr	crc_stimmt
	beq	ja
	.endif
nicht:	sec
	rts
ja:	clc
	rts

; Länge H:X: C = 0, wenn mindestens Kopf und ein Befehl, höchstens bis zum Lader und durch 4 teilbar
laenge:	cphx	#HAL_LADER-HAL_KOPF
	bhi	nicht
	cphx	#HAL_K_CODE+4
	blo	nicht
	txa
	bit	#3
	bne	nicht
	bra	ja

crc_stimmt:
	ldhx	*crc
	cphx	*kopf+HAL_K_CRC
	bne	1$
	ldhx	*crc+2
	cphx	*kopf+HAL_K_CRC+2
1$:	rts

; CRC-32 wie zlib (IEEE) von Kopf + 8 bis vor *bis: TOT und TOTR spiegeln je Byte, FXOR invertiert (RM S. 585-587).
; Weil die Ausgabe je Byte gespiegelt ist, steht das höchste Byte in D3.
crc_baustein:
	ldhx	#CRC_D0
	lda	#0x55                     ; TOT = TOTR = 01, FXOR, TCRC
	sta	CRC_CTRL-CRC_D0,x
	lda	#0x04
	sta	CRC_P0-CRC_D0,x
	lda	#0xC1
	sta	CRC_P1-CRC_D0,x
	lda	#0x1D
	sta	CRC_P2-CRC_D0,x
	lda	#0xB7
	sta	CRC_P3-CRC_D0,x
	lda	#0x57                     ; WAS: Startwert
	sta	CRC_CTRL-CRC_D0,x
	lda	#0xFF
	sta	,x
	sta	CRC_D1-CRC_D0,x
	sta	CRC_D2-CRC_D0,x
	sta	CRC_D3-CRC_D0,x
	lda	#0x55
	sta	CRC_CTRL-CRC_D0,x
	ldhx	#HAL_KOPF+HAL_K_LAENGE
1$:	lda	,x
	sta	CRC_D3
	aix	#1
	tstx
	bne	2$
	bsr	fuettern_hx
2$:	cphx	*bis
	bne	1$
	lda	CRC_D3
	sta	*crc
	lda	CRC_D2
	sta	*crc+1
	lda	CRC_D1
	sta	*crc+2
	lda	CRC_D0
	sta	*crc+3
	rts

crc_hand:
	ldhx	#0xFFFF
	sthx	*crc
	sthx	*crc+2
	ldhx	#HAL_KOPF+HAL_K_LAENGE
1$:	lda	,x
	eor	*crc+3
	sta	*crc+3
	mov	#8,*hilf
2$:	lsr	*crc
	ror	*crc+1
	ror	*crc+2
	ror	*crc+3
	bcc	3$
	lda	*crc
	eor	#0xED
	sta	*crc
	lda	*crc+1
	eor	#0xB8
	sta	*crc+1
	lda	*crc+2
	eor	#0x83
	sta	*crc+2
	lda	*crc+3
	eor	#0x20
	sta	*crc+3
3$:	dbnz	*hilf,2$
	aix	#1
	tstx
	bne	4$
	bsr	fuettern_hx
4$:	cphx	*bis
	bne	1$
	com	*crc
	com	*crc+1
	com	*crc+2
	com	*crc+3
	rts

fuettern_hx:
	sthx	*warten
	jsr	fuettern
	ldhx	*warten
	rts

; ------------------------------------------------------------------ 8 Byte ab *dat gegen den Flash ab *adr: Z = 1 gleich
; Für die erste Phrase zählt der gemerkte Kopf, im Flash steht sie bis zum ABSCHLUSS leer.
vergleichen:
	ldhx	*adr
	cphx	#HAL_KOPF
	.if GEGENPROBE_L_KENNUNG
	.else
	bne	gleich_hx
	ldhx	#kopf
	.endif
gleich_hx:
	sthx	*warten
	ldhx	*dat
	mov	#8,*hilf
1$:	lda	,x
	aix	#1
	pshx
	pshh
	ldhx	*warten
	cmp	,x
	bne	2$
	aix	#1
	sthx	*warten
	pulh
	pulx
	dbnz	*hilf,1$
	clra                              ; Z = 1
	rts
2$:	ais	#2                        ; lässt Z stehen
	rts

; ------------------------------------------------------------------ Flash. Nur zwei Befehle: 0x06 eine Phrase programmieren, 0x0A einen
; Sektor löschen. Der Code steht nur hier als Direktwert.
; Alte Fehlermerker löschen, sonst startet nichts (RM S. 111)
bereit:	ldhx	#NVM_FCLKDIV
	lda	#0x30
	sta	NVM_FSTAT-NVM_FCLKDIV,x
	rts

; Felder 0 und 1: Befehlscode aus A (nie im RAM), Adresse 23..16 = 0, Adresse 15..0 aus *adr
laden:	clr	NVM_FCCOBIX-NVM_FCLKDIV,x
	clr	NVM_FCCOBLO-NVM_FCLKDIV,x
	sta	NVM_FCCOBHI-NVM_FCLKDIV,x
	lda	#1
	sta	NVM_FCCOBIX-NVM_FCLKDIV,x
	lda	*adr
	sta	NVM_FCCOBHI-NVM_FCLKDIV,x
	lda	*adr+1
	sta	NVM_FCCOBLO-NVM_FCLKDIV,x
	rts

; Phrase ab *adr mit den 8 Byte ab *dat beschreiben und zurücklesen. C = 1: misslungen
programmieren:
	ldhx	*adr
	.if GEGENPROBE_L_LEER
	.else
	mov	#8,*hilf                  ; Sie muss leer sein: Zweimal programmieren überlastet die Zellen (RM S. 94, 97)
1$:	lda	,x
	coma
	bne	nein
	aix	#1
	dbnz	*hilf,1$
	.endif
	bsr	bereit
	lda	#0x06
	bsr	laden
	ldhx	*dat
	lda	#2
2$:	sta	NVM_FCCOBIX
	psha
	lda	,x
	sta	NVM_FCCOBHI               ; Wort 0 oben = niedrigste Adresse (RM Tab. 4-28 S. 97)
	lda	1,x
	sta	NVM_FCCOBLO
	aix	#2
	pula
	inca
	cmp	#6
	bne	2$
	lda	#5
	bsr	starten
	bcs	3$
	.if GEGENPROBE_L_RUECKLESEN
	.else
	ldhx	*adr
	bsr	gleich_hx
	bne	nein
	.endif
	clc
3$:	rts

nein_1:	pula
nein:	sec
	rts

; Sektor ab *adr löschen. C = 1: misslungen
loeschen:
	bsr	bereit
	lda	#0x0A
	bsr	laden
	lda	#1
	; weiter in starten

; Startet den geladenen Befehl. A = letztes geladenes Feld: 1 = löschen, 5 = programmieren.
; Zuerst zurücklesen, was der Controller wirklich ausführen würde: Code, Ziel im Bereich des Programms, Takt, Schutz, LVD.
starten:
	ldhx	#NVM_FCLKDIV              ; Bezug für alle Register des Controllers
	.if GEGENPROBE_L_ZURUECK
	.else
	psha
	clra
	sta	NVM_FCCOBIX-NVM_FCLKDIV,x
	lda	NVM_FCCOBLO-NVM_FCLKDIV,x ; Adresse 23..16
	bne	nein_1
	lda	1,s
	cmp	#5
	beq	1$
	lda	NVM_FCCOBHI-NVM_FCLKDIV,x
	cmp	#0x0A
	bra	2$
1$:	lda	NVM_FCCOBHI-NVM_FCLKDIV,x
	cmp	#0x06
2$:	bne	nein_1
	lda	#1
	sta	NVM_FCCOBIX-NVM_FCLKDIV,x
	lda	NVM_FCCOBHI-NVM_FCLKDIV,x
	cmp	#>HAL_KOPF
	blo	nein_1
	cmp	#>HAL_LADER
	bhs	nein_1
	cmp	*adr
	bne	nein_1
	lda	NVM_FCCOBLO-NVM_FCLKDIV,x
	cmp	*adr+1
	bne	nein_1
	pula
	.endif
	sta	NVM_FCCOBIX-NVM_FCLKDIV,x
	.if GEGENPROBE_L_ZUSTAND
	.else
	lda	,x
	cmp	#LADER_FCLKDIV_IST
	bne	nein
	lda	NVM_FPROT-NVM_FCLKDIV,x
	cmp	#HAL_LADER_FPROT
	bne	nein
	lda	PMC_SPMSC1
	and	#0x14                     ; LVDRE und LVDE
	cmp	#0x14
	bne	nein
	lda	ICS_S
	bit	#0x40                     ; ohne eingerastete FLL stimmt der NVM-Takt nicht
	beq	nein
	.endif
	lda	NVM_FSTAT-NVM_FCLKDIV,x
	and	#0xB0                     ; CCIF, und die Merker des vorigen Befehls sind weg
	cmp	#0x80
	bne	nein
	; Während des Befehls ist der Flash nicht lesbar (RM S. 93): Start und Warten laufen im RAM, jedes Mal frisch dorthin kopiert
	ldhx	#LADER_WARTEN
	sthx	*warten
	clrh
	ldx	#ram_ende-ram_quelle
3$:	lda	ram_quelle-1,x
	sta	ram_code-1,x
	dbnzx	3$
	jsr	ram_code
	lda	NVM_FSTAT
	bit	#0x33                     ; ACCERR, FPVIOL, MGSTAT
	bne	nein
	clc
	rts

ram_quelle:
	lda	#0x80
	sta	NVM_FSTAT                 ; CCIF = 1 startet den Befehl
1$:	.if GEGENPROBE_L_RAM_FUETTERN
	.else
	ldhx	#0xA602
	sthx	WDOG_CNTH
	ldhx	#0xB480
	sthx	WDOG_CNTH
	.endif
	ldhx	*warten
	aix	#-1
	sthx	*warten
	beq	2$
	lda	NVM_FSTAT
	bpl	1$
	rts
	.if GEGENPROBE_L_HAENGER
2$:	rts
	.else
2$:	bra	2$                        ; wird nie fertig: Zurück in den Flash geht es nicht, der Watchdog läuft ab
	.endif
ram_ende:

; ------------------------------------------------------------------ Flash-Einstellungen (RM Tab. 4-5 S. 74, S. 108-116): offen und ungeschützt.
; Ein fester Schutz könnte das Löschen über CNP sperren, geschützt wird nur zur Laufzeit.
	.area LADER_FEST (ABS,CODE)
	.org	0xFF6E
	.db	0xFF,0xFF                 ; NV_FTRIM, NV_ICSTRM: liest niemand
	.db	0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF   ; FF70 Schlüssel, ungenutzt
	.db	0xFF,0xFF,0xFF,0xFF       ; FF78 reserviert, muss 0xFF bleiben
	.db	0xFF                      ; FF7C NV_FPROT   kein Schutz
	.db	0xFF                      ; FF7D NV_EEPROT  kein Schutz
	.db	0xFF                      ; FF7E NV_FOPT    ohne Funktion (RM S. 117)
	.db	0xFE                      ; FF7F NV_FSEC    KEYEN = 11 (aus), SEC = 10 (offen)

; ------------------------------------------------------------------ Tafel, abbild.py trägt den Trimmwert ein
	.org	HAL_LADER_TAFEL
	.db	0xFF,0xFF                 ; ICSTRM, FTRIM
	.db	LADER_VERSION
	.db	0xFF

; ------------------------------------------------------------------ Vektoren (RM S. 122 f.): fest auf die Sprungtabelle im Kopf des Programms
SPRUNG = HAL_KOPF+HAL_K_SPRUNG
	.org	0xFFB0
	.rept	11                        ; FFB0 NVM .. FFC4 SCI2 Fehler
	.dw	SPRUNG+21
	.endm
	.dw	SPRUNG+18                 ; FFC6 SCI1 Senden
	.dw	SPRUNG+15                 ; FFC8 SCI1 Empfang
	.dw	SPRUNG+12                 ; FFCA SCI1 Fehler
	.dw	SPRUNG+9                  ; FFCC SCI0 Senden
	.dw	SPRUNG+6                  ; FFCE SCI0 Empfang
	.dw	SPRUNG+3                  ; FFD0 SCI0 Fehler
	.rept	3                         ; FFD2 ADC, FFD4 ACMP, FFD6 MTIM1
	.dw	SPRUNG+21
	.endm
	.dw	SPRUNG                    ; FFD8 MTIM0
	.rept	18                        ; FFDA FTM0 .. FFFA IRQ und Watchdog, FFFC SWI
	.dw	SPRUNG+21
	.endm
	.dw	_lader_start              ; FFFE Reset
