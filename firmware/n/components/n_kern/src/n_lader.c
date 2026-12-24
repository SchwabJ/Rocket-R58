// Update der Originalplatine über den Lader im Chip. Siehe include/n_lader.h.
//
// Verhalten des Laders (firmware/original/lader, Paket L1): Er antwortet auf jede Anfrage mit derselben Folge und demselben op,
// während BEGINN schweigt er rund 1,3 s ganz. Von selbst meldet er sich alle 500 ms mit op 0. Die gleiche Anfrage noch einmal
// schadet nie. LEER heißt: wieder bei BEGINN anfangen.
#include "n_lader.h"

#include <stdio.h>
#include <string.h>

#include "n_regel.h"

// Innerer Ablauf. nla_schritt_t ist nur die Sicht der Oberfläche darauf
enum {
    P_RUHE = 0,
    P_VORBEREITEN,     // das Programm läuft: warten, bis es den Einstieg erlaubt
    P_EINSTIEG,        // n_regel schickt BOOTLOADER, die Leitung gehört noch n_regel
    P_SUCHEN,          // zuhören, bis der Lader zu verstehen ist
    P_RETTEN,          // nichts zu hören: INFO ohne Pause, bis der Lader nach dem Einschalten eines davon sieht
    P_INFO,
    P_BEGINN,
    P_BLOCK,
    P_ABSCHLUSS,
    P_START,
    P_PROBE,           // das neue Programm muss sich mit Version und Prüfsumme vorstellen
};

#define BAUD 115200u
#define FRISCH_MS 1000            // STATUS kommt alle 100 ms, älter gilt er nicht als Freigabe
#define DA_MS 2000                // so lange gilt „Programm läuft“ bzw. „im Lader“ nach dem letzten Rahmen
#define STUFE_MS 1200             // je Baudrate zuhören: zwei Meldungen des Laders
#define STUFEN 9
#define RUNDEN 3
#define SUCHE_ROH 20              // Byte ohne gültigen Rahmen …
#define SUCHE_STILL_MS 3000       // … und so lange keiner: ohne Lauf einmal alle Baudraten durchhören
#define SUCHE_PAUSE_MS 20000
#define NEUSTART_MS 1500          // Merker setzen, Watchdog (≤ 60 ms), Prüfung: so lange darf nach Einstieg und START der alte Zustand noch zu hören sein
#define EINSTIEG_MS 3000
#define VERSTUMMT_MS 700          // sieben ausgebliebene STATUS: der Chip ist nicht mehr im Programm
#define VORBEREITEN_MS 15000
#define RETTEN_MS 180000
#define PROBE_MS 30000            // Selbsttest des Programms, dazu Zeit für die Baudrate
#define LAUF_MS 600000            // Notbremse
#define ANTWORT_MS 300            // Lader: ≤ 50 ms, dazu 13 ms Übertragung und der Takt der Aufgabe
#define ANTWORT_BEGINN_MS 3000    // 60 Sektoren je höchstens 25 ms (Datenblatt Rev. 4, Tab. 14: 20015 Takte bei 0,8 MHz)
#define ANTWORT_ABSCHLUSS_MS 5000 // CRC über 30 KB: ≤ 250 ms mit dem Baustein im Chip, bis 3 s von Hand gerechnet
#define PRUEFT_MS 1800            // … und beim Start des Laders bis 1,5 s, bevor er sich zum ersten Mal meldet
#define ANTWORT_START_MS 600      // nach der letzten Wiederholung muss das neue Programm längst zu hören sein
#define FRAGE_MS 20000             // eine Anfrage samt Wiederholungen, auch wenn das Sendetor zu bleibt
#define HALLO_MS 300
#define VERSUCHE 5                // je Anfrage
#define NEUANFAENGE 3

static uint16_t be16(const uint8_t *d) { return (uint16_t)(d[0] << 8 | d[1]); }
static uint32_t be32(const uint8_t *d) { return (uint32_t)be16(d) << 16 | be16(d + 2); }

