// Seiten des ESP am Display der Originalplatine: Anbindung an Kern und Leitung. Beschreibung in n_anzeige.h.
#include "n_anzeige_intern.h"
#include "n_muehle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "n_regel.h"

// ================================================================== Zeitplan ↔ Kalender (Regeln in n_anzeige_intern.h)
static const char *const ZEIT_VORGABE[2][2] = {{"08:00", "10:00"}, {"14:00", "16:00"}};   // Vorgabe ab Werk

static bool am_display(const np_plan_t *p) { return p->aus[0] && strcmp(p->modus, "aus") != 0; }

static int kennung(const np_plan_t *p) { return strncmp(p->id, "u1-", 3) == 0 ? 1 : strncmp(p->id, "u2-", 3) == 0 ? 2 : 0; }

// Welche Pläne sind Uhrzeit 1 und 2 des Tages d (0–6)? -1 = keiner
static void tagesplaene(const np_plan_t *plan, int n, int d, int out[2])
{
    int a[2] = {-1, -1}, z = 0;
    for (int aktiv = 1; aktiv >= 0; aktiv--)
        for (int i = 0; i < n && z < 2; i++)
            if (plan[i].tage & (2 << d) && am_display(&plan[i]) && plan[i].aktiv == aktiv) a[z++] = i;
    if (z == 1) {
        const int platz = kennung(&plan[a[0]]) == 2;
        out[platz] = a[0];
        out[1 - platz] = -1;
        return;
    }
    if (z == 2) {
        if (a[0] > a[1]) {
            const int t = a[0];
            a[0] = a[1];
            a[1] = t;
        }
        const int k0 = kennung(&plan[a[0]]), k1 = kennung(&plan[a[1]]);
        if ((k0 == 2 && k1 != 2) || (k1 == 1 && k0 != 1)) {
            const int t = a[0];
            a[0] = a[1];
            a[1] = t;
        }
    }
    out[0] = a[0];
    out[1] = a[1];
}

static void uhr_lesen(const char *s, uint8_t *t)   // „HH:MM“, geprüft in np_plaene_pruefen
{
    t[0] = (uint8_t)((s[0] - '0') * 10 + s[1] - '0');
    t[1] = (uint8_t)((s[3] - '0') * 10 + s[4] - '0');
}
static void uhr_schreiben(const uint8_t *t, char *s, size_t max) { snprintf(s, max, "%02u:%02u", t[0] % 24u, t[1] % 60u); }

static void zeit_aus_plan(const np_plan_t *p, int platz, nanz_zeit_t *z)
{
    memset(z, 0, sizeof *z);
    uhr_lesen(p ? p->zeit : ZEIT_VORGABE[platz][0], &z->t[0]);
    uhr_lesen(p ? p->aus : ZEIT_VORGABE[platz][1], &z->t[2]);
    if (!p) return;
    z->an = p->aktiv;
    z->abgesenkt = strcmp(p->modus, "abgesenkt") == 0;
    z->bereit_um = p->bereit_um;
    n_kopieren(z->plan, sizeof z->plan, p->id);
}

void nanz_woche_aus_plaenen(const np_plan_t *plan, int n, nanz_woche_t *w)
{
    for (int d = 0; d < 7; d++) {
        int p[2];
        tagesplaene(plan, n, d, p);
        for (int s = 0; s < 2; s++) zeit_aus_plan(p[s] >= 0 ? &plan[p[s]] : NULL, s, &w->z[d][s]);
    }
}

typedef struct {
    np_plan_t plan[NP_MAX];
    int n;
    int platz[7][2];                   // Plan hinter jeder Uhrzeit, -1 = keiner
    int quelle[7][2];                  // Plan, aus dem eine geänderte Uhrzeit kommt, -1 = keiner
} arbeit_t;

static void verschieben(arbeit_t *a, int ab, int um)
{
    for (int i = 0; i < 14; i++) {
        if (a->platz[i / 2][i % 2] >= ab) a->platz[i / 2][i % 2] += um;
        if (a->quelle[i / 2][i % 2] >= ab) a->quelle[i / 2][i % 2] += um;
    }
}

static void entfernen(arbeit_t *a, int i)
{
    for (int x = 0; x < 14; x++)
        if (a->quelle[x / 2][x % 2] == i) a->quelle[x / 2][x % 2] = -1;
    memmove(&a->plan[i], &a->plan[i + 1], sizeof(np_plan_t) * (size_t)(a->n - i - 1));
    a->n--;
    verschieben(a, i + 1, -1);
}

