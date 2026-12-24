// Zweidraht-Bus zum Uhrenbaustein M41T56 an PTA3 (SCL) und PTA2 (SDA). Der Ablauf steht im Kern (or_uhr.c), hier geht je Takt ein Byte
// über die Leitung, höchstens 19 Bit. Fundstellen [U]: Datenblatt ST M41T56, Doc ID 6104 Rev. 9.
// Zwischen zwei Aufrufen steht SCL high und beide Leitungen sind losgelassen. hal_ausgang() schreibt PTAOE jeden Takt neu und würde ein
// gehaltenes SCL mitten in der Übertragung loslassen, so ändert es nichts. Auch nach einem Reset zieht hier niemand mehr.
#include "or_hal.h"

#if HAL_UHR_FREI
// In Assembler, weil es in C fast doppelt so groß wird. Register und Masken stehen unten als Zahl, hier ist geprüft, dass sie stimmen.
// OR_U_* sind zugleich die Pegel im neunten Takt des letzten Bytes: SCL high, SDA nur beim Lesen.
static_assert(PORT_PTAOE == 0x30B0 && PORT_PTAD == 0x0000 && HAL_UHR_SCL == 0x08 && HAL_UHR_SDA == 0x04 && HAL_PTA_AUS == 0, "Pins");
static_assert(OR_U_SCHREIBEN == HAL_UHR_SCL && OR_U_LESEN == (HAL_UHR_SCL | HAL_UHR_SDA), "Auftrag");

// Zieht die Leitungen aus A nach low, lässt die anderen los und wartet einen halben Takt: 96 Bustakte = 5,2 us, tLOW mind. 4,7 und tHIGH
// mind. 4 us [U Tab. 2]. Echter Open Drain (RM S. 156): OE = 1 zieht nach low, das Datenbit ist immer 0.
static void ziehe(void) __naked
{
    __asm
    sta 0x30B0
    lda #12
    clrx
    jmp _hal_pause
    __endasm;
}

// Ein Takt auf SCL, Bit 7 von A auf SDA. Zurück kommen in A die Pegel am Ende der High-Phase. SCL ist beim Baustein nur Eingang
// [U Tab. 1], auf ihn zu warten ist nie nötig: Ist SCL dann nicht high, klemmt es. SDA wechselt erst nach SCL, sonst wäre es START oder STOP.
static void bit(void) __naked
{
    __asm
    clrx
    lsla
    bcs 1$
    ldx #0x04
1$: lda 0x30B0
    ora #0x08
    sta 0x30B0
    txa
    ora #0x08
    pshx
    bsr _ziehe
    pula
    bsr _ziehe
    lda *0x00
    and #0x0C
    rts
    __endasm;
}

// Klemmt SCL, ist nach diesem einen Takt Schluss. Der Kern versucht es in der nächsten Sekunde wieder.
// Schritte: 0 START und Bausteinadresse D0, 1 Register, 2 nur beim Lesen noch einmal START mit D1, 3 Wert und STOP [U S. 10-12]
void hal_uhr_takt(void) __naked
{
    __asm
    lda _or_uhr_auftrag
    bne 9$
    rts
9$: ldx _or_uhr_schritt
    beq 1$
    dbnzx 2$
    ldx _or_uhr_reg
    bra 5$
2$: cmp #0x08
    beq 6$                      ; Schreiben: Schritt 2 ist schon der Wert
    dbnzx 7$
    ldx #0xD1
    bra 3$
1$: ldx #0xD0
    ; START. Nach einem Reset mitten im Lesen kann der Baustein SDA halten. Spätestens nach 9 Takten sieht er kein ACK und lässt los [U S. 8]
3$: pshx
    lda #9
    psha
31$: lda #0x80
    bsr _bit
    cbeqa #0x0C,32$             ; beide Leitungen high
#ifndef GEGENPROBE_UHR_KLEMMT
    and #0x08                   ; SCL klemmt: sofort aufgeben
    beq 33$
#endif
#ifndef GEGENPROBE_UHR_FREIMACHEN
    dbnz 1,s,31$
#endif
33$: ais #2
    bra 83$
32$: pula
    lda #0x04
    bsr _ziehe
    pulx
5$: lda #0x08
    bra 8$
6$: ldx _or_uhr_byte
    lda #0x09
    bra 8$
7$: ldx #0xFF                   ; Lesen: alles loslassen
    lda #0x0D
    ; Ein Byte aus X. A = erwartete Pegel im neunten Takt, Bit 0 = letztes Byte
8$: psha
    lda #8
    psha
    pshx
81$: lda 1,s
    bsr _bit
    lsra
    lsra
    lsra                        ; SDA ins Carry, SCL bleibt übrig
#ifndef GEGENPROBE_UHR_KLEMMT
    beq 82$
#endif
    rol 1,s
    dbnz 2,s,81$
    lda #0x80
    bsr _bit
    eor 3,s
    bit #0x0C
    bne 82$                     ; keine Quittung, oder SCL klemmt
    pulx
    pula
    pula
    lsra
    bcs 84$
    ldhx #_or_uhr_schritt
    inc ,x
    rts
82$: ais #3                     ; auch der STOP unten wartet auf nichts
83$: clra
    bra 85$
84$: stx _or_uhr_byte           ; A ist hier nie 0
85$: psha
    clra
    jsr _bit                    ; STOP: SDA steigt bei SCL high
    clra
    sta 0x30B0
    pula
    jmp _or_uhr_fertig
    __endasm;
}
#endif

typedef uint8_t hal_uhr_nicht_leer;                  // eine leere Übersetzungseinheit ist in C nicht erlaubt
