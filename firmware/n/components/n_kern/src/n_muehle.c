// Kaffeemühle über eine smarte Steckdose: Automat und Nachrichten. Beschreibung in n_muehle.h.
#include "n_muehle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_muehle_krypt.h"

#define NIE (INT64_MIN / 2)
#define NIE_MEHR (INT64_MAX / 2)

// ------------------------------------------------------------------ Automat
void nmu_init(nmu_t *m)
{
    memset(m, 0, sizeof *m);
    m->ist = -1;
    m->stabil_ms = -1;
    m->ab_ms = m->gelesen_ms = m->bestaetigt_ms = NIE;
}

void nmu_start(nmu_t *m, bool netz_ein, nmu_gemerkt_t gemerkt)
{
    m->netz_ein = netz_ein;
    if (!netz_ein) m->gemerkt = gemerkt;
}

nmu_gemerkt_t nmu_merken(const nmu_t *m)
{
    if (m->betrieb == NMU_B_UNBEKANNT) return m->gemerkt;
    if (m->betrieb == NMU_B_NEIN) return NMU_G_NICHTS;
    // Ein noch nicht angekommenes „ein“ gilt nicht als erledigt
    return m->war_bereit && !(m->offen && m->quelle == NMU_Q_BEREIT) ? NMU_G_BEREIT : NMU_G_WARTET;
}

nmu_einschalten_t nmu_einschalten_aus_text(const char *t)
{
    if (t && strcmp(t, "hand") == 0) return NMU_EIN_HAND;
    if (t && strcmp(t, "maschine") == 0) return NMU_EIN_MASCHINE;
    if (t && strcmp(t, "bedarf") == 0) return NMU_EIN_BEDARF;
    return NMU_EIN_AUFGEHEIZT;
}

const char *nmu_einschalten_text(nmu_einschalten_t e)
{
    return e == NMU_EIN_HAND ? "hand" : e == NMU_EIN_MASCHINE ? "maschine" : e == NMU_EIN_BEDARF ? "bedarf" : "aufgeheizt";
}

nmu_phase_t nmu_phase(const char *p)
{
    if (!p) return NMU_P_UNBEKANNT;
    if (!strcmp(p, "aufheizen")) return NMU_P_AUFHEIZEN;
    if (!strcmp(p, "gruppe")) return NMU_P_GRUPPE;
    if (!strcmp(p, "bereit")) return NMU_P_BEREIT;
    return NMU_P_UNBEKANNT;
}

nmu_betrieb_t nmu_betrieb(const char *z)
{
    if (!z) return NMU_B_UNBEKANNT;
    if (!strcmp(z, "standby") || !strcmp(z, "fehler")) return NMU_B_NEIN;
    if (!strcmp(z, "aufheizen") || !strcmp(z, "bereit") || !strcmp(z, "bezug") || !strcmp(z, "eco")) return NMU_B_JA;
    return NMU_B_UNBEKANNT;   // „aus“ (Leitung still), „start“, „unbekannt“
}

static void wuenschen(nmu_t *m, int64_t ms, bool an, nmu_quelle_t q)
{
    m->offen = true;
    m->wunsch = an;
    m->quelle = q;
    m->nr++;
    m->wunsch_ms = ms;
    if (!m->abgelehnt || q < NMU_Q_EIN) m->ab_ms = ms;
    m->gesendet = false;
    m->stufe = 0;
}

// Wechsel zwischen Standby und Betrieb (auch der erste Stand nach dem Start)
static void uebergang(nmu_t *m, int64_t ms, nmu_betrieb_t b, const nmu_regeln_t *r)
{
    nmu_betrieb_t vorher = m->betrieb;
    // Mit dem Netz direkt in den Betrieb: Das ist das Einschalten
    if (vorher == NMU_B_UNBEKANNT && m->netz_ein && b == NMU_B_JA) vorher = NMU_B_NEIN;
    const bool laeuft_schon = vorher == NMU_B_UNBEKANNT && b == NMU_B_JA;
    m->betrieb = b;
    m->netz_ein = false;
    m->neustart = laeuft_schon;
    m->war_bereit = laeuft_schon && m->gemerkt == NMU_G_BEREIT;
    // Nur wenn nichts gemerkt ist, kann eine warme Maschine nach dem Start ein alter Stand sein
    m->einschwingen_bis = laeuft_schon && m->gemerkt == NMU_G_NICHTS ? ms + NMU_EINSCHWINGEN_MS : 0;
    if (!laeuft_schon) m->gemerkt = NMU_G_NICHTS;
    m->bereit_erst_ms = -1;
    m->stabil_ms = -1;
    if (b == NMU_B_NEIN && m->offen && m->wunsch && m->quelle >= NMU_Q_EIN) m->offen = false;   // sonst ginge die Mühle im Standby an
    if (b == NMU_B_NEIN && r->aus_mit_standby) wuenschen(m, ms, false, NMU_Q_STANDBY);
    if (b == NMU_B_JA && vorher == NMU_B_NEIN && r->einschalten == NMU_EIN_MASCHINE) wuenschen(m, ms, true, NMU_Q_EIN);
}

