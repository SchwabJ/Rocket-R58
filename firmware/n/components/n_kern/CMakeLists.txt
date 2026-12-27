# Kern von N: plattformunabhängig, auf dem Mac mit test/pruefen.sh geprüft (gleiche Quellen).
set(N_PROTOKOLL "${CMAKE_CURRENT_LIST_DIR}/../../../../protokoll/erzeugt")
# Protokoll Netzrechner <-> Regelrechner: eine Quelle für beide Rechner, ohne Kopie (firmware/gemeinsam)
set(N_GEMEINSAM "${CMAKE_CURRENT_LIST_DIR}/../../../gemeinsam")
# Protokoll des kleinen Displays: dieselben Dateien wie in dessen Chip
set(N_SHOT_TIMER "${CMAKE_CURRENT_LIST_DIR}/../../../shot_timer/gemeinsam")
idf_component_register(
    SRCS "src/n_absichten.c" "src/n_api.c" "src/n_auto.c" "src/n_dgus.c" "src/n_diag.c" "src/n_durch.c" "src/n_dwin.c" "src/n_eingriff.c" "src/n_emul.c" "src/n_geraete.c" "src/n_json.c" "src/n_kern.c"
         "src/n_logik.c" "src/n_matter.c" "src/n_platine.c" "src/n_regel.c" "src/n_stm_flash.c" "src/n_regel_api.c" "src/n_regel_kern.c" "src/n_rezepte.c" "src/n_roh.c" "src/n_speicher.c" "src/n_tasten.c" "src/n_verlauf.c" "src/n_vertrag.c" "src/n_zeit.c" "src/n_uhr.c"
         "src/n_takt.c"
         "src/n_display_roh.c"
         "src/n_sprache.c" "src/n_seitenbild.c"
         "src/n_mqtt.c" "src/n_mqtt_kern.c"
         "src/n_zugang.c"
         "src/n_hotspot.c" "src/n_funk.c"
         "src/n_wache.c"
         "src/n_fehler_hilfe.c"
         "src/n_api_platine.c"
         "src/n_lernen.c" "src/n_lernen_ablauf.c"
         "src/n_wasser.c"
         "src/n_waage.c" "src/n_waage_kern.c" "src/n_waage_ws.c" "src/n_waage_now.c" "src/n_waage_zwei.c" "src/n_brauen.c"
         "src/n_muehle.c" "src/n_muehle_kern.c" "src/n_muehle_dose.c" "src/n_muehle_krypt.c" "src/n_muehle_http.c" "src/n_muehle_anlernen.c"
         "src/n_lader.c"
         "src/n_api_flash.c"
         "src/n_cn4.c"
         "src/n_cnp.c"
         "src/n_anzeige.c" "src/n_anzeige_info.c" "src/n_anzeige_kern.c" "src/n_anzeige_wartung.c" "src/n_spuelen.c" "src/n_shots.c"
         "src/n_mini.c" "${N_SHOT_TIMER}/st_protokoll.c" "${N_SHOT_TIMER}/st_crc.c" "${N_SHOT_TIMER}/st_symbole.c" "${N_SHOT_TIMER}/st_sender.c"
         "${N_PROTOKOLL}/protokoll.c" "${N_GEMEINSAM}/rr_protokoll.c"
    INCLUDE_DIRS "include" "${N_PROTOKOLL}" "${N_GEMEINSAM}"
    PRIV_INCLUDE_DIRS "src" "${N_SHOT_TIMER}"
    PRIV_REQUIRES espressif__cjson)
# Version im Journal („ESP gestartet“) und in der Sicherung: aus firmware/n/CMakeLists.txt, damit sie nicht veraltet
idf_build_get_property(n_version PROJECT_VER)
set_source_files_properties("src/n_kern.c" "src/n_api.c" "src/n_anzeige_kern.c" PROPERTIES COMPILE_DEFINITIONS "FW_N=\"n-${n_version}\"")
# Große Felder gehören auf den Heap: Die Leitungsaufgabe hat 7 KB Stapel, und über die Tasten am Display ruft auch sie n_kern_api auf.
# Am Host fällt so etwas nicht auf
target_compile_options(${COMPONENT_LIB} PRIVATE -Wframe-larger-than=1700
    -Wall -Wextra -Werror -Wshadow -Wformat=2 -Wno-format-nonliteral -Wstrict-prototypes)
