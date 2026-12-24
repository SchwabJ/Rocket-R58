# Lauf am Chip über CNP (BKGD) für n_cnp. Kern, Bitebene und Pin-Schicht sind die der Werkzeuge, ohne Kopie: eine Quelle für den
# ESP32-C3 am Mac (werkzeuge/bdm_loescher) und den ESP32-S3-Zero am Webinterface.
set(W "../../../../werkzeuge")
idf_component_register(SRCS "n_cnp_lauf.c" "${W}/bdm_loescher/kern/loescher_kern.c" "${W}/bdm_loescher/kern/ansehen_kern.c"
                            "${W}/bdm_leser/esp/components/bdm_kern/port/bdm_port.c"
                       INCLUDE_DIRS "${W}/bdm_loescher/kern" "${W}/bdm_schreiber/kern" "${W}/bdm_leser/kern" "${W}/bdm_leser/esp/components/bdm_kern/port"
                       LDFRAGMENTS "linker.lf"
                       PRIV_REQUIRES n_kern esp_driver_gpio esp_rom esp_hw_support hal)
target_compile_definitions(${COMPONENT_LIB} PUBLIC BDM_TAKT_VORGABE=160)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wall -Wextra -Wshadow)