static void werte_setzen(np_plan_t *p, const nanz_zeit_t *z)
{
    uhr_schreiben(&z->t[0], p->zeit, sizeof p->zeit);
    uhr_schreiben(&z->t[2], p->aus, sizeof p->aus);
    n_kopieren(p->modus, sizeof p->modus, z->abgesenkt ? "abgesenkt" : "bereit");
    p->bereit_um = z->bereit_um;
    p->aktiv = z->an;
}

// Nimmt der Plan i den Tag d als Uhrzeit s auf, ohne dass die andere Uhrzeit verrutscht?
static bool passt(arbeit_t *a, int i, int d, int s)
{
    int p[2];
    a->plan[i].tage |= (uint8_t)(2 << d);
    tagesplaene(a->plan, a->n, d, p);
    if (p[s] == i && p[1 - s] == a->platz[d][1 - s]) {
        a->platz[d][s] = i;
        return true;
    }
    a->plan[i].tage &= (uint8_t)~(2 << d);
    return false;
}

// Uhrzeit s am Tag d anlegen. alt = Pläne vor dem Speichern, für den Namen
static bool anlegen(arbeit_t *a, int d, int s, const nanz_zeit_t *z, const np_plan_t *alt, int alt_n)
{
    nanz_zeit_t v;
    for (int i = 0; i < a->n; i++) {        // ein gleicher Plan ist schon da
        const np_plan_t *p = &a->plan[i];
        if (!p->tage || p->tage & (2 << d) || !am_display(p)) continue;
        zeit_aus_plan(p, s, &v);
        if (nanz_zeit_gleich(&v, z) && passt(a, i, d, s)) return true;
    }
    const int q = a->quelle[d][s];
    if (q >= 0 && a->plan[q].tage == 0) {   // der eigene Plan gehörte nur zu diesem Tag: an Ort und Stelle
        werte_setzen(&a->plan[q], z);
        if (passt(a, q, d, s)) return true;
    }
    for (int i = 0; a->n == NP_MAX && i < a->n; i++)
        if (a->plan[i].tage == 0) entfernen(a, i);
    if (a->n == NP_MAX) return false;
    const int o = a->platz[d][1 - s], hier = s == 0 && o >= 0 ? o : a->n;
    memmove(&a->plan[hier + 1], &a->plan[hier], sizeof(np_plan_t) * (size_t)(a->n - hier));
    a->n++;
    verschieben(a, hier, 1);
    np_plan_t *p = &a->plan[hier];
    memset(p, 0, sizeof *p);
    for (int nr = 1, belegt = 1; belegt; nr++) {
        char id[sizeof p->id];
        snprintf(id, sizeof id, "u%d-%d", s + 1, nr);
        belegt = 0;
        for (int i = 0; i < a->n; i++) belegt |= strcmp(a->plan[i].id, id) == 0;
        if (!belegt) n_kopieren(p->id, sizeof p->id, id);
    }
    snprintf(p->name, sizeof p->name, "Uhrzeit %d", s + 1);
    for (int i = 0; i < alt_n; i++)
        if (z->plan[0] && strcmp(alt[i].id, z->plan) == 0) n_kopieren(p->name, sizeof p->name, alt[i].name);
    werte_setzen(p, z);
    p->tage = (uint8_t)(2 << d);
    a->platz[d][s] = hier;
    return true;
}

