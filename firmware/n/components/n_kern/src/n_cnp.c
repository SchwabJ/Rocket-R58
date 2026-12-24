// Zustand, Freigabe und REST für das erste Aufspielen über CNP, siehe n_cnp.h
#include "n_cnp.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"

static n_cnp_t *s_c;   // es gibt nur einen Anschluss

static void kopie(char *z, size_t n, const char *q) { snprintf(z, n, "%s", q ? q : ""); }

static uint32_t zahl(const uint8_t *d, int n)   // höchstwertiges Byte zuerst
{
    uint32_t w = 0;
    while (n--) w = w << 8 | *d++;
    return w;
}

static bool chip_lesen(const char *s, char ziel[NC_CHIP])   // 16 Hexziffern, danach groß geschrieben
{
    if (!s || strlen(s) != NC_CHIP - 1u || strspn(s, "0123456789abcdefABCDEF") != NC_CHIP - 1u) return false;
    for (int i = 0; i < NC_CHIP; i++) ziel[i] = (char)(s[i] >= 'a' ? s[i] - 32 : s[i]);
    return true;
}

// Kopf: 0 „R58C“, 4 Aufbau 1, 6 CRC-16, 8 Version[12], 20 CRC-32 als Text[9], 29 Endung der Chipnummer[5], Rest 0
bool nc_abbild_lesen(const uint8_t *d, size_t n, nc_abbild_t *a)
{
    memset(a, 0, sizeof *a);
    if (!d || n != NC_DATEI || memcmp(d, "R58C", 4) != 0 || zahl(d + 4, 2) != 1) return false;
    if (d[19] || d[28] || d[33]) return false;
    uint16_t c = 0xFFFF;
    for (size_t i = NC_KOPF; i < n; i++) {
        c ^= (uint16_t)(d[i] << 8);
        for (int k = 0; k < 8; k++) c = (uint16_t)(c & 0x8000 ? c << 1 ^ 0x1021 : c << 1);
    }
    if (c != zahl(d + 6, 2)) return false;
    a->summe = c;
    memcpy(a->version, d + 8, sizeof a->version);
    memcpy(a->crc, d + 20, sizeof a->crc);
    memcpy(a->trimm_chip, d + 29, sizeof a->trimm_chip);
    a->bild = d + NC_KOPF;
    return true;
}

// ------------------------------------------------------------------ Zustand
void n_cnp_neu(n_cnp_t *c, const nc_plattform_t *pf, const nc_abbild_t *abbild, const char *angefangen, const char *probe)
{
    memset(c, 0, sizeof *c);
    c->pf = *pf;
    if (abbild) c->abbild = *abbild;
    if (!chip_lesen(angefangen, c->angefangen)) c->angefangen[0] = 0;
    if (!chip_lesen(probe, c->probe)) c->probe[0] = 0;
}

void n_cnp_anbinden(n_kern_t *k, n_cnp_t *c)
{
    s_c = c;
    if (!c) return;
    c->k = k;
    if (k->fl) k->fl->cnp = (nfl_cnp_t){.ctx = c, .json = nc_json, .lauf_json = nc_lauf_json, .letztes_json = nc_letztes_json, .laeuft = nc_laeuft};
}

bool nc_aktiv(const n_cnp_t *c) { return c && c->zustand == NC_LAEUFT; }

void nc_schritt(n_cnp_t *c, nc_schritt_t s, unsigned prozent)
{
    c->prozent = (uint8_t)(prozent > 100 ? 100 : prozent);
    c->schritt = s;
}

static void ende(n_cnp_t *c, nc_zustand_t z, const char *text)
{
    const int64_t ms = c->pf.wanduhr_ms(c->pf.ctx);
    if (c->art == NC_AUFSPIELEN) {
        c->letztes_da = true;
        c->letztes_ok = z == NC_FERTIG;
        c->letztes_ms = ms;
        kopie(c->letztes_text, sizeof c->letztes_text, text);
    }
    c->zeit_s = ms / 1000 > c->zeit_s ? ms / 1000 : c->zeit_s + 1;   // jedes Ende hat eine andere Zahl, daran erkennt es die Seite
    kopie(c->text, sizeof c->text, text);
    c->schritt = z == NC_FERTIG ? NC_S_FERTIG : NC_S_FEHLER;
    if (z == NC_FERTIG) c->prozent = 100;
    c->da = false;
    c->zustand = z;
}

