set(app_sources "main.c")
set(app_deps xiao_board esp_timer)
if(IDF_TARGET STREQUAL "esp32s3")
    list(APPEND app_sources "app_ui.c")
    list(APPEND app_deps xiao_env lumen)
endif()

idf_component_register(
    SRCS ${app_sources}
    INCLUDE_DIRS "." "../include"
    PRIV_REQUIRES ${app_deps}
)
