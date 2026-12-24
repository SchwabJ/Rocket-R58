idf_component_register(SRCS "main.c" INCLUDE_DIRS "../../../../firmware/n/main/boards"
                       PRIV_REQUIRES esp_driver_uart esp_driver_gpio esp_rom)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wshadow)
