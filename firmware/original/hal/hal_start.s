; Programmkopf mit Sprungtabelle, Start, sicherer Zustand, Watchdog bedienen, Prüfsummenschleife des MC9S08PA32A.
; In Assembler, weil SDCC weder die Bytefolge von 16-Bit-Zugriffen noch einen Start ohne main() zusagt.
; Es gibt absichtlich kein main(): SDCC würde sonst selbst einen Resetvektor setzen. Resetvektor, alle übrigen Vektoren und die
; Flash-Einstellungen gehören dem Lader (lader/), er kommt nach jedem Reset zuerst dran.
	.module hal_start
	.cs08
	.include "hal_reg.inc"
	.include "hal_konst.inc"
	.include "hal_pins.inc"
	.globl _haupt
	.globl _hal_isr, _hal_falle
	.globl _hal_crc_adr, _hal_crc_bis

; Alle Ports auf den sicheren Pegel, danach die Richtung (RM S. 158: gültiger Pegel vor OE). Ändert nur A.
	.macro	PINS_SICHER
	lda	#HAL_PTA_SICHER
	sta	*PORT_PTAD
	lda	#HAL_PTB_SICHER
	sta	*PORT_PTBD
	lda	#HAL_PTC_SICHER
	sta	*PORT_PTCD
	lda	#HAL_PTD_SICHER
	sta	*PORT_PTDD
	lda	#HAL_PTE_SICHER
	sta	*PORT_PTED
	lda	#HAL_PTF_SICHER
	sta	*PORT_PTFD
	lda	#HAL_PTG_SICHER
	sta	*PORT_PTGD
	lda	#HAL_PTH_SICHER
	sta	*PORT_PTHD
	lda	#HAL_PTA_AUS
	sta	PORT_PTAOE
	lda	#HAL_PTB_AUS
	sta	PORT_PTBOE
	lda	#HAL_PTC_AUS
	sta	PORT_PTCOE
	lda	#HAL_PTD_AUS
	sta	PORT_PTDOE
	lda	#HAL_PTE_AUS
	sta	PORT_PTEOE
	lda	#HAL_PTF_AUS
	sta	PORT_PTFOE
	lda	#HAL_PTG_AUS
	sta	PORT_PTGOE
	lda	#HAL_PTH_AUS
	sta	PORT_PTHOE
	.endm

	.area CS_hal_start (CODE)

; ------------------------------------------------------------------ Start, gerufen nur vom Lader
; Der Lader hat Watchdog und SOPT1 gestellt. Beide sind bis zum nächsten Reset gesperrt: hier steht kein Schreibzugriff darauf, haupt()
; prüft sie. Er übergibt mit ICS_C2 = 0x20, gesperrten Interrupts und frisch bedientem Watchdog, SRS und Merker unberührt.
_hal_start::
	sei
	; ICS_C2 steht nur nach einem Reset auf 0x20 (RM S. 217), im Betrieb auf 0. Ein Irrläufer, der hier ankommt, würde sonst das alte SRS
	; als „Netz-Ein“ deuten und die Maschine einschalten.
	.if GEGENPROBE_EINTRITT
	.else
	lda	ICS_C2
	cmp	#HAL_ICS_C2_RESET
	beq	8$
	lda	#HAL_G_EINTRITT
	jmp	_hal_sicher
8$:
	.endif
	ldhx	#HAL_STAPEL_OBEN+1
	txs
	; 1. Lasten aus. Das tat schon der Lader, hier steht die zweite Absicherung
	.if GEGENPROBE_RICHTUNG_ZUERST
	lda	#HAL_PTB_AUS
	sta	PORT_PTBOE
	.endif
	PINS_SICHER
	; 2. RAM löschen, Stapel und Stapelwächter mit Muster füllen. Die Merker darüber bleiben stehen.
	ldhx	#HAL_RAM_ANFANG
1$:	clr	,x
	aix	#1
	cphx	#HAL_WAECHTER
	bne	1$
	lda	#HAL_STAPELMUSTER
2$:	sta	,x
	aix	#1
	cphx	#HAL_STAPEL_OBEN+1
	bne	2$
	jsr	_haupt
	lda	#HAL_G_ENDE
	bra	_hal_sicher

