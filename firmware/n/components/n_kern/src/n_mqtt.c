// MQTT: Themen, Nachrichten und Automat (n_mqtt.h). Kennt weder n_kern noch Netz.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "n_muehle.h"   // nur nmu_adresse: „IPv4-Adresse im eigenen Netz“ gilt für Steckdose und Broker gleich
#include "n_mqtt.h"

// ------------------------------------------------------------------ Eingaben
static bool ist_ipv4(const char *s)
{
    unsigned a, b, c, d;
    char rest;
    return sscanf(s, "%3u.%3u.%3u.%3u%c", &a, &b, &c, &d, &rest) == 4 && a < 256 && b < 256 && c < 256 && d < 256;
}

nmq_server_t nmq_server_art(const char *s)
{
    // Namensendungen aus dem Heimnetz, dieselben wie in n_web_schreiben_erlaubt
    static const char *const HEIM[] = {".local", ".fritz.box", ".lan", ".home", ".home.arpa", ".internal", ".localdomain", ".speedport.ip"};
    const size_t n = strlen(s);
    if (!n || n >= NMQ_SERVER_MAX || s[0] == '.' || s[0] == '-' || s[n - 1] == '.' || s[n - 1] == '-' || strstr(s, ".."))
        return NMQ_S_UNGUELTIG;
    bool zahlen = true, punkt = false;
    for (size_t i = 0; i < n; i++) {
        const char c = s[i];
        if (c == '.') punkt = true;
        else if (c >= '0' && c <= '9') continue;
        else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-') zahlen = false;
        else return NMQ_S_UNGUELTIG;
    }
    if (zahlen) return ist_ipv4(s) ? NMQ_S_IP : NMQ_S_UNGUELTIG;
    if (!punkt) return NMQ_S_HEIMNAME;
    for (size_t i = 0; i < sizeof HEIM / sizeof *HEIM; i++) {
        const size_t e = strlen(HEIM[i]);
        if (n > e && strcasecmp(s + n - e, HEIM[i]) == 0) return NMQ_S_HEIMNAME;
    }
    return NMQ_S_FREMDNAME;
}

bool nmq_klartext_erlaubt(const char *server, const uint8_t eigene[4], const uint8_t maske[4])
{
    uint8_t ziel[4];
    switch (nmq_server_art(server)) {
    case NMQ_S_IP: return nmu_adresse(server, eigene, maske, ziel);
    case NMQ_S_HEIMNAME: return true;
    default: return false;
    }
}

bool nmq_thema_gueltig(const char *t)
{
    const size_t n = strlen(t);
    if (!n || n >= NMQ_THEMA_MAX || t[0] == '/' || t[0] == '$' || t[n - 1] == '/' || strstr(t, "//")) return false;
    for (size_t i = 0; i < n; i++)
        if (t[i] <= ' ' || t[i] > '~' || t[i] == '+' || t[i] == '#') return false;
    return true;
}

void nmq_vorgaben(nmq_konfig_t *k, const char *kennung)
{
    memset(k, 0, sizeof *k);
    snprintf(k->basis, sizeof k->basis, "rocket_%s", kennung);
    snprintf(k->praefix, sizeof k->praefix, "homeassistant");
    snprintf(k->name, sizeof k->name, "Rocket R58");
    k->discovery = true;
}

static bool ohne_steuerzeichen(const char *t)
{
    for (; *t; t++)
        if ((unsigned char)*t < ' ' || *t == 0x7f) return false;
    return true;
}

const char *nmq_pruefen(const nmq_konfig_t *k)
{
    if (k->server[0] && nmq_server_art(k->server) == NMQ_S_UNGUELTIG) return "server";
    if (!ohne_steuerzeichen(k->benutzer)) return "benutzer";
    if (!ohne_steuerzeichen(k->passwort) || (k->passwort[0] && !k->benutzer[0])) return "passwort";   // MQTT 3.1.1
    if (!nmq_thema_gueltig(k->praefix)) return "praefix";
    // Gleich dem Präfix wäre <basis>/status die Geburtsmeldung: Das eigene „online“ löste alles neu aus, endlos
    if (!nmq_thema_gueltig(k->basis) || !strcmp(k->basis, k->praefix)) return "basis";
    if (!k->name[0] || !ohne_steuerzeichen(k->name)) return "name";
    return NULL;
}