static bool aendern(arbeit_t *a, const np_plan_t *alt, int alt_n, const nanz_woche_t *w)
{
    nanz_woche_t ist;
    bool neu[7][2];
    nanz_woche_aus_plaenen(alt, alt_n, &ist);
    // Erst alle geänderten Uhrzeiten aus ihren Plänen nehmen: Was dabei frei wird, lässt sich wiederverwenden
    for (int d = 0; d < 7; d++) {
        tagesplaene(alt, alt_n, d, a->platz[d]);
        for (int s = 0; s < 2; s++) {
            neu[d][s] = !nanz_zeit_gleich(&ist.z[d][s], &w->z[d][s]);
            a->quelle[d][s] = neu[d][s] ? a->platz[d][s] : -1;
            if (!neu[d][s]) continue;
            if (a->platz[d][s] >= 0) a->plan[a->platz[d][s]].tage &= (uint8_t)~(2 << d);
            a->platz[d][s] = -1;
        }
    }
    for (int d = 0; d < 7; d++) {
        if (!neu[d][0] && !neu[d][1]) continue;
        for (int s = 0; s < 2; s++) {
            const nanz_zeit_t *z = &w->z[d][s];
            nanz_zeit_t leer;
            zeit_aus_plan(NULL, s, &leer);
            if (!neu[d][s] || nanz_zeit_gleich(z, &leer)) continue;   // aus mit Rockets Vorgabe: kein Plan nötig
            if (!anlegen(a, d, s, z, alt, alt_n) && z->an) return false;   // Ausschalten geht auch bei voller Liste
        }
        // Ohne Uhrzeit 1 rückte ein Plan ohne Kennung vor: Dann hält ein ausgeschalteter den Platz frei
        int p[2];
        tagesplaene(a->plan, a->n, d, p);
        if (a->platz[d][0] < 0 && a->platz[d][1] >= 0 && p[0] == a->platz[d][1]) (void)anlegen(a, d, 0, &w->z[d][0], alt, alt_n);
    }
    for (int i = a->n - 1; i >= 0; i--)
        if (a->plan[i].tage == 0) entfernen(a, i);
    return true;
}

bool nanz_plaene_aus_woche(np_plan_t *plan, uint8_t *n, const nanz_woche_t *w)
{
    arbeit_t *a = calloc(1, sizeof *a);     // 4 KB, zu viel für den Stapel der Leitung
    if (!a) return false;
    memcpy(a->plan, plan, sizeof(np_plan_t) * *n);
    a->n = *n;
    const bool ok = aendern(a, plan, *n, w);
    if (ok) {
        memcpy(plan, a->plan, sizeof(np_plan_t) * (size_t)a->n);
        *n = (uint8_t)a->n;
    }
    free(a);
    return ok;
}

// ================================================================== Anbindung
#define INFO_MS 1000                   // Systemdaten (WLAN, Hotspot, Uhrzeit) so oft holen

struct nanz_kern {
    nanz_t n;
    n_kern_t *k;
    n_regel_t *r;
    int64_t info_ms, licht_ms, jetzt_ms;
    bool wlan, ntp_ok, hotspot;
    uint8_t ip[4], balken;
    uint16_t kennung;
    char fw[16];
    uint32_t ereignisse;               // so weit gelesen
    uint8_t fehler;                    // zuletzt aufgetreten, seit dem Start des ESP
    int64_t fehler_ms;                 // Laufzeit
    bool update;
    void *muehle_ctx;
    uint8_t (*muehle_stand)(void *ctx);
    void (*muehle_schalten)(void *ctx);
    // Vorbrühen: Gewünschtes steht sofort in der Lage, geschrieben wird je Wert ein Auftrag nach dem anderen
    struct {
        bool offen;                    // die Hauptplatine hat ziel noch nicht bestätigt
        int32_t ziel, gesendet;
        uint32_t job;                  // 0 = keiner unterwegs
        uint8_t falsch;                // Antworten in Folge mit einem anderen Wert als dem gesendeten
    } vorbr[NANZ_V_ANZAHL];
};

static bool eigene_software(const nanz_kern_t *a)
{
    return n_regel_geraet(a->r) == RR_G_ORIGINALPLATINE && n_regel_verbunden(a->r) && a->r->hallo_da && a->r->status_da;
}

static bool cb_senden(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n) { return n_regel_roh(((nanz_kern_t *)ctx)->r, typ, nutz, n); }

static void info_holen(nanz_kern_t *a)
{
    n_system_info_t si;
    memset(&si, 0, sizeof si);
    si.heap_frei = si.psram_frei = si.heap_min = si.start_stapel_frei = -1;
    si.ntp_letzte_ms = N_KEINE;
    if (a->k->pf.system_info) a->k->pf.system_info(a->k->pf.ctx, &si);
    unsigned b[4];
    a->wlan = si.wlan_ssid && si.wlan_ip && sscanf(si.wlan_ip, "%3u.%3u.%3u.%3u", &b[0], &b[1], &b[2], &b[3]) == 4;
    for (int i = 0; i < 4 && a->wlan; i++) a->ip[i] = (uint8_t)b[i];
    // Grenzen wie im Webinterface (web/seiten/wlan.js: −60 und −72 dBm), die vierte Stufe im selben Abstand
    a->balken = si.wlan_rssi >= -60 ? 4 : si.wlan_rssi >= -72 ? 3 : si.wlan_rssi >= -84 ? 2 : 1;
    a->hotspot = si.hotspot;
    a->kennung = si.hotspot_kennung;
    a->ntp_ok = si.ntp_ok;
    const char *fw = si.fw ? si.fw : FW_N;
    n_kopieren(a->fw, sizeof a->fw, strncmp(fw, "n-", 2) == 0 ? fw + 2 : fw);
}

