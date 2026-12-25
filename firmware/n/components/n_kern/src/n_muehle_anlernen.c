// Meross-Steckdose ohne Konto anlernen. Ablauf und Belege in n_muehle_anlernen.h.
#include "n_muehle_anlernen.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "n_muehle_krypt.h"

#define VERSUCHE 3
#define PAUSE_MS 1000
#define LISTEN 4                                   // so oft nach unserem WLAN fragen: Ihre erste Liste ist manchmal unvollständig
#define LISTE_PAUSE_MS 2500

static const char *const TEXT[] = {"ok", "keine_dose", "belegt", "verbinden", "dose", "kann_nicht", "wlan_fehlt", "abgelehnt", "frist", "heim",
                                   "nicht_gefunden", "wieder_offen", "schluessel", "speicher"};
const char *nma_text(nma_ergebnis_t e) { return (unsigned)e < sizeof TEXT / sizeof *TEXT ? TEXT[e] : "dose"; }

static const char *const SCHRITT[] = {"aus", "sucht", "wahl", "gleich", "dort", "zurueck", "findet", "fertig", "fehler"};
const char *nma_schritt_text(nma_schritt_t s) { return (unsigned)s < sizeof SCHRITT / sizeof *SCHRITT ? SCHRITT[s] : "aus"; }
bool nma_laeuft(nma_schritt_t s) { return s >= NMA_S_SUCHT && s <= NMA_S_FINDET && s != NMA_S_WAHL; }

static const cJSON *feld(const cJSON *o, const char *name) { return cJSON_GetObjectItemCaseSensitive(o, name); }
static const char *text(const cJSON *o, const char *name) { return cJSON_GetStringValue(feld(o, name)); }

// ------------------------------------------------------------------ Einrichtungsnetze
bool nma_netz_ok(const char *ssid)
{
    static const char ANFANG[] = "Meross_";
    const size_t n = strnlen(ssid, 33);
    if (n < sizeof ANFANG || n > 32 || strncmp(ssid, ANFANG, sizeof ANFANG - 1) != 0) return false;
    for (const char *p = ssid; *p; p++)
        if (*p <= ' ' || *p > '~' || *p == '"' || *p == '\\') return false;
    return true;
}

static bool von_meross(const nma_netz_t *n)
{
    char mac[13];
    for (int i = 0; i < 6; i++) snprintf(mac + 2 * i, 3, "%02x", n->bssid[i]);
    return nmu_meross_mac(mac);
}

int nma_netze(nma_netz_t *n, int anzahl)
{
    int da = 0;
    for (int i = 0; i < anzahl; i++) {
        const nma_netz_t neu = n[i];               // Kopie: Beim Einsortieren wandern die Plätze
        if (!neu.offen || !nma_netz_ok(neu.ssid)) continue;
        int k = 0;
        while (k < da && strcmp(n[k].ssid, neu.ssid) != 0) k++;
        if (k < da) {                              // derselbe Name: Hardwareadresse von Meross vor stärkerem Empfang
            const bool alt_echt = von_meross(&n[k]), neu_echt = von_meross(&neu);
            if (alt_echt != neu_echt ? alt_echt : n[k].rssi >= neu.rssi) continue;
            for (da--; k < da; k++) n[k] = n[k + 1];
        }
        k = da++;
        for (; k > 0 && n[k - 1].rssi < neu.rssi; k--) n[k] = n[k - 1];
        n[k] = neu;
    }
    return da;
}

