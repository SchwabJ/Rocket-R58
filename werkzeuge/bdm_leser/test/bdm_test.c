// Host-Test des Kerns gegen den nachgebildeten Chip. Bindet den Kern als Quelltext ein, damit auch die internen
// Funktionen (vor allem die Befehlssperre) geprüft werden.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../kern/bdm_kern.c"
#include "../kern/bdm_dienst.h"
#include "s08_modell.h"

static unsigned pruefungen, fehler;
static const char *fall = "";

static void pruefe_(bool ok, const char *was, int zeile)
{
    pruefungen++;
    if (ok) return;
    if (fehler++ < 25) printf("  FEHLER %s, Zeile %d: %s\n", fall, zeile, was);
}
#define P(x) pruefe_((x), #x, __LINE__)

static sim_einstellung_t e;
static bdm_t b;
static bdm_befund_t f;

// Pinlaufzeiten sind als CPU-Takte bei 240 MHz angegeben, die Zeit bleibt bei 160 MHz (C3) dieselbe.
#define PIN(takte) ((uint32_t)(takte) * SIM_MHZ / 240u)
// Bis hierher muss immer gelesen werden, darüber darf der Kern auch sauber ablehnen
#define VOLL_BIS (SIM_MHZ < 240 ? 8.4e6 : 12e6)

static void neu(void) { sim_grundwerte(&e); }

static void verbinden_(void)
{
    sim_start(&e);
    bdm_start(&b, false);
    bdm_verbinden(&b, &f);
}

static bool lesen_stimmt(uint16_t a, uint32_t n)
{
    uint8_t w[BDM_BLOCK_MAX];
    if (bdm_block(&b, a, n, w) != BDM_OK) return false;
    return memcmp(w, a >= 0x8000 ? &sim_flash[a - 0x8000] : &sim_eeprom[a - 0x3100], n) == 0;
}

// Nach einem Fehlschlag: BKGD low, und der Kern spricht den Chip nicht mehr an
static void ist_zu(void)
{
    const uint32_t vorher = sim_bericht()->befehle, sync = sim_bericht()->syncs;
    uint8_t w[64], x[3];
    bdm_befund_t g;
    P(sim_ist_low_gehalten());
    P(bdm_block(&b, 0x8000, 1, w) == BDM_ZUSTAND);
    P(bdm_register_lesen(&b, w) == BDM_ZUSTAND);
    P(bdm_abschluss(&b, x, x, x, x) == BDM_ZUSTAND);
    bdm_verbinden(&b, &g);
    P(g.ergebnis == BDM_ZUSTAND);
    P(sim_bericht()->befehle == vorher && sim_bericht()->syncs == sync);
    P(sim_ist_low_gehalten());
    P(sim_fehlerfrei());
}

static void alles_lesen(void)
{
    uint8_t w[BDM_REGISTER_MAX * BDM_REGISTER_LESEN], a[3], c[3], d[3], s[3];
    P(f.ergebnis == BDM_OK && f.urteil == BDM_OFFEN && b.zustand == BDM_Z_OFFEN);
    P(f.n_sync == 8 && f.n_status == 16 && f.n_sdidh == 16 && f.n_sdidl == 16 && f.n_srs == 16);
    P(f.n_fclkdiv == 3 && f.n_fstat == 3 && f.n_fsec == 3 && f.n_nvfsec == 3);
    P(lesen_stimmt(0x8000, 128));
    P(lesen_stimmt(0xFF80, 128));
    P(lesen_stimmt(0x3100, 128));
    P(lesen_stimmt(0x31FF, 1));
    P(bdm_register_lesen(&b, w) == BDM_OK);
    P(w[0] == 0x0C && w[1] == 0x0C && w[42] == 0x88 && w[43] == 0x88);
    P(bdm_abschluss(&b, a, c, d, s) == BDM_OK);
    P(a[2] == 0 && c[2] == 0x80 && d[2] == 0 && s[2] == 0xC8);
    P(b.wiederholt == 0);
    P(sim_bericht()->sperre_us < 400);  // höchstens ein Befehl je Sperre
    P(sim_bericht()->abbrueche == 0);
    P(sim_bericht()->register_flash <= 24);  // 0x3020–0x302F nur wenige Male
    P(b.zustand == BDM_Z_FERTIG);
    ist_zu();
}

