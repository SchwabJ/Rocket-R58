// Einstellungen des Regelrechners: EINE Liste für STM32 und S3 (X-Makro).
// Der STM32 setzt min/max selbst durch und speichert die Werte im Flash. Der S3 nutzt die Namen für JSON/Web.
// Spalten: Schlüssel, Name (JSON), Minimum, Maximum, Werkswert, Einheit, sicherheitsrelevant (1 = nur bei Standby änderbar)
// Werte sind int32. Temperaturen in 0,01 °C, Zeiten wie angegeben, Faktoren ×1000.
// Neue Einstellung = neue Zeile AM ENDE (Schlüssel bleiben stabil, sonst passt der Flash-Inhalt nicht mehr).
// Entfällt eine Zeile, verschieben sich die Schlüssel dahinter: dann RK_EINST_LAYOUT erhöhen (rk_einst.h), damit ein
// altes Abbild nicht verschoben geladen wird (wandler_ma_pro_v entfallen, Layout 2).
#pragma once

// Hauptsicherung F3: Littelfuse 0215012, 5 × 20 mm, träge (T), 12 A, im L-Pfad vor K6/U14. EINZIGE Stelle für ihren
// Nennstrom. Daraus folgt die Obergrenze der Stromgrenze der Lastverteilung (Einstellung strom_max_ma, Maximum und Werk):
// zulässiger Dauerstrom = Nennstrom x 0,75 (Dauerlast höchstens 75 % des Nennstroms, Littelfuse Fuseology)
// x 0,955 (Re-rating bei 70 °C Umgebung im Gehäuse, Littelfuse-Kurve für die Reihe 215) = 8.595 mA, auf 100 mA gerundet
// 8.600 mA. Liegt der gemessene Gesamtstrom trotz Drosselung länger als 2 s darüber, schaltet der Kern den Dampfkessel ab und
// meldet F23 (rk_kern.c strom_10ms). Die Werkzeuge einst_tabelle.py, handbuch_bauen.py und der Simulator rechnen die
// Defines dieser Datei mit (nur ganze Zahlen, + - * / und Klammern).
#define RR_F3_NENN_MA 12000
#define RR_STROM_GRENZE_MA ((RR_F3_NENN_MA * 3 / 4 * 955 / 1000 + 50) / 100 * 100)

