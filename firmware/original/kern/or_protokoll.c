// Protokoll zum ESP: dieselben Rahmen wie firmware/gemeinsam/rr_protokoll.c (Host-Test vergleicht Byte für Byte), aber ohne
// Zwischenpuffer. Senden schreibt COBS und CRC direkt in einen Ring, Empfangen dekodiert beim Eintreffen.
// Pflichten auf dieser Platine: protokoll/regel_protokoll.md, „Eigene Software auf der Originalplatine“.
#include "or_intern.h"

#define RX_MAX (3 + RR_ANZ_ROH_MAX + 2)   // längste Nachricht: RR_ANZ_ROH (Kopf, Rohbytes, CRC). Längeres wird verworfen
#define EV_MAX 8
#define EV_WEITER(i) (uint8_t)(((i) + 1u) & (EV_MAX - 1u))   // EV_MAX ist eine Zweierpotenz: keine Division
#define EV_JE_TAKT 2
#define ANZ_ROH_JE_TAKT 80        // hält den Takt kurz. Der Ring in or_anzeige.c fasst auch so die längste Antwort (259 Byte)
#define ROH_SCHNELL 5             // ROH im Betrieb und im Service alle 0,5 s, sonst alle 5 s (rk_dienst.c)
#define ROH_LANGSAM 50

typedef struct {
    uint8_t art;
    union {
        uint32_t w[4];            // zum Senden
        struct {                  // zum Füllen: ohne Wandlung zwischen int32_t und uint32_t, für die SDCC jeden Wert zweimal kopiert
            uint32_t zeit;
            int32_t a;
            uint32_t b;
            int32_t c;
        };
    };
} ereignis_t;

static uint8_t tx[256];           // Index 8 Bit, läuft von selbst um
static OR_NULL uint8_t tx_s;      // schreiben
static OR_NULL uint8_t tx_l;      // lesen
static uint8_t tx_code_pos, tx_code;
static uint16_t tx_crc;
static uint8_t folge;             // eigene Folge für STATUS, EREIGNIS, ROH

static uint8_t rx[RX_MAX];
static uint8_t rx_n, rx_rest, rx_code, rx_fehler;

static ereignis_t ev[EV_MAX];
static uint8_t ev_s, ev_l;

static uint16_t t_status;
static uint8_t roh_ds;
static uint8_t ursache;
static uint8_t befehl_gemerkt, befehl_folge, befehl_nr, befehl_ergebnis;   // zuletzt ausgeführter Befehl
static int32_t befehl_arg;
static uint16_t befehl_ms;

#ifndef __SDCC                                // für den Chip in or_rechnen.c
uint16_t or_crc16(uint16_t crc, uint8_t b)   // CRC-16/CCITT-FALSE, ein Byte ohne Tabelle und ohne Bitschleife
{
    uint8_t x = (uint8_t)((uint8_t)(crc >> 8) ^ b), h;
    x ^= (uint8_t)(x >> 4);
    h = (uint8_t)((uint8_t)crc ^ (uint8_t)(x << 4) ^ (uint8_t)(x >> 3));
    return (uint16_t)((uint16_t)h << 8) | (uint8_t)((uint8_t)(x << 5) ^ x);
}
#endif

void or_protokoll_init(uint8_t reset_ursache)
{
    tx_s = tx_l = tx_code_pos = tx_code = 0;
    folge = 0;
    rx_n = rx_rest = rx_fehler = 0;
    rx_code = 0xFF;
    ev_s = ev_l = 0;
    t_status = (uint16_t)((uint16_t)or_ein.jetzt_ms - RR_STATUS_MS);   // erster STATUS sofort
    roh_ds = 0;
    ursache = reset_ursache;
    befehl_gemerkt = befehl_folge = befehl_nr = befehl_ergebnis = 0;
    befehl_arg = 0;
    befehl_ms = 0;
}

void or_ereignis(uint8_t art, int32_t a, uint8_t b, int32_t c)
{
    static ereignis_t neu;        // erst hier füllen, dann kopieren: vier Werte über einen Zeiger zu schreiben kostet das Doppelte
    uint8_t i, *z = (uint8_t *)&ev[ev_s];
    neu.art = art;
    neu.zeit = or_ein.jetzt_ms;
    neu.a = a;
    neu.b = b;
    neu.c = c;
    for (i = 0; i < sizeof(neu); i++) z[i] = ((const uint8_t *)&neu)[i];
    ev_s = EV_WEITER(ev_s);
    if (ev_s == ev_l) ev_l = EV_WEITER(ev_l);   // ältestes verwerfen
}