// ------------------------------------------------------------------ Abbild
// Aufbau des Kopfes: HAL_K_* in firmware/original/hal/hal_konst.h, alle Zahlen Big Endian
bool nla_abbild_pruefen(const uint8_t *d, size_t n, nla_abbild_t *a, const char **grund)
{
    memset(a, 0, sizeof *a);
    if (d && n >= 2 && d[0] == 'S' && d[1] >= '0' && d[1] <= '9') {
        *grund = "Das ist eine .s19-Datei für das erste Aufspielen über CNP. Hier gehört rocket_app.bin hin";
        return false;
    }
    if (!d || n < NLA_KOPF || memcmp(d, "R58H", 4) != 0) {
        *grund = "Das ist keine Software für die Originalplatine (rocket_app.bin)";
        return false;
    }
    if (n > NLA_ABBILD_MAX) {
        *grund = "Die Datei ist größer als der Platz auf dem Chip";
        return false;
    }
    if (be16(d + 14) != 1) {
        *grund = "Der Aufbau dieser Datei ist unbekannt. Erst die Software des ESP aktualisieren";
        return false;
    }
    if (n % 4 != 0 || be16(d + 8) != n) {
        *grund = "Die Datei ist unvollständig";
        return false;
    }
    const uint32_t crc = be32(d + 4);
    if (rr_crc32(0, d + 8, n - 8) != crc) {
        *grund = "Die Datei ist beschädigt (Prüfsumme stimmt nicht)";
        return false;
    }
    const uint16_t start = be16(d + 12);
    bool ok = start >= NLA_ANFANG + NLA_KOPF && start < NLA_ANFANG + n;
    for (int i = 0; i < 8; i++) {      // 8 × JMP (0xCC hi lo): jeder Interrupt muss im Programm landen
        const uint8_t *j = d + 16 + 3 * i;
        ok = ok && j[0] == 0xCC && be16(j + 1) >= NLA_ANFANG + NLA_KOPF && be16(j + 1) < NLA_ANFANG + n;
    }
    if (!ok) {
        *grund = "Die Datei ist falsch gebaut (Start oder Sprungtabelle liegt außerhalb des Programms)";
        return false;
    }
    *a = (nla_abbild_t){.d = d, .n = (uint32_t)n, .crc = crc, .version = be16(d + 10), .start = start};
    return true;
}

// ------------------------------------------------------------------ Kleines
static bool seit(const nla_t *n, int64_t t, int64_t ms) { return t < 0 || n->ms - t >= ms; }

static void text(nla_t *n, nla_schritt_t s, int prozent, const char *t)
{
    n->schritt = (uint8_t)s;
    n->prozent = prozent;
    snprintf(n->text, sizeof n->text, "%s", t);
}

static void phase(nla_t *n, int p)
{
    n->phase = (uint8_t)p;
    n->phase_ms = n->ms;
    n->offen = false;
    n->versuche = 0;
}

static void baud(nla_t *n, uint32_t b)
{
    if (n->baudrate == b) return;
    n->baudrate = b;
    rr_empfang_init(&n->emp);
    n->roh = 0;
    if (n->r.baud) n->r.baud(n->r.ctx, b);
}

static uint8_t neue_folge(nla_t *n)
{
    if (++n->folge == 0) n->folge = 1;            // 0 trägt, was der Lader von selbst sendet
    return n->folge;
}

static void fertig(nla_t *n, bool ok, const char *t)
{
    char puffer[sizeof n->fehler];
    snprintf(puffer, sizeof puffer, "%s", t);
    n->text[0] = 0;
    if (ok) {
        n->prozent = 100;
        snprintf(n->text, sizeof n->text, "%.*s", (int)sizeof n->text - 1, puffer);
    } else {
        memcpy(n->fehler, puffer, sizeof n->fehler);
    }
    n->schritt = ok ? NLA_FERTIG : NLA_FEHLER;
    n->phase = P_RUHE;
    n->offen = n->abbruch = n->sucht = false;
    n->ende_ms = n->ms;
    memset(&n->a, 0, sizeof n->a);
    // Ist der Chip bei dieser Baudrate zu verstehen, bleibt sie, bis er verstummt (ruhe()). Sonst sofort zurück
    if (seit(n, n->lader_ms, DA_MS) && seit(n, n->programm_ms, DA_MS)) baud(n, BAUD);
    if (n->ende) n->ende(n->ende_ctx, ok, puffer);
}

// ------------------------------------------------------------------ Baudrate suchen, nur mit den Ohren
// 115200, dann +1, -1, +2, -2 … -4 %: Der Lader kennt den Taktabgleich des Programms nicht (takt_korrektur im EEPROM)
static uint32_t stufe_baud(int stufe)
{
    const int p = (stufe + 1) / 2 * (stufe % 2 ? 1 : -1);
    return (uint32_t)((int)BAUD + (int)BAUD / 100 * p);
}

