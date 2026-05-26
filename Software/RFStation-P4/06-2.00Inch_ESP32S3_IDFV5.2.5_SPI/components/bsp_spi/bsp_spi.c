#include "bsp_spi.h"
#include "lcd_init.h"

spi_device_handle_t bsp_spi1;

/**
 * @brief   SPI端口初始化
 * @param   无
 * @return  无
 */
void BSP_SPIInit(void)
{
    esp_err_t ret = 0;
    spi_bus_config_t spi_bus_conf = {0};
    spi_device_interface_config_t devcfg = {0};
    /* SPI总线配置 */
    spi_bus_conf.miso_io_num = -1;
    spi_bus_conf.mosi_io_num = BSP_SPI_MOSI_PIN;      /* SPI_MOSI引脚 */
    spi_bus_conf.sclk_io_num = BSP_SPI_SCK_PIN;       /* SPI_SCLK引脚 */
    spi_bus_conf.quadwp_io_num = -1;                  /* SPI写保护信号引脚，该引脚未使能 */
    spi_bus_conf.quadhd_io_num = -1;                  /* SPI保持信号引脚，该引脚未使能 */
    spi_bus_conf.max_transfer_sz = LCD_H * LCD_V * 2; /* 配置最大传输大小，以字节为单位 */
    /* 初始化SPI总线 */
    ret = spi_bus_initialize(SPI2_HOST, &spi_bus_conf, SPI_DMA_CH_AUTO); /* SPI总线初始化 */
    ESP_ERROR_CHECK(ret);
    /* SPI时序配置 */
    devcfg.clock_speed_hz = 5 * 1000 * 1000; /* SPI时钟速率50Mhz */
    devcfg.mode = 3;                          /* SPI通信选择模式3 */
    devcfg.spics_io_num = BSP_SPI_CS_PIN;     /* 片选信号 */
    devcfg.queue_size = 7;                    /* 事务队列尺寸 */
    /* 挂载SPI总线 */
    ret = spi_bus_add_device(SPI2_HOST, &devcfg, &bsp_spi1);
    ESP_ERROR_CHECK(ret);
}

void BSP_SPI_SendByte(uint8_t dat)
{
    esp_err_t ret;
    spi_transaction_t t = {0};
    t.length = 8;                                    /* 要传输的位数 一个字节 8位 */
    t.tx_buffer = &dat;                              /* 将命令填充进去 */
    ret = spi_device_polling_transmit(bsp_spi1, &t); /* 开始传输 */
    ESP_ERROR_CHECK(ret);
}

void BSP_SPI_SendData(uint8_t *dat, uint16_t len)
{
    esp_err_t ret;
    spi_transaction_t t = {0};
    if (len == 0)
    {
        return; /* 长度为0 没有数据要传输 */
    }
    t.length = len * 8;                              /* 要传输的位数 一个字节 8位 */
    t.tx_buffer = dat;                               /* 将命令填充进去 */
    ret = spi_device_polling_transmit(bsp_spi1, &t); /* 开始传输 */
    ESP_ERROR_CHECK(ret);
}
