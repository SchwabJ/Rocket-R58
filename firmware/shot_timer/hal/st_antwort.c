#include "st_crc.h"
#include "st_fest.h"
#include "st_update.h"

static uint8_t a[ST_ANTWORT_LAENGE];

void st_antworte(uint8_t von, uint8_t ergebnis, uint8_t nummer, const uint8_t *w)
{
    a[0] = ST_ANTWORT;
    a[1] = von;
    a[2] = ergebnis;
    a[3] = nummer;
    for (uint8_t i = 0; i < 4u; i++) a[4u + i] = w[i];
    const uint16_t c = st_crc(a, ST_ANTWORT_LAENGE - 2u);
    a[8] = (uint8_t)(c >> 8);
    a[9] = (uint8_t)c;
    SCI1_C2 = 0;                       // Empfänger aus, sonst gehört ihm der Pin
    st_ruhe();
    for (uint8_t i = 0; i < ST_ANTWORT_LAENGE; i++) st_sende(a[i]);
    st_ruhe();
    SCI1_C2 = 0x04u;
}
