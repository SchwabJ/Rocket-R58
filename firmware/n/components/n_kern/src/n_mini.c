// Siehe include/n_mini.h
#include "n_mini.h"
#include "n_api_flash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_intern.h"
#include "cJSON.h"
#include "n_regel.h"
#include "n_sprache.h"
#include "st_protokoll.h"
#include "st_sender.h"
#include "st_symbole.h"

#define ABSTAND_MS 200         // Ein Rahmen dauert rund 120 ms: Die Hauptplatine nimmt je Takt von 10 ms ein Byte
#define SPAETESTENS_MS 1000    // auch ohne Änderung; nach 2 s Ruhe meldet das Display „Keine Daten“
#define SPRACHE_MS 5000        // so oft die Sprache der Wörter, denn das Display merkt sie sich nicht
#define QUITTUNG_US 12000      // Steht die Quittung hinter einem STATUS an, kommt sie später als der nächste Takt: nicht darauf warten.
                               // Gezählt ab dem Ende des Bytes auf der Leitung, sonst lägen im selben Takt der Hauptplatine zwei
#define ARBEIT_US 3000         // Update: So kurz nach einem Byte ist noch Zeit für anderes, die Quittung kommt frühestens zum nächsten Takt
#define RUNDEN 2               // Was in der ersten verloren geht, bringt die zweite
#define UPDATE_HOECHSTENS_MS (20 * 60000)   // üblich sind 6 min. Danach endet der Flashmodus in jedem Fall, sonst käme die App nie wieder
#define LEITUNG_WEG_MS 10000   // so lange darf die Hauptplatine beim Update schweigen
#define DREHUNG 1              // So sitzt das Glas in der R58 (ST_EINBAU in firmware/shot_timer/kern/st_logik.h)
#define NACHLEUCHTEN_MS 5500   // So lange zeigt das Display ein Heizsymbol weiter (ST_HEIZT_DS in st_logik.h), samt Übertragung
#define HEIZSYMBOLE (ST_L_KAFFEE | ST_L_DAMPF)
#define ZEIT_WEG_MS 2200       // So lange nach einem Bezug mindestens die echte Dauer: Bis dahin kam ein Rahmen an, oder das Display hat den
                               // Bezug mangels Daten beendet (ST_STILLE_DS). Eine Restzeit davor hielte Version 5 für die Bezugszeit
#define VORLAUF_MS 400         // Bei 1 oder 2 s Haltezeit so viel vor ihrem Ende, damit der Rahmen rechtzeitig da ist

