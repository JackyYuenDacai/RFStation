#include "lcd_init.h"

/* 定义LCD最大传输字节数 */
#define LCD_MAX_BUF_SIZE (LCD_H * LCD_V * 2)

/* 定义一次连续写入的字节数 */
#define LCD_BUF_SIZE 30720

/* 定义帧缓存 牺牲空间换时间 */
uint8_t LCD_Buf[LCD_MAX_BUF_SIZE];

/**
 * @brief   LCD端口初始化
 * @param   无
 * @return  无
 */
void LCD_GPIOInit(void)
{
    gpio_config_t gpio_init_struct = {0};
    gpio_init_struct.intr_type = GPIO_INTR_DISABLE;        /* 失能引脚中断 */
    gpio_init_struct.mode = GPIO_MODE_INPUT_OUTPUT;        /* 输入输出模式 */
    gpio_init_struct.pull_up_en = GPIO_PULLUP_ENABLE;      /* 使能上拉 */
    gpio_init_struct.pull_down_en = GPIO_PULLDOWN_DISABLE; /* 失能下拉 */
    gpio_init_struct.pin_bit_mask = 1ull << LCD_RES_PIN;   /* 设置的引脚的位掩码 */
    gpio_config(&gpio_init_struct);                        /* 配置GPIO */

    gpio_init_struct.intr_type = GPIO_INTR_DISABLE;        /* 失能引脚中断 */
    gpio_init_struct.mode = GPIO_MODE_INPUT_OUTPUT;        /* 输入输出模式 */
    gpio_init_struct.pull_up_en = GPIO_PULLUP_ENABLE;      /* 使能上拉 */
    gpio_init_struct.pull_down_en = GPIO_PULLDOWN_DISABLE; /* 失能下拉 */
    gpio_init_struct.pin_bit_mask = 1ull << LCD_DC_PIN;    /* 设置的引脚的位掩码 */
    gpio_config(&gpio_init_struct);                        /* 配置GPIO */

    gpio_init_struct.intr_type = GPIO_INTR_DISABLE;        /* 失能引脚中断 */
    gpio_init_struct.mode = GPIO_MODE_INPUT_OUTPUT;        /* 输入输出模式 */
    gpio_init_struct.pull_up_en = GPIO_PULLUP_ENABLE;      /* 使能上拉 */
    gpio_init_struct.pull_down_en = GPIO_PULLDOWN_DISABLE; /* 失能下拉 */
    gpio_init_struct.pin_bit_mask = 1ull << LCD_BLK_PIN;   /* 设置的引脚的位掩码 */
    gpio_config(&gpio_init_struct);                        /* 配置GPIO */
}

/**
 * @brief   写指令函数
 * @param   reg:寄存器地址
 * @return  无
 */
void LCD_WR_REG(uint8_t reg)
{
    LCD_DC_Clr();
    BSP_SPI_SendByte(reg);
    LCD_DC_Set();
}

/**
 * @brief   写数据函数
 * @param   dat:数据字节
 * @return  无
 */
void LCD_WR_Byte(uint8_t dat)
{
    BSP_SPI_SendByte(dat);
}

/**
 * @brief   写数据函数
 * @param   dat:数据半字
 * @return  无
 */
void LCD_WR_HalfWord(uint16_t dat)
{
    BSP_SPI_SendByte(dat >> 8);
    BSP_SPI_SendByte(dat & 0xff);
}

/**
 * @brief   设置显示窗口
 * @param   xs:窗口起始列地址
 * @param   ys:窗口起始行地址
 * @param   xe:窗口结束列地址
 * @param   ye:窗口结束行地址
 * @return  无
 */
void LCD_Address_Set(uint16_t xs, uint16_t ys, uint16_t xe, uint16_t ye)
{
    LCD_WR_REG(0x2A);
    LCD_WR_HalfWord(xs);
    LCD_WR_HalfWord(xe);
    LCD_WR_REG(0x2B);
    LCD_WR_HalfWord(ys);
    LCD_WR_HalfWord(ye);
    LCD_WR_REG(0x2C);
}

/**
 * @brief       液晶进入休眠
 * @param       无
 * @retval      无
 */
void LCD_Enter_Sleep(void)
{
    LCD_WR_REG(0x28);
    vTaskDelay(120 / portTICK_PERIOD_MS);
    LCD_WR_REG(0x10);
    vTaskDelay(120 / portTICK_PERIOD_MS);
}

/**
 * @brief       液晶退出休眠
 * @param       无
 * @retval      无
 */
void LCD_Exit_Sleep(void)
{
    LCD_WR_REG(0x11);
    vTaskDelay(120 / portTICK_PERIOD_MS);
    LCD_WR_REG(0x29);
}

/**
 * @brief   纯色填充函数
 * @param   xs:窗口起始列地址
 * @param   ys:窗口起始行地址
 * @param   xe:窗口结束列地址
 * @param   ye:窗口结束行地址
 * @param   color:需要填充的颜色
 * @return  无
 * @note    可以用于清屏
 */