static void cb_wlan_oeffnen(void *ctx) { n_kern_wlan_oeffnen(((nanz_kern_t *)ctx)->k); }

// Derselbe Weg wie „Kopplung starten“ in der App
static bool cb_kopplung_starten(void *ctx)
{
    static const char koerper[] = "{\"aktion\":\"kopplung_starten\"}";
    n_json_t j;
    nj_init(&j, 4096);
    const int status = n_kern_api(((nanz_kern_t *)ctx)->k, "POST", "/api/v1/matter", NULL, koerper, sizeof koerper - 1, "display", &j);
    nj_frei(&j);
    return status == 200;
}

// Regeln der Seiten 31–34, in der Reihenfolge von nanz_regel_t. Schalter [an, aus], led.standby [aus, an, blinkt]
static const char *const REGEL_ID[NANZ_R_ANZAHL] = {
    "anzeige.nacht_von", "anzeige.nacht_bis", "anzeige.helligkeit_tag", "anzeige.helligkeit_nacht", "anzeige.helligkeit_standby",
    "mini.an", "mini.timer", "mini.heizen", "mini.pumpe", "mini.bereit", "mini.halten_s", "mini.helligkeit_tag", "mini.helligkeit_nacht",
    "led.an", "led.standby", "led.aufheizen", "led.fehler"};
static const char *const LED_STANDBY[] = {"aus", "an", "blinkt"};

typedef enum { RA_UHR, RA_ZAHL, RA_SCHALTER, RA_WAHL } regel_art_t;
static regel_art_t regel_art(nanz_regel_t r)
{
    if (r <= NANZ_R_NACHT_BIS) return RA_UHR;
    if (r == NANZ_R_LED_STANDBY) return RA_WAHL;
    return (r >= NANZ_R_MINI_AN && r <= NANZ_R_MINI_BEREIT) || r >= NANZ_R_LED_AN ? RA_SCHALTER : RA_ZAHL;
}

static uint16_t regel_lesen(const n_kern_t *k, nanz_regel_t r)
{
    const char *t = nk_regel_text(k, REGEL_ID[r], "");
    switch (regel_art(r)) {
    case RA_UHR: {
        uint8_t u[2] = {0, 0};
        if (strlen(t) == 5) uhr_lesen(t, u);
        return (uint16_t)((u[0] % 24) * 60 + u[1] % 60);
    }
    case RA_SCHALTER: return strcmp(t, "an") == 0;
    case RA_WAHL: return strcmp(t, "blinkt") == 0 ? 3 : strcmp(t, "an") == 0 ? 2 : 1;
    default: {
        const double v = nk_regel_zahl(k, REGEL_ID[r], 0);
        return v > 0 && v <= 100 ? (uint16_t)(v + 0.5) : 0;
    }
    }
}

static uint8_t licht_stufe(const n_kern_t *k, nanz_regel_t r)   // Prozent → 1 … 63
{
    const int v = (regel_lesen(k, r) * RR_LICHT_VOLL + 50) / 100;
    return (uint8_t)(v < 1 ? 1 : v);
}

static bool regel_an(const n_kern_t *k, nanz_regel_t r) { return regel_lesen(k, r) == 1; }

// 0 sperrt die Status-LED, die Regeln led.* werden trotzdem gespeichert. Frei seit 24.12.2026: Mit Rockets Software leuchtete sie
// dauernd, die Pumpe kann also nicht an diesem Ausgang hängen (docs/originalplatine/pins.md)
#ifndef N_LED_FREI
#define N_LED_FREI 1
#endif

