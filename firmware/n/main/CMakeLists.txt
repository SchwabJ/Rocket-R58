# N (Plattform): Leitung (Mithören oder Brücke), DWIN, Web, SSE, Matter. Der Kern liegt in components/n_kern.
set(N_WEB "${CMAKE_CURRENT_LIST_DIR}/../web")
set(N_PROTOKOLL "${CMAKE_CURRENT_LIST_DIR}/../../../protokoll/erzeugt")
set(N_WEB_C "${CMAKE_CURRENT_BINARY_DIR}/web_daten.c")

# Eingebettet ohne Einrückung und gepackt (Länge als 4 Byte, dann zlib): 14 statt 76 KB, der Programmspeicher ist fast voll.
# main.cpp entpackt es beim Start in den PSRAM. Lesbar bleibt protokoll/erzeugt
set(N_PROTOKOLL_KURZ "${CMAKE_CURRENT_BINARY_DIR}/protokoll.z")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${N_PROTOKOLL}/protokoll.json")
    idf_build_get_property(N_PYTHON PYTHON)
    execute_process(COMMAND ${N_PYTHON} -c "import json,sys,zlib; a,b=sys.argv[1:]; d=json.dumps(json.load(open(a,encoding='utf-8')),ensure_ascii=False,separators=(',',':')).encode(); open(b,'wb').write(len(d).to_bytes(4,'little')+zlib.compress(d,9))"
        "${N_PROTOKOLL}/protokoll.json" "${N_PROTOKOLL_KURZ}" COMMAND_ERROR_IS_FATAL ANY)
endif()

idf_component_register(
    SRCS "main.cpp" "matter_n.cpp" "leitung.c" "dwin.c" "web.c" "geraet.c" "geraete_hw.c" "daten_flash.c" "regel.c" "abbild_original.c" "anzeige_roh.c" "sprache.c" "cnp.c" "cnp_funk.cpp" "wache.c" "absturz.c" "muehle.c" "muehle_http.c" "muehle_anlernen.c" "muehle_ecdh.c" "anlern_funk.cpp" "matter_dose.cpp" "waage_ws.c" "waage_tcp.c" "waage_now.c" "waage_zwei.c" "waage_name.c" "mqtt_n.c" "zugang.c" "${N_WEB_C}"
    INCLUDE_DIRS "."
    EMBED_FILES "${N_PROTOKOLL_KURZ}")

# Absturz merken (absturz.c)
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")

# Suche nach Matter-Steckdosen per mDNS (matter_n.cpp)
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=mdns_query_async_new" "-Wl,--wrap=mdns_query_async_get_results")

# Probe-Abbild, das beim Start stehen bleibt: idf.py -D N_PROBE_HAENGER=1 … (nie ausliefern, flashen_platine.sh lehnt es ab)
if(N_PROBE_HAENGER)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE N_PROBE_HAENGER=1)
endif()

# Oberfläche packen (firmware/n/web bleibt unverändert)
# (nach idf_component_register: die Abhängigkeitsauflösung von IDF liest diese Datei im Skriptmodus)
file(GLOB_RECURSE N_WEB_DATEIEN CONFIGURE_DEPENDS "${N_WEB}/*")
idf_build_get_property(python PYTHON)
add_custom_command(
    OUTPUT "${N_WEB_C}"
    COMMAND "${python}" "${CMAKE_CURRENT_LIST_DIR}/web_packen.py" "${N_WEB}" "${N_WEB_C}"
    DEPENDS ${N_WEB_DATEIEN} "${CMAKE_CURRENT_LIST_DIR}/web_packen.py"
    VERBATIM)
set_property(DIRECTORY "${COMPONENT_DIR}" APPEND PROPERTY ADDITIONAL_CLEAN_FILES "${N_WEB_C}")

# Abbild des Regelrechners (Ersatzplatine): Liegt firmware/regel/build/regel.bin beim Konfigurieren vor, wird es eingebettet
# (Update des STM32 über regel.c, n_stm_flash.c). Danach nach dem Bauen von firmware/regel neu konfigurieren (idf.py reconfigure).
if(NOT N_STM32_BIN)   # mit -D N_STM32_BIN=<Datei> überschreibbar
    set(N_STM32_BIN "${CMAKE_CURRENT_LIST_DIR}/../../regel/build/regel.bin")
endif()
if(EXISTS "${N_STM32_BIN}")
    target_add_binary_data(${COMPONENT_LIB} "${N_STM32_BIN}" BINARY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE N_STM32_ABBILD=1)
    message(STATUS "STM32-Abbild eingebettet: ${N_STM32_BIN}")
else()
    message(STATUS "STM32-Abbild fehlt (${N_STM32_BIN}): Update des Regelrechners nicht möglich")
endif()

# Software der Originalplatine für das erste Aufspielen über CNP (cnp.c): alle drei Dateien des Freigabe-Baus, beim Konfigurieren geprüft und
# gepackt. Ohne sie kann das Webinterface den Chip nur ansehen.
set(N_CNP_BIN "${CMAKE_CURRENT_BINARY_DIR}/cnp_abbild.bin")
execute_process(COMMAND "${python}" "${CMAKE_CURRENT_LIST_DIR}/../../../werkzeuge/bdm_loescher/abbild_esp.py" "${N_CNP_BIN}" ERROR_VARIABLE N_CNP_GRUND)
if(EXISTS "${N_CNP_BIN}")
    target_add_binary_data(${COMPONENT_LIB} "${N_CNP_BIN}" BINARY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE N_CNP_ABBILD=1)
    message(STATUS "Software für CNP eingebettet")
