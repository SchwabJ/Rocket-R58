// Host-Test Protokoll S3 <-> STM32
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../rr_protokoll.h"

static int fehler = 0;
#define PRUEF(x) do { if (!(x)) { printf("FEHLER %s:%d: %s\n", __FILE__, __LINE__, #x); fehler++; } } while (0)

static bool einspeisen(rr_empfang_t *e, const uint8_t *d, size_t n, int *rahmen)
{
    bool letzt = false;
    for (size_t i = 0; i < n; i++) if (rr_empfang_byte(e, d[i])) { (*rahmen)++; letzt = true; }
    return letzt;
}

static void test_crc(void)
{
    PRUEF(rr_crc16((const uint8_t *)"123456789", 9) == 0x29B1);          // CCITT-FALSE Prüfwert
    PRUEF(rr_crc32(0, (const uint8_t *)"123456789", 9) == 0xCBF43926u);  // IEEE Prüfwert
}

static void test_cobs(void)
{
    uint8_t ein[600], kod[620], aus[620];
    for (size_t n = 0; n < 600; n++) {
        for (size_t i = 0; i < n; i++) ein[i] = (uint8_t)((i * 7 + n) % 5 == 0 ? 0 : (i * 13 + 1));
        size_t k = rr_cobs_kodieren(ein, n, kod);
        for (size_t i = 0; i < k; i++) PRUEF(kod[i] != 0);
        size_t m = rr_cobs_dekodieren(kod, k, aus);
        PRUEF(m == n);
        PRUEF(n == 0 || memcmp(ein, aus, n) == 0);
    }
    // 254 Nicht-Null-Bytes am Stück (Grenzfall 0xFF-Block)
    for (size_t n = 250; n < 260; n++) {
        memset(ein, 0x55, n);
        size_t k = rr_cobs_kodieren(ein, n, kod);
        size_t m = rr_cobs_dekodieren(kod, k, aus);
        PRUEF(m == n && memcmp(ein, aus, n) == 0);
    }
    uint8_t kaputt[] = {5, 1, 2};   // Block länger als die Daten
    PRUEF(rr_cobs_dekodieren(kaputt, 3, aus) == 0);
}

static void test_status_rundlauf(void)
{
    rr_status_t s, z;
    memset(&s, 0, sizeof(s));
    s.laufzeit_ms = 123456789; s.zustand = RR_Z_BEREIT; s.schritt = 0; s.flags = RR_FL_KENNLINIE | RR_FL_VERBINDUNG;
    s.fehler_aktiv = 1u << RR_F_LECK; s.fehler_verriegelt = (1u << RR_F_LECK) | (1u << RR_F_FUELLZEIT);
    s.t_kaffee = 9312; s.t_dampf = 12201; s.t_ntc3 = RR_T_UNGUELTIG; s.t_platine = -512;
    s.soll_kaffee = 9300; s.soll_dampf = 12200; s.stell_kaffee = 37; s.stell_dampf = 100;
    s.ausgaenge = 0xA5; s.eingaenge = 0x0F; s.sonde_kessel = RR_S_NASS; s.sonde_tank = RR_S_AUS; s.leck = RR_S_TROCKEN;
    s.druck[0] = 9000; s.druck[1] = RR_T_UNGUELTIG; s.druck[2] = -5;
    s.strom_maschine_ma = 11234; s.netz = RR_N_SCHALTER | RR_N_HR_SOLL | RR_N_HR_IST; s.bezug_ds = 287; s.bezug_ml10 = 361;
    s.waage_cg = INT32_MIN; s.v5_mv = 5012; s.frei_mv = 4980; s.pumpe_s = 77; s.pumpe_pwm = 0xFF;
    uint8_t nutz[RR_NUTZ_MAX];
    size_t n = rr_pack_status(&s, nutz);
    PRUEF(n <= RR_NUTZ_MAX);
    PRUEF(rr_unpack_status(nutz, n, &z));
    PRUEF(memcmp(&s, &z, sizeof(s)) == 0 || (z.laufzeit_ms == s.laufzeit_ms && z.t_platine == -512 && z.waage_cg == INT32_MIN
          && z.druck[2] == -5 && z.pumpe_s == 77 && z.pumpe_pwm == 0xFF && z.fehler_verriegelt == s.fehler_verriegelt));
    PRUEF(z.netz == (RR_N_SCHALTER | RR_N_HR_SOLL | RR_N_HR_IST) && z.strom_maschine_ma == 11234 && z.eingaenge == 0x0F);
    PRUEF(!rr_unpack_status(nutz, n - 1, &z));   // zu kurz
    uint8_t lang[RR_NUTZ_MAX + 1];
    memcpy(lang, nutz, n); lang[n] = 0;
    PRUEF(!rr_unpack_status(lang, n + 1, &z));   // zu lang

    // über die Leitung
    uint8_t leitung[RR_LEITUNG_MAX];
    size_t k = rr_rahmen_bauen(RR_STATUS, 42, nutz, n, leitung);
    PRUEF(k > 0 && leitung[k - 1] == 0);
    rr_empfang_t e;
    rr_empfang_init(&e);
    int rahmen = 0;
    PRUEF(einspeisen(&e, leitung, k, &rahmen));
    PRUEF(rahmen == 1 && e.typ == RR_STATUS && e.folge == 42 && e.nutz_n == n);
    PRUEF(rr_unpack_status(e.nutz, e.nutz_n, &z) && z.t_kaffee == 9312);
}

