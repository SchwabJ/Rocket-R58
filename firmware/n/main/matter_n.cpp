// Matter von N: Knoten mit den Endpunkten aus dem Vertrag (protokoll.yaml, matter.endpunkte) unter
// festen IDs, Kopplungsdaten je Gerät, Lage der Controller für den Kern, eigenes WLAN zum Einrichten und
// rocket.local.
//
// Namen in Apple Home: Die übernimmt Apple nur von überbrückten Geräten (NodeLabel im Cluster Bridged Device Basic
// Information), nicht von einfachen Endpunkten und nicht vom Gerät selbst (matter.js, docs/KNOWN_ISSUES.md). Darum ist
// jeder Endpunkt ein Bridged Node unter dem Sammelpunkt (Aggregator, ID 11), Vorbild esp-matter/examples/bridge_apps.
//
// Feste IDs: esp-matter vergibt IDs fortlaufend. Damit z. B. „Energie“ immer die ID 9 hat (und weder ein geplanter noch ein
// entfallener Endpunkt etwas umnummeriert), legt N für jede Lücke einen Platzhalter an und entfernt ihn direkt nach dem Start,
// bevor ein Controller verbunden sein kann (WLAN kommt erst danach). „Mühle“ (ID 12) kommt und geht im Betrieb mit der Steckdose.
#include <string.h>

#include <esp_bt.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_matter.h>
#include <esp_matter_mem.h>
#include <esp_matter_providers.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <mdns.h>
#include <nvs.h>

#include <app-common/zap-generated/ids/Attributes.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/clusters/boolean-state-server/BooleanStateCluster.h>
#include <app/clusters/electrical-power-measurement-server/ElectricalPowerMeasurementDelegate.h>
#include <app/clusters/power-topology-server/PowerTopologyDelegate.h>
#include <app/clusters/temperature-measurement-server/TemperatureMeasurementCluster.h>
#include <data_model_provider/esp_matter_data_model_provider.h>
#include <app/persistence/AttributePersistence.h>
#include <app/persistence/AttributePersistenceProviderInstance.h>
#include <app/persistence/String.h>
#include <app/reporting/reporting.h>
#include <app/server/Server.h>
#include <data_model_provider/clusters/electrical_energy_measurement/integration.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/support/Span.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/CommissionableDataProvider.h>
#include <platform/ESP32/ESP32Config.h>
#include <platform/ESP32/NetworkCommissioningDriver.h>
#include <platform/internal/BLEManager.h>
#include <platform/internal/GenericDeviceInstanceInfoProvider.h>
#include <platform/internal/GenericDeviceInstanceInfoProvider.ipp>
#include <system/SystemClock.h>

#include "cnp.h"
#include "n_funk.h"
#include "n_hotspot.h"
#include "n_wache.h"
#include "plattform.h"
#include "sdkconfig.h"

using namespace esp_matter;
using namespace chip;
using namespace chip::app::Clusters;

// Wurzel, 10 Endpunkte des Vertrags (auch als Platzhalter), der Sammelpunkt und „Mühle“
static_assert(CONFIG_ESP_MATTER_MAX_DYNAMIC_ENDPOINT_COUNT >= N_MATTER_MUEHLE + 1,
              "CONFIG_ESP_MATTER_MAX_DYNAMIC_ENDPOINT_COUNT zu klein: erzeugte sdkconfig löschen, es gilt sdkconfig.defaults");

// CHIP deklariert das für den ESP32, definiert es aber nirgends (ein Aufruf ließe sich nicht linken). Bringt eine neuere
// Version die Definition mit, meldet der Linker sie doppelt: dann diese hier streichen.
CHIP_ERROR chip::DeviceLayer::ConnectivityManagerImpl::_SetWiFiStationReconnectInterval(System::Clock::Timeout val)
{
    mWiFiStationReconnectInterval = val;
    return CHIP_NO_ERROR;
}

// Beim Koppeln einer Steckdose fragt CHIP nach dem Untertyp ihres Codes („_S7._sub._matterc“). espressif/mdns 1.15.1 trennt nur am
// ersten Punkt, schickt „_sub._matterc“ als ein Wort, und keine Steckdose antwortet (an der Maschine). Darum hier nach
// allen im Kopplungsmodus fragen: Welche zum Code passt, prüft CHIP an den TXT-Daten selbst (SetUpCodePairer::NodeMatchesCurrentFilter)
extern "C" mdns_search_once_t *__real_mdns_query_async_new(const char *name, const char *dienst, const char *proto, uint16_t typ, uint32_t frist,
                                                           size_t hoechstens, mdns_query_notify_t fertig);
extern "C" mdns_search_once_t *__wrap_mdns_query_async_new(const char *name, const char *dienst, const char *proto, uint16_t typ, uint32_t frist,
                                                           size_t hoechstens, mdns_query_notify_t fertig)
{
    static const char UNTER[] = "._sub.";
    const char *u = dienst && typ == MDNS_TYPE_PTR ? strstr(dienst, UNTER) : nullptr;
    return __real_mdns_query_async_new(name, u ? u + sizeof UNTER - 1 : dienst, proto, typ, frist, hoechstens, fertig);
}

// Zwei Lücken in ESP32DnssdImpl.cpp (OnBrowseDone): Ein Treffer, von dem nur der Name ankam, hat keinen Rechnernamen, und CopyString stürzt
// an NULL ab. Leer löst CHIP ihn selbst auf. Und benutzt wird nur die erste Adresse: IPv6 nach vorn, das muss jedes Matter-Gerät können
extern "C" bool __real_mdns_query_async_get_results(mdns_search_once_t *suche, uint32_t frist, mdns_result_t **treffer, uint8_t *anzahl);
extern "C" bool __wrap_mdns_query_async_get_results(mdns_search_once_t *suche, uint32_t frist, mdns_result_t **treffer, uint8_t *anzahl)
{
    if (!__real_mdns_query_async_get_results(suche, frist, treffer, anzahl)) return false;
    for (mdns_result_t *r = treffer ? *treffer : nullptr; r; r = r->next) {
        if (!r->service_type || strcmp(r->service_type, "_matterc") != 0) continue;
        if (!r->hostname) r->hostname = strdup("");
        mdns_ip_addr_t **ende = &r->addr, *v4 = nullptr, **v4_ende = &v4;
        while (*ende) {
            if ((*ende)->addr.type == ESP_IPADDR_TYPE_V6) {
                ende = &(*ende)->next;
                continue;
            }
            *v4_ende = *ende;
            *ende = (*ende)->next;
            v4_ende = &(*v4_ende)->next;
            *v4_ende = nullptr;
        }
        *ende = v4;
    }
    return true;
}

namespace {

const char *TAG = "matter_n";
const char *NVS_NS = "rocket_mt";
constexpr uint32_t ITERATIONEN = 10000;   // PBKDF2 für den SPAKE2+-Verifier (Spezifikation: 1000…100000)

const char *s_name = "Rocket R58";
const char *s_hersteller = "Eigenbau";
volatile bool s_gestartet;
volatile int s_fabrics;
volatile n_hotspot_art_t s_art;   // so läuft das eigene WLAN gerade
volatile bool s_wunsch;           // an der Maschine geöffnet, Fenster läuft
volatile bool s_eingerichtet;     // war schon einmal in einem WLAN (NVS), erst dann gilt eines als hinterlegt
n_hotspot_t s_hs;                 // wann es offen ist (n_hotspot.h), nur im CHIP-Thread
char s_schluessel[N_HOTSPOT_SCHLUESSEL_ZEICHEN + 1];   // WPA2 des eigenen WLANs, nie loggen oder ausgeben
n_wlanwechsel_t s_ww;             // neues Heim-WLAN, noch nicht übernommen
struct Netz {
    char ssid[33], pw[65];
} s_alt, s_neu;                   // bisheriges und neues Netz, solange s_ww läuft
volatile int64_t s_identify_bis_us = -1;

// ------------------------------------------------------------------ Kopplungsdaten je Gerät
struct Kopplung {
    uint32_t passcode = 0;
    uint16_t disk = 0;
    uint32_t iter = 0;
    uint8_t salt[Crypto::kSpake2p_Max_PBKDF_Salt_Length] = {};
    size_t salt_n = 0;
    uint8_t verifier[Crypto::kSpake2p_VerifierSerialized_Length] = {};
    size_t verifier_n = 0;
} s_kd;

// Beim ersten Start zufällig erzeugt und im NVS abgelegt (später NVS-Verschlüsselung).
// Der Verifier entsteht erst, wenn der Matter-Stack ihn braucht (dann ist die CHIP-Krypto bereit).
// Ohne ESP_ERROR_CHECK: Ein volles NVS darf keine Neustartschleife auslösen. Dann gelten die Daten bis zum nächsten Start,
// bestehende Kopplungen brauchen sie nicht.
void kopplung_laden()
{
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    const bool offen = e == ESP_OK;
    size_t sn = sizeof s_kd.salt;
    bool da = offen && nvs_get_u32(h, "pc", &s_kd.passcode) == ESP_OK && nvs_get_u16(h, "disk", &s_kd.disk) == ESP_OK &&
              nvs_get_u32(h, "iter", &s_kd.iter) == ESP_OK && nvs_get_blob(h, "salt", s_kd.salt, &sn) == ESP_OK &&
              nm_passcode_gueltig(s_kd.passcode) && s_kd.disk <= 0x0FFF &&
              sn >= Crypto::kSpake2p_Min_PBKDF_Salt_Length && s_kd.iter >= Crypto::kSpake2p_Min_PBKDF_Iterations &&
              s_kd.iter <= Crypto::kSpake2p_Max_PBKDF_Iterations;
    if (da) {
        s_kd.salt_n = sn;
        size_t vn = sizeof s_kd.verifier;
        if (nvs_get_blob(h, "ver", s_kd.verifier, &vn) == ESP_OK && vn == sizeof s_kd.verifier) s_kd.verifier_n = vn;
    } else {
        do {
            s_kd.passcode = 1 + esp_random() % 99999998u;
        } while (!nm_passcode_gueltig(s_kd.passcode));
        s_kd.disk = static_cast<uint16_t>(esp_random() & 0x0FFF);
        s_kd.iter = ITERATIONEN;
        s_kd.salt_n = sizeof s_kd.salt;
        esp_fill_random(s_kd.salt, s_kd.salt_n);
        s_kd.verifier_n = 0;
        if (offen) {
            nvs_erase_key(h, "ver");   // zuerst: ein alter Verifier darf nie neben neuen Daten stehen
            if ((e = nvs_set_u32(h, "pc", s_kd.passcode)) == ESP_OK && (e = nvs_set_u16(h, "disk", s_kd.disk)) == ESP_OK &&
                (e = nvs_set_u32(h, "iter", s_kd.iter)) == ESP_OK && (e = nvs_set_blob(h, "salt", s_kd.salt, s_kd.salt_n)) == ESP_OK)
                e = nvs_commit(h);
        }
        if (e == ESP_OK) ESP_LOGI(TAG, "Neue Kopplungsdaten für dieses Gerät erzeugt");
        else ESP_LOGE(TAG, "Kopplungsdaten nicht gespeichert: %s", esp_err_to_name(e));
    }
    if (offen) nvs_close(h);
}

CHIP_ERROR verifier_berechnen()
{
    if (s_kd.verifier_n) return CHIP_NO_ERROR;
    Crypto::Spake2pVerifier v;
    ReturnErrorOnFailure(v.Generate(s_kd.iter, ByteSpan(s_kd.salt, s_kd.salt_n), s_kd.passcode));
    MutableByteSpan aus(s_kd.verifier);
    ReturnErrorOnFailure(v.Serialize(aus));
    s_kd.verifier_n = aus.size();
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "ver", s_kd.verifier, s_kd.verifier_n);
        nvs_commit(h);
        nvs_close(h);
    }
    return CHIP_NO_ERROR;
}

