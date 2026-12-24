// Wächter der HAL: Resetursache, Programmprüfsumme (F24), Stapel, Ablauf der Hauptschleife.
#include "or_hal.h"

#define M(a) HAL_X(a)

uint16_t hal_crc_adr, hal_crc_bis;
static uint8_t ablauf, takte;
uint8_t hal_sekunden;                                // seit dem Start, bleibt bei HAL_RUHIG_S stehen

#define WORT(a) (*(const __code uint16_t *)(a))

static void zaehle(uint16_t a) { if (M(a) != 255) M(a)++; }

// SRS (RM S. 142) -> Ursache für or_init(): 1 Netz, 2 Pin, 3 Watchdog/Störung, 4 Befehl NEUSTART oder BOOTLOADER, 5 Unterspannung.
// Nur bei 1 startet die Maschine von selbst. Alles Unklare gilt deshalb als 3, auch SRS = 0 nach einem Reset durch den Debugger.
// Zählt auch die Störungen. hal_sicher() hat HAL_M_LETZTER gesetzt und HAL_M_ZAHL erhöht, auch bei einem Befehl. Hing das Programm, war
// niemand dafür da.
uint8_t hal_ursache(void)
{
    uint8_t srs = HAL_X(SYS_SRS), g = M(HAL_M_GRUND), u = 3;
    if ((srs & 0x80u) || (uint8_t)(g ^ M(HAL_M_GRUND_N)) != 0xFFu) g = 0;   // nach Netz-Ein enthält das RAM Zufall
    M(HAL_M_GRUND) = M(HAL_M_GRUND_N) = 0;           // gilt nur für diesen einen Start
    M(HAL_M_SRS) = or_hd.srs = srs;
    // Am Original brechen die 5 V bei jedem Einschalten noch einmal ein. Dann steht nur 0x02 da, das Programm lief aber noch nie.
    // Nach Netz-Ein (0x80) hat der Lader HAL_M_LIEF gelöscht
    if (srs & 0x82u) {
        u = 5;
        if (M(HAL_M_LIEF) != 1) {
            M(HAL_M_LETZTER) = M(HAL_M_ZAHL) = M(HAL_M_SUMME) = 0;
            u = 1;
        }
    } else if (srs == 0x20u && (g == HAL_G_NEUSTART || g == HAL_G_LADER)) {
        if (M(HAL_M_ZAHL)) M(HAL_M_ZAHL)--;          // nach dem Start durch den Lader ist sie schon 0
        u = 4;
    } else if (srs == 0x40u) {
        u = 2;
    } else {
        if (!g) {
            M(HAL_M_LETZTER) = 0;
            zaehle(HAL_M_ZAHL);
        }
        zaehle(HAL_M_SUMME);
    }
    M(HAL_M_LIEF) = 1;
    or_hd.grund = M(HAL_M_LETZTER);
    or_hd.abschaltungen = M(HAL_M_SUMME);
    return u;
}

// Watchdog und SOPT1 lassen sich nach dem Reset nur einmal einstellen, das macht der Lader. Hier wird nur geprüft. Läuft der Watchdog
// nicht, bleibt hal_sicher() für immer mit abgeschalteten Lasten stehen.
void hal_uebergabe_pruefen(void)
{
#ifndef GEGENPROBE_UEBERGABE
    uint8_t n = HAL_X(WDOG_TOVALL);                  // liest sich womöglich immer als 0: „All the bits reset to 0 in read“ (RM S. 595)
    if ((n && n != (HAL_WDOG_FRIST & 0xFFu)) || HAL_X(WDOG_TOVALH) != HAL_WDOG_FRIST >> 8 || HAL_X(WDOG_CS1) != HAL_WDOG_CS1 ||
        (HAL_X(WDOG_CS2) & 0xBFu) != HAL_WDOG_CS2 || HAL_X(SYS_SOPT1) != HAL_SOPT1)   // CS2 Bit 6 ist ein Merker (RM S. 593)
        hal_sicher(HAL_G_UEBERGABE);
#endif
}

static void crc_beginnen(void)                       // CRC-16/CCITT, Startwert 0xFFFF (RM S. 588)
{
    HAL_X(CRC_CTRL) = 0x02;
    HAL_X(CRC_P2) = 0x10;
    HAL_X(CRC_P3) = 0x21;
    HAL_X(CRC_D2) = 0xFF;
    HAL_X(CRC_D3) = 0xFF;
    HAL_X(CRC_CTRL) = 0x00;
    hal_crc_adr = WORT(hal_tafel + HAL_T_BLOCK);
}

// Die Vektoren stehen im Bereich des Laders und zeigen fest auf die Sprungtabelle im Kopf des Programms (HAL_K_SPRUNG), dort steht je ein
// JMP zum Verteiler. Beides stammt aus verschiedenen Dateien: Passt es nicht zusammen, liefe schon der erste Interrupt in fremden Code.
static void fuehrt(uint16_t vektor)
{
    uint16_t a = WORT(vektor);
    if (a < HAL_FLASH_ANFANG || HAL_F(a) != HAL_JMP || WORT(a + 1) != (uint16_t)hal_isr) hal_sicher(HAL_G_EINSPRUNG);
}

static void einsprung_pruefen(void)
{
#ifndef GEGENPROBE_EINSPRUNG
    // Start, MTIM0, SCI0 (Display) und SCI1 (ESP), je Fehler, Empfang, Senden (RM S. 122 f.)
    uint8_t v;
    if (WORT(HAL_KOPF + HAL_K_START) != (uint16_t)hal_start) hal_sicher(HAL_G_EINSPRUNG);
    fuehrt(0xFFD8);
    for (v = 0xC6; v != 0xD2; v += 2) fuehrt(0xFF00u | v);
#endif
}

