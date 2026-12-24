// Nachgebaute Originalplatine an CN4 für die Host-Tests: unser Programm und der Lader nach firmware/gemeinsam/rr_protokoll.h, der
// Flash löscht und schreibt in Stücken, der Strom kann an jeder Stelle ausfallen, der Takt darf falsch gehen, Rahmen gehen
// verloren, kommen doppelt oder verfälscht. Daneben der ESP mit derselben Anbindung wie das Gerät (n_cn4, n_lader, n_regel,
// Sendetor n_platine). Zeit in ms, ohne Warten.
//
// Der Chip prüft mit: Er zählt Löschen, Schreiben und Start ohne Zustimmung und jeden Einstieg im falschen Zustand.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_cn4.h"

// ------------------------------------------------------------------ Leitung: Rahmen mit Ankunftszeit
typedef struct {
    int64_t ab;
    size_t n;
    uint8_t d[200];
} paket_t;
#define WARTEND 64
typedef struct {
    paket_t p[WARTEND];
    int lese, n;
    int64_t frei;                      // bis dahin ist die Leitung belegt
    int zahl;                          // Rahmen bisher
} leitung_t;

// Störung: Rahmen Nr. bei (1 …) einer Richtung weglassen, doppeln oder verfälschen; oder zufällig mit Anteil promille
enum { ST_KEINE, ST_WEG, ST_DOPPELT, ST_KAPUTT };
typedef struct {
    int art, richtung, bei, promille;
    unsigned zufall;
} stoerung_t;

enum { AUS, PRUEFT, FENSTER, PROGRAMM, LADER, LOESCHT, RECHNET };
typedef struct {
    uint8_t flash[NLA_ABBILD_MAX];
    int lage;
    int64_t bis;                       // PRUEFT, FENSTER, RECHNET, LOESCHT: Ende bzw. nächster Sektor
    bool langsam;                      // die CRC wird von Hand gerechnet: 3 s beim ABSCHLUSS, 1,5 s beim Start
    bool merker;                       // nach dem Neustart im Lader bleiben
    bool netz_ein;                     // letzter Start durch Einschalten, nicht durch den Watchdog
    int takt;                          // Abweichung in Promille, im Programm ausgeglichen
    bool unkorrigiert;                 // auch das Programm geht falsch
    uint8_t zustand, geraet;
    uint32_t fehler_aktiv, fehler_verriegelt;   // Bit = Fehlernummer
    bool stumm;                        // das Programm läuft, sagt aber nichts
    bool startet_nicht;                // das Programm fällt sofort in den Lader zurück
    bool crc_null, falsche_version, ohne_lader, rocket;
    int64_t status_ab, meldung_ab, reset_ab;
    rr_empfang_t emp;
    // Lader
    uint8_t lz;
    uint16_t naechste, laenge, version;
    uint32_t crc;
    int sektor;
    uint8_t kopf[8];                   // Kennung und CRC, erst beim Abschluss geschrieben
    uint8_t beginn_folge;
    int flash_kaputt;                  // so viele Schreibvorgänge schlagen fehl
    int vorgang, strom_weg_bei;        // Löschen eines Sektors oder Schreiben von 8 Byte; beim wievielten der Strom ausfällt
    // Zähler
    int beginn, schreiben, start, einstieg_falsch, ohne_zustimmung, info;
} chip_t;

typedef struct {
    int64_t ms;
    chip_t c;
    leitung_t zum_chip, zum_esp;
    stoerung_t st;
    // ESP
    nsw_t tor;
    n_regel_t r;
    nc4_t cn4;
    nla_t *l;                          // = &cn4.lader
    uint32_t baud;
    bool erlaubt;                      // der Benutzer hat zugestimmt
    int baudwechsel, enden, takt_ms, gesendet;
    bool letztes_ok;
    char letztes[160];
} welt_t;

static uint32_t rnd(unsigned *s)
{
    *s = *s * 1103515245u + 12345u;
    return *s >> 8;
}

static double chip_baud(const chip_t *c)
{
    const bool korrigiert = c->lage == PROGRAMM && !c->unkorrigiert;
    return 115200.0 * (korrigiert ? 1.0 : 1.0 + c->takt / 1000.0);
}

