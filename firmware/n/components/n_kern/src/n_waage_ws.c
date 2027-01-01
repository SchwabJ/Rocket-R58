#include "n_waage_ws.h"
#include "n_waage_paket.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HANDSCHLAG_MS 5000
#define STILL_FRAGEN_MS 4000          // so lange nichts gehört: ping
#define STILL_WEG_MS 10000
#define STILL_BEZUG_MS 4000           // im Bezug: Die Waage schickt alle 250 ms, die größte gemessene Lücke war 525 ms
#define TARA_MS 10000                 // so lange darf das Tarieren im Direktfunk dauern: an der Nano 1,4 bis 4,1 s gemessen
#define TARA_NULL_CG 50
#define TARA_HEBEL_MS 1000            // so lange nach dem Hebel darf er noch tarieren: Danach käme die Null erst mit dem Kaffee
#define TARA_WERT_MS 1000             // so alt darf dabei der letzte Wert sein
#define STUMM_MS 30000                // verbunden, aber kein einziges Gewicht: das ist keine Waage
#define RAHMEN_MAX 65536u
#define CG_MAX 1e8

// ------------------------------------------------------------------ JSON
typedef struct {
    const char *p, *e;
} les_t;

static void leer(les_t *l)
{
    while (l->p < l->e && (*l->p == ' ' || *l->p == '\t' || *l->p == '\r' || *l->p == '\n')) l->p++;
}

static bool nimm(les_t *l, char c)
{
    leer(l);
    if (l->p >= l->e || *l->p != c) return false;
    l->p++;
    return true;
}

// Zeichenkette nach z, gekürzt. Umschriebene Zeichen kommen in unseren Feldern nicht vor und werden zu „?“
static bool kette(les_t *l, char *z, size_t max)
{
    if (!nimm(l, '"')) return false;
    size_t n = 0;
    while (l->p < l->e && *l->p != '"') {
        char c = *l->p++;
        if ((unsigned char)c < 0x20) return false;
        if (c == '\\') {
            if (l->p >= l->e) return false;
            l->p++;
            c = '?';
        }
        if (z && n + 1 < max) z[n++] = c;
    }
    if (l->p >= l->e) return false;
    l->p++;
    if (z) z[n] = 0;
    return true;
}

static bool wort(les_t *l, const char *w)
{
    const size_t n = strlen(w);
    if ((size_t)(l->e - l->p) < n || memcmp(l->p, w, n)) return false;
    l->p += n;
    return true;
}

static bool zahl(les_t *l, double *z)
{
    char t[32];
    size_t n = 0;
    while (l->p < l->e && (isdigit((unsigned char)*l->p) || *l->p == '-' || *l->p == '+' || *l->p == '.' || *l->p == 'e' || *l->p == 'E')) {
        if (n + 1 >= sizeof t) return false;
        t[n++] = *l->p++;
    }
    t[n] = 0;
    char *e;
    *z = strtod(t, &e);
    return n && !*e && isfinite(*z);
}

// Verschachteltes überlesen, höchstens acht tief
static bool ueberlesen(les_t *l)
{
    int tief = 0;
    do {
        leer(l);
        if (l->p >= l->e) return false;
        const char c = *l->p;
        if (c == '"') {
            if (!kette(l, NULL, 0)) return false;
        } else {
            l->p++;
            if (c == '{' || c == '[') tief++;
            else if (c == '}' || c == ']') tief--;
            if (tief > 8 || tief < 0) return false;
        }
    } while (tief);
    return true;
}

static bool ganz(double d, uint32_t *z)
{
    if (!(d >= 0 && d <= 4294967295.0)) return false;
    *z = (uint32_t)d;
    return true;
}

static void text_nehmen(nww_satz_t *s, const char *name, const char *wert)
{
    const struct {
        const char *name;
        char *ziel;
        size_t max;
    } f[] = {{"type", s->type, sizeof s->type}, {"cmd", s->cmd, sizeof s->cmd}, {"grund", s->grund, sizeof s->grund},
             {"modell", s->modell, sizeof s->modell}, {"fassung", s->fassung, sizeof s->fassung}};
    for (size_t i = 0; i < sizeof f / sizeof *f; i++)
        if (!strcmp(name, f[i].name)) {
            size_t n = 0;             // geht in Log und JSON: nur druckbares ASCII
            for (; wert[n] && n + 1 < f[i].max; n++) f[i].ziel[n] = wert[n] >= 0x20 && wert[n] < 0x7f ? wert[n] : '?';
            f[i].ziel[n] = 0;
        }
}

