// Leitung zur Maschine, je nach Board (main/boards/*.h):
//
// Mithören (Stufe 1a, Waveshare-Zero, AtomS3R): Zwei UARTs hören je eine Richtung der TFT-Leitung mit
//   (Pin 2 grün = Maschine → Display, Pin 3 weiß = Display → Maschine). Kein TX-Pin, N schreibt nie.
//
// Brücke (Brückenplatine): N sitzt zwischen Maschine und eigenem DWIN.
//   UART1 zur Maschine: N empfängt ihre Rahmen und antwortet wie das Original-Display (n_emul.c).
//     Gesendet wird NUR mit Sendefreigabe (CONFIG_N_SENDEFREIGABE_MASCHINE, Standard aus). Ohne sie wird der
//     TX-Pin nicht belegt (ein externer Pull-up hält die Leitung auf Ruhepegel) und N zählt nur, was es senden würde.
//     Die Antwort entsteht ohne die Kern-Sperre (eigene kleine Sperre), damit ein langer Web-Aufruf sie nicht
//     verzögert: das Original antwortet in ≤ 2 ms.
//   Trägerplatine Z1 (N_PLATINE_WAEHLBAR): Auf der Originalplatine kann statt der Originalsoftware unsere eigene Software
//     laufen. Sie spricht rr_protokoll wie der STM32 der Ersatzplatine. Welche Software antwortet, erkennt n_platine.c nur
//     durch Zuhören (oder die Einstellung platine.software legt es fest). Umgeschaltet wird nur in der Aufgabe, die diese
//     Leitung liest, zwischen zwei Lesedurchgängen (quelle_pruefen). Für beide Sprachen gibt es genau einen Weg zur
//     Maschine: nsw_senden. Es lässt nur durch, was zur erkannten und gerade hörbaren Software passt, und nur mit
//     Sendefreigabe. Der Regelrechner (n_regel) läuft unter der Kern-Sperre, die Display-Antworten weiter ohne sie.
//   Trägerplatine Z1 an CN4 (N_AN_CN4): Das Display hängt direkt an der Originalplatine (CN5). Es gibt keine
//     Display-Emulation, kein DWIN und keine Tastenfolgen, und nur die eigene Software ist zugelassen (feste Wahl
//     NSW_W_EIGEN). Schweigt CN4 oder spricht dort etwas anderes, geht kein Byte hinaus. Dieselbe Leitung trägt das Update
//     über den Lader im Chip (n_cn4.c, n_lader.c). Alles daran läuft unter der Kern-Sperre, auch das Tor: Es gibt hier keine
//     Display-Antwort, die auf 2 ms ankäme. Takt ≤ 10 ms.
//   UART2 zum DWIN: dwin.c.
//   Tastenfolgen der Absichten (Ein, Standby, Sollwerte, ECO, Dampfkessel): Sendeweg leitung_sendeweg, nur mit
//     Sendefreigabe. Der Kern übergibt die Folge unter seiner Sperre, n_tasten.c spielt sie unter der Sperre der
//     Emulation Schritt für Schritt ein (in der Aufgabe des Kanals, alle ≤ 20 ms). Einen Abbruch gibt die Aufgabe
//     danach unter der Kern-Sperre weiter (n_kern_absicht_scheitern). Beendet der Kern die Absicht vorher (ersetzt,
//     gescheitert, Sperre), bricht sendeweg_abbrechen die Folge ab. Reihenfolge der Sperren: Kern → Emulation,
//     nie umgekehrt.
//
// Brücke mit Original-Display (Kconfig „Original-Display durchreichen“, n_durch.c): Die Platine sitzt in der
//   aufgetrennten Leitung, das Original-Display hängt an J2. Jede Richtung reicht ihre Bytes roh und sofort weiter,
//   noch vor dem Zerleger (Architektur-Entwurf §6.3, nichts reparieren, nichts neu zusammensetzen):
//     UART1 → UART2 (Maschine → Display) immer, das Display hängt nur an N.
//     UART2 → UART1 (Display → Maschine) nur mit Sendefreigabe, über ndr_display_bytes. Dort wird für eine
//       Taste genau eine Antwort auf „Lesen VP 1000 ×3“ gehalten, geprüft und ersetzt (§6.4).
//   Ohne Sendefreigabe bekommt die Maschine keine Antworten vom Display und bleibt bei ihren Startrahmen.
//   Latenz: Weiterreichen nach dem RX-Timeout von 2 Zeichen (≈ 0,2 ms) plus Aufgabenwechsel; eine gehaltene
//   Antwort zusätzlich ≈ 1,3 ms. Am Steckbrett zu messen.
//   Der Kern sieht beide Richtungen wie beim Mithören, Display → Maschine so, wie es zur Maschine ging.
//   Der Kern sieht beide Richtungen wie beim Mithören: Maschine → Display von UART1, Display → Maschine
//   nur die Antworten, die tatsächlich gesendet wurden.
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "n_anzeige.h"
#include "n_display_roh.h"
#include "n_sprache.h"
#include "n_mini.h"
#include "n_api_flash.h"
#include "n_cn4.h"
#include "n_dgus.h"
#include "n_durch.h"
#include "n_emul.h"
#include "n_platine.h"
#include "n_regel.h"
#include "n_tasten.h"
#include "n_wache.h"
#include "plattform.h"
#include "sdkconfig.h"

#define BAUD 115200
#define LUECKE_US 3000u   // Pause, nach der ein halber Rahmen als Bruch gilt
#define PUFFER_RAHMEN 8   // Rahmen je Lesedurchgang, die danach unter der Kern-Sperre in den Kern gehen

