// Die Steckdosen-Sprachen: Meross, Shelly und Tasmota. Beschreibung in n_muehle.h.
// Befehle und Antworten nur, wie die Hersteller sie beschreiben; die Quelle steht an jeder Sprache.
#include "n_muehle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_muehle_krypt.h"

static const char *const TYP[NMU_TYPEN] = {"meross", "shelly", "tasmota", "matter"};

const char *nmu_typ_text(nmu_typ_t t) { return (unsigned)t < NMU_TYPEN ? TYP[t] : TYP[0]; }

bool nmu_typ_aus_text(const char *t, nmu_typ_t *aus)
{
    for (int i = 0; t && i < NMU_TYPEN; i++)
        if (strcmp(t, TYP[i]) == 0) {
            *aus = (nmu_typ_t)i;
            return true;
        }
    return false;
}

bool nmu_dose_eingerichtet(const nmu_dose_t *d)
{
    if (d->typ == NMU_T_MATTER) return d->kennung[0] != 0;
    return d->ip[0] && (d->typ != NMU_T_MEROSS || d->schluessel[0]);
}

// ------------------------------------------------------------------ gemeinsam
typedef struct {
    nmu_hole_t hole;
    void *ctx;
    nmu_anfrage_t *q;
    char *puffer;
    size_t max, n;
} weg_t;

static void neu(nmu_anfrage_t *q) { memset(q, 0, sizeof *q); }

static int frage(weg_t *w)
{
    w->n = 0;
    const int status = w->hole(w->ctx, w->q, w->puffer, w->max - 1, &w->n);
    if (w->n > w->max - 1) w->n = w->max - 1;
    w->puffer[status < 0 ? 0 : w->n] = 0;
    return status;
}

// Was ein HTTP-Status bedeutet, NMU_E_OK = 2xx
static nmu_ergebnis_t urteil(int status)
{
    if (status < 0) return NMU_E_NETZ;
    if (status == 401 || status == 403) return NMU_E_SCHLUESSEL;
    return status >= 200 && status < 300 ? NMU_E_OK : NMU_E_UNVERSTAENDLICH;   // auch Weiterleitungen: ihnen folgt niemand
}

static const cJSON *feld(const cJSON *o, const char *name) { return cJSON_GetObjectItemCaseSensitive(o, name); }

static bool kennung_nehmen(char ziel[40], const char *s)
{
    if (!s || !s[0] || strlen(s) >= 40) return false;
    strcpy(ziel, s);
    return true;
}

static nmu_ergebnis_t fertig(nmu_antwort_t *aus, int an, bool ist)
{
    aus->art = an < 0 ? NMU_A_ZUSTAND : NMU_A_SETACK;
    aus->an = an < 0 ? ist : an != 0;
    return NMU_E_OK;
}

// ------------------------------------------------------------------ Meross (lokales Protokoll, n_muehle.c)
// krypt = Schlüssel der Verschlüsselung, NULL = Klartext. Der Text entsteht im Antwortpuffer, dort ist jetzt Platz
static void meross_anfrage(weg_t *w, const char *ip, const char *schluessel, const char *krypt, int an, const char *id, int64_t zeit_s)
{
    nmu_anfrage_t *q = w->q;
    neu(q);
    snprintf(q->url, sizeof q->url, "http://%s/config", ip);
    q->post = true;
    if (!krypt) {
        q->laenge = nmu_nachricht(q->koerper, sizeof q->koerper, schluessel, ip, an, id, zeit_s);
        return;
    }
    const size_t n = nmu_nachricht(w->puffer, w->max, schluessel, ip, an, id, zeit_s);
    if (n) q->laenge = nmu_verschliessen(krypt, w->puffer, n, q->koerper, sizeof q->koerper);
}