static bool zahl_nehmen(nww_satz_t *s, const char *name, double z)
{
    uint32_t u;
    if (!strcmp(name, "grams")) {
        s->grams_da = true;
        s->gewicht = fabs(z * 100.0) <= CG_MAX;
        s->cg = s->gewicht ? (int32_t)lround(z * 100.0) : 0;
    } else if (!strcmp(name, "ms")) {
        return s->ms_da = ganz(z, &s->ms);
    } else if (!strcmp(name, "nr")) {
        return s->nr_da = ganz(z, &s->nr);
    } else if (!strcmp(name, "start")) {
        return s->start_da = ganz(z, &s->start);
    } else if (!strcmp(name, "rest_s")) {
        if (ganz(z, &u) && u <= 32767) s->rest_s = (int32_t)u;
    } else if (!strcmp(name, "rssi")) {
        if (z >= -127 && z < 0) s->rssi = (int32_t)z;
    }
    return true;
}

bool nww_lesen(const char *text, size_t n, nww_satz_t *s)
{
    memset(s, 0, sizeof *s);
    s->neustart = -1;
    s->rest_s = -1;
    les_t l = {text, text + n};
    if (!nimm(&l, '{')) return false;
    if (!nimm(&l, '}'))
        for (;;) {
            char name[16], wert[32];
            leer(&l);
            if (!kette(&l, name, sizeof name) || !nimm(&l, ':')) return false;
            leer(&l);
            if (l.p >= l.e) return false;
            double z;
            if (*l.p == '"') {
                if (!kette(&l, wert, sizeof wert)) return false;
                text_nehmen(s, name, wert);
            } else if (*l.p == '{' || *l.p == '[') {
                if (!ueberlesen(&l)) return false;
            } else if (wort(&l, "true") || wort(&l, "false")) {
                const bool w = l.p[-2] == 'u';   // tr-u-e, fal-s-e
                if (!strcmp(name, "ok")) s->ok_da = true, s->ok = w;
                if (!strcmp(name, "neustart")) s->neustart = w;
            } else if (wort(&l, "null")) {
                if (!strcmp(name, "grams")) s->grams_da = true, s->gewicht = false;
            } else if (!zahl(&l, &z) || !zahl_nehmen(s, name, z)) {
                return false;
            }
            if (nimm(&l, ',')) continue;
            if (nimm(&l, '}')) break;
            return false;
        }
    leer(&l);
    return l.p == l.e;
}

// ------------------------------------------------------------------ Senden
static bool rahmen(nww_t *w, uint8_t op, const void *d, size_t n)
{
    if (n > 125 || w->aus_n + 6 + n > NWW_AUS_MAX) return false;
    uint8_t *p = w->aus + w->aus_n;
    const uint32_t z = w->zufall();
    p[0] = (uint8_t)(0x80 | op);
    p[1] = (uint8_t)(0x80 | n);
    memcpy(p + 2, &z, 4);
    for (size_t i = 0; i < n; i++) p[6 + i] = ((const uint8_t *)d)[i] ^ p[2 + i % 4];
    w->aus_n = (uint16_t)(w->aus_n + 6 + n);
    return true;
}

static bool befehl(nww_t *w, const char *t)
{
    if (w->form != NWW_FORM_FUNK) return rahmen(w, 1, t, strlen(t));
    if (w->funk_cmd) return false;    // der vorige ist noch nicht abgeholt
    w->funk_bis = 0;
    w->funk_cmd = !strcmp(t, "tare") ? NWP_TARE : !strcmp(t, "an") ? NWP_AN : NWP_AUS;
    return true;
}

void nww_gesendet(nww_t *w, size_t n)
{
    if (n > w->aus_n) n = w->aus_n;
    memmove(w->aus, w->aus + n, w->aus_n - n);
    w->aus_n = (uint16_t)(w->aus_n - n);
}

// ------------------------------------------------------------------ Leben
void nww_init(nww_t *w, uint32_t (*zufall)(void))
{
    memset(w, 0, sizeof *w);
    w->zufall = zufall;
}

