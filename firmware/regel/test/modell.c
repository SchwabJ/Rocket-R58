#include "modell.h"

#include <math.h>
#include <string.h>

void modell_init(modell_t *m, double t)
{
    memset(m, 0, sizeof(*m));
    for (int i = 0; i < 2; i++) m->tw[i] = m->ts[i] = t;
    m->rate100[0] = 0.36;
    m->bezug_ml_s = 2;
    m->rate100[1] = 0.17;
    m->verlust[0] = 4.0e-4;
    m->verlust[1] = 2.5e-4;
    m->tau_heiz = 8;
    m->tau_fuehler = 4;
    m->t_umg = t;
    m->t_zulauf = 15;
    m->pegel = 1.4;
    m->pegel_voll = 1.8;
    m->t_siede = 98.95;   // ≈ 300 m
    m->r25 = 50000;
    m->b = 3950;
    m->strom_ok = true;
    m->schalter = true;
    m->i_k = 5.2;
    m->i_d = 6.1;
    m->i_grund = 0.25;
    m->i_pumpe = 0.6;
    m->leck_promille = 1000;
    m->t_platine = t + 5;
    m->frei_mv = 0;
    m->rauschen = 0.002;
    m->zufall = 12345;
    m->netz_hz = 50;
    m->netz_puls_ms = 8;
    m->netz_lese_alt = -10;
    m->netz_pins = 0x03u;
}

static double zufall_pm1(modell_t *m)
{
    m->zufall = m->zufall * 1664525u + 1013904223u;
    return (double)(m->zufall >> 8) / (double)(1u << 23) - 1.0;
}

static double ntc_r(const modell_t *m, double t) { return m->r25 * exp(m->b * (1.0 / (t + 273.15) - 1.0 / 298.15)); }

// Netz hinter dem Hauptrelais (L-Kontakt zu und Hauptsicherung F3 heil)
static bool netz_hinter(const modell_t *m) { return m->hr_zu && !m->f3_aus; }

// Ein Abtastschritt des TIM15-Interrupts zur Modellzeit t (ms): Pinpegel aus Netzphase und Signal, fallende Flanken zählen
static void netz_abtasten(modell_t *m, int32_t t)
{
    double periode = 1000.0 / m->netz_hz;
    double ph = fmod((double)t - m->netz_phase_ms, periode);
    if (ph < 0) ph += periode;
    bool puls = ph < m->netz_puls_ms;
    bool sig[2] = {m->schalter, (netz_hinter(m) || m->hr_klebt) && !m->f3_aus && !m->rueck_defekt};
    uint8_t pins = 0x03u;
    for (int i = 0; i < 2; i++)
        if (sig[i] && puls) pins &= (uint8_t)~(1u << i);
    uint8_t fallend = (uint8_t)(m->netz_pins & (uint8_t)~pins);
    for (int i = 0; i < 2; i++)
        if (fallend & (1u << i)) {
            m->netz_flanke_bei[i] = m->netz_abtast_n;
            m->netz_zaehler[i]++;
        }
    m->netz_pins = pins;
    m->netz_abtast_n++;
}

#define MODELL_LASTEN                                                                                          \
    ((1u << RR_A_PUMPE) | (1u << RR_A_FUELLVENTIL) | (1u << RR_A_FESTWASSER) | (1u << RR_A_TANKVENTIL) |        \
     (1u << RR_A_SSR_KAFFEE) | (1u << RR_A_SSR_DAMPF))

double modell_strom(const modell_t *m, const rk_ausgang_t *a)
{
    if (!netz_hinter(m)) return m->i_ohne_hr;   // U14 liegt vor K6: ohne Kontakt kein Strom
    double i = m->i_grund;
    if (a->bits & (1u << RR_A_PUMPE)) i += m->i_pumpe;
    bool k = (a->bits & (1u << RR_A_SSR_KAFFEE)) || m->ssr_klebt[0];
    bool d = (a->bits & (1u << RR_A_SSR_DAMPF)) || m->ssr_klebt[1];
    if (k) i += m->i_k;
    if (d) i += m->i_d;
    return i;
}