// Status-LED nach Lage. Ein Fehler geht vor dem Standby
static uint8_t led_von(const nanz_kern_t *a)
{
    const n_kern_t *k = a->k;
    const rr_status_t *s = &a->r->status;
    if (!N_LED_FREI || !regel_an(k, NANZ_R_LED_AN)) return RR_LED_AUS;
    if ((s->fehler_verriegelt || s->zustand == RR_Z_FEHLER) && regel_an(k, NANZ_R_LED_FEHLER)) return RR_LED_SCHNELL;
    if (s->zustand == RR_Z_STANDBY) {
        static const uint8_t JE_WAHL[] = {RR_LED_AUS, RR_LED_AN, RR_LED_RUHIG};
        return JE_WAHL[regel_lesen(k, NANZ_R_LED_STANDBY) - 1];
    }
    // Durchwärmen zählt zum Aufheizen, wie die Bohne am kleinen Display (n_mini.c)
    const bool heizt = !nk_kuehlt(k) && (s->zustand == RR_Z_AUFHEIZEN || s->zustand == RR_Z_FUELLEN ||
                                         (s->zustand == RR_Z_BEREIT && !nk_durchgewaermt(k)));
    return heizt && regel_an(k, NANZ_R_LED_AUFHEIZEN) ? RR_LED_BLINKT : RR_LED_AN;
}

static bool fahrenheit(const n_kern_t *k) { return !strcmp(nk_regel_text(k, "anzeige.temperatur", "C"), "F"); }

static int32_t licht_arg(const nanz_kern_t *a)
{
    const n_kern_t *k = a->k;
    const bool nacht = nk_nacht(k, k->ms > UHR_GESTELLT);
    return licht_stufe(k, nacht ? NANZ_R_HELL_NACHT : NANZ_R_HELL_TAG) | licht_stufe(k, NANZ_R_HELL_STANDBY) << 8 |
           (int32_t)led_von(a) << 16 | (int32_t)(fahrenheit(k) ? RR_EINHEIT_F : RR_EINHEIT_C) << 24;
}

// ------------------------------------------------------------------ Wartung (Seiten 35 und 36)
// Reihenfolge der Zeilen auf Seite 35, Arten wie protokoll.yaml › wartung
static const char *const WARTUNG_ART[NANZ_WARTUNGEN] = {"rueckspuelen", "filter", "entkalken"};

static void wartung_lage(const n_kern_t *k, nanz_lage_t *l)
{
    for (int z = 0; z < NANZ_WARTUNGEN; z++) {
        l->wartung[z].seit = -1;
        for (int i = 0; k->w_gerechnet && i < k->v.n_wartung; i++) {
            const nau_wartung_t *s = &k->w[i];
            if (strcmp(k->v.wartung[i].art, WARTUNG_ART[z])) continue;
            // Filter und Entkalken zeigt die Seite in vollen Monaten, das Intervall ist schon in Monaten
            const int64_t seit = s->seit == N_KEINE || k->v.wartung[i].bezuege ? s->seit : nau_monate_voll(s->ms, k->ms);
            l->wartung[z].seit = seit == N_KEINE ? -1 : seit > 99999 ? 99999 : (int32_t)seit;
            l->wartung[z].faellig = s->faellig == 1;
            if (s->intervall > 0) l->wartung[z].intervall = s->intervall;
        }
    }
}

static const uint16_t VORBR[NANZ_V_ANZAHL] = {RR_E_VORBRUEHEN_AN, RR_E_VORBRUEHEN_MS, RR_E_VORBRUEHEN_PAUSE};

// Hauptplatinen vor 1.12 melden min == max == 0: Dann kann sie es nicht
static void vorbr_lage(const nanz_kern_t *a, nanz_lage_t *l)
{
    bool kann = l->verbunden;
    for (int i = 0; i < NANZ_V_ANZAHL && kann; i++) {
        const nrg_einst_t *e = n_regel_einst(a->r, VORBR[i]);
        kann = e && e->max > e->min;
        if (!kann) break;
        l->vorbr.wert[i] = a->vorbr[i].offen ? a->vorbr[i].ziel : e->wert;
        l->vorbr.min[i] = e->min;
        l->vorbr.max[i] = e->max;
    }
    l->vorbr.kann = kann;
}