static void offen(void)
{
    static const double takt[] = {4.05e6, 6e6, 7.6e6, 8e6, 8.4e6, 10e6, 11.9e6};
    static const double schwelle[] = {0.35, 0.5, 0.75};
    static const double pf[] = {25, 80, 200};
    uint32_t phase = 1, voll = 0;
    for (int t = 0; t < 7; t++)
        for (int s = 0; s < 9; s++)
            for (int k = 0; k < 3; k++) {
                neu();
                e.takt_hz = takt[t];
                e.schwelle_chip = schwelle[s % 3];
                e.schwelle_esp = schwelle[s / 3] == 0.35 ? 0.25 : schwelle[s / 3];
                e.pf = pf[k];
                e.phase = phase++;
                e.verzug_aus = PIN(6 + phase % 5 * 6);   // 25…125 ns
                e.verzug_ein = PIN(4 + phase % 3 * 5);
                if (phase % 2) e.serie_ohm = 470;       // freiwilliger Reihenwiderstand
                if (phase % 4 == 0) e.extern_kohm = 2.2;  // Ersatzweg mit Pull-up
                e.pullup_kohm = phase % 3 ? 50 : 30;
                verbinden_();
                if (takt[t] <= VOLL_BIS && (pf[k] <= 80 || (takt[t] <= 8.4e6 && e.serie_ohm == 0))) {
                    alles_lesen();
                    voll++;
                } else {  // sehr lange Leitung bei hohem Takt oder mit 470 Ω: richtig lesen oder sauber scheitern
                    if (f.urteil == BDM_OFFEN) P(lesen_stimmt(0x8000, 128) || b.zustand == BDM_Z_FEHLER);
                    else P(b.zustand == BDM_Z_FEHLER && sim_ist_low_gehalten());
                    P(f.urteil != BDM_GESPERRT && sim_harmlos() && sim_bericht()->gegeneinander == 0);
                }
            }
    P(voll >= (SIM_MHZ < 240 ? 100 : 140));
}

// Langsame Pins: Der eigene High-Impuls nach dem SYNC kommt erst an, wenn der Kern schon auf die Antwort wartet
static void laufzeit(void)
{
    for (uint32_t phase = 1; phase <= 20; phase++) {
        neu();
        e.phase = phase;
        e.verzug_aus = PIN(60);
        e.verzug_ein = 5;
        verbinden_();
        alles_lesen();
        P(b.laufzeit >= PIN(70));
    }
    neu();
    e.verzug_aus = PIN(90);  // über 3 BDC-Takte: ablehnen
    e.verzug_ein = PIN(40);
    verbinden_();
    P(f.ergebnis == BDM_PEGELFEHLER && sim_bericht()->befehle == 0);
    ist_zu();
}

static void drift(void)
{
    // Takt läuft nach dem SYNC weg
    int von = 0, bis = 0;
    for (int p = -40; p <= 40; p++) {
        bool gut = true;
        for (uint32_t phase = 1; phase <= 6; phase++) {
            neu();
            e.phase = phase * 77;
            e.schwelle_chip = phase % 2 ? 0.35 : 0.75;
            verbinden_();
            sim_einstellung()->drift = 1 + p / 100.0;
            sim_einstellung()->drift_ab = sim_bericht()->befehle + 1;
            gut = gut && lesen_stimmt(0x9000, 64) && sim_fehlerfrei();
        }
        if (p >= -5 && p <= 5) P(gut);
        if (gut && von == 0) von = p;
        if (gut) bis = p;
        if (!gut && p > 0) break;
        if (!gut) von = 0;
    }
    printf("  Takt darf nach dem SYNC um %d … +%d %% weglaufen\n", von, bis);
    // Der nächste Block misst neu und lehnt mehr als 5 % ab
    neu();
    verbinden_();
    sim_einstellung()->drift = 1.045;
    sim_einstellung()->drift_ab = sim_bericht()->befehle + 1;
    P(lesen_stimmt(0x9000, 8) && lesen_stimmt(0x9008, 8));
    neu();
    verbinden_();
    sim_einstellung()->drift = 1.08;
    sim_einstellung()->drift_ab = sim_bericht()->befehle + 1;
    uint8_t w[8];
    P(bdm_block(&b, 0x9000, 8, w) == BDM_OK);
    P(bdm_block(&b, 0x9008, 8, w) == BDM_SYNC_SCHWANKT);
    ist_zu();
}

