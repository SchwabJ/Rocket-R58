// Matter-Steckdose der Mühle: N als Controller, neben seiner Rolle als Matter-Gerät (matter_n.cpp).
//
// Alles ist getrennt vom Gerät: eigene Fabric-Tabelle, eigene Sitzungen, eigener UDP-Port, eigener Bereich im NVS. Die Fabrics
// von Apple Home sehen davon nichts, und eine ältere Software ohne diesen Teil lässt den Bereich im NVS einfach liegen.
// Der fertige Weg des SDK (DeviceControllerFactory) geht hier nicht: Er richtet die InteractionModelEngine neu ein, die das Gerät
// schon benutzt (CHIPDeviceControllerFactory.cpp, InitSystemState). Geteilt werden nur der Matter-Faden, mDNS und die Namensauflösung.
//
// Der Stapel entsteht erst, wenn es eine Matter-Dose gibt oder geben soll, und liegt im PSRAM (chip::Platform::New).
#include "matter_dose.h"

#include <stdio.h>
#include <string.h>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <nvs.h>

#include <app/CASEClientPool.h>
#include <app/CASESessionManager.h>
#include <app/InteractionModelEngine.h>
#include <app/OperationalSessionSetupPool.h>
#include <app/ReadClient.h>
#include <app/server/Server.h>
#include <app/util/basic-types.h>
#include <app-common/zap-generated/cluster-objects.h>
#include <controller/CHIPDeviceController.h>
#include <controller/InvokeInteraction.h>
#include <credentials/GroupDataProviderImpl.h>
#include <credentials/PersistentStorageOpCertStore.h>
#include <credentials/attestation_verifier/DeviceAttestationVerifier.h>
#include <crypto/DefaultSessionKeystore.h>
#include <crypto/PersistentStorageOperationalKeystore.h>
#include <lib/support/BytesToHex.h>
#include <lib/support/DefaultStorageKeyAllocator.h>
#include <platform/CHIPDeviceLayer.h>
#include <protocols/bdx/BdxTransferServer.h>
#include <protocols/secure_channel/MessageCounterManager.h>
#include <protocols/secure_channel/UnsolicitedStatusHandler.h>
#include <setup_payload/ManualSetupPayloadParser.h>
#include <setup_payload/QRCodeSetupPayloadParser.h>

using namespace chip;
using namespace chip::app::Clusters;

