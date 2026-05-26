set(src_dirs    bsp_spi bsp_iic lcd cst816)
set(include_dirs bsp_spi bsp_iic lcd cst816)
set(requires driver)
idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})