// Register des MC9S08PA16A, soweit benutzt. Quelle: MC9S08PA16RM Rev. 3 (04/2020), Tab. 4-3 und 4-4 (S. 58-66).
#pragma once
#include <stdint.h>

#define ST_D(a) (*(volatile __data uint8_t *)(a))    // untere 256 Byte: kurze Befehle
#define ST_R(a) (*(volatile __xdata uint8_t *)(a))

#define PORT_PTAD ST_D(0x0000)
#define PORT_PTCD ST_D(0x0002)
#define MTIM0_SC ST_D(0x0018)      // TOF 7, TOIE 6, TRST 5, TSTP 4 [S. 367]
#define MTIM0_CLK ST_D(0x0019)     // CLKS 5-4, PS 3-0 [S. 368]
#define MTIM0_MOD ST_D(0x001B)
#define SYS_SRS ST_R(0x3000)       // POR 7, PIN 6, WDOG 5, ILOP 4, ILAD 3, LOC 2, LVD 1 [S. 134]
#define SYS_SOPT1 ST_R(0x3004)     // nach dem Reset nur einmal schreibbar [S. 137]
#define NVM_FCLKDIV ST_R(0x3020)   // [S. 99]
#define NVM_FPROT ST_R(0x3028)     // FPOPEN 7, FPHDIS 5, FPHS 4-3 [S. 106]
#define ICS_C1 ST_R(0x3038)
#define ICS_C2 ST_R(0x3039)        // BDIV 7-5 [S. 195]
#define ICS_S ST_R(0x303C)         // LOCK 6 [S. 197]
#define PMC_SPMSC1 ST_R(0x3040)    // LVDRE 4, LVDSE 3, LVDE 2 [S. 52]
#define PMC_SPMSC2 ST_R(0x3041)    // LVDV 6 [S. 54]
#define IIC_A1 ST_R(0x3070)
#define IIC_F ST_R(0x3071)
#define IIC_C1 ST_R(0x3072)        // IICEN 7, IICIE 6, MST 5, TX 4, TXAK 3, RSTA 2 [S. 442]
#define IIC_S ST_R(0x3073)         // TCF 7, BUSY 5, ARBL 4, IICIF 1, RXAK 0 [S. 443]
#define IIC_D ST_R(0x3074)
#define SCI1_BDH ST_R(0x3088)
#define SCI1_BDL ST_R(0x3089)
#define SCI1_C1 ST_R(0x308A)
#define SCI1_C2 ST_R(0x308B)       // RE 2
#define SCI1_S1 ST_R(0x308C)       // RDRF 5, OR 3, NF 2, FE 1, PF 0
#define SCI1_S2 ST_R(0x308D)
#define SCI1_C3 ST_R(0x308E)
#define SCI1_D ST_R(0x308F)
#define PORT_PTAOE ST_R(0x30B0)
#define PORT_PTCOE ST_R(0x30B2)
#define PORT_PTCIE ST_R(0x30BA)
#define PORT_PTCPE ST_R(0x30F2)