uint16_t nmq_port(const nmq_konfig_t *k) { return k->port ? k->port : k->tls ? NMQ_PORT_TLS : NMQ_PORT; }

// ------------------------------------------------------------------ Teile
typedef struct {
    const char *objekt, *komponente, *name, *klasse, *einheit;
} teil_t;
static const teil_t TEILE[NMQ_E_ANZAHL] = {
    [NMQ_E_MASCHINE] = {"maschine", "switch", "Maschine", NULL, NULL},
    [NMQ_E_KAFFEE_SOLL] = {"kaffee_soll", "number", "Kaffee Soll", "temperature", "°C"},
    [NMQ_E_DAMPF_SOLL] = {"dampf_soll", "number", "Dampf Soll", "temperature", "°C"},
    [NMQ_E_DAMPFKESSEL] = {"dampfkessel", "switch", "Dampfkessel", NULL, NULL},
    [NMQ_E_MUEHLE] = {"muehle", "switch", "Mühle", NULL, NULL},
    [NMQ_E_KAFFEE_IST] = {"kaffee_ist", "sensor", "Kaffeekessel", "temperature", "°C"},
    [NMQ_E_DAMPF_IST] = {"dampf_ist", "sensor", "Dampfkesseltemperatur", "temperature", "°C"},
    [NMQ_E_ZUSTAND] = {"zustand", "sensor", "Zustand", NULL, NULL},
    [NMQ_E_BEREIT] = {"bereit", "binary_sensor", "Bereit", NULL, NULL},
    [NMQ_E_FEHLER] = {"fehler", "sensor", "Fehler", NULL, NULL},
    [NMQ_E_FEHLER_AKTIV] = {"fehler_aktiv", "binary_sensor", "Störung", "problem", NULL},
    [NMQ_E_SHOT] = {"letzter_shot_s", "sensor", "Letzter Shot", "duration", "s"},
    [NMQ_E_LEISTUNG] = {"leistung", "sensor", "Leistung", "power", "W"},
    [NMQ_E_ENERGIE] = {"energie", "sensor", "Energie", "energy", "kWh"},
};

void nmq_stand_leer(nmq_stand_t *s)
{
    memset(s, 0, sizeof *s);
    s->maschine = s->bereit = s->dampfkessel = s->fehler_aktiv = NMQ_UNBEKANNT;
    s->muehle = NMQ_FEHLT;
    s->kaffee_soll = s->dampf_soll = s->kaffee_ist = s->dampf_ist = s->shot_s = s->leistung_w = s->energie_kwh = NAN;
}

static bool ist_zahl_soll(nmq_e_t e) { return e == NMQ_E_KAFFEE_SOLL || e == NMQ_E_DAMPF_SOLL; }
static bool ist_temperatur_ist(nmq_e_t e) { return e == NMQ_E_KAFFEE_IST || e == NMQ_E_DAMPF_IST; }

bool nmq_gibt(nmq_e_t e, const nmq_stand_t *s)
{
    if (e == NMQ_E_MUEHLE) return s->muehle != NMQ_FEHLT;
    return !(s->fahrenheit && ist_zahl_soll(e));
}

bool nmq_hat_befehl(nmq_e_t e) { return e <= NMQ_E_MUEHLE; }
const char *nmq_objekt(nmq_e_t e) { return TEILE[e].objekt; }

static const char *bool_text(int8_t w) { return w == 1 ? "true" : w == 0 ? "false" : "None"; }