enum { L_RUHT, L_LAEUFT, L_STOPP, L_FERTIG };   // STOPP: Abbruch verlangt. FERTIG: alles hinaus oder aufgegeben
static int lies(const int *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void setze(int *p, int v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
// Wechselt nur, wenn noch „von“ gilt: Abbruch (unter der Sperre) und letztes Byte (ohne sie) können sich treffen
static bool wechsle(int *p, int von, int nach) { return __atomic_compare_exchange_n(p, &von, nach, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE); }

struct nmi {
    n_kern_t *k;
    n_regel_t *r;
    uint8_t rahmen[ST_LAENGE], n;  // n = nächstes Byte, ST_LAENGE = alles hinaus
    uint8_t alt[ST_LAENGE];
    bool offen;                    // letztes Byte noch nicht quittiert
    uint8_t folge;                 // seine Nummer
    int64_t byte_us, rahmen_ms;    // Ende des letzten Bytes auf der Leitung, Anfang des letzten Rahmens
    st_symbole_t symbole;          // was als „läuft gerade“ gilt, entscheidet die Regel des Shot-Timers
    uint32_t status_n;
    uint8_t laeuft;
    bool bohne;                    // Die Bohne durfte schon kommen, gilt bis die Maschine nicht mehr durchgewärmt ist
    bool vorwaermt;                // Durchwärmzeit lief zuletzt, gilt bis zur Bohne oder zum Rückfall
    int64_t heiz_ms;               // zuletzt ein Heizsymbol gesendet, 0 = nie
    bool im_bezug;
    int64_t bezug_ende_ms;
    int sprache;                   // zuletzt gesendet
    int64_t sprache_ms;            // wann, 0 = noch nie
    // Update
    const uint8_t *datei;          // NULL = keine
    uint32_t datei_n;
    int64_t start_ms;              // Anfang des Updates
    int64_t weg_ms;                // seit wann die Hauptplatine schweigt, 0 = da
    enum { U_NIE, U_LAEUFT, U_GESENDET, U_ABGEBROCHEN } update;
    int lauf;                      // L_*, nur über lies() und setze()
    int tor;                       // 1 = die Leitung ist frei für das Update, ebenso
    // Ab hier gehört alles nmi_schnell(), solange lauf nicht L_RUHT ist
    st_blind_t blind;
    int16_t wartet;                // schon abgeholt, aber noch nicht gesendet; -1 = nichts
    rr_empfang_t emp;              // sucht nur die Quittungen
    bool u_offen;
    uint8_t u_folge;
    int64_t u_us;                  // Ende des letzten Bytes auf der Leitung
    int64_t raus_us;               // wann das letzte Byte hinausging
    int pause_ms, kern_ms;         // längste Pause mitten in einem Paket, längste Zeit beim Kern. Nur zur Ansicht, ebenfalls über lies()
};

static bool an(const n_kern_t *k, const char *id) { return strcmp(nk_regel_text(k, id, "an"), "aus") != 0; }

static uint8_t zahl(const n_kern_t *k, const char *id, int standard, int max)
{
    const double v = nk_regel_zahl(k, id, standard);
    return v >= 0 && v <= max ? (uint8_t)(v + 0.5) : (uint8_t)standard;
}

static uint8_t lage_aus(uint8_t zustand)
{
    switch (zustand) {
    case RR_Z_FUELLEN:
    case RR_Z_AUFHEIZEN: return ST_HEIZT;
    case RR_Z_BEREIT: return ST_BEREIT;
    case RR_Z_BEZUG: return ST_BEZUG;
    case RR_Z_SPUELEN: return ST_SPUELT;
    case RR_Z_ENTKALKEN: return ST_ENTKALKT;
    case RR_Z_EINRICHTUNG:
    case RR_Z_SERVICE: return ST_SERVICE;
    case RR_Z_FEHLER: return ST_FEHLER;
    default: return ST_DUNKEL;     // Start, Selbsttest, Standby, ECO
    }
}

static void status(nmi_t *m, int64_t ms)
{
    const rr_status_t *s = &m->r->status;
    const st_maschine_t w = {.t_kaffee = s->t_kaffee, .t_dampf = s->t_dampf, .soll_kaffee = s->soll_kaffee, .soll_dampf = s->soll_dampf,
                             .stell_kaffee = s->stell_kaffee, .stell_dampf = s->stell_dampf, .pumpe = s->ausgaenge & 1u << RR_A_PUMPE,
                             .fuellt = s->ausgaenge & 1u << RR_A_FUELLVENTIL || s->zustand == RR_Z_FUELLEN, .bezug = s->zustand == RR_Z_BEZUG,
                             .heizt_auf = s->zustand == RR_Z_AUFHEIZEN,
                             .durchgewaermt = nk_durchgewaermt(m->k)};
    _Static_assert(RR_T_UNGUELTIG == INT16_MIN, "gleiches Zeichen für „kein Messwert“");
    m->laeuft = st_symbole(&m->symbole, &w, (uint32_t)ms);
}

// Vorwärmen statt „Heizt“: Die Kessel haben ihr Soll, die Durchwärmzeit läuft noch (Phase „gruppe“). Allein der Kern entscheidet, auch über den
// Rückfall, dass ein Kessel kurz nachheizt, ändert nichts. Wartet die Bohne danach noch auf das letzte Heizsymbol, bleibt es dabei, mit 0:00
static uint16_t dauer(const nmi_t *m, const st_rahmen_t *a, int64_t ms)
{
    const int32_t rest = m->k->l.rest_s;
    if (a->lage != ST_HEIZT) return a->dauer_ds;
    // Danach schon, während die letzte Zeit noch steht: Sonst käme zwischen ihr und dem Vorwärmen kurz „Heizt“
    const int echt_ms = a->halten_s < 3 ? a->halten_s * 1000 - VORLAUF_MS : ZEIT_WEG_MS;
    const bool eben_bezug = a->halten_s && m->bezug_ende_ms && ms - m->bezug_ende_ms < echt_ms;
    if (!m->vorwaermt || eben_bezug) return a->dauer_ds < ST_REST ? a->dauer_ds : ST_REST - 1u;
    if (rest == INT32_MIN || rest > (int32_t)ST_REST_MAX) return ST_REST | ST_REST_UNBEKANNT;
    return (uint16_t)(ST_REST | (rest > 0 ? (unsigned)rest : 0u));
}

static void stand(nmi_t *m, int64_t ms, st_rahmen_t *a)
{
    const n_kern_t *k = m->k;
    const rr_status_t *s = &m->r->status;
    memset(a, 0, sizeof *a);
    a->drehung = DREHUNG;
    a->halten_s = zahl(k, "mini.halten_s", 20, 60);
    a->helligkeit = nk_nacht(k, k->ms > UHR_GESTELLT) ? zahl(k, "mini.helligkeit_nacht", 30, 100) : zahl(k, "mini.helligkeit_tag", 100, 100);
    a->dauer_ds = s->bezug_ds;
    a->lage = lage_aus(s->zustand);
    if (a->lage == ST_BEZUG && k->l.reinigung_an) a->lage = ST_SPUELT;   // geführtes Rückspülen: das große Display zählt herunter, dagegen zählt hier nichts
    if (n_regel_vorbrueht(m->r)) a->lage = ST_VORBRUEHEN;
    a->laeuft = m->laeuft;
    if (!an(k, "mini.heizen")) a->laeuft &= (uint8_t) ~(ST_L_KAFFEE | ST_L_DAMPF);
    if (!an(k, "mini.pumpe")) a->laeuft &= (uint8_t) ~(ST_L_PUMPE | ST_L_FUELLT);
    if ((a->lage == ST_BEZUG || a->lage == ST_VORBRUEHEN) && !an(k, "mini.timer")) a->lage = ST_BEREIT;
    if (a->lage == ST_VORBRUEHEN) m->im_bezug = false, m->bezug_ende_ms = 0;   // ein neuer Bezug: die alte Zeit gilt nicht mehr
    else if (a->lage == ST_BEZUG) m->im_bezug = true;
    else if (m->im_bezug) {
        m->im_bezug = false;
        m->bezug_ende_ms = ms;
    }
    const bool haelt = m->bezug_ende_ms && ms - m->bezug_ende_ms < a->halten_s * 1000;
    // Die Bohne heißt durchgewärmt, wie „Bereit“ am großen Display. Das „Bereit“ der Hauptplatine kommt schon knapp unter dem Soll
    // und ohne Durchwärmen, es reicht nicht. Die Bohne kommt auch erst, wenn das letzte Heizsymbol vom Glas ist. Steht sie, darf ein
    // Einbruch (Dampf ziehen) ein Symbol darunter zeigen
    const bool durch = nk_durchgewaermt(k);
    if (!durch) m->bohne = false;
    if (a->lage == ST_BEREIT && !m->bohne) {
        if (!durch || a->laeuft & HEIZSYMBOLE || (m->heiz_ms && ms - m->heiz_ms < NACHLEUCHTEN_MS)) a->lage = ST_HEIZT;
        else m->bohne = true;
    }
    if (k->l.phase && !strcmp(k->l.phase, "gruppe")) m->vorwaermt = true;
    else if (!durch || m->bohne) m->vorwaermt = false;
    // Beim Abkühlen weder „Heizt“ noch Bohne: Das Display hat dafür nichts und bleibt dunkel. Pumpe, Füllen und Bezug gehen vor
    if (nk_kuehlt(k) && !haelt && (a->lage == ST_HEIZT || a->lage == ST_BEREIT) && !(a->laeuft & (ST_L_PUMPE | ST_L_FUELLT))) {
        a->lage = ST_DUNKEL;
        a->laeuft &= (uint8_t) ~HEIZSYMBOLE;
    }
    if (a->laeuft & HEIZSYMBOLE) m->heiz_ms = ms;
    // Was nicht gezeigt werden soll, bleibt dunkel. Dunkel löscht auch die letzte Zeit, deshalb erst nach ihr
    if (!haelt && ((a->lage == ST_BEREIT && !an(k, "mini.bereit") && !(a->laeuft & (ST_L_PUMPE | ST_L_FUELLT))) ||
                   (a->lage == ST_HEIZT && !an(k, "mini.heizen") && !a->laeuft)))
        a->lage = ST_DUNKEL;
    if (!an(k, "mini.an")) a->lage = ST_DUNKEL;
    a->dauer_ds = dauer(m, a, ms);
    // Ganz am Schluss: Alles darüber rechnet mit der echten Haltezeit
    if (a->lage != ST_BEZUG) return;
    nwk_anzeige_t w;
    nwk_anzeige(k, &w);
    const int32_t g = w.netto_cg > 0 ? (w.netto_cg + 50) / 100 : 0;
    if (w.misst && g <= (int32_t)ST_GEWICHT_MAX) a->halten_s = (uint8_t)(ST_GEWICHT + (uint32_t)g);
}

// Ein Rahmen mit der Sprache, wenn sie neu ist oder wieder fällig. Nicht im Bezug, dort zählt die Zeit
static bool sprache(nmi_t *m, uint8_t lage, int64_t ms)
{
    const int s = nspr_sprache(m->r);
    if (s < 0 || lage == ST_BEZUG || lage == ST_VORBRUEHEN) return false;
    if (m->sprache_ms && s == m->sprache && ms - m->sprache_ms < SPRACHE_MS) return false;
    if (!st_kodieren_sprache((uint8_t)s, m->rahmen)) return false;
    m->sprache = s;
    m->sprache_ms = ms;
    memset(m->alt, 0, sizeof m->alt);   // Der Stand kommt gleich danach, ein Rahmen mit der Sprache gilt am Display nicht als Lebenszeichen
    return true;
}

static void antwort(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)
{
    nmi_t *m = ctx;
    rr_antwort_t a;
    (void)ms;
    if (typ == RR_ANTWORT && rr_unpack_antwort(nutz, n, &a) && a.auf_typ == RR_MINI && a.auf_folge == m->folge) m->offen = false;
}

nmi_t *nmi_neu(n_kern_t *k, n_regel_t *r)
{
    nmi_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->k = k;
    m->r = r;
    m->n = ST_LAENGE;
    m->wartet = -1;
    if (n_regel_zusatz(r, antwort, m)) {
        k->mini = m;
        return m;
    }
    free(m);
    return NULL;
}

static bool frei(const nmi_t *m, int64_t ms) { return !m->offen || ms * 1000 - m->byte_us >= QUITTUNG_US; }

static bool schicken(nmi_t *m, uint8_t b)
{
    if (!n_regel_roh(m->r, RR_MINI, &b, 1)) return false;
    m->folge = m->r->folge;
    m->offen = true;
    m->byte_us = m->r->leitung_frei_us;
    return true;
}

static bool erreichbar(const nmi_t *m)
{
    const n_regel_t *r = m->r;
    return n_regel_geraet(r) == RR_G_ORIGINALPLATINE && n_regel_verbunden(r) && r->hallo_da && r->status_da && r->hallo.fw_version >= NMI_FW_AB;
}

static void update_ende(nmi_t *m, bool gesendet, int64_t ms)
{
    m->update = gesendet ? U_GESENDET : U_ABGEBROCHEN;
    m->n = ST_LAENGE;
    m->rahmen_ms = ms;             // Der Stand kommt erst nach ABSTAND_MS, sonst hängt er ohne Pause am letzten Befehl
    m->sprache_ms = 0;             // Das Display startet neu
    memset(m->alt, 0, sizeof m->alt);
    char t[120];
    snprintf(t, sizeof t, "Kleines Display: Update %s, %u Rahmen wiederholt", gesendet ? "gesendet" : "abgebrochen", (unsigned)m->blind.wiederholt);
    nk_journal(m->k, "platine", t);
}

static void update_abbrechen(nmi_t *m, int64_t ms)
{
    if (!wechsle(&m->lauf, L_LAEUFT, L_STOPP)) wechsle(&m->lauf, L_FERTIG, L_RUHT);
    update_ende(m, false, ms);
}

bool nmi_schnell(nmi_t *m, const uint8_t *rein, size_t n, int64_t us, int64_t stau_us, nmi_raus_t raus, void *ctx)
{
    if (!m) return true;
    const int l = lies(&m->lauf);
    if (l == L_STOPP) setze(&m->lauf, L_RUHT);
    if (l != L_LAEUFT) return true;
    rr_antwort_t a;
    for (size_t i = 0; i < n; i++)
        if (rr_empfang_byte(&m->emp, rein[i]) && m->emp.typ == RR_ANTWORT && rr_unpack_antwort(m->emp.nutz, m->emp.nutz_n, &a) &&
            a.auf_typ == RR_MINI && a.auf_folge == m->u_folge)
            m->u_offen = false;
    if (lies(&m->tor) && (!m->u_offen || us - m->u_us >= QUITTUNG_US)) {
        const bool mitten = m->blind.stelle > 0;
        if (m->wartet < 0) m->wartet = st_blind_byte(&m->blind, (uint32_t)(us / 1000));
        if (mitten && us - m->raus_us > (int64_t)lies(&m->pause_ms) * 1000) setze(&m->pause_ms, (int)((us - m->raus_us) / 1000));
        if (m->wartet >= 0) {
            const uint8_t b = (uint8_t)m->wartet;
            uint8_t aus[RR_LEITUNG_MAX];
            const size_t laenge = rr_rahmen_bauen(RR_MINI, (uint8_t)(m->u_folge + 1), &b, 1, aus);
            if (raus(ctx, aus, laenge)) {
                m->u_folge++;
                m->u_offen = true;
                m->raus_us = us;
                m->u_us = us + stau_us + (int64_t)laenge * 87;   // 10 Bit je Byte bei 115200 Baud
                m->wartet = -1;
            }
        }
        if (m->wartet < 0 && !m->blind.laeuft) {
            if (!wechsle(&m->lauf, L_LAEUFT, L_FERTIG)) setze(&m->lauf, L_RUHT);   // eben abgebrochen
            return true;
        }
    }
    const int64_t seit = us - m->u_us;
    return !m->u_offen || seit < ARBEIT_US || seit >= QUITTUNG_US || !lies(&m->tor);   // schweigt die Leitung, entscheidet der Kern
}

void nmi_takt(nmi_t *m, int64_t ms)
{
    if (!m) return;
    n_regel_t *r = m->r;
    const bool da = erreichbar(m);
    setze(&m->tor, da && !r->ohne_senden && !r->flash_ruhe && r->stufe >= NRG_LESEN);
    if (!da) {
        if (m->update == U_LAEUFT) {
            if (!m->weg_ms) m->weg_ms = ms;
            else if (ms - m->weg_ms > LEITUNG_WEG_MS) update_abbrechen(m, ms);
        }
        m->n = ST_LAENGE;
        m->rahmen_ms = m->sprache_ms = 0;
        return;
    }
    m->weg_ms = 0;
    if (m->update == U_LAEUFT && ms - m->start_ms > UPDATE_HOECHSTENS_MS) update_abbrechen(m, ms);
    if (m->status_n != r->status_n) {
        m->status_n = r->status_n;
        status(m, ms);
    }
    if (m->update == U_LAEUFT) {
        if (lies(&m->lauf) == L_FERTIG) {
            update_ende(m, m->blind.fortschritt == 100, ms);
            setze(&m->lauf, L_RUHT);
        }
        return;
    }
    if (m->n == ST_LAENGE) {
        if (m->rahmen_ms && ms - m->rahmen_ms < ABSTAND_MS) return;
        st_rahmen_t a;
        uint8_t neu[ST_LAENGE];
        stand(m, ms, &a);
        if (!st_kodieren(&a, neu)) return;
        if (!sprache(m, a.lage, ms)) {
            if (m->rahmen_ms && ms - m->rahmen_ms < SPAETESTENS_MS && !memcmp(neu, m->alt, sizeof neu)) return;
            memcpy(m->rahmen, neu, sizeof neu);
            memcpy(m->alt, neu, sizeof neu);
        }
        m->n = 0;
        m->rahmen_ms = ms;
    }
    if (frei(m, ms) && schicken(m, m->rahmen[m->n])) m->n++;
}

void nmi_kern_dauer(nmi_t *m, int64_t us)
{
    if (nmi_update(m) && us > (int64_t)lies(&m->kern_ms) * 1000) setze(&m->kern_ms, (int)(us / 1000));
}

int nmi_wecken(const nmi_t *m, int64_t us)
{
    if (!m || lies(&m->lauf) != L_LAEUFT) return 0;
    if (m->wartet >= 0) return 1;
    if (!m->u_offen) return 0;     // Pause zwischen zwei Rahmen
    const int64_t rest = (m->u_us + QUITTUNG_US - us + 999) / 1000;
    return rest > 1 ? (int)rest : 1;
}

void nmi_datei(nmi_t *m, const uint8_t *datei, uint32_t laenge)
{
    if (!m || m->update == U_LAEUFT) return;
    m->datei = datei && st_datei_gut(datei, laenge) ? datei : NULL;
    m->datei_n = laenge;
}

bool nmi_update(const nmi_t *m) { return m && lies(&m->lauf) != L_RUHT; }

static int fehler(n_json_t *aus, int status_nr, const char *text, const char *code)
{
    nj_leeren(aus);
    nj_obj(aus);
    nj_ks(aus, "fehler", text);
    nj_ks(aus, "code", code);
    nj_obj_ende(aus);
    return status_nr;
}

int nmi_get(const nmi_t *m, n_json_t *aus)
{
    static const char *const ERGEBNIS[] = {[U_NIE] = NULL, [U_LAEUFT] = NULL, [U_GESENDET] = "gesendet", [U_ABGEBROCHEN] = "abgebrochen"};
    if (!m) return fehler(aus, 503, "Kein Speicher", "speicher");
    nj_obj(aus);
    nj_key(aus, "version");
    if (m->datei) nj_int(aus, m->datei[ST_K_VERSION] << 8 | m->datei[ST_K_VERSION + 1]);
    else nj_null(aus);
    nj_kb(aus, "laeuft", m->update == U_LAEUFT);
    nj_ki(aus, "prozent", m->blind.fortschritt);
    nj_ki(aus, "wiederholt", m->blind.wiederholt);
    nj_ki(aus, "pause_ms", lies(&m->pause_ms));
    nj_ki(aus, "kern_ms", lies(&m->kern_ms));
    nj_ks(aus, "ergebnis", ERGEBNIS[m->update]);
    nj_obj_ende(aus);
    return 200;
}

int nmi_post(nmi_t *m, const cJSON *b, n_json_t *aus)
{
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(b, "aktion");
    if (!m) return fehler(aus, 503, "Kein Speicher", "speicher");
    if (cJSON_IsString(a) && !strcmp(a->valuestring, "abbrechen")) {
        if (m->update == U_LAEUFT) update_abbrechen(m, m->r->jetzt_ms);
        return nmi_get(m, aus);
    }
    if (!cJSON_IsString(a) || strcmp(a->valuestring, "starten")) return fehler(aus, 400, "aktion: starten oder abbrechen", "aktion");
    if (m->update == U_LAEUFT || lies(&m->lauf) != L_RUHT) return fehler(aus, 409, "Das Update läuft schon", "laeuft");
    const char *belegt = n_kern_belegt(m->k);   // Hauptplatine oder großes Display werden gerade bespielt
    if (belegt) return fehler(aus, 409, belegt, "laeuft");
    if (!m->datei) return fehler(aus, 409, "Für das kleine Display liegt keine Software bereit", "keine_datei");
    if (!erreichbar(m)) return fehler(aus, 409, "Die Hauptplatine antwortet nicht oder ist älter als 1.5", "leitung");
    if (m->r->status.zustand != RR_Z_STANDBY) return fehler(aus, 409, "Erst die Maschine in Standby schalten", "nicht_standby");
    if (!st_blind_start(&m->blind, m->datei, m->datei_n, RUNDEN, (uint32_t)m->r->jetzt_ms)) return fehler(aus, 409, "Die Datei passt nicht", "keine_datei");
    rr_empfang_init(&m->emp);
    m->u_offen = false;
    m->wartet = -1;
    m->update = U_LAEUFT;
    m->start_ms = m->r->jetzt_ms;
    m->pause_ms = m->kern_ms = 0;
    setze(&m->lauf, L_LAEUFT);     // als Letztes: ab jetzt arbeitet nmi_schnell()
    m->weg_ms = 0;
    nk_journal(m->k, "platine", "Kleines Display: Update gestartet");
    return nmi_get(m, aus);
}

void nmi_frei(nmi_t *m)
{
    if (m && m->k->mini == m) m->k->mini = NULL;
    free(m);
}