static void leiten(welt_t *w, leitung_t *l, int richtung, const uint8_t *d, size_t n)
{
    l->zahl++;
    int art = ST_KEINE;
    if (w->st.art && w->st.richtung == richtung && l->zahl == w->st.bei) art = w->st.art;
    if (w->st.promille && (int)(rnd(&w->st.zufall) % 1000) < w->st.promille) art = 1 + (int)(rnd(&w->st.zufall) % 3);
    if (art == ST_WEG) return;
    const double v = w->baud / chip_baud(&w->c);
    for (int mal = art == ST_DOPPELT ? 2 : 1; mal > 0; mal--) {
        if (l->n >= WARTEND || n > sizeof l->p[0].d) abort();
        paket_t *p = &l->p[(l->lese + l->n++) % WARTEND];
        memcpy(p->d, d, n);
        p->n = n;
        if (art == ST_KAPUTT) p->d[rnd(&w->st.zufall) % n] ^= (uint8_t)(1u << (rnd(&w->st.zufall) % 8));
        // Mehr als 1 % auseinander gilt hier als unlesbar, strenger als der UART: So muss die Suche wirklich die nächste Stufe treffen
        if (v > 1.01 || v < 1 / 1.01)
            for (size_t i = 0; i < n; i++) p->d[i] = (uint8_t)(rnd(&w->st.zufall) | 0x80u);
        if (l->frei < w->ms) l->frei = w->ms;
        l->frei += 1 + (int64_t)(n / 12);         // 11,5 Byte je ms
        p->ab = l->frei;
    }
}

static const paket_t *angekommen(welt_t *w, leitung_t *l)
{
    if (l->n == 0 || l->p[l->lese].ab > w->ms) return NULL;
    const paket_t *p = &l->p[l->lese];
    l->lese = (l->lese + 1) % WARTEND;
    l->n--;
    return p;
}

// ------------------------------------------------------------------ Chip
static uint16_t b16(const uint8_t *d) { return (uint16_t)(d[0] << 8 | d[1]); }
static uint32_t b32(const uint8_t *d) { return (uint32_t)b16(d) << 16 | b16(d + 2); }
static uint16_t l16(const uint8_t *d) { return (uint16_t)(d[0] | d[1] << 8); }

static bool programm_gut(const chip_t *c)
{
    const uint16_t n = b16(c->flash + 8);
    return memcmp(c->flash, "R58H", 4) == 0 && n >= NLA_KOPF && n <= NLA_ABBILD_MAX && n % 4 == 0 && b16(c->flash + 14) == 1 &&
           rr_crc32(0, c->flash + 8, n - 8u) == b32(c->flash + 4);
}

static void chip_senden(welt_t *w, uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    uint8_t aus[RR_LEITUNG_MAX];
    leiten(w, &w->zum_esp, 1, aus, rr_rahmen_bauen(typ, folge, nutz, n, aus));
}

static void chip_lader_antwort(welt_t *w, uint8_t op, uint8_t folge, uint8_t erg)
{
    chip_t *c = &w->c;
    rr_lader_antwort_t a = {.op = op, .ergebnis = erg, .zustand = c->lz, .version = 1, .anfang = NLA_ANFANG, .ende = NLA_ENDE,
                            .naechste = c->naechste};
    if (c->lz == RR_LZ_GUELTIG) {
        a.prog_version = b16(c->flash + 10);
        a.prog_crc = b32(c->flash + 4);
    }
    uint8_t p[RR_NUTZ_MAX];
    chip_senden(w, RR_LADER_ANTWORT, folge, p, rr_pack_lader_antwort(&a, p));
    c->meldung_ab = w->ms + 500;
}

static void neustart(welt_t *w, bool netz_ein)
{
    chip_t *c = &w->c;
    c->lage = PRUEFT;
    c->bis = w->ms + (c->langsam ? 1500 : 70);
    c->reset_ab = 0;
    c->netz_ein = netz_ein;
    rr_empfang_init(&c->emp);
}

static void strom(welt_t *w, bool an)
{
    nsw_versorgung(&w->tor, an);
    if (an) {
        w->c.merker = false;
        neustart(w, true);
    } else {
        w->c.lage = AUS;
        w->zum_chip.n = 0;
    }
}

// Ein Flash-Vorgang. false = der Strom fiel dabei aus
static bool vorgang(welt_t *w)
{
    if (++w->c.vorgang != w->c.strom_weg_bei) return true;
    strom(w, false);
    return false;
}