// So viele CPU-Takte darf jeder Pin- und Zeitzugriff kosten. Im Maschinencode sind es an der engsten Stelle rund 7
// (13 für die zwei Zugriffe um die eigene Flanke, siehe LIESMICH.md).
static void aufwand(void)
{
    static const double takt[] = {4.05e6, 8e6, 8.4e6, 11.9e6};
    for (int t = 0; t < 4; t++) {
        uint32_t bis = 0;
        for (uint32_t a = 1; a <= 80; a++) {
            bool gut = true;
            for (uint32_t phase = 1; phase <= 4; phase++) {
                neu();
                e.takt_hz = takt[t];
                e.aufwand = a;
                e.phase = phase * 31 + a;
                verbinden_();
                gut = gut && f.urteil == BDM_OFFEN && lesen_stimmt(0x9000, 16) && b.wiederholt == 0;
                P(sim_harmlos());
            }
            if (!gut) break;
            bis = a;
        }
        printf("  %.2f MHz: bis %u CPU-Takte je Zugriff\n", takt[t] / 1e6, bis);
        P(bis >= (takt[t] <= VOLL_BIS ? 8 : 4));
    }
}

static void takt_grenzen(void)
{
    static const double schlecht[] = {3.9e6, 12.4e6, 16e6, 20e6, 1e6};
    for (int i = 0; i < 5; i++) {
        neu();
        e.takt_hz = schlecht[i];
        verbinden_();
        P(f.ergebnis == BDM_TAKT_BEREICH && f.urteil == BDM_KEIN_URTEIL);
        P(sim_bericht()->befehle == 0);
        ist_zu();
    }
    neu();
    e.sync_wackeln = 0.03;
    verbinden_();
    P(f.ergebnis == BDM_SYNC_SCHWANKT && sim_bericht()->befehle == 0);
    ist_zu();
    neu();
    e.sync_wackeln = 0.01;
    verbinden_();
    P(f.ergebnis == BDM_OK && f.urteil == BDM_OFFEN);
}

static void gesperrt(void)
{
    static const uint8_t fsec[] = {0xFC, 0xFD, 0xFF, 0x3C, 0xBD, 0x00};  // alle drei Muster, auch mit Schlüsselbits
    for (int i = 0; i < 6; i++) {
        neu();
        e.fsec = fsec[i];
        verbinden_();
        P(f.ergebnis == BDM_OK && f.urteil == BDM_GESPERRT && b.zustand == BDM_Z_GESPERRT);
        P(f.fsec[0] == fsec[i] && f.n_nvfsec == 0);
        P(sim_bericht()->speicher == 0);  // kein Zugriff auf Flash oder EEPROM
        ist_zu();
    }
}

static void kein_chip(void)
{
    neu();
    e.art = SIM_KEIN_CHIP_HIGH;
    verbinden_();
    P(f.ergebnis == BDM_KEINE_ANTWORT && f.urteil == BDM_KEIN_URTEIL && b.zustand == BDM_Z_FEHLER);
    ist_zu();
    neu();
    e.art = SIM_KEIN_CHIP_LOW;
    verbinden_();
    P(f.ergebnis == BDM_LEITUNG_LOW && f.urteil == BDM_KEIN_URTEIL && b.zustand == BDM_Z_HALTEN);
    P(sim_ist_low_gehalten() && sim_fehlerfrei());
    neu();
    e.art = SIM_KURZSCHLUSS_33;
    verbinden_();
    P(f.ergebnis == BDM_LEITUNG_HIGH && f.urteil == BDM_KEIN_URTEIL);
    ist_zu();
    neu();
    e.ohne_spannung = true;  // Draht 3V3 fehlt: nie high treiben
    verbinden_();
    P(f.ergebnis == BDM_LEITUNG_LOW && sim_fehlerfrei());
}

