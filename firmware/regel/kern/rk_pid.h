// PID je Kessel (Entwurf §6.4): D auf die Messung, bedingte Integration (Anti-Windup), Vorsteuerung,
// Ausgang 0..100 %. Abtastung fest 100 ms.
#pragma once
#include <stdbool.h>

typedef struct {
    float kp, ki, kd;     // %/K, %/(K·s), %·s/K
    float i;              // Integratoranteil in %
    float ist_alt;        // letzte Messung für den D-Anteil
    float d_filter;       // gefilterter D-Anteil
    bool erster;
    float ausgang;
    float anteil_p, anteil_d, anteil_vor;   // letzte Anteile in % (für die Anzeige; I steht in i)
} rk_pid_t;

#define RK_PID_DT 0.1f

void rk_pid_init(rk_pid_t *p, float kp, float ki, float kd);
void rk_pid_parameter(rk_pid_t *p, float kp, float ki, float kd);   // ohne Rücksetzen
void rk_pid_ruecksetzen(rk_pid_t *p);
// Ein Schritt. vorsteuerung in %, grenze = höchster erlaubter Ausgang (z. B. 50 % beim Einrichten).
float rk_pid_schritt(rk_pid_t *p, float soll, float ist, float vorsteuerung, float grenze);

// Zeitproportionale Ansteuerung: 1-s-Fenster in 100 Schritten zu 10 ms.
#define RK_FENSTER_SCHRITTE 100
