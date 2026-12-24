// Host-Test des STM32-Flashers (n_stm_flash.c) gegen einen simulierten USART-Bootloader nach AN3155.
// Prüft den Ablauf (Sync, Get, Get ID, Bootloader-ID, eine Seite je Erase, Blöcke ≤ 256 B, Prüfen), verbotene Befehle
// (Go, Write Unprotect, Readout Protect, Mass Erase), Erstflash ohne NRST, BEFEHL-BOOTLOADER-Start, 2-s-Sperre und alle
// Fehlerfälle: NACK und Schweigen an jeder Stelle, Prüffehler, falsche IDs. Nach jedem Ende: BOOT0 low und Reset.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_stm_flash.h"

static int fehler, pruefungen;
#define PRUEFE(x)                                                                     \
    do {                                                                              \
        pruefungen++;                                                                 \
        if (!(x)) {                                                                   \
            fehler++;                                                                 \
            printf("FEHLER %s:%d: %s\n", __FILE__, __LINE__, #x);                     \
        }                                                                             \
    } while (0)

// ---------------------------------------------------------------- simulierter Chip
enum { Z_LEER, Z_APP, Z_SWD_GESPERRT, Z_BEFEHL };   // Ausgangslage
typedef struct {
    // Konfiguration
    int lage;
    uint16_t pid;
    uint8_t bl_id;
    int nack_bei;          // n-ter Befehl (1…) wird mit NACK beantwortet, 0 = nie
    int schweigt_ab;       // ab dem n-ten Befehl keine Antwort mehr, 0 = nie
    bool kein_wurzel;      // 0x7F wird nie beantwortet
    int verfaelscht;       // nach dem Schreiben Byte dieses Offsets verändern, -1 = nein
    // Zustand
    bool bl_aktiv, synced, stumm;
    bool boot0;
    bool in_reset;
    uint8_t flash[128 * 1024];
    uint8_t rx[1024];
    size_t rx_n;
    uint8_t tx[1024];
    size_t tx_n, tx_o;
    int befehle;           // Zahl der Befehle seit dem Start
    int phase;             // 0 Befehl erwartet, sonst innerhalb eines Befehls
    uint8_t cmd;
    uint32_t addr;
    size_t blk;
    uint16_t seiten_n;
    // Auswertung
    int n_erase, n_write, n_read, verbotene, mehr_seiten, mass, ausgerichtet_fehler, max_block;
    int ausgefuehrt[256];
    // Zeit und Spuren
    int64_t uhr;
    int n_spur;
    struct {
        char art;          // 'B' BOOT0 hoch, 'b' BOOT0 tief, 'R' Reset an, 'r' Reset aus, 'S' senden 0x7F, 'U' uart 8E1, 'u' 8N1
        int64_t t;
    } spur[512];
    bool gekippt;
    bool app_gestartet;    // nach Reset mit BOOT0 tief
    int app_start_t;
} sim_t;

static sim_t S;

static void spur(char a)
{
    if (S.n_spur < 512) {
        S.spur[S.n_spur].art = a;
        S.spur[S.n_spur].t = S.uhr;
        S.n_spur++;
    }
}

static void tx_ack(void)
{
    if (!S.stumm) S.tx[S.tx_n++] = 0x79;
}
static void tx_nack(void)
{
    if (!S.stumm) S.tx[S.tx_n++] = 0x1F;
}
static void tx_byte(uint8_t b)
{
    if (!S.stumm) S.tx[S.tx_n++] = b;
}

static uint8_t lies_speicher(uint32_t a)
{
    if (a == NSF_BL_ID_ADRESSE) return S.bl_id;
    if (a >= NSF_FLASH_BASIS && a < NSF_FLASH_BASIS + sizeof S.flash) return S.flash[a - NSF_FLASH_BASIS];
    return 0;
}

// Nach einem NACK oder dem Ende eines Befehls: zurück zur Befehlserwartung
static void befehl_ende(void)
{
    S.phase = 0;
    S.rx_n = 0;
}

// Ein Byte des Hosts verarbeiten (Zustandsmaschine nach AN3155)
static void bl_byte(uint8_t b)
{
    if (!S.synced) {
        if (b == 0x7F && !S.kein_wurzel) {
            S.synced = true;
            tx_ack();
        }
        return;
    }
    S.rx[S.rx_n++] = b;
    switch (S.phase) {
    case 0:   // Befehl und Komplement
        if (S.rx_n == 1 && b == 0x7F) {
            tx_nack();   // schon synchronisiert
            S.rx_n = 0;
            return;
        }
        if (S.rx_n < 2) return;
        if ((uint8_t)(S.rx[0] ^ S.rx[1]) != 0xFF) {
            tx_nack();
            befehl_ende();
            return;
        }
        S.cmd = S.rx[0];
        S.befehle++;
        S.ausgefuehrt[S.cmd]++;
        if (S.schweigt_ab && S.befehle >= S.schweigt_ab) S.stumm = true;
        if (S.nack_bei && S.befehle == S.nack_bei) {
            tx_nack();
            befehl_ende();
            return;
        }
        switch (S.cmd) {
        case 0x00:
            tx_ack();
            tx_byte(11);
            tx_byte(0x31);
            {
                const uint8_t c[] = {0x00, 0x01, 0x02, 0x11, 0x21, 0x31, 0x44, 0x63, 0x73, 0x82, 0x92};
                for (size_t i = 0; i < sizeof c; i++) tx_byte(c[i]);
            }
            tx_ack();
            befehl_ende();
            return;
        case 0x02:
            tx_ack();
            tx_byte(1);
            tx_byte((uint8_t)(S.pid >> 8));
            tx_byte((uint8_t)S.pid);
            tx_ack();
            befehl_ende();
            return;
        case 0x11:
        case 0x31:
        case 0x44:
            tx_ack();
            S.phase = 1;
            S.rx_n = 0;
            return;
        default:   // Go, Write Unprotect, Readout Protect, Erase, …: verboten
            S.verbotene++;
            tx_ack();
            befehl_ende();
            return;
        }
    case 1:   // erstes Argument
        if (S.cmd == 0x44) {   // N (2 Byte)
            if (S.rx_n < 2) return;
            const uint16_t n = (uint16_t)(S.rx[0] << 8 | S.rx[1]);
            if (n >= 0xFFF0) {
                S.mass++;
                tx_nack();
                befehl_ende();
                return;
            }
            S.seiten_n = (uint16_t)(n + 1);
            if (S.seiten_n != 1) S.mehr_seiten++;
            S.phase = 2;
            return;
        }
        // Adresse (4 Byte + Prüfsumme)
        if (S.rx_n < 5) return;
        if ((uint8_t)(S.rx[0] ^ S.rx[1] ^ S.rx[2] ^ S.rx[3]) != S.rx[4]) {
            tx_nack();
            befehl_ende();
            return;
        }
        S.addr = (uint32_t)S.rx[0] << 24 | (uint32_t)S.rx[1] << 16 | (uint32_t)S.rx[2] << 8 | S.rx[3];
        tx_ack();
        S.phase = 2;
        S.rx_n = 0;
        return;
    case 2:
        if (S.cmd == 0x44) {   // Seitennummern (2 × Anzahl) + Prüfsumme
            const size_t soll = 2u + 2u * S.seiten_n + 1;   // N (2 Byte), Seiten, Prüfsumme
            if (S.rx_n < soll) return;
            uint8_t x = 0;
            for (size_t i = 0; i + 1 < soll; i++) x ^= S.rx[i];
            if (x != S.rx[soll - 1]) {
                tx_nack();
                befehl_ende();
                return;
            }
            if (S.seiten_n == 1) {
                const unsigned seite = (unsigned)(S.rx[2] << 8 | S.rx[3]);
                if (seite < sizeof S.flash / NSF_SEITE) memset(S.flash + seite * NSF_SEITE, 0xFF, NSF_SEITE);
                S.n_erase++;
                tx_ack();
            } else {
                tx_nack();
            }
            befehl_ende();
            return;
        }
        if (S.cmd == 0x11) {   // N und Komplement
            if (S.rx_n < 2) return;
            if ((uint8_t)(S.rx[0] ^ S.rx[1]) != 0xFF) {
                tx_nack();
                befehl_ende();
                return;
            }
            tx_ack();
            if (S.verfaelscht >= 0 && S.n_write > 0 && !S.gekippt) {   // Fehler im Flash nach dem Schreiben
                S.flash[S.verfaelscht] ^= 0x10;
                S.gekippt = true;
            }
            for (unsigned i = 0; i <= S.rx[0]; i++) tx_byte(lies_speicher(S.addr + i));
            S.n_read++;
            befehl_ende();
            return;
        }
        // 0x31: N, Daten, Prüfsumme
        if (S.rx_n == 1) {
            S.blk = (size_t)S.rx[0] + 1;
            return;
        }
        if (S.rx_n < S.blk + 2) return;
        {
            uint8_t x = 0;
            for (size_t i = 0; i < S.blk + 1; i++) x ^= S.rx[i];
            if (x != S.rx[S.blk + 1]) {
                tx_nack();
                befehl_ende();
                return;
            }
            if (S.addr % 4 || S.blk % 4 || S.blk > 256) {
                S.ausgerichtet_fehler++;
                tx_nack();
                befehl_ende();
                return;
            }
            if ((int)S.blk > S.max_block) S.max_block = (int)S.blk;
            if (S.addr >= NSF_FLASH_BASIS && S.addr + S.blk <= NSF_FLASH_BASIS + sizeof S.flash)
                for (size_t i = 0; i < S.blk; i++) S.flash[S.addr - NSF_FLASH_BASIS + i] &= S.rx[1 + i];   // NOR: nur Bits löschen
            S.n_write++;
            tx_ack();
            befehl_ende();
        }
        return;
    }
}

// ---------------------------------------------------------------- HAL für den Flasher
static void h_boot0(void *c, bool hoch)
{
    (void)c;
    S.boot0 = hoch;
    spur(hoch ? 'B' : 'b');
}

static void h_nrst(void *c, bool reset)
{
    (void)c;
    if (reset) {
        S.in_reset = true;
        S.bl_aktiv = false;
        spur('R');
    } else {
        S.in_reset = false;
        spur('r');
        // Beim Loslassen wird BOOT0 abgetastet
        S.synced = false;
        S.stumm = false;
        S.befehle = 0;
        S.phase = 0;
        S.rx_n = 0;
        if (S.lage == Z_APP && S.boot0) S.bl_aktiv = true;               // nBOOT_SEL = 0: BOOT0 wirkt
        else if (S.lage == Z_SWD_GESPERRT) S.bl_aktiv = false;           // BOOT0 bis zum POR erzwungen tief
        else if (S.lage == Z_LEER) S.bl_aktiv = false;                   // Bootloader nur nach POR; NRST bootet den leeren Flash
        else if (S.lage == Z_BEFEHL) S.bl_aktiv = false;
        if (!S.boot0) {
            S.app_gestartet = true;
            S.app_start_t = (int)S.uhr;
        }
    }
}

static void h_uart(void *c, bool gerade)
{
    (void)c;
    spur(gerade ? 'U' : 'u');
}
static void h_leeren(void *c)
{
    (void)c;
    S.tx_n = S.tx_o = 0;
}
static void h_senden(void *c, const uint8_t *d, size_t n)
{
    (void)c;
    for (size_t i = 0; i < n; i++) {
        if (n == 1 && d[i] == 0x7F) spur('S');   // Sync-Byte (einzeln gesendet)
        if (S.bl_aktiv) bl_byte(d[i]);
    }
}
static size_t h_lesen(void *c, uint8_t *d, size_t n, uint32_t timeout_ms)
{
    (void)c;
    size_t i = 0;
    while (i < n && S.tx_o < S.tx_n) d[i++] = S.tx[S.tx_o++];
    if (i < n) S.uhr += timeout_ms;   // Zeitüberschreitung kostet die Zeit
    return i;
}
static void h_warten(void *c, uint32_t ms)
{
    (void)c;
    S.uhr += ms;
}
static int64_t h_zeit(void *c)
{
    (void)c;
    return S.uhr;
}
static int g_prozent_letzt;
static int g_prozent_rueck;
static void h_fortschritt(void *c, int p, const char *t)
{
    (void)c;
    (void)t;
    if (p >= 0 && p < g_prozent_letzt) g_prozent_rueck++;
    if (p >= 0) g_prozent_letzt = p;
}

static const nsf_hal_t HAL = {NULL, h_boot0, h_nrst, h_uart, h_leeren, h_senden, h_lesen, h_warten, h_zeit, h_fortschritt};

static void sim_neu(int lage)
{
    memset(&S, 0, sizeof S);
    S.lage = lage;
    S.pid = NSF_PID_G071;
    S.bl_id = NSF_BL_ID_V114;
    S.verfaelscht = -1;
    S.uhr = 100000;
    memset(S.flash, lage == Z_LEER || lage == Z_BEFEHL ? 0xFF : 0x00, sizeof S.flash);   // App-Reste: 0x00 (muss gelöscht werden)
    S.bl_aktiv = lage == Z_LEER || lage == Z_BEFEHL;   // leerer Chip: nach POR im Bootloader. BEFEHL: Bootloader per Software-Reset
    g_prozent_letzt = 0;
    g_prozent_rueck = 0;
}

static uint8_t *abbild_neu(size_t n)
{
    uint8_t *a = malloc(n);
    uint32_t x = 12345;
    for (size_t i = 0; i < n; i++) {
        x = x * 1664525u + 1013904223u;
        a[i] = (uint8_t)(x >> 24);
    }
    return a;
}

static int zaehle(char a)
{
    int n = 0;
    for (int i = 0; i < S.n_spur; i++) n += S.spur[i].art == a;
    return n;
}

static int erste(char a)
{
    for (int i = 0; i < S.n_spur; i++)
        if (S.spur[i].art == a) return i;
    return -1;
}

static int letzte(char a)
{
    for (int i = S.n_spur - 1; i >= 0; i--)
        if (S.spur[i].art == a) return i;
    return -1;
}

// Pflichten nach jedem Ende: BOOT0 tief, 8N1 wiederhergestellt; bei Reset: BOOT0 tief VOR dem letzten Reset-Puls
static void ende_pflicht_(bool mit_reset, int zeile)
{
    if (S.n_spur && !(letzte('u') > letzte('U'))) printf("  (Zeile %d)\n", zeile);
    PRUEFE(!S.boot0);
    PRUEFE(letzte('u') > letzte('U'));
    if (mit_reset) {
        PRUEFE(letzte('R') >= 0 && letzte('r') > letzte('R'));
        PRUEFE(letzte('b') >= 0 && letzte('b') < letzte('R'));   // BOOT0 tief, erst dann Reset
        PRUEFE(S.app_gestartet);
    }
    PRUEFE(S.ausgefuehrt[0x21] == 0 && S.ausgefuehrt[0x73] == 0 && S.ausgefuehrt[0x82] == 0 && S.ausgefuehrt[0x92] == 0 &&
           S.ausgefuehrt[0x63] == 0 && S.ausgefuehrt[0x43] == 0);
    PRUEFE(S.verbotene == 0 && S.mass == 0 && S.mehr_seiten == 0 && S.ausgerichtet_fehler == 0);
}

// ---------------------------------------------------------------- Tests
#define ende_pflicht(r) ende_pflicht_(r, __LINE__)

static void test_normal(void)
{
    sim_neu(Z_APP);
    nsf_t f;
    nsf_init(&f);
    const size_t n = 20001;   // nicht durch 4 und nicht durch die Seitengröße teilbar
    uint8_t *a = abbild_neu(n);
    nsf_ergebnis_t e0 = nsf_flashen(&f, &HAL, NSF_START_RESET, a, n);
    if (e0 != NSF_OK) printf("  Ergebnis %d: %s (Befehle %d, erase %d, write %d)\n", e0, f.text, S.befehle, S.n_erase, S.n_write);
    PRUEFE(e0 == NSF_OK);
    PRUEFE(memcmp(S.flash, a, n) == 0);
    for (size_t i = n; i < (n + 3) / 4 * 4; i++) PRUEFE(S.flash[i] == 0xFF);   // Auffüllung
    PRUEFE(S.flash[(n + 3) / 4 * 4] == 0xFF);   // dahinter gelöscht, nicht der alte Inhalt
    PRUEFE(S.n_erase == (int)((n + NSF_SEITE - 1) / NSF_SEITE));
    PRUEFE(S.n_write == (int)(((n + 3) / 4 * 4 + 255) / 256));
    PRUEFE(S.max_block == 256);
    PRUEFE(S.n_read >= S.n_write + 1);   // Bootloader-ID und alles zurückgelesen
    PRUEFE(f.pid == 0x460 && f.bl_id == 0xB4);
    // Reihenfolge der Pins: BOOT0 hoch, Reset-Puls, 0x7F; am Ende BOOT0 tief, Reset-Puls
    PRUEFE(S.spur[0].art == 'U' && S.spur[1].art == 'B' && S.spur[2].art == 'R' && S.spur[3].art == 'r');
    PRUEFE(erste('S') > erste('r'));
    PRUEFE(zaehle('R') == 2 && zaehle('r') == 2);
    ende_pflicht(true);
    PRUEFE(S.ausgefuehrt[0x00] == 1 && S.ausgefuehrt[0x02] == 1 && S.ausgefuehrt[0x44] == S.n_erase && S.ausgefuehrt[0x31] == S.n_write);
    PRUEFE(g_prozent_rueck == 0);   // Fortschritt läuft nur vorwärts
    // 2-s-Sperre: sofort danach kein neuer Aufruf, ohne dass ein Pin sich bewegt
    int spuren = S.n_spur;
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_GESPERRT);
    PRUEFE(S.n_spur == spuren);
    S.uhr += 1999;
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_GESPERRT);
    PRUEFE(S.n_spur == spuren);
    // Nach den 2 s geht es wieder (der Chip startet jetzt in den Bootloader über BOOT0)
    S.uhr += 1;
    S.app_gestartet = false;
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_OK);
    // Der Abstand zwischen zwei Reset-Pulsen ist mindestens 2 s
    // (letzter Reset des ersten Laufs gegen ersten Reset des zweiten Laufs; die beiden Läufe stehen hintereinander in der Spur)
    int64_t t_ende1 = -1, t_start2 = -1;
    int idx_u = -1;
    for (int i = 0; i < S.n_spur; i++)
        if (S.spur[i].art == 'U') idx_u = i;   // Start des zweiten Laufs (letztes 'U')
    for (int i = 0; i < idx_u; i++)
        if (S.spur[i].art == 'R') t_ende1 = S.spur[i].t;
    for (int i = idx_u; i < S.n_spur && t_start2 < 0; i++)
        if (S.spur[i].art == 'R') t_start2 = S.spur[i].t;
    PRUEFE(t_ende1 >= 0 && t_start2 - t_ende1 >= 2000);
    free(a);
}

