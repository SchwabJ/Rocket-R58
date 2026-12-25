#include "st_logik.h"

static const int8_t orte[8][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}};

void st_logik_start(st_logik_t *l)
{
    l->gueltig = l->im_bezug = l->haelt = false;
    l->logo = ST_LOGO_DS;
    l->kaffee = l->dampf = 0;
    l->still = l->halt = l->letzte = l->wandern = 0;
    l->ort = 0;
    l->sprache = ST_DEUTSCH;
    l->r.lage = ST_DUNKEL;
    l->r.dauer_ds = 0;
    l->r.laeuft = 0;
    l->r.helligkeit = 50;
    l->r.drehung = ST_EINBAU;
    l->r.sh1106 = 0;
    l->r.mitte_x = l->r.mitte_y = 0;
    l->r.halten_s = 0;
}

void st_logik_rahmen(st_logik_t *l, const st_rahmen_t *r)
{
    if (r->lage == ST_BEZUG) {
        l->im_bezug = true;
        l->haelt = false;
        l->letzte = r->dauer_ds;
    } else if (r->lage == ST_VORBRUEHEN) {
        l->im_bezug = l->haelt = false;   // ein neuer Bezug: die Zeit des vorigen ist vorbei, seine eigene beginnt noch nicht
    } else {
        if (l->im_bezug) {
            l->haelt = true;
            l->halt = 0;
            // Der letzte Rahmen des Bezugs kann verloren gegangen sein, der Sender nennt die Dauer weiter
            if (r->dauer_ds > l->letzte && !st_vorwaermt(r)) l->letzte = r->dauer_ds;
        }
        l->im_bezug = false;
        if (r->lage == ST_DUNKEL || r->lage == ST_FEHLER) l->haelt = false;
    }
    if (r->lage == ST_DUNKEL) l->logo = l->kaffee = l->dampf = 0;
    else if (l->gueltig && l->r.lage == ST_DUNKEL) l->logo = ST_LOGO_DS;   // Maschine geht an
    if (r->laeuft & ST_L_KAFFEE) l->kaffee = ST_HEIZT_DS;
    if (r->laeuft & ST_L_DAMPF) l->dampf = ST_HEIZT_DS;
    l->r = *r;
    l->gueltig = true;
    l->still = 0;
}

void st_logik_zehntel(st_logik_t *l)
{
    if (l->still < ST_STILLE_DUNKEL_DS) l->still++;
    if (l->still >= ST_STILLE_DS) {
        l->im_bezug = l->haelt = false;
        l->kaffee = l->dampf = 0;
    }
    if (l->logo) l->logo--;
    if (l->kaffee) l->kaffee--;
    if (l->dampf) l->dampf--;
    if (l->haelt && ++l->halt >= (uint16_t)l->r.halten_s * 10u) l->haelt = false;
    if (!l->im_bezug && !l->haelt && ++l->wandern >= ST_WANDERN_DS) {
        l->wandern = 0;
        l->ort = (l->ort + 1u) & 7u;
    }
}

void st_logik_bild(const st_logik_t *l, st_bild_t *b)
{
    const uint8_t lage = l->r.lage;
    const uint8_t pumpe = l->r.laeuft & (ST_L_PUMPE | ST_L_FUELLT);
    const uint8_t heizt = (uint8_t)((l->kaffee ? ST_L_KAFFEE : 0u) | (l->dampf ? ST_L_DAMPF : 0u));
    b->art = ST_ART_AUS;
    b->wort = 0;
    b->sprache = l->sprache;
    b->laeuft = 0;
    b->sekunden = 0;
    b->gewicht = l->r.halten_s;
    b->drehung = l->r.drehung;
    b->dx = (int8_t)(l->r.mitte_x + orte[l->ort][0]);
    b->dy = (int8_t)(l->r.mitte_y + orte[l->ort][1]);
    if (l->still >= (l->gueltig ? ST_STILLE_DS : ST_ERSTE_MELDUNG_DS)) {
        if (l->still < ST_STILLE_DUNKEL_DS) b->art = ST_ART_KEINE_DATEN;
        return;
    }
    if (!l->gueltig) {
        b->art = ST_ART_LOGO;
        return;
    }
    if (lage == ST_DUNKEL) return;
    if (lage == ST_FEHLER) {
        b->art = ST_ART_FEHLER;
        return;
    }
    if (lage == ST_VORBRUEHEN) {   // wie der Bezug nicht auf das Logo warten
        b->art = ST_ART_ZUSTAND;
        b->wort = ST_W_VORBRUEHEN;
        b->laeuft = l->r.laeuft & ST_L_PUMPE ? ST_L_PUMPE : ST_L_FUELLT;   // Pumpe, in der Pause der Tropfen
        return;
    }
    if (l->im_bezug || (l->haelt && l->r.halten_s)) {
        b->art = l->im_bezug ? ST_ART_BEZUG : ST_ART_ENDE;
        // Das Füllventil hat hier kein Symbol: Die Pumpe läuft ohnehin, und für vier ist die Öffnung zu schmal
        if (l->im_bezug) b->laeuft = (uint8_t)((l->r.laeuft & ST_L_PUMPE) | heizt);
        b->sekunden = l->letzte / 10u;
        if (b->sekunden > 999u) b->sekunden = 999u;
        return;
    }
    if (l->logo) {
        b->art = ST_ART_LOGO;
        return;
    }
    b->art = ST_ART_ZUSTAND;
    // Beim Füllen steht der Tropfen auch für die Pumpe
    b->laeuft = (uint8_t)((pumpe & ST_L_FUELLT ? ST_L_FUELLT : pumpe) | heizt);
    if (lage == ST_SPUELT) b->wort = ST_W_SPUELT;
    else if (lage == ST_ENTKALKT) b->wort = ST_W_ENTKALKT;
    else if (lage == ST_SERVICE) b->wort = ST_W_SERVICE;
    else if (pumpe & ST_L_FUELLT) b->wort = ST_W_FUELLT;
    else if (pumpe) b->wort = ST_W_PUMPE;
    else if (st_vorwaermt(&l->r)) {   // Dass ein Kessel dabei kurz nachheizt, zeigt es nicht
        b->art = ST_ART_VORWAERMEN;
        b->wort = ST_W_VORWAERMEN;
        b->laeuft = 0;
        b->sekunden = l->r.dauer_ds & (uint16_t)~ST_REST;
    } else if (lage == ST_HEIZT) b->wort = ST_W_HEIZT;
    else b->art = ST_ART_BEREIT;
}
