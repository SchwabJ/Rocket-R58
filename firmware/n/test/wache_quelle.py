#!/usr/bin/env python3
"""Hält fest, was den ESP aus einem Hänger holt: Der Hardware-Watchdog läuft vom Bootloader bis in den Betrieb durch und wird nur gefüttert,
wenn alle Aufgaben leben. Am 23.12.2026 fehlte das, der ESP blieb beim Einschalten stehen."""
import pathlib
import re
import sys

N = pathlib.Path(__file__).resolve().parent.parent
fehler = []


def pruefe(b, text):
    if not b:
        fehler.append(text)


def ohne_kommentar(t):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", t, flags=re.S)


werte = (N / "sdkconfig.defaults").read_text().splitlines()
for w in ("CONFIG_BOOTLOADER_WDT_DISABLE_IN_USER_CODE=y", "CONFIG_ESP_TASK_WDT_PANIC=y", "CONFIG_ESP_TASK_WDT_TIMEOUT_S=30"):
    pruefe(w in werte, f"sdkconfig.defaults: {w} fehlt")

haupt = ohne_kommentar((N / "main/main.cpp").read_text())
start = haupt[haupt.index('extern "C" void app_main(void)'):]
rumpf = start[start.index("{") + 1:].lstrip()
pruefe(rumpf.startswith("wache_start();"), "app_main: wache_start() ist nicht die erste Zeile")
pruefe(not re.search(r"\breturn\s*;", start), "app_main: return ohne Neustart, der ESP bliebe dunkel stehen")
takt = haupt[haupt.index("static void takt(void *)"):haupt.index('extern "C" void app_main(void)')]
pruefe(takt.count("wache_takt();") == 1, "takt: wache_takt() fehlt oder steht doppelt")
pruefe("wache_takt();" in takt and takt.index("np_freigeben();") < takt.index("wache_takt();"),
       "takt: wache_takt() steht vor der Kern-Sperre, ein Stillstand dort fiele nicht auf")

for d in sorted((N / "main").glob("*.c*")):
    if d.name != "wache.c":
        pruefe("wdt_hal" not in d.read_text(), f"{d.name}: füttert den Watchdog an der Überwachung vorbei")
leitung = ohne_kommentar((N / "main/leitung.c").read_text())
lesen = leitung[leitung.index("static void lesen(void *arg)"):leitung.index("static void kanal_start(")]
pruefe("wache_puls(NWA_LEITUNG)" in lesen, "leitung.c: lesen() meldet sich nicht")
anlegen = leitung[leitung.index("static void kanal_start("):leitung.index("void leitung_start(void)")]
pruefe("wache_puls(NWA_LEITUNG);" in anlegen and anlegen.index("wache_puls(NWA_LEITUNG);") < anlegen.index("xTaskCreate(lesen"),
       "leitung.c: Läuft lesen() nie an, fällt es nicht auf")
pruefe("wache_puls(NWA_MATTER)" in (N / "main/matter_n.cpp").read_text(), "matter_n.cpp: Matter meldet sich nicht")

for f in fehler:
    print("FEHLER", f)
print(f"wache_quelle: {len(fehler)} Fehler")
sys.exit(bool(fehler))
