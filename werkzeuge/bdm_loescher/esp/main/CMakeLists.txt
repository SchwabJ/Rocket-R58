set(LESER_MAIN "../../../bdm_leser/esp/main")
idf_component_register(SRCS "main.c" "${LESER_MAIN}/led.c"
                       INCLUDE_DIRS "${LESER_MAIN}"
                       PRIV_REQUIRES loescher_kern esp_driver_usb_serial_jtag esp_driver_gpio esp_driver_rmt esp_hw_support)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wshadow)
