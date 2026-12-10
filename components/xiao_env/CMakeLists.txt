if(IDF_TARGET STREQUAL "esp32s3")
    idf_component_register(
        SRCS "env_decode.c" "sht40.c" "ens160.c" "xiao_env.c"
        INCLUDE_DIRS "include"
        PRIV_INCLUDE_DIRS "../../include"
        REQUIRES esp_driver_i2c
        PRIV_REQUIRES freertos log esp_timer
    )
else()
    idf_component_register()
endif()