void or_zaehlen(uint16_t *z)
{
    if (*z != 0xFFFF) (*z)++;
}

// ------------------------------------------------------------------ Senden
static void cobs(uint8_t b)
{
    if (b) {
        tx[tx_s++] = b;
        tx_code++;                // Rahmen bleiben unter 254 Byte, der Sonderfall 0xFF kommt nie vor
    } else {
        tx[tx_code_pos] = tx_code;
        tx_code_pos = tx_s++;
        tx_code = 1;
    }
}
static void w8(uint8_t b)
{
    tx_crc = or_crc16(tx_crc, b);
    cobs(b);
}
static void w16(uint16_t v)
{
    w8((uint8_t)v);
    w8((uint8_t)(v >> 8));
}
static void w32(uint32_t v)
{
    w16((uint16_t)v);
    w16((uint16_t)(v >> 16));
}
// Über einen Zeiger: Ein Wert mit 32 Bit als Parameter kostet je Aufruf 24 bis 40 Byte
static void w32p(const uint32_t *p) { w32(*p); }
static void w0(uint8_t n)                     // n Nullbytes: Felder, die es hier nicht gibt
{
    while (n--) w8(0);
}
static void w16_ungueltig(uint8_t n)          // n × RR_T_UNGUELTIG
{
    while (n--) w16((uint16_t)RR_T_UNGUELTIG);
}
static uint8_t anfang(uint8_t typ, uint8_t f, uint8_t nutz)   // 0 = kein Platz
{
    if ((uint8_t)(tx_l - tx_s - 1) < (uint8_t)(nutz + 8)) return 0;
    tx_code_pos = tx_s++;
    tx_code = 1;
    tx_crc = 0xFFFF;
    w8(RR_VERSION);
    w8(typ);
    w8(f);
    return 1;
}
static uint8_t anfang_selbst(uint8_t typ, uint8_t nutz)   // unaufgefordert: mit der eigenen Folge
{
    if (!anfang(typ, (uint8_t)(folge + 1), nutz)) return 0;
    folge++;
    return 1;
}
static void ende(void)
{
    uint16_t c = tx_crc;
    cobs((uint8_t)c);
    cobs((uint8_t)(c >> 8));
    tx[tx_code_pos] = tx_code;
    tx[tx_s++] = 0;
}

uint8_t or_protokoll_leer(void) { return tx_l == tx_s; }
int16_t or_senden(void)
{
    if (tx_l == tx_s) return -1;
    return tx[tx_l++];
}

static void antwort(uint8_t typ, uint8_t f, uint8_t ergebnis)
{
    if (!anfang(RR_ANTWORT, f, 3)) return;    // verloren: der ESP wiederholt
    w8(typ);
    w8(f);
    w8(ergebnis);
    ende();
}

static void hallo_antwort(uint8_t f)
{
    if (!anfang(RR_HALLO_ANTWORT, f, 11)) return;
    w16(or_hd.prog_version ? or_hd.prog_version : OR_FW_VERSION);
    w32p(&or_hd.prog_crc);
    w8(ursache);
    w16(OR_EINST_LAYOUT);
    w8(RR_VERSION);
    w8(RR_G_ORIGINALPLATINE);
    ende();
}

static void einst_senden(uint8_t f, uint8_t ergebnis)
{
    if (!anfang(RR_EINST, f, 15)) return;
    w8(rx[3]);                                // Schlüssel wie gefragt
    w8(rx[4]);
    w32p((const uint32_t *)&or_info_wert);
    w32p((const uint32_t *)&or_info_min);
    w32p((const uint32_t *)&or_info_max);
    w8(ergebnis);
    ende();
}