bool nma_vermuten(const uint8_t b[6], char ssid[33])
{
    char mac[13];
    snprintf(mac, sizeof mac, "%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4], b[5]);
    ssid[0] = 0;
    if (!nmu_meross_mac(mac)) return false;
    snprintf(ssid, 33, "Meross_SW_%02X%02X", b[4], b[5]);
    return true;
}

bool nma_nachfragen(const nma_netz_t *n, int anzahl) { return anzahl > 1 || !von_meross(n); }

// ------------------------------------------------------------------ Fragen an die Steckdose
typedef enum { F_OK = 0, F_KEINE, F_SIGNATUR, F_FEHLER } antwort_t;
typedef struct {
    const nma_welt_t *w;
    nma_arbeit_t *a;
    const char *ip;
    const char *neu;                               // unser Schlüssel
    const char *vorher;                            // vorgemerkter Schlüssel von davor, „“ = keiner
    int64_t bis;                                   // Frist für alles
} lauf_t;

static const char *schluessel(const lauf_t *l)     // womit wir gerade unterschreiben
{
    const char *const alt[] = {"meross", "", l->vorher};
    return l->a->key ? l->neu : alt[l->a->alt];
}

static void nummer(const nma_welt_t *w, char id[33])
{
    uint8_t z[16];
    w->zufall(w->ctx, z, sizeof z);
    for (int i = 0; i < 16; i++) snprintf(id + 2 * i, 3, "%02x", z[i]);
}

// Eine Anfrage. *j gehört danach dem Aufrufer (nur bei F_OK gesetzt), id = messageId für die Prüfung der Unterschrift
static antwort_t einmal(const lauf_t *l, bool setzen, const char *was, const char *nutz, cJSON **j, char id[33], size_t *n)
{
    const nma_welt_t *w = l->w;
    nma_arbeit_t *a = l->a;
    const int64_t zeit = w->zeit_s(w->ctx);
    *j = NULL;
    *n = 0;
    nummer(w, id);
    const size_t kl = nmu_umschlag(a->klar, sizeof a->klar, schluessel(l), l->ip, setzen, was, nutz, id, zeit > 0 ? zeit : 1);
    if (!kl) return F_KEINE;
    const char *koerper = a->klar;
    size_t laenge = kl;
    const bool zu = a->krypt[0] != 0;
    if (zu) {
        laenge = nmu_verschliessen(a->krypt, a->klar, kl, a->koerper, sizeof a->koerper);
        koerper = a->koerper;
        if (!laenge) return F_KEINE;
    }
    const int status = w->hole(w->ctx, l->ip, koerper, laenge, zu, a->antwort, NMA_ANTWORT_MAX, n);
    if (status < 200 || status > 299 || *n > NMA_ANTWORT_MAX) return F_KEINE;
    if (zu && a->antwort[0] != '{') *n = nmu_oeffnen(a->krypt, a->antwort, *n);
    a->antwort[*n] = 0;
    cJSON *r = cJSON_ParseWithLength(a->antwort, *n);
    const char *m = text(feld(r, "header"), "method");
    antwort_t e = F_KEINE;
    if (m && !strcmp(m, setzen ? "SETACK" : "GETACK")) e = F_OK;
    else if (m && !strcmp(m, "ERROR")) {
        const cJSON *code = feld(feld(feld(r, "payload"), "error"), "code");
        e = cJSON_IsNumber(code) && code->valueint == 5001 ? F_SIGNATUR : F_FEHLER;
    }
    if (e == F_OK) *j = r;
    else cJSON_Delete(r);
    return e;
}

// Mit Wiederholung, und bei abgelehnter Unterschrift mit den anderen bisherigen Schlüsseln
static antwort_t frage(const lauf_t *l, bool setzen, const char *was, const char *nutz, int versuche, cJSON **j)
{
    char id[33];
    size_t n;
    antwort_t e = F_KEINE;
    *j = NULL;
    for (int i = 0; i < versuche && e == F_KEINE; i++) {
        if (i) l->w->warten(l->w->ctx, PAUSE_MS);
        if (l->w->ms(l->w->ctx) > l->bis) break;
        e = einmal(l, setzen, was, nutz, j, id, &n);
        while (e == F_SIGNATUR && !l->a->key && l->a->alt < (l->vorher[0] ? 2 : 1)) {
            l->a->alt++;
            e = einmal(l, setzen, was, nutz, j, id, &n);
        }
    }
    return e;
}

static nma_ergebnis_t deuten(const lauf_t *l, antwort_t e)
{
    if (e == F_SIGNATUR || e == F_FEHLER) return NMA_ABGELEHNT;
    return l->w->ms(l->w->ctx) > l->bis ? NMA_FRIST : NMA_DOSE;
}

// ------------------------------------------------------------------ Schritte im Einrichtungsnetz
static bool mac_nehmen(char aus[13], const char *t)
{
    int n = 0;
    for (; t && *t && n < 13; t++) {
        const char c = *t >= 'A' && *t <= 'F' ? (char)(*t + 32) : *t;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) {
            if (n < 12) aus[n] = c;
            n++;
        } else if (c != ':' && c != '-') return false;
    }
    aus[n == 12 ? 12 : 0] = 0;
    return n == 12;
}