static void test_erstflash_ohne_reset(void)
{
    sim_neu(Z_LEER);
    nsf_t f;
    nsf_init(&f);
    const size_t n = 4096 + 5;
    uint8_t *a = abbild_neu(n);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_OHNE_RESET, a, n) == NSF_OK);
    PRUEFE(memcmp(S.flash, a, n) == 0);
    // vor dem Ende kein NRST: der erste Reset-Puls kommt nach dem letzten Schreiben
    PRUEFE(zaehle('R') == 1 && zaehle('r') == 1);
    PRUEFE(erste('R') > erste('S'));
    PRUEFE(S.n_write > 0);
    PRUEFE(S.app_gestartet);
    ende_pflicht(true);
    // Chip antwortet nicht (Bootloader nicht aktiv): KEIN_SYNC, KEIN NRST, BOOT0 tief, Hinweis auf Netz aus/ein
    sim_neu(Z_LEER);
    S.bl_aktiv = false;
    nsf_init(&f);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_OHNE_RESET, a, n) == NSF_KEIN_SYNC);
    PRUEFE(zaehle('R') == 0 && zaehle('r') == 0);
    PRUEFE(strstr(f.text, "Netz aus/ein") != NULL);
    ende_pflicht(false);
    PRUEFE(zaehle('S') >= 2);   // es wurde mehrfach versucht
    free(a);
}

