// N für die Rocket R58 (ESP32-S3): Leitung zur Maschine (Brücke oder Mithören), Zustand rechnen, DWIN, Web
// und Matter.
//
// Ablauf beim Start: NVS → Kern mit Vertrag und Einstellungen → Boot-Schutz (noch vor WLAN und Matter)
// → LED/Taste → Leitung (Brücke: auch DWIN) → Matter (bringt WLAN) → Web → Zeit → Takt alle 200 ms.
// An die Maschine sendet N nur mit Sendefreigabe (CONFIG_N_SENDEFREIGABE_MASCHINE, Standard aus, leitung.c).
#include <esp_heap_caps.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <miniz.h>
#include <nvs_flash.h>

#include "abbild_original.h"
#include "board.h"
#include "n_geraete.h"
#include "n_sprache.h"
#include "cnp.h"
#include "plattform.h"
#include "mqtt_n.h"
#include "sdkconfig.h"

static const char *TAG = "n";

extern const uint8_t protokoll_start[] asm("_binary_protokoll_z_start");
extern const uint8_t protokoll_ende[] asm("_binary_protokoll_z_end");

n_kern_t *g_kern;
static SemaphoreHandle_t s_sperre;
static n_plattform_t s_pf;

// Das Protokoll liegt gepackt im Flash (CMakeLists.txt) und bleibt entpackt stehen: Kern und Web lesen daraus. nullptr = geht nicht
static const char *protokoll_entpacken(size_t *len)
{
    uint32_t n;
    memcpy(&n, protokoll_start, sizeof n);
    auto holen = [](size_t b) {
        void *p = heap_caps_malloc(b, MALLOC_CAP_SPIRAM);
        return p ? p : malloc(b);
    };
    auto *z = static_cast<tinfl_decompressor *>(holen(sizeof(tinfl_decompressor)));   // 11 KB, zu groß für den Stapel
    auto *text = static_cast<char *>(holen(n + 1));
    bool ok = false;
    if (z && text) {
        size_t rein = static_cast<size_t>(protokoll_ende - protokoll_start) - sizeof n, raus = n;
        tinfl_init(z);
        auto *ziel = reinterpret_cast<uint8_t *>(text);
        ok = tinfl_decompress(z, protokoll_start + sizeof n, &rein, ziel, ziel, &raus,
                              TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF | TINFL_FLAG_COMPUTE_ADLER32) == TINFL_STATUS_DONE && raus == n;
    }
    free(z);
    if (!ok) {
        ESP_LOGE(TAG, "Protokoll nicht entpackt");
        free(text);
        return nullptr;
    }
    text[n] = 0;
    *len = n;
    return text;
}

extern "C" void np_sperren(void)
{
    xSemaphoreTake(s_sperre, portMAX_DELAY);
}

extern "C" bool np_versuchen(void)
{
    return xSemaphoreTake(s_sperre, 0) == pdTRUE;
}

extern "C" void np_freigeben(void)
{
    xSemaphoreGive(s_sperre);
}

extern "C" int64_t np_ms(void)
{
    static bool erst;
    static int64_t letzt_wand, letzt_lauf;
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    int64_t wand = static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
    int64_t lauf = esp_timer_get_time() / 1000;
    if (erst && g_kern) {
        int64_t erwartet = letzt_wand + (lauf - letzt_lauf);
        int64_t d = wand - erwartet;
        if (d > 2000 || d < -2000) {
            ESP_LOGI(TAG, "Uhr gesprungen um %lld s", static_cast<long long>(d / 1000));
            n_kern_zeitsprung(g_kern, erwartet, wand);
        }
    }
    erst = true;
    letzt_wand = wand;
    letzt_lauf = lauf;
    return wand;
}

