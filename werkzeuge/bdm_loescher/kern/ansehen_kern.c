// Die Namen der Bitebene bekommen hier eine Vorsilbe: Im selben Programm steckt der Löscher mit seiner eigenen Fassung
#define bdm_register an_register
#define bdm_register_anzahl an_register_anzahl
#define bdm_adresse_erlaubt an_adresse_erlaubt
#define bdm_start an_start
#define bdm_halten an_halten
#define bdm_leitungstest an_leitungstest
#define bdm_verbinden an_verbinden
#define bdm_block an_block
#define bdm_register_lesen an_register_lesen
#define bdm_abschluss an_abschluss

#include "../../bdm_leser/kern/bdm_kern.c"

#include "lage_kern.c"

#include "ansehen_kern.h"

bool an_ansehen(an_befund_t *z)
{
    bdm_t b;
    memset(z, 0, sizeof *z);
    bdm_start(&b, false);
    lage_ansehen(&b, &z->f, &z->a);
    if (z->a.lage == LO_OFFEN || z->a.lage == LO_OFFEN_BIS_AUS) {
        bdm_ergebnis_t e = BDM_OK;
        for (uint16_t i = 0; i < sizeof z->anfang && e == BDM_OK; i++) e = byte_holen(&b, (uint16_t)(BDM_FLASH_ANFANG + i), &z->anfang[i]);
        for (uint16_t i = 0; i < sizeof z->vektor && e == BDM_OK; i++) e = byte_holen(&b, (uint16_t)(0xFFFEu + i), &z->vektor[i]);
        z->gelesen = e == BDM_OK;
        if (e != BDM_OK) {
            z->f.ergebnis = e;
            z->a.lage = LO_UNBEKANNT;
        }
    }
    if (b.z.luecke) bdm_warte_bis(bdm_takt() + b.z.luecke);  // auch nach einem Abbruch mitten im Bit: Der Chip treibt nicht mehr [RM S. 608]
    bdm_halten();
    return z->a.lage != LO_UNBEKANNT;
}