static void test_befehl_start(void)
{
    sim_neu(Z_BEFEHL);
    nsf_t f;
    nsf_init(&f);
    const size_t n = 3000;
    uint8_t *a = abbild_neu(n);
    int64_t t0 = S.uhr;
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_BEFEHL, a, n) == NSF_OK);
    PRUEFE(memcmp(S.flash, a, n) == 0);
    // kein NRST vor dem Ende, mindestens 100 ms vor der ersten 0x7F
    PRUEFE(erste('R') > erste('S'));
    PRUEFE(S.spur[erste('S')].t - t0 >= 100);
    PRUEFE(zaehle('B') == 0);   // BOOT0 wird nicht gesetzt
    ende_pflicht(true);
    free(a);
}

static void test_reset_ohne_antwort(void)
{
    // BOOT0 + NRST, aber der Chip antwortet nicht (nach SWD-Zugriff)
    sim_neu(Z_SWD_GESPERRT);
    nsf_t f;
    nsf_init(&f);
    uint8_t *a = abbild_neu(1000);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, 1000) == NSF_KEIN_SYNC);
    PRUEFE(strstr(f.text, "SWD") != NULL);
    ende_pflicht(true);   // BOOT0 tief, Reset danach
    PRUEFE(S.n_erase == 0 && S.n_write == 0);
    free(a);
}