static const char *TAG = "leitung";

typedef struct {
    dgus_art_t art;
    n_richtung_t r;
    uint16_t n;
    uint8_t d[DGUS_MAX];
} posten_t;

typedef struct {
    uart_port_t port;
    n_richtung_t r;
    uint8_t art;              // K_* (Mithören, Emulation, Durchreichen von der Maschine bzw. vom Display)
    bool senden;              // TX-Pin belegt (nur mit Sendefreigabe)
    QueueHandle_t ereignisse;
    dgus_parser_t parser;
    posten_t posten[PUFFER_RAHMEN];
    int anzahl;
    volatile uint32_t bytes;
} kanal_t;

enum { K_MITHOEREN, K_EMULATION, K_DURCH_M, K_DURCH_D };
#define UART_MASCHINE UART_NUM_1
#define UART_DISPLAY UART_NUM_2

static kanal_t s_kanal[2];
static int s_kanaele;
static ne_t *s_emul;
static SemaphoreHandle_t s_emul_sperre;
static volatile uint32_t s_gesendet, s_unterdrueckt;   // Antworten an die Maschine
static volatile uint32_t s_gesendet_bytes;
static nt_t s_tasten;            // Tastenfolgen der Absichten (nur Eigenes DWIN), unter s_emul_sperre
static char s_sendeweg_grund[NT_GRUND_MAX];   // letzte Ablehnung von sendeweg_ausfuehren, unter der Kern-Sperre
static volatile bool s_versorgt = true;
static ndr_t s_durch;            // Durchreichen (nur Original-Display), unter s_emul_sperre
static bool s_durch_an;
static bool s_tx_maschine;       // TX-Pin zur Maschine belegt (nur mit Sendefreigabe)

#if N_PLATINE_WAEHLBAR
static nsw_t s_platine;          // nur die Aufgabe des Maschinen-Kanals schreibt, andere lesen Zähler
static bool s_platine_an;        // nicht im Betrieb „Original-Display durchreichen“
static n_regel_t *s_regel;       // eigene Software auf der Originalplatine, unter der Kern-Sperre (2,8 KB, im PSRAM)
static nsw_sprache_t s_quelle;   // woher der Kern seine Werte nimmt (UNBEKANNT = Display-Leitung, noch nichts gehört)
static volatile int s_wahl;      // nsw_wahl_t, aus der Einstellung (leitung_platine_wahl)
static volatile bool s_original_hoerbar;   // für sendeweg_ausfuehren (andere Aufgabe)
static nanz_kern_t *s_anzeige;   // nur an CN4: Seiten von N auf dem Display am Mainboard (n_anzeige.h)
static nmi_t *s_mini;            // nur an CN4: kleines Display an CN9 (n_mini.h)
static ndp_t *s_display_roh;     // ebenso: großes Display neu bespielen (n_display_roh.h)
static nspr_t *s_sprache;        // ebenso: Sprache am großen Display nachziehen (n_sprache.h)
static nc4_t *s_cn4;             // nur an CN4: Betrieb und Update auf einer Leitung, unter der Kern-Sperre
#endif

#ifdef N_MINI_ABBILD
extern const uint8_t mini_start[] asm("_binary_shot_timer_update_bin_start");
extern const uint8_t mini_ende[] asm("_binary_shot_timer_update_bin_end");
#endif

static int64_t mono_ms(void) { return esp_timer_get_time() / 1000; }

static void kern_geben(const posten_t *p, int64_t ms)
{
    if (p->art == DGUS_ART_RAHMEN) n_kern_rahmen(g_kern, p->r, p->d, p->n, ms);
    else if (p->art == DGUS_ART_ROH) n_kern_roh_bytes(g_kern, p->r, p->n);
    else n_kern_bruch(g_kern, p->r);
}

static void merken(kanal_t *k, dgus_art_t art, n_richtung_t r, const uint8_t *d, uint16_t n)
{
    if (k->anzahl == PUFFER_RAHMEN) {   // voll: sofort unter der Sperre abgeben
        np_sperren();
        const int64_t ms = np_ms();
        for (int i = 0; i < k->anzahl; i++) kern_geben(&k->posten[i], ms);
        np_freigeben();
        k->anzahl = 0;
    }
    posten_t *p = &k->posten[k->anzahl++];
    p->art = art;
    p->r = r;
    p->n = n > DGUS_MAX ? DGUS_MAX : n;
    if (d && p->n) memcpy(p->d, d, p->n);
}

