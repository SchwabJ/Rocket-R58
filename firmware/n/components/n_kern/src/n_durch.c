// Durchreichen mit Einschleusen von Tasten, siehe n_durch.h.
#include "n_durch.h"
#include <string.h>

#define VP_TASTE 0x1000
#define VP_SEITE_WECHSELN 0x0084
#define LUECKE_MS 3   // Pause, nach der ein angefangener Rahmen als abgebrochen gilt (wie leitung.c)

// Kopf der Antwort auf „Lesen VP 1000 ×3“ mit CRC: 5A A5 LEN=0C 83 VP=1000 n=3
static const uint8_t VORLAGE[7] = {0x5A, 0xA5, 0x0C, 0x83, 0x10, 0x00, 0x03};

static uint16_t wort(const uint8_t *f, int i) { return (uint16_t)((f[7 + 2 * i] << 8) | f[8 + 2 * i]); }

// ------------------------------------------------------------------ Beobachtung echter Antworten
static void beobachten(void *ctx, dgus_art_t art, const uint8_t *f, uint16_t n)
{
    ndr_t *d = ctx;
    if (art != DGUS_ART_RAHMEN) return;
    const dgus_rahmen_t r = dgus_zerlegen(f, n, true, 2);
    if (!r.gueltig || r.crc != DGUS_CRC_OK || r.cmd != 0x83 || r.da < 5) return;
    const uint16_t vp = (uint16_t)((r.d[0] << 8) | r.d[1]);
    if (vp != VP_TASTE) return;
    d->z.abfragen++;
    const uint16_t taste = (uint16_t)((r.d[3] << 8) | r.d[4]);
    if (r.da >= 7) d->seite = (uint16_t)((r.d[5] << 8) | r.d[6]);
    if (taste == 0) {
        if (d->ruhig < 255) d->ruhig++;
    } else {
        d->ruhig = 0;
        d->beruehrt = true;
        d->beruehrung_ms = d->jetzt_ms;
    }
}

void ndr_init(ndr_t *d)
{
    memset(d, 0, sizeof *d);
    dgus_parser_init(&d->beob, beobachten, d);
}

void ndr_erlauben(ndr_t *d, bool erlaubt) { d->erlaubt = erlaubt; }

bool ndr_haelt(const ndr_t *d) { return d->haelt; }

// ------------------------------------------------------------------ Tasten
static void taste_weg(ndr_t *d, int64_t ms)
{
    d->kopf = (uint8_t)((d->kopf + 1) % NDR_SCHLANGE);
    d->anzahl--;
    d->ersetzt = false;
    d->naechste_ms = ms + NDR_PAUSE_MS;
    if (d->anzahl == 0) d->virt = false;   // Folge fertig: die Antworten zeigen wieder die echte Seite
}

// Alle wartenden Tasten verwerfen (Abbruch: nach einer Abweichung keine Folge von Tasten weiterdrücken)
static void alle_weg(ndr_t *d, int64_t ms)
{
    while (d->anzahl > 0) taste_weg(d, ms);
    d->virt = false;
}

static bool einreihen(ndr_t *d, uint16_t code, uint16_t seite, bool lokal, int64_t ms)
{
    if (d->anzahl >= NDR_SCHLANGE || ms < d->sperre_bis_ms) return false;
    const uint8_t i = (uint8_t)((d->kopf + d->anzahl) % NDR_SCHLANGE);
    d->schlange[i] = (ndr_taste_t){.code = code, .seite = seite, .lokal = lokal, .seit_ms = ms};
    d->anzahl++;
    return true;
}

bool ndr_taste(ndr_t *d, uint16_t code, uint16_t seite, bool lokal, int64_t ms)
{
    return code != 0 && einreihen(d, code, seite, lokal, ms);
}

bool ndr_seite(ndr_t *d, uint16_t seite, int64_t ms) { return seite != 0 && einreihen(d, 0, seite, false, ms); }

// Eine gemeldete Seite gilt, solange noch etwas ansteht oder auf die Quittung wartet (und nicht abgelaufen ist)
static bool virt_gilt(const ndr_t *d, int64_t ms)
{
    return d->virt && d->erlaubt && ms < d->virt_bis_ms && ms >= d->sperre_bis_ms;
}