void nww_neue_waage(nww_t *w, nww_form_t form)
{
    w->form = form;
    w->start++;                       // auch wenn die neue zufällig höher zählt
    w->da = w->info_da = false;
    w->schlaeft = form == NWW_FORM_HDS;   // solange kein Gewicht kommt
    w->an_offen = w->aus_offen = w->frist = w->tara_offen = w->wert_ok = false;   // galt der alten
    w->wunsch = NWW_W_KEINER;
    w->modell[0] = w->fassung[0] = 0;
    w->rssi = 0;
    w->m_n = 0;
}

void nww_verbunden(nww_t *w, int64_t ms, const char *host)
{
    nww_getrennt(w);
    w->fehler = NULL;
    w->seit = w->gehoert = w->gefragt = w->gewicht_ms = ms;
    w->wiegt = false;
    static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char k[25];
    for (int i = 0; i < 21; i++) k[i] = B64[w->zufall() & 63u];
    k[21] = B64[(w->zufall() & 3u) << 4];   // 16 Byte: vom letzten Zeichen zählen zwei Bit
    k[22] = k[23] = '=';
    k[24] = 0;
    const int n = snprintf((char *)w->aus, NWW_AUS_MAX,
                           "GET /snapshot HTTP/1.1\r\nHost: %.63s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                           "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n", host, k);
    w->aus_n = (uint16_t)(n > 0 && n < NWW_AUS_MAX ? n : 0);
}

void nww_getrennt(nww_t *w)
{
    w->offen = w->schluss = w->im_rahmen = w->in_text = w->zu_lang = false;
    w->info_gefragt = w->rate_gefragt = false;
    w->kopf_n = w->text_n = w->aus_n = 0;
    w->rk_n = w->steuer_n = 0;
    w->rest = 0;
    w->funk_cmd = 0;
    w->funk_bis = w->tara_bis = 0;
    w->tara_offen = w->wert_ok = false;
    w->wunsch = NWW_W_KEINER;         // ein Tippen von vorhin gilt nach dem Wiederverbinden nicht mehr
}

// ------------------------------------------------------------------ Meldungen an den Kern
static void melden(nww_t *w, const nww_meldung_t *m)
{
    if (w->m_n == NWW_MELDUNGEN) {
        int i = 0;                        // das älteste Gewicht weicht: Das nächste kommt gleich, eine Antwort nur einmal
        while (i < NWW_MELDUNGEN - 1 && w->meldung[i].art != NWW_GEWICHT) i++;
        if (w->meldung[i].art != NWW_GEWICHT) i = 0;
        w->m_n--;
        memmove(w->meldung + i, w->meldung + i + 1, sizeof w->meldung[0] * (size_t)(w->m_n - i));
    }
    w->meldung[w->m_n++] = *m;
}

bool nww_meldung(nww_t *w, nww_meldung_t *m)
{
    if (!w->m_n) return false;
    *m = w->meldung[0];
    memmove(w->meldung, w->meldung + 1, sizeof w->meldung[0] * (size_t)--w->m_n);
    return true;
}

static void gewicht(nww_t *w, int64_t ms, const nww_satz_t *s)
{
    const nww_form_t form = s->nr_da ? NWW_FORM_1 : NWW_FORM_HDS;
    if (!s->ms_da || (w->form == NWW_FORM_1 && form == NWW_FORM_HDS)) {
        w->verworfen++;
        return;
    }
    // Zählt die Waage zurück, hat sie neu gestartet und einen neuen Nullwert
    if (w->da) {
        if (form != w->form || (int32_t)(s->ms - w->ms) < 0 || (form == NWW_FORM_1 && (int32_t)(s->nr - w->nr) < 0)) w->start++;
        else if (form == NWW_FORM_1 && s->nr == w->nr) return;
    }
    w->form = form;
    w->da = true;
    w->ms = s->ms;
    w->nr = form == NWW_FORM_1 ? s->nr : w->nr + 1;
    w->gewicht_ms = ms;
    w->werte++;
    const bool ok = s->gewicht && (!s->ok_da || s->ok);
    if (ok && !w->wiegt) w->wiegt_ms = ms;
    w->wiegt = ok;
    melden(w, &(nww_meldung_t){.art = NWW_GEWICHT,
                               .ms = ms,
                               .probe = {.start = w->start, .nr = w->nr, .ms = s->ms, .cg = ok ? s->cg : 0, .ok = ok,
                                         .grund = ok ? NWG_G_KEINER : !strcmp(s->grund, "aus") ? NWG_G_AUS : !strcmp(s->grund, "ueberlast") ? NWG_G_UEBERLAST : NWG_G_LESEFEHLER}});
}

static void nachricht(nww_t *w, int64_t ms)
{
    nww_satz_t s;
    if (w->zu_lang || !nww_lesen(w->text, w->text_n, &s)) {
        w->verworfen++;
        return;
    }
    if (!s.type[0]) {
        if (s.grams_da) gewicht(w, ms, &s);
        else w->verworfen++;
    } else if (!strcmp(s.type, "tara") || (!strcmp(s.type, "ok") && !strcmp(s.cmd, "tare"))) {
        melden(w, &(nww_meldung_t){.art = NWW_TARA, .ms = ms});
    } else if (!strcmp(s.type, "ok") && !strcmp(s.cmd, "an")) {
        melden(w, &(nww_meldung_t){.art = NWW_AN, .ms = ms, .neustart = s.neustart, .rest_s = (int)s.rest_s});
    } else if (!strcmp(s.type, "info")) {
        if (s.start_da) {
            if (w->info_da && s.start != w->info_start) w->start++;
            w->info_da = true;
            w->info_start = s.start;
        }
        snprintf(w->modell, sizeof w->modell, "%s", s.modell);
        snprintf(w->fassung, sizeof w->fassung, "%s", s.fassung);
        w->rssi = (int8_t)s.rssi;
    }
}

// Tariert ist, wenn das Gewicht auf null springt. Seit dem letzten Wert darf schon wieder Kaffee dazugekommen sein, bis zu 4 g/s. Kommt sie
// langsam durch die Null (Tasse leichter als beim letzten Tarieren), ist es nur Kaffee
static bool genullt(const nww_t *w, int64_t ms, int32_t cg)
{
    if (w->tara_null) return abs(cg) <= TARA_NULL_CG;
    const int64_t seit = ms - w->wert_ms, spiel = TARA_NULL_CG + (seit > TARA_MS ? TARA_MS : seit) * 4 / 10;
    return abs(cg) <= spiel && (w->wert_cg > 0 ? w->wert_cg - cg > TARA_NULL_CG : cg - w->wert_cg > spiel);   // weniger wird Kaffee nie
}

void nww_funk_gewicht(nww_t *w, int64_t ms, const nwg_probe_t *p)
{
    if (!w->offen) {
        nww_getrennt(w);
        w->offen = true;
        w->fehler = NULL;
        w->seit = ms;
    }
    // Neu gestartet, oder ihre Nummern gehen nach einem Abbruch zurück: Der Nullwert ist neu
    if (w->da && (p->start != w->info_start || (int32_t)(p->nr - w->nr) <= 0)) w->start++;
    w->da = true;
    w->info_start = p->start;
    w->nr = p->nr;
    w->ms = p->ms;
    w->gehoert = w->gewicht_ms = ms;
    w->werte++;
    if (w->tara_bis && ms > w->tara_bis) w->tara_bis = 0;
    if (w->tara_bis && p->ok && genullt(w, ms, p->cg)) {
        w->tara_bis = 0;
        melden(w, &(nww_meldung_t){.art = NWW_TARA, .ms = ms, .sprung = true});
    }
    w->wert_ok = p->ok;
    if (p->ok) {
        w->wert_cg = p->cg;
        w->wert_ms = ms;
    }
    nww_meldung_t m = {.art = NWW_GEWICHT, .ms = ms, .probe = *p};
    m.probe.start = w->start;
    melden(w, &m);
}

void nww_funk_antwort(nww_t *w, int64_t ms, uint8_t cmd, bool angenommen)
{
    if (!w->offen || !angenommen) return;   // eine Waage ohne „an“ und „aus“ sagt ab: Das ist kein Fehler
    if (cmd == NWP_TARE) {
        w->tara_bis = ms + TARA_MS;
        w->tara_null = !w->wert_ms || abs(w->wert_cg) <= TARA_NULL_CG;
    }
    else if (cmd == NWP_AN) melden(w, &(nww_meldung_t){.art = NWW_AN, .ms = ms, .neustart = -1, .rest_s = -1});
}

// ------------------------------------------------------------------ Empfang
static bool scheitern(nww_t *w, const char *grund)
{
    w->fehler = grund;
    return false;
}

static bool kopf_pruefen(nww_t *w)
{
    char *t = w->kopf;
    t[w->kopf_n] = 0;
    if (strncmp(t, "HTTP/1.1 101", 12)) return false;
    for (char *c = t; *c; c++) *c = (char)tolower((unsigned char)*c);
    return strstr(t, "\r\nupgrade: websocket") != NULL;
}

static bool rahmen_beginnt(nww_t *w)
{
    const uint8_t a = w->rk[0], b = w->rk[1];
    const uint8_t op = a & 0x0f;
    if ((a & 0x70) || (b & 0x80)) return false;   // keine Erweiterung vereinbart, der Server maskiert nie
    uint64_t n = b & 0x7f;
    if (n == 126) n = (uint64_t)w->rk[2] << 8 | w->rk[3];
    else if (n == 127) {
        n = 0;
        for (int i = 0; i < 8; i++) n = n << 8 | w->rk[2 + i];
    }
    if (n > RAHMEN_MAX) return false;
    if (op >= 8) {
        if (op > 10 || n > 125 || !(a & 0x80)) return false;
        w->steuer_n = 0;
    } else {
        if (op > 2 || (op == 0) != w->in_text) return false;   // Fortsetzung ohne Anfang oder neuer Anfang mitten darin
        if (op) {
            w->text_n = 0;
            w->zu_lang = op == 2;     // binär kennt keine der beiden Sprachen
            w->in_text = true;
        }
    }
    w->op = op;
    w->ende = a & 0x80;
    w->rest = n;
    return true;
}

static void rahmen_fertig(nww_t *w, int64_t ms)
{
    w->im_rahmen = false;
    w->rk_n = 0;
    if (w->op == 8) w->schluss = true;
    else if (w->op == 9) (void)rahmen(w, 10, w->steuer, w->steuer_n);
    else if (w->op < 8 && w->ende) {
        w->in_text = false;
        nachricht(w, ms);
    }
}

bool nww_rein(nww_t *w, int64_t ms, const uint8_t *d, size_t n)
{
    if (n) w->gehoert = ms;
    size_t i = 0;
    while (!w->offen && i < n) {
        if (w->kopf_n + 1 >= NWW_KOPF_MAX) return scheitern(w, "keine_waage");
        w->kopf[w->kopf_n++] = (char)d[i++];
        if (w->kopf_n >= 4 && !memcmp(w->kopf + w->kopf_n - 4, "\r\n\r\n", 4)) {
            if (!kopf_pruefen(w)) return scheitern(w, "keine_waage");
            w->offen = true;
        }
    }
    while (i < n && !w->schluss) {
        if (!w->im_rahmen) {
            w->rk[w->rk_n++] = d[i++];
            if (w->rk_n < 2) continue;
            const int l = w->rk[1] & 0x7f;
            if (w->rk_n < 2 + (l == 126 ? 2 : l == 127 ? 8 : 0)) continue;
            if (!rahmen_beginnt(w)) return scheitern(w, "unverstaendlich");
            w->im_rahmen = true;
            if (!w->rest) rahmen_fertig(w, ms);
            continue;
        }
        const size_t k = n - i < w->rest ? n - i : (size_t)w->rest;
        if (w->op >= 8) {
            memcpy(w->steuer + w->steuer_n, d + i, k);
            w->steuer_n = (uint8_t)(w->steuer_n + k);
        } else if (w->text_n + k <= NWW_TEXT_MAX && !w->zu_lang) {
            memcpy(w->text + w->text_n, d + i, k);
            w->text_n = (uint16_t)(w->text_n + k);
        } else {
            w->zu_lang = true;
        }
        i += k;
        w->rest -= k;
        if (!w->rest) rahmen_fertig(w, ms);
    }
    return w->schluss ? scheitern(w, "getrennt") : true;
}

// ------------------------------------------------------------------ Befehle
// „an“ nur, wenn der Hebel hochgeht und der Bezug nach Gewicht endet, „aus“ einmal nach dem Bezug (aus_nach_min) und einmal beim Wechsel
// in den Standby. Wer sie am Display oder in der App einschaltet, startet dieselbe Frist
void nww_maschine(nww_t *w, int64_t ms, const nwk_maschine_t *m)
{
    w->m_weg = !m->bekannt;
    if (w->m_weg) return;
    const bool erste = !w->m_da, oben = m->hebel && !m->standby, war_oben = w->m.hebel && !w->m.standby;
    if (m->standby) {
        w->an_offen = w->hebel_offen = w->tara_offen = false;
        if (!erste && !w->m.standby) {
            w->aus_offen = true;
            w->frist = false;
        }
    } else {
        w->aus_offen = false;
        if (oben && !war_oben && !erste) {
            // Der Hebel zählt nur im Augenblick: ohne Verbindung wird nichts nachgeholt
            w->hebel_mit = !m->ohne || w->frist;   // läuft die Frist noch, ist sie an
            w->an_offen = w->offen && !m->ohne;
            // Beim Einschalten nullt sie sich selbst
            w->tara_offen = w->an_offen && w->form == NWW_FORM_FUNK && w->wert_ok && ms - w->wert_ms <= TARA_WERT_MS && abs(w->wert_cg) > TARA_NULL_CG;
            w->tara_ab = ms;
            w->hebel_offen = true;
            w->frist = false;
        }
        if (m->bezug) w->frist = false;
        // Der Bezug kann vor dem Hebel enden (Stopp nach Gewicht), der Hebel ohne Bezug hochgehen (Maschine noch kalt)
        if ((!m->bezug && w->m.bezug) || (!oben && w->hebel_offen)) {
            w->frist = w->hebel_mit;
            w->hebel_offen = false;
            w->frist_ab = ms;
        }
    }
    // Läuft der Bezug schon, wird nicht mehr eingeschaltet: Der Nullwert wäre neu
    if (m->bezug && w->m_da && w->m.bezug) w->an_offen = false;
    w->m = *m;
    w->m_da = true;
}

static bool einschalten(nww_t *w)
{
    const bool hds = w->form == NWW_FORM_HDS, raus = befehl(w, hds ? "soft_sleep off" : "an");
    if (raus) w->schlaeft = false;
    return raus;
}

static bool ausschalten(nww_t *w)
{
    const bool hds = w->form == NWW_FORM_HDS, raus = befehl(w, hds ? "soft_sleep on" : "aus");
    if (raus && hds) w->schlaeft = true;
    return raus;
}

bool nww_takt(nww_t *w, int64_t ms)
{
    if (w->fehler) return false;
    const bool funk = w->form == NWW_FORM_FUNK;
    if (!w->offen && funk) return true;   // das erste Gewicht verbindet
    if (!w->offen) return ms - w->seit < HANDSCHLAG_MS ? true : scheitern(w, "antwortet_nicht");
    const int still = w->m_da && w->m.bezug ? STILL_BEZUG_MS : STILL_WEG_MS, fragen = still < STILL_WEG_MS ? still / 2 : STILL_FRAGEN_MS;
    if (ms - w->gehoert >= still) return scheitern(w, "antwortet_nicht");
    if (ms - w->gewicht_ms >= STUMM_MS && w->form == NWW_FORM_UNBEKANNT) return scheitern(w, "keine_waage");
    if (!funk && ms - w->gehoert >= fragen && ms - w->gefragt >= fragen && rahmen(w, 9, "", 0)) w->gefragt = ms;
    if (w->form == NWW_FORM_UNBEKANNT) return true;   // erst wissen, welche Sprache sie spricht
    const bool hds = w->form == NWW_FORM_HDS;
    if (hds && !w->rate_gefragt) w->rate_gefragt = befehl(w, "rate 10k");
    if (!hds && !funk && !w->info_gefragt) w->info_gefragt = befehl(w, "info");
    if (w->an_offen && einschalten(w)) w->an_offen = false;
    if (w->aus_offen && ausschalten(w)) w->aus_offen = false;
    if (w->tara_offen && ms - w->tara_ab > TARA_HEBEL_MS) w->tara_offen = false;
    if (w->tara_offen && !w->an_offen && befehl(w, "tare")) {
        w->tara_offen = false;
        w->funk_bis = w->tara_ab + TARA_HEBEL_MS;
    }
    if (w->wunsch != NWW_W_KEINER && (w->wunsch == NWW_W_TARA ? befehl(w, "tare") : w->wunsch == NWW_W_AN ? einschalten(w) : ausschalten(w))) {
        if (w->wunsch == NWW_W_AUS) w->frist = false;   // schon geschehen
        else w->frist_ab = ms;        // sie wird gerade gebraucht: Die Frist beginnt neu
        if (w->wunsch == NWW_W_AN) w->frist = w->hebel_mit = true;
        w->wunsch = NWW_W_KEINER;
    }
    if (w->frist && !w->m.aus_nach_min) w->frist = false;
    // Ohne Hauptplatine ist nicht bekannt, ob ein Bezug läuft
    if (w->frist && !w->m_weg && !w->m.misst && ms - w->frist_ab >= w->m.aus_nach_min * INT64_C(60000) && ausschalten(w)) w->frist = false;
    return true;
}

// Unter der Tasse geht das Tempo vor: im Bezug und beim Nachtropfen nie. Ausgeschaltet meldet sie nur ein altes Akkuzeichen
#define AKKU_WERT_MS 2000
bool nww_akku_ruhe(const nww_t *w, int64_t ms) { return w->wiegt && ms - w->wiegt_ms >= NWW_AKKU_RUHE_MS; }

bool nww_akku_frei(const nww_t *w, int64_t ms, const nwk_maschine_t *m)
{
    return w->offen && w->form == NWW_FORM_1 && nww_akku_ruhe(w, ms) && ms - w->gewicht_ms <= AKKU_WERT_MS && m->bekannt && !m->hebel && !m->bezug && !m->misst;
}

int nww_pause(const nwk_maschine_t *m, int fehlschlaege)
{
    const int hoechstens = m->bezug ? 2000 : m->standby ? 30000 : 10000;
    const int p = 1000 << (fehlschlaege < 0 ? 0 : fehlschlaege > 5 ? 5 : fehlschlaege);
    return p < hoechstens ? p : hoechstens;
}

void nww_name(char *z, size_t max, const char *name)
{
    size_t n = 0;
    for (const unsigned char *c = (const unsigned char *)name; c && *c;) {
        size_t l = *c < 0x80 ? 1 : *c >= 0xc2 && *c < 0xe0 ? 2 : *c >= 0xe0 && *c < 0xf0 ? 3 : *c >= 0xf0 && *c < 0xf5 ? 4 : 0;
        for (size_t i = 1; i < l; i++)
            if ((c[i] & 0xc0) != 0x80) l = 0;
        if (l == 3 && ((*c == 0xe0 && c[1] < 0xa0) || (*c == 0xed && c[1] > 0x9f))) l = 0;   // überlang, halbes Zeichenpaar
        if (l == 4 && ((*c == 0xf0 && c[1] < 0x90) || (*c == 0xf4 && c[1] > 0x8f))) l = 0;
        const bool gut = l && *c >= 0x20 && *c != 0x7f;
        if (n + (gut ? l : 1) >= max) break;
        if (gut) memcpy(z + n, c, l);
        else z[n] = '?';
        n += gut ? l : 1;
        c += l ? l : 1;
    }
    z[n] = 0;
}

void nww_geraetename(char z[NWW_GERAETENAME], const char *name)
{
    while (name && *name == ' ') name++;
    nww_name(z, NWW_GERAETENAME, name);
    for (size_t n = strlen(z); n && z[n - 1] == ' ';) z[--n] = 0;
}

// Wie nameLaden() in der Software der Waage: Kleinbuchstaben und Ziffern, Umlaute ausgeschrieben, alles andere ein „-“
void nww_netzname(char z[NWW_NETZNAME], const char *geraet)
{
    static const char *const U[][2] = {{"ä", "ae"}, {"ö", "oe"}, {"ü", "ue"}, {"Ä", "ae"}, {"Ö", "oe"}, {"Ü", "ue"}, {"ß", "ss"}};
    size_t n = 0;
    for (const char *c = geraet; *c && n + 3 < NWW_NETZNAME;) {
        size_t u = 0;
        while (u < sizeof U / sizeof *U && strncmp(c, U[u][0], 2)) u++;
        if (u < sizeof U / sizeof *U) {
            z[n++] = U[u][1][0];
            z[n++] = U[u][1][1];
            c += 2;
            continue;
        }
        const char k = *c >= 'A' && *c <= 'Z' ? (char)(*c + 32) : *c;
        c++;
        if ((k >= 'a' && k <= 'z') || (k >= '0' && k <= '9')) z[n++] = k;
        else if (n && z[n - 1] != '-') z[n++] = '-';
    }
    while (n && z[n - 1] == '-') n--;
    z[n] = 0;
    if (!n) strcpy(z, "waage");
}