static void bruecke(void)
{
    neu();
    e.bruecke = true;
    verbinden_();
    P(f.ergebnis == BDM_LEITUNG_LOW && b.zustand == BDM_Z_HALTEN);
    P(sim_ist_low_gehalten() && sim_fehlerfrei() && sim_bericht()->befehle == 0);
    sim_bruecke_ziehen();
    bdm_verbinden(&b, &f);
    alles_lesen();
    // ESP startete ohne Brücke: BKGD war high, der Chip kann normal gestartet sein
    neu();
    sim_start(&e);
    bdm_start(&b, true);
    bdm_verbinden(&b, &f);
    P(f.ergebnis == BDM_ZUSTAND && f.urteil == BDM_KEIN_URTEIL);
    P(sim_ist_low_gehalten() && sim_bericht()->befehle == 0 && sim_bericht()->syncs == 0);
}

static void leitungstest(void)
{
    static const struct { sim_art_t art; bool bruecke, ohne; double extern_kohm; uint8_t pd, pu, tr; } t[] = {
        {SIM_CHIP, false, true, 0, 0, 1, 0},             // Pin offen
        {SIM_CHIP, true, true, 0, 0, 0, 0},              // Brücke nach GND
        {SIM_KEIN_CHIP_HIGH, false, false, 0, 1, 1, 0},  // Pull-up 2,2 kΩ
        {SIM_KURZSCHLUSS_33, false, false, 0, 1, 1, 1},  // Kurzschluss nach 3,3 V
    };
    for (int i = 0; i < 4; i++) {
        neu();
        e.art = t[i].art;
        e.bruecke = t[i].bruecke;
        e.ohne_spannung = t[i].ohne;
        sim_start(&e);
        bdm_start(&b, false);
        bdm_leitung_t l;
        P(bdm_leitungstest(&b, &l) == BDM_OK);
        P(l.pulldown == t[i].pd && l.pullup == t[i].pu && l.getrieben == t[i].tr);
        P(sim_ist_low_gehalten() && sim_fehlerfrei());
    }
}

static void leer(void)
{
    neu();
    e.art = SIM_CHIP;
    e.fsec = 0xFF;  // fabrikneu: gilt als gesperrt
    verbinden_();
    P(f.urteil == BDM_GESPERRT);
    neu();
    e.art = SIM_LEER_OFFEN;
    verbinden_();
    P(f.urteil == BDM_OFFEN && lesen_stimmt(0x8000, 128) && lesen_stimmt(0xFF80, 128));
    P(sim_flash[0] == 0xFF && sim_flash[0x7F7F] == 0xFE);
}

static void kein_urteil(void)
{
    neu();
    e.laeuft = true;
    verbinden_();
    P(f.ergebnis == BDM_STATUSFEHLER && f.urteil == BDM_LAEUFT && f.n_status == 16 && f.n_sdidh == 0);
    ist_zu();
    static const uint8_t status[] = {0x88, 0xC0, 0xC9, 0xCA, 0xFF, 0xCC};
    for (int i = 0; i < 6; i++) {
        neu();
        e.status = status[i];
        verbinden_();
        P(f.ergebnis == BDM_STATUSFEHLER && f.urteil == BDM_KEIN_URTEIL && f.status[0] == status[i]);
        P(sim_bericht()->lese_befehle == 0);
        ist_zu();
    }
    // Kennung falsch oder wechselnd
    static const sim_flip_t flip[] = {{0x3003, 0x01, 16, 16}, {0x3003, 0x40, 1, 99}, {0x3002, 0x04, 7, 7},
        {0x3002, 0x04, 1, 99}, {0x3000, 0x40, 9, 9}, {0x3000, 0x80, 1, 99}, {0x3000, 0x01, 1, 99}};
    for (int i = 0; i < 7; i++) {
        neu();
        e.flip[0] = flip[i];
        verbinden_();
        P(f.ergebnis == BDM_OK && f.urteil == BDM_KEIN_URTEIL && f.n_srs == 16 && f.n_fsec == 0);
        ist_zu();
    }
    neu();
    e.srs = 0xC2;  // RESET-Pin mitgesetzt (C1), erlaubt
    verbinden_();
    P(f.urteil == BDM_OFFEN);
    neu();
    e.flip[0] = (sim_flip_t){0x3002, 0x50, 1, 99};  // reservierte Bits 7–4
    verbinden_();
    P(f.urteil == BDM_OFFEN);
}

