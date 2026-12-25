idf_component_register(SRCS "dtl_protocol.c" "dtl_device.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_driver_uart esp_driver_gptimer)
