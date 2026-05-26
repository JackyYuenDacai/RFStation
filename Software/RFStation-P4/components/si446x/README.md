# Si446x 组件使用说明

## 概述

这个组件是把 Zak Kemble 的 Si4463/Si446x 库移植到 ESP-IDF 后得到的版本，并已经在本项目的 ESP32-P4 板子上完成基础连通性验证。

当前项目里已经验证通过的内容：

- SPI 通信正常
- 能读取芯片信息
- 能读取芯片温度和电池电压 ADC
- 能和 LCD/LVGL 工程共存运行

当前项目里还没有完整验证的内容：

- 实际空口发包/收包链路
- IRQ 中断驱动模式
- 多任务并发访问 radio 的完整封装

当前实现默认工作在轮询模式，不依赖 NIRQ 中断。

## 目录结构

- `components/si446x/si446x.c`：驱动实现
- `components/si446x/include/si446x.h`：公开 API
- `components/si446x/include/si446x_config.h`：硬件配置结构和编译期选项
- `components/si446x/include/radio_config.h`：上电配置表

## 本项目中的接线

本项目当前在 `main/i80_controller_example_main.c` 中使用如下引脚：

| 信号 | GPIO | 说明 |
|------|------|------|
| MOSI | 10 | 主控发到 Si446x |
| MISO | 8 | Si446x 回到主控 |
| SCLK | 9 | SPI 时钟 |
| CS   | 7 | 片选 |
| SDN  | -1 | 未连接 |
| IRQ  | 11 | 当前未实际启用中断，使用轮询 |

注意：代码注释里保留了板级信号名映射，实际以 GPIO 编号为准。

## 依赖与构建

组件在 `components/si446x/CMakeLists.txt` 中声明了：

- `REQUIRES driver`
- `PRIV_REQUIRES esp_rom`

主程序如果要使用，需要在自己的 `idf_component_register` 里加上 `si446x`。

例如当前项目的 `main/CMakeLists.txt`：

```cmake
idf_component_register(
    SRCS "i80_controller_example_main.c" "lvgl_demo_ui.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_lcd spiffs esp_psram si446x cst816
)
```

## 为什么这里强制禁用 SPI DMA

本项目里 LCD 使用了 I80 总线和 DMA，Si446x 初期联调时如果 SPI 也启用 DMA，会导致 LCD 显示异常甚至黑屏。

因此驱动初始化里使用了：

```c
spi_bus_initialize(config->spi_host, &buscfg, SPI_DMA_DISABLED);
```

如果后续你要重构总线共享策略，可以重新评估这个限制；在当前工程里不要随意改成 `SPI_DMA_CH_AUTO`。

## 快速开始

### 1. 包含头文件

```c
#include "si446x.h"
```

### 2. 构造硬件配置

```c
si446x_config_t radio_cfg = {
    .spi_host = SPI2_HOST,
    .pin_mosi = 10,
    .pin_miso = 8,
    .pin_sclk = 9,
    .pin_cs = 7,
    .pin_sdn = -1,
    .pin_irq = 11,
    .spi_clock_speed_hz = 4000000,
};
```

参数说明：

- `spi_host`：建议用 `SPI2_HOST` 或未被其他设备占满的 SPI host
- `pin_sdn`：如果没有接 Si446x 的 SDN，可填 `-1`
- `pin_irq`：当前即便填写了 GPIO，默认也仍然是轮询模式；要真正走中断还需要补齐中断接入逻辑
- `spi_clock_speed_hz`：Si446x 最大 SPI 时钟 10MHz，当前项目实测使用 4MHz

### 3. 初始化

```c
esp_err_t ret = Si446x_init(&radio_cfg);
if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Si446x init failed: %s", esp_err_to_name(ret));
    return;
}
```

初始化过程中驱动会做这些事：

- 配置 CS、SDN、IRQ GPIO
- 初始化 SPI 总线和 SPI 设备
- 复位芯片
- 等待芯片启动
- 做基础 SPI 连通性测试
- 下发 `radio_config.h` 里的启动配置
- 读取并清理一次中断状态
- 让芯片进入 sleep/idle 的初始状态

## 本项目中的最小验证代码

当前主程序里的验证方式是初始化成功后直接读取基本信息：