// true beim ersten Start eines neuen Firmware-Abbilds (ELF-Prüfsumme anders als beim letzten Start)
static bool neue_firmware()
{
    char sha[17] = {};
    esp_app_get_elf_sha256(sha, sizeof sha);
    nvs_handle_t h;
    if (nvs_open("n_start", NVS_READWRITE, &h) != ESP_OK) return false;
    char alt[17] = {};
    size_t l = sizeof alt;
    bool neu = nvs_get_str(h, "fw", alt, &l) != ESP_OK || strcmp(alt, sha) != 0;
    if (neu && nvs_set_str(h, "fw", sha) == ESP_OK) nvs_commit(h);
    nvs_close(h);
    return neu;
}

static const char *anlass(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_PANIC: return "Absturz";
    case ESP_RST_INT_WDT: return "Interrupt-Watchdog";
    case ESP_RST_TASK_WDT: return "Task-Watchdog";
    case ESP_RST_WDT: return "Watchdog";
    case ESP_RST_BROWNOUT: return "Unterspannung";
    case ESP_RST_POWERON: return "Einschalten";
    case ESP_RST_SW: return "Neustart";
    case ESP_RST_DEEPSLEEP: return "Tiefschlaf";
    case ESP_RST_EXT: return "Reset-Pin";
    case ESP_RST_USB: return "USB-Reset";
    default: return "unbekannt";
    }
}

// GET /api/v1/system (unter der Kern-Sperre): Gerät und, nur Brücke, die Zähler der Leitung (leitung.bruecke)
static void system_info(void *ctx, n_system_info_t *si)
{
    geraet_system_info(ctx, si);
    leitung_bruecke_info(si);
}

