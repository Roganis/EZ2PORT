idf_component_register(SRCS main.cpp skins.cpp show.cpp gfx.cpp ui.cpp qr.cpp lcd.cpp touch.cpp link.c profiles.c gameopts.c led.c pn532.c
    INCLUDE_DIRS "." EMBED_FILES assets.bin
    REQUIRES esp_timer esp_app_format esp_driver_spi esp_driver_gpio esp_driver_rmt esp_driver_i2c esp_lcd nvs_flash mbedtls json esp_driver_usb_serial_jtag hal soc)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