static void chip_lader_rahmen(welt_t *w, uint8_t folge, const uint8_t *d, size_t n)
{
    chip_t *c = &w->c;
    const uint8_t op = n ? d[0] : 0;
    uint8_t erg = RR_OK;
    if (op == RR_L_BEGINN || op == RR_L_SCHREIBEN || op == RR_L_ABSCHLUSS || op == RR_L_START) c->ohne_zustimmung += !w->erlaubt;
    switch (op) {
    case RR_L_INFO: c->info++; break;
    case RR_L_BEGINN:
        c->beginn++;
        if (n != 11) erg = RR_UNBEKANNT;
        else if (l16(d + 1) != NLA_ANFANG || l16(d + 3) < NLA_KOPF || l16(d + 3) > NLA_ABBILD_MAX || l16(d + 3) % 4) erg = RR_GRENZE;
        if (erg != RR_OK) break;
        c->laenge = l16(d + 3);
        c->crc = (uint32_t)l16(d + 7) << 16 | l16(d + 5);
        c->version = l16(d + 9);
        c->lz = RR_LZ_LEER;
        c->lage = LOESCHT;
        c->sektor = 0;
        c->bis = w->ms + 21;
        c->beginn_folge = folge;
        return;                                   // Antwort erst nach dem Löschen
    case RR_L_SCHREIBEN: {
        const uint32_t v = (uint32_t)l16(d + 1) - NLA_ANFANG;
        const uint32_t ende = (c->laenge + 127u) / 128u * 128u;
        c->schreiben++;
        if (n != 131) erg = RR_UNBEKANNT;
        else if (c->lz != RR_LZ_EMPFANG) erg = RR_FALSCHER_ZUSTAND;
        else if (v % 128 || v >= ende || v > (uint32_t)(c->naechste - NLA_ANFANG)) erg = RR_GRENZE;
        else if (v < (uint32_t)(c->naechste - NLA_ANFANG)) {      // Wiederholung
            uint8_t soll[128];
            memcpy(soll, c->flash + v, 128);
            if (v == 0) memcpy(soll, c->kopf, 8);
            erg = memcmp(soll, d + 3, 128) ? RR_ABGELEHNT : RR_OK;
        } else {
            for (uint32_t i = 0; i < 128; i += 8) {
                uint8_t acht[8];
                memcpy(acht, d + 3 + i, 8);
                if (v == 0 && i == 0) {
                    memcpy(c->kopf, acht, 8);
                    memset(acht, 0xFF, 8);
                }
                if (!vorgang(w)) {
                    memcpy(c->flash + v + i, acht, 4);
                    return;
                }
                for (uint32_t k = 0; k < 8; k++)
                    if (c->flash[v + i + k] != 0xFF) erg = RR_FLASH;     // nicht gelöscht
                memcpy(c->flash + v + i, acht, 8);
            }
            if (c->flash_kaputt > 0) {
                c->flash_kaputt--;
                erg = RR_FLASH;
            }
            if (erg == RR_OK) c->naechste = (uint16_t)(c->naechste + 128);
            else c->lz = RR_LZ_LEER;
        }
        break;
    }
    case RR_L_ABSCHLUSS:
        if (c->lz == RR_LZ_GUELTIG) break;
        if (c->lz != RR_LZ_EMPFANG || c->naechste - NLA_ANFANG < c->laenge) {
            erg = RR_FALSCHER_ZUSTAND;
            break;
        }
        if (!vorgang(w)) {
            memcpy(c->flash, c->kopf, 3);
            return;
        }
        memcpy(c->flash, c->kopf, 8);
        c->lz = programm_gut(c) && b32(c->flash + 4) == c->crc && b16(c->flash + 8) == c->laenge ? RR_LZ_GUELTIG : RR_LZ_LEER;
        if (c->lz != RR_LZ_GUELTIG) erg = RR_ABGELEHNT;
        if (c->langsam) {
            c->lage = RECHNET;
            c->bis = w->ms + 3000;
            c->beginn_folge = folge;
            return;
        }
        break;
    case RR_L_START:
        c->start++;
        if (c->lz != RR_LZ_GUELTIG) erg = RR_FALSCHER_ZUSTAND;
        else c->reset_ab = w->ms + 45;
        break;
    default: erg = RR_UNBEKANNT; break;
    }
    chip_lader_antwort(w, op, folge, erg);
}