void nc_fertig(n_cnp_t *c, const nc_ansicht_t *a, const char *text)
{
    ende(c, NC_FERTIG, text);
    if (a) {
        c->ansicht = *a;
        c->da = true;
    }
}

void nc_gescheitert(n_cnp_t *c, const char *text) { ende(c, NC_FEHLER, text); }
void nc_bruecke(n_cnp_t *c, const char *text) { ende(c, NC_BRUECKE, text); }

void nc_start(n_cnp_t *c, bool haelt)
{
    c->art = NC_NICHTS;
    if (haelt) nc_bruecke(c, c->angefangen[0] ? "Das letzte Aufspielen wurde unterbrochen. Alles stecken lassen, Chip ansehen und noch einmal aufspielen." : "");
    else nc_gescheitert(c, "Die Drahtbrücke fehlt. USB abziehen, 10 s warten, Brücke stecken, USB wieder einstecken.");
}

// ------------------------------------------------------------------ Freigabe
static const char *grund(const n_cnp_t *c)
{
    void *x = c->pf.ctx;
    if (c->pf.versorgt(x)) return "Maschine liefert Strom. Aufspielen nur am Tisch mit gezogenem Netzstecker.";
    if (nc_aktiv(c)) return "Es läuft schon etwas über CNP.";
    if (n_flash_belegt(c->k->fl)) return "Gerade läuft das Update über CN4.";
    return NULL;
}

static const char *probe_wort(const n_cnp_t *c)
{
    if (!c->da || !c->probe[0]) return "offen";
    return strcmp(c->probe, c->ansicht.chip) == 0 ? "gut" : "anderer_chip";
}

const char *nc_darf(const n_cnp_t *c, const char *gelesen)
{
    char auftrag[NC_CHIP];
    for (int i = 0; i < 8; i++) snprintf(auftrag + 2 * i, 3, "%02X", c->auftrag[i]);
    if (c->pf.versorgt(c->pf.ctx)) return "Die Maschine liefert Strom.";
    if (!gelesen || strlen(gelesen) != NC_CHIP - 1u || strcmp(gelesen, auftrag) != 0) return "Am Kabel hängt ein anderer Chip als beim Ansehen.";
    if (strcmp(gelesen, c->probe) != 0) return "Für diesen Chip gibt es kein gutes Ergebnis der Schutzprobe.";
    return NULL;
}

// ------------------------------------------------------------------ REST
static int fehler(n_json_t *aus, int status, const char *text, const char *code)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status;
}

static int starten(n_cnp_t *c, nc_art_t art, n_json_t *aus)
{
    c->art = art;
    c->zustand = NC_LAEUFT;
    c->beginn_ms = c->pf.wanduhr_ms(c->pf.ctx);
    c->text[0] = 0;
    nc_schritt(c, NC_S_VORBEREITEN, 0);
    c->pf.anstossen(c->pf.ctx);
    nj_obj(aus);
    nj_kb(aus, "gestartet", true);
    nj_obj_ende(aus);
    return 200;   // nicht 202: Das hieße für web.c „auf den Regelrechner warten“
}

static void zustand_json(const n_cnp_t *c, n_json_t *aus)
{
    static const char *const z[] = {"leer", "laeuft", "bruecke_ziehen", "fertig", "fehler"};
    static const char *const sw[] = {NULL, "rocket", "eigene", "leer", "unlesbar", "fremd"};
    const nc_ansicht_t *a = c->da ? &c->ansicht : NULL;
    char t[8];
    nj_obj(aus);
    nj_ks(aus, "zustand", z[c->zustand]);
    nj_ks(aus, "chip", a ? a->chip : NULL);
    snprintf(t, sizeof t, "0x%04X", a ? a->sdid : 0u);
    nj_ks(aus, "sdid", a ? t : NULL);
    if (a) nj_kb(aus, "gesperrt", a->gesperrt);
    else nj_kn(aus, "gesperrt");
    nj_ks(aus, "software", a ? sw[a->software] : NULL);
    nj_ks(aus, "schutzprobe", probe_wort(c));
    nj_key(aus, "schutz");
    if (a) {
        const struct { const char *n; uint8_t w; } r[] = {{"fsec", a->fsec}, {"fprot", a->fprot}, {"eeprot", a->eeprot}};
        nj_obj(aus);
        for (int i = 0; i < 3; i++) {
            snprintf(t, sizeof t, "%02X", r[i].w);
            nj_ks(aus, r[i].n, t);
        }
        nj_obj_ende(aus);
    } else nj_null(aus);
    nj_ks(aus, "text", c->text);
    if (c->zeit_s) nj_ki(aus, "zeit", c->zeit_s);
    else nj_kn(aus, "zeit");
    nj_obj_ende(aus);
}

