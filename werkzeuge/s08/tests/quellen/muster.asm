; Handgeschriebene Muster, wie sie andere Compiler als SDCC erzeugen (Kandidat CodeWarrior).
; Jedes Muster hat ein feststehendes Ergebnis, siehe test_verfolgen.py und test_auswertung.py.
	.hcs08
	.area CODE (ABS)
	.org 0x8000
start:	ldhx	#0x1040
	txs
	lda	#0x0c
	sta	0x3004
; Richtungsregister ueber H:X
	ldhx	#0x30b3
	lda	,x
	ora	#0x30
	sta	,x
; dasselbe mit Versatz und AIX: PTBOE, dann PTBIE (Versatz 8)
	ldhx	#0x30b0
	aix	#1
	lda	#0x20
	sta	,x
	lda	#0x40
	sta	8,x
; Bitbefehle in der Direct Page
	bset	#5,*0x01
	bclr	#4,*0x03
; 16 Bit auf ein Registerpaar
	ldhx	#0x000a
	sthx	0x3080
	lda	#0x2c
	sta	0x3083
; Funktion mit Uebergabe in A
	lda	#0x04
	jsr	adc_an
	lda	#0x0b
	jsr	adc_an
	bsr	tausch
	jmp	haupt

adc_an:	sta	*0x10
	rts

; Ausgang umschalten: EOR auf PTD4
tausch:	lda	*0x03
	eor	#0x10
	sta	*0x03
	rts

; Verteiler 1: Ruecksprungadresse vom Stapel, dahinter Anzahl und 8-Bit-Versatz ab Tabellenanfang
vert1:	pulh
	pulx
	cmp	,x
	blo	v1a
	lda	,x		; zu gross: letzter Eintrag ist der Vorgabezweig
v1a:	pshx
	pshh
	inca
	add	2,s
	sta	2,s
	clra
	adc	1,s
	sta	1,s
	pulh
	pulx
	pshx
	pshh
	lda	,x		; Versatz ab dem Eintrag selbst
	add	2,s
	sta	2,s
	clra
	adc	1,s
	sta	1,s
	rts

; Verteiler 2: Suche, dahinter Paare (Wert, Zieladresse), Ende mit Wert 0xff
vert2:	tsx
	ldhx	,x
v2a:	cmp	,x
	beq	v2b
	psha
	lda	,x
	cmp	#0xff
	pula
	beq	v2b
	aix	#3
	bra	v2a
v2b:	ldhx	1,x
	ais	#2
	jmp	,x

; Parameter hinter dem Aufruf: zwei Byte, Rueckkehr dahinter
param:	tsx
	ldhx	,x
	lda	,x
	sta	0x0200
	lda	1,x
	sta	0x0201
	lda	2,s
	add	#2
	sta	2,s
	lda	1,s
	adc	#0
	sta	1,s
	rts

; Funktion mit Argument auf dem Stapel, holt KEINE Ruecksprungadresse
stapel:	lda	3,s
	sta	0x0210
	rts

; Lokale Variablen ueber TSX: kein unbekannter Zeiger
lokal:	ais	#-2
	tsx
	clr	,x
	sta	1,x
	aix	#1
	inc	,x
	ais	#2
	rts

; Rahmen Byte fuer Byte ueber eine Sendefunktion, Laenge und Datenbyte berechnet
putc:	brclr	#7,*0x05,putc
	sta	0x3087
	rts
melde:	lda	#0x5a
	jsr	putc
	lda	#0xa5
	jsr	putc
	lda	0x0290
	jsr	putc
	lda	#0x82
	jsr	putc
	lda	#0x10
	jsr	putc
	lda	#0x15
	jsr	putc
	lda	0x0291
	jsr	putc
; Rahmen direkt ins Datenregister
	lda	#0x5a
	sta	0x3087
	lda	#0xa5
	sta	0x3087
	lda	#0x05
	sta	0x3087
	lda	#0x82
	sta	0x3087
	lda	#0x30
	sta	0x3087
	lda	#0x01
	sta	0x3087
	rts
seite:	sta	0x02a0
	rts

haupt:	lda	0x0220
	jsr	lokal
	jsr	melde
	lda	#54		; Fehlerseite als Argument
	jsr	seite
	ldhx	#0x5a01		; Seitenwechsel als Argument in H:X
	jsr	seite
	lda	0x0220
	jsr	vert1
	.db	4
	.db	z10-.,z11-.,z12-.,z13-.,z14-.
z10:	bset	#0,*0x02
	bra	h2
z11:	bset	#1,*0x02
	bra	h2
z12:	bset	#2,*0x02
	bra	h2
z13:	bset	#3,*0x02
	bra	h2
z14:	nop
h2:	lda	0x0221
	jsr	vert2
	.db	0x05
	.dw	z20
	.db	0x5a
	.dw	z21
	.db	0xff
	.dw	z22
z20:	lda	#0x12
	sta	0x0230
	bra	h3
z21:	lda	#0x34
	sta	0x0230
	bra	h3
z22:	clr	*0x05
h3:	jsr	param
	.db	0x9e,0xac		; waere als Befehl ungueltig
	lda	#7
	psha
	jsr	stapel
	ais	#1
; Adresstabelle mit Bereichspruefung
	lda	0x0222
	cmp	#3
	bhs	h4
	lsla
	tax
	clrh
	ldhx	adrtab,x
	jmp	,x
a0:	bset	#4,*0x02
	bra	h4
a1:	bset	#5,*0x02
	bra	h4
a2:	bset	#6,*0x02
h4:
; Reihe von JMP, Schrittweite 3
	ldx	0x0223
	cpx	#2
	bhi	h5
	lda	#3
	mul
	tax
	clrh
	jmp	reihe,x
reihe:	jmp	r0
	jmp	r1
	jmp	r2
r0:	bset	#7,*0x02
	bra	h5
r1:	bclr	#7,*0x02
	bra	h5
r2:	nop
h5:
; Zeiger aus dem RAM: Ziel bleibt offen
	ldhx	0x0240
	jsr	,x
; Index unbekannt, Basis im Registerbereich
	ldhx	0x0242
	sta	0x30f0,x
; 32-Bit-Zahl 298.15 als Gleitkomma
	ldhx	#0x4395
	sthx	0x0250
	ldhx	#0x1333
	sthx	0x0252
; Rahmenkopf und Vergleich
	lda	0x0260
	cbeqa	#0x5a,h6
	bra	h7
h6:	lda	0x0261
	cmp	#0xa5
	bne	h7
	ldhx	#0x1103
	sthx	0x0270
h7:	ldhx	0x0280
	cphx	#1800
	blo	h8
	bset	#0,*0x07
h8:	ldhx	0x0282
	cphx	#500		; Shot-Seite, 5 s in 10 ms
	jmp	haupt

adrtab:	.dw	a0,a1,a2
text:	.ascii	"ROCKET? NEIN, MUSTER"
	.db	0
; nie direkt gerufen, nur als Zeiger denkbar
frei:	lda	#0x55
	sta	0x0290
	ldhx	#0x1234
	sthx	0x0292
	rts
isr:	rti
	.org	0xffd8
	.dw	isr
	.org	0xfffe
	.dw	start