// „aufgeheizt“: Die Bereitschaft zählt selbst (bereitschaft.n_min), hier gilt nur ihr Ergebnis
static void durchgewaermt(nmu_t *m, int64_t ms, const nmu_lage_t *l, const nmu_regeln_t *r, bool regel_neu)
{
    if (l->phase != NMU_P_BEREIT || l->heizt || l->eco) {
        m->stabil_ms = -1;
        return;
    }
    if (regel_neu) m->war_bereit = true;   // gerade erst auf „aufgeheizt“ gestellt: nicht nachträglich einschalten
    if (m->stabil_ms < 0) m->stabil_ms = ms;
    if (m->bereit_erst_ms < 0) m->bereit_erst_ms = ms;
    if (ms - m->stabil_ms < NMU_STABIL_MS) return;
    if (ms < m->einschwingen_bis) m->war_bereit = true;
    if (m->war_bereit) return;
    // Nach einem Neustart meldet der Kern sofort „bereit“: lieber zu spät als zu früh
    if (m->neustart && ms - m->bereit_erst_ms < (int64_t)r->durchwaermen_min * 60000) return;
    m->war_bereit = true;
    if (r->einschalten == NMU_EIN_AUFGEHEIZT) wuenschen(m, ms, true, NMU_Q_BEREIT);
}

// „bedarf“: Es zählen nur Wechsel im Betrieb. Beim Bezug ist sicher gemahlen, dann geht auch eine von Hand eingeschaltete aus
static void bedarf(nmu_t *m, int64_t ms, const nmu_lage_t *l, const nmu_regeln_t *r)
{
    const bool mahlen = l->mahlen && !m->mahlen, fertig = !l->mahlen && m->mahlen, bezug = l->bezug && !m->bezug;
    m->mahlen = l->mahlen;
    m->bezug = l->bezug;
    if (r->einschalten != NMU_EIN_BEDARF || m->betrieb != NMU_B_JA) {
        m->mahlen_an = false;
    } else if (mahlen) {
        wuenschen(m, ms, true, NMU_Q_MAHLEN);
        m->mahlen_an = true;
    } else if ((fertig && m->mahlen_an) || (bezug && (m->offen ? m->wunsch : m->ist != 0))) {
        wuenschen(m, ms, false, NMU_Q_MAHLEN);
        m->mahlen_an = false;
    }
}

void nmu_maschine(nmu_t *m, int64_t ms, const nmu_lage_t *l, const nmu_regeln_t *r)
{
    if (m->offen && m->quelle >= NMU_Q_EIN &&
        (m->quelle == NMU_Q_STANDBY ? !r->aus_mit_standby : r->einschalten == NMU_EIN_HAND))
        m->offen = false;
    const bool regel_neu = m->regel_da && r->einschalten == NMU_EIN_AUFGEHEIZT && m->regel != NMU_EIN_AUFGEHEIZT;
    m->regel = r->einschalten;
    m->regel_da = true;
    const nmu_betrieb_t b = l->betrieb;
    if (b == NMU_B_UNBEKANNT || b == m->betrieb) {
        m->neu = m->betrieb;
    } else {
        if (b != m->neu) {
            m->neu = b;
            m->neu_ms = ms;
        }
        if (ms - m->neu_ms >= NMU_STABIL_MS) uebergang(m, ms, b, r);
    }
    if (m->betrieb == NMU_B_JA && b == NMU_B_JA) durchgewaermt(m, ms, l, r, regel_neu);
    else m->stabil_ms = -1;
    bedarf(m, ms, l, r);
}

