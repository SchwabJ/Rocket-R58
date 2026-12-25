// Ein Matter-Gerät (die Lampe aus dem SDK) und die Steuerung aus matter_dose.cpp in einem Programm. Je nach Befehl spielt es
// die Rocket, die Steckdose oder Apple Home. Befehle zeilenweise über stdin, Antworten beginnen mit „## “
#include "matter_dose.h"

#include <AppMain.h>
#include <app-common/zap-generated/attributes/Accessors.h>
#include <app/server/Server.h>

#include <chrono>
#include <functional>
#include <future>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

using namespace chip;
using namespace chip::app::Clusters;

static void sagen(const std::string &t)
{
    const std::string z = "\n## " + t + "\n";
    fflush(stdout);
    (void)!write(1, z.data(), z.size());
}

// Im Matter-Faden ausführen und darauf warten (auf dem Mac gibt es keine Sperre, nur den Faden)
template <class F> static void im_faden(F f)
{
    static std::function<void()> auftrag;
    static std::promise<void> fertig;
    fertig = std::promise<void>();
    auftrag = f;
    (void)DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        auftrag();
        fertig.set_value();
    });
    fertig.get_future().wait();
}

static void bedienen()
{
    std::string z;
    while (std::getline(std::cin, z)) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto ms = [&] {
            return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
        };
        if (z.rfind("koppeln ", 0) == 0) {
            mdo_ergebnis_t e = mdo_koppeln(z.c_str() + 8);
            mdo_stand_t s = {};
            std::string weg;
            int alt = -1;
            while (e == MDO_OK) {
                mdo_stand(&s);
                if (s.schritt != alt) weg += std::to_string(alt = s.schritt);
                if (s.schritt == MDO_S_FERTIG || s.schritt == MDO_S_FEHLER) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            if (e == MDO_OK) e = s.ergebnis;
            sagen("koppeln " + std::to_string(e) + " " + ms() + " " + weg + " " + (s.name[0] ? s.name : "-") + "|" + s.kennung);
        } else if (z.rfind("anstossen ", 0) == 0) {
            sagen("anstossen " + std::to_string(mdo_koppeln(z.c_str() + 10)));
        } else if (z == "abbrechen") {
            mdo_abbrechen();
            sagen("abbrechen");
        } else if (z == "stand") {
            mdo_stand_t s;
            mdo_stand(&s);
            sagen("stand " + std::to_string(s.schritt) + " " + std::to_string(s.ergebnis) + " " + std::to_string(mdo_gekoppelt()));
        } else if (z == "lesen" || z == "ein" || z == "aus") {
            bool ist = false;
            const mdo_ergebnis_t e = mdo_ausfuehren(z == "lesen" ? -1 : z == "ein", &ist, 12000);
            sagen(z + " " + std::to_string(e) + " " + std::to_string(ist) + " " + ms());
        } else if (z == "entfernen") {
            mdo_entfernen(8000);
            sagen("entfernen " + ms());
        } else if (z == "entfernen_neben") {   // wie am Gerät: Die Mühlen-Aufgabe meldet ab, während die App schon weitermacht
            std::thread([] { mdo_entfernen(12000); }).detach();
            sagen(z);
        } else if (z == "lampe") {   // was das eigene Gerät gerade zeigt und wer es steuert
            bool an = false;
            int n = 0;
            im_faden([&] {
                OnOff::Attributes::OnOff::Get(1, &an);
                n = Server::GetInstance().GetFabricTable().FabricCount();
            });
            sagen("lampe " + std::to_string(an) + " " + std::to_string(n));
        } else if (z == "fenster") {   // Kopplungsmodus noch einmal öffnen, wie in Apple Home
            CHIP_ERROR e = CHIP_NO_ERROR;
            im_faden([&] { e = Server::GetInstance().GetCommissioningWindowManager().OpenBasicCommissioningWindow(); });
            sagen("fenster " + std::to_string(e == CHIP_NO_ERROR));
        } else if (z == "ende") {
            break;
        }
    }
    _exit(0);
}

void ApplicationInit() { std::thread(bedienen).detach(); }
void ApplicationShutdown() {}

int main(int argc, char *argv[])
{
    if (ChipLinuxAppInit(argc, argv) != 0) return 1;
    ChipLinuxAppMainLoop();
    return 0;
}