static void suchen_ab(nla_t *n, int stufe)
{
    n->sucht = true;
    n->stufe = (uint8_t)(stufe % STUFEN);
    n->runden = 0;
    n->stufe_ms = n->ms;
    baud(n, stufe_baud(n->stufe));
}

// false: alle Baudraten sind so oft durch wie verlangt
static bool suchen_weiter(nla_t *n, int runden)
{
    if (!seit(n, n->stufe_ms, STUFE_MS)) return true;
    n->stufe = (uint8_t)((n->stufe + 1) % STUFEN);
    n->stufe_ms = n->ms;
    if (n->stufe == 0 && ++n->runden >= runden) return false;
    baud(n, stufe_baud(n->stufe));
    return true;
}

// ------------------------------------------------------------------ Anfragen an den Lader: immer nur eine offen
static void w16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint32_t aufgerundet(const nla_abbild_t *a) { return (a->n + RR_LADER_BLOCK - 1) / RR_LADER_BLOCK * RR_LADER_BLOCK; }

// false = das Sendetor ist zu
static bool rahmen(nla_t *n, uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t len, bool blind)
{
    uint8_t aus[RR_LEITUNG_MAX + 1] = {0};        // ein 0x00 vorweg trennt Müll ab, der noch auf der Leitung liegt
    const size_t l = rr_rahmen_bauen(typ, folge, nutz, len, aus + 1);
    return l != 0 && (blind ? n->r.raus_blind : n->r.raus)(n->r.ctx, aus, l + 1);
}

static void fragen(nla_t *n)
{
    uint8_t p[1 + 2 + RR_LADER_BLOCK] = {n->op};
    size_t l = 1;
    if (n->op == RR_L_BEGINN) {
        w16(p + 1, NLA_ANFANG);
        w16(p + 3, (uint16_t)n->a.n);
        w16(p + 5, (uint16_t)n->a.crc);
        w16(p + 7, (uint16_t)(n->a.crc >> 16));
        w16(p + 9, n->a.version);
        l = 11;
    } else if (n->op == RR_L_SCHREIBEN) {
        const uint32_t rest = n->a.n - n->stelle;
        w16(p + 1, (uint16_t)(NLA_ANFANG + n->stelle));
        memset(p + 3, 0xFF, RR_LADER_BLOCK);
        memcpy(p + 3, n->a.d + n->stelle, rest < RR_LADER_BLOCK ? rest : RR_LADER_BLOCK);
        l = 3 + RR_LADER_BLOCK;
    }
    // Das Tor geht erst auf, wenn der Lader mehrmals hintereinander gültig zu hören war: bis dahin in jedem Takt noch einmal
    n->gefragt_ms = rahmen(n, RR_LADER, n->folge, p, l, false) ? n->ms : -1;
    if (n->gefragt_ms >= 0) n->versuche++;
}

static void anfrage(nla_t *n, int p, rr_lader_op_t op)
{
    phase(n, p);
    n->op = (uint8_t)op;
    neue_folge(n);
    n->offen = true;
    fragen(n);
}

static int64_t frist(const nla_t *n)
{
    switch (n->op) {
    case RR_L_BEGINN: return ANTWORT_BEGINN_MS;
    case RR_L_ABSCHLUSS: return ANTWORT_ABSCHLUSS_MS;
    case RR_L_START: return ANTWORT_START_MS;
    default: return ANTWORT_MS;
    }
}

static void info(nla_t *n)
{
    n->sucht = false;
    anfrage(n, P_INFO, RR_L_INFO);
}

static void block_oder_abschluss(nla_t *n)
{
    const uint32_t ende = aufgerundet(&n->a);
    if (n->stelle < ende) {
        text(n, NLA_SCHREIBEN, 10 + (int)(80 * n->stelle / ende), "Programm wird übertragen");
        anfrage(n, P_BLOCK, RR_L_SCHREIBEN);
    } else {
        text(n, NLA_PRUEFEN, 92, "Übertragung wird geprüft");
        anfrage(n, P_ABSCHLUSS, RR_L_ABSCHLUSS);
    }
}

static void start(nla_t *n)
{
    text(n, NLA_STARTEN, 95, "Neues Programm startet");
    anfrage(n, P_START, RR_L_START);
}