void LCD_Fill(uint16_t xs, uint16_t ys, uint16_t xe, uint16_t ye, uint16_t color)
{
    uint16_t i, j;
    LCD_Address_Set(xs, ys, xe - 1, ye - 1);
    for (i = ys; i < ye; i++)
    {
        for (j = xs; j < xe; j++)
        {
            LCD_WR_HalfWord(color);
        }
    }
}

/**
 * @brief       快刷清屏区域
 * @param       color:填充颜色值
 * @retval      无
 */
void LCD_FastFill(uint16_t color)
{
    uint16_t i, j;
    uint8_t data[2] = {0};
    data[0] = color >> 8;
    data[1] = color;
    LCD_Address_Set(0, 0, LCD_H - 1, LCD_V - 1);
    for (j = 0; j < LCD_BUF_SIZE / 2; j++)
    {
        LCD_Buf[j * 2] = data[0];
        LCD_Buf[j * 2 + 1] = data[1];
    }
    for (i = 0; i < (LCD_MAX_BUF_SIZE / LCD_BUF_SIZE); i++)
    {
        BSP_SPI_SendData(LCD_Buf, LCD_BUF_SIZE);
    }
}

/**
 * @brief   指定区域进行数据填充
 * @param   xs:起始列地址
 * @param   ys:起始行地址
 * @param   xe:结束列地址
 * @param   ye:结束行地址
 * @param   color:填充数据
 * @retval  无
 */
void LCD_ColorFill(uint16_t xs, uint16_t ys, uint16_t xe, uint16_t ye, uint16_t *color)
{
    uint32_t k = 0, num;
    num = (xe - xs) * (ye - ys);
    LCD_Address_Set(xs, ys, xe - 1, ye - 1);
    for (k = 0; k < num; k++)
    {
        LCD_WR_HalfWord(color[k]);
    }
}

/**
 * @brief   初始化液晶
 * @param   无
 * @return  无
 */
void LCD_Init(void)
{
    BSP_SPIInit();
    LCD_GPIOInit();
    LCD_RES_Set();
    vTaskDelay(50 / portTICK_PERIOD_MS);
    LCD_RES_Clr();
    vTaskDelay(50 / portTICK_PERIOD_MS);
    LCD_RES_Set();
    vTaskDelay(120 / portTICK_PERIOD_MS);
    LCD_BLK_Set();

    LCD_WR_REG(0x11);
    vTaskDelay(120 / portTICK_PERIOD_MS);

    LCD_WR_REG(0x3a);
    LCD_WR_Byte(0x05);

    LCD_WR_REG(0x36);
#if display_direction == 0
    LCD_WR_Byte(0x00);
#elif display_direction == 1
    LCD_WR_Byte(0xC0);
#elif display_direction == 2
    LCD_WR_Byte(0x70);
#else
    LCD_WR_Byte(0xA0);
#endif
    LCD_WR_REG(0xB2);
    LCD_WR_Byte(0x0C);
    LCD_WR_Byte(0x0C);
    LCD_WR_Byte(0x00);
    LCD_WR_Byte(0x33);
    LCD_WR_Byte(0x33);

    LCD_WR_REG(0xB7);
    LCD_WR_Byte(0x35);

    LCD_WR_REG(0xBB);
    LCD_WR_Byte(0x32);

    LCD_WR_REG(0xC2);
    LCD_WR_Byte(0x01);

    LCD_WR_REG(0xC3);
    LCD_WR_Byte(0x15);

    LCD_WR_REG(0xC4);
    LCD_WR_Byte(0x20);

    LCD_WR_REG(0xC6);
    LCD_WR_Byte(0x0F);

    LCD_WR_REG(0xD0);
    LCD_WR_Byte(0xA4);
    LCD_WR_Byte(0xA1);

    LCD_WR_REG(0xE0);
    LCD_WR_Byte(0xD0);
    LCD_WR_Byte(0x08);
    LCD_WR_Byte(0x0E);
    LCD_WR_Byte(0x09);
    LCD_WR_Byte(0x09);
    LCD_WR_Byte(0x05);
    LCD_WR_Byte(0x31);
    LCD_WR_Byte(0x33);
    LCD_WR_Byte(0x48);
    LCD_WR_Byte(0x17);
    LCD_WR_Byte(0x14);
    LCD_WR_Byte(0x15);
    LCD_WR_Byte(0x31);
    LCD_WR_Byte(0x34);

    LCD_WR_REG(0xE1);
    LCD_WR_Byte(0xD0);
    LCD_WR_Byte(0x08);
    LCD_WR_Byte(0x0E);
    LCD_WR_Byte(0x09);
    LCD_WR_Byte(0x09);
    LCD_WR_Byte(0x15);
    LCD_WR_Byte(0x31);
    LCD_WR_Byte(0x33);
    LCD_WR_Byte(0x48);
    LCD_WR_Byte(0x17);
    LCD_WR_Byte(0x14);
    LCD_WR_Byte(0x15);
    LCD_WR_Byte(0x31);
    LCD_WR_Byte(0x34);

    LCD_WR_REG(0x21);

    LCD_WR_REG(0x11);
    vTaskDelay(120 / portTICK_PERIOD_MS);

    LCD_WR_REG(0x29);
}