static void diag_senden(uint8_t f)            // 27 Byte, Reihenfolge wie rr_pack_diag()
{
    uint8_t i;
    if (!anfang(RR_DIAG, f, 27)) return;      // kein Platz: der ESP fragt noch einmal
    w8(or_hd.srs);
    w8(or_hd.grund);
    w8(or_hd.abschaltungen);
    w8((uint8_t)(or_ee_stand | (or_hd.korrektur_aus ? 8 : 0)));
    w16(or_hd.fehler_esp);
    w16(or_hd.fehler_anzeige);
    w16(or_anzeige_weg);
    w16(or_hd.takt_max_us);
    w16(or_hd.stapel_frei);
    w8(or_hd.icstrm);
    w8(or_hd.ftrim);
    w8(or_hd.lader);
    w8(or_hd.fsec);
    w8(or_hd.fprot);
    for (i = 0; i < 8; i++) w8(or_hd.uuid[i]);
    ende();
    or_hd.takt_max_us = 0;                    // gilt je Abfrage
}

static uint8_t status_senden(void)            // 58 Byte, Reihenfolge wie rr_pack_status()
{
    uint8_t fl = 0;
    if (!anfang_selbst(RR_STATUS, 58)) return 0;
    if (OR_W(KENNLINIE_BELEGT) == 1) fl |= RR_FL_KENNLINIE;
    if (or_verbunden) fl |= RR_FL_VERBINDUNG;
    if (or_gebremst) fl |= RR_FL_STROMGRENZE;
    if (or_start_fertig && !(or_verriegelt & OR_BIT32(RR_F_EINSTELLUNGEN))) fl |= RR_FL_SELBSTTEST_OK;
    if (or_zustand == RR_Z_SERVICE) fl |= RR_FL_SERVICE;
    if (or_anzeige_lebt) fl |= RR_FL_ANZEIGE;
    if (or_uhr_ok) fl |= RR_FL_UHR;
    w32p(&or_ein.jetzt_ms);
    w8(or_zustand);
    w8(0);
    w8(fl);
    w32p(&or_aktiv);
    w32p(&or_verriegelt);
    w16((uint16_t)or_t[KAFFEE]);
    w16((uint16_t)or_t[DAMPF]);
    w16_ungueltig(2);                         // NTC 3, Platine
    w16((uint16_t)or_soll_kaffee());
    w16(or_dampf_soll_an() ? (uint16_t)OR_W(SOLL_DAMPF) : 0);
    w8(or_stell[KAFFEE]);
    w8(or_stell[DAMPF]);
    w8(or_aus & OR_A_LASTEN);                 // Bits 6 und 7 heißen im STATUS Lebenszeichen und LED, nicht LAMPE
    w8(or_hebel ? 1u << RR_I_HEBEL : 0);
    w8(0);                                    // Netzseite: gibt es hier nicht
    w8(or_sonde[0]);
    w8(or_tank_an == OR_TANK_WASSER ? or_sonde[1] : RR_S_AUS);
    w8(or_tank_an == OR_TANK_LECK ? or_sonde[1] : RR_S_AUS);   // Lecksensor: dieselbe Sonde bei Festwasser
    w16_ungueltig(3);                         // Drücke
    w16(RR_U16_UNGUELTIG);                    // Gesamtstrom
    w16(or_shot_ds);
    w0(5);                                    // Volumen: ohne Durchflussmesser 0. Waage: INT32_MIN
    w8(0x80);
    w0(4);                                    // 5-V-Bezug und 5V_FREI: nicht gemessen
    w16(or_pumpe_s());
    w8(0xFF);                                 // pumpe_pwm
    ende();
    return 1;
}

static uint8_t ereignis_senden(void)
{
    uint8_t i;
    const ereignis_t *e = &ev[ev_l];
    if (!anfang_selbst(RR_EREIGNIS, 17)) return 0;
    w8(e->art);
    for (i = 0; i < 4; i++) w32p(&e->w[i]);
    ende();
    ev_l = EV_WEITER(ev_l);
    return 1;
}

static void anzeige_senden(void)              // Tasten und Seiten des Displays für den ESP
{
    uint8_t art = or_anzeige_meldung();
    if (!art || !anfang_selbst(RR_ANZEIGE, 4)) return;
    w8(art);
    w8(or_meld_seite);
    w16(or_meld_taste);
    ende();
    or_anzeige_gemeldet(art);                 // erst jetzt: ohne Platz im Ring geht nichts verloren
}

