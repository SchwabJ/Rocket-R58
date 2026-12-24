; Ersatz-Lader, nur für die Tests der HAL: stellt den Zustand her, den der echte Lader (lader/) dem Programm übergibt, und springt sofort.
; Ohne CRC-32, Wartezeit und Update, damit ein Lauf im Chipmodell nicht jedes Mal erst 30 KB nachrechnet. Version 0: Die Freigabe nimmt
; ihn nicht. Ob beide Lader dasselbe übergeben, prüft fest.py (uebergabe).
	.module ersatzlader
	.cs08
	.include "hal_reg.inc"
	.include "hal_konst.inc"
	.include "hal_pins.inc"

	.area CS_ersatzlader (CODE)
_lader_start::
	sei
	lda	ICS_C2                    ; Irrläufer statt Reset: nie ins Programm, der Watchdog setzt zurück
	cmp	#HAL_ICS_C2_RESET
1$:	bne	1$
	ldhx	#HAL_WDOG_FRIST           ; Frist, CS2, CS1 (RM S. 599), binnen 128 Bustakten
	sthx	WDOG_TOVALH
	lda	#HAL_WDOG_CS2
	sta	WDOG_CS2
	lda	#HAL_WDOG_CS1
	sta	WDOG_CS1
	lda	#HAL_SOPT1
	sta	SYS_SOPT1
	lda	#HAL_PTA_SICHER           ; Pegel, dann Richtung (RM S. 158)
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
	ldhx	HAL_KOPF+HAL_K_START
	jmp	,x

	.area NV (ABS,CODE)
	.org	0xFF6E                    ; wie der echte Lader: kein Schutz, Chip offen
	.rept	17
	.db	0xFF
	.endm
	.db	0xFE

	.area TAFEL (ABS,CODE)
	.org	HAL_LADER_TAFEL
	.db	0xFF,0xFF,0,0xFF          ; ICSTRM, FTRIM, Version 0

	.area VEKTOREN (ABS,CODE)
	.org	0xFFB0
SPRUNG	= HAL_KOPF+HAL_K_SPRUNG
	.rept	11                        ; FFB0 .. FFC4
	.dw	SPRUNG+21
	.endm
	.dw	SPRUNG+18                 ; FFC6
	.dw	SPRUNG+15                 ; FFC8
	.dw	SPRUNG+12                 ; FFCA
	.dw	SPRUNG+9                  ; FFCC
	.dw	SPRUNG+6                  ; FFCE
	.dw	SPRUNG+3                  ; FFD0
	.rept	3                         ; FFD2 .. FFD6
	.dw	SPRUNG+21
	.endm
	.dw	SPRUNG                    ; FFD8
	.rept	18                        ; FFDA .. FFFC
	.dw	SPRUNG+21
	.endm
	.dw	_lader_start
