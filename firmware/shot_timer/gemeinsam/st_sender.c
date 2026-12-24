#include "st_sender.h"
#include <string.h>
#include "st_crc.h"
#include "st_protokoll.h"

enum { P_ANFANG, P_SEKTOR, P_ENDE, P_FRAGE };

#define ANTWORT_MS 400u        // Löschen und Schreiben eines Sektors samt Antwort, reichlich
#define LUECKE_MS (ST_PAUSE_MS + 10u)
#define NEUSTART_MS 400u       // Reset und Prüfsumme über das ganze Programm
#define SUCHEN_MS 60000u       // so lange nach dem Chip rufen: Zeit, um einen hängenden Timer aus- und einzuschalten
#define FRAGE_MS 5000u
#define VERSUCHE 6u
#define RUNDEN 3u

static bool vorbei(uint32_t ms, uint32_t wann) { return (int32_t)(ms - wann) >= 0; }
static uint16_t zahl(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

static void phase(st_sender_t *s, uint8_t p, uint32_t ms, uint32_t in, uint32_t hoechstens)
{
    s->phase = p;
    s->wartet = false;
    s->versuche = 0;
    s->ab = ms + in;
    s->schluss = ms + in + hoechstens;
}

bool st_datei_gut(const uint8_t *d, uint32_t laenge)
{
    if (laenge < ST_PROGRAMM_MIN || laenge > ST_PROGRAMM_MAX || d[0] != 'S' || d[1] != 'T' || zahl(&d[ST_K_LAENGE]) != laenge) return false;
    for (unsigned i = 0; i < 8; i++)
        if (d[ST_K_BESTAETIGT + i] != 0xFF) return false;
    return st_crc(d + ST_K_START, (uint16_t)(laenge - ST_K_START)) == zahl(&d[ST_K_PRUEFSUMME]);
}

void st_sender_frage(st_sender_t *s, uint32_t ms)
{
    memset(s, 0, sizeof *s);
    phase(s, P_FRAGE, ms, LUECKE_MS, FRAGE_MS);
}

bool st_sender_start(st_sender_t *s, const uint8_t *datei, uint32_t laenge, uint32_t ms)
{
    memset(s, 0, sizeof *s);
    if (!st_datei_gut(datei, laenge)) {
        s->ergebnis = ST_S_DATEI;
        return false;
    }
    s->datei = datei;
    s->laenge = (uint16_t)laenge;
    phase(s, P_ANFANG, ms, LUECKE_MS, SUCHEN_MS);
    return true;
}

static uint16_t rahmen(uint8_t phase, uint8_t sektor, const uint8_t *datei, uint16_t laenge, uint8_t *aus)
{
    uint16_t n = ST_BEFEHL_LAENGE - 2u;
    aus[0] = ST_KENNUNG;
    if (phase == P_SEKTOR) {
        const uint32_t ab = (uint32_t)sektor * ST_SEKTOR_BYTES;
        const uint32_t rest = laenge - ab;
        aus[1] = ST_SEKTOR;
        aus[2] = sektor;
        memset(&aus[3], 0xFF, ST_SEKTOR_BYTES);
        memcpy(&aus[3], datei + ab, rest < ST_SEKTOR_BYTES ? rest : ST_SEKTOR_BYTES);
        n = ST_SEKTOR_LAENGE - 2u;
    } else {
        aus[1] = ST_BEFEHL;
        aus[2] = phase == P_ANFANG ? ST_B_ANFANG : phase == P_ENDE ? ST_B_ENDE : ST_B_FRAGE;
        aus[3] = ST_TYP;
        memset(&aus[4], 0, 6);
        if (phase != P_FRAGE) memcpy(&aus[4], &datei[ST_K_LAENGE], 6);
    }
    const uint16_t c = st_crc(aus, n);
    aus[n] = (uint8_t)(c >> 8);
    aus[n + 1u] = (uint8_t)c;
    return n + 2u;
}

uint16_t st_sender_takt(st_sender_t *s, uint32_t ms, uint8_t aus[ST_SEKTOR_LAENGE])
{
    if (s->ergebnis != ST_S_LAEUFT || !vorbei(ms, s->ab)) return 0;
    if (vorbei(ms, s->schluss) || (s->phase != P_ANFANG && s->phase != P_FRAGE && s->versuche >= VERSUCHE)) {
        s->ergebnis = s->phase == P_FRAGE && s->datei ? ST_S_STARTET_NICHT : ST_S_STUMM;
        return 0;
    }
    if (s->versuche < 255) s->versuche++;
    const uint16_t n = rahmen(s->phase, s->sektor, s->datei, s->laenge, aus);
    const uint32_t dauer = (uint32_t)n * 10000u / 9600u + 1u;
    memset(s->fenster, 0, sizeof s->fenster);
    s->hoert_ab = ms + dauer;
    s->ab = ms + dauer + ANTWORT_MS;
    s->wartet = true;
    return n;
}

static void naechster(st_sender_t *s, uint8_t sektor, uint32_t ms)
{
    const uint8_t alle = (uint8_t)((s->laenge + ST_SEKTOR_BYTES - 1u) / ST_SEKTOR_BYTES);
    s->sektor = sektor;
    s->fortschritt = (uint8_t)(sektor * 95u / alle);
    phase(s, sektor < alle ? P_SEKTOR : P_ENDE, ms, LUECKE_MS, SUCHEN_MS);
}

static bool neue_runde(st_sender_t *s, st_s_ergebnis_t sonst)
{
    if (++s->runden < RUNDEN) return true;
    s->ergebnis = (uint8_t)sonst;
    return false;
}

static void antwort(st_sender_t *s, const uint8_t *a, uint32_t ms)
{
    const uint8_t e = a[2];
    const bool lader = a[1] == ST_VON_LADER;
    s->wartet = false;
    s->ab = ms + LUECKE_MS;
    s->von = a[1];
    s->pruefsumme = zahl(&a[4]);
    s->version = zahl(&a[6]);
    if (s->phase == P_FRAGE) {
        if (!s->datei) s->ergebnis = ST_S_FERTIG;
        else if (!lader && memcmp(&a[4], &s->datei[ST_K_PRUEFSUMME], 4) == 0) {
            s->ergebnis = ST_S_FERTIG;
            s->fortschritt = 100;
        } else s->ab = ms + ANTWORT_MS;
    } else if (e == ST_E_GLEICH) {
        s->ergebnis = s->phase == P_ANFANG ? ST_S_SCHON_DA : ST_S_FERTIG;   // nach ENDE: Nur die erste Antwort ging verloren
        s->fortschritt = 100;
    } else if (s->phase == P_ANFANG) {
        if (e == ST_E_WECHSELT) s->ab = ms + NEUSTART_MS;
        else if (lader && e == ST_E_GUT) naechster(s, 0, ms);
    } else if (e == ST_E_UNPASSEND || !lader) {
        // Der Chip hat neu gestartet und weiß nichts vom Auftrag
        if (neue_runde(s, ST_S_STUMM)) phase(s, P_ANFANG, ms, LUECKE_MS, SUCHEN_MS);
    } else if (s->phase == P_SEKTOR) {
        if (e == ST_E_GUT && a[3] == s->sektor) naechster(s, (uint8_t)(s->sektor + 1u), ms);
        else if (e == ST_E_FLASH && s->versuche >= VERSUCHE) s->ergebnis = ST_S_FLASH;
    } else if (e == ST_E_GUT) {
        s->fortschritt = 98;
        phase(s, P_FRAGE, ms, NEUSTART_MS, FRAGE_MS);
    } else if (e == ST_E_FEHLT || e == ST_E_CRC) {
        if (neue_runde(s, ST_S_FLASH)) naechster(s, e == ST_E_CRC ? 0 : a[3], ms);
    } else if (s->versuche >= VERSUCHE) s->ergebnis = ST_S_FLASH;
}

void st_sender_byte(st_sender_t *s, uint8_t b, uint32_t ms)
{
    uint8_t *f = s->fenster;
    if (s->ergebnis != ST_S_LAEUFT || !s->wartet || !vorbei(ms, s->hoert_ab)) return;
    memmove(f, f + 1, ST_ANTWORT_LAENGE - 1u);
    f[ST_ANTWORT_LAENGE - 1u] = b;
    if (f[0] == ST_ANTWORT && (f[1] == ST_VON_PROGRAMM || f[1] == ST_VON_LADER) && st_crc(f, ST_ANTWORT_LAENGE - 2u) == zahl(&f[8]))
        antwort(s, f, ms);
}

// ------------------------------------------------------------------ Blind: der Weg über die Hauptplatine hat keinen Rückkanal
// Der Lader merkt sich, welche Sektoren da sind, solange der Auftrag gleich bleibt. Was in einer Runde verloren geht, bringt die nächste.
#define BLIND_NEUSTART_MS 1000u    // nach ANFANG und ENDE: „Update“ malen, Reset, Prüfsumme, Vermerk im Flash

bool st_blind_start(st_blind_t *s, const uint8_t *datei, uint32_t laenge, uint8_t runden, uint32_t ms)
{
    memset(s, 0, sizeof *s);
    if (!runden || !st_datei_gut(datei, laenge)) return false;
    s->datei = datei;
    s->laenge = (uint16_t)laenge;
    s->runden = runden;
    s->phase = P_ANFANG;
    s->ab = ms + LUECKE_MS;
    s->laeuft = true;
    return true;
}

// Der Rahmen in s->rahmen ist hinaus: Was kommt danach?
static void blind_weiter(st_blind_t *s)
{
    const uint8_t alle = (uint8_t)((s->laenge + ST_SEKTOR_BYTES - 1u) / ST_SEKTOR_BYTES);
    if (s->phase == P_SEKTOR) {
        if (++s->sektor >= alle) s->phase = P_ENDE;
    } else if (++s->mal >= 2u) {                                   // jeden Befehl zweimal, ein verlorener kostete die ganze Runde
        s->mal = 0;
        if (s->phase == P_ANFANG) {
            s->phase = P_SEKTOR;
            s->sektor = 0;
        } else if (s->phase == P_FRAGE) s->laeuft = false;
        else s->phase = ++s->runde < s->runden ? P_ANFANG : P_FRAGE;   // FRAGE: Das neue Programm vermerkt sich als bestätigt
    }
    s->fortschritt = s->laeuft ? (uint8_t)((s->runde * alle + (s->phase == P_SEKTOR ? s->sektor : s->phase == P_ENDE ? alle : 0u)) * 99u / (s->runden * alle)) : 100u;
}

int16_t st_blind_byte(st_blind_t *s, uint32_t ms)
{
    if (!s->laeuft || !vorbei(ms, s->ab)) return -1;
    if (s->stelle && ms - s->letztes > ST_BLIND_LUECKE_MS) {       // der Lader hat den Anfang schon verworfen
        if (++s->erneut > ST_BLIND_ERNEUT) {
            s->laeuft = false;
            return -1;
        }
        s->wiederholt++;
        s->stelle = 0;
        s->ab = ms + LUECKE_MS;
        return -1;
    }
    s->letztes = ms;
    if (!s->n) s->n = rahmen(s->phase, s->sektor, s->datei, s->laenge, s->rahmen);
    const uint8_t b = s->rahmen[s->stelle++];
    if (s->stelle == s->n) {
        s->ab = ms + (s->phase == P_SEKTOR ? ANTWORT_MS : BLIND_NEUSTART_MS);
        s->n = s->stelle = 0;
        s->erneut = 0;
        blind_weiter(s);
    }
    return b;
}