// Zurück zum Zuhören, wenn der Lader nicht mehr antwortet. Die nächste Baudrate zuerst: Bei der bisherigen hören wir ihn
// vielleicht, er uns aber nicht
static void wieder_suchen(nla_t *n)
{
    if (++n->suchen > NEUANFAENGE) {
        fertig(n, false, "Der Lader auf der Platine antwortet nicht mehr");
        return;
    }
    const int naechste = n->baudrate == stufe_baud(n->stufe) ? n->stufe + 1 : 0;
    phase(n, P_SUCHEN);
    suchen_ab(n, naechste);
}

static void von_vorn(nla_t *n, const char *grund)
{
    if (++n->von_vorn > NEUANFAENGE) {
        fertig(n, false, grund);
        return;
    }
    text(n, NLA_LOESCHEN, 5, "Übertragung beginnt noch einmal");
    n->stelle = 0;
    info(n);
}

// Das Programm meldet sich, obwohl der Chip im Lader sein sollte. Noch einmal von vorn, mit allen Prüfungen
static void doch_programm(nla_t *n)
{
    if (++n->einstiege > NEUANFAENGE) {
        fertig(n, false, "Die Platine wechselt nicht in den Lader");
        return;
    }
    n->sucht = false;
    text(n, NLA_VORBEREITEN, 0, "Die Platine startet neu");
    phase(n, P_VORBEREITEN);
}

static void im_lader_suchen(nla_t *n)
{
    n->op = 0;
    phase(n, P_SUCHEN);
    suchen_ab(n, 0);
    n->stufe_ms += PRUEFT_MS;
}

static void probe(nla_t *n)
{
    phase(n, P_PROBE);
    n->sucht = false;
    n->hallo_frage_ms = -1;
    n->hallo_da = false;
    baud(n, BAUD);                                // im Programm gilt takt_korrektur, im Lader nicht
    n->gut_ms = n->ms;
}

// ------------------------------------------------------------------ Was der Chip sagt
static void probe_hallo(nla_t *n)
{
    char t[sizeof n->fehler];
    const rr_hallo_antwort_t *h = &n->hallo;
    const unsigned g = h->fw_version >> 8, k = h->fw_version & 0xFF;
    const bool ok = h->geraet == RR_G_ORIGINALPLATINE && h->fw_version == n->a.version && h->bild_crc == n->a.crc;
    if (ok) snprintf(t, sizeof t, "Version %u.%u läuft", g, k);
    else snprintf(t, sizeof t, "Nach dem Update läuft Version %u.%u mit Prüfsumme %08lX, erwartet war %u.%u mit %08lX", g, k,
                  (unsigned long)h->bild_crc, (unsigned)(n->a.version >> 8), (unsigned)(n->a.version & 0xFF), (unsigned long)n->a.crc);
    fertig(n, ok, t);
}

static void programm_rahmen(nla_t *n, const rr_empfang_t *e)
{
    if (seit(n, n->programm_ms, DA_MS)) n->hallo_da = false;   // war weg: Es kann ein anderes sein. n_regel fragt dann neu
    n->programm_ms = n->ms;
    n->lader_ms = -1;
    rr_status_t s;
    rr_diag_t d;
    if (e->typ == RR_STATUS && rr_unpack_status(e->nutz, e->nutz_n, &s)) {
        n->status_ms = n->ms;
        n->zustand = s.zustand;
        n->fehler_bits = s.fehler_aktiv | s.fehler_verriegelt;
    } else if (e->typ == RR_HALLO_ANTWORT && rr_unpack_hallo_antwort(e->nutz, e->nutz_n, &n->hallo)) {
        n->hallo_da = true;
    } else if (e->typ == RR_DIAG && rr_unpack_diag(e->nutz, e->nutz_n, &d)) {
        n->lader_version = d.lader;
    }
    switch (n->phase) {
    case P_SUCHEN:
        if (n->op == RR_L_START) probe(n);        // auch die Wiederholungen von START blieben ohne Antwort, das Programm läuft aber
        else if (seit(n, n->phase_ms, NEUSTART_MS)) doch_programm(n);
        break;
    case P_RETTEN:
    case P_INFO:
    case P_BEGINN:
    case P_BLOCK:
    case P_ABSCHLUSS: doch_programm(n); break;
    case P_START: probe(n); break;                // die Antwort auf START ging verloren
    case P_PROBE:
        n->sucht = false;
        if (n->hallo_da) probe_hallo(n);
        break;
    default: break;
    }
}