// Fehler an jeder Stelle des Ablaufs
static void test_fehlerstellen(void)
{
    const size_t n = 6000;
    uint8_t *a = abbild_neu(n);
    // Befehlszahl eines fehlerfreien Laufs
    sim_neu(Z_APP);
    nsf_t f;
    nsf_init(&f);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_OK);
    int gesamt = 0;
    for (int c = 0; c < 256; c++) gesamt += S.ausgefuehrt[c];
    PRUEFE(gesamt > 10);
    for (int i = 1; i <= gesamt; i++) {
        sim_neu(Z_APP);
        S.nack_bei = i;
        nsf_init(&f);
        nsf_ergebnis_t e = nsf_flashen(&f, &HAL, NSF_START_RESET, a, n);
        if (e == NSF_OK) {
            printf("FEHLER: NACK bei Befehl %d wurde nicht bemerkt\n", i);
            fehler++;
        }
        PRUEFE(e == NSF_NACK || e == NSF_PROTOKOLL || e == NSF_ZEIT);
        ende_pflicht(true);
        PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_GESPERRT);   // Sperre gilt auch nach Fehlern
        // Nach einem Fehler steht höchstens bis zum Fehler Neues im Flash: nie wurde danach weiter geschrieben
        PRUEFE(S.n_write <= (int)((n + 255) / 256));

        sim_neu(Z_APP);
        S.schweigt_ab = i;
        nsf_init(&f);
        e = nsf_flashen(&f, &HAL, NSF_START_RESET, a, n);
        if (e == NSF_OK) {
            printf("FEHLER: Schweigen ab Befehl %d wurde nicht bemerkt\n", i);
            fehler++;
        }
        PRUEFE(e == NSF_ZEIT);
        ende_pflicht(true);
    }
    // Erstflash ohne Reset (leerer Chip) und Start nach BEFEHL: nach gelungenem Sync endet jeder Fehler mit BOOT0 tief und Reset
    for (int lauf = 0; lauf < 2; lauf++) {
        const nsf_start_t st = lauf ? NSF_START_BEFEHL : NSF_START_OHNE_RESET;
        for (int i = 1; i <= gesamt; i++) {
            for (int art = 0; art < 2; art++) {
                sim_neu(lauf ? Z_BEFEHL : Z_LEER);
                if (art) S.schweigt_ab = i;
                else S.nack_bei = i;
                nsf_init(&f);
                nsf_ergebnis_t e = nsf_flashen(&f, &HAL, st, a, n);
                if (e == NSF_OK) {
                    printf("FEHLER: Fehler bei Befehl %d (Start %d) nicht bemerkt\n", i, lauf);
                    fehler++;
                }
                PRUEFE(e == (art ? NSF_ZEIT : NSF_NACK) || e == NSF_PROTOKOLL || e == NSF_ZEIT);
                ende_pflicht(true);
                if (lauf == 0) PRUEFE(zaehle('R') == 1);   // der einzige Reset ist der am Ende
            }
        }
    }
    // keine Antwort auf 0x7F: KEIN_SYNC
    sim_neu(Z_APP);
    S.kein_wurzel = true;
    nsf_init(&f);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_KEIN_SYNC);
    ende_pflicht(true);
    free(a);
}