class Kopplungsdaten : public DeviceLayer::CommissionableDataProvider {
public:
    CHIP_ERROR GetSetupDiscriminator(uint16_t &d) override
    {
        d = s_kd.disk;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SetSetupDiscriminator(uint16_t) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
    CHIP_ERROR GetSpake2pIterationCount(uint32_t &n) override
    {
        n = s_kd.iter;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR GetSpake2pSalt(MutableByteSpan &b) override
    {
        return CopySpanToMutableSpan(ByteSpan(s_kd.salt, s_kd.salt_n), b);
    }
    CHIP_ERROR GetSpake2pVerifier(MutableByteSpan &b, size_t &n) override
    {
        ReturnErrorOnFailure(verifier_berechnen());
        n = s_kd.verifier_n;
        return CopySpanToMutableSpan(ByteSpan(s_kd.verifier, s_kd.verifier_n), b);
    }
    // Nur für die Kopplungscodes im seriellen Protokoll beim Start (Kurzanleitung)
    CHIP_ERROR GetSetupPasscode(uint32_t &p) override
    {
        p = s_kd.passcode;
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR SetSetupPasscode(uint32_t) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
};
Kopplungsdaten s_kopplung;

// Hersteller- und Gerätename aus dem Vertrag (matter.geraet), alles andere wie der Standard-Provider
class Geraeteinfo : public DeviceLayer::Internal::GenericDeviceInstanceInfoProvider<DeviceLayer::Internal::ESP32Config> {
public:
    Geraeteinfo() :
        DeviceLayer::Internal::GenericDeviceInstanceInfoProvider<DeviceLayer::Internal::ESP32Config>(
            DeviceLayer::ConfigurationManagerImpl::GetDefaultInstance())
    {}
    CHIP_ERROR GetVendorName(char *buf, size_t n) override { return kopie(buf, n, s_hersteller); }
    CHIP_ERROR GetProductName(char *buf, size_t n) override { return kopie(buf, n, s_name); }

private:
    static CHIP_ERROR kopie(char *buf, size_t n, const char *t)
    {
        size_t l = strlen(t);
        if (l + 1 > n) return CHIP_ERROR_BUFFER_TOO_SMALL;
        memcpy(buf, t, l + 1);
        return CHIP_NO_ERROR;
    }
};
Geraeteinfo *s_info;

// ------------------------------------------------------------------ Endpunkte
struct Ep {
    int id = 0;
    nv_mtyp_t typ = NME_ANDERS;
    bool platzhalter = false;
    endpoint_t *ep = nullptr;
    bool hat = false, b = false;          // unter der Kern-Sperre gelesen
    bool ruhe = false;                    // Kontakt, solange der Wert unbekannt ist (n_kern_matter_ruhe)
    int32_t zahl = 0;
    bool gemeldet = false, m_hat = false, m_b = false;   // zuletzt an Matter gemeldet
    int32_t m_zahl = 0;
    // Energiesensor: Gesamtenergie in mWh (zahl ist dort die Leistung in mW)
    bool e_hat = false;
    int64_t e_mwh = 0;
    bool e_gemeldet = false;
    int64_t m_e_mwh = 0;
    int64_t e_gemeldet_us = 0;
};
Ep s_ep[NV_MAX_ENDPUNKTE];
int s_n_ep;
endpoint_t *s_sammel;
// Endpunkt „Mühle“: entsteht und verschwindet im Betrieb mit der Steckdose. Nur im Matter-Faden
constexpr uint8_t NEU_MELDEN = 255;
struct Muehle {
    endpoint_t *ep = nullptr;
    bool bereit = false;                  // eingerichtet: Erst ab dann ist ein Attributwechsel ein Befehl (attribut)
    bool gescheitert = false;             // nicht angelegt: nicht fünfmal je Sekunde wieder versuchen
    int8_t bestaetigt = -1;               // letzter Zustand, den die Steckdose bestätigt hat, -1 = noch keiner
    volatile uint8_t gemeldet = 0;        // zuletzt gemeldeter Stand (nmu_matter), 0 = kein Endpunkt
} s_muehle;
volatile bool s_muehle_laeuft;            // Angleichen ist schon eingeplant
uint32_t s_gescheitert;   // n_kern_matter_gescheitert beim letzten Lesen

// ------------------------------------------------------------------ Energiesensor (Endpunkt-Typ energiesensor, 0x0510)
// Quellen: esp-matter data_model/legacy (electrical_sensor::config_t, cluster::*::config_t mit delegate) und connectedhomeip
// src/app/clusters/{electrical-power-measurement,electrical-energy-measurement,power-topology}-server.
//  - Power Topology (Node): Pflichtcluster des Gerätetyps. Ein Knoten ohne Unterknoten, die Listen bleiben leer.
//  - Electrical Power Measurement: Der Cluster liest ActivePower beim Lesen aus dem Delegate. Wert: Gesamtstrom × 230 V (mW),
//    abgeleitet (die Netzspannung wird nicht gemessen), siehe n_diag.c. Spannung und Strom legt N nicht als Attribute an,
//    damit keine Nennspannung als Messwert erscheint.
//  - Electrical Energy Measurement: CumulativeEnergyImported in mWh, geschoben mit NotifyCumulativeEnergyMeasured.
constexpr int64_t LEISTUNG_SCHWELLE_MW = 10000;         // Leistung erst bei ≥ 10 W Änderung melden (Rauschen des ACS724: 60 mA eff.
                                                        // × 230 V = 13,8 W, Q7 ACS724KMA Rev. 22 S. 5)
constexpr int64_t ENERGIE_SCHRITT_MWH = 1000;           // Energie nur bei ≥ 1 Wh mehr …
constexpr int64_t ENERGIE_TAKT_US = 60 * 1000000LL;     // … und höchstens einmal je Minute: jede Meldung erzeugt ein Ereignis
                                                        // CumulativeEnergyMeasured im Info-Puffer, den auch die anderen Endpunkte nutzen
// Messbereich Leistung: 0 … ±65 A × 230 V
constexpr int64_t LEISTUNG_MAX_MW = 65 * 230 * 1000LL;   // 14 950 000 mW
// Messbereich Energie: so weit zählt N (Zähler als double, bis 2^53 mWh exakt, n_diag.c)
constexpr int64_t ENERGIE_MAX_MWH = 1LL << 53;

// Genauigkeit: NICHT BELEGT. Aus dem Datenblatt des ACS724KMATR-65AB (Q7, Rev. 22 S. 11) lässt sich nur der Stromsensor allein
// fassen (ETOT ±2,5 % von 65 A, ±15 mV Nullpunkt ≙ ±0,49 A bei 30,75 mV/A), nicht die Kette aus Teiler 22 k/33 k, ADC und
// Effektivwert im Regelrechner, nicht der Leistungsfaktor und nicht die unbekannte Netzspannung (nur 230 V Nennwert).
// Darum der weiteste zulässige Bereich: PercentMax 100 % (10000 in 0,01 %, Obergrenze laut Cluster-Definition), kein Min-, Typisch-
// oder Festwert; measured = false, weil abgeleitet. Die Messart muss laut Cluster mindestens einen Bereich haben.
const ElectricalPowerMeasurement::Structs::MeasurementAccuracyRangeStruct::Type kLeistungBereiche[] = {
    {.rangeMin = 0, .rangeMax = LEISTUNG_MAX_MW, .percentMax = MakeOptional(static_cast<Percent100ths>(10000))},
};
const ElectricalEnergyMeasurement::Structs::MeasurementAccuracyRangeStruct::Type kEnergieBereiche[] = {
    {.rangeMin = 0, .rangeMax = ENERGIE_MAX_MWH, .percentMax = MakeOptional(static_cast<Percent100ths>(10000))},
};

class LeistungsDelegate : public ElectricalPowerMeasurement::Delegate {
public:
    ElectricalPowerMeasurement::PowerModeEnum GetPowerMode() override { return ElectricalPowerMeasurement::PowerModeEnum::kAc; }
    uint8_t GetNumberOfMeasurementTypes() override { return 1; }   // nur ActivePower

    CHIP_ERROR StartAccuracyRead() override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetAccuracyByIndex(uint8_t index, ElectricalPowerMeasurement::Structs::MeasurementAccuracyStruct::Type &a) override
    {
        if (index != 0) return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
        a.measurementType = ElectricalPowerMeasurement::MeasurementTypeEnum::kActivePower;
        a.measured = false;   // abgeleitet aus Strom × Nennspannung
        a.minMeasuredValue = 0;
        a.maxMeasuredValue = LEISTUNG_MAX_MW;
        a.accuracyRanges = app::DataModel::List<const ElectricalPowerMeasurement::Structs::MeasurementAccuracyRangeStruct::Type>(
            kLeistungBereiche);
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR EndAccuracyRead() override { return CHIP_NO_ERROR; }

    CHIP_ERROR StartRangesRead() override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetRangeByIndex(uint8_t, ElectricalPowerMeasurement::Structs::MeasurementRangeStruct::Type &) override
    {
        return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
    }
    CHIP_ERROR EndRangesRead() override { return CHIP_NO_ERROR; }

    CHIP_ERROR StartHarmonicCurrentsRead() override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetHarmonicCurrentsByIndex(uint8_t, ElectricalPowerMeasurement::Structs::HarmonicMeasurementStruct::Type &) override
    {
        return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
    }
    CHIP_ERROR EndHarmonicCurrentsRead() override { return CHIP_NO_ERROR; }
    CHIP_ERROR StartHarmonicPhasesRead() override { return CHIP_NO_ERROR; }
    CHIP_ERROR GetHarmonicPhasesByIndex(uint8_t, ElectricalPowerMeasurement::Structs::HarmonicMeasurementStruct::Type &) override
    {
        return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED;
    }
    CHIP_ERROR EndHarmonicPhasesRead() override { return CHIP_NO_ERROR; }

    app::DataModel::Nullable<int64_t> GetActivePower() override { return m_leistung; }
    app::DataModel::Nullable<int64_t> GetVoltage() override { return {}; }
    app::DataModel::Nullable<int64_t> GetActiveCurrent() override { return {}; }
    app::DataModel::Nullable<int64_t> GetReactiveCurrent() override { return {}; }
    app::DataModel::Nullable<int64_t> GetApparentCurrent() override { return {}; }
    app::DataModel::Nullable<int64_t> GetReactivePower() override { return {}; }
    app::DataModel::Nullable<int64_t> GetApparentPower() override { return {}; }
    app::DataModel::Nullable<int64_t> GetRMSVoltage() override { return {}; }
    app::DataModel::Nullable<int64_t> GetRMSCurrent() override { return {}; }
    app::DataModel::Nullable<int64_t> GetRMSPower() override { return {}; }
    app::DataModel::Nullable<int64_t> GetFrequency() override { return {}; }
    app::DataModel::Nullable<int64_t> GetPowerFactor() override { return {}; }
    app::DataModel::Nullable<int64_t> GetNeutralCurrent() override { return {}; }

    // Nur mit gehaltener Matter-Sperre aufrufen (Leser sind die Matter-Anfragen unter derselben Sperre)
    void setzen(bool hat, int64_t mw, uint16_t endpoint)
    {
        m_leistung = hat ? app::DataModel::Nullable<int64_t>(mw) : app::DataModel::Nullable<int64_t>();
        MatterReportingAttributeChangeCallback(endpoint, ElectricalPowerMeasurement::Id,
                                               ElectricalPowerMeasurement::Attributes::ActivePower::Id);
    }

private:
    app::DataModel::Nullable<int64_t> m_leistung;
};

class KnotenDelegate : public PowerTopology::Delegate {   // Node-Topologie: keine Unterknoten
public:
    CHIP_ERROR GetAvailableEndpointAtIndex(size_t, EndpointId &) override { return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED; }
    CHIP_ERROR GetActiveEndpointAtIndex(size_t, EndpointId &) override { return CHIP_ERROR_PROVIDER_LIST_EXHAUSTED; }
};

LeistungsDelegate s_leistung;
KnotenDelegate s_knoten;
bool s_energie_bereit;   // Genauigkeit des Energie-Clusters gesetzt (Cluster entsteht erst beim Start)

endpoint_t *platzhalter(node_t *node)
{
    endpoint_t *ep = endpoint::create(node, ENDPOINT_FLAG_DESTROYABLE, nullptr);
    if (ep) {
        cluster::descriptor::config_t d;
        cluster::descriptor::create(ep, &d, CLUSTER_FLAG_SERVER);
    }
    return ep;
}

// Kennung des Geräts für die UniqueID der überbrückten Endpunkte (n_kern_matter_geraet)
uint8_t s_geraet[8];
int uid_lesen(void *ctx, uint8_t geraet[8])
{
    size_t n = sizeof s_geraet;
    const esp_err_t e = nvs_get_blob(*(nvs_handle_t *)ctx, "uid", geraet, &n);
    if (e == ESP_OK) return n == sizeof s_geraet ? N_UID_DA : N_UID_FEHLT;
    if (e == ESP_ERR_NVS_NOT_FOUND) return N_UID_FEHLT;
    ESP_LOGE(TAG, "Gerätekennung nicht lesbar: %s", esp_err_to_name(e));
    return N_UID_UNLESBAR;
}

bool uid_speichern(void *ctx, const uint8_t geraet[8])
{
    const nvs_handle_t h = *(nvs_handle_t *)ctx;
    esp_err_t e = nvs_set_blob(h, "uid", geraet, sizeof s_geraet);
    if (e == ESP_OK) e = nvs_commit(h);
    if (e != ESP_OK) ESP_LOGE(TAG, "Gerätekennung nicht gespeichert: %s", esp_err_to_name(e));
    return e == ESP_OK;
}

void geraet_laden()   // ohne ESP_ERROR_CHECK: Ein volles NVS darf keine Neustartschleife auslösen
{
    uint8_t chip[6] = {};
    esp_err_t e = esp_efuse_mac_get_default(chip);
    if (e != ESP_OK) ESP_LOGE(TAG, "Chipkennung nicht lesbar: %s", esp_err_to_name(e));
    nvs_handle_t h;
    e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) ESP_LOGE(TAG, "NVS für die Gerätekennung nicht zu öffnen: %s", esp_err_to_name(e));
    const n_uid_speicher_t sp = {&h, uid_lesen, uid_speichern};
    const n_uid_t lage = n_kern_matter_geraet(e == ESP_OK ? &sp : nullptr, chip, s_geraet);
    if (e == ESP_OK) nvs_close(h);
    const char *text = lage == N_UID_NICHT_GESPEICHERT ? "Matter: Kennung nicht gespeichert, Speicher prüfen. Sie bleibt trotzdem gleich."
                     : lage == N_UID_OHNE_SPEICHER ? "Matter: Kennung nicht lesbar, Ersatz verwendet. Überschrieben wurde nichts."
                                                   : nullptr;
    if (!text) return;
    ESP_LOGE(TAG, "%s", text);
    np_sperren();
    n_kern_journal(g_kern, "system", text);
    np_freigeben();
}

// Gerätetyp und Cluster an den Endpunkt hängen
esp_err_t typ_dazu(endpoint_t *ep, nv_mtyp_t typ)
{
    switch (typ) {
    case NME_TEMPERATUR: {
        endpoint::temperature_sensor::config_t c;
        c.temperature_measurement.measured_value = nullable<int16_t>();
        c.temperature_measurement.min_measured_value = nullable<int16_t>(0);
        c.temperature_measurement.max_measured_value = nullable<int16_t>(20000);
        return endpoint::temperature_sensor::add(ep, &c);
    }
    case NME_KONTAKT: {
        endpoint::contact_sensor::config_t c;
        return endpoint::contact_sensor::add(ep, &c);
    }
    case NME_WASSERMELDER: {   // Boolean State: wahr = Wasser erkannt (Lecksensor der Ersatzplatine, F14)
        endpoint::water_leak_detector::config_t c;
        return endpoint::water_leak_detector::add(ep, &c);
    }
    case NME_ENERGIESENSOR: {   // Electrical Sensor: Power Topology (Node) + Power Measurement (AC) + Energy Measurement (Import, kumuliert)
        endpoint::electrical_sensor::config_t c;
        c.power_topology.feature_flags = cluster::power_topology::feature::node_topology::get_id();
        c.power_topology.delegate = &s_knoten;
        auto &p = c.with_electrical_power_measurement();
        p.feature_flags = cluster::electrical_power_measurement::feature::alternating_current::get_id();
        p.delegate = &s_leistung;
        auto &en = c.with_electrical_energy_measurement();
        en.feature_flags = cluster::electrical_energy_measurement::feature::imported_energy::get_id() |
                           cluster::electrical_energy_measurement::feature::cumulative_energy::get_id();
        return endpoint::electrical_sensor::add(ep, &c);
    }
    case NME_EIN_AUS: {
        endpoint::on_off_plug_in_unit::config_t c;
        // Nach einem Neustart gilt der letzte Zustand. Die Vorgabe von esp-matter ist 0 = „aus“ (feature::lighting::config_t)
        c.on_off_lighting.start_up_on_off = nullable<uint8_t>();
        return endpoint::on_off_plug_in_unit::add(ep, &c);
    }
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

// Überbrückter Endpunkt: Bridged Node mit Name, Erreichbarkeit und UniqueID, dazu der Gerätetyp aus dem Vertrag.
// Im Betrieb (nach esp_matter::start) unter genau dieser Nummer, sonst fortlaufend
endpoint_t *anlegen(node_t *node, nv_mtyp_t typ, int id, bool im_betrieb = false)
{
    endpoint::bridged_node::config_t c;
    c.bridged_device_basic_information.reachable = true;
    n_kern_matter_uid(s_geraet, id, c.bridged_device_basic_information.unique_id);
    endpoint_t *ep = im_betrieb ? endpoint::bridged_node::resume(node, &c, ENDPOINT_FLAG_NONE, static_cast<uint16_t>(id), nullptr)
                                : endpoint::bridged_node::create(node, &c, ENDPOINT_FLAG_NONE, nullptr);
    if (!ep || typ_dazu(ep, typ) != ESP_OK) return nullptr;
    namespace bdbi = cluster::bridged_device_basic_information;
    cluster_t *cl = cluster::get(ep, BridgedDeviceBasicInformation::Id);
    char name[N_MATTER_NAME_ZEICHEN + 1], hersteller[N_MATTER_NAME_ZEICHEN + 1], produkt[N_MATTER_NAME_ZEICHEN + 1];
    n_kern_matter_name(g_kern, id, name);   // liest nur den festen Vertrag
    snprintf(hersteller, sizeof hersteller, "%s", s_hersteller);
    snprintf(produkt, sizeof produkt, "%s", s_name);
    // NodeLabel ist nichtflüchtig: Ein gespeicherter Wert geht vor, sonst gilt der Name aus dem Vertrag (namen_setzen)
    if (!cl || !bdbi::attribute::create_node_label(cl, name, static_cast<uint16_t>(strlen(name)))) return nullptr;
    bdbi::attribute::create_vendor_name(cl, hersteller, static_cast<uint16_t>(strlen(hersteller)));
    bdbi::attribute::create_product_name(cl, produkt, static_cast<uint16_t>(strlen(produkt)));
    return ep;
}

// Nach dem Start: Namen setzen, wo sie neu geschrieben werden dürfen (n_kern_matter_name_schreiben). Den NodeLabel des
// Geräts liest CHIP nur aus dem Speicher, der Wert aus der Konfiguration des Knotens kommt dort nie an: ohne diesen Schritt
// bliebe er leer.
void namen_setzen()
{
    esp_matter::lock::ScopedChipStackLock sperre(portMAX_DELAY);
    const int steuerungen = Server::GetInstance().GetFabricTable().FabricCount();
    auto schreiben = [](uint16_t ep, ClusterId cluster_id, AttributeId attr, const char *name) {
        char puffer[N_MATTER_NAME_ZEICHEN + 1];
        snprintf(puffer, sizeof puffer, "%s", name);
        esp_matter_attr_val_t v = esp_matter_char_str(puffer, static_cast<uint16_t>(strlen(puffer)));
        if (attribute::report(ep, cluster_id, attr, &v) != ESP_OK) ESP_LOGW(TAG, "Name Endpunkt %u nicht gesetzt", ep);
    };

    chip::app::Storage::String<N_MATTER_NAME_ZEICHEN> gespeichert;
    auto *ablage = chip::app::GetAttributePersistenceProvider();
    if (ablage) {
        chip::app::AttributePersistence p(*ablage);
        (void)p.LoadString({ kRootEndpointId, BasicInformation::Id, BasicInformation::Attributes::NodeLabel::Id }, gespeichert);
    }
    if (n_kern_matter_name_schreiben(gespeichert.c_str(), steuerungen))
        schreiben(kRootEndpointId, BasicInformation::Id, BasicInformation::Attributes::NodeLabel::Id, s_name);

    for (int i = 0; i < s_n_ep; i++) {
        if (s_ep[i].platzhalter || !s_ep[i].ep) continue;
        const uint16_t id = static_cast<uint16_t>(s_ep[i].id);
        attribute_t *a = attribute::get(id, BridgedDeviceBasicInformation::Id,
                                        BridgedDeviceBasicInformation::Attributes::NodeLabel::Id);
        esp_matter_attr_val_t v = esp_matter_invalid(nullptr);
        char alt[N_MATTER_NAME_ZEICHEN + 1] = "", name[N_MATTER_NAME_ZEICHEN + 1];
        if (a && attribute::get_val(a, &v) == ESP_OK && v.val.a.b) {
            snprintf(alt, sizeof alt, "%.*s", static_cast<int>(v.val.a.s), reinterpret_cast<const char *>(v.val.a.b));
            esp_matter_mem_free(v.val.a.b);   // get_val gibt bei Texten eine Kopie, die dem Aufrufer gehört
        }
        n_kern_matter_name(g_kern, id, name);
        if (n_kern_matter_name_schreiben(alt, steuerungen))
            schreiben(id, BridgedDeviceBasicInformation::Id, BridgedDeviceBasicInformation::Attributes::NodeLabel::Id, name);
    }
}

// Ein Controller schaltet (nur Ein/Aus-Endpunkte, ab Stufe 1b). Abgelehnt → der Befehl scheitert in Matter,
// der Grund steht im Journal. Eigene Meldungen laufen über attribute::report und kommen hier nicht an.
esp_err_t attribut(attribute::callback_type_t typ, uint16_t ep, uint32_t cluster, uint32_t attr,
                   esp_matter_attr_val_t *val, void *)
{
    if (typ != attribute::PRE_UPDATE || cluster != OnOff::Id || attr != OnOff::Attributes::OnOff::Id) return ESP_OK;
    // Beim Einrichten setzt der OnOff-Server selbst (initOnOffServer, StartUpOnOff): Das ist kein Befehl. Ein Standby davon
    // stand im Journal. esp_matter::start kehrt erst zurück, wenn alle Endpunkte eingerichtet sind
    if (!s_gestartet) return ESP_FAIL;
    if (ep == N_MATTER_MUEHLE) {   // derselbe Weg wie die Taste in der App
        if (!s_muehle.bereit) return ESP_FAIL;
        np_sperren();
        const bool gesperrt = n_kern_bootschutz_aktiv(g_kern);   // im sicheren Modus schaltet auch hier nichts, wie in muehle.c und mqtt_n.c
        if (gesperrt) n_kern_journal(g_kern, "matter", "Matter: Mühle abgelehnt: sicherer Modus");
        np_freigeben();
        if (gesperrt || !muehle_matter_schalten(val->val.b)) {
            // Das Attribut behält seinen Wert. attribute::report übergeht gleiche Werte, darum hier von Hand melden: Die
            // Home-App soll den wirklichen Stand zeigen und nicht den abgelehnten Wunsch
            MatterReportingAttributeChangeCallback(ep, cluster, attr);
            return ESP_FAIL;
        }
        s_muehle.gemeldet = NEU_MELDEN;   // Matter zeigt jetzt den Wunsch: Was die Steckdose daraus macht, in jedem Fall melden
        return ESP_OK;
    }
    char grund[160] = "";
    np_sperren();
    int st = n_kern_matter_befehl(g_kern, ep, val->val.b, grund, sizeof grund);
    np_freigeben();
    if (st == 202) return ESP_OK;
    ESP_LOGW(TAG, "Endpunkt %u: %s abgelehnt (%d): %s", ep, val->val.b ? "Ein" : "Aus", st, grund);
    return ESP_FAIL;
}

// ------------------------------------------------------------------ Mühle (Matter-Faden, CHIP-Sperre gehalten)
bool muehle_anlegen()
{
    node_t *node = node::get();
    if (!node || !s_sammel) return false;
    // esp-matter legt im Betrieb nur Nummern an, die es schon einmal vergeben hat, und merkt sich die nächste freie im NVS. Beim
    // ersten Mal rückt der Zähler hier bis hinter die Mühle. Je nach Vorgeschichte steht er tiefer, darum bis dorthin
    for (int i = 0; i <= N_MATTER_MUEHLE && !s_muehle.ep; i++) {
        if ((s_muehle.ep = anlegen(node, NME_EIN_AUS, N_MATTER_MUEHLE, true)) != nullptr) break;
        endpoint_t *rest = endpoint::get(node, N_MATTER_MUEHLE);
        if (rest) {   // Nummer ging, aber der Speicher reichte nicht
            endpoint::destroy(node, rest);
            return false;
        }
        endpoint_t *p = endpoint::create(node, ENDPOINT_FLAG_DESTROYABLE, nullptr);
        if (!p) return false;
        const uint16_t nummer = endpoint::get_id(p);
        endpoint::destroy(node, p);
        if (nummer > N_MATTER_MUEHLE) return false;
    }
    if (!s_muehle.ep) return false;
    if (endpoint::set_parent_endpoint(s_muehle.ep, s_sammel) != ESP_OK || endpoint::enable(s_muehle.ep) != ESP_OK) {
        endpoint::destroy(node, s_muehle.ep);
        s_muehle.ep = nullptr;
        return false;
    }
    s_muehle.bereit = true;
    ESP_LOGI(TAG, "Endpunkt %d „Mühle“ angelegt", N_MATTER_MUEHLE);
    return true;
}

void muehle_angleichen(intptr_t)
{
    s_muehle_laeuft = false;
    const uint8_t stand = muehle_matter_stand();
    if (!stand) {
        s_muehle.gescheitert = s_muehle.bereit = false;
        s_muehle.gemeldet = 0;
        s_muehle.bestaetigt = -1;
        if (!s_muehle.ep) return;
        if (endpoint::destroy(node::get(), s_muehle.ep) != ESP_OK) ESP_LOGE(TAG, "Endpunkt %d bleibt", N_MATTER_MUEHLE);
        else ESP_LOGI(TAG, "Endpunkt %d „Mühle“ entfernt", N_MATTER_MUEHLE);
        s_muehle.ep = nullptr;
        return;
    }
    if (!s_muehle.ep) {
        if (s_muehle.gescheitert) return;
        if (!muehle_anlegen()) {
            s_muehle.gescheitert = true;
            ESP_LOGE(TAG, "Endpunkt %d „Mühle“ nicht angelegt", N_MATTER_MUEHLE);
            return;
        }
        s_muehle.gemeldet = NEU_MELDEN;
    }
    if (stand == 4 || stand == s_muehle.gemeldet) return;
    // Antwortet die Steckdose nicht, steht im Attribut noch der Wunsch: zurück auf das zuletzt Bestätigte. Sonst übergeht der
    // OnOff-Server denselben Befehl beim nächsten Mal (setOnOffValue: „already set to new value“)
    if (stand != 3) s_muehle.bestaetigt = stand == 2;
    esp_matter_attr_val_t da = esp_matter_bool(stand != 3), an = esp_matter_bool(s_muehle.bestaetigt == 1);
    if (s_muehle.bestaetigt >= 0) attribute::report(N_MATTER_MUEHLE, OnOff::Id, OnOff::Attributes::OnOff::Id, &an);
    if (stand == 3 || s_muehle.gemeldet == 3 || s_muehle.gemeldet == NEU_MELDEN)
        attribute::report(N_MATTER_MUEHLE, BridgedDeviceBasicInformation::Id, BridgedDeviceBasicInformation::Attributes::Reachable::Id, &da);
    s_muehle.gemeldet = stand;
}

esp_err_t identify(identification::callback_type_t typ, uint16_t, uint8_t, uint8_t, void *)
{
    int64_t jetzt = esp_timer_get_time();
    if (typ == identification::START) s_identify_bis_us = jetzt + 60 * 1000000LL;
    else if (typ == identification::STOP) s_identify_bis_us = -1;
    else s_identify_bis_us = jetzt + 3 * 1000000LL;
    return ESP_OK;
}

// ------------------------------------------------------------------ Matter-Faden (CHIP-Sperre gehalten)
void lage_melden()
{
    n_controller_t c[N_MAX_CONTROLLER];
    int n = 0;
    auto &ft = Server::GetInstance().GetFabricTable();
    for (const auto &fb : ft) {
        if (n >= N_MAX_CONTROLLER) break;
        n_controller_t &x = c[n++];
        memset(&x, 0, sizeof x);
        x.fabric_index = fb.GetFabricIndex();
        CharSpan l = fb.GetFabricLabel();
        size_t m = l.size() < sizeof x.label - 1 ? l.size() : sizeof x.label - 1;
        memcpy(x.label, l.data(), m);
        x.vendor_id = static_cast<int32_t>(static_cast<uint16_t>(fb.GetVendorId()));
        x.seit_ms = N_KEINE;
    }
    s_fabrics = ft.FabricCount();
    np_sperren();
    n_kern_matter_lage(g_kern, c, n);
    np_freigeben();
}

// Schlüssel des eigenen WLANs: einmal je Gerät aus dem Hardware-Zufall (der Funk läuft dann schon), bleibt im NVS
bool schluessel_laden()
{
    if (s_schluessel[0]) return true;
    nvs_handle_t h;
    if (nvs_open("rocket_wlan", NVS_READWRITE, &h) != ESP_OK) return false;
    char k[sizeof s_schluessel] = "";
    size_t n = sizeof k;
    bool da = nvs_get_str(h, "ap", k, &n) == ESP_OK && n_hotspot_schluessel_gueltig(k);
    if (!da) {
        n_hotspot_schluessel_erzeugen(k, esp_random);
        da = nvs_set_str(h, "ap", k) == ESP_OK && nvs_commit(h) == ESP_OK;
    }
    nvs_close(h);
    if (da) memcpy(s_schluessel, k, sizeof k);
    return da;
}

// Das Netz, mit dem der WLAN-Treiber gerade eingestellt ist
bool netz_lesen(Netz &n)
{
    wifi_config_t c = {};
    n = {};
    if (esp_wifi_get_config(WIFI_IF_STA, &c) != ESP_OK || !c.sta.ssid[0]) return false;
    memcpy(n.ssid, c.sta.ssid, sizeof c.sta.ssid);
    memcpy(n.pw, c.sta.password, sizeof c.sta.password);
    return true;
}

// Wirklich verbunden, mit Adresse? Mit ssid: auch mit genau diesem Netz
bool mit_adresse(const char *ssid = nullptr)
{
    wifi_ap_record_t ap;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK && (!ssid || strncmp(reinterpret_cast<const char *>(ap.ssid), ssid, 32) == 0) &&
           sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && ip.ip.addr != 0;
}

// Merker „war schon verbunden“ nachführen (n_hotspot_schon_verbunden)
void eingerichtet_pruefen()
{
    static int merker = -2;   // -2 = noch nicht gelesen
    nvs_handle_t h;
    if (merker == -2) {
        if (nvs_open("rocket_wlan", NVS_READWRITE, &h) != ESP_OK) {
            s_eingerichtet = true;   // im Zweifel nie offen
            return;
        }
        uint8_t v = 0;
        esp_err_t e = nvs_get_u8(h, "war", &v);
        nvs_close(h);
        if (e != ESP_OK && e != ESP_ERR_NVS_NOT_FOUND) {
            s_eingerichtet = true;
            return;
        }
        merker = e == ESP_OK ? v != 0 : -1;
    }
    s_eingerichtet = n_hotspot_schon_verbunden(merker, DeviceLayer::ConnectivityMgr().IsWiFiStationProvisioned(), mit_adresse());
    if (merker == static_cast<int>(s_eingerichtet) || nvs_open("rocket_wlan", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u8(h, "war", s_eingerichtet) == ESP_OK && nvs_commit(h) == ESP_OK) merker = s_eingerichtet;
    nvs_close(h);
}

// Zurück auf das bisherige Netz. CHIP hat es beim Ändern gesichert und stellt es auch nach einem Neustart wieder her,
// bei gleichem Namen (nur das Passwort geändert) aber nicht: dann selbst verbinden.
void netz_zurueck()
{
    auto &d = DeviceLayer::NetworkCommissioning::ESPWiFiDriver::GetInstance();
    CHIP_ERROR e = d.RevertConfiguration();
    if (e == CHIP_NO_ERROR && strcmp(s_alt.ssid, s_neu.ssid) == 0)
        e = d.ConnectWiFiNetwork(s_alt.ssid, static_cast<uint8_t>(strlen(s_alt.ssid)), s_alt.pw,
                                 static_cast<uint8_t>(strlen(s_alt.pw)));
    if (e != CHIP_NO_ERROR) ESP_LOGW(TAG, "Bisheriges WLAN: %" CHIP_ERROR_FORMAT, e.Format());
    n_hotspot_wlan_verworfen(&s_hs);
}

void netz_wechsel_pruefen(int64_t jetzt)
{
    if (!s_ww.laeuft) return;
    n_ww_t w = n_wlanwechsel_schritt(&s_ww, mit_adresse(s_neu.ssid), jetzt);
    if (w == N_WW_WARTEN) return;
    char text[96] = "";
    if (w == N_WW_UEBERNEHMEN) {
        (void)DeviceLayer::NetworkCommissioning::ESPWiFiDriver::GetInstance().CommitConfiguration();
    } else {
        netz_zurueck();
        snprintf(text, sizeof text, "WLAN „%s“ nicht erreicht, zurück zum bisherigen", s_neu.ssid);
    }
    memset(&s_alt, 0, sizeof s_alt);
    memset(&s_neu, 0, sizeof s_neu);
    if (!text[0]) return;
    ESP_LOGW(TAG, "%s", text);
    np_sperren();
    n_kern_journal(g_kern, "system", text);
    np_freigeben();
}

// Neuer Stand des eigenen WLANs. Solange es läuft, nach einem gescheiterten Versuch 10 s Pause: Fehlt das Heimnetz, sucht der
// ESP sonst fast ununterbrochen alle Kanäle ab, und das eigene WLAN daneben ist kaum zu benutzen. Ohne eigenes WLAN wie
// ab Werk (100 ms), damit ein schwaches Heimnetz schnell wieder da ist.
void art_setzen(n_hotspot_art_t art)
{
    s_art = art;
    (void)DeviceLayer::ConnectivityMgr().SetWiFiStationReconnectInterval(System::Clock::Milliseconds32(
        art == N_HOTSPOT_AUS ? CHIP_DEVICE_CONFIG_WIFI_STATION_RECONNECT_INTERVAL : 10000));
}

// Eigenes WLAN „Rocket-R58-XXXX“ nach den Regeln in n_hotspot.h. Die Verbindung zum hinterlegten Netz versucht CHIP
// daneben weiter (AP + Station). Läuft im CHIP-Thread (Ereignisse, matter_n_hotspot_takt, matter_n_wlan_oeffnen).
void hotspot_pruefen()
{
    if (funk_fremd()) return;
    const int64_t jetzt = esp_timer_get_time() / 1000;
    netz_wechsel_pruefen(jetzt);
    eingerichtet_pruefen();
#if CONFIG_N_HOTSPOT_SCHLUESSEL
    s_hs.schluessel_ohne_kopplung = true;
#endif
    n_hotspot_art_t soll = n_hotspot_schritt(&s_hs, Server::GetInstance().GetFabricTable().FabricCount() != 0, s_eingerichtet,
                                             DeviceLayer::ConnectivityMgr().IsWiFiStationConnected(), jetzt);
    s_wunsch = s_hs.wunsch_bis_ms != 0;   // auch ohne eigenes WLAN: das Fenster erlaubt den Netzwechsel
#if CONFIG_N_HOTSPOT
    wifi_mode_t m = WIFI_MODE_NULL;
    esp_wifi_get_mode(&m);
    // Der WLAN-Treiber behält die Betriebsart im NVS: Nach einem Neustart kann der AP noch senden, obwohl er nicht soll
    const bool offen = m == WIFI_MODE_AP || m == WIFI_MODE_APSTA;
    if (soll == N_HOTSPOT_WPA2) soll = n_hotspot_ohne_schluessel(soll, schluessel_laden());   // dann aus, nie offen
    if (soll == s_art && (soll != N_HOTSPOT_AUS || !offen)) return;
    if (soll == N_HOTSPOT_AUS) {
        if (offen) esp_wifi_set_mode(WIFI_MODE_STA);
        art_setzen(soll);
        ESP_LOGI(TAG, "Hotspot aus");
        return;
    }
    // Sendet er schon, erst aus: Nur beim Start des AP bekommt die Schnittstelle Adresse und DHCP, und wer noch mit der
    // alten Verschlüsselung verbunden ist, fliegt hinaus
    if (offen && esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) return;
    art_setzen(N_HOTSPOT_AUS);
    static esp_netif_t *ap;
    if (!ap) ap = esp_netif_create_default_wifi_ap();
    if (esp_wifi_set_mode(m == WIFI_MODE_STA || m == WIFI_MODE_APSTA ? WIFI_MODE_APSTA : WIFI_MODE_AP) != ESP_OK) return;
    wifi_config_t c = {};
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    int l = snprintf(reinterpret_cast<char *>(c.ap.ssid), sizeof c.ap.ssid, "Rocket-R58-%02X%02X", mac[4], mac[5]);
    c.ap.ssid_len = static_cast<uint8_t>(l);
    c.ap.channel = 1;
    c.ap.authmode = WIFI_AUTH_OPEN;
    if (soll == N_HOTSPOT_WPA2) {
        c.ap.authmode = WIFI_AUTH_WPA2_PSK;
        memcpy(c.ap.password, s_schluessel, sizeof s_schluessel);
    }
    c.ap.max_connection = 2;
    if (esp_wifi_set_config(WIFI_IF_AP, &c) != ESP_OK) {
        esp_wifi_set_mode(WIFI_MODE_STA);   // sonst sendet er mit der Einstellung vom letzten Mal
        return;
    }
    art_setzen(soll);
    ESP_LOGI(TAG, "Hotspot %s an (%s), Web unter http://192.168.4.1", reinterpret_cast<char *>(c.ap.ssid),
             soll == N_HOTSPOT_WPA2 ? "WPA2" : "offen");
#else
    (void)soll;
#endif
}

// WLAN ohne Stromsparen und Bluetooth nach den Regeln in n_funk.h. Läuft im CHIP-Thread nach dem Start von Matter: Was Matter dort zum
// Bluetooth eingereiht hat (starten, gekoppelt gleich wieder beenden), ist dann erledigt. Der WLAN-Treiber braucht den Stand nach jedem Start neu
volatile bool s_bt_soll_aus, s_bt_neustart, s_ruhe;
void funk_pruefen()
{
    static bool selbst_aus;
    nfk_lage_t l = {};
    l.bereit = s_gestartet;
    l.bt_an = esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_IDLE;
    l.bt_soll_aus = s_bt_soll_aus;
    l.selbst_aus = selbst_aus;
    l.gekoppelt = Server::GetInstance().GetFabricTable().FabricCount() != 0;
    l.koppelt = Server::GetInstance().GetFailSafeContext().IsFailSafeArmed() || DeviceLayer::ConnectivityMgr().NumBLEConnections() != 0;
    l.fremd = funk_fremd();
    l.ruhe = s_ruhe;
    const nfk_tat_t tat = nfk_tat(&l);
    if (tat == NFK_BT_AUS) {
        DeviceLayer::Internal::BLEMgr().Shutdown();   // wie esp_matter nach dem Koppeln, das Kopplungsfenster im WLAN bleibt offen
        selbst_aus = true;
        ESP_LOGI(TAG, "Bluetooth aus");
    }
    s_bt_neustart = tat == NFK_NEUSTART;
    if (l.fremd) return;
    const wifi_ps_type_t soll = nfk_dauernd(&l) ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM;
    wifi_ps_type_t ist;
    if (esp_wifi_get_ps(&ist) == ESP_OK && ist != soll && esp_wifi_set_ps(soll) == ESP_OK)
        ESP_LOGI(TAG, "WLAN %s Stromsparen", soll == WIFI_PS_NONE ? "ohne" : "mit");
}

// rocket.local zeigt auf die WLAN-Adressen von N (mDNS von ESP-IDF, das auch Matter benutzt). Auch IPv6: Fehlt es, beantwortet mDNS die
// Frage danach mit der IPv4-Adresse, und macOS wartet bei jedem Öffnen 5 s auf die passende Antwort
void rocket_local()
{
#if !CONFIG_USE_MINIMAL_MDNS
    static bool angelegt;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (!sta || esp_netif_get_ip_info(sta, &ip) != ESP_OK || ip.ip.addr == 0) return;
    mdns_ip_addr_t a[1 + CONFIG_LWIP_IPV6_NUM_ADDRESSES] = {};
    a[0].addr.type = ESP_IPADDR_TYPE_V4;
    a[0].addr.u_addr.ip4.addr = ip.ip.addr;
    esp_ip6_addr_t v6[CONFIG_LWIP_IPV6_NUM_ADDRESSES];
    const int n = esp_netif_get_all_ip6(sta, v6);
    for (int i = 0; i < n; i++) {
        a[i + 1].addr.type = ESP_IPADDR_TYPE_V6;
        a[i + 1].addr.u_addr.ip6 = v6[i];
        a[i].next = &a[i + 1];                         // mDNS kopiert die Liste
    }
    if (!angelegt) {
        if (mdns_delegate_hostname_add(CONFIG_N_HOSTNAME, a) != ESP_OK) return;
        mdns_service_add_for_host(s_name, "_http", "_tcp", CONFIG_N_HOSTNAME, 80, nullptr, 0);
        angelegt = true;
        ESP_LOGI(TAG, "http://%s.local", CONFIG_N_HOSTNAME);
    } else {
        mdns_delegate_hostname_set_address(CONFIG_N_HOSTNAME, a);
    }
#endif
}

void ereignis(const DeviceLayer::ChipDeviceEvent *e, intptr_t)
{
    switch (e->Type) {
    case DeviceLayer::DeviceEventType::kServerReady:
    case DeviceLayer::DeviceEventType::kCommissioningComplete:
    case DeviceLayer::DeviceEventType::kFabricRemoved:
    case DeviceLayer::DeviceEventType::kFabricCommitted:
    case DeviceLayer::DeviceEventType::kFabricUpdated:
        lage_melden();
        hotspot_pruefen();
        break;
    case DeviceLayer::DeviceEventType::kDnssdInitialized:
    case DeviceLayer::DeviceEventType::kInterfaceIpAddressChanged:
        rocket_local();
        break;
    default:
        break;
    }
}

esp_timer_handle_t s_neustart;

void neustart(void *)
{
    if (!web_platine_belegt()) esp_restart();
    esp_timer_start_once(s_neustart, 2000 * 1000);   // erst, wenn die Hauptplatine fertig beschrieben ist
}

}   // namespace

// ------------------------------------------------------------------ Schnittstelle zu main
extern "C" void matter_n_start(void)
{
    const n_vertrag_t *v = n_kern_vertrag(g_kern);
    if (!v->matter) {
        ESP_LOGW(TAG, "Vertrag ohne Matter");
        return;
    }
    if (v->matter_name) s_name = v->matter_name;
    if (v->matter_hersteller) s_hersteller = v->matter_hersteller;
    if (v->vendor_id != CONFIG_DEVICE_VENDOR_ID || v->product_id != CONFIG_DEVICE_PRODUCT_ID)
        ESP_LOGE(TAG, "Vendor/Product-ID im Vertrag (%04X/%04X) und in sdkconfig verschieden", v->vendor_id, v->product_id);

    kopplung_laden();
    geraet_laden();
    bool soll[NV_MAX_ENDPUNKTE + 1] = {};
    np_sperren();
    n_kern_matter_kopplungsdaten(g_kern, s_kd.disk, s_kd.passcode);
    for (int i = 0; i < v->n_endpunkte; i++) {
        int id = v->endpunkte[i].id;
        if (id < 1 || id > NV_MAX_ENDPUNKTE || !n_kern_matter_anlegen(g_kern, id)) continue;
        soll[id] = true;
    }
    np_freigeben();

    node::config_t nc;
    snprintf(nc.root_node.basic_information.node_label, sizeof nc.root_node.basic_information.node_label, "%s",
             s_name);
    node_t *node = node::create(&nc, attribut, identify);
    if (!node) {
        ESP_LOGE(TAG, "Matter-Knoten nicht angelegt");
        return;
    }
    // Immer alle IDs bis NV_MAX_ENDPUNKTE, damit der Sammelpunkt auf jeder Platine dieselbe bekommt
    for (int id = 1; id <= NV_MAX_ENDPUNKTE; id++) {
        const nv_endpunkt_t *e = nullptr;
        for (int i = 0; i < v->n_endpunkte; i++)
            if (v->endpunkte[i].id == id) e = &v->endpunkte[i];
        Ep &x = s_ep[s_n_ep++];
        x.id = id;
        x.platzhalter = !(e && soll[id]);
        x.typ = x.platzhalter ? NME_ANDERS : e->mtyp;
        x.ruhe = n_kern_matter_ruhe(g_kern, id);   // liest nur den festen Vertrag
        x.ep = x.platzhalter ? platzhalter(node) : anlegen(node, x.typ, id);
        if (!x.ep || endpoint::get_id(x.ep) != id)
            ESP_LOGE(TAG, "Endpunkt %d: angelegt als %d", id, x.ep ? endpoint::get_id(x.ep) : -1);
    }
    endpoint::aggregator::config_t ac;
    endpoint_t *sammel = s_sammel = endpoint::aggregator::create(node, &ac, ENDPOINT_FLAG_NONE, nullptr);
    if (!sammel || endpoint::get_id(sammel) != N_MATTER_SAMMELPUNKT)
        ESP_LOGE(TAG, "Sammelpunkt: angelegt als %d", sammel ? endpoint::get_id(sammel) : -1);
    int angelegt = 0;
    for (int i = 0; i < s_n_ep; i++) {
        if (s_ep[i].platzhalter || !s_ep[i].ep) continue;
        angelegt++;
        if (sammel && endpoint::set_parent_endpoint(s_ep[i].ep, sammel) != ESP_OK)
            ESP_LOGE(TAG, "Endpunkt %d nicht am Sammelpunkt", s_ep[i].id);
    }

    esp_matter::set_custom_commissionable_data_provider(&s_kopplung);
    s_info = new Geraeteinfo();
    esp_matter::set_custom_device_instance_info_provider(s_info);
    if (esp_matter::start(ereignis) != ESP_OK) {
        ESP_LOGE(TAG, "Matter startet nicht");
        return;
    }
    for (int i = 0; i < s_n_ep; i++) {
        if (!s_ep[i].platzhalter || !s_ep[i].ep) continue;
        if (endpoint::destroy(node, s_ep[i].ep) != ESP_OK) ESP_LOGE(TAG, "Platzhalter %d bleibt", s_ep[i].id);
        s_ep[i].ep = nullptr;
    }
    namen_setzen();
    s_gestartet = true;
    ESP_LOGI(TAG, "Matter läuft: %s (%s), %d Endpunkte am Sammelpunkt %d", s_name, s_hersteller, angelegt,
             N_MATTER_SAMMELPUNKT);
}

extern "C" void matter_n_muehle(void)
{
    if (!s_gestartet || s_muehle_laeuft) return;
    const uint8_t stand = muehle_matter_stand();
    const bool aufraeumen = !stand && s_muehle.gescheitert;   // Steckdose entfernt: Die nächste darf es wieder versuchen
    if ((stand == s_muehle.gemeldet && !aufraeumen) || (stand && s_muehle.gescheitert) || (stand == 4 && s_muehle.gemeldet)) return;
    s_muehle_laeuft = true;
    if (DeviceLayer::PlatformMgr().ScheduleWork(muehle_angleichen) != CHIP_NO_ERROR) s_muehle_laeuft = false;
}

extern "C" void matter_n_werte_lesen(void)
{
    n_kern_matter_muehle(g_kern, muehle_matter_stand());
    // Ein angenommener Befehl ist gescheitert: Der Controller zeigt noch den gewünschten Zustand, der Wert hat sich aber
    // nie geändert. Die Ein/Aus-Endpunkte darum neu melden.
    const uint32_t gescheitert = n_kern_matter_gescheitert(g_kern);
    for (int i = 0; gescheitert != s_gescheitert && i < s_n_ep; i++)
        if (s_ep[i].typ == NME_EIN_AUS) s_ep[i].gemeldet = false;
    s_gescheitert = gescheitert;
    for (int i = 0; i < s_n_ep; i++) {
        Ep &x = s_ep[i];
        if (x.platzhalter || !x.ep) continue;
        x.hat = n_kern_matter_wert(g_kern, x.id, &x.zahl, &x.b);
        if (x.typ == NME_ENERGIESENSOR) x.e_hat = n_kern_matter_energie(g_kern, x.id, &x.e_mwh);
    }
}

// Energiesensor (Kern-Faden, ohne Kern-Sperre, mit Matter-Sperre): Leistung über den Delegate, Energie als Momentaufnahme
static void energie_melden(Ep &x)
{
    const uint16_t id = static_cast<uint16_t>(x.id);
    const int64_t jetzt_us = esp_timer_get_time();
    esp_matter::lock::ScopedChipStackLock sperre(portMAX_DELAY);
    // Genauigkeit des Energie-Clusters: Der Cluster entsteht beim Start von Matter, bis dahin gibt es ihn nicht
    if (!s_energie_bereit) {
        auto *cl = ElectricalEnergyMeasurement::GetClusterInstance(id);
        if (!cl) return;
        const ElectricalEnergyMeasurement::Structs::MeasurementAccuracyStruct::Type genau = {
            .measurementType = ElectricalEnergyMeasurement::MeasurementTypeEnum::kElectricalEnergy,
            .measured = false,   // abgeleitet aus Strom × Nennspannung, Genauigkeit nicht belegt (siehe oben)
            .minMeasuredValue = 0,
            .maxMeasuredValue = ENERGIE_MAX_MWH,
            .accuracyRanges = app::DataModel::List<const ElectricalEnergyMeasurement::Structs::MeasurementAccuracyRangeStruct::Type>(
                kEnergieBereiche)};
        CHIP_ERROR err = ElectricalEnergyMeasurement::SetMeasurementAccuracy(id, genau);
        if (err != CHIP_NO_ERROR) {
            ESP_LOGW(TAG, "Energie: Genauigkeit nicht gesetzt: %" CHIP_ERROR_FORMAT, err.Format());
            return;
        }
        s_energie_bereit = true;
    }
    // Leistung: bei Wechsel bekannt/unbekannt, beim Wechsel von/auf 0 und ab 10 W Änderung
    if (!x.gemeldet || x.hat != x.m_hat ||
        (x.hat && (llabs(static_cast<long long>(x.zahl) - x.m_zahl) >= LEISTUNG_SCHWELLE_MW || (x.zahl == 0) != (x.m_zahl == 0)))) {
        s_leistung.setzen(x.hat, x.zahl, id);
        x.gemeldet = true;
        x.m_hat = x.hat;
        x.m_zahl = x.zahl;
    }
    // Energie: das erste Mal sofort, danach ab 1 Wh mehr und höchstens einmal je Minute
    if (x.e_hat && (!x.e_gemeldet || (x.e_mwh - x.m_e_mwh >= ENERGIE_SCHRITT_MWH && jetzt_us - x.e_gemeldet_us >= ENERGIE_TAKT_US))) {
        ElectricalEnergyMeasurement::Structs::EnergyMeasurementStruct::Type e = {};
        e.energy = x.e_mwh;
        uint32_t epoche = 0;
        if (System::Clock::GetClock_MatterEpochS(epoche) == CHIP_NO_ERROR) e.endTimestamp.SetValue(epoche);
        e.endSystime.SetValue(static_cast<uint64_t>(System::SystemClock().GetMonotonicTimestamp().count()));
        if (ElectricalEnergyMeasurement::NotifyCumulativeEnergyMeasured(id, app::DataModel::MakeNullable(e),
                                                                        app::DataModel::Nullable<ElectricalEnergyMeasurement::Structs::EnergyMeasurementStruct::Type>())) {
            x.e_gemeldet = true;
            x.m_e_mwh = x.e_mwh;
            x.e_gemeldet_us = jetzt_us;
        }
    }
}

// Codegesteuerter Cluster an (Endpunkt, Cluster) aus dem Register; nullptr, wenn es ihn nicht gibt. Der Typ ist durch
// den Cluster festgelegt (die esp-matter-Integration registriert genau diese Klasse für die Cluster-ID).
template <class T> static T *cluster_im_register(uint16_t ep, ClusterId cid)
{
    chip::app::ServerClusterInterface *c =
        esp_matter::data_model::provider::get_instance().registry().Get(chip::app::ConcreteClusterPath(ep, cid));
    return static_cast<T *>(c);
}

extern "C" void matter_n_werte_melden(void)
{
    if (!s_gestartet) return;
    matter_n_muehle();
    for (int i = 0; i < s_n_ep; i++) {
        Ep &x = s_ep[i];
        if (x.platzhalter || !x.ep) continue;
        if (x.typ == NME_ENERGIESENSOR) {
            energie_melden(x);
            continue;
        }
        if (x.gemeldet && x.hat == x.m_hat && x.zahl == x.m_zahl && x.b == x.m_b) continue;
        const bool erste = !x.gemeldet;
        x.gemeldet = true;
        x.m_hat = x.hat;
        x.m_zahl = x.zahl;
        x.m_b = x.b;
        uint16_t id = static_cast<uint16_t>(x.id);
        if (x.typ == NME_TEMPERATUR) {
            int32_t z = x.zahl < -27315 ? -27315 : (x.zahl > 32767 ? 32767 : x.zahl);
            // Temperature Measurement und Boolean State sind in dieser esp-matter-Version codegesteuerte Cluster
            // (ServerClusterInterface): attribute::report wird dort mit ESP_ERR_NOT_SUPPORTED abgewiesen (am
            // ESP32-S3-Zero gesehen: „Failed to set attribute value … err: 262“). Gesetzt wird über das
            // Cluster-Objekt aus dem Register des esp-matter-Datenmodells (die Integration legt es dort an), unter
            // der Sperre des Matter-Stapels.
            esp_matter::lock::ScopedChipStackLock sperre(portMAX_DELAY);
            auto *c = cluster_im_register<TemperatureMeasurementCluster>(id, TemperatureMeasurement::Id);
            CHIP_ERROR e = c ? c->SetMeasuredValue(x.hat ? chip::app::DataModel::Nullable<int16_t>(static_cast<int16_t>(z))
                                                         : chip::app::DataModel::Nullable<int16_t>())
                             : CHIP_ERROR_NOT_FOUND;
            if (e != CHIP_NO_ERROR) ESP_LOGW(TAG, "Temperatur Endpunkt %u: %" CHIP_ERROR_FORMAT, id, e.Format());
        } else if ((x.hat || erste) && (x.typ == NME_KONTAKT || x.typ == NME_WASSERMELDER)) {
            esp_matter::lock::ScopedChipStackLock sperre(portMAX_DELAY);
            auto *c = cluster_im_register<BooleanStateCluster>(id, BooleanState::Id);
            if (c) c->SetStateValue(x.hat ? x.b : x.ruhe);
            else ESP_LOGW(TAG, "Boolean State Endpunkt %u nicht gefunden", id);
        } else if (x.hat && x.typ == NME_EIN_AUS) {
            esp_matter_attr_val_t val = esp_matter_bool(x.b);
            attribute::report(id, OnOff::Id, OnOff::Attributes::OnOff::Id, &val);
        }
    }
}

// Aus dem Web unter der Kern-Sperre: nur anstoßen (Sperr-Reihenfolge), gelöscht wird im Matter-Faden.
// Danach startet N neu, damit die Kopplung per Bluetooth wieder angeboten wird. WLAN und Einstellungen bleiben.
extern "C" int matter_n_zuruecksetzen(void *)
{
    if (!s_gestartet) return -1;
    int n = s_fabrics;
    CHIP_ERROR err = DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        auto &ft = Server::GetInstance().GetFabricTable();
        FabricIndex idx[CHIP_CONFIG_MAX_FABRICS];
        int m = 0;
        for (const auto &fb : ft)
            if (m < static_cast<int>(CHIP_CONFIG_MAX_FABRICS)) idx[m++] = fb.GetFabricIndex();
        for (int i = 0; i < m; i++)
            if (ft.Delete(idx[i]) != CHIP_NO_ERROR) ESP_LOGW(TAG, "Fabric %u nicht entfernt", idx[i]);
        ESP_LOGI(TAG, "%d Controller entfernt, Neustart in 2 s", m);
        if (!s_neustart) {
            esp_timer_create_args_t a = {};
            a.callback = neustart;
            a.name = "neustart";
            esp_timer_create(&a, &s_neustart);
        }
        if (s_neustart) esp_timer_start_once(s_neustart, 2000 * 1000);
    });
    if (err != CHIP_NO_ERROR) {
        ESP_LOGE(TAG, "Zurücksetzen nicht angestoßen: %" CHIP_ERROR_FORMAT, err.Format());
        return -1;
    }
    return n;
}

extern "C" void matter_n_kopplungsfenster(void)
{
    if (!s_gestartet) return;
    CHIP_ERROR err = DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        auto &cw = Server::GetInstance().GetCommissioningWindowManager();
        if (funk_fremd()) return;   // Bluetooth bliebe sonst mitten im Aufspielen über CNP nicht aus
        if (Server::GetInstance().GetFabricTable().FabricCount() != 0 || cw.IsCommissioningWindowOpen()) return;
        CHIP_ERROR e = cw.OpenBasicCommissioningWindow();
        if (e != CHIP_NO_ERROR) ESP_LOGW(TAG, "Kopplungsfenster: %" CHIP_ERROR_FORMAT, e.Format());
    });
    if (err != CHIP_NO_ERROR) ESP_LOGW(TAG, "Kopplungsfenster nicht angestoßen: %" CHIP_ERROR_FORMAT, err.Format());
}

// Kopplungsfenster aus der Oberfläche öffnen, auch wenn schon eine Steuerung gekoppelt ist
// (weitere Steuerung). Ist es schon offen, bleibt es offen. Rückgabe: Dauer in Sekunden.
extern "C" int matter_n_kopplung_starten(void *)
{
    if (!s_gestartet) return -1;
    CHIP_ERROR err = DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        auto &cw = Server::GetInstance().GetCommissioningWindowManager();
        if (funk_fremd() || cw.IsCommissioningWindowOpen()) return;
        CHIP_ERROR e = cw.OpenBasicCommissioningWindow();
        if (e != CHIP_NO_ERROR) ESP_LOGW(TAG, "Kopplung starten: %" CHIP_ERROR_FORMAT, e.Format());
        else ESP_LOGI(TAG, "Kopplungsfenster aus der Oberfläche geöffnet");
    });
    if (err != CHIP_NO_ERROR) return -1;
    return 15 * 60;   // CHIP_DEVICE_CONFIG_DISCOVERY_TIMEOUT_SECS (Vorgabe 15 min)
}