static void zahl_text(double z, int stellen, char *aus, size_t max)
{
    if (isnan(z)) snprintf(aus, max, "None");
    else snprintf(aus, max, "%.*f", stellen, z);
}

void nmq_wert_text(nmq_e_t e, const nmq_stand_t *s, char *aus, size_t max)
{
    const char *t = NULL;
    switch (e) {
    case NMQ_E_MASCHINE: t = bool_text(s->maschine); break;
    case NMQ_E_BEREIT: t = bool_text(s->bereit); break;
    case NMQ_E_DAMPFKESSEL: t = bool_text(s->dampfkessel); break;
    case NMQ_E_MUEHLE: t = bool_text(s->muehle); break;
    case NMQ_E_FEHLER_AKTIV: t = bool_text(s->fehler_aktiv); break;
    case NMQ_E_ZUSTAND: t = s->zustand[0] ? s->zustand : "None"; break;
    case NMQ_E_FEHLER: t = s->fehler[0] ? s->fehler : "None"; break;
    case NMQ_E_KAFFEE_SOLL: zahl_text(s->kaffee_soll, 0, aus, max); return;
    case NMQ_E_DAMPF_SOLL: zahl_text(s->dampf_soll, 0, aus, max); return;
    case NMQ_E_KAFFEE_IST: zahl_text(s->kaffee_ist, 1, aus, max); return;
    case NMQ_E_DAMPF_IST: zahl_text(s->dampf_ist, 1, aus, max); return;
    case NMQ_E_SHOT: zahl_text(s->shot_s, 1, aus, max); return;
    case NMQ_E_LEISTUNG: zahl_text(s->leistung_w, 0, aus, max); return;
    case NMQ_E_ENERGIE: zahl_text(s->energie_kwh, 3, aus, max); return;
    default: t = "None";
    }
    snprintf(aus, max, "%s", t);
}

void nmq_thema_stand(const nmq_konfig_t *k, nmq_e_t e, char *aus, size_t max)
{
    snprintf(aus, max, "%s/%s", k->basis, TEILE[e].objekt);
}
void nmq_thema_befehl(const nmq_konfig_t *k, nmq_e_t e, char *aus, size_t max)
{
    snprintf(aus, max, "%s/%s/set", k->basis, TEILE[e].objekt);
}
void nmq_thema_status(const nmq_konfig_t *k, char *aus, size_t max) { snprintf(aus, max, "%s/status", k->basis); }
void nmq_thema_discovery(const nmq_konfig_t *k, const char *kennung, nmq_e_t e, char *aus, size_t max)
{
    snprintf(aus, max, "%s/%s/r58_%s_%s/config", k->praefix, TEILE[e].komponente, kennung, TEILE[e].objekt);
}

// ------------------------------------------------------------------ Discovery
typedef struct {
    char *p;
    size_t max, n;
    bool voll;
} schreib_t;