static bool ist_unseres(const nla_t *n)
{
    return n->lader.zustand == RR_LZ_GUELTIG && n->lader.prog_crc == n->a.crc && n->lader.prog_version == n->a.version;
}

static void antwort_info(nla_t *n)
{
    const rr_lader_antwort_t *l = &n->lader;
    if (l->anfang != NLA_ANFANG || l->ende > NLA_ENDE || l->ende < NLA_ANFANG + aufgerundet(&n->a)) {
        fertig(n, false, "Der Lader auf der Platine hat für dieses Programm keinen Platz");
    } else if (ist_unseres(n)) {                  // steht schon geprüft im Chip, z. B. nach einem Neustart des ESP kurz vor dem Start
        start(n);
    } else {
        n->stelle = 0;
        text(n, NLA_LOESCHEN, 5, "Altes Programm wird gelöscht");
        anfrage(n, P_BEGINN, RR_L_BEGINN);
    }
}

// Weiter, wo der Lader steht, wenn das zu unserem Abbild passt. Begrenzt, damit zwei Seiten nicht ewig aneinander vorbeireden
static bool stelle_uebernehmen(nla_t *n)
{
    const uint32_t v = (uint32_t)n->lader.naechste - NLA_ANFANG;
    if (n->lader.zustand != RR_LZ_EMPFANG || n->lader.naechste < NLA_ANFANG || v % RR_LADER_BLOCK || v > aufgerundet(&n->a) ||
        v == n->stelle || ++n->von_vorn > NEUANFAENGE)
        return false;
    n->stelle = v;
    block_oder_abschluss(n);
    return true;
}

static void lader_antwort(nla_t *n)
{
    static const char FLASH[] = "Der Speicher auf dem Chip lässt sich nicht beschreiben";
    const rr_lader_antwort_t *l = &n->lader;
    n->offen = false;
    if (l->ergebnis == RR_UNBEKANNT) {
        fertig(n, false, "Der Lader auf der Platine versteht dieses Update nicht");
        return;
    }
    switch (n->phase) {
    case P_INFO: antwort_info(n); break;
    case P_BEGINN:
        if (l->ergebnis == RR_OK && l->zustand == RR_LZ_EMPFANG && l->naechste == NLA_ANFANG) block_oder_abschluss(n);
        else if (l->ergebnis == RR_GRENZE) fertig(n, false, "Der Lader auf der Platine lehnt dieses Programm ab");
        else von_vorn(n, FLASH);
        break;
    case P_BLOCK:
        if (l->ergebnis == RR_OK && l->zustand == RR_LZ_EMPFANG && l->naechste == NLA_ANFANG + n->stelle + RR_LADER_BLOCK) {
            n->stelle += RR_LADER_BLOCK;
            block_oder_abschluss(n);
        } else if (l->ergebnis == RR_FLASH) {
            von_vorn(n, FLASH);
        } else if (!stelle_uebernehmen(n)) {
            von_vorn(n, "Die Übertragung zum Chip gelingt nicht");
        }
        break;
    case P_ABSCHLUSS:
        if (l->ergebnis == RR_OK && ist_unseres(n)) start(n);
        else if (l->ergebnis == RR_FLASH) von_vorn(n, FLASH);
        else if (!stelle_uebernehmen(n)) von_vorn(n, "Das Programm kommt nicht unbeschädigt im Chip an");
        break;
    case P_START:
        if (l->ergebnis == RR_OK) probe(n);
        else von_vorn(n, "Das neue Programm lässt sich nicht starten");
        break;
    default: break;
    }
}

// Meldung von selbst: Der Lader ist da und sagt, wo er steht
static void lader_meldung(nla_t *n)
{
    const rr_lader_antwort_t *l = &n->lader;
    switch (n->phase) {
    case P_VORBEREITEN:
    case P_EINSTIEG:
    case P_SUCHEN:
    case P_RETTEN: info(n); break;
    case P_BLOCK:                                 // Der Chip hat neu gestartet: Was er schon hatte, ist nichts mehr wert
        if (l->zustand != RR_LZ_EMPFANG) von_vorn(n, "Die Platine startet während der Übertragung immer wieder neu");
        break;
    case P_ABSCHLUSS:
        if (ist_unseres(n)) start(n);             // die Antwort ging verloren
        else if (l->zustand != RR_LZ_EMPFANG) von_vorn(n, "Das Programm kommt nicht unbeschädigt im Chip an");
        break;
    case P_PROBE:                                 // immer noch oder wieder im Lader
        if (!seit(n, n->phase_ms, NEUSTART_MS)) break;
        if (++n->starts >= NEUANFAENGE) fertig(n, false, "Das neue Programm startet nicht, die Platine bleibt im Lader");
        else info(n);
        break;
    default: break;
    }
}