void modell_eingang(modell_t *m, rk_eingang_t *e, uint32_t jetzt)
{
    memset(e, 0, sizeof(*e));
    for (int i = 0; i < 2; i++) {
        e->r_ntc[i] = (float)(ntc_r(m, m->ts[i]) * (1.0 + m->rauschen * zufall_pm1(m)));
        if (m->ntc_offen[i]) e->r_ntc[i] = 1e9f;
        if (m->ntc_kurz[i]) e->r_ntc[i] = -1.0f;
    }
    e->r_ntc[2] = 1e9f;
    e->t_platine = (float)m->t_platine;
    e->sonde_neu = jetzt % 100 == 0;
    e->sonde_hub[0] = m->sonde_tot ? RR_U16_UNGUELTIG : (m->pegel >= 1.0 ? 2000 : 8000);
    e->sonde_hub[1] = RR_U16_UNGUELTIG;
    e->leck_neu = jetzt % 2000 == 0;
    e->leck_roh = (uint16_t)(m->leck_promille * MODELL_LECK_TROCKEN / 1000.0);   // Rohwert; Bezug ist die Einstellung leck_trocken
    e->v5_mv = 5000;
    e->vdda_mv = 3300;
    e->strom_ok = m->strom_ok;
    e->strom_mitte_mv = 1500;
    // Optokoppler: Abtastung je ms bis zum Lesezeitpunkt (während eines Flash-Stillstands keine), Auswertung wie
    // hal_netz_lesen: Flanken seit dem letzten Lesen, Alter der letzten Flanke, abgetastete ms
    int32_t lese = (int32_t)jetzt;
    if (m->netz_lese_zittern) lese += (int32_t)((m->zufall >> 16) % 3u) - 1;
    if (m->flash_ms <= 0)
        for (int32_t t = m->netz_lese_alt + 1; t <= lese; t++) netz_abtasten(m, t);
    m->netz_lese_alt = lese;
    for (int i = 0; i < 2; i++) {
        uint8_t n = (uint8_t)(m->netz_zaehler[i] - m->netz_zaehler_alt[i]);
        if (n >= 1) e->netz_flanken |= (uint8_t)(1u << i);
        if (n >= 2) e->netz_mehrere |= (uint8_t)(1u << i);
        e->netz_flanke_ms[i] = (uint16_t)(m->netz_abtast_n - m->netz_flanke_bei[i]);
        m->netz_zaehler_alt[i] = m->netz_zaehler[i];
    }
    e->netz_abtast_ms = (uint16_t)(m->netz_abtast_n - m->netz_abtast_alt);
    m->netz_abtast_alt = m->netz_abtast_n;
    e->frei_mv = (uint16_t)m->frei_mv;
    e->hebel_roh = m->hebel;   // Testpolarität: oben = high (hebel_oben_pegel = 2)
    e->fluss_impulse = m->fluss;
    e->waage_roh = INT32_MIN;
    e->flash_aktiv = m->flash_ms > 0;
}

