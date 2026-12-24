// Erzeugt von werkzeuge/ntc_tabelle.py, nicht von Hand ändern.
// Kennlinien der Kesselfühler: GEMESSEN gegen Rockets Temperaturanzeige.
// Beta-Modell, Pull-up 3300 Ohm gegen VDDA = VREFH (Verhältnismessung; docs/originalplatine/pins.md, R3 Kaffee, R2 Dampf).
//  - Kaffee: R25 = 50904 Ohm, B = 4946 K
//    25 °C = 50800 Ohm, Abweichung +0,0 K
//    94,5 °C = 2190 Ohm, Abweichung +0,3 K
//    93,5 °C = 2320 Ohm, Abweichung -0,3 K
//  - Dampf: R25 = 52476 Ohm, B = 4070 K
//    29 °C = 43800 Ohm, Abweichung +0,0 K
//    119 °C = 1989,9 Ohm, Abweichung +0,0 K
// Messpunkte: docs/originalplatine/pins.md
// Index = ADC-Summe >> 10 (0..64), Wert = 0,01 °C.
#pragma once
#include <stdint.h>
#define OR_NTC_R25_KAFFEE 50904L
#define OR_NTC_B_KAFFEE 4946L
#define OR_NTC_R25_DAMPF 52476L
#define OR_NTC_B_DAMPF 4070L
#define OR_NTC_PULLUP 3300L
#define OR_NTC_BELEGT 1         // 1 = aus Messpunkten; pins.py vergleicht mit H4 in hal/pins.def
#ifndef OR_NTC_NUR_WERTE
static const int16_t or_ntc_tabelle[2][65] = {
    {   // Kaffee
        25000, 23622, 20155, 18308, 17063, 16128, 15380, 14757,
        14222, 13754, 13336, 12959, 12614, 12296, 12000, 11724,
        11463, 11216, 10982, 10757, 10542, 10335, 10136, 9942,
        9754, 9572, 9393, 9218, 9047, 8879, 8713, 8549,
        8387, 8227, 8068, 7909, 7751, 7593, 7435, 7277,
        7117, 6957, 6795, 6631, 6464, 6295, 6122, 5945,
        5763, 5576, 5381, 5180, 4968, 4746, 4511, 4259,
        3987, 3690, 3359, 2984, 2543, 2003, 1283, 145,
        -2000,
    },
    {   // Dampf
        25000, 25000, 25000, 24385, 22461, 21042, 19923, 19001,
        18217, 17536, 16932, 16391, 15898, 15447, 15029, 14640,
        14274, 13930, 13604, 13293, 12997, 12712, 12438, 12174,
        11918, 11669, 11427, 11191, 10960, 10734, 10511, 10292,
        10076, 9863, 9651, 9441, 9232, 9024, 8816, 8608,
        8400, 8190, 7979, 7766, 7550, 7331, 7108, 6880,
        6647, 6407, 6160, 5903, 5635, 5354, 5058, 4742,
        4402, 4032, 3622, 3159, 2619, 1962, 1094, -260,
        -2000,
    },
};
#endif
