#include "st_symbole.h"
#include <string.h>
#include "st_protokoll.h"

#define KALT_AB 100      // 0,01 K unter dem Soll: ab hier heizt der Kessel wirklich auf ...
#define WARM_AB 30       // ... und bis hier. Halten schwankt um ±0,1 K (Kaffee) und ±0,02 K (Dampf)
#define PROBE_MS 500u
#define LUECKE_MS 2000u  // so lange ohne STATUS: von vorn

static bool kalt(bool war, int16_t t, int16_t soll)
{
    return t != INT16_MIN && soll - t > (war ? WARM_AB : KALT_AB);
}

static void ziehen(st_symbole_t *s, const st_maschine_t *m, uint32_t ms)
{
    if (m->fuellt) {
        s->fuellte = true;
        s->fuell_ms = ms;
    } else if (s->fuellte && ms - s->fuell_ms >= ST_SYM_NACH_FUELLEN_MS) s->fuellte = false;
    if (m->t_dampf == INT16_MIN || (s->zahl && ms - s->ms >= LUECKE_MS)) {
        s->zahl = 0;
        s->zieht = false;
        if (m->t_dampf == INT16_MIN) return;
    }
    if (s->zahl && ms - s->ms < PROBE_MS) return;
    s->ms = ms;
    if (s->zahl == ST_SYM_PROBEN) memmove(&s->probe[0], &s->probe[1], sizeof s->probe - sizeof s->probe[0]);
    else s->zahl++;
    s->probe[s->zahl - 1u] = m->t_dampf;
    if (s->zahl < ST_SYM_PROBEN) return;
    const int anstieg = m->t_dampf - s->probe[0];
    // Hält die Heizung gegen, fällt die Temperatur nicht weiter, obwohl der Hahn offen ist: Erst wenn sie steigt, ist er zu
    if (s->zieht) s->zieht = anstieg < ST_SYM_STEIGT && s->dampf_kalt;
    else s->zieht = !s->fuellte && anstieg <= -ST_SYM_FALL;
}

uint8_t st_symbole(st_symbole_t *s, const st_maschine_t *m, uint32_t ms)
{
    if (m->durchgewaermt && !s->durchgewaermt) s->kaffee_kalt = s->dampf_kalt = false;
    s->durchgewaermt = m->durchgewaermt;
    s->kaffee_kalt = kalt(s->kaffee_kalt, m->t_kaffee, m->soll_kaffee);
    s->dampf_kalt = kalt(s->dampf_kalt || s->zieht, m->t_dampf, m->soll_dampf);
    ziehen(s, m, ms);
    const bool kaffee = m->bezug || (s->kaffee_kalt && m->stell_kaffee);
    const bool dampf = s->zieht || (!m->bezug && s->dampf_kalt && m->stell_dampf);
    uint8_t l = (uint8_t)((m->pumpe ? ST_L_PUMPE : 0u) | (m->fuellt ? ST_L_FUELLT : 0u) | (kaffee ? ST_L_KAFFEE : 0u) | (dampf ? ST_L_DAMPF : 0u));
    // „Heizt“ ohne Symbol sagt zu wenig: die letzten Zehntel gehören dem, der mehr heizt
    if (m->heizt_auf && !m->bezug && !kaffee && !dampf && (m->stell_kaffee || m->stell_dampf))
        l |= m->stell_kaffee >= m->stell_dampf ? ST_L_KAFFEE : ST_L_DAMPF;
    return l;
}