static void test_pruefen_und_ids(void)
{
    const size_t n = 5000;
    uint8_t *a = abbild_neu(n);
    nsf_t f;
    // Prüffehler: ein Byte kippt nach dem Schreiben
    sim_neu(Z_APP);
    S.verfaelscht = 4321;
    nsf_init(&f);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_PRUEFFEHLER);
    ende_pflicht(true);
    PRUEFE(strstr(f.text, "Prüfung") != NULL);
    // falscher Chip
    sim_neu(Z_APP);
    S.pid = 0x0447;
    nsf_init(&f);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_ID_FALSCH);
    PRUEFE(S.n_erase == 0 && S.n_write == 0);
    ende_pflicht(true);
    // falsche Bootloader-Version
    sim_neu(Z_APP);
    S.bl_id = 0xB3;
    nsf_init(&f);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, n) == NSF_BL_ID_FALSCH);
    PRUEFE(S.n_erase == 0 && S.n_write == 0);
    ende_pflicht(true);
    // kein Abbild, zu großes Abbild: kein Pin, keine UART-Umschaltung
    sim_neu(Z_APP);
    nsf_init(&f);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, NULL, 0) == NSF_KEIN_ABBILD);
    PRUEFE(strcmp(f.text, "kein STM32-Abbild eingebettet") == 0);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, a, NSF_FLASH_MAX + 1) == NSF_ABBILD_GROSS);
    PRUEFE(S.n_spur == 0);
    // Abbild genau so groß wie der Flash geht
    uint8_t *gross = abbild_neu(NSF_FLASH_MAX);
    PRUEFE(nsf_flashen(&f, &HAL, NSF_START_RESET, gross, NSF_FLASH_MAX) == NSF_OK);
    PRUEFE(memcmp(S.flash, gross, NSF_FLASH_MAX) == 0);
    PRUEFE(S.n_erase == (int)(NSF_FLASH_MAX / NSF_SEITE));
    ende_pflicht(true);
    free(gross);
    free(a);
}

