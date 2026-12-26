idf_component_register(SRCS "main.c" "button.c" "spin.c"
                       PRIV_REQUIRES dtl_device esp_adc esp_driver_gpio esp_driver_gptimer
                       INCLUDE_DIRS ".")