else()
    message(STATUS "Keine Software für CNP: ${N_CNP_GRUND}")
endif()

# Software der Originalplatine: Liegt ihr Freigabe-Abbild beim Konfigurieren vor, wird es eingebettet (abbild_original.c)
if(NOT N_ORIGINAL_APP)   # mit -D N_ORIGINAL_APP=<Datei> überschreibbar, der Name muss rocket_app.bin bleiben
    set(N_ORIGINAL_APP "${CMAKE_CURRENT_LIST_DIR}/../../original/bau/freigabe/rocket_app.bin")
endif()
if(EXISTS "${N_ORIGINAL_APP}")
    # Im Abbild für CNP steht sie nach 64 Byte Kopf schon ganz drin: nicht zweimal einbetten, das spart 30 KB
    file(SIZE "${N_ORIGINAL_APP}" N_ORIGINAL_N)
    file(READ "${N_ORIGINAL_APP}" N_ORIGINAL_HEX HEX)
    set(N_CNP_HEX "")
    if(EXISTS "${N_CNP_BIN}")
        file(READ "${N_CNP_BIN}" N_CNP_HEX OFFSET 64 LIMIT ${N_ORIGINAL_N} HEX)
    endif()
    if(N_CNP_HEX STREQUAL N_ORIGINAL_HEX)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE N_ORIGINAL_ABBILD=1 N_ORIGINAL_IM_CNP=${N_ORIGINAL_N})
    else()
        target_add_binary_data(${COMPONENT_LIB} "${N_ORIGINAL_APP}" BINARY)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE N_ORIGINAL_ABBILD=1)
    endif()
    message(STATUS "Abbild der Originalplatine eingebettet: ${N_ORIGINAL_APP}")
else()
    message(STATUS "Abbild der Originalplatine fehlt (${N_ORIGINAL_APP}): mitgeliefert = null")
endif()

# Software des kleinen Displays (Shot-Timer) für das Update über die Hauptplatine: „make abbild“ in firmware/shot_timer
if(NOT N_MINI_BIN)   # mit -D N_MINI_BIN=<Datei> überschreibbar, der Name muss shot_timer_update.bin bleiben
    set(N_MINI_BIN "${CMAKE_CURRENT_LIST_DIR}/../../shot_timer/bau/shot_timer_update.bin")
endif()
if(EXISTS "${N_MINI_BIN}")
    target_add_binary_data(${COMPONENT_LIB} "${N_MINI_BIN}" BINARY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE N_MINI_ABBILD=1)
    message(STATUS "Software des kleinen Displays eingebettet: ${N_MINI_BIN}")
else()
    message(STATUS "Software des kleinen Displays fehlt (${N_MINI_BIN}): kein Update möglich")
endif()

# Feste Seiten des großen Displays in fünf Sprachen (firmware/dwin/seitenbild.py, sprache.c). Sie gehören zum Satz auf dem Display: Nach jedem
# „dwin_bau.py --quelle protokoll/dwin_rocket_eigen.yaml“ auch den ESP neu bauen
set(N_SEITENBILDER "${N_PROTOKOLL}/seitenbilder.bin")
if(EXISTS "${N_SEITENBILDER}")
    target_add_binary_data(${COMPONENT_LIB} "${N_SEITENBILDER}" BINARY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE N_SEITENBILDER=1)
    message(STATUS "Seitenbilder des großen Displays eingebettet: ${N_SEITENBILDER}")
else()
    message(STATUS "Seitenbilder fehlen (${N_SEITENBILDER}): feste Seiten bleiben deutsch")
endif()

target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")
# Eigener Code ohne Warnungen (der erzeugte Web-Datensatz ist reine Daten)
set_source_files_properties("main.cpp" "matter_n.cpp" "leitung.c" "dwin.c" "web.c" "geraet.c" "geraete_hw.c" "daten_flash.c" "regel.c" "abbild_original.c" "anzeige_roh.c" "sprache.c" "cnp.c" "cnp_funk.cpp" "muehle.c" "muehle_http.c" "muehle_anlernen.c" "muehle_ecdh.c" "anlern_funk.cpp" "matter_dose.cpp" "waage_ws.c" "waage_tcp.c" "waage_now.c" "waage_zwei.c" "waage_name.c" "mqtt_n.c" "zugang.c"
    PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Werror;-Wframe-larger-than=1700;-Wno-unused-parameter;-Wno-missing-field-initializers")

# Vertrag und sdkconfig müssen dieselben Matter-IDs haben (protokoll.yaml, matter.geraet)
file(READ "${N_PROTOKOLL}/protokoll.json" N_VERTRAG)
string(JSON N_VID GET "${N_VERTRAG}" matter geraet vendor_id)
string(JSON N_PID GET "${N_VERTRAG}" matter geraet product_id)
math(EXPR N_CFG_VID "${CONFIG_DEVICE_VENDOR_ID}")
math(EXPR N_CFG_PID "${CONFIG_DEVICE_PRODUCT_ID}")
if(NOT N_VID EQUAL N_CFG_VID OR NOT N_PID EQUAL N_CFG_PID)
    message(FATAL_ERROR "Matter-IDs: Vertrag ${N_VID}/${N_PID}, sdkconfig ${N_CFG_VID}/${N_CFG_PID}")
endif()