static void test_kennung(void)
{
    uint8_t d[1000];
    for (size_t i = 0; i < 996; i++) d[i] = (uint8_t)(i * 7 + 3);
    const uint32_t c = rr_crc32(0, d, 996);
    d[996] = (uint8_t)c;
    d[997] = (uint8_t)(c >> 8);
    d[998] = (uint8_t)(c >> 16);
    d[999] = (uint8_t)(c >> 24);
    uint32_t k = 0;
    PRUEFE(nsf_abbild_kennung(d, 1000, &k) && k == c);   // die letzten 4 Byte (Little Endian), nicht der CRC über die ganze Datei
    PRUEFE(k != rr_crc32(0, d, 1000));
    d[10] ^= 1;   // Abbild verändert
    PRUEFE(!nsf_abbild_kennung(d, 1000, &k));
    d[10] ^= 1;
    d[999] ^= 1;  // CRC verändert
    PRUEFE(!nsf_abbild_kennung(d, 1000, &k));
    PRUEFE(!nsf_abbild_kennung(d, 7, &k) && !nsf_abbild_kennung(NULL, 1000, &k));
    // Auto-Entscheid mit dieser Kennung: HALLO meldet dieselben 4 Byte = gleich
    d[999] ^= 1;
    rr_hallo_antwort_t h = {.fw_version = 0x0100, .bild_crc = c};
    rr_status_t s;
    memset(&s, 0, sizeof s);
    s.zustand = RR_Z_STANDBY;
    s.t_kaffee = s.t_dampf = 3000;
    PRUEFE(nsf_auto_pruefen(true, k = c, true, &h, true, &s, 0) == NSF_AUTO_GLEICH);
    h.bild_crc = c ^ 1;
    PRUEFE(nsf_auto_pruefen(true, k, true, &h, true, &s, 0) == NSF_AUTO_JA);
}