static nmu_ergebnis_t meross(weg_t *w, const nmu_dose_t *d, int an, const char *id, int64_t zeit_s, nmu_antwort_t *aus)
{
    char schloss[33];
    const bool kann = nmu_krypt_schluessel(d->kennung, d->schluessel, schloss);
    bool zu = kann && d->krypt;
    int status;
    for (int versuch = 0;; versuch++) {
        meross_anfrage(w, d->ip, d->schluessel, zu ? schloss : NULL, an, id, zeit_s);
        if (!w->q->laenge) {
            nmu_wischen(schloss, sizeof schloss);
            return NMU_E_UNVERSTAENDLICH;
        }
        status = frage(w);
        // Neuere Firmware schließt bei Klartext ohne Antwort: Dann dasselbe noch einmal, auf die andere Art
        if (status != NMU_STUMM || !kann || versuch) break;
        zu = !zu;
    }
    if (status >= 0 && zu && w->puffer[0] != '{') {
        w->n = nmu_oeffnen(schloss, w->puffer, w->n);
        w->puffer[w->n] = 0;
    }
    nmu_wischen(schloss, sizeof schloss);
    if (status < 0) return NMU_E_NETZ;
    nmu_antwort(w->puffer, w->n, aus);
    aus->echt = nmu_antwort_echt(w->puffer, w->n, d->schluessel, id);
    aus->krypt = zu;
    const bool fremd = nmu_fremd(d->kennung, aus->uuid, aus->art);
    if (aus->art == (an < 0 ? NMU_A_ZUSTAND : NMU_A_SETACK)) {
        if (an >= 0) aus->an = an != 0;
        return fremd ? NMU_E_FREMD : NMU_E_OK;
    }
    if (aus->art == NMU_A_SIGNATUR) return fremd ? NMU_E_FREMD : NMU_E_SCHLUESSEL;
    return NMU_E_UNVERSTAENDLICH;
}

// ------------------------------------------------------------------ Shelly
// https://shelly-api-docs.shelly.cloud: gen1/ (/shelly, /relay/0, Anmeldung Basic), gen2/ComponentsAndServices/Shelly
// (/shelly mit „gen“), …/Switch (Switch.GetStatus, Switch.Set), gen2/General/Authentication (Digest SHA-256, Benutzer „admin“)
//
// Dazu die Community-Firmware shelly-homekit (github.com/mongoose-os-apps/shelly-homekit, src/shelly_rpc_service.cpp,
// shelly_switch.cpp; Fassung 2.14.3): kennt weder /shelly (404) noch /relay/0. /rpc/Shelly.GetInfo (ohne Anmeldung),
// /rpc/Shelly.GetInfoExt, POST /rpc/Shelly.SetState (Antwort „null“, ohne neuen Stand), Digest SHA-256 mit „admin“.
// Der Nutzer wählt nur „Shelly“, erkannt wird selbst.
#define SHELLY_HK (-1)

void nmu_name_nehmen(char ziel[NMU_NAME_MAX], const char *s)
{
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p;) {
        const int l = *p < 0x80 ? 1 : *p >= 0xC2 && *p <= 0xDF ? 2 : (*p & 0xF0) == 0xE0 ? 3 : *p >= 0xF0 && *p <= 0xF4 ? 4 : 0;
        int i = 1;
        while (i < l && (p[i] & 0xC0) == 0x80) i++;
        if (!l || i < l) {
            p++;
            continue;
        }
        if (l > 1 || (*p >= 0x20 && *p != 0x7F)) {
            if (n + (size_t)l >= NMU_NAME_MAX) break;
            memcpy(ziel + n, p, (size_t)l);
            n += (size_t)l;
        }
        p += l;
    }
    ziel[n] = 0;
}

