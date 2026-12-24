; Antworten auf der blauen Ader und Neustart. Benutzen Programm und Lader.
; Pin 28 (PTC6) ist bei RE = 0 ein gewöhnlicher Ausgang (RM S. 391). Er zieht nur nach unten, high macht der Widerstand auf der Z1.
	.module st_leitung
	.cs08
	.globl _st_sende, _st_ruhe, _st_neustart

PORT_PTCD	= 0x0002
PORT_PTCOE	= 0x30B2
WDOG_CNTH	= 0x3032
ST_M_GRUND	= 0x0838

	.area CSEG (CODE)
; Zeichen in A. Ein Bit dauert 1667 Bustakte = 104,2 us bei 16 MHz. PTC6 liegt auf 0, geschaltet wird nur die Richtung.
_st_sende::
	psha
	mov	#0,*PORT_PTCD
	ldx	#10			; Start, 8 Bit, Stopp
	clc				; Startbit
1$:	lda	#0x40			; 2  Ausgang = 0
	bcc	2$			; 3
	clra				; 1  Eingang = high
2$:	sta	PORT_PTCOE		; 4
	lda	#204			; 2
3$:	dbnza	3$			; 816
	lda	#204			; 2
4$:	dbnza	4$			; 816
	brn	4$			; 3
	sec				; 1  von oben rückt die 1 des Stoppbits nach
	ror	1,s			; 6
	dbnzx	1$			; 4
	pula
	clra
	sta	PORT_PTCOE
	rts

_st_ruhe::
	ldhx	#4000			; 2 ms: 8 Takte je Runde
1$:	aix	#-1
	cphx	#0
	bne	1$
	rts

; Grund in A. Ein unerlaubter Wert im Watchdog löst sofort den Reset aus (RM S. 526)
_st_neustart::
	sei
	sta	ST_M_GRUND
	coma
	sta	ST_M_GRUND+1
	clra
	sta	WDOG_CNTH
	sta	WDOG_CNTH
1$:	bra	1$