static void schreib(schreib_t *s, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void schreib(schreib_t *s, const char *f, ...)
{
    if (s->voll) return;
    va_list a;
    va_start(a, f);
    const int r = vsnprintf(s->p + s->n, s->max - s->n, f, a);
    va_end(a);
    if (r < 0 || (size_t)r >= s->max - s->n) s->voll = true;
    else s->n += (size_t)r;
}

// "name":"wert", Anführungszeichen und Rückstrich geschützt, Steuerzeichen weg
static void feld(schreib_t *s, const char *vor, const char *name, const char *wert)
{
    schreib(s, "%s\"%s\":\"", vor, name);
    for (; *wert && !s->voll; wert++) {   // Zeichen direkt anhängen: läuft bei jedem Durchgang der Aufgabe
        if ((unsigned char)*wert < ' ') continue;
        const bool schuetzen = *wert == '"' || *wert == '\\';
        if (s->n + 2 + schuetzen > s->max) {
            s->voll = true;
            return;
        }
        if (schuetzen) s->p[s->n++] = '\\';
        s->p[s->n++] = *wert;
        s->p[s->n] = 0;
    }
    schreib(s, "\"");
}

size_t nmq_discovery(const nmq_konfig_t *k, const char *kennung, const char *sw, nmq_e_t e, const nmq_stand_t *st, char *aus,
                     size_t max)
{
    if (!max) return 0;
    const teil_t *t = &TEILE[e];
    schreib_t s = {aus, max, 0, false};
    char thema[NMQ_THEMA_MAX + 16], id[48];
    feld(&s, "{", "name", t->name);
    snprintf(id, sizeof id, "r58_%s_%s", kennung, t->objekt);
    feld(&s, ",", "unique_id", id);
    nmq_thema_stand(k, e, thema, sizeof thema);
    feld(&s, ",", "state_topic", thema);
    if (nmq_hat_befehl(e)) {
        nmq_thema_befehl(k, e, thema, sizeof thema);
        feld(&s, ",", "command_topic", thema);
    }
    nmq_thema_status(k, thema, sizeof thema);
    feld(&s, ",", "availability_topic", thema);
    if (!strcmp(t->komponente, "switch") || !strcmp(t->komponente, "binary_sensor"))
        schreib(&s, ",\"payload_on\":\"true\",\"payload_off\":\"false\"");
    if (t->klasse) feld(&s, ",", "device_class", t->klasse);
    if (t->einheit) feld(&s, ",", "unit_of_measurement", st->fahrenheit && ist_temperatur_ist(e) ? "°F" : t->einheit);
    if (ist_temperatur_ist(e) || e == NMQ_E_LEISTUNG) feld(&s, ",", "state_class", "measurement");
    if (e == NMQ_E_ENERGIE) feld(&s, ",", "state_class", "total_increasing");
    if (ist_zahl_soll(e))
        schreib(&s, ",\"min\":%d,\"max\":%d,\"step\":1", e == NMQ_E_KAFFEE_SOLL ? st->kaffee_lo : st->dampf_lo,
                e == NMQ_E_KAFFEE_SOLL ? st->kaffee_hi : st->dampf_hi);
    snprintf(id, sizeof id, "r58_%s", kennung);
    feld(&s, ",\"device\":{", "identifiers", id);
    feld(&s, ",", "name", k->name);
    feld(&s, ",", "manufacturer", "Eigenbau");
    feld(&s, ",", "model", "Rocket R58");
    feld(&s, ",", "sw_version", sw);
    feld(&s, "},\"origin\":{", "name", "rocket-r58");
    feld(&s, ",", "sw_version", sw);
    schreib(&s, "}}");
    return s.voll ? 0 : s.n;
}

// ------------------------------------------------------------------ Automat
enum { ART_DISCOVERY, ART_STAND, ART_ONLINE };

static uint32_t pruefsumme(const char *t)   // FNV-1a, nie 0 (0 = noch nicht gesendet)
{
    uint32_t h = 2166136261u;
    for (; *t; t++) h = (h ^ (uint8_t)*t) * 16777619u;
    return h ? h : 1;
}

static void alles_neu(nmq_t *m)
{
    m->stand++;
    m->online_gesendet = false;
    memset(m->disc, 0, sizeof m->disc);
    memset(m->wert, 0, sizeof m->wert);
}

void nmq_init(nmq_t *m) { memset(m, 0, sizeof *m); }

void nmq_getrennt(nmq_t *m)
{
    m->verbunden = false;
    m->stand++;
    memset(m->befehl, 0, sizeof m->befehl);
    memset(m->offen, 0, sizeof m->offen);
}

void nmq_verbunden(nmq_t *m)
{
    nmq_getrennt(m);
    alles_neu(m);
    m->verbunden = true;
}

static bool gleich(const char *daten, size_t n, const char *t) { return strlen(t) == n && memcmp(daten, t, n) == 0; }

// „93“ oder „93.0“: ein bis drei Ziffern, höchstens drei Nachkommastellen. Kein Vorzeichen, kein nan, inf, 0x, 1e2
static bool zahl_lesen(const char *d, size_t n, double *aus)
{
    char t[8];
    size_t i = 0, ganz, nach = 0;
    while (i < n && d[i] >= '0' && d[i] <= '9') i++;
    ganz = i;
    if (i < n && d[i] == '.') {
        for (i++; i < n && d[i] >= '0' && d[i] <= '9'; i++) nach++;
        if (!nach) return false;
    }
    if (!ganz || ganz > 3 || nach > 3 || i != n) return false;
    memcpy(t, d, n);
    t[n] = 0;
    *aus = strtod(t, NULL);
    return true;
}

bool nmq_empfang(nmq_t *m, const nmq_konfig_t *k, int64_t ms, const char *thema, size_t thema_n, const char *daten, size_t n,
                 bool retain, size_t versatz, size_t gesamt)
{
    if (versatz || gesamt != n) return false;   // Bruchstücke: Befehle sind kurz
    char t[NMQ_THEMA_MAX + 16];
    snprintf(t, sizeof t, "%s/status", k->praefix);
    if (gleich(thema, thema_n, t)) {            // Geburtsmeldung von Home Assistant, darf behalten sein
        if (!gleich(daten, n, "online")) return false;
        alles_neu(m);
        return true;
    }
    if (retain) return false;
    for (int e = 0; e < NMQ_E_ANZAHL; e++) {
        if (!nmq_hat_befehl((nmq_e_t)e)) continue;
        nmq_thema_befehl(k, (nmq_e_t)e, t, sizeof t);
        if (!gleich(thema, thema_n, t)) continue;
        double w;
        if (ist_zahl_soll((nmq_e_t)e)) {
            if (!zahl_lesen(daten, n, &w)) return false;
        } else if (gleich(daten, n, "true")) w = 1;
        else if (gleich(daten, n, "false")) w = 0;
        else return false;
        m->befehl[e].da = true;
        m->befehl[e].wert = w;
        m->befehl[e].ms = ms;
        return true;
    }
    return false;
}

bool nmq_befehl_holen(nmq_t *m, int64_t ms, nmq_e_t *e, double *wert)
{
    for (int i = 0; i < NMQ_E_ANZAHL; i++) {
        if (!m->befehl[i].da) continue;
        m->befehl[i].da = false;
        if (ms - m->befehl[i].ms > NMQ_BEFEHL_MS) continue;
        *e = (nmq_e_t)i;
        *wert = m->befehl[i].wert;
        return true;
    }
    return false;
}

void nmq_erneut(nmq_t *m, nmq_e_t e) { m->wert[e] = 0; }

static bool fertig(nmq_t *m, nmq_nachricht_t *a, int art, int e)
{
    a->retain = true;
    a->art = (uint8_t)art;
    a->e = (uint8_t)e;
    a->stand = m->stand;
    a->hash = pruefsumme(a->text);
    return true;
}

bool nmq_naechste(nmq_t *m, const nmq_konfig_t *k, const char *kennung, const char *sw, const nmq_stand_t *s, int64_t ms,
                  nmq_nachricht_t *a)
{
    if (!m->verbunden) return false;
    for (int e = 0; e < NMQ_E_ANZAHL; e++) {
        a->text[0] = 0;   // leer = in Home Assistant entfernen
        if (k->discovery && nmq_gibt((nmq_e_t)e, s))
            if (!nmq_discovery(k, kennung, sw, (nmq_e_t)e, s, a->text, sizeof a->text)) continue;
        if (pruefsumme(a->text) == m->disc[e]) continue;
        nmq_thema_discovery(k, kennung, (nmq_e_t)e, a->thema, sizeof a->thema);
        return fertig(m, a, ART_DISCOVERY, e);
    }
    for (int e = 0; e < NMQ_E_ANZAHL; e++) {
        if (nmq_gibt((nmq_e_t)e, s)) nmq_wert_text((nmq_e_t)e, s, a->text, sizeof a->text);
        else if (m->wert[e]) a->text[0] = 0;   // Teil verschwunden: behaltenen Stand löschen
        else continue;
        if (pruefsumme(a->text) == m->wert[e]) continue;
        if ((ist_temperatur_ist((nmq_e_t)e) || e == NMQ_E_LEISTUNG || e == NMQ_E_ENERGIE) && m->wert[e] && ms - m->wert_ms[e] < NMQ_IST_ABSTAND_MS) continue;
        nmq_thema_stand(k, (nmq_e_t)e, a->thema, sizeof a->thema);
        return fertig(m, a, ART_STAND, e);
    }
    if (m->online_gesendet) return false;
    snprintf(a->text, sizeof a->text, "online");
    nmq_thema_status(k, a->thema, sizeof a->thema);
    return fertig(m, a, ART_ONLINE, 0);
}

void nmq_gesendet(nmq_t *m, const nmq_nachricht_t *n, int64_t ms)
{
    if (n->stand != m->stand) return;   // inzwischen neu verbunden
    if (n->art == ART_DISCOVERY) m->disc[n->e] = n->hash;
    else if (n->art == ART_STAND) {
        m->wert[n->e] = n->hash;
        m->wert_ms[n->e] = ms;
    } else m->online_gesendet = true;
}

bool nmq_abmelden(const nmq_konfig_t *k, const char *kennung, int i, nmq_nachricht_t *a)
{
    if (i < 0 || i > 2 * NMQ_E_ANZAHL) return false;
    memset(a, 0, sizeof *a);
    a->retain = true;
    if (i < NMQ_E_ANZAHL) nmq_thema_discovery(k, kennung, (nmq_e_t)i, a->thema, sizeof a->thema);
    else if (i < 2 * NMQ_E_ANZAHL) nmq_thema_stand(k, (nmq_e_t)(i - NMQ_E_ANZAHL), a->thema, sizeof a->thema);
    else {
        nmq_thema_status(k, a->thema, sizeof a->thema);
        snprintf(a->text, sizeof a->text, "offline");
    }
    return true;
}

// ------------------------------------------------------------------ Steckdose der Mühle über MQTT
static bool dose_text(const char *t) { return t[0] && ohne_steuerzeichen(t); }

bool nmq_dose_gueltig(const nmq_dose_t *d)
{
    if (!nmq_thema_gueltig(d->thema_ein) || !nmq_thema_gueltig(d->thema_aus) || !dose_text(d->text_ein) || !dose_text(d->text_aus))
        return false;
    if (!d->thema_stand[0]) return true;
    return nmq_thema_gueltig(d->thema_stand) && dose_text(d->stand_ein) && dose_text(d->stand_aus) &&
           strcmp(d->stand_ein, d->stand_aus) != 0;
}

void nmq_dose_befehl(const nmq_dose_t *d, bool an, const char **thema, const char **text)
{
    *thema = an ? d->thema_ein : d->thema_aus;
    *text = an ? d->text_ein : d->text_aus;
}

int nmq_dose_stand(const nmq_dose_t *d, const char *thema, size_t thema_n, const char *daten, size_t n)
{
    if (!d->thema_stand[0] || !gleich(thema, thema_n, d->thema_stand)) return -1;
    return gleich(daten, n, d->stand_ein) ? 1 : gleich(daten, n, d->stand_aus) ? 0 : -1;
}

bool nmq_dose_im_kreis(const nmq_dose_t *d, const nmq_konfig_t *k)
{
    const char *const th[] = {d->thema_ein, d->thema_aus};
    const size_t b = strlen(k->basis);
    for (int i = 0; i < 2; i++) {
        const size_t n = strlen(th[i]);
        if (n > b + 4 && !strncmp(th[i], k->basis, b) && th[i][b] == '/' && !strcmp(th[i] + n - 4, "/set")) return true;
    }
    return false;
}