namespace {

const char *TAG = "matter_dose";
const char *NVS_NS = "rocket_mdo";
constexpr NodeId KNOTEN_ROCKET = 1, KNOTEN_DOSE = 2;   // in einer Fabric, die nur diese beiden kennt
constexpr uint16_t HERSTELLER = 0xFFF1;                // Test-ID wie das Gerät selbst (protokoll.yaml, matter.geraet)
// War die Dose kurz ohne Strom, kennt sie unsere Sitzung nicht mehr und schweigt. Ohne eigene Frist wiederholte der Stapel über 10 s
constexpr System::Clock::Timeout ANTWORT_FRIST = System::Clock::Milliseconds32(4000);
constexpr int64_t KOPPLUNG_MAX_US = 150 * 1000000LL;
constexpr uint32_t DER_MAX = Credentials::kMaxDERCertLength;

// ------------------------------------------------------------------ Ablage im NVS
// Schlüssel des SDK sind bis 32 Zeichen lang, NVS nimmt 15: lange als Hash, wie KeyValueStoreManagerImpl.cpp
class Ablage : public PersistentStorageDelegate
{
public:
    CHIP_ERROR SyncGetKeyValue(const char *key, void *buffer, uint16_t &size) override
    {
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
        char k[NVS_KEY_NAME_MAX_SIZE];
        size_t da = 0;
        esp_err_t e = nvs_get_blob(h, kurz(key, k), nullptr, &da);
        CHIP_ERROR r = CHIP_NO_ERROR;
        if (e != ESP_OK) r = CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND;
        else if (da > size || (da && !buffer)) r = CHIP_ERROR_BUFFER_TOO_SMALL;
        else if (da && nvs_get_blob(h, k, buffer, &da) != ESP_OK) r = CHIP_ERROR_PERSISTED_STORAGE_FAILED;
        else size = static_cast<uint16_t>(da);
        nvs_close(h);
        return r;
    }
    CHIP_ERROR SyncSetKeyValue(const char *key, const void *value, uint16_t size) override
    {
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return CHIP_ERROR_PERSISTED_STORAGE_FAILED;
        char k[NVS_KEY_NAME_MAX_SIZE];
        const bool ok = nvs_set_blob(h, kurz(key, k), value, size) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
        return ok ? CHIP_NO_ERROR : CHIP_ERROR_PERSISTED_STORAGE_FAILED;
    }
    CHIP_ERROR SyncDeleteKeyValue(const char *key) override
    {
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return CHIP_ERROR_PERSISTED_STORAGE_FAILED;
        char k[NVS_KEY_NAME_MAX_SIZE];
        esp_err_t e = nvs_erase_key(h, kurz(key, k));
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
        return e == ESP_OK                  ? CHIP_NO_ERROR
               : e == ESP_ERR_NVS_NOT_FOUND ? CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND
                                            : CHIP_ERROR_PERSISTED_STORAGE_FAILED;
    }
    static void leeren()
    {
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
        if (nvs_erase_all(h) == ESP_OK) nvs_commit(h);
        nvs_close(h);
    }

private:
    static const char *kurz(const char *key, char k[NVS_KEY_NAME_MAX_SIZE])
    {
        uint8_t hash[Crypto::kSHA1_Hash_Length];
        if (strlen(key) < NVS_KEY_NAME_MAX_SIZE) {
            strcpy(k, key);
        } else if (Crypto::Hash_SHA1(reinterpret_cast<const uint8_t *>(key), strlen(key), hash) != CHIP_NO_ERROR ||
                   Encoding::BytesToLowercaseHexString(hash, (NVS_KEY_NAME_MAX_SIZE - 1) / 2, k, NVS_KEY_NAME_MAX_SIZE) != CHIP_NO_ERROR) {
            k[0] = 0;   // NVS lehnt einen leeren Schlüssel ab
        }
        return k;
    }
};

// Sitzungen werden nicht zum Wiederaufnehmen gemerkt: Das schriebe bei jedem Verbinden ins NVS. Nach einem Neustart kostet es
// dafür einmal den vollen Aufbau
class KeineWiederaufnahme : public SessionResumptionStorage
{
    CHIP_ERROR FindByScopedNodeId(const ScopedNodeId &, ResumptionIdStorage &, Crypto::P256ECDHDerivedSecret &, CATValues &) override
    {
        return CHIP_ERROR_KEY_NOT_FOUND;
    }
    CHIP_ERROR FindByResumptionId(ConstResumptionIdView, ScopedNodeId &, Crypto::P256ECDHDerivedSecret &, CATValues &) override
    {
        return CHIP_ERROR_KEY_NOT_FOUND;
    }
    CHIP_ERROR Save(const ScopedNodeId &, ConstResumptionIdView, const Crypto::P256ECDHDerivedSecret &, const CATValues &) override
    {
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR DeleteAll(FabricIndex) override { return CHIP_NO_ERROR; }
};

// ------------------------------------------------------------------ Kopplung
// Der Herstellernachweis (DAC) wird nicht geprüft: Dafür bräuchte es die Wurzelzertifikate aller Hersteller. Dass es das Gerät
// ist, zu dem der Code gehört, beweist schon der Code selbst (SPAKE2+), und die Sitzung ist damit verschlüsselt
class OhneNachweis : public Credentials::DeviceAttestationVerifier
{
    using R = Credentials::AttestationVerificationResult;
    void VerifyAttestationInformation(const AttestationInfo &i, Callback::Callback<OnAttestationInformationVerification> *cb) override
    {
        cb->mCall(cb->mContext, i, R::kSuccess);
    }
    void CheckForRevokedDACChain(const AttestationInfo &i, Callback::Callback<OnAttestationInformationVerification> *cb) override
    {
        cb->mCall(cb->mContext, i, R::kSuccess);
    }
    R ValidateCertificationDeclarationSignature(const ByteSpan &, ByteSpan &) override { return R::kSuccess; }
    R ValidateCertificateDeclarationPayload(const ByteSpan &, const ByteSpan &, const Credentials::DeviceInfoForAttestation &) override
    {
        return R::kSuccess;
    }
    CHIP_ERROR VerifyNodeOperationalCSRInformation(const ByteSpan &, const ByteSpan &, const ByteSpan &, const Crypto::P256PublicKey &,
                                                   const ByteSpan &) override
    {
        return CHIP_NO_ERROR;
    }
};

// Stellt die Ausweise der Fabric aus. Der Wurzelschlüssel entsteht für die Kopplung und wird danach verworfen: Er unterschreibt
// genau zwei Zertifikate, das von N und das der Dose. Ohne Ende der Gültigkeit, die Uhr der Dose ist unbekannt
class Aussteller : public Controller::OperationalCredentialsDelegate
{
public:
    CHIP_ERROR beginnen()
    {
        ReturnErrorOnFailure(mWurzel.Initialize(Crypto::ECPKeyTarget::ECDSA));
        ReturnErrorOnFailure(Crypto::DRBG_get_bytes(mIpk, sizeof mIpk));
        do ReturnErrorOnFailure(Crypto::DRBG_get_bytes(reinterpret_cast<uint8_t *>(&mFabric), sizeof mFabric));
        while (!IsValidFabricId(mFabric));
        Credentials::ChipDN dn;
        ReturnErrorOnFailure(dn.AddAttribute_MatterRCACId(1));
        MutableByteSpan s(mRcac);
        Credentials::X509CertRequestParams p = {1, AB, Credentials::kNullCertTime, dn, dn, NullOptional};
        ReturnErrorOnFailure(Credentials::NewRootX509Cert(p, mWurzel, s));
        mRcacN = s.size();
        return CHIP_NO_ERROR;
    }
    CHIP_ERROR ausstellen(NodeId knoten, const ByteSpan &csr, MutableByteSpan &noc)
    {
        Crypto::P256PublicKey pub;
        ReturnErrorOnFailure(Crypto::VerifyCertificateSigningRequest(csr.data(), csr.size(), pub));
        Credentials::ChipDN dn, aus;
        ReturnErrorOnFailure(aus.AddAttribute_MatterRCACId(1));
        ReturnErrorOnFailure(dn.AddAttribute_MatterFabricId(mFabric));
        ReturnErrorOnFailure(dn.AddAttribute_MatterNodeId(knoten));
        Credentials::X509CertRequestParams p = {static_cast<int64_t>(knoten) + 1, AB, Credentials::kNullCertTime, dn, aus, NullOptional};
        return Credentials::NewNodeOperationalX509Cert(p, pub, mWurzel, noc);
    }
    ByteSpan rcac() const { return ByteSpan(mRcac, mRcacN); }
    ByteSpan ipk() const { return ByteSpan(mIpk); }