static void rahmen_da(nla_t *n)
{
    const rr_empfang_t *e = &n->emp;
    if (e->typ < 0x80) return;                    // Echo der eigenen Sendung
    n->gut_ms = n->ms;
    n->roh = 0;
    n->rocket_ms = -1;
    if (n->phase == P_RUHE) n->sucht = false;
    if (e->typ != RR_LADER_ANTWORT) {
        programm_rahmen(n, e);
        return;
    }
    rr_lader_antwort_t l;
    if (!rr_unpack_lader_antwort(e->nutz, e->nutz_n, &l, NULL)) return;
    n->lader = l;
    n->lader_version = l.version;
    n->lader_ms = n->ms;
    n->programm_ms = n->status_ms = -1;
    n->hallo_da = false;
    const bool meine = n->offen && l.op == n->op && e->folge == n->folge;
    if (n->abbruch) {                             // er wartet nur noch auf das Ende des laufenden Blocks
        if (meine || !n->offen) fertig(n, false, "Abgebrochen");
        return;
    }
    if (l.op == 0) lader_meldung(n);
    else if (meine) lader_antwort(n);
    else if (n->phase == P_RETTEN && l.op == RR_L_INFO) info(n);   // die INFO der Rettung laufen nicht über n->offen
}

void nla_empfang(nla_t *n, const uint8_t *d, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (n->roh < UINT32_MAX) n->roh++;
        if (n->davor == 0x5A && d[i] == 0xA5) n->rocket_ms = n->ms;
        n->davor = d[i];
        if (rr_empfang_byte(&n->emp, d[i])) rahmen_da(n);
    }
}

// ------------------------------------------------------------------ Takt
static void einstieg_takt(nla_t *n)
{
    if (!n->gebeten) {
        n->gebeten = n->r.einstieg && n->r.einstieg(n->r.ctx);
        if (n->gebeten) n->phase_ms = n->ms;
        else if (seit(n, n->phase_ms, EINSTIEG_MS)) fertig(n, false, "Der Befehl zum Wechsel in den Lader geht nicht hinaus");
    } else if (seit(n, n->programm_ms, VERSTUMMT_MS)) {
        im_lader_suchen(n);
    } else if (seit(n, n->phase_ms, EINSTIEG_MS)) {
        doch_programm(n);
    }
}

void nla_einstieg_ergebnis(nla_t *n, int ergebnis)
{
    if (n->phase != P_EINSTIEG) return;
    switch (ergebnis) {
    case RR_OK:
    case NRG_E_LADER: im_lader_suchen(n); break;
    case NRG_E_ZEIT: break;                       // Ob er gegangen ist, zeigt der ausbleibende STATUS
    case RR_UNBEKANNT:
        fertig(n, false, "Die Software auf der Platine hat keinen Lader. Sie muss einmal über CNP aufgespielt werden");
        break;
    case RR_FALSCHER_ZUSTAND: fertig(n, false, "Nur im Standby möglich: Maschine zuerst ausschalten"); break;
    case RR_FEHLER_AKTIV: fertig(n, false, "Ein Fehler an der Platine verhindert das Update. Erst beheben und quittieren"); break;
    default: fertig(n, false, "Die Platine lehnt den Wechsel in den Lader ab"); break;
    }
}

static void probe_takt(nla_t *n)
{
    if (seit(n, n->phase_ms, PROBE_MS)) {
        fertig(n, false, "Das neue Programm meldet sich nicht");
        return;
    }
    // Kommt gar nichts Gültiges, stimmt vielleicht der Takt nicht: alle Baudraten durchhören
    if (n->sucht) suchen_weiter(n, RUNDEN);
    else if (seit(n, n->gut_ms, SUCHE_STILL_MS)) suchen_ab(n, 1);
    if (!seit(n, n->programm_ms, FRISCH_MS) && seit(n, n->hallo_frage_ms, HALLO_MS)) {
        uint8_t p[RR_NUTZ_MAX];
        n->hallo_frage_ms = n->ms;
        rahmen(n, RR_HALLO, neue_folge(n), p, rr_pack_hallo(n->r.s3_version, p), false);
    }
}