static void takt(void *)
{
    TickType_t t = xTaskGetTickCount();
    uint32_t bytes_alt = 0;
    int64_t leitung_bis = -1;
    bool erreichbar = false;
    for (;;) {
        vTaskDelayUntil(&t, pdMS_TO_TICKS(200));
        const bool flashmodus = n_kern_flashmodus(g_kern);   // kleines Display: alles Entbehrliche ruht (n_kern.h)
        bool sse = web_sse_anzahl() > 0 && !flashmodus;
        char *zustand = nullptr;
        char art[16];
        char *daten = nullptr;

        np_sperren();
        int64_t ms = np_ms();
        n_kern_schritt(g_kern, ms);
        leitung_platine_wahl(n_kern_platine_wahl(g_kern));   // Trägerplatine: Einstellung an die Aufgabe der Leitung
        if (n_kern_push_faellig(g_kern, ms) && sse && web_ereignis_platz()) zustand = strdup(n_kern_zustand_web(g_kern));
        while (n_kern_ereignis_holen(g_kern, art, sizeof art, &daten)) {
            if (sse) web_ereignis(art, daten);
            else free(daten);
        }
        geraet_taste_schritt(ms);
        matter_n_werte_lesen();
        bool bootschutz = n_kern_bootschutz_aktiv(g_kern);
        bool standby = false, oben = false;
        const bool ruhe = n_kern_hebel(g_kern, &standby, &oben) && standby && !oben;
        if (matter_n_funk(n_kern_bluetooth_aus(g_kern), ruhe)) (void)n_kern_neustart_leise(g_kern, "Bluetooth wieder bei Bedarf, der ESP startet neu");
        bool neustart = n_kern_neustart_angefordert(g_kern);
        bool dunkel = n_kern_ruhe_dunkel(g_kern);
        const int maschine = n_geraete_maschine(g_kern);
        // Kennwort der App vergessen: dreimal am Brühhebel (n_zugang.h)
        if (n_kern_hebel(g_kern, &standby, &oben) && zugang_hebel(standby, oben)) n_kern_journal(g_kern, "system", "Kennwort der App am Brühhebel gelöscht");
        np_freigeben();

        if (zustand) web_ereignis("zustand", zustand);
        if (!flashmodus) matter_n_werte_melden();
        wache_takt();
        if (!flashmodus) waage_zwei_takt();
        if (!flashmodus) waage_name_takt();
        if (!flashmodus) nspr_arbeiten(leitung_sprache());   // Seitenbild einer anderen Sprache rechnen oder merken, was im Display steht

        uint32_t bytes = leitung_bytes(N_RICHTUNG_M_D) + leitung_bytes(N_RICHTUNG_D_M);
        int64_t jetzt = esp_timer_get_time() / 1000;
        // Ungekoppelt das Kopplungsfenster offen halten (es schließt nach 15 min); gekoppelt tut der Aufruf nichts.
        static int64_t fenster_t;
        if (jetzt - fenster_t >= 30000) {
            fenster_t = jetzt;
            matter_n_kopplungsfenster();
        }
        // Neue Firmware per WLAN gilt erst, wenn sie eine Minute läuft, der Webserver steht und sie erreichbar ist. Stürzt sie vorher ab oder geht der
        // Strom weg, startet der Bootloader wieder die alte (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE).
        static bool bestaetigt;
        if (!bestaetigt && jetzt >= 60000 && web_laeuft() && (erreichbar || matter_n_hotspot())) {
            esp_ota_mark_app_valid_cancel_rollback();
            bestaetigt = true;
        }
        static int64_t hotspot_t;
        if (jetzt - hotspot_t >= 5000) {
            hotspot_t = jetzt;
            matter_n_hotspot_takt();
        }
        if (bytes != bytes_alt) leitung_bis = jetzt + 3000;
        bytes_alt = bytes;
        geraet_lage_t lage = {};
        lage.bootschutz = bootschutz;
        lage.dunkel = dunkel;
        lage.maschine = static_cast<uint8_t>(maschine);
        lage.codes_frei = geraet_codes_frei();
        lage.identify = matter_n_identify();
        lage.gekoppelt = matter_n_fabrics() > 0;
        lage.hotspot = matter_n_hotspot();
        lage.wlan = false;
        {
            n_system_info_t si = {};
            geraet_system_info(nullptr, &si);
            erreichbar = lage.wlan = si.wlan_ip != nullptr;
        }
#if N_BOARD_BETRIEB == N_BETRIEB_ERSATZ
        (void)leitung_bis;
        lage.leitung = regel_verbunden();   // „Leitung“ heißt hier: der Regelrechner meldet sich
#else
        lage.leitung = leitung_bis > jetzt;
#endif
        geraet_led_schritt(&lage);

        if (neustart) {
            ESP_LOGI(TAG, "Neustart angefordert");
            vTaskDelay(pdMS_TO_TICKS(800));   // Antwort und Journal hinaus
            if (!web_platine_belegt()) esp_restart();
            ESP_LOGW(TAG, "Neustart verworfen: %s", web_belegt_grund() ? web_belegt_grund() : "Update lief noch");
        }
    }
}

extern "C" void app_main(void)
{
    wache_start();
    esp_err_t e = nvs_flash_init();
    const esp_err_t nvs_geloescht = e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND ? e : ESP_OK;
    if (nvs_geloescht != ESP_OK) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);   // Europe/Berlin (Zeitpläne, Tage, Wartung)
    tzset();
    s_sperre = xSemaphoreCreateMutex();

    // Kern mit eingebettetem Vertrag (protokoll/erzeugt/protokoll.json)
    wache_schritt(WACHE_EINSTELLUNGEN);
#ifdef N_PROBE_HAENGER
    // Probe: Der Start bleibt stehen. Erwartet: Nach 30 s startet der Watchdog neu, und der Bootloader nimmt wieder die alte Software. Greift
    // eins davon nicht, kommt der ESP trotzdem zurück: Nach 90 s startet ein Zeitgeber neu, und beim zweiten Start stellt die Probe selbst um.
    if (esp_reset_reason() == ESP_RST_WDT || (wache_hing() && strcmp(wache_hing(), "Einstellungen") == 0)) {
        esp_ota_set_boot_partition(esp_ota_get_next_update_partition(nullptr));
        esp_restart();
    }
    static esp_timer_handle_t notweg;
    const esp_timer_create_args_t nw = {.callback = [](void *) { esp_restart(); }, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK, .name = "probe", .skip_unhandled_events = false};
    ESP_ERROR_CHECK(esp_timer_create(&nw, &notweg));
    ESP_ERROR_CHECK(esp_timer_start_once(notweg, 90 * 1000000ULL));
    for (;;) vTaskDelay(1000);