// Beide Proben gehen ohne Anmeldung. Rückgabe: Generation, SHELLY_HK, 0 = kein Shelly. name darf NULL sein
static int shelly_erkennen(weg_t *w, const char *ip, char kennung[40], char *name, int *status)
{
    neu(w->q);
    snprintf(w->q->url, sizeof w->q->url, "http://%s/shelly", ip);
    *status = frage(w);
    if (*status == 404) {
        neu(w->q);
        snprintf(w->q->url, sizeof w->q->url, "http://%s/rpc/Shelly.GetInfo", ip);
        *status = frage(w);
        if (*status != 200) return 0;
        cJSON *j = cJSON_ParseWithLength(w->puffer, w->n);
        const bool hk = cJSON_IsString(feld(j, "stock_fw_model")) && kennung_nehmen(kennung, cJSON_GetStringValue(feld(j, "device_id")));
        if (hk && name) nmu_name_nehmen(name, cJSON_GetStringValue(feld(j, "name")));
        cJSON_Delete(j);
        return hk ? SHELLY_HK : 0;
    }
    if (*status != 200) return 0;
    cJSON *j = cJSON_ParseWithLength(w->puffer, w->n);
    const cJSON *gen = feld(j, "gen");
    int g = 0;
    if (kennung_nehmen(kennung, cJSON_GetStringValue(feld(j, "mac")))) {
        if (cJSON_IsNumber(gen) && gen->valueint >= 2) g = gen->valueint;
        else if (!gen && cJSON_IsString(feld(j, "type"))) g = 1;
    }
    if (g && name) nmu_name_nehmen(name, cJSON_GetStringValue(feld(j, "name")));
    cJSON_Delete(j);
    return g;
}

// Stand und Art des Bauteils 1, nur Schalter (0) oder Steckdose (1). Die Antwort nennt auch das WLAN: Puffer danach leeren
static nmu_ergebnis_t hk_lesen(weg_t *w, const nmu_dose_t *d, int *art, bool *ist)
{
    neu(w->q);
    snprintf(w->q->url, sizeof w->q->url, "http://%s/rpc/Shelly.GetInfoExt", d->ip);
    if (d->passwort[0]) {
        w->q->benutzer = "admin";
        w->q->passwort = d->passwort;
    }
    nmu_ergebnis_t e = urteil(frage(w));
    if (e == NMU_E_OK) {
        e = NMU_E_UNVERSTAENDLICH;
        cJSON *j = cJSON_ParseWithLength(w->puffer, w->n);
        const cJSON *c;
        cJSON_ArrayForEach(c, feld(j, "components")) {
            const cJSON *id = feld(c, "id"), *typ = feld(c, "type"), *state = feld(c, "state");
            if (cJSON_IsNumber(id) && id->valueint == 1 && cJSON_IsNumber(typ) && (typ->valueint == 0 || typ->valueint == 1) &&
                cJSON_IsBool(state)) {
                *art = typ->valueint;
                *ist = cJSON_IsTrue(state);
                e = NMU_E_OK;
                break;
            }
        }
        cJSON_Delete(j);
    }
    memset(w->puffer, 0, w->max);
    return e;
}

static nmu_ergebnis_t shelly_homekit(weg_t *w, const nmu_dose_t *d, int an, nmu_antwort_t *aus)
{
    int art = 0;
    bool ist = false;
    nmu_ergebnis_t e = hk_lesen(w, d, &art, &ist);
    if (e != NMU_E_OK) return e;
    if (an < 0) return fertig(aus, an, ist);

    neu(w->q);
    snprintf(w->q->url, sizeof w->q->url, "http://%s/rpc/Shelly.SetState", d->ip);
    w->q->post = true;
    w->q->laenge = (size_t)snprintf(w->q->koerper, sizeof w->q->koerper, "{\"id\":1,\"type\":%d,\"state\":{\"state\":%s}}", art,
                                    an ? "true" : "false");
    if (d->passwort[0]) {
        w->q->benutzer = "admin";
        w->q->passwort = d->passwort;
    }
    e = urteil(frage(w));
    if (e != NMU_E_OK) return e;
    if (strncmp(w->puffer, "null", 4) != 0 || w->puffer[4 + strspn(w->puffer + 4, " \r\n")]) return NMU_E_UNVERSTAENDLICH;
    e = hk_lesen(w, d, &art, &ist);   // „null“ sagt nichts über den Stand: nachlesen
    if (e != NMU_E_OK) return e;
    return ist == (an != 0) ? fertig(aus, an, ist) : NMU_E_UNVERSTAENDLICH;
}

