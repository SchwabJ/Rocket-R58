// Takt des Rocket-Chips gegen den Quarz des ESP. Siehe include/n_takt.h.
//
// Eine Probe ist (Uhr von N, laufzeit_ms des Chips). Der Rahmen kommt immer zu spät an, nie zu früh: Verzögerung lässt den
// Chip nachgehen. Je Fenster zählt darum die Probe, in der er am weitesten vorgeht. Die Steigung der Ausgleichsgeraden
// durch diese Proben ist die Abweichung des Takts.
#include "n_takt.h"

#include <math.h>
#include <string.h>

#include "rr_protokoll.h"

#define VERSATZ_MS 2000            // weiter weg als das (und 20 % der Zeit dazwischen) ist kein Takt, sondern ein Sprung
#define START_MS 5000              // N und Chip bekommen zusammen Strom, die Uhr von N beginnt etwas später
#define UMSETZEN_MS 1000000000     // Bezugspunkt nachziehen, lange bevor int32_t überläuft
#define MIN_FENSTER 3              // darunter keine Gerade mit Streuung
#define GUT_PROMILLE 0.5           // halbe Schrittweite von takt_korrektur

void ntk_init(ntk_t *t) { memset(t, 0, sizeof *t); }

void ntk_neu(ntk_t *t)
{
    t->n = t->naechstes = 0;
    t->laeuft = t->fenster_da = false;
}

static void umsetzen(ntk_t *t)
{
    const int j = (t->naechstes + NTK_FENSTER - 1) % NTK_FENSTER;   // jüngstes Fenster wird der neue Bezugspunkt
    const int32_t bei = t->bei_ms[j], vor = t->vor_ms[j];
    t->beginn_ms += bei;
    t->beginn_chip += (uint32_t)(bei + vor);
    for (int i = 0; i < t->n; i++) {
        t->bei_ms[i] -= bei;
        t->vor_ms[i] -= vor;
    }
}

static void fenster_schliessen(ntk_t *t)
{
    if (!t->fenster_da) return;
    t->vor_ms[t->naechstes] = t->fenster_vor_ms;
    t->bei_ms[t->naechstes] = t->fenster_bei_ms;
    t->naechstes = (uint16_t)((t->naechstes + 1) % NTK_FENSTER);
    if (t->n < NTK_FENSTER) t->n++;
    t->fenster_da = false;
    if (t->bei_ms[(t->naechstes + NTK_FENSTER - 1) % NTK_FENSTER] >= UMSETZEN_MS) umsetzen(t);
}

static void neustart(ntk_t *t)
{
    t->neustarts++;
    t->korr_da = false;            // die HAL liest die Einstellung beim Start: Der nächste gelesene Wert gilt
    t->korr_offen = false;
    t->korr_aus = false;
    t->start_gesehen = true;
    ntk_neu(t);
}

void ntk_status(ntk_t *t, uint32_t laufzeit_ms, int64_t ms)
{
    if (t->letzte_da) {
        const int64_t dn = ms - t->letzte_ms;
        const int32_t dc = (int32_t)(laufzeit_ms - t->letzte_chip);   // über den Überlauf nach 49,7 Tagen hinweg richtig
        const int64_t erlaubt = VERSATZ_MS + dn / 5;
        if (dc < 0 || dc < dn - erlaubt || dc > dn + erlaubt) {
            // Rückwärts läuft die Uhr des Chips nie. Und wer dazwischen neu begonnen hat, läuft höchstens so lange wie die
            // Lücke. Sonst kamen nur alte Rahmen im Stau an, dann ist bloß die Messung hin.
            if (dc < 0 || laufzeit_ms <= dn + erlaubt) neustart(t);
            else ntk_neu(t);
        } else if (dn > NTK_LUECKE_MS) {
            ntk_neu(t);
        }
    } else {
        t->start_gesehen = laufzeit_ms <= ms + START_MS;
    }
    t->letzte_da = true;
    t->letzte_ms = ms;
    t->letzte_chip = laufzeit_ms;
    if (!t->laeuft) {
        t->laeuft = true;
        t->beginn_ms = t->fenster_ab_ms = ms;
        t->beginn_chip = laufzeit_ms;
    }
    if (ms - t->fenster_ab_ms >= NTK_FENSTER_MS) {
        fenster_schliessen(t);
        t->fenster_ab_ms = ms;
    }
    const int32_t bei = (int32_t)(ms - t->beginn_ms);
    const int32_t vor = (int32_t)(laufzeit_ms - t->beginn_chip) - bei;
    if (!t->fenster_da || vor > t->fenster_vor_ms) {
        t->fenster_da = true;
        t->fenster_vor_ms = vor;
        t->fenster_bei_ms = bei;
    }
}