static void test_stoerungen(void)
{
    uint8_t nutz[8], leitung[RR_LEITUNG_MAX], gestoert[RR_LEITUNG_MAX * 3];
    size_t n = rr_pack_befehl(RR_B_EIN, 0, nutz);
    size_t k = rr_rahmen_bauen(RR_BEFEHL, 7, nutz, n, leitung);
    rr_empfang_t e;
    // jedes einzelne Bit kippen: nie ein falscher Rahmen, Wiederfinden beim nächsten Rahmen
    for (size_t bit = 0; bit < (k - 1) * 8; bit++) {
        rr_empfang_init(&e);
        memcpy(gestoert, leitung, k);
        gestoert[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        memcpy(gestoert + k, leitung, k);
        int rahmen = 0;
        einspeisen(&e, gestoert, 2 * k, &rahmen);
        // Der gestörte Rahmen darf nicht als gültig durchgehen, der zweite (ungestörte) muss ankommen.
        // Ausnahme: Kippt das Bit ein Byte auf 0, entstehen zwei Bruchstücke; beide müssen verworfen werden.
        PRUEF(rahmen == 1);
        PRUEF(e.typ == RR_BEFEHL && e.folge == 7);
    }
    // Leerlauf aus Nullbytes und Müll vorneweg
    rr_empfang_init(&e);
    uint8_t muell[] = {0, 0, 0x11, 0x22, 0x33, 0, 0};
    int rahmen = 0;
    einspeisen(&e, muell, sizeof(muell), &rahmen);
    PRUEF(rahmen == 0);
    einspeisen(&e, leitung, k, &rahmen);
    PRUEF(rahmen == 1);
    // Überlauf: endloser Strom ohne Trennzeichen, danach ein gültiger Rahmen
    rr_empfang_init(&e);
    for (int i = 0; i < 1000; i++) rr_empfang_byte(&e, 0x41);
    rahmen = 0;
    einspeisen(&e, (const uint8_t *)"\0", 1, &rahmen);
    PRUEF(rahmen == 0 && e.laengen_fehler == 1);
    einspeisen(&e, leitung, k, &rahmen);
    PRUEF(rahmen == 1);
    // falsche Version
    uint8_t inhalt[8] = {RR_VERSION + 1, RR_HERZ, 1};
    uint16_t crc = rr_crc16(inhalt, 3);
    inhalt[3] = (uint8_t)crc; inhalt[4] = (uint8_t)(crc >> 8);
    uint8_t kod[16];
    size_t kk = rr_cobs_kodieren(inhalt, 5, kod);
    kod[kk++] = 0;
    rr_empfang_init(&e);
    rahmen = 0;
    einspeisen(&e, kod, kk, &rahmen);
    PRUEF(rahmen == 0 && e.versions_fehler == 1);
}

static void test_kleine_nachrichten(void)
{
    uint8_t p[RR_NUTZ_MAX];
    uint8_t b; int32_t a; uint16_t s; int32_t w;
    size_t n = rr_pack_befehl(RR_B_QUITTIEREN, -17, p);
    PRUEF(rr_unpack_befehl(p, n, &b, &a) && b == RR_B_QUITTIEREN && a == -17);
    n = rr_pack_einst_schreiben(RR_E_SOLL_DAMPF, 12400, p);
    PRUEF(rr_unpack_einst_schreiben(p, n, &s, &w) && s == RR_E_SOLL_DAMPF && w == 12400);
    rr_einst_wert_t ew = {RR_E_TMAX_DAMPF, 13200, 11500, 13200, RR_OK}, ez;
    n = rr_pack_einst_wert(&ew, p);
    PRUEF(rr_unpack_einst_wert(p, n, &ez) && ez.max == 13200 && ez.schluessel == RR_E_TMAX_DAMPF);
    rr_ereignis_t ev = {RR_EV_BEZUG_ENDE, 99, 271, 365, -1}, ez2;
    n = rr_pack_ereignis(&ev, p);
    PRUEF(rr_unpack_ereignis(p, n, &ez2) && ez2.a == 271 && ez2.c == -1);
    rr_roh_t r = {{3300, UINT32_MAX, 0}, 10000, {4999, RR_U16_UNGUELTIG}, 1000, {500, 4500, 0}, 3301, 11000, 1503, 123456, -42, 1, 40000, {10, -20}, {300, 0}, {-15, 5}, {250, 1000}, 2, 3, 123, 4567, 2100, 3}, rz;
    n = rr_pack_roh(&r, p);
    PRUEF(rr_unpack_roh(p, n, &rz) && rz.r_ntc[1] == UINT32_MAX && rz.waage_roh == -42 && rz.fluss_impulse == 123456 && rz.hebel_roh == 1 && rz.leck_roh == 40000 && rz.es_phase == 3 &&
          rz.strom_ma == 11000 && rz.strom_mitte_mv == 1503);
    PRUEF(rz.pid_p[1] == -20 && rz.pid_i[0] == 300 && rz.pid_d[0] == -15 && rz.pid_vor[1] == 1000 && rz.at_kessel == 2 && rz.at_zyklus == 3 && rz.at_amplitude == 123 && rz.at_periode == 4567 && rz.at_rest_s == 2100);
    PRUEF(n <= RR_NUTZ_MAX);
    rr_hallo_antwort_t h = {0x0102, 0xDEADBEEF, 3, 1, RR_VERSION, RR_G_NICHT_GENANNT}, hz;
    n = rr_pack_hallo_antwort(&h, p);
    PRUEF(rr_unpack_hallo_antwort(p, n, &hz) && hz.bild_crc == 0xDEADBEEF && hz.reset_ursache == 3);
}

// Gerätekennung in HALLO_ANTWORT: ohne Kennung bytegleich mit dem Stand vor dem 22.12.2026, mit Kennung 1 Byte mehr
static void test_geraetekennung(void)
{
    uint8_t p[RR_NUTZ_MAX];
    static const uint8_t ALT[10] = {0x02, 0x01, 0xEF, 0xBE, 0xAD, 0xDE, 3, 1, 0, RR_VERSION};
    rr_hallo_antwort_t h = {.fw_version = 0x0102, .bild_crc = 0xDEADBEEF, .reset_ursache = 3, .einst_version = 1, .protokoll = RR_VERSION}, z;
    PRUEF(rr_pack_hallo_antwort(&h, p) == sizeof ALT && memcmp(p, ALT, sizeof ALT) == 0);   // Ersatzplatine unverändert
    memset(&z, 0xFF, sizeof z);
    PRUEF(rr_unpack_hallo_antwort(ALT, sizeof ALT, &z) && z.geraet == RR_G_NICHT_GENANNT && z.protokoll == RR_VERSION);
    h.geraet = RR_G_ORIGINALPLATINE;
    size_t n = rr_pack_hallo_antwort(&h, p);
    PRUEF(n == 11 && p[10] == RR_G_ORIGINALPLATINE && memcmp(p, ALT, sizeof ALT) == 0);
    PRUEF(rr_unpack_hallo_antwort(p, n, &z) && z.geraet == RR_G_ORIGINALPLATINE && z.bild_crc == 0xDEADBEEF);
    h.geraet = 77;   // Kennung aus der Zukunft: verstanden, aber keine bekannte Platine
    n = rr_pack_hallo_antwort(&h, p);
    PRUEF(rr_unpack_hallo_antwort(p, n, &z) && z.geraet == 77 && strcmp(rr_geraet_text(z.geraet), "unbekannt") == 0);
    PRUEF(!rr_unpack_hallo_antwort(p, 9, &z));    // zu kurz
    PRUEF(!rr_unpack_hallo_antwort(p, 12, &z));   // zu lang
    PRUEF(strcmp(rr_geraet_text(RR_G_ERSATZPLATINE), "ersatzplatine") == 0 && strcmp(rr_geraet_text(RR_G_ORIGINALPLATINE), "originalplatine") == 0);
}

// Nachrichten der Originalplatine: Rundlauf mit lauter verschiedenen Bytes, falsche Längen abgelehnt
static void test_originalplatine(void)
{
    uint8_t p[RR_NUTZ_MAX], q[RR_NUTZ_MAX];
    size_t n, ab = 0;
    uint16_t w[RR_ANZ_WORTE], z[RR_ANZ_WORTE], vp = 0;
    uint8_t k = 0;
    for (int i = 0; i < RR_ANZ_WORTE; i++) w[i] = (uint16_t)(0x1234 + 0x101 * i);
    n = rr_pack_anz_schreiben(0x3000, w, RR_ANZ_WORTE, p);
    PRUEF(n == 2 + 2 * RR_ANZ_WORTE && rr_unpack_anz_schreiben(p, n, &vp, z, &k) && vp == 0x3000 && k == RR_ANZ_WORTE);
    PRUEF(memcmp(w, z, sizeof(w)) == 0);
    PRUEF(!rr_unpack_anz_schreiben(p, n - 1, &vp, z, &k) && !rr_unpack_anz_schreiben(p, 2, &vp, z, &k));
    PRUEF(rr_pack_anz_schreiben(0x3000, w, 0, p) == 0 && rr_pack_anz_schreiben(0x3FFF, w, 2, p) == 0);
    PRUEF(rr_anz_vp_erlaubt(0x1107, 29) && !rr_anz_vp_erlaubt(0x1107, 30) && !rr_anz_vp_erlaubt(0x1106, 1) && !rr_anz_vp_erlaubt(0x1001, 1));
    PRUEF(!rr_anz_vp_erlaubt(0x0084, 2) && !rr_anz_vp_erlaubt(0xFFFF, 2));
    PRUEF(rr_anz_taste_esp(26) && rr_anz_taste_esp(100) && !rr_anz_taste_esp(47) && !rr_anz_taste_esp(48) && !rr_anz_taste_esp(1));
    PRUEF(rr_anz_seite_esp(21) && !rr_anz_seite_esp(2) && !rr_anz_seite_esp(3) && !rr_anz_seite_esp(61) && !rr_anz_seite_esp(RR_SEITE_OHNE_ESP));
    rr_anzeige_t a = {RR_ANZ_TASTE, 21, 0x0203}, b;
    n = rr_pack_anzeige(&a, p);
    PRUEF(n == 4 && rr_unpack_anzeige(p, n, &b) && b.art == a.art && b.seite == 21 && b.taste == 0x0203 && !rr_unpack_anzeige(p, 3, &b));
    // Diagnose und Lader: Aus lauter verschiedenen Bytes entpackt und wieder gepackt kommt dasselbe heraus
    for (int i = 0; i < RR_NUTZ_MAX; i++) p[i] = (uint8_t)(i * 7 + 3);
    rr_diag_t d;
    memset(&d, 0, sizeof(d));
    n = rr_pack_diag(&d, q);
    PRUEF(rr_unpack_diag(p, n, &d) && rr_pack_diag(&d, q) == n && memcmp(p, q, n) == 0 && !rr_unpack_diag(p, n + 1, &d));
    rr_lader_antwort_t l;
    PRUEF(rr_unpack_lader_antwort(p, RR_LADER_FEST, &l, &ab) && ab == RR_LADER_FEST);
    PRUEF(rr_pack_lader_antwort(&l, q) == RR_LADER_FEST && memcmp(p, q, RR_LADER_FEST) == 0);
    PRUEF(!rr_unpack_lader_antwort(p, RR_LADER_FEST - 1, &l, &ab) && !rr_unpack_lader_antwort(p, RR_LADER_FEST + 4, &l, &ab));
    p[0] = RR_L_LESEN;
    PRUEF(rr_unpack_lader_antwort(p, RR_LADER_FEST + RR_LADER_BLOCK, &l, &ab) && RR_LADER_FEST + RR_LADER_BLOCK <= RR_NUTZ_MAX);
}

static void test_einstellungsliste(void)
{
    for (int i = 0; i < RR_E_ANZAHL; i++) {
        const rr_einst_info_t *x = rr_einst_info((uint16_t)i);
        PRUEF(x && x->name && x->min <= x->werk && x->werk <= x->max);
        PRUEF(rr_einst_suchen(x->name) == i);   // Namen eindeutig
    }
    PRUEF(rr_einst_info(RR_E_ANZAHL) == NULL);
    // Sicherheitsgrenzen: Übertemperatur liegt über dem höchsten Sollwert
    PRUEF(rr_einst_info(RR_E_TMAX_KAFFEE)->max > rr_einst_info(RR_E_SOLL_KAFFEE)->max);
    PRUEF(rr_einst_info(RR_E_TMAX_DAMPF)->max > rr_einst_info(RR_E_SOLL_DAMPF)->max);
    PRUEF(rr_einst_info(RR_E_NTC_K_R25)->werk == 0);   // ab Werk keine Kennlinie
    for (int f = 1; f < RR_F_ANZAHL; f++) PRUEF(strcmp(rr_fehler_text(f), "Unbekannter Fehler") != 0);
    PRUEF(RR_F_ANZAHL <= 32);
    PRUEF(strstr(rr_fehler_text(RR_F_HR_ZIEHT_NICHT), "F3") != NULL && strstr(rr_fehler_text(RR_F_HR_KLEBT), "klebt") != NULL);
    PRUEF(rr_einst_suchen("wandler_ma_pro_v") < 0);   // Klappwandler entfallen
}

int main(void)
{
    test_crc();
    test_cobs();
    test_status_rundlauf();
    test_stoerungen();
    test_kleine_nachrichten();
    test_geraetekennung();
    test_originalplatine();
    test_einstellungsliste();
    uint8_t p[RR_NUTZ_MAX];
    rr_status_t s = {0};
    printf("rr_test: %s (STATUS %zu Byte, Einstellungen %d)\n", fehler ? "FEHLER" : "OK", rr_pack_status(&s, p), RR_E_ANZAHL);
    return fehler ? 1 : 0;
}