```c
si446x_info_t info;
Si446x_getInfo(&info);
ESP_LOGI(TAG, "Si446x Part: 0x%04X  Rev: %d  ROM: %d", info.part, info.chipRev, info.romId);
ESP_LOGI(TAG, "Si446x Func: %d  Patch: 0x%04X", info.func, info.patch);

si446x_state_t state = Si446x_getState();
ESP_LOGI(TAG, "Si446x State: %d", state);

float temp = Si446x_adc_temperature();
ESP_LOGI(TAG, "Si446x Temp: %.1f C", temp);

uint16_t batt = Si446x_adc_battery();
ESP_LOGI(TAG, "Si446x Batt: %d mV", batt);
```

如果日志类似下面这样，说明基础驱动已经工作：

```text
Si446x Part: 0x4464
Si446x Temp: 31.6 C
Si446x Batt: 3110 mV
```

## 公开 API 说明

### 基础信息

- `esp_err_t Si446x_init(const si446x_config_t *config)`：初始化驱动和芯片
- `void Si446x_getInfo(si446x_info_t *info)`：读取芯片型号、补丁版本、ROM 信息
- `si446x_state_t Si446x_getState(void)`：读取当前 radio 状态

### 模拟量与状态

- `int16_t Si446x_getRSSI(void)`：读取当前 RSSI，通常需要 radio 在 RX 状态
- `uint16_t Si446x_adc_battery(void)`：读取供电电压，单位 mV
- `float Si446x_adc_temperature(void)`：读取芯片内部温度
- `uint16_t Si446x_adc_gpio(uint8_t pin)`：读取指定 GPIO 的 ADC 值

### 发射与接收

- `uint8_t Si446x_TX(void *packet, uint8_t len, uint8_t channel, si446x_state_t onTxFinish)`：发包
- `void Si446x_RX(uint8_t channel)`：进入接收模式
- `void Si446x_read(void *buff, uint8_t len)`：从 RX FIFO 读数据

### 其它功能

- `void Si446x_setTxPower(uint8_t pwr)`：设置发射功率，范围 0 到 127
- `void Si446x_setLowBatt(uint16_t voltage)`：设置低电压门限
- `void Si446x_setupWUT(uint8_t r, uint16_t m, uint8_t ldc, uint8_t config)`：设置唤醒定时器
- `void Si446x_disableWUT(void)`：关闭唤醒定时器
- `uint8_t Si446x_sleep(void)`：进入睡眠模式
- `void Si446x_setupCallback(uint16_t callbacks, uint8_t state)`：开关部分回调源
- `void Si446x_SERVICE(void)`：轮询处理 radio 事件
- `void Si446x_writeGPIO(si446x_gpio_t pin, uint8_t value)`：配置 Si446x 的 GPIO/NIRQ/SDO 引脚功能
- `uint8_t Si446x_readGPIO(void)`：读取 GPIO 电平状态
- `uint8_t Si446x_dump(void *buff, uint8_t group)`：导出属性组内容

## 发送流程

当前工程已经带了一个最小 TX 示例，位置在 `main/i80_controller_example_main.c`。它做了两件事：

- 启动一个周期性调用 `Si446x_SERVICE()` 的任务
- 初始化完成后立即发送一个形如 `P4-TX-0` 的测试包

如果你只想快速验证本地发包链路，这个示例已经够用。

最简单的发送用法：

```c
char payload[32];
int payload_len = snprintf(payload, sizeof(payload), "P4-TX-%lu", (unsigned long)counter++);

if (payload_len >= (int)sizeof(payload)) {
    payload_len = sizeof(payload) - 1;
}

if (Si446x_TX(payload, payload_len, 0, SI446X_STATE_READY)) {
    ESP_LOGI(TAG, "TX started");
} else {
    ESP_LOGW(TAG, "Radio is busy");
}
```

说明：

- 第 3 个参数 `channel` 是射频信道号，不是 GPIO
- 第 4 个参数 `onTxFinish` 决定发完之后切到什么状态
- 如果你希望发完立即回到接收，可传 `SI446X_STATE_RX`
- 如果函数返回 `0`，通常表示当前还在发送状态，不能重复发

如果你想收到发送完成事件，需要同时周期性调用：

```c
while (1) {
    Si446x_SERVICE();
    vTaskDelay(pdMS_TO_TICKS(10));
}
```

然后在应用层覆盖 weak 回调：

```c
void SI446X_CB_SENT(void)
{
    ESP_LOGI(TAG, "Si446x TX complete");
}
```

## 接收流程

当前驱动默认更适合下面这种轮询/回调混合模式：

### 1. 先进入接收

```c
Si446x_RX(0);
```

### 2. 周期性调用服务函数

```c
while (1) {
    Si446x_SERVICE();
    vTaskDelay(pdMS_TO_TICKS(10));
}
```

### 3. 在回调里读取数据