// Darf die nächste echte Antwort gehalten werden?
static bool bereit(const ndr_t *d, int64_t ms)
{
    if (!d->erlaubt || d->anzahl == 0 || d->ersetzt) return false;
    if (ms < d->naechste_ms || ms < d->sperre_bis_ms) return false;
    if (d->ruhig < NDR_RUHIG_MIN) return false;
    if (d->beruehrt && ms - d->beruehrung_ms < NDR_BERUEHRUNG_MS) return false;
    return true;
}

void ndr_maschine_rahmen(ndr_t *d, const uint8_t *f, uint16_t n, int64_t ms)
{
    if (!d->ersetzt && !d->virt) return;
    const dgus_rahmen_t r = dgus_zerlegen(f, n, true, 2);
    if (!r.gueltig || r.crc == DGUS_CRC_FALSCH || r.cmd != 0x82 || r.da < 4) return;
    uint16_t adr = 0;
    const uint16_t k = dgus_vp_bereich(&r, &adr);
    if (d->virt && k >= 2 && adr <= VP_SEITE_WECHSELN && (uint32_t)adr + k > VP_SEITE_WECHSELN + 1u) {
        d->virt = false;   // die Maschine schaltet das echte Display um: ab jetzt gilt wieder dessen Seite
        d->ruhig = 0;
    }
    if (!d->ersetzt) return;
    if (k > 0 && adr <= VP_TASTE && (uint32_t)adr + k > VP_TASTE) {
        d->z.quittiert++;   // die Maschine hat die Taste verarbeitet und VP 1000 zurückgesetzt
        d->ruhig = 0;       // nächste Taste erst nach 3 ruhigen Abfragen auf der dann gültigen Seite
        taste_weg(d, ms);
    }
}

// ------------------------------------------------------------------ Display → Maschine
static uint16_t loslassen(ndr_t *d, uint8_t *aus, uint16_t o)
{
    memcpy(aus + o, d->halt, d->halt_n);
    o = (uint16_t)(o + d->halt_n);
    d->haelt = false;
    d->halt_n = 0;
    return o;
}

// Wort 1 (Seite) der gehaltenen Antwort setzen und die CRC neu rechnen
static void seite_setzen(uint8_t *f, uint16_t seite)
{
    f[9] = (uint8_t)(seite >> 8);
    f[10] = (uint8_t)(seite & 0xFF);
    const uint16_t c = dgus_crc16_modbus(f + 3, 10);
    f[13] = (uint8_t)(c & 0xFF);
    f[14] = (uint8_t)(c >> 8);
}

// Gehaltene Antwort ist vollständig: ersetzen, überlagern oder unverändert weitergeben
static uint16_t entscheiden(ndr_t *d, int64_t ms, uint8_t *aus, uint16_t o)
{
    uint8_t *f = d->halt;
    const uint16_t crc_ist = (uint16_t)(f[13] | (f[14] << 8));
    const ndr_taste_t *t = &d->schlange[d->kopf];
    if (dgus_crc16_modbus(f + 3, 10) != crc_ist) {
        d->z.abbruch_crc++;
        alle_weg(d, ms);
    } else if (wort(f, 0) != 0) {
        d->z.abbruch_taste++;   // echte Berührung: sie geht unverändert durch, Fernbefehle 60 s gesperrt
        d->sperre_bis_ms = ms + NDR_SPERRE_MS;
        alle_weg(d, ms);
    } else if (d->halt_taste && t->code == 0) {
        seite_setzen(f, t->seite);   // das Display „wechselt“ die Seite: nur Meldung, keine Taste, keine Quittung
        d->virt = true;
        d->virt_seite = t->seite;
        d->virt_bis_ms = ms + NDR_VIRT_MS;
        d->z.seitenmeldungen++;
        d->ruhig = 0;
        taste_weg(d, ms);
        if (d->anzahl > 0) {   // die Folge geht weiter: Seite bleibt gemeldet
            d->virt = true;
            d->virt_bis_ms = ms + NDR_VIRT_MS;
        }
    } else if (d->halt_taste) {
        const uint16_t jetzt = d->virt ? d->virt_seite : wort(f, 1);
        if (t->seite != NDR_SEITE_EGAL && jetzt != t->seite) {
            d->z.abbruch_seite++;
            alle_weg(d, ms);
        } else {
            f[7] = (uint8_t)(t->code >> 8);
            f[8] = (uint8_t)(t->code & 0xFF);
            if (d->virt) {
                seite_setzen(f, d->virt_seite);
                d->virt_bis_ms = ms + NDR_VIRT_MS;
            } else {
                const uint16_t c = dgus_crc16_modbus(f + 3, 10);
                f[13] = (uint8_t)(c & 0xFF);
                f[14] = (uint8_t)(c >> 8);
            }
            d->z.ersetzt++;
            d->ersetzt = true;
            d->ersetzt_ms = ms;
            d->ruhig = 0;   // die nächste Taste erst nach neuen ruhigen Abfragen
        }
    } else if (d->virt) {
        seite_setzen(f, d->virt_seite);   // die Folge läuft: die Maschine soll die gemeldete Seite weiter sehen
        d->z.ueberlagert++;
    }
    return loslassen(d, aus, o);
}

