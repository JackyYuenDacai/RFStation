set(embedded_images)
if(CONFIG_EXAMPLE_LCD_IMAGE_FROM_EMBEDDED_BINARY)
    file(GLOB_RECURSE embedded_images images/*.c)
endif()

idf_component_register(SRCS "i80_controller_example_main.c" "lvgl_demo_ui.c" "radio_app.c"
                            "sd_storage.c" "scan_log.c" "usb_console.c" ${embedded_images}
                       PRIV_REQUIRES esp_lcd spiffs esp_psram si446x cst816 fatfs esp_driver_sdmmc esp_driver_gpio esp_timer
                       INCLUDE_DIRS ".")

if(CONFIG_EXAMPLE_LCD_IMAGE_FROM_FILE_SYSTEM)
    # Create a partition to store the image resources in the filesystem
    spiffs_create_partition_image(storage ./images/filesystem FLASH_IN_PROJECT)
endif()
