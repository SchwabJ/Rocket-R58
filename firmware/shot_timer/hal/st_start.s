; Start des Programms. Der Lader springt hierher, nachdem er Watchdog, Takt und die nur einmal schreibbaren Register gestellt hat.
; Die Startadresse steht im Kopf des Programms (werkzeuge/abbild.py), die Vektoren gehören dem Lader.
	.module st_start
	.cs08
	.globl _st_haupt
	.globl _st_start, _st_falle, _st_wdog

WDOG_CNTH	= 0x3032
RAM_ANFANG	= 0x0040
RAM_ENDE	= 0x0838		; darüber stehen die Merker für den Lader (st_fest.h)

	.area CSEG (CODE)
_st_start::
	sei
	ldhx	#RAM_ENDE
	txs
	ldhx	#RAM_ANFANG
1$:	clr	,x
	aix	#1
	cphx	#RAM_ENDE
	bne	1$
	jsr	_st_haupt
_st_falle::
	sei
2$:	bra	2$			; der Watchdog startet neu

; 0xA602, dann 0xB480 binnen 16 Bustakten (RM S. 521)
_st_wdog::
	ldhx	#0xA602
	sthx	WDOG_CNTH
	ldhx	#0xB480
	sthx	WDOG_CNTH
	rts