// Kein Lauf: nur zuhören. Kommen Bytes, aber nie ein gültiger Rahmen, einmal alle Baudraten durchgehen: Steht der Chip nach einem
// abgebrochenen Update im Lader, muss der ESP ihn auch mit verstimmtem Takt finden. Rockets eigene Software stört das nicht:
// Ihre Rahmen beginnen mit 5A A5
static void ruhe(nla_t *n)
{
    if (n->sucht) {
        if (suchen_weiter(n, 1)) return;
        n->sucht = false;
        n->pause_ms = n->ms + SUCHE_PAUSE_MS;
        n->gut_ms = n->ms;
        baud(n, BAUD);
    } else if (seit(n, n->gut_ms, SUCHE_STILL_MS)) {
        if (n->baudrate != BAUD) {
            n->gut_ms = n->ms;
            baud(n, BAUD);
        } else if (n->r.raus_blind && n->roh >= SUCHE_ROH && seit(n, n->rocket_ms, SUCHE_STILL_MS) && n->ms >= n->pause_ms) {
            suchen_ab(n, 1);
        }
    }
}

void nla_takt(nla_t *n, int64_t ms)
{
    n->ms = ms;
    if (n->gut_ms < 0) n->gut_ms = ms;
    if (n->phase == P_RUHE) {
        ruhe(n);
        return;
    }
    const bool abgelaufen = n->offen && seit(n, n->gefragt_ms, frist(n));
    if (n->abbruch && (!n->offen || abgelaufen)) {
        fertig(n, false, "Abgebrochen");
        return;
    }
    if (seit(n, n->lauf_ms, LAUF_MS)) {
        fertig(n, false, "Das Update dauert zu lange");
        return;
    }
    if (n->offen) {
        if (!abgelaufen) return;
        // Gleiche Folge: Der Lader antwortet noch einmal, ohne doppelt zu schreiben
        if (n->versuche < VERSUCHE && (n->gefragt_ms >= 0 || !seit(n, n->lader_ms, DA_MS)) && !seit(n, n->phase_ms, FRAGE_MS)) fragen(n);
        else wieder_suchen(n);
        return;
    }
    switch (n->phase) {
    case P_VORBEREITEN: {
        const char *g = nla_modus(n) == NLA_M_PROGRAMM ? nla_sperre(n) : "Die Platine meldet sich nicht mehr";
        if (!g) {
            text(n, NLA_EINSTIEG, 2, "Platine wechselt in den Lader");
            n->gebeten = false;
            phase(n, P_EINSTIEG);
            einstieg_takt(n);
        } else if (seit(n, n->phase_ms, VORBEREITEN_MS)) {
            fertig(n, false, g);
        } else if (n->baudrate != BAUD && seit(n, n->gut_ms, FRISCH_MS)) {
            baud(n, BAUD);                        // im Programm gilt takt_korrektur, im Lader nicht
        }
        break;
    }
    case P_EINSTIEG: einstieg_takt(n); break;
    case P_SUCHEN:
        if (!suchen_weiter(n, RUNDEN)) fertig(n, false, "Der Lader auf der Platine meldet sich nicht");
        break;
    case P_RETTEN:
        if (seit(n, n->phase_ms, RETTEN_MS)) {
            fertig(n, false, "Die Platine hat sich nach dem Einschalten nicht gemeldet");
        } else if (nla_modus(n) == NLA_M_ORIGINAL) {
            fertig(n, false, nla_sperre(n));
        } else {
            const uint8_t p[1] = {RR_L_INFO};
            rahmen(n, RR_LADER, neue_folge(n), p, 1, true);
        }
        break;
    case P_PROBE: probe_takt(n); break;
    default: break;
    }
}

// ------------------------------------------------------------------ Von außen
void nla_init(nla_t *n, const nla_rueckrufe_t *r)
{
    memset(n, 0, sizeof *n);
    n->r = *r;
    n->baudrate = BAUD;
    n->programm_ms = n->lader_ms = n->status_ms = n->gut_ms = n->ende_ms = n->rocket_ms = -1;
    rr_empfang_init(&n->emp);
}

