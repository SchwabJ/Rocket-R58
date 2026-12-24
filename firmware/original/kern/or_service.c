// Service: der Einrichtungsassistent schaltet im Standby einen Ausgang nach dem anderen kurz ein (RR_B_SERVICE, RR_B_AUSGANG).
// Er geht nie an der Ausgangsstufe vorbei: Hier steht nur, was der ESP gerade verlangt und wie lange noch. Heizungen laufen über
// Stellgröße und Heizfenster (or_regler.c), das Füllen mit Marke und Zeitkonto über fuellen_100ms(), das letzte Wort hat
// ausgang_10ms() (or_kern.c). Alle Bedingungen gelten beim Einschalten und danach alle 10 ms, sonst ist der Ausgang aus.
//   - Pumpe, Ventile und Füllen 5 s, Heizung 2 s je Befehl. Ein neuer Befehl für denselben Ausgang beginnt die Frist von vorn.
//   - Je Heizung zusammen höchstens 10 s, dann erst wieder nach 50 s ohne Unterbrechung aus: nie mehr als 10 s in 60 s.
//   - Heizen nur, wenn BEIDE Fühler gültig und unter 90 °C sind: Sind sie vertauscht, gilt die Grenze so trotzdem.
#include "or_intern.h"

#define FRIST_WASSER 50           // 100-ms-Läufe
#define FRIST_HEIZUNG 20
#define HEIZ_MAX_DS 100
#define HEIZ_ERHOLUNG_DS 500
#define T_MAX 9000                // 0,01 °C
#define RUHE_DS 6000              // 10 min ohne Befehl: Ende

static OR_NULL uint8_t laeuft;            // verlangter Ausgang + 1, 0 = keiner
static uint8_t frist_ds;
static uint8_t heiz_ds[2];
static uint16_t kalt_ds[2];       // so lange ist die Heizung schon aus
static uint16_t ruhe_ds;

void or_service_init(uint8_t ursache)
{
    laeuft = frist_ds = 0;
    heiz_ds[0] = heiz_ds[1] = ursache == 1 ? 0 : HEIZ_MAX_DS;   // nur nach Netz-Ein: Mit dem Befehl NEUSTART ließe sich die Grenze sonst umgehen
    kalt_ds[0] = kalt_ds[1] = 0;
    ruhe_ds = 0;
}

static uint8_t sperre(uint8_t nr) OR_STAPEL       // RR_OK oder der Grund, aus dem der Ausgang nicht laufen darf
{
    if (!OR_WACHT(OR_P_SERVICE)) return RR_OK;
    // Die Pumpe darf bei gehobenem Hebel laufen: Erst er öffnet an der E61-Gruppe den Weg zur Brühgruppe, und nur dort sieht man in der
    // Einrichtung, dass der Kaffeekessel voll ist
    if (or_hebel && nr != RR_A_PUMPE) return RR_URSACHE_BESTEHT;
    if (nr >= RR_A_SSR_KAFFEE) {
        if (!or_t_ok[KAFFEE] || !or_t_ok[DAMPF] || or_t[KAFFEE] >= T_MAX || or_t[DAMPF] >= T_MAX) return RR_URSACHE_BESTEHT;
        if (or_sonde[0] != RR_S_NASS) return RR_URSACHE_BESTEHT;
        nr -= RR_A_SSR_KAFFEE;
        return heiz_ds[nr] >= HEIZ_MAX_DS ? RR_GRENZE : RR_OK;
    }
    if (nr == (OR_W(WASSERQUELLE) ? RR_A_FESTWASSER : RR_A_TANKVENTIL)) return RR_ABGELEHNT;   // Ventil der anderen Wasserquelle
    if (or_tank_leer()) return RR_URSACHE_BESTEHT;
    // Läuft das Füllen schon, darf die Sonde nass sein: fuellen_100ms() beendet es nach dem Nachlauf
    if (nr == RR_A_FUELLVENTIL && (!OR_W(DAMPF_AN) || (or_sonde[0] != RR_S_TROCKEN && !(or_sonde[0] == RR_S_NASS && or_fuellt)))) return RR_URSACHE_BESTEHT;
    return or_pumpe_pause ? RR_GRENZE : RR_OK;
}