static void chip_programm_rahmen(welt_t *w, const rr_empfang_t *e)
{
    chip_t *c = &w->c;
    uint8_t p[RR_NUTZ_MAX];
    if (c->stumm) return;
    if (e->typ == RR_HALLO) {
        const rr_hallo_antwort_t h = {.fw_version = (uint16_t)(b16(c->flash + 10) + c->falsche_version),
                                      .bild_crc = c->crc_null ? 0 : b32(c->flash + 4), .geraet = c->geraet};
        chip_senden(w, RR_HALLO_ANTWORT, e->folge, p, rr_pack_hallo_antwort(&h, p));
    } else if (e->typ == RR_EINST_LESEN) {
        const rr_einst_wert_t v = {.schluessel = l16(e->nutz)};
        chip_senden(w, RR_EINST, e->folge, p, rr_pack_einst_wert(&v, p));
    } else if (e->typ == RR_BEFEHL) {
        uint8_t b;
        int32_t arg;
        if (!rr_unpack_befehl(e->nutz, e->nutz_n, &b, &arg)) return;
        rr_antwort_t a = {.auf_typ = RR_BEFEHL, .auf_folge = e->folge, .ergebnis = RR_OK};
        if (b == RR_B_BOOTLOADER) {
            const bool darf = c->zustand == RR_Z_STANDBY || c->zustand == RR_Z_FEHLER;
            c->einstieg_falsch += !darf || arg != RR_BOOTLOADER_MAGIE || !w->erlaubt;
            // Die Hauptplatine lehnt bei Übertemperatur oder klebendem SSR selbst ab
            const uint32_t heiss = 1u << RR_F_UEBERTEMP_KAFFEE | 1u << RR_F_UEBERTEMP_DAMPF | 1u << RR_F_SSR_KLEBT_KAFFEE |
                                   1u << RR_F_SSR_KLEBT_DAMPF;
            a.ergebnis = c->ohne_lader ? RR_UNBEKANNT : !darf ? RR_FALSCHER_ZUSTAND
                       : (c->fehler_aktiv | c->fehler_verriegelt) & heiss ? RR_FEHLER_AKTIV : RR_OK;
            if (a.ergebnis == RR_OK) {
                c->merker = true;
                c->reset_ab = w->ms + 40;
            }
        }
        chip_senden(w, RR_ANTWORT, e->folge, p, rr_pack_antwort(&a, p));
    }
}

static void chip_takt(welt_t *w)
{
    chip_t *c = &w->c;
    const paket_t *p;
    if (c->rocket && w->ms % 500 == 0) {          // Rockets Software: DGUS, die Maschine fragt von selbst
        const uint8_t dgus[] = {0x5A, 0xA5, 0x06, 0x83, 0x00, 0x14, 0x01, 0x4C, 0x33};
        leiten(w, &w->zum_esp, 1, dgus, sizeof dgus);
    }
    if (c->rocket || c->lage == AUS) {
        while (angekommen(w, &w->zum_chip)) {}
        return;
    }
    if (c->reset_ab && w->ms >= c->reset_ab) neustart(w, false);
    if (c->lage == PRUEFT && w->ms >= c->bis) {
        const bool gut = programm_gut(c);
        if (c->merker || !gut || c->startet_nicht) {
            c->lage = LADER;
            c->merker = false;
            c->lz = gut ? RR_LZ_GUELTIG : RR_LZ_LEER;
            c->naechste = NLA_ANFANG;
            chip_lader_antwort(w, 0, 0, RR_OK);
        } else {
            c->lage = c->netz_ein ? FENSTER : PROGRAMM;
            c->bis = w->ms + 5000;                    // LADER_FENSTER in lader.s
        }
    }
    if (c->lage == FENSTER && w->ms >= c->bis) c->lage = PROGRAMM;
    if (c->lage == RECHNET && w->ms >= c->bis) {
        c->lage = LADER;
        chip_lader_antwort(w, RR_L_ABSCHLUSS, c->beginn_folge, c->lz == RR_LZ_GUELTIG ? RR_OK : RR_ABGELEHNT);
    }
    while (c->lage == LOESCHT && w->ms >= c->bis) {
        if (!vorgang(w)) {                        // ein halb gelöschter Sektor liest sich beliebig
            for (int i = 0; i < 512; i++) c->flash[512 * c->sektor + i] |= (uint8_t)rnd(&w->st.zufall);
            return;
        }
        memset(c->flash + 512 * c->sektor, 0xFF, 512);
        c->bis += 21;
        if (++c->sektor == 60) {
            c->lage = LADER;
            c->lz = RR_LZ_EMPFANG;
            c->naechste = NLA_ANFANG;
            chip_lader_antwort(w, RR_L_BEGINN, c->beginn_folge, RR_OK);
        }
    }
    while ((p = angekommen(w, &w->zum_chip))) {
        for (size_t i = 0; i < p->n; i++) {
            if (c->lage == LOESCHT || c->lage == RECHNET || c->lage == PRUEFT || c->lage == AUS || c->reset_ab) break;      // er hört nicht zu
            if (!rr_empfang_byte(&c->emp, p->d[i])) continue;
            if (c->lage == PROGRAMM) {
                chip_programm_rahmen(w, &c->emp);
            } else if (c->emp.typ == RR_LADER) {
                if (c->lage == FENSTER) {
                    c->lage = LADER;
                    c->lz = RR_LZ_GUELTIG;
                    c->naechste = NLA_ANFANG;
                }
                chip_lader_rahmen(w, c->emp.folge, c->emp.nutz, c->emp.nutz_n);
            }
        }
        if (c->lage == AUS) return;
    }
    if (c->lage == PROGRAMM && w->ms >= c->status_ab) {
        const rr_status_t s = {.laufzeit_ms = (uint32_t)w->ms, .zustand = c->zustand, .flags = RR_FL_VERBINDUNG,
                               .fehler_aktiv = c->fehler_aktiv, .fehler_verriegelt = c->fehler_verriegelt};
        uint8_t n[RR_NUTZ_MAX];
        c->status_ab = w->ms + 100;
        if (!c->stumm) chip_senden(w, RR_STATUS, 0, n, rr_pack_status(&s, n));
    }
    if (c->lage == LADER && !c->reset_ab && w->ms >= c->meldung_ab) chip_lader_antwort(w, 0, 0, RR_OK);
}