// Wer ist sie? wlan_schluessel = Schlüssel für das Passwort in Config.WifiX
static nma_ergebnis_t vorstellen(const lauf_t *l, nma_neu_t *aus, char wlan_schluessel[33])
{
    cJSON *j;
    antwort_t e = frage(l, false, "Appliance.System.All", "{}", VERSUCHE, &j);
    if (e != F_OK) return deuten(l, e);
    const cJSON *sys = feld(feld(feld(j, "payload"), "all"), "system"), *hw = feld(sys, "hardware");
    const char *art = text(hw, "type"), *uuid = text(hw, "uuid"), *mac = text(hw, "macAddress"), *funk = text(feld(sys, "firmware"), "wifiMac");
    char t[128];
    const bool ok = art && uuid && uuid[0] && mac && strlen(uuid) < sizeof aus->uuid && strlen(mac) < sizeof l->a->hw_mac && strlen(art) < 40 && mac_nehmen(aus->mac[0], mac);
    if (ok) {
        strcpy(aus->uuid, uuid);
        snprintf(aus->art, sizeof aus->art, "%s", art);
        if (!mac_nehmen(aus->mac[1], funk)) strcpy(aus->mac[1], aus->mac[0]);
        snprintf(t, sizeof t, "%s%s%s", art, uuid, mac);
        nmu_md5_hex(t, strlen(t), wlan_schluessel);
    }
    cJSON_Delete(j);
    if (!ok) return NMA_DOSE;

    e = frage(l, false, "Appliance.System.Ability", "{}", VERSUCHE, &j);
    if (e != F_OK) return deuten(l, e);
    const cJSON *kann = feld(feld(j, "payload"), "ability");
    l->a->ecdhe = feld(kann, "Appliance.Encrypt.ECDHE") != NULL;
    l->a->wifix = feld(kann, "Appliance.Config.WifiX") != NULL;
    l->a->wifi = feld(kann, "Appliance.Config.Wifi") != NULL;
    const bool key = feld(kann, "Appliance.Config.Key") != NULL;
    cJSON_Delete(j);
    return key && (l->a->wifi || l->a->wifix) ? NMA_OK : NMA_KANN_NICHT;
}

static bool bssid_ok(const char *b)
{
    char mac[13];
    return b && strlen(b) <= 17 && mac_nehmen(mac, b);
}