static void anz_roh_senden(void)              // Roh-Modus: alles, was seit dem letzten Mal vom Display kam
{
    uint8_t n = (uint8_t)(or_anz_rx_n - or_anz_rx_l);
    if (n > ANZ_ROH_JE_TAKT) n = ANZ_ROH_JE_TAKT;
    if (!OR_ROH_AN || !n || !anfang_selbst(RR_ANZ_ROH_ANTWORT, n)) return;   // kein Platz im Ring: bleibt liegen
    do w8(or_anz_rx[or_anz_rx_l++]);
    while (--n);
    ende();
}

static void pd_senden(const int32_t *p)       // 0,1 %, auf ±300 % begrenzt
{
    or_laden(p);
    or_klemmen(30000000L);
    w16((uint16_t)(or_x / 10000));
}
static void ohm_senden(uint8_t k)
{
    w32(or_ohm(or_t_ok[k] ? or_adc_f[k] : or_ein.adc[k]));
}
static void pid_senden(const or_pid_t *p) OR_STAPEL
{
    pd_senden(&p->p);
    w16((uint16_t)(p->i / 100000L));
    pd_senden(&p->d);
}

static uint8_t roh_senden(void)               // 70 Byte, Reihenfolge wie rr_pack_roh()
{
    if (!anfang_selbst(RR_ROH, 70)) return 0;
    ohm_senden(KAFFEE);
    ohm_senden(DAMPF);
    w32(0xFFFFFFFFUL);                        // NTC 3: offen
    w0(4);                                    // Platinenfühler: wie rk_roh()
    w16(or_ein.sonde_roh[0]);
    w16(or_ein.sonde_roh[1]);
    w0(10);                                   // Leck, Drücke, VDDA: nicht gemessen
    w16(RR_U16_UNGUELTIG);                    // Strom
    w0(9);                                    // Strommitte, Durchfluss. Waage: INT32_MIN
    w8(0x80);
    w8(or_ein.hebel ? 1 : 0);
    w0(2);                                    // Leck
    pid_senden(&or_pid[KAFFEE]);
    w16((uint16_t)or_pid_vor * 10u);
    pid_senden(&or_pid[DAMPF]);
    w0(2 + 9);                                   // Selbstabstimmung und Einrichtung: gibt es hier nicht
    ende();
    return 1;
}

// ------------------------------------------------------------------ Empfangen
static uint16_t rx16(uint8_t i) { return (uint16_t)(rx[i] | ((uint16_t)rx[(uint8_t)(i + 1)] << 8)); }
#ifdef __SDCC
#define BYTE_VON_32(n) (3 - (n))              // der S08 legt das höchste Byte zuerst ab, der Host das niedrigste
#else
#define BYTE_VON_32(n) (n)
#endif
static int32_t rx32(uint8_t i)                // Byte für Byte: Schieben mit 32 Bit kostet Flash und Zero Page
{
    static int32_t w;
    uint8_t n;
    for (n = 0; n < 4; n++) ((uint8_t *)&w)[BYTE_VON_32(n)] = rx[(uint8_t)(i + n)];
    return w;
}

static uint8_t wiederholung(uint8_t f) OR_STAPEL
{
    if (!befehl_gemerkt || befehl_folge != f) return 0;
    if (!OR_WACHT(OR_P_DOPPEL)) return 1;
    return befehl_nr == rx[3] && befehl_arg == rx32(4) && (uint16_t)((uint16_t)or_ein.jetzt_ms - befehl_ms) < RR_WIEDERHOLFENSTER_MS;
}

