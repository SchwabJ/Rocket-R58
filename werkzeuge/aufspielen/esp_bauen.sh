#!/bin/zsh
# esp_bauen.sh: ESP für die Maschine bauen (Zero an CN4, darf senden), etwa 2 min. Ergebnis: firmware/n/build_cn4_senden/rocket_n.bin
# Eingebettet werden firmware/original/bau/freigabe, so wie es daliegt, und das kleine Display, frisch gebaut
. ~/esp/esp-idf/export.sh > /dev/null 2>&1; . ~/esp/esp-matter/export.sh > /dev/null 2>&1
cd "${0:A:h}/../../firmware/n" || exit 1
# Der ESP bringt die Software der Hauptplatine mit. Liegt dort noch eine ältere als im Quellstand, würde er sie „aktualisieren“ wollen
soll=$(sed -n 's/^#define OR_FW_VERSION 0x\([0-9A-F]*\).*/\1/p' ../original/kern/or_kern.h)
ist=$(sed -n 's/.*"version_zahl": \([0-9]*\).*/\1/p' ../original/bau/freigabe/rocket.json)
[[ -n $soll && -n $ist && $((16#$soll)) -eq $ist ]] || { echo "bau/freigabe ist nicht der Quellstand (Quelle $((16#${soll:-0})), da ${ist:-nichts}). Erst: make -C firmware/original freigabe"; exit 1 }
# Dasselbe für das kleine Display. Es ist in Sekunden gebaut, also immer frisch: Ein liegen gebliebener alter Bau steckte in ESP 0.4.20 bis 0.4.22
make -s -C ../shot_timer abbild > /dev/null || { echo "Kleines Display lässt sich nicht bauen: make -C firmware/shot_timer abbild"; exit 1 }
soll=$(sed -n 's/^VERSION *[:?]*= *\([0-9]*\).*/\1/p' ../shot_timer/Makefile)
ist=$(sed -n 's/.*"version": \([0-9]*\).*/\1/p' ../shot_timer/bau/shot_timer.json)
[[ -n $soll && $soll == $ist ]] || { echo "Kleines Display: gebaut ist ${ist:-nichts}, im Quellstand steht ${soll:-nichts}"; exit 1 }
# Eine früher erzeugte sdkconfig geht vor den Vorgaben. Fehlt ihr etwas, das Matter oder der Platz braucht, neu erzeugen
for zeile in CONFIG_ESP_MATTER_MAX_DYNAMIC_ENDPOINT_COUNT=13 CONFIG_ENABLE_CHIP_CONTROLLER_BUILD=y CONFIG_CHIP_TASK_STACK_SIZE=15360 CONFIG_CHIP_LOG_DEFAULT_LEVEL_ERROR=y \
             CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_CMN=y "# CONFIG_MBEDTLS_ERROR_STRINGS is not set" "# CONFIG_ESP_WIFI_ENTERPRISE_SUPPORT is not set"; do
  [[ -f sdkconfig.cn4_senden ]] && ! grep -qx "$zeile" sdkconfig.cn4_senden && rm sdkconfig.cn4_senden
done
exec idf.py -B build_cn4_senden -D SDKCONFIG=sdkconfig.cn4_senden -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.oktal;sdkconfig.defaults.traeger;sdkconfig.defaults.traeger_cn4;sdkconfig.defaults.senden" -D N_PROBE_HAENGER=0 reconfigure build