    CHIP_ERROR GenerateNOCChain(const ByteSpan &csrElements, const ByteSpan &, const ByteSpan &, const ByteSpan &, const ByteSpan &,
                                const ByteSpan &, Callback::Callback<Controller::OnNOCChainGeneration> *fertig) override
    {
        TLV::TLVReader r;
        r.Init(csrElements);
        ReturnErrorOnFailure(r.Next(TLV::kTLVType_Structure, TLV::AnonymousTag()));
        TLV::TLVType aussen;
        ReturnErrorOnFailure(r.EnterContainer(aussen));
        ReturnErrorOnFailure(r.Next(TLV::kTLVType_ByteString, TLV::ContextTag(1)));
        ByteSpan csr;
        ReturnErrorOnFailure(r.Get(csr));
        Platform::ScopedMemoryBuffer<uint8_t> b;
        VerifyOrReturnError(b.Alloc(DER_MAX), CHIP_ERROR_NO_MEMORY);
        MutableByteSpan noc(b.Get(), DER_MAX);
        ReturnErrorOnFailure(ausstellen(KNOTEN_DOSE, csr, noc));
        fertig->mCall(fertig->mContext, CHIP_NO_ERROR, noc, ByteSpan(), rcac(), MakeOptional(Crypto::IdentityProtectionKeySpan(mIpk)),
                      MakeOptional(KNOTEN_ROCKET));
        return CHIP_NO_ERROR;
    }

private:
    static constexpr uint32_t AB = 86400;   // 2. Januar 2000: 0 hieße „kein Datum“
    Crypto::P256Keypair mWurzel;
    FabricId mFabric = 0;
    uint8_t mIpk[Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES] = {};
    uint8_t mRcac[DER_MAX];
    size_t mRcacN = 0;
};

// ------------------------------------------------------------------ der Stapel
struct Stapel {
    Ablage ablage;
    PersistentStorageOperationalKeystore schluessel;
    Credentials::PersistentStorageOpCertStore zertifikate;
    Crypto::DefaultSessionKeystore sitzungsschluessel;
    Credentials::GroupDataProviderImpl gruppen{1, 1};
    KeineWiederaufnahme wiederaufnahme;
    FabricTable fabrics;
#if CONFIG_NETWORK_LAYER_BLE
    Ble::BleLayer blind;   // nie eingeschaltet: Der Transport nähme dem Gerät sonst das Bluetooth weg (BLEBase::Init)
#endif
    DeviceTransportMgr transport;
    SessionManager sitzungen;
    Messaging::ExchangeManager austausch;
    secure_channel::MessageCounterManager zaehler;
    Protocols::SecureChannel::UnsolicitedStatusHandler status;
    bdx::BDXTransferServer bdx;
    app::DefaultTimerDelegate zeitgeber;
    CASEClientPool<1> clients;
    OperationalSessionSetupPool<1> aufbau;
    CASESessionManager fall;
    Controller::DeviceControllerSystemState *system = nullptr;

    CHIP_ERROR beginnen()
    {
        auto *udp = DeviceLayer::UDPEndPointManager();
        ReturnErrorOnFailure(schluessel.Init(&ablage));
        ReturnErrorOnFailure(zertifikate.Init(&ablage));
        gruppen.SetStorageDelegate(&ablage);
        gruppen.SetSessionKeystore(&sitzungsschluessel);
        ReturnErrorOnFailure(gruppen.Init());
        FabricTable::InitParams f;
        f.storage = &ablage;
        f.operationalKeystore = &schluessel;
        f.opCertStore = &zertifikate;
        ReturnErrorOnFailure(fabrics.Init(f));
        ReturnErrorOnFailure(transport.Init(Transport::UdpListenParameters(udp).SetAddressType(Inet::IPAddressType::kIPv6).SetListenPort(0)
#if INET_CONFIG_ENABLE_IPV4
                                                ,
                                            Transport::UdpListenParameters(udp).SetAddressType(Inet::IPAddressType::kIPv4).SetListenPort(0)
#endif
#if CONFIG_NETWORK_LAYER_BLE
                                                ,
                                            Transport::BleListenParameters(&blind)
#endif
#if INET_CONFIG_ENABLE_TCP_ENDPOINT   // nur beim Prüfen auf dem Rechner, N hat kein Matter über TCP
                                                ,
                                            Transport::TcpListenParameters(DeviceLayer::TCPEndPointManager())
                                                .SetAddressType(Inet::IPAddressType::kIPv6)
                                                .SetListenPort(0)
                                                .SetServerListenEnabled(false)
#if INET_CONFIG_ENABLE_IPV4
                                                ,
                                            Transport::TcpListenParameters(DeviceLayer::TCPEndPointManager())
                                                .SetAddressType(Inet::IPAddressType::kIPv4)
                                                .SetListenPort(0)
                                                .SetServerListenEnabled(false)
#endif
#endif
                                                ));
        ReturnErrorOnFailure(sitzungen.Init(&DeviceLayer::SystemLayer(), &transport, &zaehler, &ablage, &fabrics, sitzungsschluessel));
        ReturnErrorOnFailure(austausch.Init(&sitzungen));
        ReturnErrorOnFailure(zaehler.Init(&austausch));
        ReturnErrorOnFailure(status.Init(&austausch));
        CASEClientInitParams c;
        c.sessionManager = &sitzungen;
        c.sessionResumptionStorage = &wiederaufnahme;
        c.exchangeMgr = &austausch;
        c.fabricTable = &fabrics;
        c.groupDataProvider = &gruppen;
        CASESessionManagerConfig k;
        k.sessionInitParams = c;
        k.clientPool = &clients;
        k.sessionSetupPool = &aufbau;
        return fall.Init(&DeviceLayer::SystemLayer(), k);
    }