void nmu_hand(nmu_t *m, int64_t ms, bool an, nmu_quelle_t q)
{
    m->mahlen_an = false;
    wuenschen(m, ms, an, q);
}

nmu_auftrag_t nmu_schritt(nmu_t *m, int64_t ms)
{
    nmu_auftrag_t a = {NMU_TUN_NICHTS, false, 0};
    if (m->unterwegs) return a;
    if (m->offen && m->quelle < NMU_Q_EIN && ms - m->wunsch_ms > NMU_HAND_MS) m->offen = false;
    if (ms < m->ab_ms) return a;
    if (m->offen) {
        a.tun = ms - m->bestaetigt_ms <= NMU_BESTAETIGT_MS ? NMU_TUN_SCHALTEN : NMU_TUN_LESEN;
        a.an = m->wunsch;
        if (a.tun == NMU_TUN_SCHALTEN) m->gesendet = true;
    } else if (m->fehler || ms - m->gelesen_ms >= NMU_LESEN_MS) {
        a.tun = NMU_TUN_LESEN;
    }
    if (a.tun != NMU_TUN_NICHTS) {
        a.nr = m->nr;
        m->unterwegs = true;
    }
    return a;
}

void nmu_ergebnis(nmu_t *m, int64_t ms, const nmu_auftrag_t *a, nmu_ergebnis_t e, bool an)
{
    const bool aktuell = m->offen && a->nr == m->nr;
    m->unterwegs = false;
    m->gelesen_ms = ms;
    if (e == NMU_E_OK) {
        m->erreichbar = true;
        m->schluessel_falsch = m->abgelehnt = false;
        m->fehler = m->stufe = 0;
        m->ist = an;
        m->bestaetigt_ms = m->ab_ms = ms;
        if (aktuell && an == m->wunsch) {
            m->offen = false;
            if (m->gesendet) {
                m->melden = true;
                m->melden_an = an;
                m->melden_quelle = m->quelle;
            }
        }
        return;
    }
    m->bestaetigt_ms = NIE;   // vor dem nächsten Schalten erst wieder lesen: Die Adresse kann jetzt jemand anderem gehören
    m->fehler++;
    if (m->stufe < 6) m->stufe++;
    int64_t pause = 1000LL << (m->stufe - 1);
    if (e == NMU_E_SCHLUESSEL || pause > NMU_PAUSE_MAX_MS) pause = NMU_PAUSE_MAX_MS;
    m->schluessel_falsch = e == NMU_E_SCHLUESSEL;
    if (e == NMU_E_SCHLUESSEL) m->erreichbar = true;
    else if (e == NMU_E_FREMD || aktuell || m->fehler >= 2) m->erreichbar = false;
    m->ab_ms = m->offen && !aktuell ? ms : ms + pause;
    if (m->abgelehnt) {
        m->schluessel_falsch = true;
        if (!m->offen || aktuell || m->quelle >= NMU_Q_EIN) m->ab_ms = NIE_MEHR;
    }
}

void nmu_anhalten(nmu_t *m)
{
    m->abgelehnt = m->schluessel_falsch = true;
    m->ab_ms = NIE_MEHR;
}

void nmu_neu_verbinden(nmu_t *m)
{
    m->ist = -1;
    m->erreichbar = m->schluessel_falsch = m->abgelehnt = false;
    m->fehler = m->stufe = 0;
    m->ab_ms = m->gelesen_ms = m->bestaetigt_ms = NIE;
}

bool nmu_geschaltet(nmu_t *m, bool *an, nmu_quelle_t *q)
{
    if (!m->melden) return false;
    m->melden = false;
    *an = m->melden_an;
    *q = m->melden_quelle;
    return true;
}

const char *nmu_quelle_text(nmu_quelle_t q)
{
    switch (q) {
    case NMU_Q_WEB: return "von Hand im Web";
    case NMU_Q_DISPLAY: return "von Hand am Display";
    case NMU_Q_MQTT: return "von Hand über MQTT";
    case NMU_Q_MATTER: return "von Hand über Matter";
    case NMU_Q_EIN: return "Automatik: Maschine eingeschaltet";
    case NMU_Q_BEREIT: return "Automatik: aufgeheizt";
    case NMU_Q_MAHLEN: return "Automatik: nur zum Mahlen";
    case NMU_Q_STANDBY: return "Automatik: Standby";
    default: return "";
    }
}

