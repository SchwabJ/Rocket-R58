// MQTT: was es aus dem Kern liest und wie Befehle zu Absichten werden. Beschreibung in n_mqtt.h.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "n_intern.h"
#include "n_mqtt.h"

static double zahl(const n_kern_t *k, int w) { return k->wert[w].art == NW_ZAHL ? k->wert[w].z : NAN; }
static int8_t wahr(const n_kern_t *k, int w) { return k->wert[w].art == NW_BOOL ? (int8_t)k->wert[w].b : NMQ_UNBEKANNT; }

// nw_text schneidet lange Texte nach Bytes: ein halbes UTF-8-Zeichen am Ende weg, sonst kann Home Assistant nichts lesen
static void ganze_zeichen(char *t)
{
    const size_t n = strlen(t);
    size_t i = n;
    while (i > 0 && ((unsigned char)t[i - 1] & 0xC0) == 0x80) i--;
    if (!i || (unsigned char)t[i - 1] < 0xC0) return;
    const unsigned char c = (unsigned char)t[i - 1];
    const size_t soll = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
    if (n - (i - 1) < soll) t[i - 1] = 0;
}

static void grenzen(const n_kern_t *k, int art, int16_t *lo, int16_t *hi)
{
    double a, b;
    if (!na_bereich(k, art, &a, &b)) return;
    *lo = (int16_t)ceil(a);
    *hi = (int16_t)floor(b);
}

void nmq_kern_stand(const n_kern_t *k, nmq_stand_t *s)
{
    nmq_stand_leer(s);
    const n_wert_t *z = &k->wert[RP_W_MASCHINE_ZUSTAND];
    if (z->art == NW_TEXT && strcmp(z->t, "unbekannt") != 0) n_kopieren(s->zustand, sizeof s->zustand, z->t);
    if (!strcmp(s->zustand, "aufheizen") && nk_kuehlt(k)) n_kopieren(s->zustand, sizeof s->zustand, "kuehlt");
    // Ein/Aus wie der Matter-Endpunkt „Maschine“ (maschine.standby == false), dazu „aus“
    const int8_t standby = wahr(k, RP_W_MASCHINE_STANDBY);
    if (!strcmp(s->zustand, "aus")) s->maschine = 0;
    else if (standby != NMQ_UNBEKANNT) s->maschine = !standby;
    if (s->maschine == 0) s->bereit = 0;
    else if (k->l.phase) s->bereit = strcmp(k->l.phase, "bereit") == 0;
    s->dampfkessel = wahr(k, RP_W_KESSEL_DAMPF_AN);

    const double nr = zahl(k, RP_W_FEHLER_NUMMER);
    if (!isnan(nr)) {
        s->fehler_aktiv = nr != 0;
        const n_wert_t *t = &k->wert[RP_W_FEHLER_TEXT];
        if (nr == 0) n_kopieren(s->fehler, sizeof s->fehler, "Kein Fehler");
        else {   // n_kopieren schneidet an Zeichengrenzen
            const int n = snprintf(s->fehler, sizeof s->fehler, "%d: ", (int)nr);
            if (n > 0 && (size_t)n < sizeof s->fehler) n_kopieren(s->fehler + n, sizeof s->fehler - (size_t)n,
                                                                t->art == NW_TEXT ? t->t : "Fehler");
            ganze_zeichen(s->fehler);
        }
    }

    s->kaffee_soll = zahl(k, RP_W_KESSEL_KAFFEE_SOLL);
    s->dampf_soll = zahl(k, RP_W_KESSEL_DAMPF_SOLL);
    s->kaffee_ist = zahl(k, RP_W_KESSEL_KAFFEE_IST);
    s->dampf_ist = zahl(k, RP_W_KESSEL_DAMPF_IST);
    grenzen(k, RP_A_SOLL_KAFFEE, &s->kaffee_lo, &s->kaffee_hi);
    grenzen(k, RP_A_SOLL_DAMPF, &s->dampf_lo, &s->dampf_hi);
    const n_wert_t *einheit = &k->wert[RP_W_MASCHINE_EINHEIT];
    s->fahrenheit = !k->rg && einheit->art == NW_TEXT && !strcmp(einheit->t, "F");

    s->leistung_w = k->l.leistung_w;
    s->energie_kwh = n_kern_energie_gesichert_wh(k) / 1000.0;

    // Letzter Shot: der jüngste echte Bezug (ohne Gesten, Spülen und Reinigung)
    for (int i = 0; i < k->l.b_n; i++) {
        const nl_bezug_t *b = nl_bezug_nr(&k->l, i);
        if (b && b->klasse == NLK_BEZUG) {
            s->shot_s = b->dauer_s;
            break;
        }
    }
}

int nmq_kern_befehl(n_kern_t *k, nmq_e_t e, double wert, char *grund, size_t max, uint16_t *absicht)
{
    *absicht = 0;
    if (max) grund[0] = 0;
    int art;
    n_wert_t w = nw_null();
    switch (e) {
    case NMQ_E_MASCHINE: art = wert != 0 ? RP_A_EIN : RP_A_STANDBY; break;
    case NMQ_E_KAFFEE_SOLL: art = RP_A_SOLL_KAFFEE; w = nw_zahl(wert); break;
    case NMQ_E_DAMPF_SOLL: art = RP_A_SOLL_DAMPF; w = nw_zahl(wert); break;
    case NMQ_E_DAMPFKESSEL: art = RP_A_DAMPFKESSEL; w = nw_bool(wert != 0); break;
    default:
        if (max) n_kopieren(grund, max, "kein Befehl für die Maschine");
        return 404;
    }
    // Derselbe Weg wie die App und Matter: alle Prüfungen und Sperren liegen in nk_absicht
    const char *code = NULL;
    const na_eintrag_t *eintrag = NULL;
    const int status = nk_absicht(k, k->v.absichten[art].art, &w, "mqtt", grund, max, &code, &eintrag);
    if (status == 202 && eintrag) {
        *absicht = eintrag->id;
    } else {
        char t[320];   // Grund und Bezeichnung ganz, das Journal kürzt an Zeichengrenzen
        snprintf(t, sizeof t, "MQTT: %s abgelehnt: %s", k->v.absichten[art].label, max ? grund : "");
        n_kern_journal(k, "mqtt", t);
    }
    return status;
}

bool nmq_kern_beendet(const n_kern_t *k, uint16_t absicht)
{
    const na_eintrag_t *e = na_finden(k, absicht);
    return !e || e->zustand != NA_AUSSTEHEND;
}
