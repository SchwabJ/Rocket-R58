# Der plattformneutrale Kern aus ../../../kern, dazu die Pin-Schicht in port/
idf_component_register(SRCS "../../../kern/bdm_kern.c" "../../../kern/bdm_dienst.c" "port/bdm_port.c"
                       INCLUDE_DIRS "../../../kern" "port"
                       LDFRAGMENTS "linker.lf"
                       PRIV_REQUIRES esp_driver_gpio esp_rom esp_hw_support hal)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wall -Wextra -Wshadow)
