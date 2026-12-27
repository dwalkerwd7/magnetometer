idf_component_register(SRCS "main.c" "button.c" "lcd.c" "millitesla.c" "spin.c"
                       PRIV_REQUIRES dtl_device esp_adc esp_driver_gpio esp_driver_gptimer esp_driver_i2c nvs_flash
                       INCLUDE_DIRS ".")
