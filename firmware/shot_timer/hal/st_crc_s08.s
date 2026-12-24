; CRC-16/CCITT-FALSE für den Chip, rechnet dasselbe wie gemeinsam/st_crc.c (test/s08_lauf.c vergleicht). Byteweise ohne Tabelle:
;   x = oben ^ Byte, x ^= x >> 4, oben = unten ^ x << 4 ^ x >> 3, unten = x << 5 ^ x
; Rund 80 Takte je Byte. Die Ablage liegt in der Zero Page, so kommt jedes Speichermodell von SDCC daran.
	.module st_crc_s08
	.cs08
	.globl _st_crc_weiter, _st_crc
	.globl _st_crc_weiter_PARM_2, _st_crc_weiter_PARM_3, _st_crc_PARM_2

	.area DSEG (PAG)
_st_crc_weiter_PARM_2::	.ds 2		; Daten
_st_crc_weiter_PARM_3::
_st_crc_PARM_2::	.ds 2		; Länge
oben:	.ds 1
unten:	.ds 1
x_:	.ds 1

	.area CSEG (CODE)
; uint16_t st_crc(daten in X:A, Länge)
_st_crc::
	stx	*_st_crc_weiter_PARM_2
	sta	*_st_crc_weiter_PARM_2+1
	lda	#0xFF
	tax
; uint16_t st_crc_weiter(c in X:A, Daten, Länge), Ergebnis in X:A
_st_crc_weiter::
	stx	*oben
	sta	*unten
1$:	ldhx	*_st_crc_weiter_PARM_3
	beq	2$
	aix	#-1
	sthx	*_st_crc_weiter_PARM_3
	ldhx	*_st_crc_weiter_PARM_2
	lda	,x
	aix	#1
	sthx	*_st_crc_weiter_PARM_2
	eor	*oben
	sta	*x_
	nsa
	and	#0x0F
	eor	*x_
	sta	*x_
	nsa
	and	#0xF0
	psha
	eor	*unten
	sta	*oben
	lda	*x_
	lsra
	lsra
	lsra
	eor	*oben
	sta	*oben
	pula
	asla
	eor	*x_
	sta	*unten
	bra	1$
2$:	ldx	*oben
	lda	*unten
	rts