static nmu_ergebnis_t shelly(weg_t *w, const nmu_dose_t *d, int an, nmu_antwort_t *aus)
{
    int status;
    const int gen = shelly_erkennen(w, d->ip, aus->uuid, NULL, &status);
    if (status < 0) return NMU_E_NETZ;
    if (!gen) return NMU_E_UNVERSTAENDLICH;
    if (d->kennung[0] && strcmp(d->kennung, aus->uuid) != 0) return NMU_E_FREMD;
    if (gen == SHELLY_HK) return shelly_homekit(w, d, an, aus);

    neu(w->q);
    if (gen == 1)
        snprintf(w->q->url, sizeof w->q->url, "http://%s/relay/0%s", d->ip, an < 0 ? "" : an ? "?turn=on" : "?turn=off");
    else if (an < 0)
        snprintf(w->q->url, sizeof w->q->url, "http://%s/rpc/Switch.GetStatus?id=0", d->ip);
    else
        snprintf(w->q->url, sizeof w->q->url, "http://%s/rpc/Switch.Set?id=0&on=%s", d->ip, an ? "true" : "false");
    if (d->passwort[0]) {
        w->q->benutzer = gen == 1 && d->benutzer[0] ? d->benutzer : "admin";
        w->q->passwort = d->passwort;
    }
    const nmu_ergebnis_t e = urteil(frage(w));
    if (e != NMU_E_OK) return e;
    cJSON *j = cJSON_ParseWithLength(w->puffer, w->n);
    const cJSON *ist = feld(j, gen == 1 ? "ison" : an < 0 ? "output" : "was_on");
    nmu_ergebnis_t r = NMU_E_UNVERSTAENDLICH;
    // Gen1 antwortet mit dem neuen Stand, Gen2 beim Schalten nur mit dem alten
    if (cJSON_IsBool(ist) && !(gen == 1 && an >= 0 && cJSON_IsTrue(ist) != (an != 0))) r = fertig(aus, an, cJSON_IsTrue(ist));
    cJSON_Delete(j);
    return r;
}

// ------------------------------------------------------------------ Tasmota
// https://tasmota.github.io/docs: Commands („With web requests“: /cm?cmnd=…, user= und password=), MQTT (Antwort
// {"POWER":"ON"}), JSON-Status-Responses (StatusNET mit Mac). Nur ein Relais: Wie mehrere antworten, ist nicht belegt
static void anhaengen(char *aus, size_t max, const char *s)   // in der Adresse verschlüsselt (RFC 3986)
{
    size_t n = strlen(aus);
    for (; *s && n + 4 < max; s++) {
        const unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-_.~", c)) aus[n++] = (char)c;
        else n += (size_t)snprintf(aus + n, max - n, "%%%02X", c);
        aus[n] = 0;
    }
}

static int tasmota_frage(weg_t *w, const char *ip, const nmu_dose_t *d, const char *befehl)   // d NULL = ohne Zugangsdaten
{
    neu(w->q);
    snprintf(w->q->url, sizeof w->q->url, "http://%s/cm?", ip);
    if (d && d->passwort[0]) {
        strcat(w->q->url, "user=");
        anhaengen(w->q->url, sizeof w->q->url, d->benutzer[0] ? d->benutzer : "admin");
        strcat(w->q->url, "&password=");
        anhaengen(w->q->url, sizeof w->q->url, d->passwort);
        strcat(w->q->url, "&");
    }
    const size_t n = strlen(w->q->url);
    snprintf(w->q->url + n, sizeof w->q->url - n, "cmnd=%s", befehl);
    return frage(w);
}

