#!/bin/zsh
# esp_bauen.sh: ESP für die Maschine bauen (Zero an CN4, darf senden), etwa 2 min. Ergebnis: firmware/n/build_cn4_senden/rocket_n.bin
# Eingebettet werden firmware/original/bau/freigabe und firmware/shot_timer/bau, so wie sie gerade daliegen
. ~/esp/esp-idf/export.sh > /dev/null 2>&1; . ~/esp/esp-matter/export.sh > /dev/null 2>&1
cd "${0:A:h}/../../firmware/n" || exit 1
# Eine früher erzeugte sdkconfig geht vor den Vorgaben. Reicht ihre Endpunktzahl für Matter nicht, neu erzeugen
[[ -f sdkconfig.cn4_senden ]] && ! grep -q '^CONFIG_ESP_MATTER_MAX_DYNAMIC_ENDPOINT_COUNT=12$' sdkconfig.cn4_senden && rm sdkconfig.cn4_senden
exec idf.py -B build_cn4_senden -D SDKCONFIG=sdkconfig.cn4_senden -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.oktal;sdkconfig.defaults.traeger;sdkconfig.defaults.traeger_cn4;sdkconfig.defaults.senden" -D N_PROBE_HAENGER=0 reconfigure build
