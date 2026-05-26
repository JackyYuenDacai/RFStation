#ifndef _BSP_IIC_H_
#define _BSP_IIC_H_

#include "driver/gpio.h"
#include "esp_log.h"

#define BSP_IIC_SCL_PIN GPIO_NUM_4
#define BSP_IIC_SDA_PIN GPIO_NUM_5

/* 定义端口电平状态 */
#define BSP_IIC_SCL_Set() gpio_set_level(BSP_IIC_SCL_PIN, 1)
#define BSP_IIC_SCL_Clr() gpio_set_level(BSP_IIC_SCL_PIN, 0)

#define BSP_IIC_SDA_Set() gpio_set_level(BSP_IIC_SDA_PIN, 1)
#define BSP_IIC_SDA_Clr() gpio_set_level(BSP_IIC_SDA_PIN, 0)

#define BSP_IIC_ReadSDA gpio_get_level(BSP_IIC_SDA_PIN)

/* 函数声明 */
void BSP_IIC_SDAIn(void);
void BSP_IIC_SDAOut(void);
void BSP_IIC_GPIOInit(void);
void BSP_IIC_delay(void);
void BSP_IIC_Start(void);
void BSP_IIC_Stop(void);
void BSP_IIC_Ack(void);
void BSP_IIC_Nack(void);
uint8_t BSP_IIC_WaitAck(void);
void BSP_IIC_SendByte(uint8_t dat);
uint8_t BSP_IIC_ReceiveByte(uint8_t ack);

#endif