static bool tasmota_mac(const weg_t *w, char kennung[40])
{
    cJSON *j = cJSON_ParseWithLength(w->puffer, w->n);
    const bool ok = kennung_nehmen(kennung, cJSON_GetStringValue(feld(feld(j, "StatusNET"), "Mac")));
    cJSON_Delete(j);
    return ok;
}

// So lehnt Tasmota Fragen ohne Passwort ab: {"WARNING":"Need user=…"} oder 401
static nmu_ergebnis_t tasmota_urteil(const weg_t *w, int status)
{
    const nmu_ergebnis_t e = urteil(status);
    if (e != NMU_E_OK) return e;
    cJSON *j = cJSON_ParseWithLength(w->puffer, w->n);
    const bool nein = cJSON_IsString(feld(j, "WARNING"));
    cJSON_Delete(j);
    return nein ? NMU_E_SCHLUESSEL : NMU_E_OK;
}

// Das Passwort steht lesbar in der Adresse. Deshalb erst ohne fragen: Wer nicht wie Tasmota danach verlangt, bekommt es nicht
// (etwa ein anderes Gerät, das inzwischen diese Adresse hat)
static nmu_ergebnis_t tasmota(weg_t *w, const nmu_dose_t *d, int an, nmu_antwort_t *aus)
{
    const nmu_dose_t *mit = NULL;
    nmu_ergebnis_t e = tasmota_urteil(w, tasmota_frage(w, d->ip, NULL, "Status%205"));
    if (e == NMU_E_SCHLUESSEL && d->passwort[0]) {
        mit = d;
        e = tasmota_urteil(w, tasmota_frage(w, d->ip, mit, "Status%205"));
    }
    if (e != NMU_E_OK) return e;
    if (!tasmota_mac(w, aus->uuid)) return NMU_E_UNVERSTAENDLICH;
    if (d->kennung[0] && strcmp(d->kennung, aus->uuid) != 0) return NMU_E_FREMD;
    e = tasmota_urteil(w, tasmota_frage(w, d->ip, mit, an < 0 ? "Power" : an ? "Power%20On" : "Power%20Off"));
    if (e != NMU_E_OK) return e;
    cJSON *j = cJSON_ParseWithLength(w->puffer, w->n);
    const char *p = cJSON_GetStringValue(feld(j, "POWER"));
    nmu_ergebnis_t r = NMU_E_UNVERSTAENDLICH;
    if (p && (!strcmp(p, "ON") || !strcmp(p, "OFF"))) {
        const bool ist = p[1] == 'N';
        if (an < 0 || ist == (an != 0)) r = fertig(aus, an, ist);
    }
    cJSON_Delete(j);
    return r;
}

// ------------------------------------------------------------------ Schnittstelle
nmu_ergebnis_t nmu_dose_ausfuehren(const nmu_dose_t *d, int an, nmu_hole_t hole, void *ctx, nmu_anfrage_t *q, char *puffer,
                                   size_t max, const char *id, int64_t zeit_s, nmu_antwort_t *aus)
{
    weg_t w = {hole, ctx, q, puffer, max, 0};
    memset(aus, 0, sizeof *aus);
    switch (d->typ) {
    case NMU_T_SHELLY: return shelly(&w, d, an, aus);
    case NMU_T_TASMOTA: return tasmota(&w, d, an, aus);
    case NMU_T_MATTER: return NMU_E_NETZ;   // nie über HTTP
    default: return meross(&w, d, an, id, zeit_s, aus);
    }
}

// Die Blöcke der Chengdu Meross Technology Co., Ltd. im IEEE-Verzeichnis (maclookup.app)
bool nmu_meross_mac(const char *mac)
{
    return !strncmp(mac, "48e1e9", 6) || !strncmp(mac, "c4e7ae", 6) || !strncmp(mac, "34298f1", 7);
}