static void cb_lage(void *ctx, nanz_lage_t *l)
{
    nanz_kern_t *a = ctx;
    const rr_status_t *s = &a->r->status;
    l->verbunden = eigene_software(a);
    l->display = l->verbunden && s->flags & RR_FL_ANZEIGE;
    l->kalender = a->k->plaene_aktiv;
    l->wlan = a->wlan;
    memcpy(l->ip, a->ip, sizeof l->ip);
    l->balken = a->balken;
    l->hotspot = a->hotspot;
    l->kennung = a->kennung;
    l->fw_platine = a->r->hallo_da ? a->r->hallo.fw_version : 0;
    n_kopieren(l->fw_esp, sizeof l->fw_esp, a->fw);
    l->update = a->update;
    l->muehle = a->muehle_stand ? a->muehle_stand(a->muehle_ctx) : 0;
    nmu_regeln_t mr;
    nmu_kern_regeln(a->k, &mr);
    l->muehle_einschalten = (uint8_t)(mr.einschalten + 1);
    l->muehle_min = mr.durchwaermen_min;
    const char *zustand = a->k->l.zustand, *phase = a->k->l.phase;
    if (zustand && (!strcmp(zustand, "standby") || !strcmp(zustand, "eco") || !strcmp(zustand, "fehler") || !strcmp(zustand, "aus"))) {
        l->durch = 1;
    } else if (zustand && phase && strcmp(zustand, "start")) {
        if (!strcmp(phase, "gruppe") && a->k->l.rest_s != INT32_MIN) {
            l->durch = 2;
            l->durch_s = (uint16_t)(a->k->l.rest_s < 0 ? 0 : a->k->l.rest_s);
        } else if (!strcmp(phase, "aufheizen")) {
            const bool geschaetzt = a->k->l.noch_min && a->k->l.rest_s != INT32_MIN;
            l->durch = geschaetzt ? 4 : 5;
            l->durch_s = geschaetzt ? a->k->l.noch_min : 0;
        } else {
            l->durch = !strcmp(phase, "bereit") ? 3 : 0;
        }
    }
    l->muehle_standby = mr.aus_mit_standby;
    l->matter = a->k->v.matter && a->k->kopplungsdaten;
    if (l->matter && !nm_manueller_code(a->k->diskriminator, a->k->passcode, l->code)) l->code[0] = 0;
    if (l->hotspot && !n_kern_wlan_schluessel(a->k, l->schluessel, sizeof l->schluessel)) l->schluessel[0] = 0;
    for (int i = 0; i < NANZ_R_ANZAHL; i++) l->regel[i] = regel_lesen(a->k, (nanz_regel_t)i);
    l->bezug = l->verbunden && s->zustand == RR_Z_BEZUG;
    l->vorbr_ms = 0;
    if (l->verbunden && n_regel_vorbrueht(a->r)) {
        const nrg_einst_t *vm = n_regel_einst(a->r, RR_E_VORBRUEHEN_MS), *vp = n_regel_einst(a->r, RR_E_VORBRUEHEN_PAUSE);
        if (vm && vp) l->vorbr_ms = (uint16_t)(vm->wert + vp->wert);
    }
    wartung_lage(a->k, l);
    vorbr_lage(a, l);
    if (a->fehler) {
        l->fehler = a->fehler;
        if (a->ntp_ok) {
            struct tm tm;
            nz_lokal(a->k->ms - (a->jetzt_ms - a->fehler_ms), &tm);
            l->fehler_zeit = true;
            l->tag = (uint8_t)tm.tm_mday;
            l->monat = (uint8_t)(tm.tm_mon + 1);
            l->stunde = (uint8_t)tm.tm_hour;
            l->minute = (uint8_t)tm.tm_min;
        }
        return;
    }
    // Der ESP kam erst nach dem Fehler: Was noch ansteht, ist bekannt, die Zeit nicht
    const uint32_t steht = s->fehler_aktiv | s->fehler_verriegelt;
    for (uint8_t i = 1; i < 32 && !l->fehler; i++)
        if (steht & (1u << i)) l->fehler = i;
}

static void cb_woche_lesen(void *ctx, nanz_woche_t *w)
{
    const n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    nanz_woche_aus_plaenen(k->plan, k->n_plaene, w);
}

static bool cb_woche_schreiben(void *ctx, const nanz_woche_t *w)
{
    n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    char t[96];
    if (!nanz_plaene_aus_woche(k->plan, &k->n_plaene, w)) {
        snprintf(t, sizeof t, "Zeitplan am Display nicht gespeichert: höchstens %d Pläne", NP_MAX);
        nk_journal(k, "plaene", t);
        return false;
    }
    nk_einstellungen_speichern(k);
    snprintf(t, sizeof t, "Pläne am Display gespeichert (%d)", k->n_plaene);
    nk_journal(k, "plaene", t);
    return true;
}

