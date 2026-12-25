// WLAN und Bluetooth für einen Lauf am Chip abschalten: Sendespitzen ziehen an den 3,3 V, an denen auch der Chip hängt
#include "anlern_funk.h"
#include "cnp.h"

#include "esp_log.h"
#include "esp_wifi.h"
#include <platform/CHIPDeviceLayer.h>

using namespace chip;
using namespace chip::DeviceLayer;

static volatile bool s_ruht;

bool cnp_funk_ruht(void) { return s_ruht; }
bool funk_fremd(void) { return s_ruht || anlern_funk_unterwegs(); }

bool cnp_funk_aus(void)
{
    s_ruht = true;   // vor der Sperre: Was danach im Matter-Faden drankommt, sieht es schon
    PlatformMgr().LockChipStack();
    if (anlern_funk_unterwegs()) {                 // das Anlernen der Steckdose hält das WLAN gerade
        PlatformMgr().UnlockChipStack();
        return false;
    }
    // Erst Matter die Hand vom WLAN nehmen, sonst verbindet es sich nach dem Abschalten sofort neu
    bool ok = ConnectivityMgr().SetWiFiStationMode(ConnectivityManager::kWiFiStationMode_ApplicationControlled) == CHIP_NO_ERROR;
#if CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE
    if (ConnectivityMgr().IsBLEAdvertisingEnabled()) ok = ConnectivityMgr().SetBLEAdvertisingEnabled(false) == CHIP_NO_ERROR && ok;
#endif
    ok = ok && esp_wifi_stop() == ESP_OK;
    PlatformMgr().UnlockChipStack();
    return ok;
}

void cnp_funk_an(void)
{
    PlatformMgr().LockChipStack();
    s_ruht = false;
    if (anlern_funk_unterwegs()) {                 // cnp_funk_aus ist daran gescheitert: Das WLAN holt das Anlernen zurück
        PlatformMgr().UnlockChipStack();
        return;
    }
    esp_wifi_start();
    if (ConnectivityMgr().SetWiFiStationMode(ConnectivityManager::kWiFiStationMode_Enabled) != CHIP_NO_ERROR) ESP_LOGE("cnp", "WLAN bleibt aus");
    // Das Kopplungsfenster und damit Bluetooth öffnet main.cpp alle 30 s von selbst wieder (matter_n_kopplungsfenster)
    PlatformMgr().UnlockChipStack();
}