// ------------------------------------------------------------------ ESP: Anbindung wie in main/leitung.c, der UART ist leiten()
static void esp_uart(void *ctx, const uint8_t *d, size_t n)
{
    welt_t *w = ctx;
    w->gesendet++;
    leiten(w, &w->zum_chip, 0, d, n);
}
static void esp_regel_raus(void *ctx, const uint8_t *d, size_t n)
{
    welt_t *w = ctx;
    nsw_senden(&w->tor, NSW_EIGEN, d, n, w->ms);
}
static void esp_baud(void *ctx, uint32_t b)
{
    welt_t *w = ctx;
    w->baud = b;
    w->baudwechsel++;
    w->zum_esp.n = 0;
}

static void esp_start(welt_t *w)
{
    const bool freigabe = w->tor.freigabe;
    nsw_init(&w->tor, freigabe, esp_uart, w);
    nsw_wahl(&w->tor, NSW_W_EIGEN);
    nsw_versorgung(&w->tor, w->c.lage != AUS);
    n_regel_init(&w->r, esp_regel_raus, w, 0x0102, 7);
    w->r.geraet_vorgabe = RR_G_ORIGINALPLATINE;
    w->r.ohne_senden = !freigabe;
    nc4_init(&w->cn4, &w->tor, &w->r, esp_baud, w);
    w->l = &w->cn4.lader;
    w->baud = 115200;
    w->erlaubt = false;
}

static void esp_takt(welt_t *w)
{
    const paket_t *p;
    if (w->ms % w->takt_ms) return;
    while ((p = angekommen(w, &w->zum_esp))) {
        const paket_t da = *p;                    // esp_baud verwirft den Rest
        nc4_rein(&w->cn4, da.d, da.n, w->ms);
    }
    nc4_takt(&w->cn4, w->ms);
}

static void vor(welt_t *w, int64_t ms)
{
    for (const int64_t bis = w->ms + ms; w->ms < bis;) {
        w->ms++;
        chip_takt(w);
        esp_takt(w);
    }
}

// Frische Welt: das Programm alt läuft im Standby
static void welt_init(welt_t *w, const uint8_t *alt, size_t alt_n, bool freigabe)
{
    memset(w, 0, sizeof *w);
    w->ms = 1000;
    w->takt_ms = 10;
    w->st.zufall = 1;
    memset(w->c.flash, 0xFF, sizeof w->c.flash);
    memcpy(w->c.flash, alt, alt_n);
    w->c.zustand = RR_Z_STANDBY;
    w->c.geraet = RR_G_ORIGINALPLATINE;
    w->c.lage = PROGRAMM;
    rr_empfang_init(&w->c.emp);
    w->tor.freigabe = freigabe;
    esp_start(w);
}
