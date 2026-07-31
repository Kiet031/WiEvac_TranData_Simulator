idf_component_register(
    SRCS
        "app_main.c"
        "sim_config.c"
        "sim_control.c"
        "sim_generator.c"
        "sim_generator_control.c"
        "sim_feature.c"
        "sim_health.c"
        "sim_protocol.c"
        "sim_scenario.c"
        "sim_transport.c"
        "sim_uart.c"
    INCLUDE_DIRS "."
    REQUIRES
        esp_event
        esp_netif
        esp_timer
        esp_wifi
        lwip
        nvs_flash
        mbedtls
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