    // Für DeviceCommissioner. Die Vorräte und Platzhalter fasst nur Shutdown an, und dazu kommt es nie: Ein Halter bleibt immer
    CHIP_ERROR fuer_kopplung()
    {
        if (system) return CHIP_NO_ERROR;
        Controller::DeviceControllerSystemStateParams p;
        p.systemLayer = &DeviceLayer::SystemLayer();
        p.udpEndPointManager = DeviceLayer::UDPEndPointManager();
        p.fabricTable = &fabrics;
#if CONFIG_NETWORK_LAYER_BLE
        p.bleLayer = &blind;
#endif
        p.groupDataProvider = &gruppen;
        p.sessionKeystore = &sitzungsschluessel;
        p.externalSessionResumptionStorage = &wiederaufnahme;
        p.transportMgr = &transport;
        p.sessionMgr = &sitzungen;
        p.unsolicitedStatusHandler = &status;
        p.exchangeMgr = &austausch;
        p.messageCounterManager = &zaehler;
        p.bdxTransferServer = &bdx;
        p.caseSessionManager = &fall;
        p.sessionSetupPool = reinterpret_cast<Controller::DeviceControllerSystemStateParams::SessionSetupPool *>(&aufbau);
        p.caseClientPool = reinterpret_cast<Controller::DeviceControllerSystemStateParams::CASEClientPool *>(&clients);
        p.timerDelegate = &zeitgeber;
        p.reportScheduler = Server::GetInstance().GetReportScheduler();
        system = Platform::New<Controller::DeviceControllerSystemState>(std::move(p));
        VerifyOrReturnError(system, CHIP_ERROR_NO_MEMORY);
        system->Retain();
        return CHIP_NO_ERROR;
    }
    FabricIndex index() const
    {
        for (const auto &f : fabrics) return f.GetFabricIndex();
        return kUndefinedFabricIndex;
    }
};

Stapel *s_st;                       // nur im Matter-Faden
SemaphoreHandle_t s_sperre;         // schützt s_stand
mdo_stand_t s_stand;
volatile bool s_gekoppelt, s_koppelt, s_abbruch;
volatile bool s_meldet_ab;           // mdo_entfernen() läuft bis zum Aufräumen. Nie zugleich mit s_koppelt, beide setzt man unter s_sperre
int64_t s_koppelt_seit_us;

void stand(mdo_schritt_t s, mdo_ergebnis_t e)
{
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    s_stand.schritt = s;
    s_stand.ergebnis = e;
    xSemaphoreGive(s_sperre);
}

CHIP_ERROR stapel_holen()
{
    if (s_st) return CHIP_NO_ERROR;
    Stapel *s = Platform::New<Stapel>();
    VerifyOrReturnError(s, CHIP_ERROR_NO_MEMORY);
    CHIP_ERROR e = s->beginnen();
    // Halb eingerichtet nicht wieder freigeben: Teile sind schon beim Netz angemeldet. Der Fehler wiederholt sich dann nicht im Kreis
    static bool gescheitert;
    if (e != CHIP_NO_ERROR || gescheitert) {
        gescheitert = true;
        ESP_LOGE(TAG, "Stapel: %" CHIP_ERROR_FORMAT, e.Format());
        return e == CHIP_NO_ERROR ? CHIP_ERROR_INCORRECT_STATE : e;
    }
    s_st = s;
    ESP_LOGI(TAG, "Stapel %u Byte, intern frei %u, Tiefstwert %u", static_cast<unsigned>(sizeof(Stapel)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
    return CHIP_NO_ERROR;
}

// ------------------------------------------------------------------ ein Auftrag an die Dose: verbinden, dann lesen, schalten oder abmelden
// Immer nur einer zugleich. Wer wartet, geht nach seiner Frist; der Auftrag selbst läuft zu Ende und meldet dann niemandem mehr
enum class Tun { LESEN, SCHALTEN, ABMELDEN };
struct Auftrag;
void auftrag_ende(CHIP_ERROR e);

struct Leser : app::ReadClient::Callback {
    void OnAttributeData(const app::ConcreteDataAttributePath &p, TLV::TLVReader *d, const app::StatusIB &st) override;
    void OnError(CHIP_ERROR e) override { fehler = e; }
    void OnDone(app::ReadClient *) override;
    void OnDeallocatePaths(app::ReadPrepareParams &&) override {}
    CHIP_ERROR fehler = CHIP_NO_ERROR;
};

struct Auftrag {
    bool laeuft = false;
    uint32_t lauf = 0;                    // zählt jeden Beginn: Eine Antwort auf einen früheren Lauf gilt nicht mehr
    Tun tun = Tun::LESEN;
    bool an = false;
    bool verbindet = false;               // wartet noch auf die Sitzung, gesendet ist nichts
    bool nochmal = false;                 // eine Sitzung, die die Dose vergessen hat: einmal neu aufbauen
    EndpointId ep = kInvalidEndpointId;   // was geschaltet wird
    bool hat = false, ist = false;
    uint8_t fremd_index = 0;              // unter welcher Nummer uns die Dose führt
    char name[40] = "";
    Leser leser;
    app::AttributePathParams pfade[3];
    Platform::UniquePtr<app::ReadClient> client;
    uint32_t nummer = 0;                  // wem das Ergebnis gehört
} s_a;

void auftrag_ende(CHIP_ERROR e, uint32_t lauf)
{
    if (lauf == s_a.lauf) auftrag_ende(e);
}

SemaphoreHandle_t s_einer;                // ein Aufrufer zugleich
SemaphoreHandle_t s_fertig;               // Ergebnis liegt bereit
struct {
    uint32_t nummer;
    CHIP_ERROR fehler = CHIP_NO_ERROR;
    bool hat, ist;
    EndpointId ep;
} s_erg;

// Der jüngste Auftrag und ob noch jemand darauf wartet, unter s_sperre. Wer seine Frist abgewartet hat, meldet „antwortet nicht“:
// Danach darf nichts mehr gesendet werden, sonst ginge die Mühle an, sobald die Dose wieder Strom hat, auch im Standby
struct Wunsch {
    Tun tun;
    bool an;
    uint32_t nummer;                      // 0 = niemand wartet
} s_wunsch;

Wunsch wunsch()
{
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    const Wunsch w = s_wunsch;
    xSemaphoreGive(s_sperre);
    return w;
}
bool erstes_lesen() { return s_koppelt && !s_a.nummer; }   // nach der Kopplung, ohne Auftraggeber
bool gilt_noch() { return erstes_lesen() || (s_a.nummer && s_a.nummer == wunsch().nummer); }

void verbunden(void *, Messaging::ExchangeManager &m, const SessionHandle &s);
void nicht_verbunden(void *, const ScopedNodeId &, CHIP_ERROR e)
{
    s_a.verbindet = false;
    auftrag_ende(e);
}
Callback::Callback<OnDeviceConnected> s_cb_ja(verbunden, nullptr);
Callback::Callback<OnDeviceConnectionFailure> s_cb_nein(nicht_verbunden, nullptr);

void verbinden()
{
    s_a.verbindet = true;
    s_st->fall.FindOrEstablishSession(ScopedNodeId(KNOTEN_DOSE, s_st->index()), &s_cb_ja, &s_cb_nein);
}

void Leser::OnAttributeData(const app::ConcreteDataAttributePath &p, TLV::TLVReader *d, const app::StatusIB &st)
{
    if (!d || !st.IsSuccess()) return;
    if (p.mClusterId == OnOff::Id) {
        bool v;
        if (s_a.hat || d->Get(v) != CHIP_NO_ERROR) return;   // eine Leiste: die erste Dose zählt
        s_a.ep = p.mEndpointId;
        s_a.hat = true;
        s_a.ist = v;
    } else if (p.mClusterId == OperationalCredentials::Id) {
        (void)d->Get(s_a.fremd_index);
    } else if (p.mClusterId == BasicInformation::Id) {
        CharSpan t;
        if (d->Get(t) != CHIP_NO_ERROR || t.empty()) return;
        snprintf(s_a.name, sizeof s_a.name, "%.*s", static_cast<int>(t.size()), t.data());
    }
}

void Leser::OnDone(app::ReadClient *)
{
    CHIP_ERROR e = fehler;
    s_a.client.reset();
    if (e == CHIP_NO_ERROR && s_a.tun == Tun::ABMELDEN) {
        // jetzt ist bekannt, unter welcher Nummer: abmelden über die noch stehende Sitzung
        auto h = s_st->sitzungen.FindSecureSessionForNode(ScopedNodeId(KNOTEN_DOSE, s_st->index()), MakeOptional(Transport::SecureSession::Type::kCASE));
        if (h.HasValue() && s_a.fremd_index) {
            OperationalCredentials::Commands::RemoveFabric::Type c;
            c.fabricIndex = s_a.fremd_index;
            e = Controller::InvokeCommandRequest(
                &s_st->austausch, h.Value(), kRootEndpointId, c, [n = s_a.lauf](const auto &, const auto &, const auto &) { auftrag_ende(CHIP_NO_ERROR, n); },
                [n = s_a.lauf](CHIP_ERROR f) { auftrag_ende(f, n); });
            if (e == CHIP_NO_ERROR) return;
        }
    }
    auftrag_ende(e);
}

void verbunden(void *, Messaging::ExchangeManager &m, const SessionHandle &s)
{
    CHIP_ERROR e;
    s_a.verbindet = false;
    if (!gilt_noch()) {
        auftrag_ende(CHIP_ERROR_TIMEOUT);
        return;
    }
    if (s_a.tun == Tun::SCHALTEN && s_a.ep != kInvalidEndpointId) {
        auto ja = [n = s_a.lauf](const app::ConcreteCommandPath &, const app::StatusIB &, const auto &) {
            if (n != s_a.lauf) return;
            s_a.hat = true;
            s_a.ist = s_a.an;
            auftrag_ende(CHIP_NO_ERROR);
        };
        auto nein = [n = s_a.lauf](CHIP_ERROR f) { auftrag_ende(f, n); };
        e = s_a.an ? Controller::InvokeCommandRequest(&m, s, s_a.ep, OnOff::Commands::On::Type(), ja, nein, MakeOptional(ANTWORT_FRIST))
                   : Controller::InvokeCommandRequest(&m, s, s_a.ep, OnOff::Commands::Off::Type(), ja, nein, MakeOptional(ANTWORT_FRIST));
    } else {
        // OnOff ohne Endpunkt: Welcher es ist, sagt die Dose. Gemerkt wird er danach
        s_a.pfade[0] = s_a.ep == kInvalidEndpointId ? app::AttributePathParams(OnOff::Id, OnOff::Attributes::OnOff::Id)
                                                     : app::AttributePathParams(s_a.ep, OnOff::Id, OnOff::Attributes::OnOff::Id);
        s_a.pfade[1] = app::AttributePathParams(kRootEndpointId, BasicInformation::Id, BasicInformation::Attributes::ProductName::Id);
        s_a.pfade[2] = app::AttributePathParams(kRootEndpointId, OperationalCredentials::Id,
                                                OperationalCredentials::Attributes::CurrentFabricIndex::Id);
        app::ReadPrepareParams p(s);
        p.mpAttributePathParamsList = s_a.pfade;
        p.mAttributePathParamsListSize = s_a.tun == Tun::LESEN && s_a.ep != kInvalidEndpointId ? 1 : 3;
        p.mTimeout = ANTWORT_FRIST;
        s_a.leser.fehler = CHIP_NO_ERROR;
        s_a.client = Platform::MakeUnique<app::ReadClient>(app::InteractionModelEngine::GetInstance(), &m, s_a.leser,
                                                           app::ReadClient::InteractionType::Read);
        e = s_a.client ? s_a.client->SendRequest(p) : CHIP_ERROR_NO_MEMORY;
        if (e != CHIP_NO_ERROR) s_a.client.reset();
    }
    if (e != CHIP_NO_ERROR) auftrag_ende(e);
}

void auftrag_beginnen(Tun tun, bool an, uint32_t nummer)
{
    s_a.laeuft = true;
    s_a.lauf++;
    s_a.tun = tun;
    s_a.an = an;
    // Nur eine Sitzung von früher kann veraltet sein. Nach der Frist gilt sie schon als tot und wird nicht mehr gefunden, also vorher nachsehen
    s_a.nochmal = s_st->sitzungen.FindSecureSessionForNode(ScopedNodeId(KNOTEN_DOSE, s_st->index()),
                                                           MakeOptional(Transport::SecureSession::Type::kCASE)).HasValue();
    s_a.hat = false;
    s_a.nummer = nummer;
    verbinden();
}

void ep_merken(EndpointId ep)
{
    uint16_t v = ep;
    (void)s_st->ablage.SyncSetKeyValue("dose_ep", &v, sizeof v);
}

void kopplung_fertig(mdo_ergebnis_t e);

/** Den jüngsten Auftrag beginnen. Baut ein abgelaufener noch die Verbindung auf, bekommt der neue sie. Im Matter-Faden */
void antreten(intptr_t)
{
    const Wunsch w = wunsch();
    if (!w.nummer || w.nummer == s_a.nummer || s_koppelt) return;
    if (s_a.laeuft) {   // sonst holt ihn auftrag_ende() nach
        if (s_a.verbindet) {
            s_a.tun = w.tun;
            s_a.an = w.an;
            s_a.nummer = w.nummer;
        }
        return;
    }
    if (stapel_holen() != CHIP_NO_ERROR || s_st->index() == kUndefinedFabricIndex) return;
    if (s_a.ep == kInvalidEndpointId) {
        uint16_t v, m = sizeof v;
        if (s_st->ablage.SyncGetKeyValue("dose_ep", &v, m) == CHIP_NO_ERROR && m == sizeof v) s_a.ep = v;
    }
    auftrag_beginnen(w.tun, w.an, w.nummer);
}

void auftrag_ende(CHIP_ERROR e)
{
    if (!s_a.laeuft) return;
    if (e != CHIP_NO_ERROR && s_a.nochmal && s_a.tun != Tun::ABMELDEN && !erstes_lesen() && gilt_noch()) {
        // Die Dose war kurz ohne Strom: Ihre Sitzung ist weg, unsere noch da
        s_a.nochmal = false;
        s_st->sitzungen.ExpireAllSessions(ScopedNodeId(KNOTEN_DOSE, s_st->index()));
        (void)DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) { verbinden(); });   // nicht aus dem Rückruf der alten Sitzung heraus
        return;
    }
    s_a.laeuft = false;
    if (erstes_lesen()) {   // das erste Lesen nach der Kopplung
        if (e == CHIP_NO_ERROR && s_a.hat) {
            ep_merken(s_a.ep);
            xSemaphoreTake(s_sperre, portMAX_DELAY);
            snprintf(s_stand.name, sizeof s_stand.name, "%s", s_a.name);
            xSemaphoreGive(s_sperre);
            kopplung_fertig(MDO_OK);
        } else {
            kopplung_fertig(e == CHIP_NO_ERROR ? MDO_KEINE_DOSE : MDO_NETZ);
        }
        return;
    }
    if (s_a.tun == Tun::SCHALTEN && e == CHIP_NO_ERROR && !s_a.hat) e = CHIP_ERROR_KEY_NOT_FOUND;
    if (e == CHIP_NO_ERROR && s_a.tun == Tun::SCHALTEN && s_a.ist != s_a.an && gilt_noch()) {   // der Endpunkt war noch unbekannt, jetzt schalten
        s_a.laeuft = true;
        s_a.hat = false;
        (void)DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) { verbinden(); });
        return;
    }
    if (!gilt_noch()) {   // darauf wartet niemand mehr, vielleicht aber schon der nächste
        (void)DeviceLayer::PlatformMgr().ScheduleWork(antreten);
        return;
    }
    s_erg.nummer = s_a.nummer;
    s_erg.fehler = e;
    s_erg.hat = s_a.hat;
    s_erg.ist = s_a.ist;
    s_erg.ep = s_a.ep;
    xSemaphoreGive(s_fertig);
}

