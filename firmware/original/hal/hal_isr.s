; Verteiler für alle benutzten Interrupts. In Assembler: nur eigene Variablen, keine SDCC-Hilfsfunktion (deren feste Adressen gehören dem
; Hauptprogramm), feste Stapeltiefe von 6 Byte (5 vom Chip, 1 für H).
; Er sieht nur auf die Merker, nie auf den Vektor: Auf dem Chip können sich mehrere Vektoren des Originals ein Ziel teilen.
; Reihenfolge: MTIM0, Empfang Display (SCI0), Empfang ESP (SCI1), Senden Display, Senden ESP. Empfang vor Senden, weil nur dort ein Byte
; verloren gehen kann. Je Aufruf wird eine Quelle bedient, die nächste meldet sich nach RTI sofort wieder. Keine kann die anderen
; aushungern: Jeder Merker einer SCI braucht ein neues Zeichen, also mindestens eine Zeichenzeit (1600 Bustakte, RM S. 428-431).
; Erst wenn keine Quelle zuständig ist, gilt der Interrupt als unbekannt: sicherer Zustand.
	.module hal_isr
	.cs08
	.include "hal_reg.inc"
	.include "hal_konst.inc"
	.include "hal_pins.inc"
	.globl _hal_sicher
	.globl _hal_ms, _hal_schlag
	.globl _hal_rx, _hal_rx_s, _hal_rx_l, _hal_uart_fehler
	.globl _hal_tx, _hal_tx_s, _hal_tx_l
	.globl _hal_anz_rx, _hal_anz_rx_s, _hal_anz_rx_l, _hal_anz_fehler
	.globl _hal_anz_tx, _hal_anz_tx_s, _hal_anz_tx_l

; Empfang und Empfangsfehler einer SCI: S1 lesen, dann D lesen löscht alle Merker (RM S. 420 f.)
	.macro	EMPFANG s1, d, ring, schreib, lies, fehler, weiter, ?stoer, ?voll
	lda	s1
	bit	#0x2F                     ; RDRF, OR, NF, FE, PF
	beq	weiter
	bit	#0x0F
	bne	stoer
	clrh
	ldx	schreib
	lda	d
	sta	ring,x
	incx
	cpx	lies
	beq	voll                      ; Puffer voll: Byte verwerfen, die Prüfsumme des Rahmens merkt es
	stx	schreib
	pulh
	rti
stoer:
	.if GEGENPROBE_ISR_STOERUNG
	.else
	lda	d                         ; gestörtes Byte verwerfen. Ohne dieses Lesen bliebe der Merker stehen und mit ihm der Interrupt
	.endif
voll:	ldhx	#fehler
	inc	,x
	pulh
	rti
	.endm

; Senden einer SCI. TDRE steht im Leerlauf immer: Nur mit TIE ist es ein Interrupt
	.macro	SENDEN s1, c2, d, ring, schreib, lies, weiter, ?leer
	.if GEGENPROBE_ISR_TIE
	.else
	lda	c2
	bpl	weiter
	.endif
	lda	s1                        ; TDRE lesen, dann D schreiben löscht TDRE
	bpl	weiter
	clrh
	ldx	lies
	cpx	schreib
	beq	leer
	lda	ring,x
	sta	d
	incx
	stx	lies
	pulh
	rti
leer:	lda	#HAL_SCI_C2_EIN           ; leer: Sendeinterrupt aus
	sta	c2
	pulh
	rti
	.endm

	.area CS_hal_isr (CODE)
_hal_isr::
	pshh
	lda	*MTIM0_SC
	coma
	bit	#0xC0                     ; TOF und TOIE
	bne	empfang_anz

; MTIM0, alle 1 ms: zählt die Zeit zweimal, damit ein verfälschter Zähler im RAM auffällt
	lda	#HAL_MTIM_SC              ; TOF ist gelesen, jetzt 0 schreiben (RM S. 396)
	sta	*MTIM0_SC
	ldhx	#_hal_schlag
	inc	,x
	ldhx	#_hal_ms+3
	inc	,x
	bne	1$
	aix	#-1
	inc	,x
	bne	1$
	aix	#-1
	inc	,x
	bne	1$
	aix	#-1
	inc	,x
1$:	pulh
	rti

empfang_anz:
	EMPFANG	SCI0_S1, SCI0_D, _hal_anz_rx, _hal_anz_rx_s, _hal_anz_rx_l, _hal_anz_fehler, empfang_esp
empfang_esp:
	EMPFANG	SCI1_S1, SCI1_D, _hal_rx, _hal_rx_s, _hal_rx_l, _hal_uart_fehler, senden_anz
senden_anz:
	.if GEGENPROBE_ISR_KETTE
	SENDEN	SCI0_S1, SCI0_C2, SCI0_D, _hal_anz_tx, _hal_anz_tx_s, _hal_anz_tx_l, _hal_falle
	.else
	SENDEN	SCI0_S1, SCI0_C2, SCI0_D, _hal_anz_tx, _hal_anz_tx_s, _hal_anz_tx_l, senden_esp
	.endif
senden_esp:
	SENDEN	SCI1_S1, SCI1_C2, SCI1_D, _hal_tx, _hal_tx_s, _hal_tx_l, _hal_falle

; Auffangroutine, auch das Ziel aller unbenutzten Vektoren
_hal_falle::
	lda	#HAL_G_VEKTOR
	jmp	_hal_sicher