static void unklar(void)
{
    static const struct { uint8_t fstat, fclkdiv; bdm_urteil_t u; } t[] = {
        {0x83, 0x00, BDM_RESETFEHLER}, {0x81, 0x00, BDM_UNKLAR}, {0xA0, 0x00, BDM_UNKLAR}, {0x00, 0x00, BDM_UNKLAR},
        {0x80, 0x80, BDM_UNKLAR}, {0x80, 0x0F, BDM_UNKLAR}, {0xFF, 0xFF, BDM_RESETFEHLER}};
    for (int i = 0; i < 7; i++) {
        neu();
        e.fstat = t[i].fstat;
        e.fclkdiv = t[i].fclkdiv;
        verbinden_();
        P(f.ergebnis == BDM_OK && f.urteil == t[i].u && f.n_fsec == 0);
        P(sim_bericht()->speicher == 0);
        ist_zu();
    }
    static const int nv[] = {0xFF, 0xBE, 0x7E, 0x3E, 0xFC};  // weicht in Maske 0xC3 ab
    for (int i = 0; i < 5; i++) {
        neu();
        e.nvfsec = nv[i];
        verbinden_();
        P(f.urteil == BDM_UNKLAR);
        ist_zu();
    }
    neu();
    e.nvfsec = 0xC2;  // nur Bits 5–2 verschieden
    verbinden_();
    P(f.urteil == BDM_OFFEN);
    static const sim_flip_t flip[] = {{0x3021, 0x01, 2, 2}, {0x3020, 0x01, 3, 3}, {0x3026, 0x10, 2, 2}, {0xFF7F, 0x02, 3, 3}};
    for (int i = 0; i < 4; i++) {
        neu();
        e.flip[0] = flip[i];
        verbinden_();
        P(f.ergebnis == BDM_OK && f.urteil == BDM_UNKLAR);
        ist_zu();
    }
}

static void reset_mittendrin(void)
{
    for (uint32_t n = 1; n < 40; n += 3) {
        neu();
        verbinden_();
        const uint32_t vorher = sim_bericht()->befehle;
        sim_einstellung()->reset_ab = vorher + n;
        sim_einstellung()->reset_danach = n % 2;
        uint8_t w[64];
        P(bdm_block(&b, 0xA000, 64, w) == BDM_STATUSFEHLER);
        P(b.letzter_status == 0x00 && b.zustand == BDM_Z_FEHLER);  // stumm liest sich auch als 0: der Pull-up ist langsam
        P(sim_bericht()->befehle <= vorher + n + 1);  // sofort Schluss
        P(sim_bericht()->chip_starts == 1);
        ist_zu();
    }
}

// Die CPU bleibt an jeder denkbaren Stelle eines Befehls stehen. Nie darf der Chip dadurch einen anderen Befehl sehen,
// und ein als gut gemeldetes Byte muss stimmen. Die Adressen enthalten Bytes, die für sich ein Befehl wären.
static void stillstand(void)
{
    static const double takt[] = {8e6, 4.05e6, 11.9e6};
    static const uint16_t adresse[] = {0xC0C1, 0xC110, 0x9008, 0xC418, 0x8008, 0xD5D6, 0x3150, 0xFFFF, 0x8000};
    static const uint32_t takte[] = {PIN(60), PIN(200), PIN(1200), PIN(18000)};  // 2, 7, 40 und 600 BDC-Takte
    uint32_t laeufe = 0, e0 = 0, gegen = 0;
    for (int a = 0; a < 9; a++)
        for (int k = 0; k < 4; k++)
            for (uint32_t n = 1, ende = 400; n <= ende; n++) {
                if (n == 1) {
                    neu();
                    e.phase = (uint32_t)(a * 4 + k + 1);
                    e.takt_hz = takt[a % 3];
                    verbinden_();
                }
                sim_zaehler_null();
                b.wiederholt = 0;
                sim_einstellung()->halt_befehl = 2;  // 1 ist das SYNC des Blocks
                sim_einstellung()->halt_aufruf = n;
                sim_einstellung()->halt_takte = takte[k];
                sim_stoerung_scharf();
                uint8_t w = 0;
                const uint16_t x = adresse[a];
                const bdm_ergebnis_t r = bdm_block(&b, x, 1, &w);
                P(sim_harmlos() && sim_bericht()->e0_verworfen <= 1 && sim_bericht()->gegeneinander <= 1);
                if (k == 0) P(sim_fehlerfrei());  // 0,25 µs Stillstand bleiben ganz folgenlos
                e0 += sim_bericht()->e0_verworfen;
                gegen += sim_bericht()->gegeneinander;
                P(r == BDM_OK && w == (x >= 0x8000 ? sim_flash[x - 0x8000] : sim_eeprom[x - 0x3100]));
                if (n == 1) ende = 330;
                laeufe++;
            }
    P(laeufe > 10000);
    printf("  %u Läufe, davon 0xE0 ohne Adresse abgebrochen %u, kurz gegeneinander getrieben %u\n", laeufe, e0, gegen);
}