// Unser WLAN in ihrer Liste suchen und daraus den Auftrag für später bauen
static nma_ergebnis_t wlan_waehlen(const lauf_t *l, const nma_heim_t *h, const char wlan_schluessel[33])
{
    nma_arbeit_t *a = l->a;
    char b64[64], pw[128] = "";
    nmu_b64(b64, sizeof b64, h->ssid, strlen(h->ssid));
    for (int i = 0; i < LISTEN; i++) {
        cJSON *j;
        if (i) l->w->warten(l->w->ctx, LISTE_PAUSE_MS);
        antwort_t e = frage(l, false, "Appliance.Config.WifiList", "{}", a->krypt[0] ? 1 : VERSUCHE, &j);
        if (e == F_KEINE && a->krypt[0]) {         // verschlüsselt versteht sie uns nicht: ohne den Tausch weiter
            nmu_wischen(a->krypt, sizeof a->krypt);
            e = frage(l, false, "Appliance.Config.WifiList", "{}", VERSUCHE, &j);
        }
        if (e != F_OK) return deuten(l, e);
        const cJSON *g, *gut = NULL;
        cJSON_ArrayForEach(g, feld(feld(j, "payload"), "wifiList")) {
            const char *s = text(g, "ssid");
            if (!s || (strcmp(s, b64) != 0 && strcmp(s, h->ssid) != 0) || !bssid_ok(text(g, "bssid"))) continue;
            if (!cJSON_IsNumber(feld(g, "channel")) || !cJSON_IsNumber(feld(g, "encryption")) || !cJSON_IsNumber(feld(g, "cipher"))) continue;
            if (!gut || cJSON_GetNumberValue(feld(g, "signal")) > cJSON_GetNumberValue(feld(gut, "signal"))) gut = g;
        }
        int n = 0;
        if (gut) {
            size_t pl = 1;
            const size_t lang = strlen(h->passwort);
            if (lang) pl = a->wifix ? nmu_verschliessen(wlan_schluessel, h->passwort, lang, pw, sizeof pw) : nmu_b64(pw, sizeof pw, h->passwort, lang);
            if (pl)
                n = snprintf(a->wlan, sizeof a->wlan, "{\"wifi\":{\"ssid\":\"%s\"%s%s%s,\"bssid\":\"%s\",\"channel\":%d,\"encryption\":%d,\"cipher\":%d}}", b64,
                             lang ? ",\"password\":\"" : "", pw, lang ? "\"" : "", text(gut, "bssid"), feld(gut, "channel")->valueint,
                             feld(gut, "encryption")->valueint, feld(gut, "cipher")->valueint);
            nmu_wischen(pw, sizeof pw);
        }
        cJSON_Delete(j);
        if (gut) return n > 0 && (size_t)n < sizeof a->wlan ? NMA_OK : NMA_DOSE;
    }
    return NMA_WLAN_FEHLT;
}

// Misslingt der Tausch, geht es im Klartext weiter: Ob sie das annimmt, zeigt der nächste Auftrag
static void tauschen(const lauf_t *l)
{
    const nma_welt_t *w = l->w;
    uint8_t eigen[65], geheim[32];
    char nutz[160], pub[128];
    cJSON *j;
    if (!w->ecdh_neu(w->ctx, eigen) || !nmu_b64(pub, sizeof pub, eigen, sizeof eigen)) return;
    snprintf(nutz, sizeof nutz, "{\"ecdhe\":{\"step\":1,\"pubkey\":\"%s\"}}", pub);
    if (frage(l, true, "Appliance.Encrypt.ECDHE", nutz, VERSUCHE, &j) != F_OK) return;
    const char *p = text(feld(feld(j, "payload"), "ecdhe"), "pubkey");
    size_t n = 0;
    if (p && strlen(p) < sizeof pub) {
        strcpy(pub, p);
        if (nmu_b64_zurueck(pub, strlen(pub), &n) && n == 65 && w->ecdh_geheim(w->ctx, (const uint8_t *)pub, geheim)) nmu_md5_hex(geheim, sizeof geheim, l->a->krypt);
    }
    nmu_wischen(geheim, sizeof geheim);
    cJSON_Delete(j);
}