static int aufspielen(n_cnp_t *c, const cJSON *b, n_json_t *aus)
{
    char chip[NC_CHIP];
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(b, "chip"), *w = cJSON_GetObjectItemCaseSensitive(b, "bestaetigung");
    if (!cJSON_IsString(j) || !chip_lesen(j->valuestring, chip)) return fehler(aus, 400, "Chipnummer fehlt", "wert");
    if (!cJSON_IsString(w) || strcmp(w->valuestring, NC_BESTAETIGUNG) != 0) return fehler(aus, 400, "Bestätigung falsch", "bestaetigung");
    const nc_ansicht_t *a = &c->ansicht;
    if (!c->abbild.bild) return fehler(aus, 409, "Diese Firmware enthält keine Software für die Hauptplatine", "kein_abbild");
    if (c->zustand != NC_FERTIG || !c->da) return fehler(aus, 409, "Erst den Chip ansehen", "nicht_angesehen");
    if (strcmp(chip, a->chip) != 0) return fehler(aus, 409, "Angeschlossen ist ein anderer Chip", "anderer_chip");
    if (a->software == NC_SW_FREMD) return fehler(aus, 409, "Darauf ist fremde, lesbare Software. Erst auslesen und sichern", "fremd");
    if (a->software == NC_SW_UNBEKANNT) return fehler(aus, 409, "Erst den Chip ansehen", "nicht_angesehen");
    if (strlen(c->abbild.trimm_chip) != 4 || strcmp(c->abbild.trimm_chip, chip + 12) != 0)
        return fehler(aus, 409, "Der Taktabgleich in dieser Firmware gilt für einen anderen Chip", "taktabgleich");
    if (strcmp(c->probe, chip) != 0)
        return fehler(aus, 409, c->probe[0] ? "Die Schutzprobe gilt für einen anderen Chip" : "Die Schutzprobe für diesen Chip fehlt", "schutzprobe");
    memcpy(c->auftrag, a->uuid, sizeof c->auftrag);
    c->da = false;
    return starten(c, NC_AUFSPIELEN, aus);
}

// Vom Rechner, der die Schutzprobe gemacht hat. Abgelegt wird nur ein GUT, ein anderes Ergebnis nimmt ein früheres GUT zurück
static int schutzprobe(n_cnp_t *c, const cJSON *b, n_json_t *aus)
{
    char chip[NC_CHIP];
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(b, "chip"), *e = cJSON_GetObjectItemCaseSensitive(b, "ergebnis"),
                *z = cJSON_GetObjectItemCaseSensitive(b, "zeit");
    if (!cJSON_IsString(j) || !chip_lesen(j->valuestring, chip)) return fehler(aus, 400, "Chipnummer fehlt", "wert");
    if (!cJSON_IsString(e)) return fehler(aus, 400, "Ergebnis fehlt", "wert");
    if (!cJSON_IsNumber(z) || !(z->valuedouble > 0 && z->valuedouble < 4e10)) return fehler(aus, 400, "Zeit fehlt", "wert");
    if (nc_aktiv(c)) return fehler(aus, 409, "Es läuft schon etwas über CNP.", "belegt");
    const bool gut = strcmp(e->valuestring, "GUT") == 0;
    if (gut || strcmp(chip, c->probe) == 0) {
        c->probe[0] = 0;   // erst wieder gültig, wenn es wirklich abgelegt ist
        if (!c->pf.probe_merken(c->pf.ctx, gut ? chip : NULL, (int64_t)z->valuedouble)) return fehler(aus, 500, "Ließ sich nicht speichern", "speicher");
        if (gut) kopie(c->probe, sizeof c->probe, chip);
    }
    if (!gut) return fehler(aus, 409, "Nur ein gutes Ergebnis gibt das Löschen frei", "schutzprobe");
    nj_obj(aus);
    nj_kb(aus, "ok", true);
    nj_ks(aus, "schutzprobe", probe_wort(c));
    nj_obj_ende(aus);
    return 200;
}