uint8_t nmu_anzeige(const nmu_t *m, int64_t ms, bool eingerichtet)
{
    if (!eingerichtet) return 0;
    if (m->offen) return m->schluessel_falsch || ms - m->wunsch_ms >= NMU_ANZEIGE_MS ? 3 : m->wunsch ? 2 : 1;
    if (m->schluessel_falsch || (m->fehler && !m->erreichbar)) return 3;
    if (m->ist >= 0 && ms - m->gelesen_ms > NMU_ALT_MS) return 3;
    return m->ist == 1 ? 2 : 1;
}

uint8_t nmu_matter(const nmu_t *m, int64_t ms, bool eingerichtet)
{
    const uint8_t a = nmu_anzeige(m, ms, eingerichtet);
    return a != 1 && a != 2 ? a : m->offen || m->ist < 0 ? 4 : a;
}

// ------------------------------------------------------------------ MD5 (RFC 1321)
static void md5_block(uint32_t h[4], const uint8_t *p)
{
    static const uint8_t s[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    static const uint32_t k[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    uint32_t w[16], a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] | (uint32_t)p[4 * i + 1] << 8 | (uint32_t)p[4 * i + 2] << 16 | (uint32_t)p[4 * i + 3] << 24;
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16) f = (b & c) | (~b & d), g = i;
        else if (i < 32) f = (d & b) | (~d & c), g = (5 * i + 1) % 16;
        else if (i < 48) f = b ^ c ^ d, g = (3 * i + 5) % 16;
        else f = c ^ (b | ~d), g = (7 * i) % 16;
        const uint32_t x = a + f + k[i] + w[g];
        const int r = s[i / 16 * 4 + i % 4];
        a = d;
        d = c;
        c = b;
        b += x << r | x >> (32 - r);
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
}

void nmu_md5_hex(const void *d, size_t n, char aus[33])
{
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    const uint8_t *p = d;
    size_t rest = n;
    for (; rest >= 64; p += 64, rest -= 64) md5_block(h, p);
    uint8_t ende[128] = {0};
    memcpy(ende, p, rest);
    ende[rest] = 0x80;
    const size_t l = rest < 56 ? 64 : 128;
    for (int i = 0; i < 8; i++) ende[l - 8 + i] = (uint8_t)((uint64_t)n * 8 >> (8 * i));
    md5_block(h, ende);
    if (l == 128) md5_block(h, ende + 64);
    for (int i = 0; i < 16; i++) snprintf(aus + 2 * i, 3, "%02x", (unsigned)(h[i / 4] >> (8 * (i % 4)) & 255));
}

// ------------------------------------------------------------------ Nachrichten
size_t nmu_umschlag(char *aus, size_t max, const char *schluessel, const char *ip, bool setzen, const char *was, const char *nutz,
                    const char *id, int64_t zeit_s)
{
    char sign[33] = "", t[200];
    if (schluessel) {
        const int l = snprintf(t, sizeof t, "%s%s%lld", id, schluessel, (long long)zeit_s);
        if (l < 0 || (size_t)l >= sizeof t) return 0;
        nmu_md5_hex(t, (size_t)l, sign);
        nmu_wischen(t, sizeof t);
    }
    const int l = snprintf(aus, max,
                           "{\"header\":{\"from\":\"http://%s/config\",\"messageId\":\"%s\",\"method\":\"%s\","
                           "\"namespace\":\"%s\",\"payloadVersion\":1,\"sign\":\"%s\",\"timestamp\":%lld},\"payload\":%s}",
                           ip, id, setzen ? "SET" : "GET", was, sign, (long long)zeit_s, nutz);
    return l > 0 && (size_t)l < max ? (size_t)l : 0;
}

size_t nmu_nachricht(char *aus, size_t max, const char *schluessel, const char *ip, int an, const char *id, int64_t zeit_s)
{
    char nutz[64] = "{}";
    if (an == NMU_UHR) snprintf(nutz, sizeof nutz, "{\"time\":{\"timezone\":\"Etc/UTC\",\"timestamp\":%lld}}", (long long)zeit_s);
    else if (an >= 0) snprintf(nutz, sizeof nutz, "{\"togglex\":{\"channel\":0,\"onoff\":%d}}", an ? 1 : 0);
    return nmu_umschlag(aus, max, schluessel, ip, an >= 0, an == NMU_UHR ? "Appliance.System.Time" : an >= 0 ? "Appliance.Control.ToggleX" : "Appliance.System.All",
                        nutz, id, zeit_s);
}