uint8_t or_service_befehl(int32_t arg)
{
    if (arg != 0 && arg != 1) return RR_GRENZE;
    if (or_verriegelt) return RR_FEHLER_AKTIV;
    if (or_zustand != RR_Z_SERVICE && (!arg || or_zustand != RR_Z_STANDBY)) return RR_FALSCHER_ZUSTAND;
    laeuft = 0;
    ruhe_ds = 0;
    or_zustand_setzen(arg ? RR_Z_SERVICE : RR_Z_STANDBY);
    return RR_OK;
}

uint8_t or_service_ausgang(int32_t arg) OR_STAPEL
{
    uint8_t nr = (uint8_t)((uint16_t)arg >> 8), an = (uint8_t)arg, e;
    if (or_zustand != RR_Z_SERVICE) return RR_FALSCHER_ZUSTAND;
    if (arg < 0 || arg > 0x7FFF || nr > RR_A_SSR_DAMPF || an > 1) return RR_ABGELEHNT;
    ruhe_ds = 0;
    if (!an) {
        if (laeuft == nr + 1) laeuft = 0;
        return RR_OK;
    }
    if (laeuft && laeuft != nr + 1) return RR_ABGELEHNT;     // immer nur einer
    e = sperre(nr);
    if (e != RR_OK) return e;
    laeuft = nr + 1;
    frist_ds = nr >= RR_A_SSR_KAFFEE ? FRIST_HEIZUNG : FRIST_WASSER;
    return RR_OK;
}

// Was gerade laufen darf, als OR_A_*. Die Partner gehören dazu: keine Pumpe ohne Einlass, kein Ventil ohne Pumpe
uint8_t or_service_soll(void)
{
    static const uint8_t bit[6] = {OR_A_PUMPE, OR_A_PUMPE | OR_A_EV_C, OR_A_PUMPE, OR_A_PUMPE, OR_A_SSR_KAFFEE, OR_A_SSR_DAMPF};
    uint8_t b;
    if (or_zustand != RR_Z_SERVICE || or_verriegelt || !laeuft) return 0;
    b = bit[laeuft - 1];
    if (b & OR_A_PUMPE) b |= OR_W(WASSERQUELLE) ? OR_A_EV_TAN : OR_A_EV_R;
    return b;
}

void or_service_10ms(void)
{
    if (or_zustand != RR_Z_SERVICE) laeuft = 0;
    else if (!or_verbunden && OR_WACHT(OR_P_SERVICE)) {
        laeuft = 0;
        or_zustand_setzen(RR_Z_STANDBY);
    } else if (laeuft && sperre((uint8_t)(laeuft - 1)) != RR_OK) laeuft = 0;
}

void or_service_100ms(void)
{
    uint8_t i, a = or_aus;
    for (i = 0; i < 2; i++) {
        if (a & (i ? OR_A_SSR_DAMPF : OR_A_SSR_KAFFEE)) {
            kalt_ds[i] = 0;
            if (or_zustand == RR_Z_SERVICE && heiz_ds[i] < HEIZ_MAX_DS) heiz_ds[i]++;
        } else if (++kalt_ds[i] >= HEIZ_ERHOLUNG_DS) kalt_ds[i] = heiz_ds[i] = 0;
    }
    if (or_zustand != RR_Z_SERVICE) return;
    if (!OR_WACHT(OR_P_SERVICE)) return;
    if (!frist_ds || --frist_ds == 0) laeuft = 0;
    if (++ruhe_ds >= RUHE_DS) or_zustand_setzen(RR_Z_STANDBY);
}