static void rahmen(void)                      // rx: Version, Typ, Folge, Nutzdaten, CRC. Verhalten wie rk_dienst.c
{
    uint8_t i, n = (uint8_t)(rx_n - 5), f = rx[2], erg = RR_ABGELEHNT;
    uint16_t c = 0xFFFF;
    for (i = 0; i < (uint8_t)(rx_n - 2); i++) c = or_crc16(c, rx[i]);
    if (c != rx16((uint8_t)(rx_n - 2)) || rx[0] != RR_VERSION) {
        or_zaehlen(&or_hd.fehler_esp);
        return;
    }
    if (rx[1] >= 0x80) return;                // eigene Richtung (Echo, Verdrahtungsfehler): kein Lebenszeichen des ESP
    or_rahmen_gesehen();
    switch (rx[1]) {
    case RR_HALLO:
        if (n != 2) break;
        befehl_gemerkt = 0;                   // ESP neu gestartet, seine Folge beginnt von vorn
        or_anzeige_esp_neu();
        hallo_antwort(f);
        erg = RR_OK;
        break;
    case RR_BEFEHL:
        if (n != 5) break;
        // Wiederholung (Antwort ging verloren): nicht erneut ausführen, nur erneut antworten. Die Folge allein genügt nicht,
        // sie läuft nach 256 Rahmen über, und ein neuer Befehl ginge verloren.
        if (!wiederholung(f)) {
            befehl_nr = rx[3];
            befehl_arg = rx32(4);
            befehl_ergebnis = or_befehl(befehl_nr, befehl_arg);
            befehl_gemerkt = 1;
            befehl_folge = f;
            befehl_ms = (uint16_t)or_ein.jetzt_ms;
        }
        erg = befehl_ergebnis;
        break;
    case RR_EINST_LESEN:
        if (n != 2) return;
        or_einst_info(rx16(3));
        einst_senden(f, or_info_ok ? RR_OK : RR_UNBEKANNT);
        return;
    case RR_EINST_SCHREIBEN:
        if (n != 6) return;
        einst_senden(f, or_einst_schreiben(rx16(3), rx32(5)));
        return;
    case RR_ANZ_SCHREIBEN: erg = or_anzeige_schreiben(&rx[3], n); break;
    case RR_ANZ_ROH: erg = or_anzeige_roh(&rx[3], n); break;
    case RR_DIAG_LESEN: diag_senden(f); return;
    case RR_MINI:
        if (n != 1) return;
        or_mini_senden(rx[3]);
        erg = RR_OK;                          // erst danach schickt der ESP das nächste: So kommt in jedem Takt genau eins an
        break;
    default: return;                          // HERZ und Unbekanntes: nur Lebenszeichen
    }
    antwort(rx[1], f, erg);
}

static void rx_ablegen(uint8_t b)
{
    if (rx_n < RX_MAX) rx[rx_n++] = b;
    else rx_fehler = 1;
}

void or_empfang(uint8_t b)
{
    if (b == 0) {                             // Trennzeichen
        if (rx_n >= 5 && rx_rest == 0 && !rx_fehler) rahmen();
        else if (rx_code != 0xFF) or_zaehlen(&or_hd.fehler_esp);   // abgebrochen, zu kurz oder zu lang
        rx_n = rx_rest = rx_fehler = 0;
        rx_code = 0xFF;                       // vor dem ersten Block kommt keine Null
    } else if (rx_rest == 0) {                // neuer Block
        if (rx_code != 0xFF) rx_ablegen(0);
        rx_code = b;
        rx_rest = (uint8_t)(b - 1);
    } else {
        rx_ablegen(b);
        rx_rest--;
    }
}

// ------------------------------------------------------------------ alle 10 ms
static uint8_t status_faellig(void) { return (uint16_t)((uint16_t)or_ein.jetzt_ms - t_status) >= RR_STATUS_MS; }
static uint8_t roh_abstand(void) { return or_betrieb() || or_zustand == RR_Z_SERVICE ? ROH_SCHNELL : ROH_LANGSAM; }
uint8_t or_protokoll_sendet(void) { return status_faellig() || roh_ds >= roh_abstand(); }

void or_protokoll_takt(void)
{
    uint8_t i;
    // Fenster zu: vergessen, bevor die 16-Bit-Zeit überläuft
    if ((uint16_t)((uint16_t)or_ein.jetzt_ms - befehl_ms) >= RR_WIEDERHOLFENSTER_MS && OR_WACHT(OR_P_DOPPEL)) befehl_gemerkt = 0;
    for (i = 0; i < EV_JE_TAKT && ev_l != ev_s; i++)
        if (!ereignis_senden()) break;        // kein Platz: bleibt in der Warteschlange
    anzeige_senden();
    if (status_faellig()) {
        t_status += RR_STATUS_MS;
        if (status_faellig()) t_status = (uint16_t)or_ein.jetzt_ms;
        (void)status_senden();                // unaufgefordert, auch ohne Verbindung; kein Platz = dieser fällt aus
        if (roh_ds < 255) roh_ds++;
        return;
    }
    anz_roh_senden();
    i = roh_abstand();
    if (roh_ds >= i) roh_ds = roh_senden() ? 0 : (uint8_t)(i - 1);   // kein Platz: neuer Versuch nach dem nächsten STATUS
}