// Ausgabe des Parsers, ohne Kern-Sperre (eigene Aufgabe des Kanals)
static void ausgabe(void *ctx, dgus_art_t art, const uint8_t *d, uint16_t n)
{
    kanal_t *k = ctx;
#if N_PLATINE_WAEHLBAR
    if (s_platine_an) {
        if (art == DGUS_ART_RAHMEN) nsw_dgus(&s_platine, d, n, mono_ms());
        if (s_quelle == NSW_EIGEN) return;   // der Kern hört auf den Regelrechner, DGUS zählt nur für die Erkennung
    }
#endif
    merken(k, art, k->r, d, n);
    if (k->art == K_DURCH_M && art == DGUS_ART_RAHMEN) {   // nur beobachten: weitergereicht ist er schon
        xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
        ndr_maschine_rahmen(&s_durch, d, n, mono_ms());
        xSemaphoreGive(s_emul_sperre);
        return;
    }
    if (k->art != K_EMULATION || art != DGUS_ART_RAHMEN || !s_emul) return;
    uint8_t antwort[DGUS_MAX];
    xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
    const uint16_t an = ne_rahmen(s_emul, d, n, mono_ms(), antwort, sizeof antwort);
    xSemaphoreGive(s_emul_sperre);
    if (an == 0) return;
#if N_PLATINE_WAEHLBAR
    if (s_platine_an) {
        s_platine.ruht = n_flash_cnp_am_zug(g_kern);   // nur ein Merker, ohne Kern-Sperre gelesen
        if (nsw_senden(&s_platine, NSW_ORIGINAL, antwort, an, mono_ms()))
            merken(k, DGUS_ART_RAHMEN, N_RICHTUNG_D_M, antwort, an);   // der Kern sieht nur Gesendetes
        return;
    }
#endif
    if (N_SENDEN_MASCHINE && k->senden && s_versorgt) {
        uart_write_bytes(k->port, antwort, an);
        s_gesendet++;
        s_gesendet_bytes += an;
        merken(k, DGUS_ART_RAHMEN, N_RICHTUNG_D_M, antwort, an);   // der Kern sieht nur Gesendetes
    } else {
        s_unterdrueckt++;
    }
}

#if N_PIN_VERSORGUNG >= 0
static bool versorgung_lesen(void)
{
#if N_VERSORGUNG_ENTLADEN
    static portMUX_TYPE sperre = portMUX_INITIALIZER_UNLOCKED;
    portENTER_CRITICAL(&sperre);   // ohne Unterbrechung: Ein offener Pin liefe sonst in der Pause hoch
    gpio_set_level(N_PIN_VERSORGUNG, 0);
    gpio_set_direction(N_PIN_VERSORGUNG, GPIO_MODE_INPUT_OUTPUT);
    esp_rom_delay_us(2);
    gpio_set_direction(N_PIN_VERSORGUNG, GPIO_MODE_INPUT);
    esp_rom_delay_us(20);
    const bool v = gpio_get_level(N_PIN_VERSORGUNG) != 0;
    portEXIT_CRITICAL(&sperre);
    return v;
#else
    return gpio_get_level(N_PIN_VERSORGUNG) != 0;
#endif
}
#endif

static void versorgung_pruefen(void)
{
#if N_PIN_VERSORGUNG >= 0
    const bool v = versorgung_lesen();
    if (v != s_versorgt) {
        s_versorgt = v;
        if (v) ESP_LOGW(TAG, "Strom von der Maschine: Leitungen aktiv");
        else ESP_LOGW(TAG, "nur USB: Pegelwandler ohne Strom, Leitungen offen (Empfang verworfen, kein Senden)");
    }
#endif
}

// Durchreichen, Display → Maschine: was ndr_display_bytes bzw. ndr_schritt freigibt, geht zur Maschine
// (nur mit Sendefreigabe und Strom von der Maschine). Der Kern sieht genau das, was gesendet wurde.
static void an_maschine(kanal_t *k, const uint8_t *d, uint16_t n, uint32_t jetzt_us)
{
    if (n == 0) return;
    if (N_SENDEN_MASCHINE && s_tx_maschine && s_versorgt) {
        uart_write_bytes(UART_MASCHINE, d, n);
        s_gesendet++;
        s_gesendet_bytes += n;
        for (uint16_t i = 0; i < n; i++) dgus_parser_rein(&k->parser, d[i], jetzt_us);
    } else {
        s_unterdrueckt++;
    }
}

static void durch_display(kanal_t *k, const uint8_t *in, uint16_t n, uint32_t jetzt_us)
{
    static uint8_t aus[256 + NDR_ANTWORT_N];   // nur die Aufgabe des Display-Kanals schreibt hier
    xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
    ndr_erlauben(&s_durch, s_versorgt);
    const uint16_t m = ndr_display_bytes(&s_durch, in, n, mono_ms(), aus, sizeof aus);
    xSemaphoreGive(s_emul_sperre);
    an_maschine(k, aus, m, jetzt_us);
}

#if N_PLATINE_WAEHLBAR
static void zur_maschine(void *ctx, const uint8_t *d, size_t n)   // nur aus nsw_senden
{
    (void)ctx;
    uart_write_bytes(UART_MASCHINE, d, n);
}

static void regel_senden(void *ctx, const uint8_t *d, size_t n)   // aus n_regel, unter der Kern-Sperre
{
    (void)ctx;
    s_platine.ruht = n_flash_cnp_am_zug(g_kern);
    nsw_senden(&s_platine, NSW_EIGEN, d, n, mono_ms());
}

// Aus n_lader, unter der Kern-Sperre: Der Takt des Chips weicht unabgeglichen bis 2 % ab, er sucht die passende Baudrate
static void baud_stellen(void *ctx, uint32_t baudrate)
{
    (void)ctx;
    uart_wait_tx_done(UART_MASCHINE, pdMS_TO_TICKS(100));   // Sendepuffer 1024 Byte = 89 ms
    if (uart_set_baudrate(UART_MASCHINE, baudrate) != ESP_OK) ESP_LOGE(TAG, "Baudrate %u nicht einstellbar", (unsigned)baudrate);
    uart_flush_input(UART_MASCHINE);
}