// Rahmengrenzen mitführen (wie der Zerleger: 5A A5 LEN, dann LEN Byte)
static void spur(ndr_t *d, uint8_t b)
{
    switch (d->spur) {
    case 0: if (b == 0x5A) d->spur = 1; break;
    case 1: d->spur = b == 0xA5 ? 2 : (b == 0x5A ? 1 : 0); break;
    case 2:
        d->rest = b;
        d->spur = b ? 3 : 0;
        break;
    default:
        if (--d->rest == 0) d->spur = 0;
        break;
    }
}

uint16_t ndr_display_bytes(ndr_t *d, const uint8_t *in, uint16_t n, int64_t ms, uint8_t *aus, uint16_t max)
{
    if (max < (uint32_t)n + NDR_ANTWORT_N) return 0;   // Aufrufer hat zu wenig Platz: Programmierfehler
    if (n > 0 && d->spur != 0 && ms - d->jetzt_ms > LUECKE_MS) d->spur = 0;   // abgebrochener Rahmen
    d->jetzt_ms = ms;
    uint16_t o = 0;
    for (uint16_t i = 0; i < n; i++) {
        const uint8_t b = in[i];
        const bool anfang = d->spur == 0 && b == 0x5A;
        spur(d, b);
        dgus_parser_rein(&d->beob, b, (uint32_t)(ms * 1000));
        if (d->haelt) {
            const uint8_t pos = d->halt_n;
            d->halt[d->halt_n++] = b;
            if (pos < sizeof VORLAGE && b != VORLAGE[pos]) {
                d->z.halten_anders++;
                o = loslassen(d, aus, o);
            } else if (d->halt_n == NDR_ANTWORT_N) {
                o = entscheiden(d, ms, aus, o);
            }
        } else if (anfang && (bereit(d, ms) || virt_gilt(d, ms))) {
            d->halt_taste = bereit(d, ms);
            d->haelt = true;
            d->halt[0] = b;
            d->halt_n = 1;
            d->halt_ms = ms;
        } else {
            aus[o++] = b;
        }
    }
    return o;
}

uint16_t ndr_schritt(ndr_t *d, int64_t ms, uint8_t *aus, uint16_t max)
{
    uint16_t o = 0;
    if (d->haelt && ms - d->halt_ms > NDR_HALTEN_MAX_MS && max >= d->halt_n) {
        d->z.halten_frist++;   // Antwort kam nicht vollständig: unverändert weiter, Taste bleibt
        o = loslassen(d, aus, o);
    }
    dgus_parser_ruhe(&d->beob, (uint32_t)(ms * 1000), LUECKE_MS * 1000u);
    if (d->virt && (ms >= d->virt_bis_ms || d->anzahl == 0)) d->virt = false;
    if (d->anzahl > 0) {
        const ndr_taste_t *t = &d->schlange[d->kopf];
        if (d->ersetzt ? ms - d->ersetzt_ms > NDR_QUITTUNG_MS
                       : (!d->haelt && ms - t->seit_ms > NDR_WARTEN_MAX_MS)) {
            d->z.verworfen_frist++;
            taste_weg(d, ms);
        }
    }
    return o;
}