static nma_ergebnis_t dort(lauf_t *l, const nma_heim_t *h, nma_neu_t *aus)
{
    const nma_welt_t *w = l->w;
    char wlan_schluessel[33] = "", nutz[320];
    cJSON *j;
    nma_ergebnis_t r = vorstellen(l, aus, wlan_schluessel);
    if (r == NMA_OK && l->a->ecdhe) tauschen(l);   // vor der Liste: Danach darf sie Klartext ablehnen
    if (r == NMA_OK) r = wlan_waehlen(l, h, wlan_schluessel);
    nmu_wischen(wlan_schluessel, sizeof wlan_schluessel);
    if (r != NMA_OK) return r;                     // bis hier nichts Bleibendes verändert

    const int64_t zeit = w->zeit_s(w->ctx);
    if (zeit > 0) {                                // nicht entscheidend: weiter, auch wenn sie es nicht nimmt
        snprintf(nutz, sizeof nutz, "{\"time\":{\"timezone\":\"Etc/UTC\",\"timestamp\":%lld}}", (long long)zeit);
        if (frage(l, true, "Appliance.System.Time", nutz, 1, &j) == F_OK) cJSON_Delete(j);
    }

    if (!w->vormerken(w->ctx, aus)) return NMA_SPEICHER;
    snprintf(nutz, sizeof nutz, "{\"key\":{\"userId\":\"0\",\"key\":\"%s\",\"gateway\":{\"host\":\"%s\",\"port\":%d,\"secondHost\":\"%s\",\"secondPort\":%d,\"redirect\":1}}}",
             aus->schluessel, h->ip, NMA_MQTT_PORT, h->ip, NMA_MQTT_PORT);
    antwort_t e = frage(l, true, "Appliance.Config.Key", nutz, VERSUCHE, &j);
    if (e == F_SIGNATUR) {                         // ging nur die erste Antwort verloren, gilt bei ihr schon der neue
        l->a->key = true;
        e = frage(l, true, "Appliance.Config.Key", nutz, 1, &j);
    }
    nmu_wischen(nutz, sizeof nutz);
    if (e != F_OK) return deuten(l, e);
    cJSON_Delete(j);
    l->a->key = true;

    if (w->ms(w->ctx) > l->bis) return NMA_FRIST;  // frage() schickte nichts mehr ab, und ohne WLAN taucht sie zu Hause nie auf
    // Sie startet damit neu und schließt womöglich vor der Antwort. Keine Antwort heißt darum nur: im Heimnetz nachsehen
    const char *was = l->a->wifix ? "Appliance.Config.WifiX" : "Appliance.Config.Wifi";
    e = frage(l, true, was, l->a->wlan, 1, &j);
    if (e == F_SIGNATUR) {                         // der neue Schlüssel gilt bei ihr wohl erst nach dem Neustart
        l->a->key = false;
        e = frage(l, true, was, l->a->wlan, 1, &j);
    }
    if (e == F_SIGNATUR || e == F_FEHLER) return NMA_ABGELEHNT;
    cJSON_Delete(j);
    return NMA_OK;
}

nma_ergebnis_t nma_einrichten(const nma_netz_t *n, const nma_heim_t *h, const nma_neu_t *vorher, const nma_welt_t *w, nma_arbeit_t *a, nma_neu_t *aus)
{
    char alt[33] = "";
    if (vorher) snprintf(alt, sizeof alt, "%s", vorher->schluessel);
    memset(a, 0, sizeof *a);
    memset(aus, 0, sizeof *aus);
    nummer(w, aus->schluessel);                    // 32 Hex-Zeichen, wie Meross sie selbst vergibt
    lauf_t l = {w, a, NMA_ADRESSE, aus->schluessel, alt, w->ms(w->ctx) + NMA_FUNK_MS};
    w->schritt(w->ctx, NMA_S_DORT);
    const nma_ergebnis_t r = w->hin(w->ctx, n) ? dort(&l, h, aus) : NMA_VERBINDEN;
    w->schritt(w->ctx, NMA_S_ZURUECK);
    w->zurueck(w->ctx);
    nmu_wischen(a, sizeof *a);
    nmu_wischen(alt, sizeof alt);
    if (r != NMA_OK) nmu_wischen(aus, sizeof *aus);
    return r;
}