// ------------------------------------------------------------------ Kopplung: Ablauf
// Der Kommissar sagt beim Scheitern der Suche nur, dass es vorbei ist, nicht warum (RendezvousCleanup ohne Gerät)
struct Kommissar : Controller::DeviceCommissioner {
    void OnSessionEstablishmentError(CHIP_ERROR e) override
    {
        grund = e;
        DeviceCommissioner::OnSessionEstablishmentError(e);
    }
    CHIP_ERROR grund = CHIP_NO_ERROR;
};

struct Kopplung : Controller::DevicePairingDelegate {
    Kommissar kommissar;
    Aussteller aussteller;
    OhneNachweis nachweis;

    CHIP_ERROR beginnen(const char *code);
    void OnPairingComplete(CHIP_ERROR e) override;
    void OnStatusUpdate(Controller::DevicePairingDelegate::Status s) override
    {
        if (s == SecurePairingFailed) OnPairingComplete(kommissar.grund);
    }
    void OnCommissioningComplete(NodeId, CHIP_ERROR e) override;
    void OnCommissioningFailure(PeerId, const Controller::CompletionStatus &c) override;
    void OnCommissioningStageStart(PeerId, Controller::CommissioningStage s) override
    {
        stand(s >= Controller::CommissioningStage::kEvictPreviousCaseSessions ? MDO_S_VERBINDET : MDO_S_TRAEGT_EIN, MDO_OK);
    }
    bool voll = false;
};
Kopplung *s_k;