#endif
    s_pf.ctx = nullptr;
    s_pf.einstellungen_speichern = geraet_einstellungen_speichern;
    s_pf.matter_zuruecksetzen = matter_n_zuruecksetzen;
    s_pf.matter_kopplung_starten = matter_n_kopplung_starten;
    s_pf.wlan_setzen = matter_n_wlan_setzen;
    s_pf.wlan_oeffnen = matter_n_wlan_oeffnen;
    s_pf.wlan_schluessel = matter_n_wlan_schluessel;
    s_pf.wlan_netze = matter_n_wlan_netze;
    s_pf.system_info = system_info;
    s_pf.uhr_quelle = geraet_uhr_quelle;
    s_pf.uhr_zone = geraet_uhr_zone;
    s_pf.uhr_stellen = geraet_uhr_stellen;
    // Sendeweg: Brücke mit eigenem DWIN nur mit Sendefreigabe (Tastenfolgen, leitung.c), sonst keiner
    s_pf.sendeweg = leitung_sendeweg();
    daten_flash_einrichten(&s_pf, N_DATEN_ADRESSE, N_DATEN_GROESSE);   // hinter der letzten Partition (board.h)
#if N_BOARD_BETRIEB == N_BETRIEB_ERSATZ
    regel_vorbereiten(&s_pf);   // Sendeweg zum STM32 (BEFEHL, EINST_SCHREIBEN)
#endif
    // Gilt auch für die eigene Software (gleiche Sendefreigabe). An CN4 gibt es nur sie, ihr Sendeweg kommt erst mit der
    // Leitung: dort zählt die Freigabe selbst.
    s_pf.ohne_senden = N_AN_CN4 ? !(N_SENDEN_MASCHINE && N_PIN_MASCHINE_TX >= 0) : s_pf.sendeweg.ausfuehren == nullptr;
    size_t vl = 0;
    const char *vertrag = protokoll_entpacken(&vl);
    char fehler[200] = "Protokoll nicht lesbar";
    esp_reset_reason_t rr = esp_reset_reason();
    // Der erste Start einer neu aufgespielten Firmware zählt nicht: Das Aufspielen über USB endet mit einem
    // Watchdog-Reset, der sonst wie ein Absturz aussähe (drei Mal Aufspielen hintereinander = sicherer Modus).
    bool neu = neue_firmware();
    // Unterspannung auch nicht: Sie kommt vom Netzschalter (kurz aus und ein), nicht vom Programm.
    bool unerwartet = !neu && (rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT);

    char start[64];
    if (unerwartet && wache_hing()) snprintf(start, sizeof start, "%s bei „%s“", anlass(rr), wache_hing());
    else snprintf(start, sizeof start, "%s", anlass(rr));

    np_sperren();
    if (vertrag) g_kern = n_kern_neu(vertrag, vl, CONFIG_N_STUFE, &s_pf, np_ms(), fehler, sizeof fehler);
    if (g_kern) {
        char *einst = geraet_einstellungen_lesen();
        if (einst) {
            n_kern_einstellungen_laden(g_kern, einst);
            free(einst);
        }
        // Boot-Schutz vor WLAN und Matter: zählt unerwartete Neustarts und sperrt nach zu vielen
        if (n_kern_bootschutz_start(g_kern, np_ms(), unerwartet, start))
            ESP_LOGW(TAG, "Sicherer Modus: nur Anzeige und Tasten am Display, Web und Matter nur lesend");
    }
    char absturz[200], kette[160];
    if (absturz_text(absturz, sizeof absturz, kette, sizeof kette) && g_kern) {
        n_kern_journal(g_kern, "system", absturz);
        n_kern_journal(g_kern, "system", kette);
    }
    if (g_kern && nvs_geloescht != ESP_OK) {   // erst jetzt gibt es das Journal
        char t[160];
        snprintf(t, sizeof t, "Speicher des ESP beim Start gelöscht (%s): Einstellungen, Kennwort und Kopplungen sind weg",
                 esp_err_to_name(nvs_geloescht));
        n_kern_journal(g_kern, "system", t);
    }
    np_freigeben();
    if (!g_kern) {
        ESP_LOGE(TAG, "Kern startet nicht, neuer Versuch: %s", fehler);
        vTaskDelay(pdMS_TO_TICKS(3000));
        esp_restart();
    }
    ESP_LOGI(TAG, "N %s, Stufe %s, Start: %s%s", n_kern_vertrag(g_kern)->stand, CONFIG_N_STUFE, start,
             neu ? " (neue Firmware)" : "");

    wache_schritt(WACHE_LEITUNG);
    geraet_start();
    leitung_platine_wahl(n_kern_platine_wahl(g_kern));   // vor dem Start: eine feste Wahl gilt ab dem ersten Byte
    leitung_start();
    wache_schritt(WACHE_ABLAGE);
    abbild_original_start(g_kern, leitung_lader());   // Software der Originalplatine: REST, Ablage, Hochladen
    wache_schritt(WACHE_AUFSPIELEN);
    cnp_start();           // danach: hängt sich dort ein. Trägerplatine am Tisch: BKGD halten, bevor die Drahtbrücke heraus darf
