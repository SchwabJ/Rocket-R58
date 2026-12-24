; Lader des Shot-Timers, Bereich 0xF800..0xFFFF: Start nach jedem Reset und die beiden Flash-Befehle. Der Rest steht in lader.c.
	.module lader_s
	.cs08
	.globl _lader_haupt, _fl_adr, _fl_dat, _fl_ram
	.globl _lader_start, _lader_falle, _st_wdog, _lader_springe, _st_loesche, _st_schreibe
	.globl _zahl, _gleich, _leer, _gleich_PARM_2, _gleich_PARM_3

SYS_SOPT1	= 0x3004
NVM_FCCOBIX	= 0x3022
NVM_FSTAT	= 0x3026
NVM_FCCOBHI	= 0x302A
NVM_FCCOBLO	= 0x302B
WDOG_CS1	= 0x3030
WDOG_CS2	= 0x3031
WDOG_CNTH	= 0x3032
WDOG_TOVALH	= 0x3034
ICS_C2		= 0x3039
PROGRAMM	= 0xC000
RAM_ANFANG	= 0x0040
RAM_ENDE	= 0x0838		; darüber stehen die Merker (st_fest.h)
FRIST		= 500			; ms, Takt ist der eigene 1-kHz-Oszillator des Watchdogs

	.area DSEG (PAG)
_gleich_PARM_2::	.ds 2
_gleich_PARM_3::	.ds 1
merke:	.ds 2

	.area CSEG (CODE)
_lader_start::
	sei
	ldhx	#RAM_ENDE
	txs
	lda	ICS_C2			; nur nach einem echten Reset steht hier 0x20 (RM S. 195)
	cmp	#0x20
	bne	_lader_falle		; Irrläufer aus dem Programm: Der Watchdog startet neu
	; Binnen 128 Bustakten nach dem Reset, danach nicht mehr änderbar (RM S. 522). Gilt auch für das Programm
	ldhx	#FRIST
	sthx	WDOG_TOVALH
	lda	#0x01			; 1 kHz, kein Vorteiler, kein Fenster
	sta	WDOG_CS2
	lda	#0x80
	sta	WDOG_CS1
	lda	#0x0C			; Reset- und BKGD-Pin bleiben, I²C an PTA3/PTA2 (RM S. 137), nur einmal schreibbar
	sta	SYS_SOPT1
	ldhx	#RAM_ANFANG
1$:	clr	,x
	aix	#1
	cphx	#RAM_ENDE
	bne	1$
	jsr	_lader_haupt
; Alle ungenutzten Vektoren zeigen hierher
_lader_falle::
	sei
2$:	bra	2$

_st_wdog::
	ldhx	#0xA602			; 0xA602, dann 0xB480 binnen 16 Bustakten (RM S. 526)
	sthx	WDOG_CNTH
	ldhx	#0xB480
	sthx	WDOG_CNTH
	rts

_lader_springe::
	ldhx	PROGRAMM+16
	jmp	,x

; ------------------------------------------------------------------ Kleine Helfer. SDCC braucht dafür das Dreifache an Platz
_zahl::
	pshx
	pulh
	tax
	lda	1,x
	ldx	,x
	rts

_gleich::
	pshx
	pulh
	tax
1$:	lda	,x
	aix	#1
	sthx	*merke
	ldhx	*_gleich_PARM_2
	cmp	,x
	bne	nein
	aix	#1
	sthx	*_gleich_PARM_2
	ldhx	*merke
	dbnz	*_gleich_PARM_3,1$
ja:	lda	#1
	rts

_leer::
	pshx
	pulh
	tax
	mov	#8,*_gleich_PARM_3
1$:	lda	,x
	inca
	bne	nein
	aix	#1
	dbnz	*_gleich_PARM_3,1$
	bra	ja
nein:	clra
	rts

; ------------------------------------------------------------------ Flash (RM S. 73 ff.). Nur 0x0A „Sektor löschen“ und 0x06 „8 Byte
; schreiben“, beide mit fl_adr im Bereich des Programms. Rückgabe A: 0 = gut. Den Lader selbst schützt dazu FPROT.
_st_loesche::
	lda	#0x0A
	bsr	laden
	bne	schlecht
	bra	starten

_st_schreibe::
	lda	#0x06
	bsr	laden
	bne	schlecht
	ldhx	_fl_dat
	lda	#2
1$:	sta	NVM_FCCOBIX
	psha
	lda	,x
	sta	NVM_FCCOBHI		; Wort 0 oben = niedrigste Adresse (RM S. 89)
	lda	1,x
	sta	NVM_FCCOBLO
	aix	#2
	pula
	inca
	cmp	#6
	bne	1$
; Während des Befehls ist der Flash nicht lesbar: Start und Warten laufen im RAM
starten:
	clrh
	ldx	#ram_ende-ram_quelle
1$:	lda	ram_quelle-1,x
	sta	_fl_ram-1,x
	dbnzx	1$
	jsr	_fl_ram
	lda	NVM_FSTAT
	and	#0x33			; ACCERR, FPVIOL, MGSTAT
	rts
schlecht:
	lda	#1
	rts

; Befehl aus A und fl_adr in die Felder 0 und 1. Z = 1: gut
laden:
	psha
	lda	_fl_adr
	cmp	#0xC0
	blo	1$
	cmp	#0xF8
	bhs	1$
	lda	#0x30
	sta	NVM_FSTAT		; alte Fehler löschen, sonst startet nichts
	clra
	sta	NVM_FCCOBIX
	sta	NVM_FCCOBLO
	pula
	sta	NVM_FCCOBHI
	lda	#1
	sta	NVM_FCCOBIX
	lda	_fl_adr
	sta	NVM_FCCOBHI
	lda	_fl_adr+1
	sta	NVM_FCCOBLO
	clra
	rts
1$:	pula
	lda	#1
	rts

ram_quelle:
	lda	#0x80
	sta	NVM_FSTAT		; CCIF = 1 startet den Befehl
1$:	lda	NVM_FSTAT		; wird er nie fertig, läuft der Watchdog ab
	bpl	1$
	rts
ram_ende:
