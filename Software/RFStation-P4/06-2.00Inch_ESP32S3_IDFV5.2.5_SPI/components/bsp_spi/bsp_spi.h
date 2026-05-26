#ifndef _BSP_SPI_H_
#define _BSP_SPI_H_

#include "driver/gpio.h"
#include "esp_log.h"
#include "driver/spi_master.h"

/* 端口定义 */
#define BSP_SPI_SCK_PIN GPIO_NUM_48
#define BSP_SPI_MOSI_PIN GPIO_NUM_47
#define BSP_SPI_CS_PIN GPIO_NUM_14

/* 函数声明 */
void BSP_SPIInit(void);
void BSP_SPI_SendByte(uint8_t dat);
void BSP_SPI_SendData(uint8_t *dat,uint16_t len);


#endif