extern "C" void matter_n_wlan_oeffnen(void *)
{
    if (!s_gestartet) return;
    CHIP_ERROR err = DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        n_hotspot_wunsch(&s_hs, esp_timer_get_time() / 1000);
        hotspot_pruefen();
    });
    if (err != CHIP_NO_ERROR) ESP_LOGW(TAG, "Eigenes WLAN nicht angestoßen: %" CHIP_ERROR_FORMAT, err.Format());
}

extern "C" void matter_n_hotspot_takt(void)
{
    if (!s_gestartet) return;
    (void)DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        wache_puls(NWA_MATTER);
        hotspot_pruefen();
        funk_pruefen();
    });
}

extern "C" bool matter_n_funk(bool bt_soll_aus, bool ruhe)
{
    const bool wach = s_ruhe && !ruhe;
    s_bt_soll_aus = bt_soll_aus;
    s_ruhe = ruhe;
    if (wach && s_gestartet) (void)DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) { funk_pruefen(); });   // eingeschaltet: sofort, nicht erst in 5 s
    const bool neustart_noetig = s_bt_neustart;
    s_bt_neustart = false;               // alle 5 s neu gestellt, solange es nötig ist
    return neustart_noetig;
}

// Heim-WLAN aus der Oberfläche: wie die Kopplung über Matter (Netzwerk-Treiber von CHIP), damit Matter das
// Netz kennt und es über Neustarts behält.
static char s_wlan_ssid[33], s_wlan_pw[65];
extern "C" int matter_n_wlan_setzen(void *, const char *ssid, const char *passwort)
{
    if (!s_gestartet || funk_fremd()) return -1;
    // Erst das Recht, dann die Daten: Eine abgelehnte Anfrage sieht immer gleich aus. Unveränderte Daten tun nichts
    if (!n_hotspot_netz_erlaubt(s_eingerichtet, web_ueber_eigenes_wlan(), s_art == N_HOTSPOT_WPA2, s_wunsch))
        return N_WLAN_NUR_AN_DER_MASCHINE;
    Netz jetzt;
    const bool da = netz_lesen(jetzt);
    const bool gleich = da && strcmp(jetzt.ssid, ssid) == 0 && strcmp(jetzt.pw, passwort) == 0;
    memset(&jetzt, 0, sizeof jetzt);
    if (gleich) return 0;
    snprintf(s_wlan_ssid, sizeof s_wlan_ssid, "%s", ssid);
    snprintf(s_wlan_pw, sizeof s_wlan_pw, "%s", passwort);
    CHIP_ERROR err = DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        if (funk_fremd()) {
            memset(s_wlan_pw, 0, sizeof s_wlan_pw);
            return;
        }
        auto &d = DeviceLayer::NetworkCommissioning::ESPWiFiDriver::GetInstance();
        uint8_t ls = static_cast<uint8_t>(strlen(s_wlan_ssid)), lp = static_cast<uint8_t>(strlen(s_wlan_pw));
        char dbg[64];
        MutableCharSpan debug(dbg);
        uint8_t index = 0;
        // Läuft schon ein Wechsel, bleibt s_alt das Netz von davor (so auch die Sicherung von CHIP)
        // Ein Netz, das nie verbunden hat, ist nichts, wohin man zurück will
        const bool alt_da = s_ww.laeuft || (s_eingerichtet && netz_lesen(s_alt));
        // Der Treiber von CHIP hält nur ein Netz und weist einen anderen Namen ab (kBoundsExceeded): erst das alte entfernen
        DeviceLayer::NetworkCommissioning::Network alt = {};
        bool anderes = false;
        if (auto *it = d.GetNetworks()) {
            anderes = it->Next(alt) && alt.networkIDLen > 0 &&
                      (alt.networkIDLen != ls || memcmp(alt.networkID, s_wlan_ssid, ls) != 0);
            it->Release();
        }
        if (anderes) (void)d.RemoveNetwork(ByteSpan(alt.networkID, alt.networkIDLen), debug, index);
        auto st = d.AddOrUpdateNetwork(ByteSpan(reinterpret_cast<const uint8_t *>(s_wlan_ssid), ls),
                                       ByteSpan(reinterpret_cast<const uint8_t *>(s_wlan_pw), lp), debug, index);
        if (st != DeviceLayer::NetworkCommissioning::Status::kSuccess) {
            ESP_LOGW(TAG, "WLAN %s nicht übernommen (%d)", s_wlan_ssid, static_cast<int>(st));
            (void)d.RevertConfiguration();
            s_ww.laeuft = false;
        } else {
            const int64_t ms = esp_timer_get_time() / 1000;
            snprintf(s_neu.ssid, sizeof s_neu.ssid, "%s", s_wlan_ssid);
            CHIP_ERROR e = d.ConnectWiFiNetwork(s_wlan_ssid, ls, s_wlan_pw, lp);
            // Übernommen (CommitConfiguration) wird erst, wenn es verbunden hat. Ohne bisheriges Netz gleich
            if (alt_da) n_wlanwechsel_beginnen(&s_ww, ms);
            else (void)d.CommitConfiguration();
            if (e != CHIP_NO_ERROR) {
                ESP_LOGW(TAG, "WLAN %s: %" CHIP_ERROR_FORMAT, s_wlan_ssid, e.Format());
                if (alt_da) netz_zurueck();
                s_ww.laeuft = false;
            } else {
                n_hotspot_wlan_neu(&s_hs, ms);
                ESP_LOGI(TAG, "WLAN %s hinterlegt, verbinde", s_wlan_ssid);
            }
        }
        memset(s_wlan_pw, 0, sizeof s_wlan_pw);
    });
    return err == CHIP_NO_ERROR ? 0 : -1;
}