static void cb_kalender(void *ctx, bool an)
{
    n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    char grund[240];
    const char *code = NULL;
    const na_eintrag_t *e = NULL;
    const n_wert_t wert = nw_bool(an);
    (void)nk_absicht(k, "zeitplan_aktiv", &wert, "lokal", grund, sizeof grund, &code, &e);   // Ablehnung steht im Journal
}

static void cb_muehle(void *ctx)
{
    nanz_kern_t *a = ctx;
    if (a->muehle_schalten) a->muehle_schalten(a->muehle_ctx);
}

// Derselbe Weg wie „Erledigt“ in der App
static void cb_wartung_erledigt(void *ctx, int zeile)
{
    n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    char grund[240];
    const char *code = NULL;
    const na_eintrag_t *e = NULL;
    if (zeile < 0 || zeile >= NANZ_WARTUNGEN) return;
    const n_wert_t wert = nw_text(WARTUNG_ART[zeile]);
    (void)nk_absicht(k, "wartung_erledigt", &wert, "lokal", grund, sizeof grund, &code, &e);   // Ablehnung steht im Journal
}

static void cb_reinigung(void *ctx, bool an) { ((nanz_kern_t *)ctx)->k->l.reinigung_an = an; }

// Derselbe Weg wie die Regeln der App (Prüfung, Speichern, Journal). Im sicheren Modus wie dort abgelehnt
static void regeln_setzen(nanz_kern_t *a, const char *koerper)
{
    n_json_t j;
    nj_init(&j, 4096);
    n_kern_api(a->k, "PUT", "/api/v1/regeln", NULL, koerper, strlen(koerper), "display", &j);
    nj_frei(&j);
}

// Tasten 160–164
static void cb_vorbruehen(void *ctx, nanz_vorbr_t was, int32_t wert)
{
    nanz_kern_t *a = ctx;
    if ((unsigned)was >= NANZ_V_ANZAHL) return;
    a->vorbr[was].ziel = wert;
    a->vorbr[was].offen = true;
    a->vorbr[was].falsch = 0;
}

// Geschrieben wird wie über PUT /api/v1/regel/einstellungen/<name>, mit dessen Prüfungen (Grenzen, Sendefreigabe, Verbindung).
// Abgelehnt oder ohne Antwort: Die Seite zeigt wieder den Stand der Hauptplatine
static void vorbr_takt(nanz_kern_t *a)
{
    for (int i = 0; i < NANZ_V_ANZAHL; i++) {
        if (!a->vorbr[i].offen) continue;
        if (a->vorbr[i].job) {
            const nrg_job_t *j = n_regel_job(a->r, a->vorbr[i].job);
            if (j && j->stand != NRG_J_FERTIG) continue;
            a->vorbr[i].job = 0;
            // n_regel ordnet die Antwort nur dem Schlüssel zu: Eine verspätete auf den vorigen Wert kann diesen Auftrag beenden.
            // Dann noch einmal senden, höchstens dreimal
            const bool alt = j && j->ergebnis == RR_OK && j->wert != a->vorbr[i].gesendet && ++a->vorbr[i].falsch <= 3;
            if (!alt && (!j || j->ergebnis != RR_OK || a->vorbr[i].gesendet == a->vorbr[i].ziel)) {
                a->vorbr[i].offen = false;
                continue;
            }
        }
        char pfad[64], koerper[32];
        snprintf(pfad, sizeof pfad, "/api/v1/regel/einstellungen/%s", rr_einst_info(VORBR[i])->name);
        snprintf(koerper, sizeof koerper, "{\"wert\":%ld}", (long)a->vorbr[i].ziel);
        n_json_t j;
        nj_init(&j, 512);
        const bool angenommen = n_kern_api(a->k, "PUT", pfad, NULL, koerper, strlen(koerper), "display", &j) == 202;
        nj_frei(&j);
        a->vorbr[i].offen = angenommen;
        a->vorbr[i].gesendet = a->vorbr[i].ziel;
        a->vorbr[i].job = angenommen ? a->k->regel_job : 0;
    }
}