CHIP_ERROR Kopplung::beginnen(const char *code)
{
    ReturnErrorOnFailure(s_st->fuer_kopplung());
    ReturnErrorOnFailure(aussteller.beginnen());
    uint8_t csr[Crypto::kMIN_CSR_Buffer_Size];
    MutableByteSpan cs(csr);
    Optional<FabricIndex> neu;
    ReturnErrorOnFailure(s_st->fabrics.AllocatePendingOperationalKey(neu, cs));
    Platform::ScopedMemoryBuffer<uint8_t> b;
    VerifyOrReturnError(b.Alloc(DER_MAX), CHIP_ERROR_NO_MEMORY);
    MutableByteSpan noc(b.Get(), DER_MAX);
    ReturnErrorOnFailure(aussteller.ausstellen(KNOTEN_ROCKET, cs, noc));

    Controller::CommissionerInitParams p;
    p.systemState = s_st->system;
    p.operationalCredentialsDelegate = &aussteller;
    p.controllerNOC = noc;
    p.controllerRCAC = aussteller.rcac();
    p.removeFromFabricTableOnShutdown = false;
    p.controllerVendorId = VendorId(HERSTELLER);
    p.pairingDelegate = this;
    p.deviceAttestationVerifier = &nachweis;
    ReturnErrorOnFailure(kommissar.Init(p));
    uint8_t kurz[sizeof(uint64_t)];
    MutableByteSpan ks(kurz);
    ReturnErrorOnFailure(kommissar.GetCompressedFabricIdBytes(ks));
    ReturnErrorOnFailure(Credentials::SetSingleIpkEpochKey(&s_st->gruppen, kommissar.GetFabricIndex(), aussteller.ipk(), ks));
    Controller::CommissioningParameters cp;
    cp.SetSkipCommissioningComplete(false);
    return kommissar.PairDevice(KNOTEN_DOSE, code, cp, Controller::DiscoveryType::kDiscoveryNetworkOnly);
}

