idf_component_register(SRCS "main.c" PRIV_REQUIRES pa16 esp_driver_usb_serial_jtag esp_driver_gpio
                       EMBED_FILES "../../bau/shot_timer.bin")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