// Nach jedem Lesedurchgang: Einstellung und Versorgung übernehmen und, wenn eine andere Software spricht, die Quelle des
// Kerns umschalten. Nur diese Aufgabe schaltet um.
static void quelle_pruefen(kanal_t *k)
{
    nsw_wahl(&s_platine, (nsw_wahl_t)s_wahl);
    nsw_versorgung(&s_platine, s_versorgt);
    s_original_hoerbar = nsw_hoert(&s_platine, NSW_ORIGINAL, mono_ms());
    const nsw_sprache_t neu = nsw_quelle(&s_platine, s_quelle);
    if (neu == s_quelle) return;
    ESP_LOGW(TAG, "Software der Platine: %s → %s", nsw_sprache_text(s_quelle), nsw_sprache_text(neu));
    const bool eigen = neu == NSW_EIGEN;
    if (s_quelle != NSW_UNBEKANNT || eigen) k->anzahl = 0;   // gesammelte Rahmen gehören zur bisherigen Quelle
    np_sperren();
    if (eigen) n_regel_neu_beginnen(s_regel);
    // Ohne Sendefreigabe bleibt der Sendeweg leer wie bisher: Absichten scheitern an der Frist, nichts geht hinaus
    n_sendeweg_t weg = {0};
    if (!eigen) weg = leitung_sendeweg();
    else if (s_platine.freigabe) weg = n_kern_regel_sendeweg(s_regel);
    n_kern_quelle_setzen(g_kern, eigen ? s_regel : NULL, &weg);
    np_freigeben();
    if (s_quelle == NSW_EIGEN && s_emul) {   // das Display beginnt für die Originalsoftware von vorn
        xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
        ne_neu_beginnen(s_emul);
        xSemaphoreGive(s_emul_sperre);
    }
    s_quelle = neu;
}
#endif

#if N_PLATINE_WAEHLBAR
// Update des kleinen Displays: Zwischen zwei Byte dürfen höchstens 15 ms liegen, der Tick von FreeRTOS ist mit 10 ms zu grob. Ein leeres
// Ereignis weckt den Lesetask pünktlich. Ist die Schlange voll, ist er ohnehin wach.
static void wecken(void *schlange)
{
    const uart_event_t leer = {.type = UART_EVENT_MAX};
    xQueueSend((QueueHandle_t)schlange, &leer, 0);
}

static void wecker_stellen(QueueHandle_t schlange, int in_ms)
{
    static esp_timer_handle_t s_wecker;
    if (in_ms <= 0) return;
    const esp_timer_create_args_t a = {.callback = wecken, .arg = schlange, .name = "mini"};
    if (!s_wecker && esp_timer_create(&a, &s_wecker) != ESP_OK) return;
    esp_timer_stop(s_wecker);      // lief er nicht, meldet er das nur
    esp_timer_start_once(s_wecker, (uint64_t)in_ms * 1000);
}
#endif

#if N_PLATINE_WAEHLBAR
// Update des kleinen Displays: Die Bytes gehen ohne Kern-Sperre hinaus. Was die Hauptplatine derweil schickt, wartet hier auf den Kern.
#define SPERRE_SPAETESTENS_US 150000   // danach auch, wenn die Zeit knapp ist, aber ohne auf die Sperre zu warten: Er führt die Verbindung und das Tor
#define SPERRE_WARTEN_US 1000000       // so lange höchstens ohne Kern
static uint8_t s_stau[1024];           // nur die Aufgabe des Maschinen-Kanals
static size_t s_stau_n;
static uint32_t s_sendepuffer;         // Größe, wenn leer

static bool mini_raus(void *ctx, const uint8_t *d, size_t n)   // dasselbe Tor wie alles andere, derselbe Task wie nc4_takt
{
    (void)ctx;
    return nsw_senden(&s_platine, NSW_EIGEN, d, n, mono_ms());
}

static int64_t sendestau_us(void)
{
    size_t frei = 0;
    if (uart_get_tx_buffer_free_size(UART_MASCHINE, &frei) != ESP_OK) return 0;
    if (frei > s_sendepuffer) s_sendepuffer = frei;
    return (int64_t)(s_sendepuffer - frei) * 87;   // 10 Bit je Byte bei 115200 Baud
}

static void stau_geben(void)           // unter der Kern-Sperre
{
    if (s_stau_n) nc4_rein(s_cn4, s_stau, s_stau_n, mono_ms());
    s_stau_n = 0;
}
#endif