bool nmu_dose_erkennen(const char *ip, const char *mac, bool fragen, nmu_hole_t hole, void *ctx, nmu_anfrage_t *q, char *puffer,
                       size_t max, const char *id, int64_t zeit_s, nmu_typ_t *typ, char kennung[40], char name[NMU_NAME_MAX])
{
    weg_t w = {hole, ctx, q, puffer, max, 0};
    int status;
    const bool hart = nmu_meross_mac(mac);
    kennung[0] = name[0] = 0;
    if (shelly_erkennen(&w, ip, kennung, name, &status)) {
        *typ = NMU_T_SHELLY;
        return true;
    }
    kennung[0] = 0;
    if (status >= 0) {
        status = tasmota_frage(&w, ip, NULL, "Status%205");
        if (status == 200 && tasmota_mac(&w, kennung)) {
            *typ = NMU_T_TASMOTA;
            return true;
        }
    }
    kennung[0] = 0;
    // Meross kennt nur /config: alles andere gibt 404 oder schließt ohne Antwort
    if (hart && status != 200) {
        *typ = NMU_T_MEROSS;
        return true;
    }
    if (hart || status < 0 || !fragen) return false;
    // Ohne Signatur: Die Fehlerantwort nennt die uuid. Ins Netz geht nie etwas, das mit dem Schlüssel gebildet ist
    meross_anfrage(&w, ip, NULL, NULL, -1, id, zeit_s);
    if (frage(&w) < 0) return false;
    nmu_antwort_t a;
    nmu_antwort(w.puffer, w.n, &a);
    if (a.art != NMU_A_SIGNATUR || !a.uuid[0]) return false;
    *typ = NMU_T_MEROSS;
    strcpy(kennung, a.uuid);
    return true;
}

// ------------------------------------------------------------------ Trefferliste und Einrichtung
bool nmu_selbe_dose(nmu_typ_t typ, const char *kennung, const nmu_fund_t *f)
{
    char mac[13];
    if (f->typ != typ || !kennung[0]) return false;
    if (f->kennung[0] || typ != NMU_T_MEROSS) return !strcmp(f->kennung, kennung);
    return f->mac[0] && nmu_uuid_mac(kennung, mac) && !strcmp(f->mac, mac);
}

int nmu_fund_melden(nmu_fund_t f[NMU_FUNDE_MAX], int n, const nmu_fund_t *neu, const char *gemerkt)
{
    for (int i = 0; i < n && neu->ip[0]; i++)
        if (!strcmp(f[i].ip, neu->ip)) {
            f[i] = *neu;
            return n;
        }
    if (n < NMU_FUNDE_MAX) f[n++] = *neu;
    else if (nmu_selbe_dose(neu->typ, gemerkt, neu)) f[n - 1] = *neu;
    return n;
}

bool nmu_fragen(nmu_gefragt_t *g, uint8_t wirt, int64_t ms)
{
    if (g->ms[wirt] && ms + 1 - g->ms[wirt] < NMU_FRAGEPAUSE_MS) return false;
    g->ms[wirt] = ms + 1;
    return true;
}

void nmu_funde_beginnen(nmu_fund_t *f, int n)
{
    for (int i = 0; i < n; i++) f[i].alt = true;
}

bool nmu_fund_gilt_noch(nmu_fund_t *f, int n, const char *ip, const char *mac)
{
    for (int i = 0; i < n; i++)
        if (f[i].typ == NMU_T_MEROSS && !strcmp(f[i].ip, ip) && (!mac[0] || !f[i].mac[0] || !strcmp(mac, f[i].mac))) {
            f[i].alt = false;
            return true;
        }
    return false;
}

int nmu_fund_stumm(nmu_fund_t f[NMU_FUNDE_MAX], int n, const char *ip, const char *mac, const char *gemerkt)
{
    if (!mac[0] || nmu_fund_gilt_noch(f, n, ip, mac) || !nmu_meross_mac(mac)) return n;
    nmu_fund_t neu = {.typ = NMU_T_MEROSS};
    snprintf(neu.ip, sizeof neu.ip, "%s", ip);
    snprintf(neu.mac, sizeof neu.mac, "%s", mac);
    return nmu_fund_melden(f, n, &neu, gemerkt);
}

