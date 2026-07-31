idf_component_register(
    SRCS
        "test_sim_core.c"
        "../../../main/sim_generator.c"
        "../../../main/sim_feature.c"
        "../../../main/sim_health.c"
        "../../../main/sim_protocol.c"
        "../../../main/sim_scenario.c"
    INCLUDE_DIRS "../../../main"
    REQUIRES unity mbedtls
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