static void leitungsstoerung(void)
{
    static const uint16_t adresse[] = {0xC0C1, 0xFFFF, 0x9008, 0x3108};
    uint32_t erkannt = 0;
    for (int a = 0; a < 4; a++)
        for (uint32_t n = 1; n <= 24; n++) {  // Befehl und Adresse
            neu();
            e.phase = n;
            verbinden_();
            sim_einstellung()->low_befehl = 2;
            sim_einstellung()->low_flanke = n;
            sim_stoerung_scharf();
            const bool gut = lesen_stimmt(adresse[a], 1);
            P(gut && sim_harmlos() && (n == 8 || sim_bericht()->e0_verworfen == 0));
            erkannt += b.wiederholt;
        }
    P(erkannt > 40);  // jede gesendete 1 wurde zurückgelesen
    // Die Störung endet zwischen dem Abtasten des Chips und dem Zurücklesen: Wer zu spät zurückliest, merkt nichts
    for (int a = 0; a < 4; a++)
        for (uint32_t n = 1; n <= 24; n++)
            for (uint32_t phase = 1; phase <= 40; phase++) {
                neu();
                e.phase = phase;
                verbinden_();
                sim_einstellung()->low_befehl = 2;
                sim_einstellung()->low_flanke = n;
                sim_stoerung_scharf();
                P(lesen_stimmt(adresse[a], 1) && sim_harmlos());
            }
    // Dauerstörung: nach vier Versuchen Schluss
    neu();
    verbinden_();
    sim_einstellung()->low_befehl = 2;
    sim_einstellung()->low_flanke = 3;
    sim_einstellung()->stoer_oft = 100;
    sim_stoerung_scharf();
    uint8_t w;
    P(bdm_block(&b, 0x8000, 1, &w) == BDM_PEGELFEHLER);
    P(b.wiederholt == 4 && b.zustand == BDM_Z_FEHLER);
    ist_zu();
}