组件提供了 weak 回调，应用层可以直接重载：

```c
void SI446X_CB_RXCOMPLETE(uint8_t length, int16_t rssi)
{
    uint8_t buffer[128];
    if (length > sizeof(buffer)) {
        length = sizeof(buffer);
    }

    Si446x_read(buffer, length);
    ESP_LOGI(TAG, "RX complete, len=%u rssi=%d", length, rssi);

    Si446x_RX(0);
}

void SI446X_CB_RXINVALID(int16_t rssi)
{
    ESP_LOGW(TAG, "RX invalid, rssi=%d", rssi);
    Si446x_RX(0);
}
```

这里有一个关键点：

- `SI446X_CB_RXCOMPLETE()` 只告诉你收到的长度和 RSSI
- 实际 payload 需要你自己再调用 `Si446x_read()` 从 FIFO 读出来

## 回调机制

这些回调在驱动里都是 weak symbol，应用层定义同名函数即可覆盖：

- `SI446X_CB_CMDTIMEOUT()`
- `SI446X_CB_RXBEGIN(int16_t rssi)`
- `SI446X_CB_RXCOMPLETE(uint8_t length, int16_t rssi)`
- `SI446X_CB_RXINVALID(int16_t rssi)`
- `SI446X_CB_SENT()`
- `SI446X_CB_WUT()`
- `SI446X_CB_LOWBATT()`

如果要启用部分事件通知，可调用：

```c
Si446x_setupCallback(SI446X_CBS_RXBEGIN | SI446X_CBS_SENT, 1);
```

但要注意：当前项目默认 `SI446X_INTERRUPTS` 为 `0`，所以实际建议仍然通过周期性调用 `Si446x_SERVICE()` 来驱动事件处理。

## 推荐的最小任务模型

在 ESP-IDF 工程里，建议单独放一个 radio task：

1. 启动时调用 `Si446x_init()`
2. 根据角色调用一次 `Si446x_RX(channel)` 或准备 TX
3. 任务循环中周期性调用 `Si446x_SERVICE()`
4. 在回调里处理收包、重进 RX、统计 RSSI、唤醒上层逻辑

不建议多个任务直接同时操作 Si446x。

## 已知限制

### 1. 当前项目主要验证的是“芯片可通信”

目前已经确认：

- 芯片识别正常
- ADC 读数正常
- 与 LCD 共存正常

但空口参数是否完全匹配你的模块、天线、频点和带宽，仍取决于 `radio_config.h` 的内容。

### 2. 轮询模式优先

虽然配置结构里有 `pin_irq`，但当前项目默认编译配置是：

```c
#define SI446X_INTERRUPTS 0
```

这意味着你应优先使用 `Si446x_SERVICE()` 轮询处理事件，而不是假设中断链路已经完整可用。

### 3. 驱动里保留了联调用诊断日志

初始化时会打印一些 SPI 诊断信息，例如：

- `Testing SPI connectivity...`
- `SPI raw test: ...`
- `SPI CTS response: ...`
- `MISO level: ...`

这些日志对 bring-up 很有价值，但在量产前通常应适当收敛。

### 4. `radio_config.h` 决定无线参数

频率、调制、包格式、前导码、同步字等都来自 `radio_config.h`。如果你换了调制参数，最稳妥的办法是重新从 Silicon Labs 的配置工具生成配置表，再替换当前头文件中的数组。

## 常见问题

### 初始化失败

优先检查：

- MOSI/MISO/SCLK/CS 是否接对
- SPI 模式是否为 mode 0
- `spi_clock_speed_hz` 是否过高
- 模块供电是否稳定
- `radio_config.h` 是否与模块型号匹配

### LCD 黑屏或花屏

在这个项目里，首先检查是否误把 Si446x SPI 改回了 DMA 模式。当前工程必须保持 `SPI_DMA_DISABLED`。

### 能读到芯片信息，但收不到包

通常优先排查：

- 两端 `radio_config.h` 是否一致
- 信道号是否一致
- 天线和频段是否正确
- 发送后是否重新进入 RX
- 是否在主循环中持续调用了 `Si446x_SERVICE()`

## 建议的下一步

如果你准备把它从“探测可用”推进到“业务可用”，建议按这个顺序继续：

1. 写一个最小 TX/RX 对测示例
2. 把 `SI446X_CB_RXCOMPLETE()` 和 `SI446X_CB_SENT()` 接到你自己的应用层队列
3. 为 `radio_config.h` 明确记录频点、速率、同步字和包格式来源
4. 视需要清理初始化阶段的 SPI 诊断日志