static void lesen(void *arg)
{
    kanal_t *k = arg;
    uint8_t buf[256];
    const bool bruecke = k->art != K_MITHOEREN;
    for (;;) {
        uart_event_t ev;
        // Hält das Durchreichen gerade eine Antwort, schneller nachsehen (1 Tick), damit sie nicht hängen bleibt
        TickType_t warten = (k->art == K_DURCH_D && ndr_haelt(&s_durch)) ? 1 : pdMS_TO_TICKS(20);
#if N_PLATINE_WAEHLBAR
        const bool platine = s_platine_an && k->art == K_EMULATION;
        if (platine && s_quelle == NSW_EIGEN) warten = pdMS_TO_TICKS(10);   // Takt von n_regel wie auf der Ersatzplatine
#endif
        const bool kam = xQueueReceive(k->ereignisse, &ev, warten) == pdTRUE;
        wache_puls(NWA_LEITUNG);
        if (bruecke && k->art != K_DURCH_D) versorgung_pruefen();
        if (kam && (ev.type == UART_FIFO_OVF || ev.type == UART_BUFFER_FULL)) {
            uart_flush_input(k->port);
            xQueueReset(k->ereignisse);
            ESP_LOGW(TAG, "UART%d: Überlauf, Puffer verworfen", (int)k->port);
        }
        size_t da = 0;
#if N_PLATINE_WAEHLBAR
        const bool eilig = platine && s_cn4 && nmi_update(s_mini);
#endif
        uart_get_buffered_data_len(k->port, &da);
        const uint32_t jetzt_us = (uint32_t)esp_timer_get_time();
        while (da > 0) {
            const int n = uart_read_bytes(k->port, buf, da < sizeof buf ? da : sizeof buf, 0);
            if (n <= 0) break;
            da -= (size_t)n;
            if (bruecke && !s_versorgt) continue;   // offene Leitung liest Dauer-Low (pins.md)
            k->bytes += (uint32_t)n;
            if (k->art == K_DURCH_M) {
                uart_write_bytes(UART_DISPLAY, buf, (size_t)n);   // roh und sofort, vor dem Zerleger (§6.3)
            } else if (k->art == K_DURCH_D) {
                durch_display(k, buf, (uint16_t)n, jetzt_us);
                continue;
            }
#if N_PLATINE_WAEHLBAR
            if (eilig) {
                nmi_schnell(s_mini, buf, (size_t)n, esp_timer_get_time(), sendestau_us(), mini_raus, NULL);
                if (s_stau_n + (size_t)n > sizeof s_stau) {
                    np_sperren();
                    stau_geben();
                    np_freigeben();
                }
                memcpy(&s_stau[s_stau_n], buf, (size_t)n);
                s_stau_n += (size_t)n;
            } else if (platine && s_cn4) {
                np_sperren();
                stau_geben();
                nc4_rein(s_cn4, buf, (size_t)n, mono_ms());
                np_freigeben();
            } else if (platine) {
                const int64_t m = mono_ms();
                for (int i = 0; i < n; i++) nsw_byte(&s_platine, buf[i], m);
                if (s_quelle == NSW_EIGEN) {
                    np_sperren();
                    n_regel_rein(s_regel, buf, (size_t)n, m);
                    np_freigeben();
                }
            }
#endif
            for (int i = 0; i < n; i++) dgus_parser_rein(&k->parser, buf[i], jetzt_us);
        }
        dgus_parser_ruhe(&k->parser, (uint32_t)esp_timer_get_time(), LUECKE_US);
#if N_PLATINE_WAEHLBAR
        if (platine) {
            quelle_pruefen(k);
            bool gesperrt = false;
            const int64_t kern_ab_us = esp_timer_get_time();
            if (eilig) {               // erst das nächste Byte, der Kern kommt in der Zeit bis zur Quittung dran
                static int64_t s_kern_us;
                const int64_t us = esp_timer_get_time();
                const bool zeit = nmi_schnell(s_mini, NULL, 0, us, sendestau_us(), mini_raus, NULL);
                if (us - s_kern_us > SPERRE_WARTEN_US) {
                    np_sperren();
                    gesperrt = true;
                } else if (zeit || us - s_kern_us > SPERRE_SPAETESTENS_US) gesperrt = np_versuchen();
                if (!gesperrt) {
                    wecker_stellen(k->ereignisse, nmi_wecken(s_mini, esp_timer_get_time()));
                    continue;
                }
                stau_geben();
                s_kern_us = us;
            }
            if (s_quelle != NSW_EIGEN) {
                if (gesperrt) np_freigeben();
            } else {
                if (!gesperrt) np_sperren();
                const int64_t m = mono_ms();
                int in_ms = 0;
                if (s_cn4) {
                    stau_geben();      // Rest, wenn das Update gerade zu Ende ging
                    nc4_takt(s_cn4, m);
                    nanz_kern_update(s_anzeige, n_flash_neuer(g_kern));
                    nanz_kern_takt(s_anzeige, m);
                    nmi_takt(s_mini, m);
                    if (!eilig) nspr_takt(s_sprache, m);
                    in_ms = nmi_wecken(s_mini, esp_timer_get_time());
                } else {
                    n_regel_schritt(s_regel, m);
                }
                np_freigeben();
                if (eilig) nmi_kern_dauer(s_mini, esp_timer_get_time() - kern_ab_us);
                wecker_stellen(k->ereignisse, in_ms);
            }
        }
#endif
        if (k->art == K_DURCH_D) {
            static uint8_t frei[NDR_ANTWORT_N];
            xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
            const uint16_t m = ndr_schritt(&s_durch, mono_ms(), frei, sizeof frei);
            xSemaphoreGive(s_emul_sperre);
            an_maschine(k, frei, m, (uint32_t)esp_timer_get_time());
        }
        if (k->art == K_EMULATION && s_emul) {
            static char grund[NT_GRUND_MAX];
            uint16_t id = 0;
            bool ok = true, ende;
            xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
            const int64_t m = mono_ms();
            ne_schritt(s_emul, m);
            nt_schritt(&s_tasten, s_emul, m);
            ende = nt_ergebnis(&s_tasten, &id, &ok, grund, sizeof grund);
            xSemaphoreGive(s_emul_sperre);
            if (ende && !ok) {   // nach dem Freigeben der Emulation: Sperren nie umgekehrt nehmen
                ESP_LOGW(TAG, "Tastenfolge für Absicht #%u abgebrochen: %s", (unsigned)id, grund);
                np_sperren();
                n_kern_absicht_scheitern(g_kern, id, grund);
                np_freigeben();
            } else if (ende) {
                ESP_LOGI(TAG, "Tastenfolge für Absicht #%u gesendet", (unsigned)id);
            }
        }
        if (k->anzahl > 0) {
            np_sperren();
            const int64_t ms = np_ms();
            for (int i = 0; i < k->anzahl; i++) kern_geben(&k->posten[i], ms);
            np_freigeben();
            k->anzahl = 0;
        }
    }
}

