// Register des MC9S08PA32A, soweit die HAL sie benutzt. Quelle: MC9S08PA60RM Rev. 3, Tab. 4-3 bis 4-5 (S. 65-74).
// Namen wie in werkzeuge/s08/tests/daten/register_rm.tsv, der Test gleicht jede Adresse damit ab.
// pins.py übersetzt diese Datei auch für den Assembler (hal_reg.inc): nur Zeilen der Form „#define NAME 0x....“.
#pragma once

#define PORT_PTAD 0x0000
#define PORT_PTBD 0x0001
#define PORT_PTCD 0x0002
#define PORT_PTDD 0x0003
#define PORT_PTED 0x0004
#define PORT_PTFD 0x0005
#define PORT_PTGD 0x0006
#define PORT_PTHD 0x0007
#define ADC_SC1 0x0010
#define ADC_SC2 0x0011
#define ADC_SC3 0x0012
#define ADC_SC4 0x0013
#define ADC_RH 0x0014
#define ADC_RL 0x0015
#define MTIM0_SC 0x0018
#define MTIM0_CLK 0x0019
#define MTIM0_CNT 0x001A
#define MTIM0_MOD 0x001B
#define SYS_SRS 0x3000
#define SYS_SOPT1 0x3004
#define SCG_C3 0x300E
#define NVM_FCLKDIV 0x3020
#define NVM_FSEC 0x3021
#define NVM_FCCOBIX 0x3022
#define NVM_FSTAT 0x3026
#define NVM_FPROT 0x3028
#define NVM_FCCOBHI 0x302A
#define NVM_FCCOBLO 0x302B
#define WDOG_CS1 0x3030
#define WDOG_CS2 0x3031
#define WDOG_CNTH 0x3032
#define WDOG_TOVALH 0x3034
#define WDOG_TOVALL 0x3035
#define ICS_C1 0x3038
#define ICS_C2 0x3039
#define ICS_C3 0x303A
#define ICS_C4 0x303B
#define ICS_S 0x303C
#define ICS_OSCSC 0x303E
#define PMC_SPMSC1 0x3040
#define PMC_SPMSC2 0x3041
#define CRC_D2 0x3062
#define CRC_D3 0x3063
#define CRC_P2 0x3066
#define CRC_P3 0x3067
#define CRC_CTRL 0x3068
#define SCI0_BDH 0x3080
#define SCI0_BDL 0x3081
#define SCI0_C1 0x3082
#define SCI0_C2 0x3083
#define SCI0_S1 0x3084
#define SCI0_S2 0x3085
#define SCI0_C3 0x3086
#define SCI0_D 0x3087
#define SCI2_BDL 0x3091
#define SCI2_C2 0x3093
#define SCI2_S1 0x3094
#define SCI2_D 0x3097
#define SCI1_BDH 0x3088
#define SCI1_BDL 0x3089
#define SCI1_C1 0x308A
#define SCI1_C2 0x308B
#define SCI1_S1 0x308C
#define SCI1_S2 0x308D
#define SCI1_C3 0x308E
#define SCI1_D 0x308F
#define ADC_APCTL1 0x30AC
#define ADC_APCTL2 0x30AD
#define PORT_HDRVE 0x30AF
#define PORT_PTAOE 0x30B0
#define PORT_PTBOE 0x30B1
#define PORT_PTCOE 0x30B2
#define PORT_PTDOE 0x30B3
#define PORT_PTEOE 0x30B4
#define PORT_PTFOE 0x30B5
#define PORT_PTGOE 0x30B6
#define PORT_PTHOE 0x30B7
#define PORT_PTAIE 0x30B8
#define PORT_PTBIE 0x30B9
#define PORT_PTCIE 0x30BA
#define PORT_PTDIE 0x30BB
#define PORT_PTEIE 0x30BC
#define PORT_PTFIE 0x30BD
#define PORT_PTGIE 0x30BE
#define PORT_PTHIE 0x30BF
#define FTM2_SC 0x30C0
#define FTM2_CNTL 0x30C2
#define FTM2_MODH 0x30C3
#define FTM2_MODL 0x30C4
#define FTM2_C4SC 0x30D1
#define FTM2_C4VH 0x30D2
#define FTM2_C4VL 0x30D3
#define FTM2_C5SC 0x30D4
#define PORT_PTAPE 0x30F0
#define PORT_PTBPE 0x30F1
#define PORT_PTCPE 0x30F2
#define PORT_PTDPE 0x30F3
#define PORT_PTEPE 0x30F4
#define PORT_PTFPE 0x30F5
#define PORT_PTGPE 0x30F6
#define PORT_PTHPE 0x30F7
#define SYS_UUID1 0x30F8
#define SYS_UUID2 0x30F9
#define SYS_UUID3 0x30FA
#define SYS_UUID4 0x30FB
#define SYS_UUID5 0x30FC
#define SYS_UUID6 0x30FD
#define SYS_UUID7 0x30FE
#define SYS_UUID8 0x30FF

#ifndef HAL_NUR_ZAHLEN
// Zugriff: untere 256 Byte über kurze Befehle, der Rest absolut. Immer ganze Bytes schreiben, nie |= oder &=.
#define HAL_D(a) (*(volatile __data uint8_t *)(a))
#define HAL_X(a) (*(volatile __xdata uint8_t *)(a))
#define HAL_F(a) (*(volatile const __code uint8_t *)(a))
#endif