#if N_BOARD_BETRIEB == N_BETRIEB_ERSATZ
    regel_start(g_kern);   // Werte vom STM32 statt von der Display-Leitung
#endif
    geraete_hw_start();    // Unterbodenlicht, Summer, Mini-Display (nur Ersatzplatine, sonst leer)
    wache_schritt(WACHE_MATTER);
    matter_n_start();
    wache_schritt(WACHE_WEB);
    muehle_start();        // vor dem Web: dort hängt sich /api/v1/muehle ein
    matter_n_muehle();     // vor dem WLAN: Fehlte „Mühle“ beim Verbinden, vergäße Apple Home Raum und Automationen
    waage_start();         // ebenso /api/v1/waage
    waage_zwei_start();    // ebenso /api/v1/waage/dosis
    mqtt_start();
    zugang_start();
    web_start();
    if (!web_laeuft()) {
        // Ohne Webserver ließe sich eine neue Firmware nie mehr per WLAN ersetzen. Noch unbestätigt: neu starten, der
        // Bootloader nimmt wieder die alte. Schon bestätigt: weiterlaufen, sonst startete sie endlos neu
        esp_ota_img_states_t zustand;
        if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &zustand) == ESP_OK && zustand == ESP_OTA_IMG_PENDING_VERIFY) {
            ESP_LOGE(TAG, "Webserver startet nicht: zurück zur alten Firmware");
            esp_restart();
        }
        np_sperren();
        n_kern_journal(g_kern, "system", "Webserver startet nicht: keine Weboberfläche");
        np_freigeben();
    }
    geraet_sntp_start();
    wache_schritt(WACHE_BETRIEB);
    // Ohne Taktaufgabe liefe nur Web und Matter, der Kern stünde still (so am Zero gesehen, als der interne RAM fehlte).
    // Lieber neu starten und den Absturz zählen, als scheinbar zu laufen.
    if (xTaskCreate(takt, "n_takt", 8192, nullptr, 5, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Taktaufgabe nicht angelegt: intern frei %u, größter Block %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        abort();
    }
}
