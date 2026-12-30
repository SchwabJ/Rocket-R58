// Multiplizieren und Dividieren mit 16 und 32 Bit, anstelle der Bibliothek von SDCC. Dort sind es übersetzte C-Funktionen, zusammen 1051 Byte
// Flash und 20 Byte Zero Page. Hier teilen sie sich Parameter, Zwischenwerte und Vorzeichenregel: 311 und 4 Byte.
// Die Namen und die Übergabe schreibt SDCC vor: 16 Bit in X:A und _PARM_2, 32 Bit in _PARM_1 und _PARM_2 (höchstes Byte zuerst). Zurück
// kommt X:A, dazu ret2 und ret3. Ergebnisse wie die Bibliothek, auch bei Überlauf (-32768 / -1 = -32768) und bei Division durch 0: alle
// Bits 1, mit Vorzeichen bei negativem Dividenden 1. Nur der Rest bei Divisor 0 weicht ab: Hier kommt der Dividend, die Bibliothek käme
// nie zurück. Nur für die Hauptschleife. Interrupts rechnen nicht. Der Host-Test übersetzt diese Datei leer.
// Dazu or_crc16(): Sie läuft für jedes Byte in beide Richtungen und füllt den längsten Takt. Rechnung wie die C-Fassung in or_protokoll.c.
#ifdef __SDCC
#pragma codeseg CSEG   // wie die Bibliothek: Der Bereich heißt in beiden Bauten gleich, so darf der Assembler ihn verlassen und zurückkehren
void or_rechnen(void) __naked
{
    __asm
    .globl ___SDCC_hc08_ret2, ___SDCC_hc08_ret3
    .globl __mulint, __mulint_PARM_2
    .globl __mullong, __mullong_PARM_1, __mullong_PARM_2
    .globl __divulong, __divulong_PARM_1, __divulong_PARM_2
    .globl __divslong, __divslong_PARM_1, __divslong_PARM_2
    .globl __divuint, __divuint_PARM_2, __moduint, __moduint_PARM_2
    .globl __divsint, __divsint_PARM_2
    .globl _or_crc16, _or_crc16_PARM_2

    .area DSEG (PAG)
rq:                             ; Ergebnis, höchstes Byte zuerst
___SDCC_hc08_ret3: .ds 1
___SDCC_hc08_ret2: .ds 1
    .ds 2
    .area OSEG (OVR,PAG)
rm: .ds 4                       ; Rest. Beim Multiplizieren: Byte des Faktors, Übertrag, Platz
rn: .ds 1                       ; Schritte
rs: .ds 1                       ; Bit 7 = Ergebnis negativ
    .area XSEG
__mullong_PARM_1:
__divulong_PARM_1:
__divslong_PARM_1:
ra: .ds 4
__mullong_PARM_2:
__divulong_PARM_2:
__divslong_PARM_2:
__divuint_PARM_2:
__moduint_PARM_2:
__divsint_PARM_2:
__mulint_PARM_2:
rb: .ds 4
_or_crc16_PARM_2: .ds 1
    .area CSEG (CODE)

; X:A = CRC. x = oberes Byte ^ b, x ^= x >> 4. Zurück: X = unteres Byte ^ x << 4 ^ x >> 3, A = x << 5 ^ x
_or_crc16:
    sta *rm
    txa
    eor _or_crc16_PARM_2
    sta *rn
    nsa
    and #0x0f
    eor *rn
    sta *rn
    lsra
    lsra
    lsra
    eor *rm
    sta *rm
    lda *rn
    nsa
    and #0xf0
    tax
    eor *rm
    sta *rm
    txa
    lsla
    eor *rn
    ldx *rm
    rts

; Produkt = Summe aus a mal Byte von b, höchstes zuerst, dazwischen je 8 Bit nach links
__mullong:
    clrh
    clrx
    sthx *rq
    sthx *(rq + 2)
1$: stx *(rm + 2)
    mov *(rq + 1),*rq
    mov *(rq + 2),*(rq + 1)
    mov *(rq + 3),*(rq + 2)
    clr *(rq + 3)
    clr *(rm + 1)
    lda rb,x
    beq 4$
    sta *rm
    ldx #4
2$: pshx
    lda ra-1,x
    ldx *rm
    mul
    add *(rm + 1)
    bcc 3$
    incx
3$: stx *(rm + 1)
    pulx
    add *(rq - 1),x
    sta *(rq - 1),x
    bcc 5$
    inc *(rm + 1)
5$: dbnzx 2$
4$: ldx *(rm + 2)
    incx
    cpx #4
    bne 1$
    bra rfertig

; Vorzeichen merken, mit Beträgen rechnen
__divslong:
    lda ra
    eor rb
    sta *rs
    lda ra
    bpl 11$
    ldhx #(ra + 3)
    bsr rneg32
11$: lda rb
    bpl 12$
    ldhx #(rb + 3)
    bsr rneg32
12$: bsr __divulong
    brclr #7,*rs,rfertig
    ldhx #(rq + 3)
    bsr rneg32
    bra rfertig

; 4 Byte negativ, H:X zeigt auf das letzte
rneg32:
    mov #4,*rn
    clc
81$: clra
    sbc ,x
    sta ,x
    aix #-1
    dbnz *rn,81$
    rts

; Schriftlich, Bit für Bit
__divulong:
    clrh
    ldx #4
21$: lda ra-1,x
    sta *(rq - 1),x
    clr *(rm - 1),x
    dbnzx 21$
    mov #32,*rn
22$: lsl *(rq + 3)
    rol *(rq + 2)
    rol *(rq + 1)
    rol *rq
    rol *(rm + 3)
    rol *(rm + 2)
    rol *(rm + 1)
    rol *rm
    ldx #4
    clc
23$: lda *(rm - 1),x
    sbc rb-1,x
    dbnzx 23$
    bcs 25$
    ldx #4
24$: lda *(rm - 1),x
    sbc rb-1,x
    sta *(rm - 1),x
    dbnzx 24$
    inc *(rq + 3)
25$: dbnz *rn,22$
rfertig:
    ldx *(rq + 2)
    lda *(rq + 3)
    rts

__divsint:
    psha
    pshx
    txa
    eor rb
    sta *rs
    lda (rb + 1)
    ldx rb
    bpl 31$
    bsr rneg16
31$: sta (rb + 1)
    stx rb
    pulx
    pula
    tstx
    bpl 32$
    bsr rneg16
32$: bsr __divuint
    brclr #7,*rs,rzurueck
rneg16:
    comx                       ; X:A negativ
    nega
    bcs rzurueck
    incx
rzurueck:
    rts

__divuint:
    stx *(rq + 2)
    sta *(rq + 3)
    clrh
    clrx
    sthx *(rm + 2)
    mov #16,*rn
41$: lsl *(rq + 3)
    rol *(rq + 2)
    rol *(rm + 3)
    rol *(rm + 2)
    ldhx *(rm + 2)
    cphx rb
    bcs 42$
    lda *(rm + 3)
    sub (rb + 1)
    sta *(rm + 3)
    lda *(rm + 2)
    sbc rb
    sta *(rm + 2)
    inc *(rq + 3)
42$: dbnz *rn,41$
    bra rfertig

__moduint:
    bsr __divuint
    ldx *(rm + 2)
    lda *(rm + 3)
    rts

__mulint:
    stx *(rq + 2)
    sta *(rq + 3)
    ldx (rb + 1)
    mul
    stx *rm
    sta *(rm + 1)
    lda *(rq + 2)
    ldx (rb + 1)
    mul
    add *rm
    sta *rm
    lda *(rq + 3)
    ldx rb
    mul
    add *rm
    tax
    lda *(rm + 1)
    rts
    __endasm;
}
#endif

typedef unsigned char or_rechnen_nicht_leer;           // eine leere Übersetzungseinheit ist in C nicht erlaubt