// Tasten 115–141
static void cb_regel(void *ctx, nanz_regel_t regel, int wert)
{
    char k[64];
    if ((int)regel < 0 || regel >= NANZ_R_ANZAHL) return;
    switch (regel_art(regel)) {
    case RA_UHR: snprintf(k, sizeof k, "{\"%s\":\"%02d:%02d\"}", REGEL_ID[regel], wert / 60 % 24, wert % 60); break;
    case RA_SCHALTER: snprintf(k, sizeof k, "{\"%s\":\"%s\"}", REGEL_ID[regel], wert ? "an" : "aus"); break;
    case RA_WAHL:
        if (wert < 1 || wert > 3) return;
        snprintf(k, sizeof k, "{\"%s\":\"%s\"}", REGEL_ID[regel], LED_STANDBY[wert - 1]);
        break;
    default: snprintf(k, sizeof k, "{\"%s\":%d}", REGEL_ID[regel], wert); break;
    }
    regeln_setzen(ctx, k);
}

// Taste 7 „°C °F“: Der Kern der Hauptplatine hat schon umgeschaltet, hier wird die Wahl gespeichert
static void cb_einheit(void *ctx)
{
    nanz_kern_t *a = ctx;
    regeln_setzen(a, fahrenheit(a->k) ? "{\"anzeige.temperatur\":\"C\"}" : "{\"anzeige.temperatur\":\"F\"}");
}

// Tasten 105–110
static void cb_muehle_regel(void *ctx, nanz_muehle_regel_t regel, int wert)
{
    nanz_kern_t *a = ctx;
    char k[64];
    if (regel == NANZ_M_DURCHWAERMEN) snprintf(k, sizeof k, "{\"bereitschaft.n_min\":%d}", wert);
    else if (regel == NANZ_M_STANDBY) snprintf(k, sizeof k, "{\"muehle.aus_mit_standby\":\"%s\"}", wert ? "an" : "aus");
    else snprintf(k, sizeof k, "{\"muehle.einschalten\":\"%s\"}", nmu_einschalten_text((nmu_einschalten_t)(wert - 1)));
    regeln_setzen(a, k);
}

static void zusatz(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)
{
    nanz_empfang(&((nanz_kern_t *)ctx)->n, typ, nutz, n, ms);
}

nanz_kern_t *nanz_kern_neu(n_kern_t *k, n_regel_t *r)
{
    static const nanz_anbindung_t anb = {NULL, cb_senden, cb_lage, cb_woche_lesen, cb_woche_schreiben, cb_kalender, cb_muehle, cb_muehle_regel,
                                        cb_regel, cb_wlan_oeffnen, cb_kopplung_starten, cb_wartung_erledigt, cb_reinigung, cb_einheit,
                                        cb_vorbruehen};
    nanz_kern_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->k = k;
    a->r = r;
    a->info_ms = a->licht_ms = INT64_MIN / 2;
    a->ereignisse = r->ereignis_n;
    nanz_init(&a->n, &anb);
    a->n.a.ctx = a;
    if (!n_regel_zusatz(r, zusatz, a)) {
        free(a);
        return NULL;
    }
    return a;
}

void nanz_kern_takt(nanz_kern_t *a, int64_t ms)
{
    if (!a) return;
    a->jetzt_ms = ms;
    while (a->ereignisse < a->r->ereignis_n) {
        const nrg_ereignis_t *e = n_regel_ereignis(a->r, ++a->ereignisse);   // NULL = schon verdrängt
        if (!e || e->e.art != RR_EV_FEHLER || !e->e.b || e->e.a <= 0 || e->e.a >= 32) continue;
        a->fehler = (uint8_t)e->e.a;
        a->fehler_ms = e->ms;
    }
    n_regel_kalender(a->r, a->k->plaene_aktiv);   // n_regel sendet es nur an die eigene Software der Originalplatine
    if (eigene_software(a) && ms - a->info_ms >= INFO_MS) {
        a->info_ms = ms;
        info_holen(a);
    }
    // Erst mit einem STATUS: sonst ginge zuerst ein Wert aus der leeren Lage hinaus
    if (eigene_software(a) && ms - a->licht_ms >= NANZ_LAGE_MS) {
        a->licht_ms = ms;
        n_regel_licht(a->r, licht_arg(a));
    }
    vorbr_takt(a);
    nanz_takt(&a->n, ms);
}

void nanz_kern_update(nanz_kern_t *a, bool neuer)
{
    if (a) a->update = neuer;
}

void nanz_kern_muehle(nanz_kern_t *a, void *ctx, uint8_t (*stand)(void *ctx), void (*schalten)(void *ctx))
{
    if (!a) return;
    a->muehle_ctx = ctx;
    a->muehle_stand = stand;
    a->muehle_schalten = schalten;
}

void nanz_kern_frei(nanz_kern_t *a) { free(a); }
