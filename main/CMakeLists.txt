idf_component_register(
    SRCS
        "app_main.cpp"
        "matter_device.cpp"
        "scd30_driver.cpp"
        "sensor_task.cpp"
        "app_button.cpp"
    INCLUDE_DIRS
        "."
    REQUIRES
        esp_matter
        esp_driver_i2c
        esp_driver_gpio
        nvs_flash
        esp_timer
)

target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")