int nc_api(n_kern_t *k, const char *pfad, bool get, bool post, const char *quelle, const cJSON *b, n_json_t *aus)
{
    static const char wurzel[] = "platine/cnp";
    n_cnp_t *c = s_c;
    if (strncmp(pfad, wurzel, sizeof wurzel - 1) != 0) return -1;
    const char *p = pfad + sizeof wurzel - 1;
    if (*p && *p != '/') return -1;
    if (!c) return fehler(aus, 404, "Dieses Gerät hat keinen Anschluss für CNP", "kein_cnp");
    if (!*p) {
        if (!get) return fehler(aus, 405, "nur GET", "methode");
        zustand_json(c, aus);
        return 200;
    }
    const bool an = strcmp(p, "/ansehen") == 0, auf = strcmp(p, "/aufspielen") == 0, sp = strcmp(p, "/schutzprobe") == 0;
    if (!an && !auf && !sp) return fehler(aus, 404, "unbekannter Pfad", "pfad");
    if (!post) return fehler(aus, 405, "nur POST", "methode");
    if (k->sperre && strcmp(quelle, "lokal") != 0) return fehler(aus, 423, "gesperrt", "gesperrt");
    if (sp) return schutzprobe(c, b, aus);
    const char *g = grund(c);
    if (g) return fehler(aus, 409, g, "nicht_moeglich");
    return an ? starten(c, NC_ANSEHEN, aus) : aufspielen(c, b, aus);
}

// ------------------------------------------------------------------ Für GET platine/software
void nc_json(void *ctx, n_json_t *aus)
{
    const n_cnp_t *c = ctx;
    const char *g = c ? grund(c) : NULL;
    nj_obj(aus);
    nj_kb(aus, "eingebaut", c != NULL);
    nj_kb(aus, "moeglich", c && !g);
    nj_ks(aus, "grund", g);
    nj_obj_ende(aus);
}

bool nc_lauf_json(void *ctx, n_json_t *aus)
{
    static const char *const s[] = {"vorbereiten", "einstieg", "loeschen", "schreiben", "pruefen", "starten", "fertig", "fehler"};
    const n_cnp_t *c = ctx;
    if (!c || c->art == NC_NICHTS) return false;
    const bool f = c->zustand == NC_FEHLER || c->zustand == NC_BRUECKE;
    const int64_t bis = nc_aktiv(c) ? c->pf.wanduhr_ms(c->pf.ctx) : c->zeit_s * 1000;
    nj_obj(aus);
    nj_ks(aus, "art", c->art == NC_ANSEHEN ? "cnp_ansehen" : "cnp_aufspielen");
    nj_ks(aus, "schritt", s[c->schritt]);
    nj_ki(aus, "prozent", c->prozent);
    nj_ks(aus, "text", c->text);
    nj_ks(aus, "fehler", f ? c->text : NULL);
    nj_ki(aus, "seit_s", bis > c->beginn_ms ? (bis - c->beginn_ms) / 1000 : 0);
    nj_obj_ende(aus);
    return true;
}

bool nc_letztes_json(void *ctx, n_json_t *aus, int64_t seit_ms)
{
    const n_cnp_t *c = ctx;
    if (!c || !c->letztes_da || c->letztes_ms <= seit_ms) return false;
    nj_obj(aus);
    nj_ks(aus, "art", "cnp_aufspielen");
    nj_kb(aus, "ok", c->letztes_ok);
    nj_ki(aus, "zeit", c->letztes_ms / 1000);
    nj_ks(aus, "text", c->letztes_text);
    nj_obj_ende(aus);
    return true;
}

bool nc_laeuft(void *ctx) { return nc_aktiv(ctx); }
