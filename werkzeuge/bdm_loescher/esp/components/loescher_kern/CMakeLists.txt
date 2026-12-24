# Der Kern aus ../../../kern. Er bindet Schreiber und Leser als Quelltext ein, die Pin-Schicht ist die des Lesers.
set(LESER "../../../../bdm_leser")
set(SCHREIBER "../../../../bdm_schreiber")
idf_component_register(SRCS "../../../kern/loescher_kern.c" "../../../kern/loescher_dienst.c"
                            "${LESER}/esp/components/bdm_kern/port/bdm_port.c"
                       INCLUDE_DIRS "../../../kern" "${SCHREIBER}/kern" "${LESER}/kern" "${LESER}/esp/components/bdm_kern/port"
                       LDFRAGMENTS "linker.lf"
                       PRIV_REQUIRES esp_driver_gpio esp_rom esp_hw_support hal)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wall -Wextra -Wshadow)