void ntk_korrektur(ntk_t *t, int wert)
{
    if (!t->korr_da) t->korr_wirkt = wert;   // erster gelesener Wert: mit ihm ist der Chip gestartet
    t->korr_da = true;
    t->korr = wert;
    t->korr_offen = wert != t->korr_wirkt;
}

void ntk_verworfen(ntk_t *t, bool aus)
{
    if (t->korr_aus == aus) return;
    t->korr_aus = aus;
    ntk_neu(t);                    // der Takt hat sich mitten im Lauf geändert
}

void ntk_ergebnis(const ntk_t *t, ntk_ergebnis_t *e)
{
    memset(e, 0, sizeof *e);
    e->korrektur = t->korr;
    e->korrektur_bekannt = t->korr_da;
    e->neustart_offen = t->korr_offen;
    e->verworfen = t->korr_aus;
    if (t->n < MIN_FENSTER) return;

    double mx = 0, my = 0;
    for (int i = 0; i < t->n; i++) {
        mx += t->bei_ms[i];
        my += t->vor_ms[i];
    }
    mx /= t->n;
    my /= t->n;
    double sxx = 0, sxy = 0, syy = 0;
    for (int i = 0; i < t->n; i++) {
        const double x = t->bei_ms[i] - mx, y = t->vor_ms[i] - my;
        sxx += x * x;
        sxy += x * y;
        syy += y * y;
    }
    if (sxx <= 0) return;
    const int juengstes = (t->naechstes + NTK_FENSTER - 1) % NTK_FENSTER;
    const int aeltestes = t->n < NTK_FENSTER ? 0 : t->naechstes;
    const double dauer_ms = t->bei_ms[juengstes] - t->bei_ms[aeltestes];
    const double steigung = sxy / sxx;
    double rest = syy - steigung * sxy;
    if (rest < 0) rest = 0;
    e->gemessen_s = (int)(dauer_ms / 1000);
    e->abweichung = steigung * 1000;
    e->abweichung_promille = (int)lround(e->abweichung);
    e->unsicherheit = 2000 * sqrt(rest / (t->n - 2) / sxx);
    if (e->unsicherheit < 2000 / dauer_ms) e->unsicherheit = 2000 / dauer_ms;   // beide Uhren sind auf 1 ms abgelesen
    e->guete = e->gemessen_s >= NTK_VERLAESSLICH_S && e->unsicherheit <= GUT_PROMILLE ? NTK_G_GUT : NTK_G_MISST;

    if (e->guete != NTK_G_GUT || !t->korr_da || t->korr_offen) return;
    // Ein verworfener Wert muss auch dann weg, wenn die Uhr ohne ihn stimmt: Er stört sonst nach jedem Netz-Ein erneut
    e->noetig = fabs(e->abweichung) >= NTK_NOETIG_PROMILLE || (t->korr_aus && t->korr);
    if (e->noetig && !t->start_gesehen && t->korr && !t->korr_aus) {
        // N hat neu begonnen, während der Chip weiterlief: Vielleicht steht die Korrektur erst im Speicher und wirkt noch nicht
        e->noetig = false;
        e->neustart_offen = true;
        return;
    }
    e->vorschlag_da = true;
    e->vorschlag = t->korr;
    if (!e->noetig) return;
    const int wirkt = t->korr_aus ? 0 : t->korr_wirkt;
    const int v = (int)lround(((1 + wirkt / 1000.0) / (1 + steigung) - 1) * 1000);
    const rr_einst_info_t *g = rr_einst_info(RR_E_TAKT_KORREKTUR);
    e->ausserhalb = v < g->min || v > g->max;
    e->vorschlag = v < g->min ? g->min : v > g->max ? g->max : v;
    if (t->korr_aus && e->vorschlag == t->korr) {      // der Wert ist richtig, verworfen wurde er wegen einer Störung: Er gilt nach dem Neustart
        e->noetig = e->vorschlag_da = e->ausserhalb = false;
        e->neustart_offen = true;
    }
}

int ntk_abweichung_promille(const ntk_t *t, int *gemessen_s)
{
    ntk_ergebnis_t e;
    ntk_ergebnis(t, &e);
    if (gemessen_s) *gemessen_s = e.gemessen_s;
    return e.abweichung_promille;
}