void Kopplung::OnPairingComplete(CHIP_ERROR e)
{
    if (e == CHIP_NO_ERROR) {
        stand(MDO_S_TRAEGT_EIN, MDO_OK);
        return;
    }
    ESP_LOGW(TAG, "Code nicht angenommen: %" CHIP_ERROR_FORMAT, e.Format());
    kopplung_fertig(e == CHIP_ERROR_TIMEOUT || e == CHIP_ERROR_NOT_FOUND ? MDO_NICHT_GEFUNDEN : MDO_ABGELEHNT);
}

void Kopplung::OnCommissioningFailure(PeerId, const Controller::CompletionStatus &c)
{
    voll = c.operationalCertStatus.HasValue() && c.operationalCertStatus.Value() == OperationalCredentials::NodeOperationalCertStatusEnum::kTableFull;
}

void Kopplung::OnCommissioningComplete(NodeId, CHIP_ERROR e)
{
    if (e != CHIP_NO_ERROR) {
        ESP_LOGW(TAG, "Kopplung abgebrochen: %" CHIP_ERROR_FORMAT, e.Format());
        kopplung_fertig(voll ? MDO_VOLL : MDO_NETZ);
        return;
    }
    s_a.ep = kInvalidEndpointId;
    s_a.name[0] = 0;
    auftrag_beginnen(Tun::LESEN, false, 0);
}

/** Nur im Matter-Faden und nie aus einem Rückruf des Auftrags */
void fabric_weg()
{
    // Ein Auftrag, der noch auf die Dose wartet, endet hier. Sonst hielte eine neue Kopplung sein Scheitern für ihr eigenes
    s_cb_ja.Cancel();
    s_cb_nein.Cancel();
    s_a.client.reset();
    s_a.laeuft = s_a.verbindet = false;
    s_a.lauf++;
    if (s_st && s_st->index() != kUndefinedFabricIndex) {
        const FabricIndex i = s_st->index();
        s_st->fall.ReleaseSessionsForFabric(i);
        s_st->sitzungen.ExpireAllSessionsForFabric(i);
        (void)s_st->gruppen.RemoveFabric(i);
        (void)s_st->fabrics.Delete(i);
    }
    Ablage::leeren();
    s_a.ep = kInvalidEndpointId;
    s_gekoppelt = false;
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    s_stand.name[0] = s_stand.kennung[0] = 0;
    xSemaphoreGive(s_sperre);
}

void kennung_setzen()
{
    const FabricInfo *f = s_st->fabrics.FindFabricWithIndex(s_st->index());
    if (!f) return;
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    snprintf(s_stand.kennung, sizeof s_stand.kennung, "%08lX%08lX-%u", static_cast<unsigned long>(f->GetCompressedFabricId() >> 32),
             static_cast<unsigned long>(f->GetCompressedFabricId()), static_cast<unsigned>(KNOTEN_DOSE));
    xSemaphoreGive(s_sperre);
}

mdo_ergebnis_t s_ende;
// Aufräumen erst im nächsten Schritt des Matter-Fadens: Der Aufruf kommt aus dem Kommissar selbst
void kopplung_fertig(mdo_ergebnis_t e)
{
    s_ende = e;
    (void)DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        if (!s_k) return;
        s_k->kommissar.RegisterPairingDelegate(nullptr);
        (void)s_k->kommissar.StopPairing(KNOTEN_DOSE);
        s_k->kommissar.Shutdown();
        s_k->~Kopplung();
        memset(static_cast<void *>(s_k), 0, sizeof *s_k);   // Code und Wurzelschlüssel
        Platform::MemoryFree(s_k);
        s_k = nullptr;
        if (s_ende == MDO_OK) {
            s_gekoppelt = true;
            kennung_setzen();
        } else {
            fabric_weg();
        }
        s_koppelt = false;
        stand(s_ende == MDO_OK ? MDO_S_FERTIG : MDO_S_FEHLER, s_ende);
        ESP_LOGI(TAG, "Kopplung: %d nach %lld s, intern frei %u, Tiefstwert %u", static_cast<int>(s_ende),
                 (esp_timer_get_time() - s_koppelt_seit_us) / 1000000, static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
    });
}

