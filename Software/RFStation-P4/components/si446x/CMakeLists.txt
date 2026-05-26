idf_component_register(
    SRCS "si446x.c"
    INCLUDE_DIRS "include"
    REQUIRES driver
    PRIV_REQUIRES esp_rom
)
