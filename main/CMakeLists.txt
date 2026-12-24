idf_component_register(
    SRCS main.c
    INCLUDE_DIRS .
    PRIV_REQUIRES nvs_flash esp_timer)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error=cpp -Wno-deprecated-declarations)

target_add_binary_data(${COMPONENT_LIB} "assets/bg_circuit.bin" BINARY)
target_add_binary_data(${COMPONENT_LIB} "assets/bg_map.bin" BINARY)
target_add_binary_data(${COMPONENT_LIB} "assets/map_card.bin" BINARY)
target_add_binary_data(${COMPONENT_LIB} "assets/hex68.bin" BINARY)
target_add_binary_data(${COMPONENT_LIB} "assets/hex84.bin" BINARY)
target_add_binary_data(${COMPONENT_LIB} "assets/hex92.bin" BINARY)
target_add_binary_data(${COMPONENT_LIB} "assets/turn_right.bin" BINARY)
