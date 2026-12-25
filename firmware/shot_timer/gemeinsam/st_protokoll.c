#include "st_protokoll.h"

static void abschliessen(uint8_t *aus)
{
    aus[0] = ST_KENNUNG;
    aus[1] = ST_VERSION;
    const uint16_t c = st_crc(aus, ST_LAENGE - 2u);
    aus[10] = (uint8_t)(c >> 8);
    aus[11] = (uint8_t)c;
}

bool st_kodieren_sprache(uint8_t sprache, uint8_t aus[ST_LAENGE])
{
    if (sprache >= ST_SPRACHEN) return false;
    for (uint8_t i = 4; i < ST_LAENGE; i++) aus[i] = 0;
    aus[2] = ST_SPRACHE;
    aus[3] = sprache;
    abschliessen(aus);
    return true;
}

bool st_kodieren(const st_rahmen_t *r, uint8_t aus[ST_LAENGE])
{
    if (r->lage >= ST_LAGEN || r->laeuft > ST_L_ALLE || r->helligkeit > 100 || r->drehung > 3 || r->sh1106 > 1 || r->mitte_x < -8 || r->mitte_x > 7 ||
        r->mitte_y < -8 || r->mitte_y > 7)
        return false;
    aus[2] = r->lage;
    aus[3] = (uint8_t)(r->dauer_ds >> 8);
    aus[4] = (uint8_t)r->dauer_ds;
    aus[5] = r->laeuft;
    aus[6] = r->helligkeit;
    aus[7] = (uint8_t)(r->drehung | r->sh1106 << 2);
    aus[8] = (uint8_t)((uint8_t)r->mitte_x << 4 | ((uint8_t)r->mitte_y & 0x0Fu));
    aus[9] = r->halten_s;
    abschliessen(aus);
    return true;
}

// 4 Bit mit Vorzeichen
static int8_t halb(uint8_t w)
{
    w &= 0x0Fu;
    return (int8_t)(w >= 8u ? w - 16 : w);
}

static uint8_t lesen(const uint8_t *p, st_rahmen_t *r)
{
    const uint16_t c = st_crc(p, ST_LAENGE - 2u);
    if (p[10] != (uint8_t)(c >> 8) || p[11] != (uint8_t)c) return ST_NICHTS;
    if (p[1] == ST_BEFEHL) return p[3] == ST_TYP ? ST_KAM_BEFEHL : ST_NICHTS;
    if (p[2] == ST_SPRACHE) return p[3] < ST_SPRACHEN ? ST_KAM_SPRACHE : ST_NICHTS;
    if (p[2] >= ST_LAGEN || p[5] > ST_L_ALLE || p[6] > 100u || (p[7] & 0xF8u)) return ST_NICHTS;
    r->lage = p[2];
    r->dauer_ds = (uint16_t)((uint16_t)p[3] << 8 | p[4]);
    r->laeuft = p[5];
    r->helligkeit = p[6];
    r->drehung = p[7] & 3u;
    r->sh1106 = p[7] >> 2 & 1u;
    r->mitte_x = halb(p[8] >> 4);
    r->mitte_y = halb(p[8]);
    r->halten_s = p[9];
    return ST_KAM_RAHMEN;
}

static bool art(uint8_t b) { return b == ST_VERSION || b == ST_BEFEHL; }

uint8_t st_empfange(st_empfaenger_t *e, uint8_t byte, st_rahmen_t *r)
{
    uint8_t *p = e->puffer;
    p[e->n++] = byte;
    if (e->n == ST_LAENGE) {
        const uint8_t was = lesen(p, r);
        if (was) {
            e->n = 0;
            return was;
        }
    }
    // Der Anfang stimmt nicht (mehr): bis zur nächsten möglichen Kennung vorrücken, damit kein heiler Rahmen verloren geht
    if (e->n == ST_LAENGE || p[0] != ST_KENNUNG || (e->n > 1 && !art(p[1]))) {
        uint8_t ab = 1;
        while (ab < e->n && (p[ab] != ST_KENNUNG || (ab + 1u < e->n && !art(p[ab + 1u])))) ab++;
        uint8_t n = 0;
        while (ab < e->n) p[n++] = p[ab++];
        e->n = n;
    }
    return ST_NICHTS;
}