static void nur_lesen(void)
{
    neu();
    verbinden_();
    uint32_t erlaubt = 0;
    for (uint32_t code = 0; code < 256; code++) {
        const uint32_t vorher = sim_bericht()->befehle;
        uint8_t s = 0, w = 0;
        const bdm_ergebnis_t r = befehl(&b, (uint8_t)code, 0x8000, &s, &w);
        if (r == BDM_OK) erlaubt++;
        P((r == BDM_OK) == (code == STATUS_LESEN || code == BYTE_LESEN));
        P(sim_bericht()->befehle == vorher + (r == BDM_OK));
    }
    P(erlaubt == 2 && sim_fehlerfrei());
    // Adressliste gegen eine unabhängige Fassung
    static const uint16_t einzeln[] = {0x3000, 0x3002, 0x3003, 0x3004, 0x3005, 0x3006, 0x3007, 0x3020, 0x3021, 0x3026,
        0x3027, 0x3028, 0x3029, 0x302C, 0x3038, 0x3039, 0x303A, 0x303B, 0x303C, 0x3040, 0x3041};
    for (uint32_t a = 0; a < 65536; a++) {
        bool soll = a >= 0x8000 || (a >= 0x30F8 && a <= 0x31FF);
        for (size_t i = 0; i < sizeof einzeln / sizeof einzeln[0]; i++) soll = soll || a == einzeln[i];
        P(bdm_adresse_erlaubt((uint16_t)a) == soll);
        if (soll) continue;
        uint8_t s, w;
        P(befehl(&b, BYTE_LESEN, (uint16_t)a, &s, &w) == BDM_VERBOTEN);
    }
    uint8_t w[128];
    P(bdm_block(&b, 0x3000, 1, w) == BDM_VERBOTEN);
    P(bdm_block(&b, 0x30FF, 2, w) == BDM_VERBOTEN);
    P(bdm_block(&b, 0x31FF, 2, w) == BDM_VERBOTEN);
    P(bdm_block(&b, 0x7FFF, 2, w) == BDM_VERBOTEN);
    P(bdm_block(&b, 0xFFFF, 2, w) == BDM_VERBOTEN);
    P(bdm_block(&b, 0x8000, 129, w) == BDM_VERBOTEN);
    P(bdm_block(&b, 0x8000, 0, w) == BDM_VERBOTEN);
    P(b.zustand == BDM_Z_OFFEN && sim_fehlerfrei());
}

static bdm_dienst_t dienst;

static const char *frage(const char *text)
{
    static char z[200];
    const int n = snprintf(z, sizeof z - 5, "%s", text);
    snprintf(z + n, 6, "*%04X", (unsigned)bdm_crc(z, (size_t)n));
    const char *a = bdm_dienst_zeile(&dienst, z);
    if (a) {
        const char *s = strrchr(a, '*');
        P(s && strtoul(s + 1, NULL, 16) == bdm_crc(a, (size_t)(s - a)));
        P(strlen(a) < BDM_ANTWORT_MAX - 100);
    }
    return a ? a : "";
}
#define HAT(a, t) P(strstr((a), (t)) != NULL)