bool nmu_uhr_daneben(const nmu_antwort_t *a, int64_t zeit_s)
{
    const int64_t d = a->zeit_s - zeit_s;
    return a->echt && a->zeit_s > 0 && (d > NMU_UHR_ABSTAND_S || d < -NMU_UHR_ABSTAND_S);
}

static const cJSON *feld(const cJSON *o, const char *name) { return cJSON_GetObjectItemCaseSensitive(o, name); }

void nmu_antwort(const char *text, size_t n, nmu_antwort_t *a)
{
    memset(a, 0, sizeof *a);
    cJSON *w = cJSON_ParseWithLength(text, n);
    const cJSON *kopf = feld(w, "header"), *nutz = feld(w, "payload");
    const cJSON *all = feld(nutz, "all");
    const char *m = cJSON_GetStringValue(feld(kopf, "method"));
    const char *uuid = cJSON_GetStringValue(feld(kopf, "uuid"));
    if (!uuid) uuid = cJSON_GetStringValue(feld(feld(feld(all, "system"), "hardware"), "uuid"));
    if (uuid && strlen(uuid) < sizeof a->uuid) strcpy(a->uuid, uuid);
    const double zeit = cJSON_GetNumberValue(feld(kopf, "timestamp"));
    if (zeit > 0 && zeit < 1e11) a->zeit_s = (int64_t)zeit;
    if (m && !strcmp(m, "ERROR")) {
        const cJSON *code = feld(feld(nutz, "error"), "code");
        a->art = cJSON_IsNumber(code) && code->valueint == 5001 ? NMU_A_SIGNATUR : NMU_A_FEHLER;
    } else if (m && !strcmp(m, "SETACK")) {
        a->art = NMU_A_SETACK;
    } else if (m && !strcmp(m, "GETACK")) {
        const cJSON *an = feld(cJSON_GetArrayItem(feld(feld(all, "digest"), "togglex"), 0), "onoff");
        if (cJSON_IsNumber(an)) {
            a->art = NMU_A_ZUSTAND;
            a->an = an->valueint != 0;
        }
    }
    cJSON_Delete(w);
}

bool nmu_antwort_echt(const char *text, size_t n, const char *schluessel, const char *id)
{
    cJSON *w = cJSON_ParseWithLength(text, n);
    const cJSON *kopf = feld(w, "header"), *zeit = feld(kopf, "timestamp");
    const char *i = cJSON_GetStringValue(feld(kopf, "messageId")), *s = cJSON_GetStringValue(feld(kopf, "sign"));
    char t[200], soll[33];
    bool ok = false;
    if (i && s && !strcmp(i, id) && cJSON_IsNumber(zeit)) {
        const int l = snprintf(t, sizeof t, "%s%s%.0f", id, schluessel, zeit->valuedouble);
        if (l > 0 && (size_t)l < sizeof t) {
            nmu_md5_hex(t, (size_t)l, soll);
            ok = !strcmp(s, soll);
        }
        nmu_wischen(t, sizeof t);
    }
    cJSON_Delete(w);
    return ok;
}

bool nmu_fremd(const char *gemerkt, const char *uuid, nmu_art_t art)
{
    if (!gemerkt[0] || (art == NMU_A_SETACK && !uuid[0])) return false;
    return strcmp(gemerkt, uuid) != 0;
}

bool nmu_adresse(const char *text, const uint8_t eigene[4], const uint8_t maske[4], uint8_t aus[4])
{
    const char *p = text;
    for (int i = 0; i < 4; i++) {
        int z = 0, stellen = 0;
        for (; *p >= '0' && *p <= '9' && stellen < 4; p++, stellen++) z = 10 * z + *p - '0';
        if (!stellen || stellen > 3 || z > 255 || *p != (i < 3 ? '.' : '\0')) return false;
        aus[i] = (uint8_t)z;
        if (i < 3) p++;
    }
    bool netz = true, rundruf = true, ich = true;
    for (int i = 0; i < 4; i++) {
        const uint8_t wirt = (uint8_t)~maske[i];
        if ((aus[i] & maske[i]) != (eigene[i] & maske[i])) return false;
        netz = netz && !(aus[i] & wirt);
        rundruf = rundruf && (aus[i] & wirt) == wirt;
        ich = ich && aus[i] == eigene[i];
    }
    return !netz && !rundruf && !ich;
}