bool vorbereiten()
{
    static StaticSemaphore_t a, b, c;
    if (!s_sperre) {
        s_einer = xSemaphoreCreateMutexStatic(&a);
        s_fertig = xSemaphoreCreateBinaryStatic(&b);
        s_sperre = xSemaphoreCreateMutexStatic(&c);
    }
    return true;
}

mdo_ergebnis_t auftrag(Tun tun, bool an, bool *ist, uint32_t frist_ms)
{
    static uint32_t nummer;
    if (xSemaphoreTake(s_einer, pdMS_TO_TICKS(frist_ms)) != pdTRUE) return MDO_NETZ;
    const uint32_t n = ++nummer;
    xSemaphoreTake(s_fertig, 0);
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    s_wunsch = {tun, an, n};
    xSemaphoreGive(s_sperre);
    mdo_ergebnis_t r = MDO_NETZ;
    if (DeviceLayer::PlatformMgr().ScheduleWork(antreten) == CHIP_NO_ERROR && xSemaphoreTake(s_fertig, pdMS_TO_TICKS(frist_ms)) == pdTRUE &&
        s_erg.nummer == n && s_erg.fehler == CHIP_NO_ERROR) {
        r = s_erg.hat || tun == Tun::ABMELDEN ? MDO_OK : MDO_KEINE_DOSE;
        if (ist) *ist = s_erg.ist;
    }
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    s_wunsch.nummer = 0;
    xSemaphoreGive(s_sperre);
    xSemaphoreGive(s_einer);
    return r;
}

char s_code[64];
}   // namespace

// ------------------------------------------------------------------ Schnittstelle
extern "C" bool mdo_gekoppelt(void)
{
    static bool gelesen;
    if (!gelesen) {   // ohne den Stapel anzulegen: gibt es überhaupt eine Fabric?
        uint16_t v, m = sizeof v;
        s_gekoppelt = Ablage().SyncGetKeyValue("dose_ep", &v, m) == CHIP_NO_ERROR;
        gelesen = true;
    }
    return s_gekoppelt;
}

extern "C" mdo_ergebnis_t mdo_koppeln(const char *code)
{
    vorbereiten();
    if (s_koppelt || s_meldet_ab) return MDO_LAEUFT;
    SetupPayload p;
    const bool qr = strncmp(code, "MT:", 3) == 0;
    CHIP_ERROR e = qr ? QRCodeSetupPayloadParser(code).populatePayload(p) : ManualSetupPayloadParser(code).populatePayload(p);
    if (e != CHIP_NO_ERROR || strlen(code) >= sizeof s_code) return MDO_CODE;
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    const bool frei = !s_koppelt && !s_meldet_ab;
    if (frei) s_koppelt = true;
    xSemaphoreGive(s_sperre);
    if (!frei) return MDO_LAEUFT;
    strcpy(s_code, code);
    stand(MDO_S_SUCHT, MDO_OK);
    s_koppelt_seit_us = esp_timer_get_time();
    e = DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        CHIP_ERROR f = stapel_holen();
        if (f == CHIP_NO_ERROR) {
            fabric_weg();   // eine frühere Kopplung gilt nicht mehr
            void *m = Platform::MemoryCalloc(1, sizeof(Kopplung));
            if (m) s_k = new (m) Kopplung();
            f = s_k ? s_k->beginnen(s_code) : CHIP_ERROR_NO_MEMORY;
        }
        memset(s_code, 0, sizeof s_code);
        if (f == CHIP_NO_ERROR) return;
        ESP_LOGW(TAG, "Kopplung beginnt nicht: %" CHIP_ERROR_FORMAT, f.Format());
        if (s_k) kopplung_fertig(MDO_SPEICHER);
        else {
            s_koppelt = false;
            stand(MDO_S_FEHLER, MDO_SPEICHER);
        }
    });
    if (e != CHIP_NO_ERROR) {
        memset(s_code, 0, sizeof s_code);
        s_koppelt = false;
        return MDO_SPEICHER;
    }
    return MDO_OK;
}

extern "C" void mdo_abbrechen(void)
{
    if (s_koppelt) (void)DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        if (s_k) kopplung_fertig(MDO_NETZ);
    });
}

extern "C" void mdo_stand(mdo_stand_t *s)
{
    vorbereiten();
    if (s_koppelt && esp_timer_get_time() - s_koppelt_seit_us > KOPPLUNG_MAX_US) mdo_abbrechen();
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    *s = s_stand;
    xSemaphoreGive(s_sperre);
}

extern "C" mdo_ergebnis_t mdo_ausfuehren(int an, bool *ist, uint32_t frist_ms)
{
    vorbereiten();
    if (!mdo_gekoppelt()) return MDO_NICHT_GEKOPPELT;
    return auftrag(an < 0 ? Tun::LESEN : Tun::SCHALTEN, an > 0, ist, frist_ms);
}

extern "C" void mdo_entfernen(uint32_t frist_ms)
{
    vorbereiten();
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    const bool frei = !s_koppelt && !s_meldet_ab;
    if (frei) s_meldet_ab = true;
    xSemaphoreGive(s_sperre);
    if (!frei) return;   // eine neue Kopplung räumt die alte selbst weg
    if (mdo_gekoppelt()) (void)auftrag(Tun::ABMELDEN, false, nullptr, frist_ms);
    // Ein Versuch genügt: Ist die Dose nicht erreichbar, vergisst die Rocket sie trotzdem
    if (DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
            fabric_weg();
            s_meldet_ab = false;
        }) != CHIP_NO_ERROR) s_meldet_ab = false;
}
