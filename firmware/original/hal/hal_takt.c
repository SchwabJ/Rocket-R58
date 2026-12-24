// Takt: interner Oszillator über die FLL auf 18,432 MHz Bustakt. Ein Quarz fehlt auf der Platine.
// Der Trimmwert ist bei 3,3 V gemessen, die Maschine läuft mit 5 V. Den Rest gleicht takt_korrektur aus, den misst der ESP an seinem Quarz.
#include "or_hal.h"

// FTRIM ist die halbe Stufe von ICSTRM, größer = langsamer (RM S. 218). Wie viel eine halbe Stufe ausmacht, sagen weder Handbuch noch
// Datenblatt. An unserem Chip gemessen (59 Werte, test/hal/pruefen.py, TRIMMKURVE): im Mittel 0,174 %, einzeln
// 0 bis 0,28 %. 1 % sind also 10 / 1,74 = 5,75 halbe Stufen, gerechnet wird mit 10 / 17 je 0,1 %, zur Null hin abgeschnitten.
//
// Grenze: höchstens ±3 % (rr_einst.h) sind 17 halbe Stufen. Auch eine falsche Korrektur bleibt unter den erlaubten 20 MHz (DS Tab. 5):
//   18,434 MHz gemessen x 1,0035 Fehler dieser Messung (werkzeuge/bdm_abgleich) x 1,04 (±2 % über Spannung und Temperatur, DS Tab. 12,
//   doppelt, weil offen ist, wo im Bereich der Abgleich lag) x 1,031 (17 Stufen samt Ungleichmäßigkeit) x 1,002 Jitter = 19,9 MHz.
//   Nach unten: 18,434 x 0,9945 x 0,96 x 0,969 x 0,998 = 17,0 MHz. Dafür ist der Teiler der NVM ausgelegt (HAL_FCLKDIV).
#define GRENZE 30

static uint8_t rahmen_esp, rahmen_anz, stumm, korrigiert;
static void stelle(int8_t versatz);

void hal_takt_start(void)
{
    HAL_X(PMC_SPMSC1) = HAL_SPMSC1;
    HAL_X(PMC_SPMSC2) = HAL_SPMSC2;
#ifndef GEGENPROBE_ABGLEICH
    if (hal_tafel[HAL_T_FTRIM] > 1) hal_sicher(HAL_G_ABGLEICH);   // 0xFF, wie im Quelltext: Der Chip ist nicht abgeglichen
#endif
    stelle(0);
}

// Steht direkt hinter hal_takt_start(): Die Prüfung am Disassembler ordnet jeden Zugriff auf ICS_C2 dieser Stelle zu.
// Solange die FLL sucht, ist der Teiler 2 davor: Was auch immer sie dabei ausgibt, der Bustakt bleibt weit unter 20 MHz.
// versatz: halbe Stufen neben dem gemessenen Trimmwert.
static void stelle(int8_t versatz)
{
    uint16_t n;
#ifndef GEGENPROBE_TEILER_ZUERST
    HAL_X(ICS_C2) = HAL_ICS_C2_RESET;
#endif
#ifdef GEGENPROBE_TRIMM_NV
    versatz += HAL_F(0xFF6E);
    or_hd.icstrm = HAL_F(0xFF6F) + (versatz >> 1);
#else
    versatz += hal_tafel[HAL_T_FTRIM];
    or_hd.icstrm = hal_tafel[HAL_T_ICSTRM] + (versatz >> 1);   // or_hd ist zugleich das Soll für hal_takt_pruefen()
#endif
    or_hd.ftrim = versatz & 1;
    HAL_X(ICS_C3) = or_hd.icstrm;
    HAL_X(ICS_C4) = or_hd.ftrim;
    hal_pause(3000);                                 // 24000 Bustakte >= 2,4 ms bei höchstens 10 MHz; FLL rastet in 2 ms ein (DS Tab. 12)
    HAL_X(ICS_S) = 0x80;                             // LOLS löschen: Während des Abgleichs darf die FLL ausrasten
#ifndef GEGENPROBE_LOCK
    for (n = 2000; !(HAL_X(ICS_S) & 0x40u); n--)
        if (!n) hal_sicher(HAL_G_TAKT);
#endif
#ifndef GEGENPROBE_TEILER
    HAL_X(ICS_C2) = HAL_ICS_C2;
#endif
}

// takt_korrektur in 0,1 %: positiv = der Chip soll schneller laufen, also kleinerer Trimmwert
void hal_takt_korrektur(void)
{
    int8_t k = or_takt_korrektur();
#ifndef GEGENPROBE_KORREKTUR_GRENZE
    if (k > GRENZE) k = GRENZE;
    if (k < -GRENZE) k = -GRENZE;
#endif
    k = -(k * 10 / 17);
    if (k) {
        korrigiert = 1;
        stelle(k);
    }
}

// Jede Sekunde. Mit einer falschen Korrektur versteht der Chip niemanden mehr, und niemand könnte sie zurücknehmen. Kommt 10 Sekunden lang
// auf keiner der beiden Leitungen ein gültiger Rahmen, auf mindestens einer aber fehlerhafte Zeichen, gilt bis zum nächsten Start der
// gemessene Trimmwert. Sekunden ohne ein Zeichen zählen nicht mit: Eine stille Leitung sagt nichts über den Takt.
void hal_takt_sekunde(void)
{
    if (or_rahmen_esp != rahmen_esp || or_rahmen_anz != rahmen_anz) stumm = 0;
    else if (hal_uart_gestoert) stumm++;
    rahmen_esp = or_rahmen_esp;
    rahmen_anz = or_rahmen_anz;
    hal_uart_gestoert = 0;
#ifndef GEGENPROBE_RUECKFALL
    if (stumm >= 10
#ifndef GEGENPROBE_RUECKFALL_NVM
        && (HAL_X(NVM_FSTAT) & 0x80u)                // nicht, während das EEPROM arbeitet: Mit dem Teiler 2 läge sein Takt unter 0,8 MHz
#endif
    ) {
        stumm = 0;
        if (korrigiert) {
            korrigiert = 0;
            or_hd.korrektur_aus = 1;
            stelle(0);
        }
    }
#endif
}

// Je 10-ms-Takt. Bleibt der Takt ganz stehen, merkt es nur der Watchdog (eigener Oszillator).
void hal_takt_pruefen(void)
{
#ifndef GEGENPROBE_TAKTVERLUST
    if ((HAL_X(ICS_S) & HAL_ICS_S_MASKE) != HAL_ICS_S_SOLL) hal_sicher(HAL_G_TAKT);
#endif
#ifndef GEGENPROBE_TAKTREGISTER
    if (HAL_X(ICS_C1) != HAL_ICS_C1 || HAL_X(ICS_C2) != HAL_ICS_C2 || HAL_X(ICS_C3) != or_hd.icstrm || (HAL_X(ICS_C4) & 1u) != or_hd.ftrim)
        hal_sicher(HAL_G_TAKT);
#endif
}