nla_modus_t nla_modus(const nla_t *n)
{
    if (n->phase >= P_INFO && n->phase <= P_START) return NLA_M_LADER;    // beim Löschen schweigt er
    if (!seit(n, n->lader_ms, DA_MS)) return NLA_M_LADER;
    if (!seit(n, n->programm_ms, DA_MS)) return NLA_M_PROGRAMM;
    return seit(n, n->rocket_ms, DA_MS) ? NLA_M_UNBEKANNT : NLA_M_ORIGINAL;
}

// Fehler, bei denen die Maschine nicht in den Lader darf: Er hat keine Wächter, und seine Seite am
// Display überdeckt „Netzstecker ziehen“. Die Hauptplatine lehnt in diesen Fällen auch selbst ab
static const char *heisser_fehler(uint32_t bits)
{
    if (bits >> RR_F_SSR_KLEBT_KAFFEE & 1) return "Fehler F10: SSR Kaffeekessel klebt. Netzstecker ziehen";
    if (bits >> RR_F_SSR_KLEBT_DAMPF & 1) return "Fehler F11: SSR Dampfkessel klebt. Netzstecker ziehen";
    if (bits >> RR_F_UEBERTEMP_KAFFEE & 1) return "Fehler F04: Kaffeekessel zu heiß. Erst beheben und quittieren";
    if (bits >> RR_F_UEBERTEMP_DAMPF & 1) return "Fehler F05: Dampfkessel zu heiß. Erst beheben und quittieren";
    return NULL;
}

const char *nla_sperre(const nla_t *n)
{
    switch (nla_modus(n)) {
    case NLA_M_LADER: return NULL;                // alle Lasten sind aus
    case NLA_M_ORIGINAL: return "Auf der Platine läuft noch Rockets Software. Unsere muss einmal über CNP aufgespielt werden";
    case NLA_M_PROGRAMM: break;
    default: return n->r.raus_blind ? NULL : "Keine Verbindung zur Platine";
    }
    if (!n->hallo_da) return "Die Platine hat sich noch nicht vorgestellt";
    if (n->hallo.geraet != RR_G_ORIGINALPLATINE) return "Das ist nicht die Originalplatine";
    if (seit(n, n->status_ms, FRISCH_MS)) return "Die Platine meldet ihren Zustand nicht";
    if (n->zustand != RR_Z_STANDBY && n->zustand != RR_Z_FEHLER) return "Nur im Standby möglich: Maschine zuerst ausschalten";
    return heisser_fehler(n->fehler_bits);
}

const char *nla_starten(nla_t *n, const nla_abbild_t *a)
{
    if (nla_laeuft(n)) return "Es läuft schon ein Update";
    if (!a || !a->d) return "Es gibt keine Datei zum Aufspielen";
    const char *g = nla_sperre(n);
    if (g) return g;
    n->a = *a;
    n->lauf_ms = n->ms;
    n->stelle = 0;
    n->op = 0;
    n->von_vorn = n->suchen = n->einstiege = n->starts = 0;
    n->abbruch = n->sucht = false;
    n->fehler[0] = 0;
    text(n, NLA_VORBEREITEN, 0, "Update wird vorbereitet");
    switch (nla_modus(n)) {
    case NLA_M_LADER: info(n); break;
    case NLA_M_PROGRAMM: phase(n, P_VORBEREITEN); break;
    default:
        baud(n, BAUD);
        text(n, NLA_EINSTIEG, 1, "Die Platine antwortet nicht. Maschine ausschalten, 10 Sekunden warten und wieder einschalten");
        phase(n, P_RETTEN);
        break;
    }
    return NULL;
}

bool nla_laeuft(const nla_t *n) { return n->phase != P_RUHE; }
bool nla_wartet(const nla_t *n) { return n->phase == P_RETTEN; }

bool nla_abbrechen(nla_t *n)
{
    if (!nla_laeuft(n)) return false;
    n->abbruch = true;
    return true;
}

bool nla_aktiv(const nla_t *n) { return n->phase >= P_SUCHEN || n->sucht; }
int nla_prozent(const nla_t *n) { return n->prozent; }
const char *nla_text(const nla_t *n) { return n->text; }
const char *nla_fehler(const nla_t *n) { return n->schritt == NLA_FEHLER ? n->fehler : NULL; }
int64_t nla_seit_ms(const nla_t *n) { return nla_laeuft(n) ? n->ms - n->lauf_ms : n->ende_ms < 0 ? -1 : n->ms - n->ende_ms; }