; ------------------------------------------------------------------ Sicherer Zustand: void hal_sicher(uint8_t grund)
; Kehrt nie zurück. Lasten aus, Interrupts aus, Watchdog wird nicht mehr bedient: Reset nach höchstens 60 ms.
; Danach sind die Pins hochohmig, der Start meldet Ursache 3, und der Kern bleibt mit F20 aus.
; Benutzt keinen Stapel, denn der kann die Ursache sein.
_hal_sicher::
	sei
	tax
	PINS_SICHER
	stx	HAL_M_GRUND
	stx	HAL_M_LETZTER
	txa
	coma
	sta	HAL_M_GRUND_N
	lda	HAL_M_ZAHL
	inca
	beq	1$                        ; bei 255 stehen bleiben
	sta	HAL_M_ZAHL
1$:	PINS_SICHER
	.if GEGENPROBE_SICHER_FUETTERT
	bsr	_hal_wdog_fuettern
	sei
	.endif
	bra	1$

; ------------------------------------------------------------------ Watchdog bedienen: void hal_wdog_fuettern(void)
; 0xA602, dann 0xB480 binnen 16 Bustakten, ohne Interrupt dazwischen (RM S. 598 f.). Einzige Stelle im Programm.
_hal_wdog_fuettern::
	tpa
	sei
	ldhx	#0xA602
	sthx	WDOG_CNTH
	ldhx	#0xB480
	.if GEGENPROBE_WDOG_LANGSAM    ; 10 Takte in 4 Byte: Mehr Platz hat das Programm nicht
	pshh
	pulh
	pshh
	pulh
	.endif
	sthx	WDOG_CNTH
	tap
	rts

; ------------------------------------------------------------------ Pause: void hal_pause(uint16_t n), 8 Bustakte je Schritt
; SDCC übergibt n in X:A
_hal_pause::
	pshx
	pulh
	tax
1$:	aix	#-1
	cphx	#0
	bne	1$
	rts

; ------------------------------------------------------------------ Prüfsumme: void hal_crc_stueck(void)
; Byte von hal_crc_adr bis vor hal_crc_bis in den CRC-Baustein, danach ist hal_crc_adr = hal_crc_bis. 18 Bustakte je Byte.
_hal_crc_stueck::
	ldhx	_hal_crc_adr
1$:	lda	,x
	sta	CRC_D3
	aix	#1
	cphx	_hal_crc_bis
	bne	1$
	sthx	_hal_crc_adr
	rts

; ------------------------------------------------------------------ Tafel: Werte, die erst nach dem Binden feststehen. abbild.py trägt sie ein.
	.area KS_hal_start (CODE)
_hal_tafel::
	.db	0xFF                      ; ICSTRM, 0xFF = nicht abgeglichen
	.db	0xFF                      ; FTRIM
	.db	0x00,0x00                 ; Ausgleich der Prüfsumme
	.rept	HAL_BLOECKE               ; eigene Codeblöcke: Anfang, erstes Byte dahinter. 0 = Ende der Liste
	.dw	0x0000,0x0000
	.endm

; ------------------------------------------------------------------ Programmkopf (HAL_K_*), ab 0x8000. Alle Zahlen mit dem höchsten Byte zuerst
; CRC-32, Länge und Version trägt abbild.py ein. Der Lader springt nur, wenn Kennung, Länge, Aufbau und CRC-32 stimmen.
; Die Vektoren im Lader zeigen fest auf die Sprungtabelle: benutzte führen zum Verteiler, alle übrigen in die Auffangroutine (hal_isr.s).
	.area KOPF (ABS,CODE)
	.org	HAL_KOPF
	.ascii	"R58H"
	.dw	0,0                       ; CRC-32
	.dw	0                         ; Länge
	.dw	0                         ; Version
	.dw	_hal_start
	.dw	1                         ; Aufbau
	jmp	_hal_isr                  ; FFD8 MTIM0
	jmp	_hal_isr                  ; FFD0 SCI0 Fehler
	jmp	_hal_isr                  ; FFCE SCI0 Empfang
	jmp	_hal_isr                  ; FFCC SCI0 Senden
	jmp	_hal_isr                  ; FFCA SCI1 Fehler
	jmp	_hal_isr                  ; FFC8 SCI1 Empfang
	jmp	_hal_isr                  ; FFC6 SCI1 Senden
	jmp	_hal_falle                ; alle übrigen, auch SWI