// Ein Stück von höchstens 128 Byte. 1 = das ganze Programm ist durch und in Ordnung, der nächste Aufruf beginnt von vorn.
// Die Tafel liegt selbst im geprüften Bereich. Ihre Grenzen werden vorher geprüft, damit ein gekipptes Bit nicht in die Register führt.
static uint8_t crc_stueck(void)
{
    uint16_t ende = WORT(hal_tafel + HAL_T_BLOCK + 2);
    if (hal_crc_adr < HAL_FLASH_ANFANG || hal_crc_adr >= ende || ende > HAL_CODE_ENDE) hal_sicher(HAL_G_PRUEFSUMME);
    hal_crc_bis = ende - hal_crc_adr > HAL_CRC_STUECK ? hal_crc_adr + HAL_CRC_STUECK : ende;
    hal_crc_stueck();
    if (hal_crc_adr != ende) return 0;
#ifndef GEGENPROBE_PRUEFSUMME
    if (HAL_X(CRC_D2) != (HAL_CRC_SOLL >> 8) || HAL_X(CRC_D3) != (HAL_CRC_SOLL & 0xFFu)) hal_sicher(HAL_G_PRUEFSUMME);
#endif
    einsprung_pruefen();
    crc_beginnen();
    return 1;
}

// Ein Durchgang dauert bei vollen 30 KB rund 32 ms, die Frist des Watchdogs ist mindestens 32 ms. Deshalb wird hier, und nur hier, außerhalb
// der Hauptschleife gefüttert: jeweils nach 64 fertigen Stücken und am Ende, höchstens viermal, solange noch keine Last freigegeben ist.
void hal_wacht_start(void)
{
    uint8_t i;
    crc_beginnen();
    for (i = 0; i < 128; i++) {                      // Beispiel des Handbuchs: 256 x 'A' ergibt 0xEA0B
        HAL_X(CRC_D3) = 'A';
        HAL_X(CRC_D3) = 'A';
    }
#ifndef GEGENPROBE_CRC_BAUSTEIN
    if (HAL_X(CRC_D2) != 0xEA || HAL_X(CRC_D3) != 0x0B) hal_sicher(HAL_G_CRC);
#endif
    crc_beginnen();
#ifndef GEGENPROBE_PRUEFSUMME_START
    for (i = 1; !crc_stueck(); i++) {
        if (i == 255) hal_sicher(HAL_G_PRUEFSUMME);  // so viele Stücke gibt es nicht, abbild.py begrenzt sie: Tafel verfälscht
        if (!(i & 63u)) hal_wdog_fuettern();
    }
    hal_wdog_fuettern();
#endif
    ablauf = 0;
}

void hal_punkt(uint8_t n)
{
#ifndef GEGENPROBE_ABLAUF
    if (ablauf != n) hal_sicher(HAL_G_ABLAUF);
#endif
    ablauf = (uint8_t)(n + 1);
    if (n == 5) ablauf = 0;
}

static void stapel_pruefen(void)
{
#ifndef GEGENPROBE_STAPEL
    uint8_t i;
    for (i = 0; i < HAL_WAECHTER_LEN; i++)
        if (HAL_X(HAL_WAECHTER + i) != HAL_STAPELMUSTER) hal_sicher(HAL_G_STAPEL);
#endif
}

void hal_wacht_takt(void)
{
    hal_takt_pruefen();
    hal_zeit_pruefen();
    stapel_pruefen();
#ifndef GEGENPROBE_FPROT
    if ((HAL_X(NVM_FPROT) & HAL_FPROT_MASKE) != HAL_FPROT_SOLL) hal_sicher(HAL_G_NVM);
#endif
    (void)crc_stueck();
    if (++takte == 100) {
        takte = 0;
        if (hal_sekunden != HAL_RUHIG_S && ++hal_sekunden == HAL_RUHIG_S) M(HAL_M_ZAHL) = 0;
        hal_takt_sekunde();
    }
    hal_diag_takt();
}

// Befehl NEUSTART (n = 1) oder BOOTLOADER (n = 2, danach bleibt der Lader stehen).
// Die Antwort auf den Befehl geht noch hinaus, dann läuft der Watchdog ab. Er wird hier nicht mehr bedient.
// Die Grenze zählt Millisekunden, nicht Durchläufe: Der Merker muss stehen, bevor der Watchdog zubeißt (frühestens 32 ms nach dem
// letzten Bedienen, davon sind bis hierher schon bis zu 17 ms weg). Sonst meldete der Start Ursache 3 und bliebe mit F20 aus. Ein
// Sender, der hängt, oder ein voller Puffer (255 Byte = 22 ms) darf das nicht verzögern, der Rest geht dann verloren.
// 10 ms reichen für 115 Byte je Leitung, die Antwort auf den Befehl hat unter 20.
void hal_neustart(uint8_t n)
{
    uint8_t ab;
    hal_ausgang(0);
    hal_uart_takt();
    ab = hal_schlag;
#ifndef GEGENPROBE_NEUSTART_FRIST
    while (!hal_uart_leer() && (uint8_t)(hal_schlag - ab) < HAL_NEUSTART_MS) ;
#else
    while (!hal_uart_leer()) ;
    (void)ab;
#endif
    hal_sicher(n == 2 ? HAL_G_LADER : HAL_G_NEUSTART);
}