int nmu_funde_ende(nmu_fund_t *f, int n)
{
    int da = 0;
    for (int i = 0; i < n; i++)
        if (!f[i].alt) f[da++] = f[i];
    return da;
}

nmu_folgen_t nmu_folgen(const nmu_dose_t *d, const nmu_fund_t *f)
{
    if (!nmu_selbe_dose(d->typ, d->kennung, f) || strcmp(f->ip, d->ip) == 0) return NMU_F_NEIN;
    return d->passwort[0] ? NMU_F_FRAGEN : NMU_F_JA;
}

// Nur druckbare ASCII-Zeichen ab „ab“; false = zu lang oder unzulässig
static bool text_uebernehmen(const cJSON *b, const char *name, char *ziel, size_t max, char ab, bool *geaendert)
{
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(b, name);
    if (!f) return true;
    const char *t = cJSON_GetStringValue(f);
    if (!t || strlen(t) >= max) return false;
    for (const char *p = t; *p; p++)
        if (*p < ab || *p > '~') return false;
    if (strcmp(ziel, t) != 0) *geaendert = true;
    memset(ziel, 0, max);
    memcpy(ziel, t, strlen(t));
    return true;
}

const char *nmu_entwerfen(const cJSON *b, nmu_dose_t *k, const uint8_t eigene[4], const uint8_t maske[4],
                          const nmu_fund_t *funde, int n)
{
    bool geraet = false, adresse = false, sonst = false;
    if (cJSON_GetObjectItemCaseSensitive(b, "typ")) {
        nmu_typ_t t;
        if (!nmu_typ_aus_text(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(b, "typ")), &t)) return "typ";
        if (t != k->typ) {
            memset(k, 0, sizeof *k);
            k->typ = t;
            geraet = true;
        }
    }
    if (k->typ == NMU_T_MATTER) return "typ";   // nur durch die Kopplung
    if (!text_uebernehmen(b, "adresse", k->ip, sizeof k->ip, ' ', &adresse)) return "adresse";
    // Was die Suche an dieser Adresse gefunden hat, gilt (nach dem Umflashen meldet sich dasselbe Gerät mit neuer Kennung)
    const nmu_fund_t *fund = NULL;
    for (int i = 0; i < n; i++)
        if (funde[i].typ == k->typ && strcmp(funde[i].ip, k->ip) == 0) fund = &funde[i];
    const bool fremd = fund && k->kennung[0] && !nmu_selbe_dose(k->typ, k->kennung, fund);
    if (adresse || fremd) {                     // vor dem Lesen der neuen Zugangsdaten
        memset(k->schluessel, 0, sizeof k->schluessel);
        memset(k->benutzer, 0, sizeof k->benutzer);
        memset(k->passwort, 0, sizeof k->passwort);
    }
    if (adresse) geraet = true;
    if (k->ip[0] && geraet) {
        uint8_t ziel[4];
        if (!eigene) return "wlan";
        if (!nmu_adresse(k->ip, eigene, maske, ziel)) return "adresse";
    }
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(b, "schluessel");
    if (s && !(cJSON_IsString(s) && !s->valuestring[0]) &&
        !text_uebernehmen(b, "schluessel", k->schluessel, sizeof k->schluessel, '!', &sonst))
        return "schluessel";
    if (!text_uebernehmen(b, "benutzer", k->benutzer, sizeof k->benutzer, ' ', &sonst) ||
        !text_uebernehmen(b, "passwort", k->passwort, sizeof k->passwort, ' ', &sonst))
        return "zugang";
    if (geraet || fremd) {                      // anderes Gerät: Die Kennung kommt aus der Suche oder der ersten Antwort
        k->kennung[0] = k->name[0] = 0;
        k->krypt = false;
    }
    if (fund && fund->kennung[0]) memcpy(k->kennung, fund->kennung, sizeof k->kennung);
    if (fund && fund->name[0]) memcpy(k->name, fund->name, sizeof k->name);
    return NULL;
}