static void test_automatik(void)
{
    rr_hallo_antwort_t h = {.fw_version = 0x0100, .bild_crc = 111};
    rr_status_t s;
    memset(&s, 0, sizeof s);
    s.zustand = RR_Z_STANDBY;
    s.t_kaffee = 3000;
    s.t_dampf = 5999;
    PRUEFE(nsf_auto_pruefen(true, 222, true, &h, true, &s, 0) == NSF_AUTO_JA);
    PRUEFE(nsf_auto_pruefen(false, 222, true, &h, true, &s, 0) == NSF_AUTO_KEIN_ABBILD);
    PRUEFE(nsf_auto_pruefen(true, 111, true, &h, true, &s, 0) == NSF_AUTO_GLEICH);
    PRUEFE(nsf_auto_pruefen(true, 222, false, &h, true, &s, 0) == NSF_AUTO_KEIN_STATUS);
    PRUEFE(nsf_auto_pruefen(true, 222, true, &h, false, &s, 0) == NSF_AUTO_KEIN_STATUS);
    PRUEFE(nsf_auto_pruefen(true, 222, true, &h, true, &s, NSF_AUTO_VERSUCHE) == NSF_AUTO_VERSUCHE_VERBRAUCHT);
    s.t_dampf = 6000;   // genau 60 °C ist nicht kalt
    PRUEFE(nsf_auto_pruefen(true, 222, true, &h, true, &s, 0) == NSF_AUTO_NICHT_KALT);
    s.t_dampf = 3000;
    s.t_kaffee = RR_T_UNGUELTIG;   // unbekannte Temperatur gilt nicht als kalt
    PRUEFE(nsf_auto_pruefen(true, 222, true, &h, true, &s, 0) == NSF_AUTO_NICHT_KALT);
    s.t_kaffee = 3000;
    for (int z = 0; z <= RR_Z_FEHLER; z++) {
        s.zustand = (uint8_t)z;
        PRUEFE((nsf_auto_pruefen(true, 222, true, &h, true, &s, 0) == NSF_AUTO_JA) == (z == RR_Z_STANDBY));
    }
}

int main(void)
{
    test_normal();
    test_erstflash_ohne_reset();
    test_befehl_start();
    test_reset_ohne_antwort();
    test_fehlerstellen();
    test_pruefen_und_ids();
    test_automatik();
    test_kennung();
    printf("flash_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