static void protokoll(void)
{
    P(bdm_crc("123456789", 9) == 0x29B1);  // Prüfwert CRC-16/CCITT-FALSE
    neu();
    sim_start(&e);
    bdm_dienst_start(&dienst, 0xAB12CD34u, "mac=11:22 pin=10", false);
    HAT(frage(":1 00000000 HALLO "), "=1 AB12CD34 OK version=1 zustand=HALTEN startpegel=0 mac=11:22 pin=10");
    P(bdm_dienst_zeile(&dienst, "") == NULL);
    P(bdm_dienst_zeile(&dienst, "I (123) boot: Meldung") == NULL);
    HAT(bdm_dienst_zeile(&dienst, ":2 AB12CD34 VERBINDEN *0000"), " PRUEFSUMME");
    HAT(bdm_dienst_zeile(&dienst, ":2 AB12CD34 VERBINDEN"), " PRUEFSUMME");
    HAT(frage(":2 AB12CD35 VERBINDEN "), " NEUSTART");
    HAT(frage(":2 AB12CD34 BLOCK F 0000 128 "), " ZUSTAND");
    P(sim_bericht()->befehle == 0);
    HAT(frage(":3 AB12CD34 VERBINDEN "), "urteil=OFFEN");
    const uint32_t n = sim_bericht()->befehle;
    HAT(frage(":3 AB12CD34 VERBINDEN "), "urteil=OFFEN");  // Wiederholung aus dem Speicher
    HAT(bdm_dienst_zeile(&dienst, ":3 AB12CD34 VERBINDEM *1234"), " PRUEFSUMME");
    HAT(frage(":3 AB12CD34 VERBINDEN "), "urteil=OFFEN");  // auch nach einer gestörten Zeile
    P(sim_bericht()->befehle == n);
    HAT(frage(":4 AB12CD34 BLOCK F 7F80 128 "), "=4 AB12CD34 OK sync=");
    P(sim_bericht()->befehle == n + 128);
    HAT(frage(":4 AB12CD34 BLOCK F 7F80 128 "), " daten=");
    P(sim_bericht()->befehle == n + 128);
    HAT(frage(":5 AB12CD34 BLOCK E 0000 2 "), " daten=FFFE*");
    static const char *const falsch[] = {"BLOCK F 7FFF 2", "BLOCK F 8000 1", "BLOCK E 0100 1", "BLOCK E 00FF 2", "BLOCK R 0000 1",
        "BLOCK F 0000 129", "BLOCK F 0000 0", "BLOCK F 0000 -1", "BLOCK F 0000", "BLOCK F", "BLOCK ", "BLOCK F FFFFFFFF 2"};
    for (size_t i = 0; i < sizeof falsch / sizeof falsch[0]; i++) {
        char z[80];
        snprintf(z, sizeof z, ":%zu AB12CD34 %s", 20 + i, falsch[i]);
        const char *a = frage(z);
        P(strstr(a, " VERBOTEN") || strstr(a, " UNBEKANNT"));
    }
    HAT(frage(":40 AB12CD34 LESEN 3020"), " UNBEKANNT");
    HAT(frage(":41 AB12CD34 LEITUNG"), " ZUSTAND");
    HAT(frage(":42 AB12CD34 REGISTER"), " r30FF=8888*");
    HAT(frage(":43 AB12CD34 ABSCHLUSS"), "fclkdiv=000000 fstat=808080 ferstat=000000 bdcscr=C8C8C8*");
    HAT(frage(":44 AB12CD34 BLOCK F 0000 1"), " ZUSTAND");
    HAT(frage(":45 AB12CD34 HALLO"), "zustand=FERTIG");
    HAT(frage(":46"), " UNBEKANNT");
    HAT(frage(":47 AB12CD34"), " UNBEKANNT");
    char lang[180];
    memset(lang, 'x', sizeof lang);
    lang[0] = ':';
    lang[sizeof lang - 1] = '\0';
    HAT(frage(lang), " PRUEFSUMME");
    P(sim_fehlerfrei());
    neu();
    e.fsec = 0xFC;
    sim_start(&e);
    bdm_dienst_start(&dienst, 1, "", false);
    HAT(frage(":1 00000001 VERBINDEN"), "OK urteil=GESPERRT");
    const uint32_t m = sim_bericht()->befehle;
    static const char *const danach[] = {"VERBINDEN", "BLOCK F 0000 1", "BLOCK E 0000 1", "REGISTER", "ABSCHLUSS", "LEITUNG"};
    for (size_t i = 0; i < 6; i++) {
        char z[80];
        snprintf(z, sizeof z, ":%zu 00000001 %s", 2 + i, danach[i]);
        HAT(frage(z), " ZUSTAND");
    }
    P(sim_bericht()->befehle == m && sim_bericht()->speicher == 0 && sim_ist_low_gehalten());
}

int main(int argc, char **argv)  // ohne Angabe alle Fälle, sonst die genannten
{
    static const struct { const char *name; void (*lauf)(void); } faelle[] = {
        {"offen", offen}, {"Laufzeit", laufzeit}, {"Takt läuft weg", drift}, {"Aufwand je Zugriff", aufwand}, {"Taktgrenzen", takt_grenzen}, {"gesperrt", gesperrt},
        {"kein Chip", kein_chip}, {"Brücke und Neustart", bruecke}, {"Leitungstest", leitungstest}, {"leerer Chip", leer},
        {"kein Urteil", kein_urteil}, {"unklar", unklar}, {"Reset mitten im Lesen", reset_mittendrin},
        {"CPU steht", stillstand}, {"Leitung gestört", leitungsstoerung}, {"nur lesen", nur_lesen}, {"Protokoll", protokoll},
    };
    size_t n = 0;
    for (size_t i = 0; i < sizeof faelle / sizeof faelle[0]; i++) {
        fall = faelle[i].name;
        bool dran = argc < 2;
        for (int k = 1; k < argc; k++) dran = dran || strcmp(argv[k], fall) == 0;
        if (!dran) continue;
        n++;
        const unsigned vorher = pruefungen, f0 = fehler;
        faelle[i].lauf();
        printf("%s %s (%u)\n", fehler == f0 ? "ok   " : "ROT  ", fall, pruefungen - vorher);
    }
    printf("%zu Fälle, %u Prüfungen, %u Fehler\n", n, pruefungen, fehler);
    return n == 0 ? 2 : fehler != 0;
}
