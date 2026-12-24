// Der ESP befreit sich aus jedem Hänger selbst, auch beim Start.
//
// Der RTC-Watchdog ist Hardware mit eigener Uhr. Der Bootloader schaltet ihn ein, und er läuft hier weiter
// (CONFIG_BOOTLOADER_WDT_DISABLE_IN_USER_CODE; ohne das schaltet ESP-IDF ihn vor app_main ab). Bleibt sein Zeichen WACHE_FRIST_MS aus,
// startet er den ganzen Chip neu. Das Zeichen gibt nur wache_takt(), und nur, wenn auch die anderen Aufgaben leben (n_wache.c).
// Nicht abgedeckt ist ein Stillstand vor dem Bootloader (ROM, Versorgung): Dort läuft noch nichts von uns.
//
// Am 23.12.2026 blieb der ESP beim Einschalten der Maschine stehen, LED dunkel, kein WLAN, bis zum nächsten Reset. Am 24.12.2026 wieder,
// nach 1 bis 2 s Aus, und diesmal half der Watchdog nicht. Verdacht: ESP-IDF startet bei Unterspannung per Software neu, also während die
// Spannung noch fällt, und das ROM bleibt dabei hängen. unterspannung() nimmt dafür den Reset der Hardware.
#include <esp_attr.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <hal/brownout_ll.h>
#include <hal/wdt_hal.h>
#include <soc/rtc.h>
#include <stdio.h>

#include "n_wache.h"
#include "plattform.h"

#define WACHE_FRIST_MS 30000
#define MERKER 0x57414348u

static const char *TAG = "wache";
static const char *const SCHRITT[] = {"Speicher", "Einstellungen", "Leitung", "Ablage", "Aufspielen", "Matter", "Web", "Betrieb", "Betrieb, Leitung", "Betrieb, Matter"};

// Übersteht den Reset, nicht das Ausschalten
static RTC_NOINIT_ATTR struct { uint32_t merker, schritt, gegen; } s_letzter;
static int s_hing = -1;
static n_wache_t s_wache;

static uint32_t jetzt(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void fuettern(void)
{
    wdt_hal_context_t w = RWDT_HAL_CONTEXT_DEFAULT();
    wdt_hal_write_protect_disable(&w);
    wdt_hal_feed(&w);
    wdt_hal_write_protect_enable(&w);
}

void wache_schritt(wache_schritt_t s)
{
    s_letzter.schritt = s;
    s_letzter.gegen = ~(uint32_t)s;
    s_letzter.merker = MERKER;
}

// Der Bootloader schaltet den Unterspannungs-Reset der Hardware ein (bootloader_esp32s3.c), esp_brownout_init() ersetzt ihn vor app_main
// durch einen Interrupt mit Software-Reset (brownout_hal_config). Hier gilt wieder die Hardware, mit derselben Schwelle: Sie setzt den
// ganzen Chip zurück, auch den RTC-Teil.
static void unterspannung(void)
{
    brownout_ll_ana_reset_enable(true);
    brownout_ll_intr_enable(false);
}

void wache_start(void)
{
    unterspannung();
    if (s_letzter.merker == MERKER && s_letzter.gegen == ~s_letzter.schritt && s_letzter.schritt < sizeof SCHRITT / sizeof *SCHRITT)
        s_hing = (int)s_letzter.schritt;
    wache_schritt(WACHE_SPEICHER);
    wdt_hal_context_t w = RWDT_HAL_CONTEXT_DEFAULT();
    wdt_hal_init(&w, WDT_RWDT, 0, false);
    wdt_hal_write_protect_disable(&w);
    wdt_hal_config_stage(&w, WDT_STAGE0, (uint32_t)((uint64_t)WACHE_FRIST_MS * rtc_clk_slow_freq_get_hz() / 1000), WDT_STAGE_ACTION_RESET_RTC);
    wdt_hal_enable(&w);
    wdt_hal_write_protect_enable(&w);
    n_wache_neu(&s_wache, jetzt());
}

const char *wache_hing(void) { return s_hing < 0 ? NULL : SCHRITT[s_hing]; }

void wache_puls(int teil) { n_wache_puls(&s_wache, teil, jetzt()); }

void wache_takt(void)
{
    static bool gemeldet;
    const int h = n_wache_haengt(&s_wache, jetzt());
    // Matter allein hält kein laufendes Update der Hauptplatine auf
    if (h == NWA_KEINER || (h == NWA_MATTER && web_platine_belegt())) {
        if (gemeldet) wache_schritt(WACHE_BETRIEB);
        gemeldet = false;
        fuettern();
        return;
    }
    if (gemeldet) return;
    gemeldet = true;
    wache_schritt(h == NWA_LEITUNG ? WACHE_LEITUNG_STEHT : WACHE_MATTER_STEHT);
    ESP_LOGE(TAG, "%s steht, Neustart in höchstens %d s", h == NWA_LEITUNG ? "Leitung" : "Matter", WACHE_FRIST_MS / 1000);
}
