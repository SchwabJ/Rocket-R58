# Bitebene und Registerzugriffe kommen als Quelltext aus den Werkzeugen der Hauptplatine, die Pin-Schicht ist die des Lesers
set(W "../../../../../werkzeuge")
idf_component_register(SRCS "pa16.c" "${W}/bdm_leser/esp/components/bdm_kern/port/bdm_port.c"
                       INCLUDE_DIRS "." "${W}/bdm_leser/kern" "${W}/bdm_leser/esp/components/bdm_kern/port"
                       PRIV_INCLUDE_DIRS "${W}/bdm_schreiber/kern"
                       LDFRAGMENTS "linker.lf"
                       PRIV_REQUIRES esp_driver_gpio esp_rom esp_hw_support hal)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wall -Wextra -Wno-unused-function)