static void kanal_start(uart_port_t port, int rx, int tx, n_richtung_t r, uint8_t art, const char *name)
{
    kanal_t *k = &s_kanal[s_kanaele++];
    k->port = port;
    k->r = r;
    k->art = art;
    k->senden = tx >= 0;
    dgus_parser_init(&k->parser, ausgabe, k);
    const uart_config_t cfg = {
        .baud_rate = BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(port, 4096, k->senden ? 1024 : 0, 16, &k->ereignisse, 0));
    ESP_ERROR_CHECK(uart_param_config(port, &cfg));
    // Ereignis schon nach 2 Zeichen Pause (~0,2 ms), damit die Antwort an die Maschine schnell rausgeht
    uart_set_rx_timeout(port, 2);
    // Invertierende Stufen (Trägerplatine Z1): vor uart_set_pin umschalten, damit der Pin beim Anschluss an den UART
    // schon den invertierten Ruhepegel (TX: low = Leitung in Ruhe) führt. RX wird immer invertiert, wenn das Board es
    // verlangt, TX nur, wenn der Kanal sendet.
    const uint32_t invers = ((k->senden && N_UART_TX_INVERTIERT) ? UART_SIGNAL_TXD_INV : 0) |
                            (N_UART_RX_INVERTIERT ? UART_SIGNAL_RXD_INV : 0);
    if (invers) ESP_ERROR_CHECK(uart_set_line_inverse(port, invers));
    ESP_ERROR_CHECK(uart_set_pin(port, k->senden ? tx : UART_PIN_NO_CHANGE, rx, UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    wache_puls(NWA_LEITUNG);   // ab hier erwartet, auch wenn die Aufgabe nie anläuft
    xTaskCreate(lesen, name, 7168, k, 12, NULL);   // Regeln über die Tasten am Display ändern braucht rund 4,3 KB
    if (k->senden) ESP_LOGI(TAG, "%s: UART%d RX GPIO %d, TX GPIO %d", name, (int)port, rx, tx);
    else ESP_LOGI(TAG, "%s: UART%d RX GPIO %d (TX nicht belegt)", name, (int)port, rx);
}

void leitung_start(void)
{
    if (N_BOARD_BETRIEB == N_BETRIEB_ERSATZ) {
        // Ersatzplatine: keine Maschinenleitung. Die Werte kommen vom STM32 (regel.c); hier nur das DWIN.
        dwin_start();
        return;
    }
    if (N_BOARD_BETRIEB == N_BETRIEB_MITHOEREN) {
        if (N_PIN_MASCHINE_RX < 0 || N_PIN_DISPLAY_RX < 0) {
            ESP_LOGE(TAG, "Board %s: Empfangspins fehlen, Leitung aus", N_BOARD_NAME);
            return;
        }
        kanal_start(UART_NUM_1, N_PIN_MASCHINE_RX, -1, N_RICHTUNG_M_D, K_MITHOEREN, "rx_m_d");
        kanal_start(UART_NUM_2, N_PIN_DISPLAY_RX, -1, N_RICHTUNG_D_M, K_MITHOEREN, "rx_d_m");
        return;
    }
    // Brücke
#if N_PIN_VERSORGUNG >= 0
    {
        const gpio_config_t g = {
            .pin_bit_mask = 1ULL << N_PIN_VERSORGUNG,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,   // externer Teiler aus den 5 V der Maschine (Board-Datei)
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&g);
        s_versorgt = versorgung_lesen();
    }
#endif
    if (N_PIN_MASCHINE_RX < 0) {
        ESP_LOGE(TAG, "Board %s: kein Empfangspin zur Maschine, Leitung aus", N_BOARD_NAME);
        return;
    }
    s_emul_sperre = xSemaphoreCreateMutex();
    const int tx = N_SENDEN_MASCHINE ? N_PIN_MASCHINE_TX : -1;
    s_tx_maschine = tx >= 0;
    if (N_DISPLAY_ORIGINAL) {
        if (N_PIN_DISPLAY_RX < 0 || N_PIN_DISPLAY_TX < 0) {
            ESP_LOGE(TAG, "Board %s: Pins zum Display fehlen, Leitung aus", N_BOARD_NAME);
            return;
        }
        ndr_init(&s_durch);
        s_durch_an = true;
        if (!N_SENDEN_MASCHINE)
            ESP_LOGW(TAG, "Durchreichen ohne Sendefreigabe: Die Maschine bekommt keine Antworten vom Display und "
                          "bleibt bei ihren Startrahmen");
        // Display zuerst: Die Aufgabe der Maschine schreibt sofort auf UART2
        kanal_start(UART_DISPLAY, N_PIN_DISPLAY_RX, N_PIN_DISPLAY_TX, N_RICHTUNG_D_M, K_DURCH_D, "display");
        kanal_start(UART_MASCHINE, N_PIN_MASCHINE_RX, tx, N_RICHTUNG_M_D, K_DURCH_M, "maschine");
        return;
    }
    nt_init(&s_tasten);
    if (N_AN_CN4) {
        ESP_LOGI(TAG, "Trägerplatine an CN4: Display an der Originalplatine, nur eigene Software%s",
                 N_SENDEN_MASCHINE ? "" : ", Senden aus (keine Sendefreigabe)");
    } else {
        s_emul = ne_neu();
        if (!s_emul) ESP_LOGE(TAG, "Display-Emulation: kein Speicher (≈ 2,5 KB), N antwortet der Maschine nicht");
    }
    if (!N_SENDEN_MASCHINE && !N_AN_CN4)
        ESP_LOGW(TAG, "Senden an die Maschine aus (keine Sendefreigabe): N antwortet nicht, die Maschine bleibt "
                      "bei ihren Startrahmen");
#if N_PLATINE_WAEHLBAR
    nsw_init(&s_platine, N_SENDEN_MASCHINE && tx >= 0, zur_maschine, NULL);
    s_regel = calloc(1, sizeof *s_regel);
    if (N_AN_CN4) s_cn4 = calloc(1, sizeof *s_cn4);
    if (!s_regel || (N_AN_CN4 && !s_cn4)) {   // ohne ihn gäbe es keine Erkennung, also auch kein Tor: lieber keine Leitung als eine ohne Tor
        ESP_LOGE(TAG, "Kein Speicher für die eigene Software der Platine, Leitung aus");
        if (!N_AN_CN4) dwin_start();
        return;
    }
    n_regel_init(s_regel, regel_senden, NULL, N_S3_VERSION, (uint8_t)esp_random());
    s_regel->geraet_vorgabe = RR_G_ORIGINALPLATINE;
    s_regel->ohne_senden = !s_platine.freigabe;
    if (N_AN_CN4) {
        nc4_init(s_cn4, &s_platine, s_regel, baud_stellen, NULL);
        np_sperren();
        s_anzeige = nanz_kern_neu(g_kern, s_regel);
        nanz_kern_muehle(s_anzeige, NULL, muehle_anzeige_stand, muehle_anzeige_taste);
        nanz_kern_waage(s_anzeige, NULL, waage_anzeige_schalten);
        nanz_kern_dosis(s_anzeige, NULL, waage_zwei_stand, waage_zwei_wunsch, waage_zwei_siebe, waage_zwei_merken);
        s_mini = nmi_neu(g_kern, s_regel);
        s_display_roh = ndp_neu(g_kern, s_regel);
        s_sprache = sprache_starten(g_kern, s_regel, s_display_roh);
#ifdef N_MINI_ABBILD
        nmi_datei(s_mini, mini_start, (uint32_t)(mini_ende - mini_start));
#endif
        np_freigeben();
        if (!s_anzeige) ESP_LOGW(TAG, "Seiten von N auf dem Display am Mainboard: nicht eingerichtet");
    }
    s_platine_an = true;
#endif
    kanal_start(UART_MASCHINE, N_PIN_MASCHINE_RX, tx, N_RICHTUNG_M_D, K_EMULATION, "maschine");
    if (!N_AN_CN4) dwin_start();
}

struct nspr *leitung_sprache(void)
{
#if N_PLATINE_WAEHLBAR
    return s_sprache;
#else
    return NULL;
#endif
}

struct ndp *leitung_display_roh(void)
{
#if N_PLATINE_WAEHLBAR
    return s_display_roh;
#else
    return NULL;
#endif
}

struct nla *leitung_lader(void)
{
#if N_PLATINE_WAEHLBAR
    if (s_cn4) return &s_cn4->lader;
#endif
    return NULL;
}

void leitung_platine_wahl(int wahl)
{
#if N_PLATINE_WAEHLBAR
    // wirkt im nächsten Lesedurchgang (quelle_pruefen). An CN4 gibt es nichts zu wählen, die Einstellung zählt dort nicht
    s_wahl = N_AN_CN4 ? NSW_W_EIGEN : wahl;
#else
    (void)wahl;
#endif
}

uint32_t leitung_bytes(n_richtung_t r)
{
    uint32_t n = 0;
    for (int i = 0; i < s_kanaele; i++)
        if (s_kanal[i].r == r) n += s_kanal[i].bytes;
    return n;
}

bool leitung_versorgt(void) { return s_versorgt; }

void leitung_zaehler(uint32_t *gesendet, uint32_t *unterdrueckt)
{
    *gesendet = s_gesendet;
    *unterdrueckt = s_unterdrueckt;
#if N_PLATINE_WAEHLBAR
    if (s_platine_an) {
        *gesendet = s_platine.gesendet;
        *unterdrueckt = s_platine.unterdrueckt;
    }
#endif
}

// ------------------------------------------------------------------ Sendeweg (Eigenes DWIN, nur mit Sendefreigabe)
// Unter der Kern-Sperre (n_absichten.c): nur übergeben, sofort zurück. Die Frist des Kerns (Wanduhr) wird als Restzeit
// in die monotone Uhr der Aufgabe umgerechnet.
static bool sendeweg_ausfuehren(void *ctx, const n_sendeauftrag_t *a)
{
    (void)ctx;
    s_sendeweg_grund[0] = 0;
    if (!s_emul || !s_emul_sperre) {
        snprintf(s_sendeweg_grund, sizeof s_sendeweg_grund, "Leitung zur Maschine nicht bereit");
        return false;
    }
    if (!s_versorgt) {
        snprintf(s_sendeweg_grund, sizeof s_sendeweg_grund, "Maschine ohne Strom (nur USB), Leitungen offen");
        return false;
    }
#if N_PLATINE_WAEHLBAR
    if (s_platine_an && !s_original_hoerbar) {
        snprintf(s_sendeweg_grund, sizeof s_sendeweg_grund, "Originalsoftware der Platine nicht zu hören");
        return false;
    }
#endif
    const int64_t m = mono_ms();
    const int64_t frist = m + (a->frist_ms - a->ms);   // Restzeit in der Uhr des Kerns, ohne np_ms (kein Uhrsprung hier)
    xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
    const bool ok = nt_start(&s_tasten, s_emul, a, frist, m, s_sendeweg_grund, sizeof s_sendeweg_grund);
    xSemaphoreGive(s_emul_sperre);
    if (ok) ESP_LOGI(TAG, "Tastenfolge für Absicht #%u (%s, %u Schritte)", (unsigned)a->id, a->art, (unsigned)a->weg.n);
    else ESP_LOGW(TAG, "Tastenfolge für Absicht #%u abgelehnt: %s", (unsigned)a->id, s_sendeweg_grund);
    return ok;
}

// Unter der Kern-Sperre (ende in n_absichten.c): Reihenfolge Kern → Emulation wie vorgesehen
static void sendeweg_abbrechen(void *ctx, uint16_t id)
{
    (void)ctx;
    if (!s_emul || !s_emul_sperre) return;
    xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
    const bool war =
        nt_abbrechen(&s_tasten, s_emul, id, mono_ms(), "Absicht im Kern beendet (ersetzt, gescheitert oder gesperrt)");
    xSemaphoreGive(s_emul_sperre);
    if (war) ESP_LOGW(TAG, "Tastenfolge für Absicht #%u abgebrochen: Absicht im Kern beendet", (unsigned)id);
}

static const char *sendeweg_grund(void *ctx)
{
    (void)ctx;
    return s_sendeweg_grund;
}

n_sendeweg_t leitung_sendeweg(void)
{
    n_sendeweg_t w = {0};
    // Nur Brücke mit eigenem DWIN, mit Sendefreigabe und TX-Pin. Sonst kein Sendeweg: Der Kern nimmt Absichten
    // an, sendet nichts, und sie scheitern an der Frist (wie vor dem Tastenweg). An CN4 gibt es keine Tasten: Den Weg zur
    // eigenen Software setzt quelle_pruefen.
    if (N_BOARD_BETRIEB != N_BETRIEB_BRUECKE || N_DISPLAY_ORIGINAL || N_AN_CN4 || !N_SENDEN_MASCHINE || N_PIN_MASCHINE_TX < 0)
        return w;
    w.ausfuehren = sendeweg_ausfuehren;
    w.grund = sendeweg_grund;
    w.abbrechen = sendeweg_abbrechen;
    return w;
}

void leitung_bruecke_info(n_system_info_t *i)
{
    if (N_BOARD_BETRIEB != N_BETRIEB_BRUECKE) return;
    i->betrieb = N_AN_CN4 ? "cn4" : N_DISPLAY_ORIGINAL ? "durchreichen" : "eigenes_dwin";
    i->senden = N_SENDEN_MASCHINE && s_tx_maschine;
    i->zur_maschine_bytes = s_gesendet_bytes;
    i->zur_maschine_rahmen = s_gesendet;
    i->unterdrueckt = s_unterdrueckt;
#if N_PLATINE_WAEHLBAR
    if (s_platine_an) {
        const nsw_t *p = &s_platine;
        i->zur_maschine_bytes = p->gesendet_bytes;
        i->zur_maschine_rahmen = p->gesendet;
        i->unterdrueckt = p->unterdrueckt;
        i->platine_wahl = nsw_wahl_text(s_wahl);
        i->platine_erkannt = p->sprache == NSW_UNBEKANNT ? NULL : nsw_sprache_text(p->sprache);
        i->platine_rahmen_original = p->gueltig[NSW_ORIGINAL];
        i->platine_rahmen_eigen = p->gueltig[NSW_EIGEN];
        i->platine_wechsel = p->erkannt;
        i->platine_zurueckgehalten = p->zurueckgehalten;
    }
#endif
    if (!s_emul_sperre) return;
    static char grund[NT_GRUND_MAX];   // nur unter der Kern-Sperre gelesen und geschrieben
    xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
    if (s_durch_an) {
        const ndr_zaehler_t *z = &s_durch.z;
        i->tasten_eingespeist = z->ersetzt;
        i->tasten_bestaetigt = z->quittiert;
        i->tasten_verworfen = z->verworfen_frist + z->abbruch_taste + z->abbruch_seite + z->abbruch_crc;
        i->seitenmeldungen = z->seitenmeldungen;
    } else if (s_emul) {
        i->von_maschine_rahmen = s_emul->z.rahmen;
        i->von_maschine_crc_fehler = s_emul->z.crc_fehler;
        i->tasten_eingespeist = s_tasten.z.tasten;
        i->tasten_bestaetigt = s_emul->z.tasten_quittiert;
        i->tasten_verworfen = s_emul->z.tasten_verworfen;
        i->seitenmeldungen = s_tasten.z.seitenmeldungen;
        i->folgen_ok = s_tasten.z.folgen_ok;
        i->folgen_abgebrochen = s_tasten.z.folgen_abgebrochen;
        i->folge_laeuft = s_tasten.laeuft;
        memcpy(grund, s_tasten.letzter_grund, sizeof grund);
        i->folge_grund = grund[0] ? grund : NULL;
    }
    xSemaphoreGive(s_emul_sperre);
}

bool leitung_taste(uint16_t code, uint16_t seite, bool lokal)
{
    if (s_durch_an) {
        xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
        const bool ok = ndr_taste(&s_durch, code, seite, lokal, mono_ms());
        xSemaphoreGive(s_emul_sperre);
        return ok;
    }
    if (!s_emul) return false;
    xSemaphoreTake(s_emul_sperre, portMAX_DELAY);
    const bool ok = ne_taste(s_emul, code, seite, lokal, mono_ms());
    xSemaphoreGive(s_emul_sperre);
    return ok;
}