// WLAN-Suche für die Oberfläche. Die Suche dauert rund 2 s und läuft in einer eigenen Aufgabe, nicht unter der
// Kernsperre (die API läuft unter np_sperren, der Takt darf nicht stehen). Die Antwort liefert das letzte
// Ergebnis und "sucht". Angestoßen wird nur per POST (suchen), die Seite fragt per GET nach, bis "sucht" false ist.
// Neu gesucht wird höchstens alle 10 s.
static wifi_ap_record_t s_netze[20];
static uint16_t s_netze_n;
static volatile bool s_sucht;
static int64_t s_gesucht_ms = -100000;
static void wlan_suche(void *)
{
    uint16_t n = 0;
    static wifi_ap_record_t ap[20];
    if (esp_wifi_scan_start(nullptr, true) == ESP_OK) {
        n = 20;
        if (esp_wifi_scan_get_ap_records(&n, ap) != ESP_OK) n = 0;
    }
    np_sperren();
    memcpy(s_netze, ap, sizeof ap);
    s_netze_n = n;
    np_freigeben();
    s_sucht = false;
    vTaskDelete(nullptr);
}

extern "C" int matter_n_wlan_netze(void *, bool suchen, n_json_t *aus)
{
    int64_t jetzt = esp_timer_get_time() / 1000;
    if (suchen && !s_sucht && !funk_fremd() && jetzt - s_gesucht_ms >= 10000) {
        s_gesucht_ms = jetzt;
        s_sucht = true;
        if (xTaskCreate(wlan_suche, "n_wlan_suche", 4096, nullptr, 3, nullptr) != pdPASS) s_sucht = false;
    }
    nj_obj(aus);
    nj_kb(aus, "sucht", s_sucht);
    nj_key(aus, "netze");
    nj_arr(aus);
    for (uint16_t i = 0; i < s_netze_n; i++) {
        const char *s = reinterpret_cast<const char *>(s_netze[i].ssid);
        if (!s[0]) continue;
        bool doppelt = false;
        for (uint16_t j = 0; j < i; j++)
            if (strcmp(s, reinterpret_cast<const char *>(s_netze[j].ssid)) == 0) doppelt = true;
        if (doppelt) continue;   // Liste kommt nach Signal sortiert, der erste ist der stärkste
        nj_obj(aus);
        nj_ks(aus, "ssid", s);
        nj_ki(aus, "rssi", s_netze[i].rssi);
        nj_kb(aus, "offen", s_netze[i].authmode == WIFI_AUTH_OPEN);
        nj_obj_ende(aus);
    }
    nj_arr_ende(aus);
    nj_obj_ende(aus);
    return 200;
}

extern "C" int matter_n_fabrics(void)
{
    return s_fabrics;
}

extern "C" bool matter_n_identify(void)
{
    return s_identify_bis_us >= 0 && esp_timer_get_time() < s_identify_bis_us;
}

// Für das Anlernen der Mühle (anlern_funk.cpp)
extern "C" bool matter_n_wlan_ruhig(void) { return !s_ww.laeuft && s_art == N_HOTSPOT_AUS; }

extern "C" bool matter_n_hotspot(void)
{
    return s_art != N_HOTSPOT_AUS;
}

extern "C" bool matter_n_wlan_schluessel(void *, char *puffer, size_t n)
{
    if (s_art != N_HOTSPOT_WPA2 || n < sizeof s_schluessel) return false;
    memcpy(puffer, s_schluessel, sizeof s_schluessel);
    return true;
}
