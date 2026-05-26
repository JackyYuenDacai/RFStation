///////////////////////////////////////////////////////////////////////////////////////
// 本程序只供学习使用，未经作者许可，不得用于其它任何用途
// 中景园电子
// 店铺地址：http://shop73023976.taobao.com
//
//   文 件 名   : main.c
//   版 本 号   : v1.0
//   作    者   : zhaojian
//   生成日期   : 2025-08-04
//   最近修改   :
//   功能描述   :演示例程(ESP32S3 IDF系列)
//               ----------------------------------------------------------------------
//               GND        电源地
//               VCC        3.3v电源
//               SCL        48（SCLK）
//               SDA        47（MOSI）
//               RES        12
//               DC         13
//               CS         14
//               BLK        38
//               CTP_SCL    4
//               CTP_SDA    5
//               CTP_RES    6
//               CTP_INT    7
//               ----------------------------------------------------------------------
//  修改历史   :
//  日    期   :
//  作    者   : zhaojian
//  修改内容   : 创建文件
// 版权所有，盗版必究。
// Copyright(C) 中景园电子2025-08-04
// All rights reserved
//***********************************************************************************/

#include <stdio.h>
#include "lcd.h"
#include "pic.h"
#include "cst816.h"

void app_main(void)
{
    LCD_Init();
    CST816_Init();
    LCD_FastFill(WHITE);
    while (1)
    {
        LCD_ShowPicture(20, 30, 200, 107, gImage_1);
        LCD_StrCenter(0, 150, "2.00 Inch IPS LCD", RED, WHITE, 24, 0);
        LCD_StrCenter(0, 180, "RESOLUTION:240x320", RED, WHITE, 24, 0);
        LCD_StrCenter(0, 210, "DRIVER IC:ST7789", RED, WHITE, 24, 0);
        LCD_StrCenter(0, 240, "Support for rotation", RED, WHITE, 24, 0);
        LCD_StrCenter(0, 270, "in 4 dierctions", RED, WHITE, 24, 0);
        LCD_FastFill(WHITE);
        LCD_ShowStr((LCD_H - 144) / 2, 0, "触摸功能测试", BLACK, WHITE, 24, 0);
        LCD_ShowString(LCD_H - 36, 0, "Clr", BLACK, WHITE, 24, 0);
        while (1)
        {
            if (TouchInfo.flag == 1)
            {
                CST816_Scan();
                if (TouchInfo.x[0] > (LCD_H - 36) && TouchInfo.y[0] < 24)
                {
                    LCD_FastFill(WHITE);
                    LCD_ShowStr((LCD_H - 144) / 2, 0, "触摸功能测试", BLACK, WHITE, 24, 0);
                    LCD_ShowString(LCD_H - 36, 0, "Clr", BLACK, WHITE, 24, 0);
                    TouchInfo.flag = 0;
                }
                else
                {
                    LCD_DrawCircle(TouchInfo.x[0], TouchInfo.y[0], 1, BLACK, 1);
                    LCD_ShowString(10, LCD_V - 40, "x:", BLACK, WHITE, 16, 0);
                    LCD_ShowNum(28, LCD_V - 40, TouchInfo.x[0], 3, BLACK, WHITE, 16, 0);
                    LCD_ShowString(10, LCD_V - 20, "y:", BLACK, WHITE, 16, 0);
                    LCD_ShowNum(28, LCD_V - 20, TouchInfo.y[0], 3, BLACK, WHITE, 16, 0);
                }
            }
            vTaskDelay(10 / portTICK_PERIOD_MS);
        }
    }
}