if(IDF_TARGET STREQUAL "esp32s3")
    idf_component_register(
        SRC_DIRS core widget fonts third_party/u8g2/csrc
        INCLUDE_DIRS core widget fonts third_party/u8g2/csrc
    )
else()
    idf_component_register()
endif()