// ------------------------------------------------------------------ zurück im Heimnetz
// NMA_OK, NMA_SCHLUESSEL oder NMA_DOSE = keine Antwort
static nma_ergebnis_t pruefen(const nma_neu_t *neu, const char *ip, const nma_welt_t *w, nma_arbeit_t *a)
{
    const lauf_t l = {w, a, ip, neu->schluessel, "", 0};
    a->key = true;
    for (int i = 0; i < 2 * VERSUCHE; i++) {
        // Abwechselnd im Klartext und verschlüsselt wie beim Schalten: Neuere Firmware kann eines von beiden ablehnen
        if (!(i & 1)) a->krypt[0] = 0;
        else if (!nmu_krypt_schluessel(neu->uuid, neu->schluessel, a->krypt)) continue;
        char id[33];
        size_t n;
        cJSON *j;
        if (i) w->warten(w->ctx, PAUSE_MS);
        const antwort_t e = einmal(&l, false, "Appliance.System.All", "{}", &j, id, &n);
        if (e == F_KEINE) continue;
        const char *uuid = text(feld(feld(feld(feld(j, "payload"), "all"), "system"), "hardware"), "uuid");
        const bool ok = e == F_OK && uuid && !strcmp(uuid, neu->uuid) && nmu_antwort_echt(a->antwort, n, neu->schluessel, id);
        const bool leer = e == F_OK && uuid && !uuid[0];   // MSS310 2.1.16 schickt sie manchmal leer (meross_lan, Issue 788)
        cJSON_Delete(j);
        if (leer) continue;
        return ok ? NMA_OK : NMA_SCHLUESSEL;
    }
    return NMA_DOSE;
}

nma_ergebnis_t nma_finden(nma_neu_t *neu, const char *ssid, const nma_welt_t *w, nma_arbeit_t *a)
{
    memset(a, 0, sizeof *a);
    const int64_t los = w->ms(w->ctx);
    while (!w->daheim(w->ctx)) {
        if (w->abbruch(w->ctx)) return NMA_FRIST;
        if (w->ms(w->ctx) - los > NMA_HEIM_MS) return NMA_HEIM;
        w->warten(w->ctx, 500);
    }
    w->schritt(w->ctx, NMA_S_FINDET);
    const int64_t ab = w->ms(w->ctx);
    nma_ergebnis_t r = NMA_NICHT_GEFUNDEN;
    while (w->ms(w->ctx) - ab < NMA_FINDEN_MS) {
        if (w->abbruch(w->ctx)) {
            r = NMA_FRIST;
            break;
        }
        char ip[16];
        if (w->finden(w->ctx, (const char(*)[13])neu->mac, ip)) {
            const nma_ergebnis_t p = pruefen(neu, ip, w, a);
            if (p != NMA_DOSE) {
                r = p;
                if (p == NMA_OK) snprintf(neu->ip, sizeof neu->ip, "%s", ip);
                break;
            }
        }
        if (ssid[0] && w->ms(w->ctx) - ab >= NMA_OFFEN_AB_MS && w->offen(w->ctx, ssid)) {
            r = NMA_WIEDER_OFFEN;
            break;
        }
        w->warten(w->ctx, PAUSE_MS);
    }
    nmu_wischen(a, sizeof *a);
    return r;
}

void nma_uebernehmen(const nma_neu_t *neu, nmu_dose_t *d)
{
    memset(d, 0, sizeof *d);
    d->typ = NMU_T_MEROSS;
    snprintf(d->ip, sizeof d->ip, "%s", neu->ip);
    snprintf(d->schluessel, sizeof d->schluessel, "%s", neu->schluessel);
    snprintf(d->kennung, sizeof d->kennung, "%s", neu->uuid);
}

void nma_json(n_json_t *j, const nma_stand_t *s, bool angemeldet)
{
    nj_obj(j);
    nj_ks(j, "zustand", nma_schritt_text(s->schritt));
    nj_ks(j, "fehler", s->schritt == NMA_S_FEHLER ? nma_text(s->ergebnis) : NULL);
    nj_ki(j, "rest_s", s->rest_s);
    nj_kb(j, "vorgemerkt", s->vorgemerkt);
    nj_ks(j, "art", angemeldet ? s->art : "");
    nj_key(j, "netze");
    nj_arr(j);
    for (int i = 0; angemeldet && s->schritt == NMA_S_WAHL && i < s->netze_n; i++) nj_str(j, s->netze[i].ssid);
    nj_arr_ende(j);
    nj_obj_ende(j);
}