void modell_schritt(modell_t *m, const rk_ausgang_t *a, double dt)
{
    // Reihenfolge an der Netzseite mitschreiben (Kontaktzustand dieses Schritts gegen die Ansteuerung der Lasten)
    bool last = (a->bits & MODELL_LASTEN) != 0;
    if (last && !m->hr_zu) m->last_ohne_hr++;
    if (last) m->letzte_last_ms = m->zeit_ms;
    // Hauptrelais: zieht nach einem Takt (Ansprechzeit ≤ 15 ms), nur mit Spulenspannung 5V_FREI
    bool zu = (a->hauptrelais && m->frei_mv > 4000 && !m->hr_defekt) || m->hr_klebt;
    if (zu != m->hr_zu) {
        m->hr_schaltungen++;
        // Abfall durch den Flash-Stillstand (5V_FREI weg): unter Last nur, wenn im selben Takt noch eine Last an war
        double grenze = m->flash_ms > 0 ? 10.0 : 25.0;
        if (!zu && m->zeit_ms - m->letzte_last_ms < grenze) m->hr_auf_unter_last++;
        if (zu && last) m->hr_zu_unter_last++;
    }
    m->hr_zu = zu;
    m->zeit_ms += dt * 1000.0;
    bool netz = netz_hinter(m);
    bool pumpe = netz && (a->bits & (1u << RR_A_PUMPE));
    bool fuell = netz && (a->bits & (1u << RR_A_FUELLVENTIL));
    bool quelle = netz && (a->bits & ((1u << RR_A_FESTWASSER) | (1u << RR_A_TANKVENTIL)));
    if (pumpe) m->pumpe_ms += (uint32_t)(dt * 1000 + 0.5);
    for (int i = 0; i < 2; i++) {
        bool ssr = netz && ((a->bits & (1u << (RR_A_SSR_KAFFEE + i))) || m->ssr_klebt[i]);
        double p = (ssr && !m->heizung_defekt[i]) ? m->rate100[i] : 0.0;
        m->q[i] += (p - m->q[i]) * dt / m->tau_heiz;
        double d = m->q[i] - m->verlust[i] * (m->tw[i] - m->t_umg);
        m->tw[i] += d * dt;
    }
    // Bezug: kaltes Wasser in 0,58 l, nur mit Pumpe, Quelle und offenem Hebel
    if (pumpe && quelle && m->hebel) {
        m->tw[0] += (m->t_zulauf - m->tw[0]) * (m->bezug_ml_s / 580) * dt;
        m->fluss_rest += m->bezug_ml_s * dt * 1.9;   // 1,9 Impulse je ml (Test)
        while (m->fluss_rest >= 1) {
            m->fluss++;
            m->fluss_rest -= 1;
        }
    }
    // Füllen: 25 ml/s in den Dampfkessel
    if (pumpe && fuell && quelle) {
        double zu = 0.025 * dt;
        m->tw[1] = (m->tw[1] * m->pegel + m->t_zulauf * zu) / (m->pegel + zu);
        m->pegel += zu;
    }
    // Dampfkessel: bei offenem Hahn Siedeplateau, Überschuss verdampft
    if (m->hahn_offen && m->tw[1] > m->t_siede) {
        double ueber = m->tw[1] - m->t_siede;
        m->pegel -= ueber * m->pegel * 4186.0 / 2.26e6;
        m->tw[1] = m->t_siede;
    }
    if (m->pegel < 0) m->pegel = 0;
    for (int i = 0; i < 2; i++) {
        m->ts[i] += (m->tw[i] - m->ts[i]) * dt / m->tau_fuehler;
        if (m->tw[i] > m->tmax[i]) m->tmax[i] = m->tw[i];
    }
    // Freigabe: Ladungspumpe τ 10 ms
    double ziel = a->lebenszeichen ? 5000 : 0;
    if (m->frei_klebt) ziel = 5000;
    if (m->frei_fehlt) ziel = 0;
    if (m->flash_ms > 0) {   // CPU steht, Lebenszeichen stockt
        ziel = m->frei_klebt ? 5000 : 0;
        m->flash_ms -= dt * 1000;
    }
    m->frei_mv += (ziel - m->frei_mv) * (1 - exp(-dt / 0.010));
    bool k = (a->bits & (1u << RR_A_SSR_KAFFEE)), dd = (a->bits & (1u << RR_A_SSR_DAMPF));
    if (k != m->ssr_alt[0]) m->ssr_wechsel[0]++;
    if (dd != m->ssr_alt[1]) m->ssr_wechsel[1]++;
    m->ssr_alt[0] = k;
    m->ssr_alt[1] = dd;
    if (k && dd) m->beide_ssr_gesehen = true;
    double i = modell_strom(m, a);
    if (i > m->imax) m->imax = i;
}
