# Firmware von N (ESP32-S3) für die Rocket R58: Brückenplatine (Maschine + DWIN) oder Mithörer (Stufe 1a).
# Bauen:  . ~/esp/esp-idf/export.sh && . ~/esp/esp-matter/export.sh
#         idf.py set-target esp32s3 && idf.py build
cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED ENV{ESP_MATTER_PATH})
    message(FATAL_ERROR "ESP_MATTER_PATH fehlt. Zuerst: . ~/esp/esp-idf/export.sh && . ~/esp/esp-matter/export.sh")
endif()

set(PROJECT_VER "0.4.10")
set(PROJECT_VER_NUMBER 4)

set(ESP_MATTER_PATH $ENV{ESP_MATTER_PATH})
set(MATTER_SDK_PATH ${ESP_MATTER_PATH}/connectedhomeip/connectedhomeip)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/components"
    "${MATTER_SDK_PATH}/config/esp32/components"
    "${ESP_MATTER_PATH}/components")

project(rocket_n)

idf_build_set_property(CXX_COMPILE_OPTIONS "-std=gnu++17;-Os;-DCHIP_HAVE_CONFIG_H;-Wno-overloaded-virtual" APPEND)
idf_build_set_property(C_COMPILE_OPTIONS "-Os" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-format-nonliteral;-Wno-format-security" APPEND)

# Matter-SDK (Komponente chip, gn-Unterbuild): GCC meldet im Kamera-Cluster
# (camera-av-settings-user-level-management-server, fest in der CHIP-Gruppe „clusters“, von N nicht benutzt)
# drei -Wmaybe-uninitialized an chip::Optional. Nur dort abgeschaltet: create_args_gn.py übernimmt die Flags
# der Komponente chip aus compile_commands.json. Der eigene Code (main, n_kern) bleibt mit -Wall -Werror geprüft.
idf_component_get_property(chip_lib chip COMPONENT_LIB)
# Dazu eine -Wformat in CHIPDeviceController.cpp (uint32_t mit %u), seit der Controller für die Matter-Steckdose mitgebaut wird.
target_compile_options(${chip_lib} PRIVATE "-Wno-maybe-uninitialized" "-Wno-error=format")
