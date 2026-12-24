idf_component_register(SRCS "main.c" "led.c"
                       PRIV_REQUIRES bdm_kern esp_driver_usb_serial_jtag esp_driver_gpio esp_driver_rmt esp_hw_support)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wshadow)