#define RR_EINST_LISTE(X) \
    /* Sollwerte und Betrieb */ \
    X(RR_E_SOLL_KAFFEE,       "soll_kaffee",        4000,  10000,  9300, "0,01 °C", 0) \
    X(RR_E_SOLL_DAMPF,        "soll_dampf",         4000,  13000, 12200, "0,01 °C", 0) \
    X(RR_E_DAMPF_AN,          "dampf_an",              0,      1,     1, "bool", 0) \
    X(RR_E_ECO_AN,            "eco_an",                0,      1,     0, "bool", 0) \
    X(RR_E_ECO_NACH_MIN,      "eco_nach_min",          5,    240,    30, "min", 0) \
    X(RR_E_ECO_ABSENKUNG,     "eco_absenkung",       500,   4000,  2000, "0,01 K", 0) \
    X(RR_E_AUTO_STANDBY_MIN,  "auto_standby_min",      0,    600,   120, "min (0 = aus)", 0) \
    X(RR_E_OFFSET_KAFFEE,     "offset_kaffee",      -500,    500,     0, "0,01 K", 1) \
    X(RR_E_OFFSET_DAMPF,      "offset_dampf",       -500,    500,     0, "0,01 K", 1) \
    /* Wasser */ \
    X(RR_E_WASSERQUELLE,      "wasserquelle",          0,      1,     0, "0 = Wassernetz, 1 = Behälter", 1) \
    X(RR_E_FUELLZEIT_MAX_S,   "fuellzeit_max_s",      20,    180,    30, "s", 1) \
    X(RR_E_FUELL_NACHLAUF_MS, "fuell_nachlauf_ms",     0,   3000,  1000, "ms", 1) \
    X(RR_E_FUELL_VERZ_MS,     "fuell_verzoegerung_ms", 500, 10000,  2000, "ms", 1) \
    X(RR_E_SONDE_SCHWELLE,    "sonde_schwelle",      500,   9500,  5000, "0,01 % Hub", 1) \
    /* Bezug und Pumpe */ \
    X(RR_E_BEZUG_MAX_S,       "bezug_max_s",          30,    300,   120, "s", 0) \
    X(RR_E_VORBRUEHEN_AN,     "vorbruehen_an",         0,      1,     0, "bool", 0) \
    X(RR_E_VORBRUEHEN_MS,     "vorbruehen_ms",       500,   8000,  2000, "ms", 0) \
    X(RR_E_VORBRUEHEN_PAUSE,  "vorbruehen_pause_ms", 500,  10000,  3000, "ms", 0) \
    X(RR_E_PUMPE_MAX_LAUF_S,  "pumpe_max_lauf_s",     60,    900,   240, "s je Fenster", 1) \
    X(RR_E_PUMPE_FENSTER_S,   "pumpe_fenster_s",     120,   1800,   360, "s", 1) \
    X(RR_E_SPUEL_ZYKLEN,      "spuel_zyklen",          1,     20,     5, "", 0) \
    X(RR_E_SPUEL_AN_S,        "spuel_an_s",            2,     30,    10, "s", 0) \
    X(RR_E_SPUEL_AUS_S,       "spuel_aus_s",           2,     60,    10, "s", 0) \
    /* Regler (×1000) */ \
    X(RR_E_K_KP,              "kaffee_kp",            10, 200000, 15000, "%/K ×1000", 1) \
    X(RR_E_K_KI,              "kaffee_ki",             0,  20000,   300, "%/(K·s) ×1000", 1) \
    X(RR_E_K_KD,              "kaffee_kd",             0, 2000000, 60000, "%·s/K ×1000", 1) \
    X(RR_E_D_KP,              "dampf_kp",             10, 200000, 12000, "%/K ×1000", 1) \
    X(RR_E_D_KI,              "dampf_ki",              0,  20000,   200, "%/(K·s) ×1000", 1) \
    X(RR_E_D_KD,              "dampf_kd",              0, 2000000, 40000, "%·s/K ×1000", 1) \
    X(RR_E_VORSTEUER_PROZENT, "vorsteuerung_prozent",  0,    100,    30, "%", 0) \
    /* Fühler-Kennlinien (Beta-Modell), Pull-up je Lötbrücke */ \
    X(RR_E_NTC_K_R25,         "ntc_kaffee_r25",        0, 500000,     0, "Ohm (0 = unbekannt)", 1) \
    X(RR_E_NTC_K_B,           "ntc_kaffee_b",          0,   5000,     0, "K", 1) \
    X(RR_E_NTC_D_R25,         "ntc_dampf_r25",         0, 500000,     0, "Ohm (0 = unbekannt)", 1) \
    X(RR_E_NTC_D_B,           "ntc_dampf_b",           0,   5000,     0, "K", 1) \
    X(RR_E_NTC_3_R25,         "ntc3_r25",              0, 500000,     0, "Ohm (0 = unbekannt)", 1) \
    X(RR_E_NTC_3_B,           "ntc3_b",                0,   5000,     0, "K", 1) \
    X(RR_E_PULLUP_K,          "pullup_kaffee",      1000,  20000,  3300, "Ohm (JP1)", 1) \
    X(RR_E_PULLUP_D,          "pullup_dampf",       1000,  20000,  3300, "Ohm (JP2)", 1) \
    X(RR_E_PULLUP_3,          "pullup_ntc3",        1000,  20000,  3300, "Ohm (JP3)", 1) \
    X(RR_E_KENNLINIE_BELEGT,  "kennlinie_belegt",      0,      1,     0, "bool (Einrichtung oder Gegenprobe bestanden)", 1) \
    /* Schutzgrenzen (nur absenkbar unter die Firmware-Grenze) */ \
    X(RR_E_TMAX_KAFFEE,       "tmax_kaffee",        9000,  11200, 11200, "0,01 °C", 1) \
    X(RR_E_TMAX_DAMPF,        "tmax_dampf",        11500,  13200, 13200, "0,01 °C", 1) \
    /* Strom (Gesamtstrom der Maschine, U14) */ \
    X(RR_E_STROM_MAX_MA,      "strom_max_ma",       4000, RR_STROM_GRENZE_MA, RR_STROM_GRENZE_MA, "mA", 1) \
    X(RR_E_I_HEIZ_K_MA,       "i_heiz_kaffee_ma",      0,  16000,     0, "mA (gelernt, 0 = unbekannt)", 1) \
    X(RR_E_I_HEIZ_D_MA,       "i_heiz_dampf_ma",       0,  16000,     0, "mA (gelernt, 0 = unbekannt)", 1) \
    /* Gelernte Aufheizraten (für „Kessel trocken“) */ \
    X(RR_E_RATE_K,            "rate_kaffee_mk_s",     50,   5000,   330, "mK/s, Werk, Einrichtung lernt neu", 1) \
    X(RR_E_RATE_D,            "rate_dampf_mk_s",      50,   5000,   160, "mK/s, Werk, Einrichtung lernt neu", 1) \
    /* Zusatzfühler */ \
    X(RR_E_NTC3_AN,           "ntc3_an",               0,      1,     0, "bool", 0) \
    X(RR_E_LECK_AN,           "leck_an",               0,      1,     0, "bool", 1) \
    X(RR_E_DRUCK1_BEREICH,    "druck1_bereich_mbar",   0,  20000,     0, "mbar (0 = nicht angeschlossen)", 0) \
    X(RR_E_DRUCK2_BEREICH,    "druck2_bereich_mbar",   0,  20000,     0, "mbar (0 = nicht angeschlossen)", 0) \
    X(RR_E_DRUCK3_BEREICH,    "druck3_bereich_mbar",   0,  20000,     0, "mbar (0 = nicht angeschlossen)", 0) \
    X(RR_E_FLUSS_IMP_PRO_L,   "fluss_impulse_pro_l",   0,  10000,     0, "1/l (0 = kein Durchflussmesser)", 0) \
    X(RR_E_WAAGE_FAKTOR,      "waage_faktor",          0, 10000000,   0, "Zählwerte je g ×1000 (0 = keine Waage)", 0) \
    X(RR_E_HOEHE_M,           "hoehe_m",            -100,   3000,   300, "m über NN (Siedepunkt)", 1) \
    X(RR_E_EINRICHTUNG_OK,    "einrichtung_fertig",    0,      1,     0, "bool", 1) \
    X(RR_E_PUMPE_PWM_MODUS,   "pumpe_pwm_modus",       0,      2,     0, "0 = aus, 1 = PWM, 2 = Servo 50 Hz", 1) \
    /* Entkalken (Entwurf §6.5, Ablauf nach dem Gaggiuino-Muster: Pumpe an, Pause, Wiederholung) */ \
    X(RR_E_ENTKALK_ZYKLEN,    "entkalk_zyklen",        1,     50,    10, "", 0) \
    X(RR_E_ENTKALK_AN_S,      "entkalk_an_s",          5,    120,    30, "s", 0) \
    X(RR_E_ENTKALK_AUS_S,     "entkalk_aus_s",        10,    600,    60, "s", 0) \
    /* Anschlüsse (in der Einrichtung gelernt, RR_ES_ANSCHLUESSE) */ \
    X(RR_E_HEBEL_OBEN_PEGEL,  "hebel_oben_pegel",      0,      2,     0, "Rohpegel bei Hebel oben: 0 = unbekannt (Hebel gilt als unten), 1 = low, 2 = high", 1) \
    X(RR_E_LECK_TROCKEN,      "leck_trocken",          0,  65535,     0, "ADC-Rohwert des trockenen Lecksensors (0 = unbekannt, Überwachung nicht scharf)", 1) \
    /* Steuerausgang Pumpe J11 (PC8): wirkt nur, solange K1 die Pumpe schaltet; sonst 0 % */ \
    X(RR_E_PUMPE_PWM_HZ,      "pumpe_pwm_hz",       1000,  25000,  1000, "Hz (Modus 1)", 1) \
    X(RR_E_PUMPE_VORBR_PROZENT, "pumpe_vorbr_prozent", 0,    100,   100, "% beim Vorbrühen", 0) \
    X(RR_E_PUMPE_BEZUG_PROZENT, "pumpe_bezug_prozent", 0,    100,   100, "% im Bezug (gesteuert)", 0) \
    X(RR_E_PUMPE_RAMPE_MS,    "pumpe_rampe_ms",        0,  10000,     0, "ms Anstieg auf den Bezugswert", 0) \
    X(RR_E_PUMPE_SERVO_MIN_US, "pumpe_servo_min_us",  500,   2500,  1000, "µs bei 0 % (Modus 2)", 1) \
    X(RR_E_PUMPE_SERVO_MAX_US, "pumpe_servo_max_us",  500,   2500,  2000, "µs bei 100 % (Modus 2)", 1) \
    X(RR_E_PUMPE_DRUCK_SOLL,  "pumpe_druck_soll_mbar", 0,  12000,     0, "mbar (0 = gesteuert, sonst Druckregelung)", 0) \
    X(RR_E_PUMPE_DRUCK_SENSOR, "pumpe_druck_sensor",   1,      3,     1, "Drucksensor für die Regelung (1–3)", 0) \
    /* Originalplatine: gleicht den Takt des Chips nach, der ESP misst ihn an der Laufzeit im STATUS. Wirkt ab Neustart */ \
    X(RR_E_TAKT_KORREKTUR,    "takt_korrektur",      -30,     30,     0, "0,1 % (nur Originalplatine)", 1) \
    X(RR_E_SPRACHE,           "sprache",               0,      4,     2, "Sprache am Display: 0 = Italiano, 1 = English, 2 = Deutsch, 3 = Français, 4 = Svenska (nur Originalplatine)", 0) \
    /* Beide Heizungen zugleich: 100 = nie, 200 = beide voll. Kaffee zuerst, Dampf bekommt höchstens Summe minus Kaffee */ \
    X(RR_E_HEIZ_SUMME,        "heiz_summe_prozent",  100,    200,   100, "% beider Heizungen zusammen, 100 = nie gleichzeitig (nur Originalplatine)", 1)

typedef enum {
#define RR_X(k, n, mi, ma, w, e, s) k,
    RR_EINST_LISTE(RR_X)
#undef RR_X
    RR_E_ANZAHL
} rr_einst_t;
