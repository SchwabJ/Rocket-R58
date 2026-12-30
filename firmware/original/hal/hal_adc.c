// Beide Kesselfühler, die Kesselsonde und bei Bedarf die Tanksonde: je 16 Wandlungen zu 12 Bit, dazu je Takt eine Kontrollmessung (VREFH, VREFL, Bandgap).
// Unterbrechung und Kurzschluss erkennt der Kern an der Summe (F01, F02). Rechnet der ADC selbst falsch oder antwortet er nicht,
// liefert die HAL 0, also „Kurzschluss“: Der Kern verriegelt nach 0,5 s. Ein einzelner Ausreißer zählt nicht (Beide Fühler fielen
// sonst alle paar Minuten kurz aus). Punkte: gut +1, schlecht -3, höchstens 9, ab 3 gilt der ADC. Ist nur eine der drei Kontrollen dauernd
// falsch, verliert er je Runde einen Punkt und gilt nach höchstens 0,3 s nicht mehr.
#include "or_hal.h"

#define KEINER HAL_ADC_KEINER
// Die Kanäle beider Fühler (HAL_ADC_KAFFEE, HAL_ADC_DAMPF) kommen aus pins.def: vertauscht hieße, jeder Kessel regelt nach dem anderen

__xdata uint16_t hal_adc_sonde, hal_adc_tank;
static uint8_t kontrolle, punkte;
// Grenzen abgeleitet: Fehler des ADC typisch ±5 Digit (DS Tab. 16), hier 31. Bandgap 1,14..1,18 V (DS Tab. 4) bei VDDA 5,5..2,7 V, gemessen wird ratiometrisch.
static const uint8_t kanal[3] = {29, 30, 23};
static const uint16_t von[3] = {4064, 0, 830}, bis[3] = {4095, 31, 1790};

void hal_adc_start(void)
{
    HAL_X(ADC_APCTL1) = HAL_ADC_PINS1;               // nimmt den Pins die digitale Funktion
    HAL_X(ADC_APCTL2) = HAL_ADC_PINS2;
    HAL_D(ADC_SC2) = 0;                              // Start durch Software, kein Vergleich
    HAL_D(ADC_SC4) = 0;                              // kein FIFO
    HAL_D(ADC_SC3) = HAL_ADC_SC3;
    kontrolle = punkte = 0;
}

static uint16_t wandle(uint8_t k)
{
    uint8_t n = 200;                                 // eine Wandlung braucht rund 360 Bustakte, die Grenze liegt darüber
    uint16_t w;
    HAL_D(ADC_SC1) = k;
    while (!(HAL_D(ADC_SC1) & 0x80u))
        if (!--n) return KEINER;
    w = (uint16_t)HAL_D(ADC_RH) << 8;                // RH zuerst: hält RL fest (RM S. 545)
    return w | HAL_D(ADC_RL);
}

static uint16_t summe(uint8_t k)
{
    uint8_t i;
    uint16_t s = 0, w;
    for (i = 0; i < 16; i++) {
        w = wandle(k);
        if (w > 4095) {
            punkte = 0;
            return 0;
        }
        s += w;
    }
    return s;
}

void hal_adc_takt(void)
{
    uint16_t w = wandle(kanal[kontrolle]);
#ifndef GEGENPROBE_ADC_KONTROLLE
    if (w < von[kontrolle] || w > bis[kontrolle]) punkte = punkte > 3 ? punkte - 3 : 0;
    else
#endif
    if (punkte < 9) punkte++;
    if (++kontrolle == 3) kontrolle = 0;
    or_ein.adc[0] = summe(HAL_ADC_KAFFEE);
    or_ein.adc[1] = summe(HAL_ADC_DAMPF);
    hal_adc_sonde = summe(HAL_ADC_SONDE);
    hal_adc_tank = KEINER;
    if (or_tank_an) hal_adc_tank = summe(HAL_ADC_TANK);   // zuletzt und nur bei Bedarf: kostet 0,35 ms
    if (punkte < 3) {                                // nach dem Start erst alle drei Kontrollen, dann gilt der ADC
        or_ein.adc[0] = or_ein.adc[1] = 0;
        hal_adc_sonde = KEINER;
    }
}
